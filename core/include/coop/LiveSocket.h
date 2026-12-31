#pragma once

// A UDP socket with a thread of its own at the line (sync fix 29).
//
// Without it a packet waits in Windows until the game's next frame reads it, 7 to 40 ms, and every one of those
// waits looked like the line being late: the partner and the NPCs were shown further behind to be safe, for seconds
// after each slow frame of our own. Here each packet is taken off the line as it comes, with the moment it came.
// The game still handles them in its own time, on its own thread: nothing else changes for it.
//
// The two threads also ask each other "are you there" a few times a second and answer at once, whatever their games
// are doing: the line's real ping, what it loses, and whether a silent partner's PC still answers (their game is
// loading or frozen) or is gone.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "Bytes.h"
#include "Socket.h"

namespace coop {

// The question and its answer. Not a packet of the connection's (another magic), so anything that doesn't know it
// passes it by.
struct Pulse {
    static constexpr uint16_t kMagic = 0x4350;
    static constexpr size_t kSize = 2 + 1 + 4 + 8 + 8;
    enum Kind : uint8_t { Ask = 1, Answer = 2 };

    uint8_t kind = Ask;
    uint32_t id = 0;
    double asked = 0.0;    // the asker's clock when it asked
    double answered = 0.0; // the other's clock when it answered

    std::vector<uint8_t> Write() const {
        ByteWriter w;
        w.U16(kMagic);
        w.U8(kind);
        w.U32(id);
        uint64_t s_Bits;
        std::memcpy(&s_Bits, &asked, 8);
        w.U64(s_Bits);
        std::memcpy(&s_Bits, &answered, 8);
        w.U64(s_Bits);
        return w.Data();
    }

    static bool Is(const uint8_t* p_Data, size_t p_Size) {
        return p_Size == kSize && p_Data[0] == (kMagic & 0xFF) && p_Data[1] == (kMagic >> 8);
    }

    bool Read(const uint8_t* p_Data, size_t p_Size) {
        if (!Is(p_Data, p_Size))
            return false;

        ByteReader r(p_Data, p_Size);
        uint16_t s_Magic;
        uint64_t s_Asked, s_Answered;

        if (!r.U16(s_Magic) || !r.U8(kind) || !r.U32(id) || !r.U64(s_Asked) || !r.U64(s_Answered) || (kind != Ask && kind != Answer))
            return false;

        std::memcpy(&asked, &s_Asked, 8);
        std::memcpy(&answered, &s_Answered, 8);
        return std::isfinite(asked) && std::isfinite(answered);
    }
};

// What the answers say of the line. No thread and no socket in it, so it is tested by itself.
class LineWatch {
public:
    static constexpr double kEvery = 0.2;       // s between two questions
    static constexpr double kEveryFirst = 0.05; // the first dozen
    static constexpr double kGivenUp = 1.5;     // one not answered by then never will be

    void Reset() { *this = LineWatch(); }

    // The question due now, if one is.
    bool Due(double p_Now, Pulse& p_Out) {
        if (p_Now < m_NextAt)
            return false;

        m_NextAt = p_Now + (m_Asked < 12 ? kEveryFirst : kEvery);
        p_Out = { Pulse::Ask, ++m_LastId, p_Now, 0.0 };
        ++m_Asked;
        m_Open.push_back({ m_LastId, p_Now, false });

        while (!m_Open.empty() && p_Now - m_Open.front().at > 10.0)
            m_Open.pop_front();

        return true;
    }

    double NextAt() const { return m_NextAt; }

