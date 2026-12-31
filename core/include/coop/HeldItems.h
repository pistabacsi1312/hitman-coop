#pragma once

// What the partner's stand-in holds (in hand, or on its back): which item to ask the game for, when
// to hide it (holstered) and show it again (drawn), when to give up on one that never comes, and
// what to show for an item this game can't make (one of the same kind). Engine-free: the plugin
// asks PlanHeldSlot each frame and does what it says with the game's inventory.

#include <cstdint>
#include <functional>
#include <string>

namespace coop {

// What the partner holds is sent as "repository id|kind" (kind: the item's main animation set, a
// pistol, a rifle, a suitcase...; left off when unknown).
std::string JoinHeld(const std::string& p_Repo, int p_Kind);
void SplitHeld(const std::string& p_Text, std::string& p_Repo, int& p_Kind);

// A briefcase (or a suitcase, a bag: carried, never pocketed): out of the hand it lies somewhere, so the
// stand-in's goes instead of being kept for the next draw.
bool GoesWhenPutDown(const std::string& p_Held);

namespace HeldTuning {
constexpr double giveUpAfter = 5.0;       // asked and never came: given up, counted as can't be made
constexpr double triedAgainAfter = 30.0;  // their very item (or a stand-in that failed) tried again
constexpr double lookAgainAfter = 2.0;    // nothing of its kind here: looked for again
constexpr double caseGoesAfter = 0.6;      // a case gone from the partner's hand this long: taken off the stand-in
constexpr double answerWithoutEntry = 10.0; // its answer came with nothing to attach to: asked again
}

// The plain part of a slot (the plugin's slot adds the item, the ticket, where it is attached).
struct HeldSlot {
    std::string wanted;  // what the partner holds there ("" nothing)
    std::string shown;   // what this slot carries or was asked for (as wanted reads)
    std::string made;    // the repository id asked for: theirs, or one of its kind
    double askedAt = -1.0;
    bool arrived = false; // answered, waiting for the attach (with the other slot's)
    bool hidden = false;  // put away: kept in the hand, hidden
    std::string failedFor; // their very item, which this game couldn't make
    double failedAt = -100.0;
    std::string fallbackFailed; // one of its kind that couldn't be made either
    double fallbackFailedAt = -100.0;
    double retryAt = -100.0; // not asked for again before this...
    std::string retryFor;    // ...if it is still this that is wanted (something else is asked at once)
};

struct HeldPlan {
    bool wait = false;     // a request is on its way: nothing else this frame
    bool giveUp = false;   // the request on its way is let go of (then the rest of the plan)
    bool hide = false;     // what it holds is hidden (it stays in the hand)
    bool show = false;     // shown again
    bool drop = false;     // what it holds is taken off and destroyed
    std::string request;   // the item to ask the game for ("" none)
    bool standIn = false;  // the request is one of its kind, not their very item
};

// p_Want: what it should hold now ("" nothing). p_HasItem: it holds what was made. p_Pending: a
// request is on its way. p_OfKind(kind, not): an item of that kind this game has ("" none).
HeldPlan PlanHeldSlot(HeldSlot& p_Slot, const std::string& p_Want, bool p_HasItem, bool p_Pending, double p_Now, bool p_ItemsOff,
    const std::function<std::string(int, const std::string&)>& p_OfKind);

// The game refused the request (an item not in this mission's resources).
void HeldRefused(HeldSlot& p_Slot, const std::string& p_Want, const std::string& p_Made, double p_Now);
// The game took the request.
void HeldAsked(HeldSlot& p_Slot, const std::string& p_Want, const std::string& p_Made, double p_Now);
// Taken off (destroyed): it carries nothing.
void HeldDropped(HeldSlot& p_Slot);

} // namespace coop
