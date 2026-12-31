#include "coop/BodyTracker.h"
#include <algorithm>
#include <cmath>

namespace coop {

bool BodyInOurHands(const BodyRecord& p_Body, double p_Now) {
    return p_Now - p_Body.dragSeenAt < BodyTuning::dragHold;
}

bool PeerBodyIsStale(const BodyRecord& p_Body, uint8_t p_Flags, double p_Now) {
    return (p_Flags & ItemFlag_Again) && (BodyInOurHands(p_Body, p_Now) || p_Now - p_Body.handledAt < BodyTuning::oursIsNewer);
}

bool BodyFlung(const BodyRecord& p_Body, const Vec3& p_Pos) {
    return p_Body.scanKnown && Distance(p_Body.scanPos, p_Pos) > BodyTuning::flungStep;
}

bool PeerBodyTooFar(float p_Off) {
    return p_Off > BodyTuning::peerTooFar;
}

BodyTold ScanBody(uint64_t p_Id, BodyRecord& p_Body, bool p_New, const BodyScan& p_Scan, double p_Now, std::vector<ItemChange>& p_Out) {
    using namespace BodyTuning;
    const Vec3 s_Pos = p_Scan.xf.pos;

    if (p_New) {
        p_Body.downAt = p_Now;
        p_Body.hidden = p_Scan.hiddenFlag;
    }

    // In our 47's hands: the game's drag and dump flags, or a body done falling that moves along
    // right beside our 47 (a drag, whatever the flag says: players saw drags that never reached
    // the partner, and the body slid there by itself afterwards).
    if (p_Scan.dragFlag && !p_Scan.partnersHands)
        p_Body.dragSeenAt = p_Now;
    else if (p_Body.scanKnown && p_Scan.haveLocal && !p_Scan.partnersHands && !p_Body.peerHidden && !p_Scan.beingPulled &&
             p_Now - p_Body.downAt > fallTime && p_Now > p_Body.scanAt && Distance(s_Pos, p_Scan.local) < dragReach &&
             Distance(s_Pos, p_Body.scanPos) / static_cast<float>(p_Now - p_Body.scanAt) > dragSpeed)
        p_Body.dragSeenAt = p_Now;

    p_Body.scanPos = s_Pos;
    p_Body.scanAt = p_Now;
    p_Body.scanKnown = true;
    const bool s_OurDrag = BodyInOurHands(p_Body, p_Now);

    // In our 47's hands (even right after the takedown).
    if (s_OurDrag) {
        p_Body.handled = true;
        p_Body.handledAt = p_Now;
    }

    // Where it fell, in each game its own way (a fall takes a few seconds): nothing to tell. The
    // partner's victim moves with their stream.
    if (p_Now - p_Body.downAt < fallTime || p_Scan.partnersHands) {
        p_Body.agreed = p_Body.last = s_Pos;
        p_Body.stillSince = p_Now;
        p_Body.layKnown = false;
        return BodyTold::Nothing;
    }

    // In somebody's hands, or on its way to where the partner's lies: where it lies is looked at anew.
    if (s_OurDrag || p_Body.handled || p_Scan.beingPulled || p_Scan.hiddenFlag || p_Body.hidden || p_Body.peerHidden)
        p_Body.layKnown = false;

    if (Distance(s_Pos, p_Body.last) > moving) {
        p_Body.last = s_Pos;
        p_Body.stillSince = p_Now;
    }

    if (s_OurDrag)
        return BodyTold::Nothing;

    // Where it came to lie, once, when it fell in our game (not one we put down for the partner):
    // theirs fell its own way, and may lie somewhere else (down stairs, say).
    if (!p_Body.restTold && !p_Body.placeTold && !p_Body.handled && !p_Body.hidden && !p_Scan.downForPartner && !p_Scan.beingPulled &&
        p_Now - p_Body.stillSince > restStill) {
        p_Body.restTold = p_Body.placeTold = true;
        p_Out.push_back({ p_Id, static_cast<uint8_t>(ItemFlag_Body | ItemFlag_Rest), p_Scan.xf });
        return BodyTold::Rest;
    }

    // Dragged or dumped by our 47, more than a nudge, and at rest for a moment. A body sliding or
    // settling by itself (each game's physics its own way) isn't news: told as moved, the partner's
    // game hid it, and players saw bodies vanish that nobody had touched.
    // Handled and never told where it lies (dragged off right after the takedown, mostly while it
    // was still "falling"): told whatever the distance, once, or it lay where it fell in the
    // partner's game if the drag's stream didn't get there (a body scenario's find).
    const bool s_Moved = p_Body.handled && (Distance(s_Pos, p_Body.agreed) > movedFar || !p_Body.placeTold) && p_Now - p_Body.stillSince > movedStill;

    // Put away (or out again) only counts when our 47 did it, as for a move: lately (it may have
    // been told as moved on the way, lying by the container a moment before the dump).
    const bool s_OursLately = p_Body.handled || p_Now - p_Body.handledAt < handledLately;

    if ((p_Scan.hiddenFlag == p_Body.hidden || !s_OursLately) && !s_Moved) {
        // Carried off by the game's NPCs: only one game has them do it, and the partner's lay where it was
        // (Whittleton Creek: 22 m apart).
        if (p_Body.handled || p_Scan.beingPulled || p_Scan.hiddenFlag || p_Body.hidden || p_Body.peerHidden || p_Now - p_Body.stillSince < carriedStill)
            return BodyTold::Nothing;

        const bool s_Carried = p_Body.layKnown && Distance(s_Pos, p_Body.lay) > carriedFar;
        p_Body.lay = s_Pos;
        p_Body.layKnown = true;

        if (!s_Carried)
            return BodyTold::Nothing;

        p_Body.agreed = s_Pos;
        p_Body.placeTold = true;
        p_Out.push_back({ p_Id, ItemFlag_Body, p_Scan.xf });
        return BodyTold::Carried;
    }

    p_Body.hidden = p_Scan.hiddenFlag;
    p_Body.agreed = s_Pos;
    p_Body.handled = false;
    p_Body.placeTold = true;
    p_Out.push_back({ p_Id, static_cast<uint8_t>(ItemFlag_Body | (p_Scan.hiddenFlag ? ItemFlag_BodyHidden : 0)), p_Scan.xf });
    return p_Scan.hiddenFlag ? BodyTold::PutAway : BodyTold::Moved;
}

BodyTold ScanUnlistedBody(uint64_t p_Id, BodyRecord& p_Body, BodyPresence p_Presence, double p_Now, std::vector<ItemChange>& p_Out) {
    // Only right after our 47 had it (the game takes bodies out for other reasons too): taken out of
    // the mission (disabled), or gone from the game's actors altogether, after our 47 put it away.
    if (p_Body.gone || p_Body.hidden || !(p_Body.handled || p_Now - p_Body.handledAt < BodyTuning::handledLately) ||
        p_Presence == BodyPresence::Enabled)
        return BodyTold::Nothing;

    p_Body.gone = p_Body.hidden = p_Body.placeTold = true;
    Transform s_Where;
    s_Where.pos = p_Body.agreed;
    p_Out.push_back({ p_Id, static_cast<uint8_t>(ItemFlag_Body | ItemFlag_BodyHidden), s_Where });
    return BodyTold::TakenOut;
}

Vec3 PullChange(const Vec3& p_Is, const Vec3& p_Vel, const Vec3& p_Want, const Vec3& p_WantVel, bool p_Held, bool p_Drag) {
    const float s_Ex = p_Want.x - p_Is.x, s_Ey = p_Want.y - p_Is.y;
    const float s_Flat = std::sqrt(s_Ex * s_Ex + s_Ey * s_Ey);
    Vec3 s_Desired {};
    float s_ChangeTop = PullTuning::movedChangeTop;

    if (p_Held) {
        const float s_Pace = std::sqrt(p_WantVel.x * p_WantVel.x + p_WantVel.y * p_WantVel.y);

        if (s_Flat > PullTuning::heldStill || s_Pace > 0.2f) {
            s_Desired = { p_WantVel.x + s_Ex * PullTuning::heldGain, p_WantVel.y + s_Ey * PullTuning::heldGain, 0.f };
            const float s_Len = std::sqrt(s_Desired.x * s_Desired.x + s_Desired.y * s_Desired.y);

            if (s_Len > PullTuning::heldTop)
                s_Desired = s_Desired * (PullTuning::heldTop / s_Len);
        }

        s_ChangeTop = PullTuning::heldChangeTop;
    }
    else if (s_Flat > PullTuning::still) {
        const float s_Speed = std::min(4.f * s_Flat, p_Drag ? PullTuning::movedDragTop : PullTuning::movedTop);
        s_Desired = { s_Ex / s_Flat * s_Speed, s_Ey / s_Flat * s_Speed, 0.f };
    }

    Vec3 s_Change = { s_Desired.x - p_Vel.x, s_Desired.y - p_Vel.y, 0.f };

    if (const float s_Len = std::sqrt(s_Change.x * s_Change.x + s_Change.y * s_Change.y); s_Len > s_ChangeTop)
        s_Change = s_Change * (s_ChangeTop / s_Len);

    return s_Change;
}

Vec3 AxisOf(const Quat& p_Rot, int p_Axis) {
    const Quat q = Normalize(p_Rot);
    const float x = q.x, y = q.y, z = q.z, w = q.w;

    switch (p_Axis) {
    case 0: return { 1.f - 2.f * (y * y + z * z), 2.f * (x * y + w * z), 2.f * (x * z - w * y) };
    case 1: return { 2.f * (x * y - w * z), 1.f - 2.f * (x * x + z * z), 2.f * (y * z + w * x) };
    default: return { 2.f * (x * z + w * y), 2.f * (y * z - w * x), 1.f - 2.f * (x * x + y * y) };
    }
}

int LyingAxis(const Quat& p_Rot) {
    int s_Best = -1;
    float s_BestFlat = TurnTuning::flatMin;

    for (int a = 0; a < 3; ++a) {
        const Vec3 v = AxisOf(p_Rot, a);
        const float s_Flat = std::sqrt(v.x * v.x + v.y * v.y);

        if (s_Flat > s_BestFlat) {
            s_BestFlat = s_Flat;
            s_Best = a;
        }
    }

    return s_Best;
}

bool AxisHeading(const Quat& p_Rot, int p_Axis, float& p_Heading) {
    if (p_Axis < 0 || p_Axis > 2)
        return false;

    const Vec3 v = AxisOf(p_Rot, p_Axis);

    if (std::sqrt(v.x * v.x + v.y * v.y) < TurnTuning::flatMin)
        return false;

    p_Heading = std::atan2(v.y, v.x);
    return true;
}

float HeadingDiff(float p_A, float p_B) {
    constexpr float c_Pi = 3.14159265f;
    float d = std::fmod(p_A - p_B, 2.f * c_Pi);

    if (d > c_Pi)
        d -= 2.f * c_Pi;
    else if (d < -c_Pi)
        d += 2.f * c_Pi;

    return d;
}

float TurnChange(float p_Off, float p_Rate) {
    float s_Want = 0.f;

    if (std::fabs(p_Off) > TurnTuning::still)
        s_Want = std::clamp(p_Off * TurnTuning::gain, -TurnTuning::top, TurnTuning::top);

    return std::clamp(s_Want - p_Rate, -TurnTuning::changeTop, TurnTuning::changeTop);
}

} // namespace coop
