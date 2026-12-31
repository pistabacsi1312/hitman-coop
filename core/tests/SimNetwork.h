#pragma once

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <vector>

#include "coop/Socket.h"

// In-memory UDP with configurable latency, jitter (which reorders), loss, duplication and link cuts.
// Deterministic for a given seed.
class SimNetwork : public std::enable_shared_from_this<SimNetwork> {
public:
    struct LinkConfig {
        double minLatency = 0.02;
        double maxLatency = 0.06;
        double loss = 0.0;
        double duplicate = 0.0;
        bool cut = false;
        // What the line of each side carries (0: anything). More than that waits its turn, up to queue seconds of
        // it, and beyond that is lost: a home connection's upload.
        double kbps = 0.0;
        double queue = 0.25;
    };

    // How long a packet sent now by p_From would wait for the ones before it.
    double Queued(const coop::Endpoint& p_From) const;

    explicit SimNetwork(uint32_t p_Seed) : m_Rng(p_Seed) {}

    static std::shared_ptr<SimNetwork> Create(uint32_t p_Seed) { return std::make_shared<SimNetwork>(p_Seed); }

    std::unique_ptr<coop::IDatagramSocket> Open(coop::Endpoint p_Endpoint);

    void SetTime(double p_Now) { m_Now = p_Now; }
    double Now() const { return m_Now; }

    LinkConfig config;
    // Sees every datagram sent (lost ones too), for tests that look at the packets themselves.
    std::function<void(const coop::Endpoint& p_From, const uint8_t* p_Data, size_t p_Size)> tap;
    // The sockets tell when each packet really came, and what the line is like, as those with a thread of their
    // own do (LiveSocket.h). Off: as sockets read by the game's frames.
    bool arrivals = false;
    std::function<bool(const coop::Endpoint& p_At, coop::LineState& p_Out)> line;
    uint64_t delivered = 0;
    uint64_t dropped = 0;

private:
    friend class SimSocket;

    struct InFlight {
        double deliverAt;
        uint64_t order;
        coop::Endpoint from;
        std::vector<uint8_t> data;
    };

    void Send(const coop::Endpoint& p_From, const coop::Endpoint& p_To, const uint8_t* p_Data, size_t p_Size);
    int Receive(const coop::Endpoint& p_At, coop::Endpoint& p_From, uint8_t* p_Buffer, size_t p_Capacity, double* p_Arrival = nullptr);

    std::mt19937 m_Rng;
    double m_Now = 0.0;
    uint64_t m_Order = 0;
    std::map<uint64_t, std::vector<InFlight>> m_Queues; // keyed by destination endpoint
    std::map<uint64_t, double> m_BusyUntil;             // each sender's line
};

class SimSocket final : public coop::IDatagramSocket {
public:
    SimSocket(std::shared_ptr<SimNetwork> p_Net, coop::Endpoint p_Endpoint) : m_Net(std::move(p_Net)), m_Endpoint(p_Endpoint) {}

    bool SendTo(const coop::Endpoint& p_To, const uint8_t* p_Data, size_t p_Size) override {
        m_Net->Send(m_Endpoint, p_To, p_Data, p_Size);
        return true;
    }

    int RecvFrom(coop::Endpoint& p_From, uint8_t* p_Buffer, size_t p_Capacity) override {
        return m_Net->Receive(m_Endpoint, p_From, p_Buffer, p_Capacity, &m_Arrival);
    }

    // As LiveSocket has it, if the test wants (see SimNetwork::arrivals).
    double LastArrival() const override { return m_Net->arrivals ? m_Arrival : -1.0; }
    void SetPeer(const coop::Endpoint& p_Peer) override { m_Peer = p_Peer; }
    bool Line(coop::LineState& p_Out) const override { return m_Net->line && m_Peer != coop::Endpoint {} && m_Net->line(m_Endpoint, p_Out); }

private:
    std::shared_ptr<SimNetwork> m_Net;
    coop::Endpoint m_Endpoint;
    coop::Endpoint m_Peer {};
    double m_Arrival = -1.0;
};

inline uint64_t EndpointKey(const coop::Endpoint& p_Endpoint) {
    // IPv4 keys fit in 48 bits; relay peers get the top bit so they can't collide.
    if (p_Endpoint.IsRelay())
        return (1ull << 63) | p_Endpoint.relayPeer;

    return (static_cast<uint64_t>(p_Endpoint.ip) << 16) | p_Endpoint.port;
}

inline std::unique_ptr<coop::IDatagramSocket> SimNetwork::Open(coop::Endpoint p_Endpoint) {
    return std::make_unique<SimSocket>(shared_from_this(), p_Endpoint);
}

inline double SimNetwork::Queued(const coop::Endpoint& p_From) const {
    const auto s_It = m_BusyUntil.find(EndpointKey(p_From));
    return s_It == m_BusyUntil.end() ? 0.0 : std::max(0.0, s_It->second - m_Now);
}

inline void SimNetwork::Send(const coop::Endpoint& p_From, const coop::Endpoint& p_To, const uint8_t* p_Data, size_t p_Size) {
    std::uniform_real_distribution<double> s_Unit(0.0, 1.0);
    std::uniform_real_distribution<double> s_Latency(config.minLatency, config.maxLatency);

    if (tap)
        tap(p_From, p_Data, p_Size);

    if (config.cut || s_Unit(m_Rng) < config.loss) {
        ++dropped;
        return;
    }

    double s_Wait = 0.0;

    if (config.kbps > 0.0) {
        s_Wait = Queued(p_From);

        if (s_Wait > config.queue) {
            ++dropped;
            return;
        }

        s_Wait += (p_Size + 28) * 8.0 / 1000.0 / config.kbps;
        m_BusyUntil[EndpointKey(p_From)] = m_Now + s_Wait;
    }

    const int s_Copies = s_Unit(m_Rng) < config.duplicate ? 2 : 1;

    for (int i = 0; i < s_Copies; ++i) {
        m_Queues[EndpointKey(p_To)].push_back(
            { m_Now + s_Wait + s_Latency(m_Rng), m_Order++, p_From, std::vector<uint8_t>(p_Data, p_Data + p_Size) });
    }
}

inline int SimNetwork::Receive(const coop::Endpoint& p_At, coop::Endpoint& p_From, uint8_t* p_Buffer, size_t p_Capacity, double* p_Arrival) {
    auto& s_Queue = m_Queues[EndpointKey(p_At)];
    size_t s_Best = s_Queue.size();

    for (size_t i = 0; i < s_Queue.size(); ++i) {
        if (s_Queue[i].deliverAt > m_Now)
            continue;

        if (s_Best == s_Queue.size() || s_Queue[i].deliverAt < s_Queue[s_Best].deliverAt)
            s_Best = i;
    }

    if (s_Best == s_Queue.size())
        return -1;

    InFlight s_Packet = std::move(s_Queue[s_Best]);
    s_Queue.erase(s_Queue.begin() + static_cast<std::ptrdiff_t>(s_Best));

    if (s_Packet.data.size() > p_Capacity)
        return -1;

    std::copy(s_Packet.data.begin(), s_Packet.data.end(), p_Buffer);
    p_From = s_Packet.from;

    if (p_Arrival)
        *p_Arrival = s_Packet.deliverAt;

    ++delivered;
    return static_cast<int>(s_Packet.data.size());
}
