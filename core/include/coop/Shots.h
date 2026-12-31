#pragma once
// Shots, seen and heard by the other player (0.15.0 sync fix 26). Until now a shot existed in one game only:
// the partner's 47 stood there with a gun and a guard fell over. Now each shot is told (who fired, where the
// bullet goes), and the other game fires the same weapon in the hand of their stand-in (or of the guard who
// fired) there: flash, bang, cartridge, bullet, and what the bullet breaks. Nobody is hurt by it: who dies is
// decided in the game the shot was fired in, as before. The rules only, no game in here, so they are tested.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "coop/Math.h"

namespace coop {

namespace ShotTuning {
constexpr double every = 0.03;          // told this often at most (all shots since, as one message)
constexpr size_t atOnce = 8;            // in one message; more in that time: the newest
constexpr double waitForGun = 0.6;      // the gun isn't in the stand-in's hand yet: kept this long
constexpr double soundEnds = 0.16;      // no further shot for this long: the firing sound ends
constexpr double blamed = 3.0;          // hits by a weapon fired for the partner are theirs this long after
constexpr double blast = 2.0;           // something blown up for the partner: its hits are theirs this long...
constexpr float blastReach = 25.f;      // ...this far around it
constexpr float litByShot = 3.f;        // it blew up by itself this near a line of the partner's fire: theirs too
constexpr float farthest = 400.f;       // m, a bullet's way
constexpr float body = 0.4f;            // m around a character's middle: in the way of the bullet
}

struct Shot {
    uint64_t who = 0;    // 0: the sender's 47; else the character's shared id
    Vec3 at;             // where the bullet goes
    bool bullet = true;  // false: it ends in a character, so only seen and heard (see the plugin)
    // TEST VERSION: the NPC it ends in, and where on them (from their feet). Fired at that same spot of theirs in
    // the other game, wherever exactly they stand there: the game itself then draws the wound and the blood.
    uint64_t hit = 0;
    Vec3 spot;
};

// A spot on someone: nobody is bigger than that.
inline bool SaneSpot(const Vec3& p_Spot) {
    return std::isfinite(p_Spot.x) && std::isfinite(p_Spot.y) && std::isfinite(p_Spot.z) && std::fabs(p_Spot.x) < 2.5f && std::fabs(p_Spot.y) < 2.5f &&
        p_Spot.z > -1.f && p_Spot.z < 3.f;
}

// "<who> x y z b;<who> x y z 2 <hit> x y z;..."
inline std::string JoinShots(const std::vector<Shot>& p_Shots) {
    std::string s_Out;
    const size_t s_From = p_Shots.size() > ShotTuning::atOnce ? p_Shots.size() - ShotTuning::atOnce : 0;

    for (size_t i = s_From; i < p_Shots.size(); ++i) {
        char s_Text[160];
        std::snprintf(s_Text, sizeof(s_Text), "%s%llu %.2f %.2f %.2f %d", s_Out.empty() ? "" : ";", static_cast<unsigned long long>(p_Shots[i].who),
            p_Shots[i].at.x, p_Shots[i].at.y, p_Shots[i].at.z, p_Shots[i].hit ? 2 : p_Shots[i].bullet ? 1 : 0);

        if (p_Shots[i].hit)
            std::snprintf(s_Text + std::strlen(s_Text), sizeof(s_Text) - std::strlen(s_Text), " %llu %.2f %.2f %.2f", static_cast<unsigned long long>(p_Shots[i].hit),
                p_Shots[i].spot.x, p_Shots[i].spot.y, p_Shots[i].spot.z);

        s_Out += s_Text;
    }

    return s_Out;
}

// Whatever of it reads right (garbage from the network is never acted on).
inline std::vector<Shot> SplitShots(const std::string& p_Text) {
    std::vector<Shot> s_Out;

    for (size_t s_From = 0; s_From < p_Text.size() && s_Out.size() < ShotTuning::atOnce && p_Text.size() < 1000;) {
        const size_t s_To = std::min(p_Text.find(';', s_From), p_Text.size());
        unsigned long long s_Who = 0, s_Hit = 0;
        Shot s_Shot;
        int s_Bullet = 0;
        const int s_Read = std::sscanf(p_Text.substr(s_From, s_To - s_From).c_str(), "%llu %f %f %f %d %llu %f %f %f", &s_Who, &s_Shot.at.x, &s_Shot.at.y, &s_Shot.at.z,
            &s_Bullet, &s_Hit, &s_Shot.spot.x, &s_Shot.spot.y, &s_Shot.spot.z);

        if (s_Read >= 5 &&
            std::isfinite(s_Shot.at.x) && std::isfinite(s_Shot.at.y) && std::isfinite(s_Shot.at.z) && std::fabs(s_Shot.at.x) < 100000.f &&
            std::fabs(s_Shot.at.y) < 100000.f && std::fabs(s_Shot.at.z) < 100000.f) {
            s_Shot.who = s_Who;
            s_Shot.bullet = s_Bullet == 1;
            s_Shot.hit = s_Bullet == 2 && s_Read == 9 && SaneSpot(s_Shot.spot) ? s_Hit : 0;

            if (!s_Shot.hit)
                s_Shot.spot = {};

            s_Out.push_back(s_Shot);
        }

        s_From = s_To + 1;
    }

    return s_Out;
}

// How near p_Point is to the way from p_From to p_To, and how far along that is.
inline float OffLine(const Vec3& p_From, const Vec3& p_To, const Vec3& p_Point, float* p_Along = nullptr) {
    const Vec3 s_Way = p_To - p_From;
    const float s_Length = Distance(p_From, p_To);
    float s_Along = 0.f;

    if (s_Length > 0.001f) {
        const Vec3 s_To = p_Point - p_From;
        s_Along = std::clamp((s_To.x * s_Way.x + s_To.y * s_Way.y + s_To.z * s_Way.z) / s_Length, 0.f, s_Length);
    }

    if (p_Along)
        *p_Along = s_Along;

    return Distance(p_Point, s_Length > 0.001f ? p_From + s_Way * (s_Along / s_Length) : p_From);
}

// Whether a bullet from p_From to p_To passes through a character standing at p_Feet: how far along, or
// negative. (Up and down its middle, in steps the size of a head.)
inline float ThroughBody(const Vec3& p_From, const Vec3& p_To, const Vec3& p_Feet) {
    float s_Best = ShotTuning::body, s_At = -1.f;

    for (const float s_Height : { 0.3f, 0.6f, 0.9f, 1.2f, 1.45f, 1.7f }) {
        float s_Along = 0.f;

        if (const float s_Off = OffLine(p_From, p_To, p_Feet + Vec3 { 0.f, 0.f, s_Height }, &s_Along); s_Off < s_Best) {
            s_Best = s_Off;
            s_At = s_Along;
        }
    }

    return s_At;
}

// Shots waiting to be told.
class ShotBatch {
public:
    void Add(const Shot& p_Shot) {
        m_Shots.push_back(p_Shot);

        if (m_Shots.size() > 2 * ShotTuning::atOnce)
            m_Shots.erase(m_Shots.begin());
    }

