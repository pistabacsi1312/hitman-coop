#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <utility>

#include "Math.h"
#include "PoseMath.h"

namespace coop {

// Where something is p_Past seconds after b, the last we know of it, a having been p_Span before that: on the
// way it was going, less and less so (it eases out over p_Reach). A skeleton just keeps its last pose.
inline void CarryOn(const Transform& a, const Transform& b, double p_Span, double p_Past, double p_Reach, Transform& p_Out) {
    p_Out = b;

    if (p_Span < 0.004 || p_Span > 0.15 || p_Reach <= 0.0)
        return;

    const Vec3 s_Step = b.pos - a.pos;

    // (Faster than anyone runs: put somewhere else, not on its way there.)
    if (Length(s_Step) > 12.0 * p_Span)
        return;

    p_Out.pos = b.pos + s_Step * static_cast<float>(p_Reach * (1.0 - std::exp(-p_Past / p_Reach)) / p_Span);
}

inline void CarryOn(const Pose&, const Pose& b, double, double, double, Pose& p_Out) { p_Out = b; }

// The packets came after all, and what was shown meanwhile was a little off from where it really went: from there
// back onto the way over a moment, not in one frame. p_Shown is what was shown at a time the way itself says p_Was for.
// Returns for how long, s (0: too far apart to be the same way, it was put somewhere else).
inline double Rejoin(const Transform& p_Shown, const Transform& p_Was, Transform& p_Off) {
    p_Off = p_Shown;
    p_Off.pos = p_Shown.pos - p_Was.pos;
    const double s_Off = Length(p_Off.pos);
    return s_Off > 2.0 ? 0.0 : std::clamp(s_Off / 6.0, 0.05, 0.15);
}
inline void Rejoining(const Transform& p_Off, double p_Left, Transform& p_Out) {
    p_Out.pos = p_Out.pos + p_Off.pos * static_cast<float>(p_Left);
    p_Out.rot = Nlerp(p_Out.rot, p_Off.rot, static_cast<float>(p_Left));
}
inline double Rejoin(const Pose&, const Pose&, Pose&) { return 0.0; }
inline void Rejoining(const Pose&, double, Pose&) {}

// Buffers timestamped values (transforms, poses) and plays them back a delay behind real time, so
// the remote avatar moves smoothly between snapshots and through small gaps. The delay can
// follow the link (Retarget with Wanted()): just over the longest send interval lately plus the
// lateness seen lately, so a good link plays back with little lag and a jittery one doesn't stall.
// T needs LerpInto(const T&, const T&, float, T&), CarryOn, Rejoin and Rejoining overloads.
template <class T>
class TimedBuffer {
public:
    explicit TimedBuffer(double p_Delay = 0.1, size_t p_Capacity = 64) : m_Delay(p_Delay), m_Capacity(p_Capacity) {}

