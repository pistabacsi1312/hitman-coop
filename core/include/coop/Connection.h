#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <utility>
#include <vector>

#include "Protocol.h"
#include "Socket.h"

namespace coop {

// Packet layout (little endian):
//   u16 magic, u16 seq, u16 ack, u64 ackBits, u8 messageCount,
//   then per message: u8 type, u8 flags, [u16 reliableId if flags & 1], u16 length, payload.
// Reliable messages are resent until a packet carrying them is acked, and delivered in order.
// Unreliable messages are sent once and delivered only from packets newer than any seen before.
// (64 ack bits since protocol 21: after a slow frame more than 33 packets are read at once, and those
// beyond the bits were taken for lost and sent again.)
constexpr uint16_t kPacketMagic = 0x4348;

struct Message {
    MsgType type = MsgType::Hello;
    std::vector<uint8_t> payload;
    // Unreliable, in a packet that came after a newer one (overtaken on the way). Streams with
    // their own timestamps (positions, poses) still use it; state that has none drops it.
    bool late = false;
};

// What a sender wants to know the fate of (see Connection::SendUnreliable).
struct MsgTag {
    uint8_t kind = 0; // 0: nothing
    uint64_t value = 0;
};

struct ConnectionStats {
    // Round trip of every acked packet, including those acked only later in a batch: playback's
    // delay is tuned on it (it covers how late the partner's acks can come).
    double rttMs = 0.0;
    // The link's own round trip ("ping"): only packets the partner acked straight away. What players
    // see; rttMs is up to the partner's send interval higher (players read it as "double ping").
    double pingMs = 0.0;
    uint64_t packetsSent = 0;
    uint64_t packetsReceived = 0;
    uint64_t packetsMalformed = 0;
    uint64_t resends = 0;
    uint64_t spares = 0;      // reliable messages sent a second time to be on the safe side (see SetLossy)
    uint64_t packetsLost = 0; // of ours, by the partner's acks
    uint64_t bytesSent = 0;
    uint64_t bytesReceived = 0;
    uint64_t unreliableDropped = 0;
    uint64_t unreliableDeferred = 0; // didn't fit a flush, sent with the next
    uint64_t unreliableLate = 0;     // ours received in a packet overtaken by a newer one (still delivered, marked late)
    size_t reliablePending = 0;
    // Of the partner's packets, the share that never arrived (recent, smoothed), and how much the
    // round trip varies.
    double lossPercent = 0.0;
    double jitterMs = 0.0;
    double outLossPercent = 0.0; // the same of ours, by the partner's acks
};

class Connection {
public:
    static constexpr uint16_t kReliableWindow = 1024;
    static constexpr size_t kMaxPendingReliable = 8192;
    static constexpr size_t kMaxPacketsPerFlush = 16;
    static constexpr double kUnreliableHold = 0.25;
    // A packet of ours the partner hasn't got while it got this many sent after it: lost (sooner known than
    // by waiting for it; networks swap neighbours now and then).
    static constexpr uint16_t kLostAfter = 4;

    explicit Connection(Endpoint p_Remote, uint16_t p_InitialSeq = 0, uint16_t p_InitialReliableId = 0);

    // Returns false if the payload is too large to ever send.
    bool SendReliable(MsgType p_Type, std::vector<uint8_t> p_Payload);
    // p_Tag: told back once the packet it went in has come (TakeArrived) or was lost (TakeLost).
    bool SendUnreliable(MsgType p_Type, std::vector<uint8_t> p_Payload, MsgTag p_Tag = {});
    std::vector<MsgTag> TakeArrived() { return std::exchange(m_ArrivedTags, {}); }
    std::vector<MsgTag> TakeLost() { return std::exchange(m_LostTags, {}); }

    // On a line that loses packets a door or a kill waited for the loss to be noticed and the answer to come
    // back: over a tenth of a second far away. There each reliable message goes a second time a moment later,
    // unasked (they are small, and come once in a while).
    void SetLossy(bool p_Lossy) { m_Lossy = p_Lossy; }

    // Builds the datagrams that should go out now.
    void Flush(double p_Now, std::vector<std::vector<uint8_t>>& p_Out);

    // Processes one datagram from the remote. Returns false if it was malformed (and ignored).
    bool Receive(const uint8_t* p_Data, size_t p_Size, double p_Now);

    bool PopMessage(Message& p_Out);