    // The message to send now, "" for nothing (yet).
    std::string Due(double p_Now) {
        if (m_Shots.empty() || p_Now - m_ToldAt < ShotTuning::every)
            return {};

        m_ToldAt = p_Now;
        std::string s_Text = JoinShots(m_Shots);
        m_Shots.clear();
        return s_Text;
    }

private:
    std::vector<Shot> m_Shots;
    double m_ToldAt = -100.0;
};

// What was set off here for the partner, so that its hits are left to their game.
struct Blast {
    Vec3 at;
    double until = 0.0;
};

inline bool InBlast(const std::vector<Blast>& p_Blasts, const Vec3& p_At, double p_Now) {
    return std::any_of(p_Blasts.begin(), p_Blasts.end(), [&](const Blast& p_Blast) {
        return p_Now < p_Blast.until && Distance(p_Blast.at, p_At) < ShotTuning::blastReach;
    });
}

// A guard's gun: out of its holster or not, told on a change (and to a partner who comes back).
struct GunSeen {
    bool known = false;
    bool out = false;
    bool told = false; // the partner was told of it at least once
};

// True: tell it. (One never drawn isn't news.)
inline bool WatchGun(GunSeen& p_Gun, bool p_Out) {
    const bool s_News = p_Gun.known ? p_Gun.out != p_Out : p_Out;
    p_Gun.known = true;
    p_Gun.out = p_Out;
    p_Gun.told |= s_News;
    return s_News;
}

} // namespace coop