    void Answered(const Pulse& p_Answer, double p_Now) {
        const auto s_It = std::find_if(m_Open.begin(), m_Open.end(), [&](const Question& q) { return q.id == p_Answer.id; });

        // (Not ours, or answered already: a copy of the packet.)
        if (s_It == m_Open.end() || s_It->answered || std::fabs(s_It->at - p_Answer.asked) > 1e-9)
            return;

        s_It->answered = true;
        m_HeardAt = std::max(m_HeardAt, p_Now);
        const double s_Rtt = std::max(0.0, p_Now - p_Answer.asked);
        m_Rtts.push_back({ p_Now, s_Rtt, p_Answer.answered - (p_Answer.asked + s_Rtt * 0.5) });

        while (m_Rtts.size() > 1 && (p_Now - m_Rtts.front().at > 20.0 || m_Rtts.size() > 128))
            m_Rtts.pop_front();

        if (m_Rtt < 0.0) {
            m_Rtt = s_Rtt;
            return;
        }

        m_Jitter += (std::fabs(s_Rtt - m_Rtt) - m_Jitter) * 0.1;
        // A single late one (a busy moment of either PC) moves it little.
        m_Rtt += (s_Rtt - m_Rtt) * (s_Rtt > m_Rtt * 2.0 + 0.005 ? 0.05 : 0.2);
    }

    bool State(double p_Now, LineState& p_Out) const {
        if (m_Rtt < 0.0)
            return false;

        size_t s_Asked = 0, s_Lost = 0;

        for (const auto& s_Question : m_Open)
            if (p_Now - s_Question.at > kGivenUp) {
                ++s_Asked;
                s_Lost += s_Question.answered ? 0 : 1;
            }

        const auto s_Best = std::min_element(m_Rtts.begin(), m_Rtts.end(), [](const Trip& a, const Trip& b) { return a.rtt < b.rtt; });
        p_Out.rttMs = m_Rtt * 1000.0;
        p_Out.bestMs = s_Best->rtt * 1000.0;
        p_Out.jitterMs = m_Jitter * 1000.0;
        p_Out.lossPercent = s_Asked >= 10 ? 100.0 * s_Lost / s_Asked : 0.0;
        p_Out.heardAt = m_HeardAt;
        p_Out.aheadBy = s_Best->ahead; // by the quickest trip: there it was held up least
        return true;
    }

private:
    struct Question {
        uint32_t id;
        double at;
        bool answered;
    };
    struct Trip {
        double at, rtt, ahead;
    };

    std::deque<Question> m_Open;
    std::deque<Trip> m_Rtts;
    double m_NextAt = -1e9;
    double m_HeardAt = -1.0;
    double m_Rtt = -1.0;
    double m_Jitter = 0.0;
    uint32_t m_LastId = 0;
    int m_Asked = 0;
};

class LiveSocket final : public IDatagramSocket {
public:
    // Packets kept for a game that doesn't read (a load of a minute): the newest, the rest is sent again.
    static constexpr size_t kMaxWaiting = 4096;

    // p_Clock: the session's clock, called from the thread too.
    static std::unique_ptr<LiveSocket> Over(std::unique_ptr<UdpSocket> p_Udp, std::function<double()> p_Clock) {
        std::unique_ptr<LiveSocket> s_Live(new LiveSocket());
        s_Live->m_Line = std::make_shared<Shared>();
        s_Live->m_Line->udp = std::move(p_Udp);
        s_Live->m_Line->clock = std::move(p_Clock);
        s_Live->m_Worker = Worker::Start([s_Line = s_Live->m_Line] { Run(*s_Line); }, true);

        // No thread to be had: read by the game's frames, as before.
        s_Live->m_Line->threaded = s_Live->m_Worker != nullptr;
        return s_Live;
    }

    ~LiveSocket() override {
        m_Line->stop = true;
        // It sleeps until a packet comes: this is one.
        const uint8_t s_Wake = 0;
        m_Line->udp->SendTo({ 0x7F000001, m_Line->udp->LocalPort() }, &s_Wake, 1);
        m_Worker.reset(); // waits for it
    }

    bool SendTo(const Endpoint& p_To, const uint8_t* p_Data, size_t p_Size) override { return m_Line->udp->SendTo(p_To, p_Data, p_Size); }

    int RecvFrom(Endpoint& p_From, uint8_t* p_Buffer, size_t p_Capacity) override {
        m_Arrival = -1.0;

        if (!m_Line->threaded)
            Pump(*m_Line);

        Packet s_Packet;
        {
            std::lock_guard s_Lock(m_Line->mutex);

            if (m_Line->waiting.empty())
                return -1;

            s_Packet = std::move(m_Line->waiting.front());
            m_Line->waiting.pop_front();
        }

        const size_t s_Size = std::min(p_Capacity, s_Packet.data.size());
        std::memcpy(p_Buffer, s_Packet.data.data(), s_Size);
        p_From = s_Packet.from;
        m_Arrival = s_Packet.at;
        return static_cast<int>(s_Size);
    }