    const Endpoint& Remote() const { return m_Remote; }
    double LastReceiveTime() const { return m_LastReceiveTime; }
    bool HasReceived() const { return m_HasRemoteSeq; }
    // The joining side: the first packet taken must answer ours (ack one of the packets this
    // connection sent), or carry no ack at all (a refusal from a connection made just for it).
    // Over Steam both ends keep one address, and the host's answers to an earlier try of ours
    // reached this one: it took them for its own, and nothing the host sent from then on counted.
    void RequireAnswer() { m_RequireAnswer = true; }
    // The newest packet number the partner sent on this connection (when HasReceived).
    uint16_t RemoteSeq() const { return m_RemoteSeq; }
    // A packet's own number, read from its header (false: not a packet).
    static bool PacketSeq(const uint8_t* p_Data, size_t p_Size, uint16_t& p_Seq);
    // The number the next packet sent will carry (see Session::SendReconnectKick).
    uint16_t NextLocalSeq() const { return m_LocalSeq; }
    // A reliable message was delivered in order: the other end started this connection with us
    // (its first reliable message, a Hello, came), not one it began with someone before.
    bool HasDeliveredReliable() const { return m_DeliveredReliable; }
    bool Overflowed() const { return m_Overflowed; }
    ConnectionStats Stats() const;

    // Cheap check that a datagram carries our magic and a full header.
    static bool IsPacket(const uint8_t* p_Data, size_t p_Size);

private:
    struct PendingReliable {
        uint16_t id;
        MsgType type;
        std::vector<uint8_t> payload;
        double lastSent = -1.0;
        uint8_t sends = 0; // each resend waits twice as long as the last (up to 1 s)
        bool lost = false;   // the packet it went in was lost: again at once
        bool spared = false; // its second copy has gone (see SetLossy)
        bool acked = false;
    };

    struct SentPacket {
        uint16_t seq = 0;
        bool valid = false;
        bool acked = false;
        bool lost = false;
        double sendTime = 0.0;
        std::vector<uint16_t> reliableIds;
        std::vector<MsgTag> tags;
    };

    struct OutMessage {
        MsgType type;
        bool reliable;
        uint16_t reliableId;
        const std::vector<uint8_t>* payload;
        MsgTag tag {};
    };

    void ProcessAcks(uint16_t p_Ack, uint64_t p_AckBits, double p_Now);
    void OnPacketLost(SentPacket& p_Packet);
    void OnPacketAcked(SentPacket& p_Packet, double p_Now, bool p_Direct);
    void DeliverReliable(uint16_t p_Id, MsgType p_Type, std::vector<uint8_t> p_Payload);
    double ResendInterval() const;
    void WritePacket(const std::vector<OutMessage>& p_Messages, double p_Now, std::vector<std::vector<uint8_t>>& p_Out);

    Endpoint m_Remote;

    uint16_t m_LocalSeq;
    std::array<SentPacket, 1024> m_SentPackets {};

    bool m_HasRemoteSeq = false;
    bool m_RequireAnswer = false;
    uint16_t m_RemoteSeq = 0;
    uint64_t m_RecvBits = 0;
    bool m_AckDirty = false;

    uint16_t m_NextReliableId;
    std::deque<PendingReliable> m_PendingReliable;

    uint16_t m_NextExpectedReliable;
    bool m_DeliveredReliable = false;
    std::map<uint16_t, Message> m_ReliableBuffer;

    // Unreliable messages waiting to go. One that doesn't fit this flush (kMaxPacketsPerFlush) goes
    // with the next, unless it is older than kUnreliableHold by then (stale: dropped).
    struct QueuedUnreliable {
        MsgType type;
        std::vector<uint8_t> payload;
        MsgTag tag {};
        double queuedAt = -1.0;
        bool sent = false;
    };
    std::deque<QueuedUnreliable> m_UnreliableOut;
    std::deque<Message> m_Inbox;
    std::vector<MsgTag> m_ArrivedTags, m_LostTags;
    bool m_Lossy = false;
    // Up to where our packets have been looked at for losses, and our own loss (smoothed, like the partner's).
    uint16_t m_LostLooked = 0;
    bool m_HaveLostLooked = false;
    uint32_t m_OutSeen = 0, m_OutLost = 0;

    double m_LastSendTime = -1.0;
    double m_LastReceiveTime = 0.0;
    double m_SmoothedRtt = -1.0;
    double m_RttDeviation = 0.0;
    double m_Ping = -1.0;
    bool m_Overflowed = false;
    // Loss: the partner's sequence numbers seen against those that should have come, by windows.
    uint32_t m_LossExpected = 0;
    uint32_t m_LossReceived = 0;
    bool m_LossKnown = false;
    void CountArrival(uint32_t p_Expected);

    ConnectionStats m_Stats;
};

// True if a is newer than b with 16-bit wraparound.
inline bool SeqGreater(uint16_t a, uint16_t b) {
    return ((a > b) && (a - b <= 32768)) || ((a < b) && (b - a > 32768));
}

} // namespace coop
