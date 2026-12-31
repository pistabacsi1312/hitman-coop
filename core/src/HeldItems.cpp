#include "coop/HeldItems.h"

#include <cstdlib>

namespace coop {

std::string JoinHeld(const std::string& p_Repo, int p_Kind) {
    return p_Kind > 0 ? p_Repo + "|" + std::to_string(p_Kind) : p_Repo;
}

void SplitHeld(const std::string& p_Text, std::string& p_Repo, int& p_Kind) {
    const size_t s_Bar = p_Text.find('|');
    p_Repo = p_Text.substr(0, s_Bar);
    p_Kind = s_Bar == std::string::npos ? 0 : std::atoi(p_Text.c_str() + s_Bar + 1);

    if (p_Kind < 0 || p_Kind > 63)
        p_Kind = 0;
}

void HeldDropped(HeldSlot& p_Slot) {
    p_Slot.shown.clear();
    p_Slot.made.clear();
    p_Slot.hidden = false;
}

void HeldRefused(HeldSlot& p_Slot, const std::string& p_Want, const std::string& p_Made, double p_Now) {
    std::string s_Repo;
    int s_Kind = 0;
    SplitHeld(p_Want, s_Repo, s_Kind);

    if (p_Made == s_Repo) {
        p_Slot.failedAt = p_Now;
        p_Slot.failedFor = s_Repo;
    }
    else {
        p_Slot.fallbackFailedAt = p_Now;
        p_Slot.fallbackFailed = p_Made;
    }

    p_Slot.shown.clear();
    p_Slot.made.clear();
}

void HeldAsked(HeldSlot& p_Slot, const std::string& p_Want, const std::string& p_Made, double p_Now) {
    p_Slot.arrived = false;
    p_Slot.askedAt = p_Now;
    p_Slot.shown = p_Want;
    p_Slot.made = p_Made;
    p_Slot.hidden = false;
}

bool GoesWhenPutDown(const std::string& p_Held) {
    std::string s_Repo;
    int s_Kind = 0;
    SplitHeld(p_Held, s_Repo, s_Kind);
    return s_Kind == 17;
}

HeldPlan PlanHeldSlot(HeldSlot& p_Slot, const std::string& p_Want, bool p_HasItem, bool p_Pending, double p_Now, bool p_ItemsOff,
    const std::function<std::string(int, const std::string&)>& p_OfKind) {
    using namespace HeldTuning;
    HeldPlan s_Plan;

    // Asked for already: the copy is on its way (a few frames while its resource loads). Come
    // already and waiting for the other slot's: not given up. The partner holds something else
    // now: let go of at once (it held up their next item for up to 5 s).
    const bool s_Changed = p_Pending && !p_Slot.arrived && p_Want != p_Slot.shown;

    if (p_Pending && !s_Changed && (p_Slot.arrived || p_Now - p_Slot.askedAt < giveUpAfter)) {
        s_Plan.wait = true;
        return s_Plan;
    }

    // Never came: let go of, and counted as one this game can't make (their very item, or the
    // stand-in for it). Not wanted any more: just let go of.
    if (p_Pending) {
        s_Plan.giveUp = true;
        p_Slot.arrived = false;

        if (s_Changed)
            HeldDropped(p_Slot);
        else
            HeldRefused(p_Slot, p_Slot.shown, p_Slot.made, p_Now);

        p_HasItem = false;
    }

    // Put away (holstered, pocketed, or the partner out of sight): kept in the hand, hidden. Taken
    // off and destroyed, a gun was left hanging where the hand was, one more at each holster.
    if (p_Want.empty() && p_HasItem) {
        if (!p_Slot.hidden) {
            p_Slot.hidden = true;
            s_Plan.hide = true;
        }

        return s_Plan;
    }

    // Drawn again: shown again.
    if (p_Want == p_Slot.shown && p_HasItem) {
        if (p_Slot.hidden) {
            p_Slot.hidden = false;
            s_Plan.show = true;
        }

        return s_Plan;
    }

    if (p_Want.empty() && p_Slot.shown.empty())
        return s_Plan;

    // Something else (or nothing): what it holds goes.
    s_Plan.drop = p_HasItem || !p_Slot.shown.empty();
    HeldDropped(p_Slot);

    if (p_Want.empty() || p_ItemsOff || (p_Now < p_Slot.retryAt && p_Want == p_Slot.retryFor))
        return s_Plan;

    std::string s_Repo;
    int s_Kind = 0;
    SplitHeld(p_Want, s_Repo, s_Kind);

    if (s_Repo.empty())
        return s_Plan;

    // Their very item, unless this game couldn't make it a moment ago (not in this mission's
    // resources: from their own loadout, or an unlock this player hasn't got): then one of its kind
    // that this game has. The very item is tried again every 30 s.
    std::string s_Make = s_Repo;

    if (s_Repo == p_Slot.failedFor && p_Now - p_Slot.failedAt < triedAgainAfter) {
        s_Make = p_OfKind ? p_OfKind(s_Kind, s_Repo) : std::string();

        // Nothing of its kind here (or that failed too): looked for again in a while (the level's
        // items are walked for it, not every frame).
        if (s_Make.empty() || (s_Make == p_Slot.fallbackFailed && p_Now - p_Slot.fallbackFailedAt < triedAgainAfter)) {
            p_Slot.retryAt = p_Now + lookAgainAfter;
            p_Slot.retryFor = p_Want;
            return s_Plan;
        }
    }

    s_Plan.request = s_Make;
    s_Plan.standIn = s_Make != s_Repo;
    return s_Plan;
}

} // namespace coop
