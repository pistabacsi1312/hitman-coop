#pragma once
// The two missions' clocks kept in step (0.15.0 sync fix 16). No game in it, so it is tested.
//
// Every countdown and script timer of a mission runs on its own game's clock. That stops while a
// player has the map or a menu open (and the partner's goes on, unless "pause together" is on), loses
// time in a freeze and runs slowly in slow motion. In a real session of 12 minutes the two were 8 s
// apart after two looks at the map. Here the one behind runs a little faster and the one ahead a
// little slower until they agree: nothing jumps, so no timer is skipped or set off twice.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>

namespace coop {

struct ClockTuning {
    double faster = 0.08;     // at most this much faster (the one behind)
    double slower = 0.04;     // at most this much slower (the one ahead)
    double startAt = 0.15;    // s apart before anything is done
    double stopAt = 0.03;     // and until this close
    double perSecond = 0.04;  // speed asked for each second apart
    double giveUp = 120.0;    // further apart than this isn't drift: a partner who joined later. Left alone
    double sendEvery = 0.5;   // s between two tellings
    double stale = 3.0;       // s without news: the normal speed
};

// What is told: the mission's clock, and the teller's own real clock at that moment.
struct ClockNews {
    double mission = 0.0; // s
    double real = 0.0;    // s, the sender's
    double speed = 0.0;   // how fast its mission clock runs now (0: paused)
};

inline std::string EncodeClock(const ClockNews& p_News) {
    char s_Text[96];
    std::snprintf(s_Text, sizeof(s_Text), "%.4f %.4f %.4f", p_News.mission, p_News.real, p_News.speed);
    return s_Text;
}

inline bool DecodeClock(const std::string& p_Text, ClockNews& p_News) {
    ClockNews s_News;

    if (std::sscanf(p_Text.c_str(), "%lf %lf %lf", &s_News.mission, &s_News.real, &s_News.speed) != 3 || !std::isfinite(s_News.mission) ||
        !std::isfinite(s_News.real) || !std::isfinite(s_News.speed) || s_News.mission < -1.0 || s_News.mission > 1e6 || s_News.speed < 0.0 ||
        s_News.speed > 10.0)
        return false;

    p_News = s_News;
    return true;
}

// The mission's clock from the game's: the mission's own events carry their time in the mission.
class MissionClock {
public:
    void Reset() { m_Known = false; m_Odd = 0; }

    // An event of our game: when it was in the mission (its Timestamp), and the game clock then.
    void Event(double p_Timestamp, double p_Game) {
        const double s_Base = p_Game - p_Timestamp;

        // One that disagrees may have been held back before it was reported; two in a row that agree
        // with each other: the mission's clock was set anew (a restart, a loaded save).
        if (m_Known && std::fabs(s_Base - m_Base) > 0.3) {
            if (m_Odd == 0 || std::fabs(s_Base - m_OddBase) > 0.3) {
                m_Odd = 1;
                m_OddBase = s_Base;
                return;
            }
        }

        m_Base = s_Base;
        m_Known = true;
        m_Odd = 0;
    }

    bool Known() const { return m_Known; }
    double At(double p_Game) const { return p_Game - m_Base; }

private:
    double m_Base = 0.0, m_OddBase = 0.0;
    int m_Odd = 0;
    bool m_Known = false;
};

// The partner sits in a menu as the mission begins: ours waits for them, "pause together" or not. In a
// real session one looked at a menu for 5 1/2 minutes right at the start while the other's mission
// ran: 305 s apart from there to the end, too far to make up (0.15.0 sync fix 19).
inline bool WaitAtStart(bool p_TheirMenu, double p_Theirs, double p_Ours, double p_Waited) {
    return p_TheirMenu && p_Theirs >= 0.0 && p_Theirs < 20.0 && p_Ours >= 0.0 && p_Ours < 60.0 && p_Waited < 900.0;
}

class ClockSync {
public:
    ClockTuning tuning;

    void Reset() {
        m_Have = m_Correcting = m_Apart = false;
        m_Lags.clear();
        m_Diff = 0.0;
        m_SentAt = -100.0;
    }

    // The partner's news, as it comes. p_Rtt: the link's round trip, s.
    void Peer(const ClockNews& p_News, double p_Now, double p_Rtt) {
        // Theirs and our real clocks differ by an unknown amount: the quickest news of the last half
        // minute took half a round trip, any later one was held up on the way.
        m_Lags.push_back({ p_Now, p_Now - p_News.real });

        while (m_Lags.size() > 1 && (p_Now - m_Lags.front().first > 30.0 || m_Lags.size() > 120))
            m_Lags.pop_front();

        double s_Quickest = m_Lags.front().second;

        for (const auto& [s_At, s_Lag] : m_Lags)
            s_Quickest = std::min(s_Quickest, s_Lag);

        // (News overtaken by a newer one: nothing to learn from it.)
        if (m_Have && p_News.real < m_News.real && m_News.real - p_News.real < 30.0)
            return;

        m_News = p_News;
        m_NewsSent = p_News.real + s_Quickest - std::clamp(p_Rtt * 0.5, 0.0, 0.25);
        m_NewsAt = p_Now;
        m_Have = true;
    }

    // Every frame. How fast our game should run (1: as always).
    double Speed(double p_Mission, double p_Now, bool p_Running) {
        if (!m_Have || p_Now - m_NewsAt > tuning.stale) {
            m_Correcting = false;
            return 1.0;
        }

        m_Diff = m_News.mission + (p_Now - m_NewsSent) * m_News.speed - p_Mission;
        const double s_Off = std::fabs(m_Diff);
        m_Apart = s_Off > tuning.giveUp;

        // One of them stands still or is in slow motion: put right once both run.
        if (m_Apart || !p_Running || m_News.speed < 0.7)
            m_Correcting = false;
        else if (s_Off >= tuning.startAt)
            m_Correcting = true;
        else if (s_Off <= tuning.stopAt)
            m_Correcting = false;

        if (!m_Correcting)
            return 1.0;

        return 1.0 + std::clamp(m_Diff * tuning.perSecond, -tuning.slower, tuning.faster);
    }

    // The partner's mission clock, as last told.
    bool PeerMission(double& p_Out) const { p_Out = m_News.mission; return m_Have; }

    // The partner's mission clock less ours, s.
    double Diff() const { return m_Diff; }
    bool TooFarApart() const { return m_Apart; }
    bool Correcting() const { return m_Correcting; }
    bool HavePeer() const { return m_Have; }

    bool SendDue(double p_Now) {
        if (p_Now - m_SentAt < tuning.sendEvery)
            return false;

        m_SentAt = p_Now;
        return true;
    }

private:
    ClockNews m_News;
    double m_NewsSent = 0.0, m_NewsAt = 0.0, m_Diff = 0.0, m_SentAt = -100.0;
    std::deque<std::pair<double, double>> m_Lags;
    bool m_Have = false, m_Correcting = false, m_Apart = false;
};

// Setting the game's speed without getting in the way of its own slow motion: it is only ours to set
// while nothing else changed it.
class GameSpeed {
public:
    // p_Current: the game's speed now. Returns true when p_Current should be set to p_Out.
    bool Set(double p_Wanted, float p_Current, float& p_Out) {
        // 1 or close to it: the game's normal speed or a value of ours (which it may have put away
        // before a slow motion and brought back after).
        if (!(p_Current > 0.89f && p_Current < 1.11f))
            return false;

        p_Out = static_cast<float>(std::clamp(p_Wanted, 0.9, 1.1));
        return p_Out != p_Current;
    }
};

} // namespace coop
