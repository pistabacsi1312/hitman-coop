#pragma once
// Things a player throws, puts down or lets fall, seen by the other the way they fly (0.15.0 sync fix 23).
// Until now where such a thing is was told ten times a second and it was put there at once each time: it
// jumped through the air, and fell by its own physics in between. Now its path is told up to thirty times a
// second with the time of each place, and played back a moment later, smoothly. The rules only, no game in
// here, so they are tested.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include "coop/Interpolation.h"
#include "coop/Math.h"

namespace coop {

namespace FlightTuning {
constexpr double every = 1.0 / 30.0;  // told this often while it moves
constexpr float moved = 0.01f;        // m, since last told
constexpr float turned = 0.03f;       // rad
constexpr double delay = 0.075;       // played back this much later
constexpr double silent = 1.5;        // nothing heard for this long: it has stopped
constexpr double quickScan = 0.03;    // how often things are looked at just after one was let go of...
constexpr double quickFor = 0.4;      // ...and for how long
constexpr size_t most = 4;            // at once
}

// "<id> <ms> x y z qx qy qz qw"
inline std::string JoinFlight(uint64_t p_Id, uint32_t p_Ms, const Transform& p_At) {
    char s_Text[220];
    std::snprintf(s_Text, sizeof(s_Text), "%llu %u %.3f %.3f %.3f %.4f %.4f %.4f %.4f", static_cast<unsigned long long>(p_Id), p_Ms, p_At.pos.x, p_At.pos.y,
        p_At.pos.z, p_At.rot.x, p_At.rot.y, p_At.rot.z, p_At.rot.w);
    return s_Text;
}

// False: not one (garbage from the network is never acted on).
inline bool SplitFlight(const std::string& p_Text, uint64_t& p_Id, uint32_t& p_Ms, Transform& p_At) {
    unsigned long long s_Id = 0;
    unsigned s_Ms = 0;
    Transform s_At;

    if (p_Text.size() > 220 || std::sscanf(p_Text.c_str(), "%llu %u %f %f %f %f %f %f %f", &s_Id, &s_Ms, &s_At.pos.x, &s_At.pos.y, &s_At.pos.z, &s_At.rot.x,
            &s_At.rot.y, &s_At.rot.z, &s_At.rot.w) != 9 || !s_Id)
        return false;

    for (const float v : { s_At.pos.x, s_At.pos.y, s_At.pos.z, s_At.rot.x, s_At.rot.y, s_At.rot.z, s_At.rot.w })
        if (!std::isfinite(v) || std::fabs(v) > 100000.f)
            return false;

    if (s_At.rot.x * s_At.rot.x + s_At.rot.y * s_At.rot.y + s_At.rot.z * s_At.rot.z + s_At.rot.w * s_At.rot.w < 0.5f)
        return false;

    s_At.rot = Normalize(s_At.rot);
    p_Id = s_Id;
    p_Ms = s_Ms;
    p_At = s_At;
    return true;
}

// Several on their way at once go as one message: "<one>;<another>".
template <class F>
void ForEachFlight(const std::string& p_Text, F&& p_Do) {
    if (p_Text.size() > 2000)
        return;

    for (size_t s_From = 0; s_From < p_Text.size();) {
        const size_t s_To = std::min(p_Text.find(';', s_From), p_Text.size());
        uint64_t s_Id = 0;
        uint32_t s_Ms = 0;
        Transform s_At;

        if (SplitFlight(p_Text.substr(s_From, s_To - s_From), s_Id, s_Ms, s_At))
            p_Do(s_Id, s_Ms, s_At);

        s_From = s_To + 1;
    }
}

// The thrower's side: whether this place is worth telling.
struct FlightTold {
    Transform at;
    double toldAt = -100.0;
    bool any = false;
};

inline bool TellFlight(FlightTold& p_Told, const Transform& p_At, double p_Now) {
    if (p_Told.any && (p_Now - p_Told.toldAt < FlightTuning::every * 0.9 ||
                          (Distance(p_At.pos, p_Told.at.pos) < FlightTuning::moved && AngleBetween(p_At.rot, p_Told.at.rot) < FlightTuning::turned)))
        return false;

    p_Told = { p_At, p_Now, true };
    return true;
}

// The other side: the path, played back.
class Flight {
public:
    Flight() { m_Path.SetHoldGap(0.2); }

    void Hear(uint32_t p_Ms, const Transform& p_At, double p_Now) {
        if (m_Heard > 0)
            m_Length += Distance(p_At.pos, m_Last);
        else
            m_FirstAt = p_Now;

        m_Last = p_At.pos;
        ++m_Heard;
        m_Path.Push(p_Now, p_Ms, p_At);
        m_HeardAt = p_Now;
    }

    // False: nothing to show, or it has stopped (Over()).
    bool Where(double p_Now, Transform& p_Out) { return m_Path.Sample(p_Now, p_Out); }
    bool Over(double p_Now) const { return p_Now - m_HeardAt > FlightTuning::silent; }

    // For the log.
    int Heard() const { return m_Heard; }
    float Length() const { return m_Length; }
    double Lasted() const { return m_HeardAt - m_FirstAt; }

private:
    SnapshotBuffer m_Path { FlightTuning::delay, 128 };
    double m_HeardAt = 0.0;
    double m_FirstAt = 0.0;
    Vec3 m_Last {};
    float m_Length = 0.f;
    int m_Heard = 0;
};

} // namespace coop
