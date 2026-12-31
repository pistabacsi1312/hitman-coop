#pragma once

// Two games on one PC share its processor and its graphics card, and each takes what it can get: in the split-screen
// logs of 29 December one ran at 140 frames a second while the other went up and down between 77 and 130. The one that
// is ahead drew frames nobody needed, and the other stuttered for them (sync fix 29).
//
// Here the two tell each other once a second how fast they run and how fast they could, and the faster one waits a
// little before each of its frames, so that the slower one gets the room. Neither goes below what it could do alone by
// more than a quarter. And a limit the player set themselves. No game and no clock in it, so it is tested.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace coop {

struct PaceNews {
    double fps = 0.0;    // frames a second, as shown
    double could = 0.0;  // ... if it didn't wait
};

inline std::string EncodePace(const PaceNews& p_News) {
    char s_Text[48];
    std::snprintf(s_Text, sizeof(s_Text), "%.1f %.1f", p_News.fps, p_News.could);
    return s_Text;
}

inline bool DecodePace(const std::string& p_Text, PaceNews& p_News) {
    PaceNews s_News;

    if (std::sscanf(p_Text.c_str(), "%lf %lf", &s_News.fps, &s_News.could) != 2 || !(s_News.fps > 0.0 && s_News.fps < 10000.0) ||
        !(s_News.could > 0.0 && s_News.could < 10000.0))
        return false;

    p_News = s_News;
    return true;
}

class FramePace {
public:
    static constexpr double kLeast = 60.0;   // never held below this for the other's sake
    static constexpr double kGiveUp = 0.25;  // of what it could do, at most
    static constexpr double kAhead = 1.03;   // this much faster than the other is no difference

    // Set at will.
    bool even = false;   // the two kept alike
    double limit = 0.0;  // the player's own, frames a second (0: none)

    void Reset() {
        const bool s_Even = even;
        const double s_Limit = limit;
        *this = FramePace();
        even = s_Even;
        limit = s_Limit;
    }

    // Each frame: how long it took from the last one's start to this one's, and how much of that was our waiting.
    void Frame(double p_Took, double p_Waited, double p_Now) {
        // (A load, a menu opening: no measure of anything.)
        if (p_Took <= 0.0 || p_Took > 0.25)
            return;

        m_Took += p_Took;
        m_Waited += std::clamp(p_Waited, 0.0, p_Took);
        ++m_Frames;

        if (m_Took < 0.5)
            return;

        const double s_Fps = m_Frames / m_Took;
        const double s_Could = m_Frames / std::max(1e-4, m_Took - m_Waited);
        m_Fps = m_Fps <= 0.0 ? s_Fps : m_Fps + (s_Fps - m_Fps) * 0.4;
        m_Could = m_Could <= 0.0 ? s_Could : m_Could + (s_Could - m_Could) * 0.4;
        m_Took = m_Waited = 0.0;
        m_Frames = 0;
        Step(p_Now);
    }

    // What the partner's game told.
    void Partner(const PaceNews& p_News, double p_Now) {
        m_Theirs = p_News;
        m_TheirsAt = p_Now;
    }

    bool NewsDue(double p_Now, PaceNews& p_Out) {
        if (m_Fps <= 0.0 || p_Now - m_ToldAt < 1.0)
            return false;

        m_ToldAt = p_Now;
        p_Out = { m_Fps, m_Could };
        return true;
    }

    // The least time a frame should take now, s (0: as fast as it goes).
    double Least() const {
        double s_Fps = limit > 0.0 ? limit : 0.0;

        if (even && m_Cap > 0.0)
            s_Fps = s_Fps > 0.0 ? std::min(s_Fps, m_Cap) : m_Cap;

        return s_Fps > 0.0 ? 1.0 / s_Fps : 0.0;
    }

    double Fps() const { return m_Fps; }
    double Could() const { return m_Could; }
    double Cap() const { return even ? m_Cap : 0.0; }
    bool Known(double p_Now) const { return p_Now - m_TheirsAt < 4.0; }
    const PaceNews& Theirs() const { return m_Theirs; }

private:
    void Step(double p_Now) {
        if (!even || !Known(p_Now) || m_Could <= 0.0) {
            m_Cap = 0.0;
            return;
        }

        // The slower of the two does what it can; the faster no more than that. (Which it is goes by what each could
        // do, so the one that waits isn't taken for the slower one.)
        const double s_Want = std::max({ m_Theirs.could * kAhead, m_Could * (1.0 - kGiveUp), kLeast });

        if (s_Want >= m_Could * 0.985) {
            // Hardly anything to give: not held, and let go of gently.
            if (m_Cap > 0.0 && (m_Cap *= 1.08) >= m_Could)
                m_Cap = 0.0;

            return;
        }

        // Towards it a little at a time: a step in the frame rate shows, a slope doesn't.
        if (m_Cap <= 0.0)
            m_Cap = m_Fps;

        m_Cap = std::clamp(s_Want, m_Cap * 0.94, m_Cap * 1.06);
    }

    double m_Took = 0.0, m_Waited = 0.0;
    int m_Frames = 0;
    double m_Fps = 0.0, m_Could = 0.0;
    double m_Cap = 0.0;
    PaceNews m_Theirs;
    double m_TheirsAt = -100.0;
    double m_ToldAt = -100.0;
};

// When the next frame may begin. The frames are laid out on an even grid: one that came late doesn't push the ones
// after it back, unless it was late by more than a whole one.
class FrameGrid {
public:
    // p_Now: this frame is ready to begin. Returns until when it should wait (p_Now or earlier: not at all).
    double Next(double p_Now, double p_Least) {
        if (p_Least <= 0.0) {
            m_Next = 0.0;
            return p_Now;
        }

        if (m_Next <= 0.0 || p_Now > m_Next + p_Least || m_Next > p_Now + p_Least * 1.5)
            m_Next = p_Now;

        const double s_At = m_Next;
        m_Next = std::max(m_Next, p_Now - p_Least * 0.5) + p_Least;
        return s_At;
    }

private:
    double m_Next = 0.0;
};

} // namespace coop
