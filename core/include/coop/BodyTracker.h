#pragma once

// What our game tells the partner about its bodies: where one came to lie, that our 47 dragged or
// dumped it somewhere, that our 47 put it away. Engine-free, so the plugin's every-scan decisions
// are tested here (the plugin reads the game and calls ScanBody / ScanUnlistedBody).

#include "coop/Math.h"
#include "coop/Protocol.h"

#include <cstdint>
#include <vector>

namespace coop {

struct BodyRecord {
    Vec3 agreed;              // where both games agree it lies (told, or put there for the partner)
    Vec3 last;                // where it was when it last moved
    double stillSince = 0.0;
    double downAt = 0.0;      // when it was first seen down
    bool hidden = false;      // put away, as last told or agreed
    bool gone = false;        // taken out of the game after being put away (told)
    bool peerHidden = false;  // put away in the partner's game: no drag, no knock-out icon here
    bool handled = false;     // dragged or dumped by our 47 since last told (only that is told)
    bool restTold = false;    // where it came to lie, told once (it fell in our game)
    bool placeTold = false;   // where it lies told at all since it went down (rest, moved, put away)
    // When our 47 last had it (dragged, dumped, or seen moving along beside our 47): a body put
    // away soon after is told as put away even if it was told as moved on the way (it lay still by
    // the container a moment first: the partner saw it dragged there, never dumped).
    double handledAt = -100.0;
    // Where it was at the last scan, and when it was last seen moving along with our 47 (a drag,
    // whatever the game's drag flag says).
    Vec3 scanPos {};
    bool scanKnown = false;
    double scanAt = 0.0;
    double dragSeenAt = -100.0;
    // Where it last lay still with nobody of ours at it: further off than that later, the game's own
    // NPCs carried it there (guards who find a body bag it and take it away, sync fix 23).
    Vec3 lay {};
    bool layKnown = false;
};

// One body as the game has it this scan.
struct BodyScan {
    Transform xf;
    bool dragFlag = false;      // the game's "being dragged" or "being dumped", by our 47
    bool hiddenFlag = false;    // the game's "body hidden" (in a closet or container)
    bool partnersHands = false; // the partner's victim, moved here by their stream
    bool beingPulled = false;   // ours being pulled to where the partner has theirs
    bool downForPartner = false; // put down here for the partner (their kill or knock-out)
    bool haveLocal = false;
    Vec3 local;                 // our 47
};

enum class BodyTold : uint8_t { Nothing, Rest, Moved, PutAway, TakenOut, Carried };

namespace BodyTuning {
constexpr double fallTime = 4.0;        // a fall plays out in each game its own way: nothing told
constexpr double restStill = 1.0;       // still this long: where it came to lie
constexpr double movedStill = 0.6;      // still this long after our 47 moved it: told as moved
constexpr float movedFar = 1.5f;        // more than a nudge
constexpr float moving = 0.05f;         // further than this between scans: it moved
constexpr float dragReach = 2.5f;       // beside our 47
constexpr float dragSpeed = 0.5f;       // m/s along with our 47: a drag
constexpr double dragHold = 0.5;        // a drag seen lasts this long
constexpr float carriedFar = 3.0f;      // from where it lay, untouched by us: NPCs took it there
constexpr double carriedStill = 1.5;    // and still this long
constexpr double handledLately = 15.0;  // put away this soon after our 47 had it: ours to tell
constexpr double oursIsNewer = 10.0;    // the partner's word told again on one our 47 had this lately: ours stands
constexpr float flungStep = 150.f;      // further than this between two scans: the physics flung it
constexpr float peerTooFar = 1000.f;    // further than this from the partner's: flung there (a body pushed
                                        // off Dubai's tower falls a few hundred metres, in both games)
}

// True if the body is in our 47's hands this scan (by the game's flags or seen moving along).
bool BodyInOurHands(const BodyRecord& p_Body, double p_Now);

// The partner's body message is one told again (ItemFlag_Again) about a body our 47 had lately:
// ignored, ours is newer (told again at once by both, each game took the other's old place).
bool PeerBodyIsStale(const BodyRecord& p_Body, uint8_t p_Flags, double p_Now);

// The body went further than flungStep since the last scan: the ragdoll was flung (Dartmoor: a
// knocked-out puppet landed 2.7 km away). Nobody carries a body that far; it goes back to where it
// was, and that is not told.
bool BodyFlung(const BodyRecord& p_Body, const Vec3& p_Pos);
// The partner says it lies further than peerTooFar from where it lies here: their ragdoll was flung
// (a partner on an older build). Not followed.
bool PeerBodyTooFar(float p_Off);
// One scan of one body that is down. p_New: first seen down now. Appends what to tell.
BodyTold ScanBody(uint64_t p_Id, BodyRecord& p_Body, bool p_New, const BodyScan& p_Scan, double p_Now, std::vector<ItemChange>& p_Out);

// A body we know of that the scan didn't list (its actor gone from the game, or disabled).
enum class BodyPresence : uint8_t { Absent, Disabled, Enabled };
BodyTold ScanUnlistedBody(uint64_t p_Id, BodyRecord& p_Body, BodyPresence p_Presence, double p_Now, std::vector<ItemChange>& p_Out);

// ---- Pulling a body (the partner's game moves ragdolls only by pushing them) --------------------
// Each frame: the change in the body's flat speed to push for. Held (the partner drags it): the
// drag's own speed, plus a correction towards where it should be, so it keeps up with the partner
// instead of trailing until far enough behind to be hurried (0.15.0 sync fix 12.7: it trailed the
// stand-in 1.5-2 m all along a drag, Dartmoor). Moved (put where the partner left it): towards the
// place at walking pace, easing off as it arrives, as before.
struct PullTuning {
    static constexpr float heldGain = 3.f;      // m/s of correction per metre off, held
    static constexpr float heldTop = 4.5f;      // m/s, held
    static constexpr float heldChangeTop = 3.f; // m/s asked for in one frame, held
    static constexpr float movedTop = 2.5f, movedDragTop = 3.5f;
    static constexpr float movedChangeTop = 2.f;
    static constexpr float still = 0.12f;       // m: close enough, nothing asked (moved)
    static constexpr float heldStill = 0.08f;   // m: close enough while the drag stands still
};

Vec3 PullChange(const Vec3& p_Is, const Vec3& p_Vel, const Vec3& p_Want, const Vec3& p_WantVel, bool p_Held, bool p_Drag);

// ---- Turning a dragged body to lie as the partner's does ----------------------------------------
// Pulled from its middle, a ragdoll swung round and round behind the stand-in (it has no hand
// holding one end, as in the game's own drag). While the partner drags it, it is also turned: the
// way its length lies on the ground (head to feet) is brought round to the way theirs lies, at a
// limited rate, and any swinging is pushed against (0.15.0 sync fix 12.10).
struct TurnTuning {
    static constexpr float gain = 2.5f;      // rad/s wanted for each radian off
    static constexpr float top = 2.f;        // rad/s at most
    static constexpr float changeTop = 2.5f; // rad/s asked for in one frame
    static constexpr float still = 0.08f;    // rad: close enough (about 5 degrees)
    static constexpr float flatMin = 0.35f;  // the axis must lie at least this flat (|xy| of a unit axis)
};

// The body's own axis p_Axis (0 x, 1 y, 2 z) in the world.
Vec3 AxisOf(const Quat& p_Rot, int p_Axis);
// Which of its axes lies flattest (its length, for a body on the ground), or -1 if none is flat.
int LyingAxis(const Quat& p_Rot);
// The heading (radians, about the vertical) of that axis, false if it stands too upright to say.
bool AxisHeading(const Quat& p_Rot, int p_Axis, float& p_Heading);
// a - b, wrapped to -pi..pi.
float HeadingDiff(float p_A, float p_B);
// The change in turning speed (rad/s, about the vertical, anticlockwise from above) to push for:
// towards the heading wanted, against whatever turning it already has.
float TurnChange(float p_Off, float p_Rate);

} // namespace coop