    // p_SenderStamp is the sender's clock (milliseconds, unless SetStamps says otherwise). Playback follows the sender's timeline, offset by the
    // smallest recently seen (receive - send) gap, so network jitter doesn't cause stalls and jumps.
    // p_ReceiveTime: when it came off the line (not when this game got round to reading it: a frame of
    // ours that took long made everything that came meanwhile look late, sync fix 29).
    void Push(double p_ReceiveTime, uint32_t p_SenderStamp, const T& p_Value) {
        double s_SenderTime;

        if (!m_HasLast) {
            s_SenderTime = p_SenderStamp / m_StampsPerSecond;
        }
        else {
            // Unwrap the 32-bit clock; drop anything older than what we have.
            const int32_t s_Delta = static_cast<int32_t>(p_SenderStamp - m_LastStamp);

            if (s_Delta <= 0)
                return;

            s_SenderTime = m_LastSenderTime + s_Delta / m_StampsPerSecond;
        }

        // A stream sent only on change (NPCs): a gap this long means the value stood still. It is
        // held until just before the new one, so playback doesn't creep from the old value across
        // the whole gap (puppets started gliding off up to 2 s before the NPC really walked).
        const double s_HoldGap = m_HoldRounds > 0.0 ? std::clamp(m_Interval * m_HoldRounds, 0.06, m_HoldGap) : m_HoldGap;

        if (m_HoldGap > 0.0 && !m_Snapshots.empty() && s_SenderTime - m_Snapshots.back().senderTime > s_HoldGap) {
            const double s_Step = std::clamp(m_Interval, 1.0 / 60.0, m_HoldGap * 0.5);
            const T s_Held = m_Snapshots.back().value;
            Add(s_SenderTime - s_Step, s_Held);
        }

        // Playback had come past the newest there was and stood, or was carried on (Sample sees to that one): from
        // what it shows now on to the new one, not as if it had been on its way there all along, which was a jump.
        if (m_HasSampled && !m_Snapshots.empty() && m_LastTarget > m_Snapshots.back().senderTime + 0.001) {
            if (m_Carry > 0.0)
                m_Rejoin = true;
            else if (m_LastTarget < s_SenderTime - 0.001) {
                const T s_Shown = m_Snapshots.back().value;
                Add(m_LastTarget, s_Shown);
            }
        }

        m_HasLast = true;
        m_LastStamp = p_SenderStamp;
        m_LastSenderTime = s_SenderTime;
        Add(s_SenderTime, p_Value);

        while (m_Snapshots.size() > m_Capacity)
            DropOldest();

        const double s_Offset = p_ReceiveTime - s_SenderTime;
        m_Offsets.push_back(s_Offset);

        if (m_Offsets.size() > c_Offsets) {
            const bool s_WasLeast = m_Offsets.front() <= m_LeastOffset;
            m_Offsets.pop_front();

            if (s_WasLeast)
                m_LeastOffset = *std::min_element(m_Offsets.begin(), m_Offsets.end());
        }

        m_LeastOffset = m_Offsets.size() == 1 ? s_Offset : std::min(m_LeastOffset, s_Offset);

        // How late this one came against the quickest lately; held for a few seconds (fading), so a link that
        // bunches up now and then keeps enough delay meanwhile. One odd one counts half (what it is short of
        // is carried over, see SetCarry); if it goes on, all of it.
        if (m_HasReceive) {
            const double s_Late = std::min(s_Offset - m_LeastOffset, 1.0);
            const double s_Gap = std::max(0.0, p_ReceiveTime - m_LastReceive);
            m_Late *= std::exp(-s_Gap / c_LateMemory);

            if (s_Late > m_Late)
                m_Late += (s_Late - m_Late) * (m_Carry > 0.0 ? 0.5 : 0.8);

            NoteInterval(s_SenderTime - m_PrevSenderTime);
        }

        m_HasReceive = true;
        m_LastReceive = std::max(m_LastReceive, p_ReceiveTime);
        m_PrevSenderTime = s_SenderTime;
    }

    // The delay this stream needs: its longest send interval lately, the lateness seen lately and a little margin.
    double Wanted(double p_Min, double p_Max) const {
        return std::clamp(std::max(m_Interval * 1.1, m_LongInterval) + m_Late + m_Margin, p_Min, p_Max);
    }

    // The delay to play back at from now on, reached gradually (at most 10% faster or slower than
    // real time, a small way at 3%), so a change never shows as a jump. Before the first Sample: at once.
    void Retarget(double p_Delay) {
        if (!m_HasSampled)
            m_Delay = p_Delay;

        // (Not after every breath of the line: each change is one of speed.)
        if (!m_HasSampled || p_Delay > m_TargetDelay || p_Delay < m_TargetDelay - 0.005)
            m_TargetDelay = p_Delay;
    }
    void SetStamps(double p_PerSecond) { m_StampsPerSecond = p_PerSecond; }
    // For streams sent only when the value changes: gaps longer than this are held still (0: off).
    // p_Rounds: or than this many of its send intervals, if that is shorter: for a stream whose first news of a move
    // can be a big one (a skeleton).
    void SetHoldGap(double p_Gap, double p_Rounds = 0.0) {
        m_HoldGap = p_Gap;
        m_HoldRounds = p_Rounds;
    }
    // For streams sent all the time: when the next value is late, it goes on the way it was going for about this
    // long (easing out) instead of stopping dead (0: off).
    void SetCarry(double p_Seconds) { m_Carry = p_Seconds; }
    double Delay() const { return m_Delay; }
    // How late values come on this link and how often this stream is likely sent, for one that begins (it would
    // find out by stalling).
    double Lateness() const { return m_Late; }
    void Expect(double p_Late, double p_Interval) {
        if (m_HasLast)
            return;

        m_Late = p_Late;
        m_Interval = p_Interval;
    }
    // Room to spare: a little more for what is watched in numbers and not steered by anyone (NPCs).
    void SetMargin(double p_Seconds) { m_Margin = p_Seconds; }

