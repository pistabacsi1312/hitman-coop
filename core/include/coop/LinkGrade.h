#pragma once

// How much detail a line can carry, found out by itself (sync fix 29; Settings > "Automatic").
//
// Nobody knows what to pick between "Low" and "LAN", and what is right changes while playing. This starts in the
// middle, goes up a step while the line stays clean and down the moment it doesn't, and after each time it had to go
// down it waits twice as long before it tries again. Two games on one PC or in one home get everything at once.

#include <algorithm>

namespace coop {

struct LinkNews {
    bool known = false;    // the line itself is measured (LiveSocket); else the numbers are the connection's own
    double rttMs = 0.0, bestMs = 0.0, lossPercent = 0.0;
    bool struggling = false; // messages pile up
};

class LinkGrade {
public:
    static constexpr int kLow = 0, kNormal = 1, kHigh = 2, kMost = 3;

    void Reset() { *this = LinkGrade(); }
    int Level() const { return m_Level; }

    // Every half second or so. Returns the level from now on.
    int Step(const LinkNews& p_News, double p_Now) {
        if (p_News.bestMs <= 0.0 && !p_News.known)
            return m_Level; // nothing measured yet

        // One PC, one home: hardly any way to go, and nothing on it is lost.
        if (p_News.known && p_News.bestMs < 8.0 && p_News.rttMs < 25.0 && p_News.lossPercent < 1.0 && !p_News.struggling) {
            m_Bad = 0;

            if (p_Now >= m_HoldUntil)
                m_Level = kMost;

            m_CleanSince = m_CleanSince < 0.0 ? p_Now : m_CleanSince;
            return m_Level;
        }

        // (A few packets lost are a poor radio, not a full line: sending less doesn't bring them back.)
        // Much slower than at its best: what we send queues up somewhere on the way.
        const bool s_Queues = p_News.bestMs > 0.0 && p_News.rttMs > p_News.bestMs * 1.6 + 40.0;

        if (p_News.struggling || s_Queues || p_News.lossPercent > 8.0) {
            m_CleanSince = -1.0;

            if (++m_Bad >= 2 && m_Level > kLow && p_Now >= m_NextDown) {
                m_TooMuch = m_Level--;
                m_Bad = 0;
                m_NextDown = p_Now + 3.0; // what it did takes a moment to show
                m_HoldUntil = p_Now + m_Wait;
                m_Wait = std::min(m_Wait * 2.0, 240.0);
            }

            return m_Level;
        }

        m_Bad = 0;
        const bool s_Clean = p_News.lossPercent < 4.0 && (p_News.bestMs <= 0.0 || p_News.rttMs < p_News.bestMs * 1.3 + 15.0);

        if (!s_Clean) {
            m_CleanSince = -1.0;
            return m_Level;
        }

        if (m_CleanSince < 0.0)
            m_CleanSince = p_Now;

        // Fine for minutes at the level that was too much before: what went wrong is over.
        if (p_Now - m_CleanSince > 120.0 && m_Level >= m_TooMuch)
            m_Wait = 15.0;

        if (m_Level < kMost && p_Now - m_CleanSince >= (m_Level < kHigh ? 8.0 : 25.0) && p_Now >= m_HoldUntil) {
            ++m_Level;
            m_CleanSince = p_Now;
        }

        return m_Level;
    }

private:
    int m_Level = kNormal;
    int m_Bad = 0;
    int m_TooMuch = 0;
    double m_CleanSince = -1.0;
    double m_NextDown = -1.0;
    double m_HoldUntil = -1.0;
    double m_Wait = 15.0;
};

} // namespace coop
