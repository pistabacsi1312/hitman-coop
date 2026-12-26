#pragma once
// A thing of the level that our 47 has in its hand without it being an item (0.15.0 sync fix 21): the
// umbrella it holds at the railing in Chongqing, a newspaper, a glass at a bar. The level shows it, or
// moves it into the hand, while 47 blends in there, and only in the game of the player who does. No game
// in here, so it is tested.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include "coop/Math.h"

namespace coop {

struct HandPropTuning {
    static constexpr float reach = 0.9f;    // m to the side of 47: in its hands
    static constexpr float low = 0.4f;      // m above its feet (what lies on the ground isn't in a hand)
    static constexpr float high = 2.6f;
    static constexpr float moved = 0.3f;    // m from where it stood: taken up
    static constexpr double sureAfter = 0.3; // s in hand before it is told
    static constexpr double goneAfter = 0.3; // s out of it
    static constexpr double again = 4.0;    // s: told again while held (a partner who joined later)
    static constexpr double forgotten = 10.0; // s without a word: the partner's is put back
};

struct HandProp {
    bool known = false;
    bool restShown = false; // as the level has it, nobody using it
    Vec3 restPos;
    bool held = false;      // told as in our hand
    double since = -1.0;    // in or out of the hand since then, not acted on yet
    double toldAt = -100.0;
    Transform told;
};

enum class PropNews { None, Held, Moved, Gone };

inline bool PropAtHand(const Vec3& p_Prop, const Vec3& p_47) {
    const Vec3 s_D = p_Prop - p_47;
    return s_D.x * s_D.x + s_D.y * s_D.y < HandPropTuning::reach * HandPropTuning::reach && s_D.z > HandPropTuning::low && s_D.z < HandPropTuning::high;
}

// The thing as the game has it now, 47 standing at p_47. What there is to tell the partner.
inline PropNews WatchHandProp(HandProp& p_Prop, bool p_Shown, const Transform& p_At, const Vec3& p_47, double p_Now) {
    const bool s_AtHand = p_Shown && PropAtHand(p_At.pos, p_47);

    if (!p_Prop.known) {
        p_Prop.known = true;
        p_Prop.restShown = p_Shown;
        p_Prop.restPos = p_At.pos;
    }

    // In the hand: it wasn't shown before, or it stood somewhere else. (A chair or a table 47 stands
    // beside is neither.)
    const bool s_In = s_AtHand && (!p_Prop.restShown || Distance(p_At.pos, p_Prop.restPos) > HandPropTuning::moved);

    if (s_In != p_Prop.held) {
        if (p_Prop.since < 0.0)
            p_Prop.since = p_Now;

        if (p_Now - p_Prop.since < (s_In ? HandPropTuning::sureAfter : HandPropTuning::goneAfter))
            return PropNews::None;

        p_Prop.since = -1.0;
        p_Prop.held = s_In;

        if (!s_In) {
            p_Prop.restShown = p_Shown;
            p_Prop.restPos = p_At.pos;
            return PropNews::Gone;
        }

        p_Prop.told = p_At;
        p_Prop.toldAt = p_Now;
        return PropNews::Held;
    }

    p_Prop.since = -1.0;

    if (!p_Prop.held) {
        if (!s_AtHand) {
            p_Prop.restShown = p_Shown;
            p_Prop.restPos = p_At.pos;
        }

        return PropNews::None;
    }

    const float s_Dot = std::fabs(p_At.rot.x * p_Prop.told.rot.x + p_At.rot.y * p_Prop.told.rot.y + p_At.rot.z * p_Prop.told.rot.z + p_At.rot.w * p_Prop.told.rot.w);

    if (Distance(p_At.pos, p_Prop.told.pos) > 0.015f || s_Dot < 0.9995f || p_Now - p_Prop.toldAt > HandPropTuning::again) {
        p_Prop.told = p_At;
        p_Prop.toldAt = p_Now;
        return PropNews::Moved;
    }

    return PropNews::None;
}

// "key x y z qx qy qz qw", or "key -" for one put back.
inline std::string JoinHandProp(uint64_t p_Key, const Transform* p_At) {
    char s_Text[200];

    if (!p_At)
        std::snprintf(s_Text, sizeof(s_Text), "%llu -", static_cast<unsigned long long>(p_Key));
    else
        std::snprintf(s_Text, sizeof(s_Text), "%llu %.3f %.3f %.3f %.4f %.4f %.4f %.4f", static_cast<unsigned long long>(p_Key), p_At->pos.x, p_At->pos.y,
            p_At->pos.z, p_At->rot.x, p_At->rot.y, p_At->rot.z, p_At->rot.w);

    return s_Text;
}

// False: not one (garbage from the network is never acted on).
inline bool SplitHandProp(const std::string& p_Text, uint64_t& p_Key, bool& p_Held, Transform& p_At) {
    unsigned long long s_Key = 0;
    int s_Read = 0;

    if (p_Text.size() > 200 || std::sscanf(p_Text.c_str(), "%llu %n", &s_Key, &s_Read) != 1 || !s_Key || s_Read <= 0)
        return false;

    p_Key = s_Key;
    const char* s_Rest = p_Text.c_str() + s_Read;

    if (s_Rest[0] == '-' && s_Rest[1] == 0) {
        p_Held = false;
        return true;
    }

    float s_F[7];

    if (std::sscanf(s_Rest, "%f %f %f %f %f %f %f", &s_F[0], &s_F[1], &s_F[2], &s_F[3], &s_F[4], &s_F[5], &s_F[6]) != 7)
        return false;

    for (int i = 0; i < 7; ++i)
        if (!std::isfinite(s_F[i]) || std::fabs(s_F[i]) > (i < 3 ? 100000.f : 1.01f))
            return false;

    const float s_Length = std::sqrt(s_F[3] * s_F[3] + s_F[4] * s_F[4] + s_F[5] * s_F[5] + s_F[6] * s_F[6]);

    if (s_Length < 0.9f)
        return false;

    p_Held = true;
    p_At.pos = { s_F[0], s_F[1], s_F[2] };
    p_At.rot = { s_F[3] / s_Length, s_F[4] / s_Length, s_F[5] / s_Length, s_F[6] / s_Length };
    return true;
}

} // namespace coop