    // False until the first snapshot arrives. Call once per frame with increasing p_Now.
    bool Sample(double p_Now, T& p_Out) {
        if (m_Snapshots.empty())
            return false;

        if (!m_HasApplied) {
            m_AppliedOffset = m_LeastOffset;
            m_HasApplied = true;
        }
        else {
            // Play back at most 10% faster or slower than real time while converging.
            const double s_Pace = std::clamp(std::fabs(m_LeastOffset - m_AppliedOffset) * 4.0, 0.01, 0.1);
            const double s_MaxStep = std::max(0.0, p_Now - m_LastSampleTime) * s_Pace;
            m_AppliedOffset += std::clamp(m_LeastOffset - m_AppliedOffset, -s_MaxStep, s_MaxStep);
        }

        if (m_TargetDelay > 0.0 && m_HasSampled) {
            const double s_Pace = std::clamp(std::fabs(m_TargetDelay - m_Delay) * 4.0, 0.03, 0.1);
            const double s_MaxStep = std::max(0.0, p_Now - m_LastSampleTime) * s_Pace;
            m_Delay += std::clamp(m_TargetDelay - m_Delay, -s_MaxStep, s_MaxStep);
        }

        m_HasSampled = true;
        m_LastSampleTime = p_Now;
        const double s_Target = p_Now - m_AppliedOffset - m_Delay;

        if (std::exchange(m_Rejoin, false)) {
            T s_Was;
            ValueAt(m_LastTarget, s_Was);
            m_RejoinFor = Rejoin(m_Shown, s_Was, m_Off);
            m_RejoinAt = m_LastTarget;
        }

        m_LastTarget = s_Target;

        // What lies behind what is shown now is never shown again: a crowd's skeletons kept 64 deep were
        // 20 MB, moved through the processor's cache every frame.
        while (m_Snapshots.size() > 2 && m_Snapshots[1].senderTime < s_Target)
            DropOldest();

        ValueAt(s_Target, p_Out);

        if (m_RejoinFor > 0.0) {
            const double s_Left = std::exp(-std::max(0.0, s_Target - m_RejoinAt) / m_RejoinFor);

            if (s_Left > 0.005)
                Rejoining(m_Off, s_Left, p_Out);
            else
                m_RejoinFor = 0.0;
        }

        if (m_Carry > 0.0)
            m_Shown = p_Out;

        return true;
    }

    void Clear() {
        m_Snapshots.clear();
        m_Offsets.clear();
        m_HasLast = false;
        m_HasApplied = false;
        m_HasSampled = false;
        m_HasReceive = false;
        m_TargetDelay = 0.0;
        m_Late = m_LongInterval = 0.0;
        m_LongRun = 0;
        m_Rejoin = false;
        m_RejoinFor = 0.0;
    }

    bool Empty() const { return m_Snapshots.empty(); }
    size_t Kept() const { return m_Snapshots.size(); }

private:
    struct Snapshot {
        double senderTime; // seconds, unwrapped
        T value;
    };

    static constexpr size_t c_Offsets = 64;
    static constexpr double c_LateMemory = 4.0;     // seconds for a late burst to fade by e
    static constexpr double c_IntervalMemory = 1.5; // the same for a long send interval

    // What the snapshots say for a moment of the sender's clock.
    void ValueAt(double p_Target, T& p_Out) const {
        if (p_Target <= m_Snapshots.front().senderTime) {
            p_Out = m_Snapshots.front().value;
            return;
        }

        for (size_t i = 1; i < m_Snapshots.size(); ++i) {
            const auto& s_A = m_Snapshots[i - 1];
            const auto& s_B = m_Snapshots[i];

            if (p_Target <= s_B.senderTime) {
                const double s_Span = s_B.senderTime - s_A.senderTime;
                const float s_T = s_Span > 1e-6 ? static_cast<float>((p_Target - s_A.senderTime) / s_Span) : 1.f;
                LerpInto(s_A.value, s_B.value, s_T, p_Out);
                return;
            }
        }

        // Past the newest snapshot: on the way it was going for a moment, or held.
        const auto& s_Last = m_Snapshots.back();

        if (m_Carry > 0.0 && m_Snapshots.size() >= 2) {
            const auto& s_Before = m_Snapshots[m_Snapshots.size() - 2];
            CarryOn(s_Before.value, s_Last.value, s_Last.senderTime - s_Before.senderTime, p_Target - s_Last.senderTime, m_Carry, p_Out);
        }
        else
            p_Out = s_Last.value;
    }

