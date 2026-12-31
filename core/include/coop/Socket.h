#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace coop {

// Where a peer is: an IPv4 address and port (host byte order), a peer reached through the co-op
// relay server when relayPeer is set (see RelaySocket), or a Steam friend reached through Steam when
// steamId is set (their SteamID64; the plugin's SteamLink carries it).
struct Endpoint {
    uint32_t ip = 0;
    uint16_t port = 0;
    uint32_t relayPeer = 0;
    uint64_t steamId = 0;

    bool IsRelay() const { return relayPeer != 0; }
    bool IsSteam() const { return steamId != 0; }

    bool operator==(const Endpoint& p_Other) const {
        return ip == p_Other.ip && port == p_Other.port && relayPeer == p_Other.relayPeer && steamId == p_Other.steamId;
    }

    bool operator!=(const Endpoint& p_Other) const { return !(*this == p_Other); }

    static Endpoint Relay(uint32_t p_Peer) { return { 0, 0, p_Peer, 0 }; }
    static Endpoint Steam(uint64_t p_Id) { return { 0, 0, 0, p_Id }; }

    std::string ToString() const;
};

// A thread of the mod's own. Its end waits for it, but not for ever: a game that is closing has often stopped its
// threads already, and one that sticks must not hold the game up.
class Worker {
public:
    // p_Urgent: little work, but at once (two games keep every core of a PC busy). Null if Windows has no thread for us.
    static std::unique_ptr<Worker> Start(std::function<void()> p_Run, bool p_Urgent = false);
    ~Worker();

private:
    Worker() = default;
    void* m_Thread = nullptr;
};

// The line to the partner itself, measured by the two sides' network threads (LiveSocket): no frame of either
// game is in it. Times by the session's clock.
struct LineState {
    double rttMs = 0.0;       // there and back, now
    double bestMs = 0.0;      // the quickest lately
    double jitterMs = 0.0;    // how much it varies
    double lossPercent = 0.0; // of the questions asked in the last ten seconds, those never answered
    double heardAt = -1.0;    // when the partner's network thread last answered: its game may be frozen, its PC isn't
    double aheadBy = 0.0;     // the partner's clock less ours, s
};

class IDatagramSocket {
public:
    virtual ~IDatagramSocket() = default;

    virtual bool SendTo(const Endpoint& p_To, const uint8_t* p_Data, size_t p_Size) = 0;

    // Non-blocking. Returns the datagram size, or -1 when nothing is waiting.
    virtual int RecvFrom(Endpoint& p_From, uint8_t* p_Buffer, size_t p_Capacity) = 0;

    // When the datagram RecvFrom gave last came off the line, by the session's clock; below 0: not known
    // (it counts from the frame that reads it).
    virtual double LastArrival() const { return -1.0; }

    // Who we play with, to keep an eye on the line to them (an empty endpoint: nobody).
    virtual void SetPeer(const Endpoint& /*p_Peer*/) {}
    // False: this kind of connection can't tell, or doesn't know yet.
    virtual bool Line(LineState& /*p_Out*/) const { return false; }
};

// Winsock UDP socket. Bind port 0 to get an ephemeral port.
class UdpSocket final : public IDatagramSocket {
public:
    ~UdpSocket() override;

    static std::unique_ptr<UdpSocket> Open(uint16_t p_Port, std::string& p_Error);

    bool SendTo(const Endpoint& p_To, const uint8_t* p_Data, size_t p_Size) override;
    int RecvFrom(Endpoint& p_From, uint8_t* p_Buffer, size_t p_Capacity) override;

    // Until a datagram is there to be read, at most this long. Any thread.
    bool Wait(int p_Ms) const;

    uint16_t LocalPort() const { return m_Port; }

private:
    UdpSocket() = default;

    uintptr_t m_Socket = ~static_cast<uintptr_t>(0);
    uint16_t m_Port = 0;
};

// One socket over up to three transports: relay endpoints go to p_Relay, Steam ones to p_Steam,
// everything else to p_Udp. Any may be null. A host listens on all, so friends can join with a
// code, by address, or through Steam.
class MultiSocket final : public IDatagramSocket {
public:
    MultiSocket(std::unique_ptr<IDatagramSocket> p_Udp, std::unique_ptr<IDatagramSocket> p_Relay,
        std::unique_ptr<IDatagramSocket> p_Steam = nullptr) :
        m_Udp(std::move(p_Udp)), m_Relay(std::move(p_Relay)), m_Steam(std::move(p_Steam)) {}

    bool SendTo(const Endpoint& p_To, const uint8_t* p_Data, size_t p_Size) override {
        IDatagramSocket* s_Socket = For(p_To);
        return s_Socket && s_Socket->SendTo(p_To, p_Data, p_Size);
    }

    int RecvFrom(Endpoint& p_From, uint8_t* p_Buffer, size_t p_Capacity) override {
        // Round robin so a flood on one transport can't starve the others.
        IDatagramSocket* const s_Sockets[3] = { m_Udp.get(), m_Relay.get(), m_Steam.get() };

        for (int i = 0; i < 3; ++i) {
            m_Next = (m_Next + 1) % 3;
            IDatagramSocket* s_Socket = s_Sockets[m_Next];

            if (s_Socket) {
                const int s_Size = s_Socket->RecvFrom(p_From, p_Buffer, p_Capacity);

                if (s_Size >= 0) {
                    m_Arrival = s_Socket->LastArrival();
                    return s_Size;
                }
            }
        }

        return -1;
    }

    double LastArrival() const override { return m_Arrival; }

    void SetPeer(const Endpoint& p_Peer) override {
        m_Peer = p_Peer;

        for (IDatagramSocket* s_Socket : { m_Udp.get(), m_Relay.get(), m_Steam.get() })
            if (s_Socket)
                s_Socket->SetPeer(s_Socket == For(p_Peer) ? p_Peer : Endpoint {});
    }

    bool Line(LineState& p_Out) const override {
        const IDatagramSocket* s_Socket = For(m_Peer);
        return s_Socket && m_Peer != Endpoint {} && s_Socket->Line(p_Out);
    }

    bool HasSteam() const { return m_Steam != nullptr; }

private:
    IDatagramSocket* For(const Endpoint& p_To) const { return p_To.IsSteam() ? m_Steam.get() : p_To.IsRelay() ? m_Relay.get() : m_Udp.get(); }

    std::unique_ptr<IDatagramSocket> m_Udp;
    std::unique_ptr<IDatagramSocket> m_Relay;
    std::unique_ptr<IDatagramSocket> m_Steam;
    int m_Next = 0;
    double m_Arrival = -1.0;
    Endpoint m_Peer {};
};

// Resolves "host", "host:port", "a.b.c.d:port", or "steam:<SteamID64>" (a Steam friend). Uses
// p_DefaultPort when no port is given.
bool ResolveEndpoint(const std::string& p_Address, uint16_t p_DefaultPort, Endpoint& p_Out, std::string& p_Error);

// This PC's address on the local network (the one a router's port forward should point at),
// or empty if there is no network. Sends no packets.
std::string LocalLanAddress();

// This PC's Tailscale address (100.64.0.0/10), or empty when Tailscale isn't running.
std::string LocalTailscaleAddress();

} // namespace coop
