#include "coop/Connection.h"

#include <algorithm>
#include <cmath>

namespace coop {

static constexpr size_t c_HeaderSize = 2 + 2 + 2 + 8 + 1;
static constexpr size_t c_MessageHeaderMax = 1 + 1 + 2 + 2;
static constexpr uint8_t c_FlagReliable = 1;
// More packets ahead than a live connection can skip (see Receive).
static constexpr uint16_t c_ForeignJump = 1024;
static constexpr uint32_t c_AckBits = 64;
// On a lossy line: the second copy of a reliable message this long after the first, if it is no bigger than this.
static constexpr double c_SpareAfter = 0.012;
static constexpr size_t c_SpareSize = 400;

Connection::Connection(Endpoint p_Remote, uint16_t p_InitialSeq, uint16_t p_InitialReliableId) :
    m_Remote(p_Remote),
    m_LocalSeq(p_InitialSeq),
    m_NextReliableId(p_InitialReliableId),
    m_NextExpectedReliable(p_InitialReliableId) {}

bool Connection::SendReliable(MsgType p_Type, std::vector<uint8_t> p_Payload) {
    if (p_Payload.size() > kMaxMessageSize)
        return false;

    if (m_PendingReliable.size() >= kMaxPendingReliable) {
        m_Overflowed = true;
        return false;
    }

    m_PendingReliable.push_back({ m_NextReliableId++, p_Type, std::move(p_Payload) });
    return true;
}

bool Connection::SendUnreliable(MsgType p_Type, std::vector<uint8_t> p_Payload, MsgTag p_Tag) {
    if (p_Payload.size() > kMaxMessageSize) {
        ++m_Stats.unreliableDropped;
        return false;
    }

    m_UnreliableOut.push_back({ p_Type, std::move(p_Payload), p_Tag });
    return true;
}

double Connection::ResendInterval() const {
    if (m_SmoothedRtt < 0.0)
        return 0.2;

    return std::clamp(m_SmoothedRtt * 1.25 + 0.03, 0.05, 1.0);
}

void Connection::Flush(double p_Now, std::vector<std::vector<uint8_t>>& p_Out) {
    std::vector<OutMessage> s_Batch;
    size_t s_BatchBytes = c_HeaderSize;
    size_t s_PacketsBuilt = 0;

    const auto s_Push = [&](const OutMessage& p_Msg) -> bool {
        const size_t s_Size = c_MessageHeaderMax + p_Msg.payload->size();

        if (s_BatchBytes + s_Size > kMaxPacketSize || s_Batch.size() == 255) {
            if (s_PacketsBuilt == kMaxPacketsPerFlush)
                return false;

            WritePacket(s_Batch, p_Now, p_Out);
            ++s_PacketsBuilt;
            s_Batch.clear();
            s_BatchBytes = c_HeaderSize;

            if (s_PacketsBuilt == kMaxPacketsPerFlush)
                return false;
        }

        s_Batch.push_back(p_Msg);
        s_BatchBytes += s_Size;
        return true;
    };

    const double s_Resend = ResendInterval();
    const uint16_t s_WindowStart = m_PendingReliable.empty() ? m_NextReliableId : m_PendingReliable.front().id;
    bool s_Full = false;

    for (auto& s_Pending : m_PendingReliable) {
        if (s_Pending.acked)
            continue;

        // Never run further ahead than the receiver's reorder window.
        if (static_cast<uint16_t>(s_Pending.id - s_WindowStart) >= kReliableWindow)
            break;

        // Backed off per message: on a link that drops a lot, a message resent every round trip
        // only added to the load that made it drop.
        // One whose packet is known lost goes at once, and on a lossy line each a second time unasked.
        const double s_Since = p_Now - s_Pending.lastSent;
        const bool s_Spare = m_Lossy && s_Pending.sends == 1 && !s_Pending.spared && !s_Pending.lost && s_Since >= c_SpareAfter && s_Pending.payload.size() <= c_SpareSize;

        if (s_Pending.lastSent >= 0.0 && !s_Pending.lost && !s_Spare &&
            s_Since < std::min(1.0, s_Resend * (1u << std::min<uint8_t>(s_Pending.sends > 0 ? s_Pending.sends - 1 : 0, 4))))
            continue;

        if (!s_Push({ s_Pending.type, true, s_Pending.id, &s_Pending.payload })) {
            s_Full = true;
            break;
        }

        if (s_Spare)
            ++m_Stats.spares;
        else if (s_Pending.lastSent >= 0.0)
            ++m_Stats.resends;

        s_Pending.lost = false;
        s_Pending.lastSent = p_Now;

        if (s_Spare)
            s_Pending.spared = true;
        else
            s_Pending.sends = static_cast<uint8_t>(std::min(255, s_Pending.sends + 1));
    }

    // A burst bigger than one flush (a crowded mission's NPC positions, poses and the sync check in
    // one frame) goes over the next frames instead of losing its tail every time: the same NPCs'
    // poses were dropped tick after tick, and those NPCs slid.
    for (auto& s_Msg : m_UnreliableOut) {
        if (s_Msg.queuedAt < 0.0)
            s_Msg.queuedAt = p_Now;

        if (p_Now - s_Msg.queuedAt > kUnreliableHold) {
            s_Msg.sent = true; // stale: let go
            ++m_Stats.unreliableDropped;

            if (s_Msg.tag.kind)
                m_LostTags.push_back(s_Msg.tag);

            continue;
        }

        if (s_Full)
            continue;

        if (!s_Push({ s_Msg.type, false, 0, &s_Msg.payload, s_Msg.tag })) {
            s_Full = true;
            ++m_Stats.unreliableDeferred;
            continue;
        }

        s_Msg.sent = true;
    }

    const bool s_KeepAliveDue = m_LastSendTime < 0.0 || p_Now - m_LastSendTime >= 0.1;

    if (!s_Batch.empty() || (s_PacketsBuilt == 0 && (m_AckDirty || s_KeepAliveDue)))
        WritePacket(s_Batch, p_Now, p_Out);

    // Only now: the batches pointed into these payloads until written.
    std::erase_if(m_UnreliableOut, [](const QueuedUnreliable& m) { return m.sent; });

    // Never more than a few seconds' worth (a link that can't carry what we make).
    while (m_UnreliableOut.size() > 2048) {
        if (m_UnreliableOut.front().tag.kind)
            m_LostTags.push_back(m_UnreliableOut.front().tag);

        m_UnreliableOut.pop_front();
        ++m_Stats.unreliableDropped;
    }
}

void Connection::WritePacket(
    const std::vector<OutMessage>& p_Messages, double p_Now, std::vector<std::vector<uint8_t>>& p_Out
) {
    ByteWriter s_Writer;
    const uint16_t s_Seq = m_LocalSeq++;

    s_Writer.U16(kPacketMagic);
    s_Writer.U16(s_Seq);
    // Nothing received yet: an ack the other end can't take for one of its packets. Sent as 0, it
    // acked their packet 0 before it came: the host's Welcome travels in its first packet, and
    // when that one was lost it was never sent again ("No answer from the host", a join or a
    // reconnect stuck; a few joins in a hundred on a link losing 3%). Their sequence numbers start
    // at 0 and a connection times out long before it could have sent 32768 packets.
    s_Writer.U16(m_HasRemoteSeq ? m_RemoteSeq : static_cast<uint16_t>(0x8000));
    s_Writer.U64(m_HasRemoteSeq ? m_RecvBits : 0);
    s_Writer.U8(static_cast<uint8_t>(p_Messages.size()));

    auto& s_Sent = m_SentPackets[s_Seq % m_SentPackets.size()];

    // (One this old never answered for: its tags are not left waiting.)
    if (s_Sent.valid && !s_Sent.acked && !s_Sent.lost)
        OnPacketLost(s_Sent);

    s_Sent.seq = s_Seq;
    s_Sent.valid = true;
    s_Sent.acked = false;
    s_Sent.lost = false;
    s_Sent.tags.clear();
    s_Sent.sendTime = p_Now;
    s_Sent.reliableIds.clear();

    for (const auto& s_Msg : p_Messages) {
        s_Writer.U8(static_cast<uint8_t>(s_Msg.type));
        s_Writer.U8(s_Msg.reliable ? c_FlagReliable : 0);

        if (s_Msg.reliable) {
            s_Writer.U16(s_Msg.reliableId);
            s_Sent.reliableIds.push_back(s_Msg.reliableId);
        }

        if (s_Msg.tag.kind)
            s_Sent.tags.push_back(s_Msg.tag);

        s_Writer.U16(static_cast<uint16_t>(s_Msg.payload->size()));
        s_Writer.Raw(s_Msg.payload->data(), s_Msg.payload->size());
    }

    m_Stats.bytesSent += s_Writer.Size();
    ++m_Stats.packetsSent;
    m_LastSendTime = p_Now;
    m_AckDirty = false;

    p_Out.push_back(std::move(s_Writer.Data()));
}

bool Connection::IsPacket(const uint8_t* p_Data, size_t p_Size) {
    return p_Size >= c_HeaderSize && p_Size <= kMaxPacketSize && p_Data[0] == (kPacketMagic & 0xFF) &&
        p_Data[1] == (kPacketMagic >> 8);
}

bool Connection::PacketSeq(const uint8_t* p_Data, size_t p_Size, uint16_t& p_Seq) {
    if (!IsPacket(p_Data, p_Size))
        return false;

    p_Seq = static_cast<uint16_t>(p_Data[2] | (p_Data[3] << 8));
    return true;
}

bool Connection::Receive(const uint8_t* p_Data, size_t p_Size, double p_Now) {
    if (!IsPacket(p_Data, p_Size)) {
        ++m_Stats.packetsMalformed;
        return false;
    }

    ByteReader s_Reader(p_Data, p_Size);
    uint16_t s_Magic, s_Seq, s_Ack;
    uint64_t s_AckBits;
    uint8_t s_Count;

    s_Reader.U16(s_Magic);
    s_Reader.U16(s_Seq);
    s_Reader.U16(s_Ack);
    s_Reader.U64(s_AckBits);
    s_Reader.U8(s_Count);

    // Parse every message before acting on any, so a malformed packet changes nothing.
    struct Parsed {
        MsgType type;
        bool reliable;
        uint16_t id;
        const uint8_t* data;
        uint16_t size;
    };

    std::vector<Parsed> s_Messages;
    s_Messages.reserve(s_Count);

    for (uint8_t i = 0; i < s_Count; ++i) {
        uint8_t s_Type, s_Flags;
        uint16_t s_Id = 0, s_Len;

        if (!s_Reader.U8(s_Type) || !s_Reader.U8(s_Flags))
            break;

        if (s_Type == 0 || s_Type >= static_cast<uint8_t>(MsgType::Count) || (s_Flags & ~c_FlagReliable)) {
            s_Reader.Fail();
            break;
        }

        const bool s_Reliable = (s_Flags & c_FlagReliable) != 0;

        if (s_Reliable && !s_Reader.U16(s_Id))
            break;

        if (!s_Reader.U16(s_Len) || s_Len > kMaxMessageSize)
            break;

        const uint8_t* s_Payload = s_Reader.Cursor();

        if (!s_Reader.Skip(s_Len))
            break;

        s_Messages.push_back({ static_cast<MsgType>(s_Type), s_Reliable, s_Id, s_Payload, s_Len });
    }

    if (!s_Reader.AtEnd() || s_Messages.size() != s_Count) {
        ++m_Stats.packetsMalformed;
        return false;
    }

    // An answer to a packet we never sent: another connection's, from the same address (an old
    // one's packet still on its way). Taken, it moved this connection's count ahead of every
    // packet the partner's new connection sent, and those all read as old duplicates from then
    // on (a soak session's find). Our numbers go up by one a packet, so the packet it names must
    // be one of the last we sent.
    if (m_Stats.packetsSent > 0 && !(s_Ack == 0x8000 && s_AckBits == 0)) {
        const uint16_t s_Behind = static_cast<uint16_t>(static_cast<uint16_t>(m_LocalSeq - 1) - s_Ack);

        if (s_Behind >= 0x8000 || s_Behind >= m_Stats.packetsSent) {
            ++m_Stats.packetsMalformed;
            return false;
        }
    }

    // Not an answer to us (see RequireAnswer): another connection's, from the same address.
    if (!m_HasRemoteSeq && m_RequireAnswer && !(s_Ack == 0x8000 && s_AckBits == 0)) {
        bool s_Ours = false;

        for (uint32_t i = 0; i <= c_AckBits && !s_Ours; ++i) {
            if (i > 0 && !(s_AckBits & (1ull << (i - 1))))
                continue;

            const uint16_t s_Acked = static_cast<uint16_t>(s_Ack - i);
            const auto& s_Sent = m_SentPackets[s_Acked % m_SentPackets.size()];
            s_Ours = s_Sent.valid && s_Sent.seq == s_Acked;
        }

        if (!s_Ours) {
            ++m_Stats.packetsMalformed;
            return false;
        }
    }

    // A packet far ahead of what this connection has been getting, while it has been getting them
    // just now: one of an earlier connection from the same address (Steam's is always the same),
    // still on its way when this one started. Taken, it moved this connection's count thousands
    // ahead, and every packet of the real one read as an old duplicate from then on: the rejoined
    // client's "ready" never came and the host never took it back into the mission (a soak
    // session's find). A gap that long in one connection is over 10 s of lost packets (it would
    // have timed out); after a quiet spell (our own freeze) one is still taken.
    if (m_HasRemoteSeq && SeqGreater(s_Seq, m_RemoteSeq) && static_cast<uint16_t>(s_Seq - m_RemoteSeq) > c_ForeignJump &&
        p_Now - m_LastReceiveTime < 1.0) {
        ++m_Stats.packetsMalformed;
        return false;
    }

    m_Stats.bytesReceived += p_Size;
    ++m_Stats.packetsReceived;
    m_LastReceiveTime = std::max(m_LastReceiveTime, p_Now);

    // Track the remote's sequence numbers for our acks, and spot duplicates and stale packets.
    bool s_IsNewest = false;
    bool s_IsDuplicate = false;

    if (!m_HasRemoteSeq) {
        m_HasRemoteSeq = true;
        m_RemoteSeq = s_Seq;
        m_RecvBits = 0;
        s_IsNewest = true;
        CountArrival(1);
    }
    else if (SeqGreater(s_Seq, m_RemoteSeq)) {
        const uint16_t s_Shift = static_cast<uint16_t>(s_Seq - m_RemoteSeq);
        CountArrival(s_Shift);

        if (s_Shift > c_AckBits)
            m_RecvBits = 0;
        else if (s_Shift == c_AckBits)
            m_RecvBits = 1ull << (c_AckBits - 1);
        else
            m_RecvBits = (m_RecvBits << s_Shift) | (1ull << (s_Shift - 1));

        m_RemoteSeq = s_Seq;
        s_IsNewest = true;
    }
    else {
        const uint16_t s_Diff = static_cast<uint16_t>(m_RemoteSeq - s_Seq);

        if (s_Diff == 0 || s_Diff > c_AckBits) {
            s_IsDuplicate = true;
        }
        else {
            const uint64_t s_Bit = 1ull << (s_Diff - 1);

            if (m_RecvBits & s_Bit)
                s_IsDuplicate = true;
            else {
                m_RecvBits |= s_Bit;
                CountArrival(0); // late, but it came: counted when the gap was
            }
        }
    }

    ProcessAcks(s_Ack, s_AckBits, p_Now);

    if (s_IsDuplicate)
        return true;

    m_AckDirty = true;

    for (const auto& s_Msg : s_Messages) {
        std::vector<uint8_t> s_Payload(s_Msg.data, s_Msg.data + s_Msg.size);

        if (s_Msg.reliable)
            DeliverReliable(s_Msg.id, s_Msg.type, std::move(s_Payload));
        // A packet overtaken by a newer one used to lose all its unreliable messages: with
        // several packets in a frame (a crowd's poses) networks often swap two, and half of some
        // NPCs' poses never arrived (they flicked between their pose and their own legs).
        else {
            m_Stats.unreliableLate += s_IsNewest ? 0 : 1;
            m_Inbox.push_back({ s_Msg.type, std::move(s_Payload), !s_IsNewest });
        }
    }

    return true;
}

void Connection::ProcessAcks(uint16_t p_Ack, uint64_t p_AckBits, double p_Now) {
    for (uint32_t i = 0; i <= c_AckBits; ++i) {
        if (i > 0 && !(p_AckBits & (1ull << (i - 1))))
            continue;

        const uint16_t s_Seq = static_cast<uint16_t>(p_Ack - i);
        auto& s_Sent = m_SentPackets[s_Seq % m_SentPackets.size()];

        if (s_Sent.valid && s_Sent.seq == s_Seq && !s_Sent.acked)
            OnPacketAcked(s_Sent, p_Now, i == 0);
    }

    // The packets just behind it the partner still hasn't got: lost. Looked at once each, in order. (Never past
    // what the ack's bits reach back to: after a long silence of theirs nothing is known about older ones.)
    // (Only by an ack of a packet we sent: "nothing yet", the first ones, is a number too, and taken for one it
    // hid every loss until the count had passed it: half of all connections.)
    const auto& s_Newest = m_SentPackets[p_Ack % m_SentPackets.size()];

    if (const uint16_t s_To = static_cast<uint16_t>(p_Ack - kLostAfter);
        s_Newest.valid && s_Newest.seq == p_Ack && (!m_HaveLostLooked || SeqGreater(s_To, m_LostLooked))) {
        uint16_t s_From = m_HaveLostLooked ? static_cast<uint16_t>(m_LostLooked + 1) : static_cast<uint16_t>(p_Ack - c_AckBits);

        if (static_cast<uint16_t>(p_Ack - s_From) > c_AckBits)
            s_From = static_cast<uint16_t>(p_Ack - c_AckBits);

        // And not before the ones behind it have had the time packets differ by on this line: where each takes its
        // own, many overtake each other.
        const double s_Before = s_Newest.sendTime - 0.008 - std::min(m_RttDeviation * 2.0, 0.1);
        uint16_t s_Looked = static_cast<uint16_t>(s_From - 1);

        for (uint16_t s_Seq = s_From; !SeqGreater(s_Seq, s_To); ++s_Seq) {
            auto& s_Sent = m_SentPackets[s_Seq % m_SentPackets.size()];

            if (!s_Sent.valid || s_Sent.seq != s_Seq) {
                s_Looked = s_Seq;
                continue;
            }

            if (!s_Sent.acked && s_Sent.sendTime > s_Before)
                break;

            s_Looked = s_Seq;

            ++m_OutSeen;

            if (!s_Sent.acked && !s_Sent.lost) {
                ++m_OutLost;
                ++m_Stats.packetsLost;
                OnPacketLost(s_Sent);
            }
        }

        m_LostLooked = s_Looked;
        m_HaveLostLooked = true;

        if (m_OutSeen >= 200) {
            m_Stats.outLossPercent = m_Stats.outLossPercent * 0.6 + 100.0 * m_OutLost / m_OutSeen * 0.4;
            m_OutSeen = m_OutLost = 0;
        }
    }

    while (!m_PendingReliable.empty() && m_PendingReliable.front().acked)
        m_PendingReliable.pop_front();
}

void Connection::OnPacketAcked(SentPacket& p_Packet, double p_Now, bool p_Direct) {
    p_Packet.acked = true;
    m_ArrivedTags.insert(m_ArrivedTags.end(), p_Packet.tags.begin(), p_Packet.tags.end());
    p_Packet.tags.clear();

    // Every acked packet times the round trip, also those acked only in the bits (up to a send
    // interval late): playback's delay is tuned on this estimate, and timing only the newest acks
    // (tried in 0.13.95) let NPCs drift past the chaos test's limit.
    const double s_Sample = p_Now - p_Packet.sendTime;

    if (m_SmoothedRtt >= 0.0)
        m_RttDeviation = m_RttDeviation * 0.9 + std::fabs(s_Sample - m_SmoothedRtt) * 0.1;

    m_SmoothedRtt = m_SmoothedRtt < 0.0 ? s_Sample : m_SmoothedRtt * 0.9 + s_Sample * 0.1;

    // The ping: the packet the partner's ack names (acked as soon as it came), a spike counted
    // less than a drop so one late frame doesn't jump the number on screen.
    if (p_Direct)
        m_Ping = m_Ping < 0.0 ? s_Sample : m_Ping + (s_Sample - m_Ping) * (s_Sample < m_Ping ? 0.2 : 0.08);

    if (p_Packet.reliableIds.empty() || m_PendingReliable.empty())
        return;

    const uint16_t s_Front = m_PendingReliable.front().id;

    for (const uint16_t s_Id : p_Packet.reliableIds) {
        const uint16_t s_Index = static_cast<uint16_t>(s_Id - s_Front);

        if (s_Index < m_PendingReliable.size() && m_PendingReliable[s_Index].id == s_Id)
            m_PendingReliable[s_Index].acked = true;
    }
}

void Connection::OnPacketLost(SentPacket& p_Packet) {
    p_Packet.lost = true;
    m_LostTags.insert(m_LostTags.end(), p_Packet.tags.begin(), p_Packet.tags.end());
    p_Packet.tags.clear();

    if (p_Packet.reliableIds.empty() || m_PendingReliable.empty())
        return;

    const uint16_t s_Front = m_PendingReliable.front().id;

    for (const uint16_t s_Id : p_Packet.reliableIds) {
        const uint16_t s_Index = static_cast<uint16_t>(s_Id - s_Front);

        // (Not one sent again since: that packet may still come.)
        if (s_Index < m_PendingReliable.size() && m_PendingReliable[s_Index].id == s_Id && !m_PendingReliable[s_Index].acked &&
            m_PendingReliable[s_Index].lastSent <= p_Packet.sendTime)
            m_PendingReliable[s_Index].lost = true;
    }
}

void Connection::DeliverReliable(uint16_t p_Id, MsgType p_Type, std::vector<uint8_t> p_Payload) {
    const uint16_t s_Ahead = static_cast<uint16_t>(p_Id - m_NextExpectedReliable);

    // Already delivered, or too far ahead to be legitimate.
    if (s_Ahead >= kReliableWindow)
        return;

    if (s_Ahead > 0) {
        m_ReliableBuffer.try_emplace(p_Id, Message { p_Type, std::move(p_Payload) });
        return;
    }

    m_Inbox.push_back({ p_Type, std::move(p_Payload) });
    m_DeliveredReliable = true;
    ++m_NextExpectedReliable;

    for (auto s_It = m_ReliableBuffer.find(m_NextExpectedReliable); s_It != m_ReliableBuffer.end();
         s_It = m_ReliableBuffer.find(m_NextExpectedReliable)) {
        m_Inbox.push_back(std::move(s_It->second));
        m_ReliableBuffer.erase(s_It);
        ++m_NextExpectedReliable;
    }
}

bool Connection::PopMessage(Message& p_Out) {
    if (m_Inbox.empty())
        return false;

    p_Out = std::move(m_Inbox.front());
    m_Inbox.pop_front();
    return true;
}

// Every 100 packets that should have come, the share that did, smoothed over a few windows. A
// gap of more than 32 (the partner's game stalled, or a burst lost) counts as at most 32.
void Connection::CountArrival(uint32_t p_Expected) {
    m_LossExpected += std::min<uint32_t>(p_Expected, 32);
    ++m_LossReceived;

    if (m_LossExpected < 100)
        return;

    const double s_Loss = 100.0 * (1.0 - std::min(1.0, static_cast<double>(m_LossReceived) / m_LossExpected));
    m_Stats.lossPercent = m_LossKnown ? m_Stats.lossPercent * 0.6 + s_Loss * 0.4 : s_Loss;
    m_LossKnown = true;
    m_LossExpected = m_LossReceived = 0;
}

ConnectionStats Connection::Stats() const {
    ConnectionStats s_Stats = m_Stats;
    s_Stats.rttMs = m_SmoothedRtt < 0.0 ? 0.0 : m_SmoothedRtt * 1000.0;
    s_Stats.pingMs = m_Ping < 0.0 ? s_Stats.rttMs : std::min(m_Ping * 1000.0, s_Stats.rttMs);
    s_Stats.jitterMs = m_RttDeviation * 1000.0;
    s_Stats.reliablePending = m_PendingReliable.size();
    return s_Stats;
}

} // namespace coop