    void Add(double p_SenderTime, const T& p_Value) {
        // (In a dropped one's memory: a skeleton is 4 KB, thousands come in a second.)
        Snapshot s_New { p_SenderTime, std::move(m_Spare) };
        s_New.value = p_Value;
        m_Snapshots.push_back(std::move(s_New));
    }

    void DropOldest() {
        m_Spare = std::move(m_Snapshots.front().value);
        m_Snapshots.pop_front();
    }

    // How often it is sent. A pause (it stood still, the sender's game froze) isn't that: taken for it, an NPC
    // that had stood about was shown a third of a second behind for seconds after it walked on. A slower rate
    // for good (further away, a poor link) is seen by its going on.
    void NoteInterval(double p_Interval) {
        if (p_Interval <= 0.0 || p_Interval > 0.28)
            return;

        if (p_Interval > std::max(0.05, m_Interval * 2.5) && ++m_LongRun < 3)
            return;

        if (p_Interval <= m_Interval * 2.5)
            m_LongRun = 0;

        const bool s_First = m_LongInterval <= 0.0;
        m_Interval += (p_Interval - m_Interval) * (s_First ? 0.5 : p_Interval < m_Interval * 0.5 ? 0.3 : 0.1);
        m_LongInterval = std::max(m_LongInterval * std::exp(-p_Interval / c_IntervalMemory), std::min(p_Interval, m_Interval * 1.6));
    }

    double m_Delay;
    double m_TargetDelay = 0.0; // 0: fixed at m_Delay
    double m_HoldGap = 0.0;
    double m_HoldRounds = 0.0;
    double m_Carry = 0.0;
    double m_Margin = 0.004;
    double m_StampsPerSecond = 1000.0;
    size_t m_Capacity;
    bool m_HasSampled = false;
    bool m_HasReceive = false;
    double m_LastReceive = 0.0;
    double m_PrevSenderTime = 0.0;
    double m_Late = 0.0;
    double m_Interval = 1.0 / 30.0;
    double m_LongInterval = 0.0;
    int m_LongRun = 0;
    std::deque<Snapshot> m_Snapshots;
    T m_Spare {};
    std::deque<double> m_Offsets;
    double m_LeastOffset = 0.0;
    bool m_HasLast = false;
    uint32_t m_LastStamp = 0;
    double m_LastSenderTime = 0.0;

    // The offset actually used for playback. It slews towards the measured one so a
    // new latency minimum shifts playback gradually instead of skipping ahead.
    bool m_HasApplied = false;
    double m_AppliedOffset = 0.0;
    double m_LastSampleTime = 0.0;
    // Where playback has got to, and what one that is carried on shows there (see Rejoin).
    double m_LastTarget = 0.0;
    T m_Shown {};
    bool m_Rejoin = false;
    double m_RejoinAt = 0.0, m_RejoinFor = 0.0;
    T m_Off {};
};

using SnapshotBuffer = TimedBuffer<Transform>;
using PoseBuffer = TimedBuffer<Pose>;

// Decides whether the client should pull its local copy of an NPC towards the host's copy.
// NPCs near the client's own 47 are left alone so local reactions (spotting, chasing) can play out.
struct NpcCorrectionPolicy {
    float minDrift = 0.75f;         // ignore drift below this (metres)
    float snapDrift = 6.f;          // teleport straight to the host position above this
    float localBubble = 25.f;       // no correction within this distance of the local player (seen sliding through walls at 8)
    float blendPerSecond = 4.f;     // fraction of the gap closed per second while blending

    enum class Action { None, Blend, Snap };

    Action Decide(float p_Drift, float p_DistanceToLocalPlayer) const;

    // Position after blending for p_Dt seconds.
    Transform Blend(const Transform& p_Local, const Transform& p_Host, float p_Dt) const;
};

} // namespace coop
