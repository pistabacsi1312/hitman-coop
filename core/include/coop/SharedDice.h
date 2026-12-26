#pragma once
// The dice of a mission's script, the same in both games (0.15.0 sync fix 17). No game in it: tested.
//
// Four kinds of things in a level roll dice: timers with a random length, "take one of these ways"
// switches, pick-one-of selectors, and lines with several versions. Each game rolled its own, so with
// the same players doing the same things one game sent a scene one way and the other another. Here both
// roll from one seed the host picks for the mission.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace coop {

// A number for (mission, thing in the level, how many-th): the same in both games.
inline uint32_t DiceRoll(uint32_t p_Seed, uint64_t p_Key, uint32_t p_N) {
    uint64_t x = p_Key ^ (static_cast<uint64_t>(p_Seed) << 32 | p_N) ^ 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    x = (x ^ (x >> 31)) + static_cast<uint64_t>(p_N) * 0xD6E8FEB86659FD93ull;
    x = (x ^ (x >> 32)) * 0xD6E8FEB86659FD93ull;
    return static_cast<uint32_t>(x ^ (x >> 32));
}

inline double DiceUnit(uint32_t p_Roll) { return static_cast<double>(p_Roll) / 4294967296.0; }

// ---- "One of these ways" -----------------------------------------------------------------------
// The game's own shuffle (3.290.1, +0x626ed0), step for step: ways 1..n, and the state it leaves.
inline uint32_t ShuffleWays(uint8_t* p_Order, uint32_t p_Count, uint32_t p_State) {
    p_Count = std::min(p_Count, 16u);

    for (uint32_t i = 0; i < p_Count; ++i)
        p_Order[i] = static_cast<uint8_t>(i + 1);

    for (uint32_t n = p_Count; n > 1; --n) {
        const uint8_t s_Last = p_Order[n - 1];
        const uint32_t s_Low = p_State * 0x10DCDu + 1u;
        p_State = s_Low * 0x10DCDu + 1u;
        const uint32_t s_At = ((p_State & 0xFFFF0000u) | (s_Low >> 16)) % n;
        p_Order[n - 1] = p_Order[s_At];
        p_Order[s_At] = s_Last;
    }

    return p_State;
}

// ---- Timers with a random length ---------------------------------------------------------------
// The game rolls a timer's next length the moment it goes off, between two values we may set, and
// whether it signals at all by a chance we may set. Both games aim for the same moments of the
// mission's clock (which are kept in step, see ClockSync), so they need tell each other nothing.
struct TimerPlan {
    uint32_t seed = 0;
    uint64_t key = 0;
    double shortest = 0.0, longest = 0.0, chance = 1.0; // as the level has them

    // What to give the game's timer.
    struct Values {
        float length = 0.f;
        float chance = 1.f;
    };

    static bool Worth(double p_Shortest, double p_Longest, double p_Chance) {
        // Shorter ones only flicker lamps; a fixed length and a certain signal have no dice in them.
        return std::isfinite(p_Shortest) && std::isfinite(p_Longest) && p_Shortest >= 1.0 && p_Longest >= p_Shortest && p_Longest < 7200.0 &&
            p_Chance > 0.0 && (p_Longest > p_Shortest || p_Chance < 1.0);
    }

    // It went off now: the length from here to the next moment, and whether that one signals.
    Values WentOff(double p_Now) {
        const uint32_t s_Next = After(p_Now + shortest * 0.5);
        m_Aim = s_Next;
        m_Aimed = true;
        m_AimAt = m_At;
        m_SetAt = p_Now;
        return { static_cast<float>(std::max(m_At - p_Now, 0.05)), Signals(s_Next) };
    }

    // Now and then in between (10 times a second). True: p_Out goes to the timer, for when it goes off
    // without a signal: nobody hears of that, so the length after it has to be there beforehand.
    bool Between(double p_Now, Values& p_Out) {
        if (!m_Aimed || p_Now - m_SetAt < 0.05 && p_Now >= m_SetAt)
            return false;

        if (p_Now < m_SetAt - 1.0) { // the mission's clock was set back (a restart)
            m_Aimed = false;
            m_N = 0;
            m_At = 0.0;
            return false;
        }

        // Past its moment and not heard: it went off quietly (a little grace for a slow frame).
        while (p_Now > m_AimAt + 0.25) {
            m_Aim = After(m_AimAt + shortest * 0.5);
            m_AimAt = m_At;
        }

        const double s_From = m_AimAt;
        const uint32_t s_Keep = m_N;
        const double s_KeepAt = m_At;
        After(s_From + shortest * 0.5);
        p_Out = { static_cast<float>(m_At - s_From), Signals(m_Aim) };
        m_N = s_Keep;
        m_At = s_KeepAt;
        return true;
    }

private:
    float Signals(uint32_t p_N) const { return chance >= 1.0 ? static_cast<float>(chance) : DiceUnit(DiceRoll(seed, ~key, p_N)) < chance ? 2.f : 0.f; }

    // The first of the shared moments at or after p_Time; m_At is when.
    uint32_t After(double p_Time) {
        while (m_At < p_Time) {
            m_At += shortest + (longest - shortest) * DiceUnit(DiceRoll(seed, key, m_N));
            ++m_N;
        }

        return m_N;
    }

    uint32_t m_N = 0, m_Aim = 0;
    double m_At = 0.0, m_AimAt = 0.0, m_SetAt = 0.0;
    bool m_Aimed = false;
};

} // namespace coop