    double LastArrival() const override { return m_Arrival; }

    void SetPeer(const Endpoint& p_Peer) override {
        std::lock_guard s_Lock(m_Line->mutex);

        if (m_Line->peer == p_Peer)
            return;

        m_Line->peer = p_Peer;
        m_Line->watch.Reset();
    }

    bool Line(LineState& p_Out) const override {
        std::lock_guard s_Lock(m_Line->mutex);
        return m_Line->peer != Endpoint {} && m_Line->watch.State(m_Line->clock(), p_Out);
    }

    uint16_t LocalPort() const { return m_Line->udp->LocalPort(); }
    uint64_t Dropped() const { return m_Line->dropped; }

private:
    struct Packet {
        Endpoint from;
        double at = 0.0;
        std::vector<uint8_t> data;
    };

    // Kept by both sides, so neither is left with a dangling one whatever order they end in.
    struct Shared {
        std::unique_ptr<UdpSocket> udp;
        std::function<double()> clock;
        std::atomic<bool> stop { false };
        bool threaded = false;
        std::atomic<uint64_t> dropped { 0 };
        std::mutex mutex; // what follows
        std::deque<Packet> waiting;
        Endpoint peer {};
        LineWatch watch;
    };

    LiveSocket() = default;

    static void Run(Shared& p_Line) {
        while (!p_Line.stop) {
            int s_Wait = 100;
            {
                std::lock_guard s_Lock(p_Line.mutex);

                if (p_Line.peer != Endpoint {})
                    s_Wait = std::clamp(static_cast<int>(std::ceil((p_Line.watch.NextAt() - p_Line.clock()) * 1000.0)), 1, 100);
            }

            p_Line.udp->Wait(s_Wait);

            if (!p_Line.stop)
                Pump(p_Line);
        }
    }

    // Everything on the line now, and our own question if it is time.
    static void Pump(Shared& p_Line) {
        uint8_t s_Buffer[2048];
        Endpoint s_From;

        for (int i = 0; i < 512; ++i) {
            const int s_Size = p_Line.udp->RecvFrom(s_From, s_Buffer, sizeof(s_Buffer));

            if (s_Size < 0)
                break;

            const double s_Now = p_Line.clock();

            if (Pulse s_Pulse; s_Pulse.Read(s_Buffer, static_cast<size_t>(s_Size))) {
                std::lock_guard s_Lock(p_Line.mutex);

                // Only our partner's: nobody else learns that a game runs here.
                if (s_From != p_Line.peer)
                    continue;

                if (s_Pulse.kind == Pulse::Answer) {
                    p_Line.watch.Answered(s_Pulse, s_Now);
                    continue;
                }

                s_Pulse.kind = Pulse::Answer;
                s_Pulse.answered = s_Now;
                const auto s_Data = s_Pulse.Write();
                p_Line.udp->SendTo(s_From, s_Data.data(), s_Data.size());
                continue;
            }

            // (The wake-up call of our own end, and other crumbs.)
            if (s_Size < 4)
                continue;

            std::lock_guard s_Lock(p_Line.mutex);

            if (p_Line.waiting.size() >= kMaxWaiting) {
                p_Line.waiting.pop_front();
                ++p_Line.dropped;
            }

            p_Line.waiting.push_back({ s_From, s_Now, std::vector<uint8_t>(s_Buffer, s_Buffer + s_Size) });
        }

        std::lock_guard s_Lock(p_Line.mutex);

        if (Pulse s_Ask; p_Line.peer != Endpoint {} && p_Line.watch.Due(p_Line.clock(), s_Ask)) {
            const auto s_Data = s_Ask.Write();
            p_Line.udp->SendTo(p_Line.peer, s_Data.data(), s_Data.size());
        }
    }

    std::shared_ptr<Shared> m_Line;
    std::unique_ptr<Worker> m_Worker;
    double m_Arrival = -1.0;
};

} // namespace coop
