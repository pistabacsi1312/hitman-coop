#pragma once
// Which door changes are told to the partner (0.15.0 sync fix 15): no game in it, so it is tested.

namespace coop {

struct DoorTuning {
    static constexpr double settle = 1.5; // s a door gets to do what the partner's game asked of it
    static constexpr float shotFrom = 40.f;     // m: a lock or a door our 47 may have shot from there
    static constexpr double shotOpens = 15.0;   // s after its lock gave up that a door opening is still that shot's
};

struct DoorState {
    bool open = false;
    bool known = false;
    bool changed = false;       // opened or closed since the mission began: told again to a partner who comes back
    bool byNpc = false;         // stands open for an NPC our game runs
    double settleUntil = -1.0;  // asked to open or close for the partner, not seen done yet
    bool locked = false;
    bool lockKnown = false;
    bool unlocked = false;      // its lock gave up in one of the two games (shot, picked, a key card), told or heard
    double unlockedAt = -100.0;
};

enum class DoorTold {
    No,       // not ours to tell
    Ours,     // our 47 did it
    OurNpc,   // an NPC our game runs did it
};

// The door as the game has it now. True: it changed here, by someone in this game (ask WhoseDoor).
inline bool DoorNews(DoorState& p_Door, bool p_Open, double p_Now) {
    if (p_Door.settleUntil >= 0.0) {
        if (p_Open == p_Door.open) {
            p_Door.settleUntil = -1.0;
            return false;
        }

        // Still on its way: not somebody closing it again. Never done (locked here, or blocked): as it
        // is, without telling the partner's game to undo theirs.
        if (p_Now >= p_Door.settleUntil) {
            p_Door.settleUntil = -1.0;
            p_Door.open = p_Open;
            p_Door.changed = false;
        }

        return false;
    }

    if (!p_Door.known) {
        p_Door.known = true;
        p_Door.open = p_Open;
        return false;
    }

    return p_Open != p_Door.open;
}

// Its lock as the game has it now (0.15.0 sync fix 20). True: it gave up here with our 47 about (shot,
// picked, a card): told to the partner, whose door stayed locked. Further off it is the level's script,
// which runs in both games. Locked again (each script's own): not told again later either.
inline bool LockNews(DoorState& p_Door, bool p_Locked, float p_From47, double p_Now) {
    const bool s_Gave = p_Door.lockKnown && p_Door.locked && !p_Locked && p_From47 < DoorTuning::shotFrom;
    p_Door.locked = p_Locked;
    p_Door.lockKnown = true;

    if (p_Locked)
        p_Door.unlocked = false;

    if (s_Gave) {
        p_Door.unlocked = true;
        p_Door.unlockedAt = p_Now;
    }

    return s_Gave;
}

// Our 47 opened it and it isn't locked here: whatever let it through (a lockpick, a card, a lock that gave
// up before the doors were found), the partner is told once that it is unlocked, or it would stay
// shut for them the next time (0.15.0 sync fix 21).
inline bool UnlockedByOpening(DoorState& p_Door, bool p_Opened, bool p_Readable, bool p_Locked) {
    if (!p_Opened || !p_Readable || p_Locked || p_Door.unlocked)
        return false;

    p_Door.unlocked = true;
    return true;
}

// The partner's lock gave up. True: ours has to be undone.
inline bool PeerUnlock(DoorState& p_Door, bool p_Readable, bool p_Locked) {
    p_Door.unlocked = true;
    p_Door.locked = false;
    p_Door.lockKnown = p_Readable;
    return p_Readable && p_Locked;
}

// Opened with nobody at it, not by an NPC either: one our 47 shot open from further off (its lock
// gave up a moment ago, or it burst), told as ours. Any other is the script's, the same in both games.
inline bool ShotOpen(const DoorState& p_Door, bool p_Open, bool p_Burst, float p_From47, double p_Now) {
    return p_Open && p_From47 < DoorTuning::shotFrom && (p_Burst || p_Now - p_Door.unlockedAt < DoorTuning::shotOpens);
}

// Whose change it was, taken as known. p_By47: our 47 is at the door. p_ByOurNpc / p_ByPuppet: the
// NPC nearest to it, within reach, is one our game runs / the partner's game runs.
inline DoorTold WhoseDoor(DoorState& p_Door, bool p_Open, bool p_By47, bool p_ByOurNpc, bool p_ByPuppet) {
    const bool s_WasNpcs = p_Door.byNpc;
    p_Door.open = p_Open;
    p_Door.byNpc = false;

    if (p_By47) {
        p_Door.changed = true;
        return DoorTold::Ours;
    }

    // Or it fell shut behind an NPC of ours who has walked on.
    if (p_ByOurNpc || (s_WasNpcs && !p_Open && !p_ByPuppet)) {
        p_Door.changed = true;
        p_Door.byNpc = p_Open;
        return DoorTold::OurNpc;
    }

    return DoorTold::No;
}

// The partner's word on a door. True: it has to be opened or closed here.
inline bool PeerDoor(DoorState& p_Door, bool p_Want, bool p_Readable, bool p_IsOpen, double p_Now) {
    p_Door.changed = true;
    p_Door.known = true;
    p_Door.byNpc = false;
    p_Door.open = p_Want;
    p_Door.settleUntil = -1.0;

    if (p_Readable && p_IsOpen == p_Want)
        return false;

    p_Door.settleUntil = p_Now + DoorTuning::settle;
    return true;
}

} // namespace coop
