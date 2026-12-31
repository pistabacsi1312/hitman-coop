// The plugin's game-side decisions, run here without the game: what is told of bodies (dragging,
// dumping, putting away), the stand-in's held items, the script sync's repeat filter.

#include "coop/HandProps.h"
#include "coop/SharedFinds.h"
#include "coop/DoorTracker.h"
#include "TestFramework.h"
#include "coop/BodyTracker.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace coop;

namespace {

// One body and our 47, scanned every 0.1 s as the plugin does.
struct BodySim {
    BodyRecord body;
    BodyScan scan;
    double t = 0.0;
    bool first = true;
    std::vector<ItemChange> told;
    std::vector<BodyTold> kinds;

    BodySim() {
        scan.haveLocal = true;
        scan.local = { 1.f, 0.f, 0.f };
    }

    void Scan() {
        const BodyTold s_Told = ScanBody(0x42, body, first, scan, t, told);
        first = false;

        if (s_Told != BodyTold::Nothing)
            kinds.push_back(s_Told);
    }

    void Wait(double p_Seconds) {
        for (const double s_End = t + p_Seconds; t < s_End - 1e-9;) {
            t += 0.1;
            Scan();
        }
    }

    // Our 47 walks p_Metres along x at p_Speed, the body following beside it (a drag).
    void Drag(float p_Metres, float p_Speed, bool p_Flag) {
        scan.dragFlag = p_Flag;
        const int s_Steps = static_cast<int>(std::ceil(p_Metres / (p_Speed * 0.1f)));

        for (int i = 0; i < s_Steps; ++i) {
            t += 0.1;
            scan.local.x += p_Speed * 0.1f;
            scan.xf.pos.x += p_Speed * 0.1f;
            Scan();
        }

        scan.dragFlag = false;
    }

    size_t Count(BodyTold p_Kind) const {
        size_t n = 0;

        for (const BodyTold k : kinds)
            n += k == p_Kind ? 1 : 0;

        return n;
    }
};

} // namespace

// Knocked out where our 47 stands, it falls (moving a while), then lies: where it lies is told
// once, nothing else.
TEST(Bodies_FallThenRestToldOnce) {
    BodySim s;
    s.Scan();

    for (int i = 0; i < 20; ++i) { // the fall: 2 s of sliding
        s.t += 0.1;
        s.scan.xf.pos.y += 0.05f;
        s.Scan();
    }

    s.Wait(10.0);
    CHECK(s.kinds.size() == 1 && s.Count(BodyTold::Rest) == 1);
    CHECK(s.told.size() == 1 && (s.told[0].flags & ItemFlag_Rest) && (s.told[0].flags & ItemFlag_Body));
}

// Dragged by our 47 (the game's flag on): told as moved once it lies still where it was let go.
TEST(Bodies_DragWithTheGamesFlagToldAsMoved) {
    BodySim s;
    s.Wait(6.0);  // fell and lay (rest told)
    s.Drag(6.f, 1.2f, true);
    s.Wait(3.0);
    CHECK(s.Count(BodyTold::Moved) == 1);
    CHECK(!s.told.empty() && std::fabs(s.told.back().xf.pos.x - s.scan.xf.pos.x) < 0.01f);
    CHECK(!(s.told.back().flags & ItemFlag_BodyHidden));
}

// The same drag with the game's flag never set (players saw drags that never reached the partner):
// seen by the body moving along beside our 47.
TEST(Bodies_DragWithoutTheFlagSeenByMotion) {
    BodySim s;
    s.Wait(6.0);
    s.Drag(6.f, 1.0f, false);
    CHECK(BodyInOurHands(s.body, s.t));
    s.Wait(3.0);
    CHECK(s.Count(BodyTold::Moved) == 1);
    CHECK(!BodyInOurHands(s.body, s.t));
}

// Dragged to a container, lying beside it a moment (told as moved), then dumped in: the dump is
// told too (it wasn't: the partner saw it dragged there and left lying).
TEST(Bodies_DumpAfterAMoveIsTold) {
    BodySim s;
    s.Wait(6.0);
    s.Drag(5.f, 1.2f, true);
    s.Wait(1.5); // lies by the container: told as moved
    REQUIRE(s.Count(BodyTold::Moved) == 1);
    s.scan.dragFlag = true; // the dump animation
    s.Wait(1.0);
    s.scan.dragFlag = false;
    s.scan.hiddenFlag = true; // in the container
    s.Wait(1.5);
    CHECK_MSG(s.Count(BodyTold::PutAway) == 1, "put away told %zu times", s.Count(BodyTold::PutAway));
    CHECK(s.told.back().flags & ItemFlag_BodyHidden);
}

// Dumped without the dump flag: the hidden flag comes within 15 s of the drag, still ours.
TEST(Bodies_HiddenSoonAfterADragIsOurs) {
    BodySim s;
    s.Wait(6.0);
    s.Drag(4.f, 1.2f, false);
    s.Wait(5.0);
    s.scan.hiddenFlag = true;
    s.Wait(1.0);
    CHECK(s.Count(BodyTold::PutAway) == 1);
}

// The game takes the body out right after the dump (its actor disabled, or gone): put away.
TEST(Bodies_GoneAfterOurDumpIsPutAway) {
    for (const BodyPresence s_Presence : { BodyPresence::Disabled, BodyPresence::Absent }) {
        BodySim s;
        s.Wait(6.0);
        s.Drag(4.f, 1.2f, true);
        s.t += 2.0;
        CHECK(ScanUnlistedBody(0x42, s.body, s_Presence, s.t, s.told) == BodyTold::TakenOut);
        CHECK(s.told.back().flags & ItemFlag_BodyHidden);
        // Once only.
        const size_t s_Was = s.told.size();
        CHECK(ScanUnlistedBody(0x42, s.body, s_Presence, s.t + 1.0, s.told) == BodyTold::Nothing && s.told.size() == s_Was);
    }
}

// A body nobody handled that the game takes out (pooled NPCs, a script), or one listed again: nothing.
TEST(Bodies_GoneWithoutUsIsNothing) {
    BodySim s;
    s.Wait(30.0);
    std::vector<ItemChange> s_Out;
    CHECK(ScanUnlistedBody(0x42, s.body, BodyPresence::Absent, s.t, s_Out) == BodyTold::Nothing);
    CHECK(ScanUnlistedBody(0x42, s.body, BodyPresence::Disabled, s.t, s_Out) == BodyTold::Nothing);
    CHECK(s_Out.empty());

    // Handled lately, but its actor is still there (another NPC's id clash): nothing.
    BodySim s2;
    s2.Wait(6.0);
    s2.Drag(3.f, 1.f, true);
    CHECK(ScanUnlistedBody(0x42, s2.body, BodyPresence::Enabled, s2.t, s_Out) == BodyTold::Nothing);

    // Handled long ago (over 15 s, told as moved since): the game's own doing now.
    s2.Wait(20.0);
    CHECK(ScanUnlistedBody(0x42, s2.body, BodyPresence::Absent, s2.t, s_Out) == BodyTold::Nothing);
}

// A body settling by itself (physics, a slope), our 47 nowhere near: not told as moved (the
// partner's game hid bodies nobody had touched).
TEST(Bodies_SlidingByItselfIsNotNews) {
    BodySim s;
    s.scan.local = { 30.f, 0.f, 0.f };
    s.Wait(6.0);

    for (int i = 0; i < 40; ++i) { // 2 m in 4 s
        s.t += 0.1;
        s.scan.xf.pos.x += 0.05f;
        s.Scan();
    }

    s.Wait(5.0);
    CHECK(s.Count(BodyTold::Moved) == 0 && s.Count(BodyTold::PutAway) == 0);
}

// Our 47 walking past (47 moves, the body doesn't): not a drag.
TEST(Bodies_WalkingPastIsNoDrag) {
    BodySim s;
    s.Wait(6.0);

    for (int i = 0; i < 30; ++i) {
        s.t += 0.1;
        s.scan.local.x += 0.15f;
        s.Scan();
        CHECK(!BodyInOurHands(s.body, s.t));
    }

    CHECK(s.Count(BodyTold::Moved) == 0);
}

// Nudged (our 47 bumps it 0.4 m): seen moving beside 47, but no more than a nudge: nothing told.
TEST(Bodies_NudgeIsNotTold) {
    BodySim s;
    s.Wait(6.0);
    s.t += 0.1;
    s.scan.xf.pos.x += 0.4f;
    s.Scan();
    s.Wait(3.0);
    CHECK(s.Count(BodyTold::Moved) == 0);
}

// The partner's victim (moved here by their stream), ours being pulled to where theirs lies, or one
// put down for the partner: none of it is ours to tell, however it moves beside our 47.
TEST(Bodies_PartnersBodiesAreNotOurs) {
    {
        BodySim s;
        s.scan.partnersHands = true;
        s.Wait(6.0);
        s.Drag(5.f, 1.2f, false);
        s.Wait(3.0);
        CHECK(s.kinds.empty());
    }
    {
        BodySim s;
        s.Wait(6.0);
        const size_t s_Before = s.kinds.size();
        s.scan.beingPulled = true;
        s.Drag(5.f, 1.2f, false);
        s.Wait(3.0);
        CHECK(s.kinds.size() == s_Before);
    }
    {
        BodySim s;
        s.scan.downForPartner = true;
        s.Wait(10.0);
        CHECK(s.Count(BodyTold::Rest) == 0);
    }
    {
        // Put away in the partner's game: hidden here too, never dragged here.
        BodySim s;
        s.Wait(6.0);
        s.body.peerHidden = true;
        s.body.hidden = true;
        s.scan.hiddenFlag = true;
        const size_t s_Before = s.kinds.size();
        s.Drag(3.f, 1.f, false);
        s.Wait(3.0);
        CHECK(s.kinds.size() == s_Before);
    }
}

// Hidden by someone else (the partner's put-away applied here, the game's own script): not told.
TEST(Bodies_HiddenNotByUsIsNotTold) {
    BodySim s;
    s.Wait(30.0);
    s.scan.hiddenFlag = true;
    s.Wait(3.0);
    CHECK(s.Count(BodyTold::PutAway) == 0);
}

// Left by a container 20 s, then dumped: the dump itself is our 47 handling it, so it's told.
TEST(Bodies_LateDumpIsStillTold) {
    BodySim s;
    s.Wait(6.0);
    s.Drag(4.f, 1.2f, true);
    s.Wait(20.0);
    s.scan.dragFlag = true;
    s.Wait(1.0);
    s.scan.dragFlag = false;
    s.scan.hiddenFlag = true;
    s.Wait(2.0);
    CHECK(s.Count(BodyTold::PutAway) == 1);
}

// Taken out of a container again and dragged off: told as out (not hidden) where it ends up.
TEST(Bodies_OutOfTheContainerAgain) {
    BodySim s;
    s.Wait(6.0);
    s.Drag(3.f, 1.2f, true);
    s.scan.hiddenFlag = true;
    s.Wait(2.0);
    REQUIRE(s.Count(BodyTold::PutAway) == 1);
    s.scan.hiddenFlag = false;
    s.Drag(4.f, 1.2f, true);
    s.Wait(2.0);
    CHECK(!s.told.empty() && !(s.told.back().flags & ItemFlag_BodyHidden));
    CHECK(s.Count(BodyTold::Moved) >= 1);
}

// After everything is told and it lies still, scans tell nothing more (a minute of them).
TEST(Bodies_QuietOnceTold) {
    BodySim s;
    s.Wait(6.0);
    s.Drag(5.f, 1.2f, true);
    s.Wait(3.0);
    const size_t s_Was = s.told.size();
    s.Wait(60.0);
    CHECK(s.told.size() == s_Was);
}

// Many drags and dumps in a row, at random speeds, with and without the game's flag: every drag of
// more than 1.5 m is told once it lies still, every dump once; nothing in between.
TEST(Bodies_ManyDragsAndDumps) {
    uint32_t s_Rand = 12345;
    const auto Next = [&] { s_Rand = s_Rand * 1664525u + 1013904223u; return (s_Rand >> 8) / 16777216.f; };
    int s_Expected = 0, s_Bad = 0;

    for (int s_Round = 0; s_Round < 200; ++s_Round) {
        BodySim s;
        s.Wait(6.0);
        const size_t s_AfterFall = s.told.size();
        const bool s_Flag = Next() < 0.5f;
        const float s_Metres = 2.f + Next() * 10.f;
        const float s_Speed = 0.7f + Next() * 1.5f;
        s.Drag(s_Metres, s_Speed, s_Flag);
        s.Wait(1.5);
        const bool s_Dump = Next() < 0.5f;

        if (s_Dump) {
            s.scan.dragFlag = s_Flag;
            s.Wait(0.8);
            s.scan.dragFlag = false;
            s.scan.hiddenFlag = true;
            s.Wait(2.0);
        }

        s.Wait(5.0);
        s_Expected += 1 + (s_Dump ? 1 : 0);
        const size_t s_New = s.told.size() - s_AfterFall;
        const bool s_Ok = s.Count(BodyTold::Moved) == 1 && s.Count(BodyTold::PutAway) == (s_Dump ? 1u : 0u) && s_New == (s_Dump ? 2u : 1u);
        s_Bad += s_Ok ? 0 : 1;
    }

    CHECK_MSG(s_Bad == 0, "%d of 200 drag rounds told wrong", s_Bad);
}

// ---- The stand-in's held items (coop::PlanHeldSlot) ---------------------------------------------

#include "coop/HeldItems.h"

#include <map>
#include <random>
#include <set>

namespace {

// The game's side, as the plugin drives it: items it can make (with their kind), answers coming
// a few frames later (or never), what the stand-in holds.
struct HeldSim {
    HeldSlot slot;
    std::map<std::string, int> loaded;  // repository id -> kind, items this mission can make
    std::set<std::string> neverAnswers; // asked, accepted, never made
    int answerFrames = 6;
    bool itemsOff = false;
    double t = 0.0;

    bool pending = false;
    int answerIn = 0;
    bool hasItem = false;
    std::string holding; // what the item in hand is (made), "" none
    int requests = 0, destroyed = 0, hides = 0, shows = 0, refused = 0, gaveUp = 0;

    std::string OfKind(int p_Kind, const std::string& p_Not) const {
        for (const auto& [s_Repo, s_Kind] : loaded)
            if (s_Kind == p_Kind && s_Repo != p_Not)
                return s_Repo;

        return {};
    }

    void Frame(const std::string& p_Want) {
        t += 1.0 / 60.0;

        if (pending && !neverAnswers.count(slot.made) && --answerIn <= 0) {
            pending = false; // came and attached (the plugin's FinalizeStandInPending)
            hasItem = true;
            holding = slot.made;
            slot.arrived = false;
        }

        const HeldPlan s_Plan = PlanHeldSlot(slot, p_Want, hasItem, pending, t, itemsOff,
            [this](int k, const std::string& n) { return OfKind(k, n); });

        if (s_Plan.wait)
            return;

        if (s_Plan.giveUp) {
            pending = false;
            ++gaveUp;
        }

        hides += s_Plan.hide ? 1 : 0;
        shows += s_Plan.show ? 1 : 0;

        if (s_Plan.drop) {
            if (hasItem)
                ++destroyed;

            hasItem = false;
            holding.clear();
            HeldDropped(slot);
        }

        if (s_Plan.request.empty())
            return;

        ++requests;

        if (!loaded.count(s_Plan.request) && !neverAnswers.count(s_Plan.request)) {
            ++refused;
            HeldRefused(slot, p_Want, s_Plan.request, t);
            return;
        }

        HeldAsked(slot, p_Want, s_Plan.request, t);
        pending = true;
        answerIn = answerFrames;
    }

    void Run(const std::string& p_Want, double p_Seconds) {
        for (const double s_End = t + p_Seconds; t < s_End;)
            Frame(p_Want);
    }

    // What the other player sees in the stand-in's hand ("" nothing).
    std::string Seen() const { return hasItem && !slot.hidden ? holding : std::string(); }
};

const std::string c_Pistol = "AAAA-PISTOL", c_Pistol2 = "BBBB-PISTOL", c_Rifle = "CCCC-RIFLE", c_Case = "DDDD-CASE", c_Sniper = "EEEE-SNIPER";
const int k_Pistol = 2, k_Rifle = 6, k_Case = 17, k_Sniper = 5;

} // namespace

TEST(Held_KindTravelsWithTheItem) {
    std::string r;
    int k = -1;
    SplitHeld(JoinHeld(c_Pistol, k_Pistol), r, k);
    CHECK(r == c_Pistol && k == k_Pistol);
    SplitHeld(JoinHeld(c_Pistol, 0), r, k);
    CHECK(r == c_Pistol && k == 0);
    SplitHeld(c_Pistol, r, k); // from an older build: no kind
    CHECK(r == c_Pistol && k == 0);
    SplitHeld(c_Pistol + "|999", r, k);
    CHECK(r == c_Pistol && k == 0);
    SplitHeld("", r, k);
    CHECK(r.empty() && k == 0);
}

// Drawn, holstered, drawn again, many times: one item made, hidden and shown, never destroyed
// (destroyed, it was left floating, one more gun at each holster).
TEST(Held_HolsterHidesNeverDestroys) {
    HeldSim s;
    s.loaded = { { c_Pistol, k_Pistol } };
    const std::string w = JoinHeld(c_Pistol, k_Pistol);
    s.Run(w, 0.5);
    CHECK(s.Seen() == c_Pistol);

    for (int i = 0; i < 20; ++i) {
        s.Run("", 0.5);
        CHECK(s.Seen().empty());
        s.Run(w, 0.5);
        CHECK(s.Seen() == c_Pistol);
    }

    CHECK_MSG(s.requests == 1 && s.destroyed == 0, "%d requests, %d destroyed", s.requests, s.destroyed);
    CHECK(s.hides == 20 && s.shows == 20);
}

// A draw shows the item within a few frames of its answer (no waiting on anything else).
TEST(Held_DrawShowsQuickly) {
    HeldSim s;
    s.loaded = { { c_Pistol, k_Pistol } };
    s.Run(JoinHeld(c_Pistol, k_Pistol), 0.15);
    CHECK(s.Seen() == c_Pistol);
}

// Swapping to another item: the first goes (destroyed while hidden would be fine too), the new one
// comes; never two at once.
TEST(Held_SwapReplaces) {
    HeldSim s;
    s.loaded = { { c_Pistol, k_Pistol }, { c_Rifle, k_Rifle } };
    s.Run(JoinHeld(c_Pistol, k_Pistol), 0.5);
    s.Run(JoinHeld(c_Rifle, k_Rifle), 0.5);
    CHECK(s.Seen() == c_Rifle);
    CHECK(s.destroyed == 1 && s.requests == 2);
    // Holster, then draw the other one: the hidden rifle goes, the pistol comes.
    s.Run("", 0.5);
    s.Run(JoinHeld(c_Pistol, k_Pistol), 0.5);
    CHECK(s.Seen() == c_Pistol && s.destroyed == 2);
}

// The partner's item isn't in this mission (their loadout, an unlock): one of its kind shows at
// once instead; their very item is tried again every 30 s (and shown once it can be made).
TEST(Held_ItemThisGameCantMakeShowsOneOfItsKind) {
    HeldSim s;
    s.loaded = { { c_Pistol2, k_Pistol }, { c_Case, k_Case } };
    s.Run(JoinHeld(c_Pistol, k_Pistol), 0.5);
    CHECK_MSG(s.Seen() == c_Pistol2, "seen [%s]", s.Seen().c_str());
    s.Run(JoinHeld(c_Pistol, k_Pistol), 40.0);
    CHECK(s.Seen() == c_Pistol2);
    CHECK_MSG(s.requests <= 4, "%d requests in 40 s", s.requests);

    // A briefcase they own and this game doesn't: a briefcase of the level's.
    HeldSim c;
    c.loaded = { { c_Case, k_Case } };
    c.Run(JoinHeld("FFFF-THEIRCASE", k_Case), 0.5);
    CHECK(c.Seen() == c_Case);
}

// Nothing of its kind anywhere (no sniper rifle in this mission): nothing in hand, and the level
// isn't searched every frame (looked again every 2 s, their item every 30 s).
TEST(Held_NothingOfItsKindStaysEmptyCheaply) {
    HeldSim s;
    s.loaded = { { c_Pistol, k_Pistol } };
    int s_Searches = 0;
    const std::string w = JoinHeld(c_Sniper, k_Sniper);

    for (double s_End = s.t + 60.0; s.t < s_End;) {
        s.t += 1.0 / 60.0;
        const HeldPlan p = PlanHeldSlot(s.slot, w, false, false, s.t, false, [&](int k, const std::string& n) { ++s_Searches; return s.OfKind(k, n); });

        if (!p.request.empty()) {
            ++s.requests;
            HeldRefused(s.slot, w, p.request, s.t);
        }
    }

    CHECK_MSG(s_Searches <= 31 && s.requests <= 3, "%d searches, %d requests in 60 s", s_Searches, s.requests);
}

// Accepted but never made (the game kept the request): given up after 5 s, then one of its kind.
TEST(Held_NeverAnsweredIsGivenUp) {
    HeldSim s;
    s.loaded = { { c_Pistol2, k_Pistol } };
    s.neverAnswers = { c_Pistol };
    s.Run(JoinHeld(c_Pistol, k_Pistol), 6.0);
    CHECK(s.gaveUp == 1);
    CHECK(s.Seen() == c_Pistol2);
}

// The partner out of sight (left the area, loading): what they hold is hidden, and shown again
// when they're back, still the same item (nothing made again).
TEST(Held_PartnerAwayHidesIt) {
    HeldSim s;
    s.loaded = { { c_Rifle, k_Rifle } };
    const std::string w = JoinHeld(c_Rifle, k_Rifle);
    s.Run(w, 0.5);
    s.Run("", 5.0); // the plugin passes "" while the partner is hidden
    CHECK(s.Seen().empty());
    s.Run(w, 0.2);
    CHECK(s.Seen() == c_Rifle && s.requests == 1);
}

// After a fault in the game's attach, nothing more is asked for this mission.
TEST(Held_ItemsOffAsksNothing) {
    HeldSim s;
    s.loaded = { { c_Pistol, k_Pistol } };
    s.itemsOff = true;
    s.Run(JoinHeld(c_Pistol, k_Pistol), 5.0);
    CHECK(s.requests == 0 && s.Seen().empty());
}

// Ten minutes of a player drawing, holstering and swapping at random (pistols, rifles, a case, a
// sniper this game can't make, one that never comes): what is seen always matches (their item or
// one of its kind, nothing when holstered), items are destroyed only on a swap, and requests stay few.
static int HeldRandomRun(uint32_t p_Seed, int& p_Changes, int& p_Requests, int& p_Destroyed);

TEST(Held_TenMinutesOfRandomWeaponUse) {
    // 40 players' ten minutes, each its own random sequence and answer speed.
    int s_Wrong = 0, s_Changes = 0, s_Requests = 0, s_Destroyed = 0;

    for (uint32_t s_Seed = 1; s_Seed <= 40; ++s_Seed)
        s_Wrong += HeldRandomRun(s_Seed, s_Changes, s_Requests, s_Destroyed);

    CHECK_MSG(s_Wrong == 0, "%d of %d settled states showed the wrong thing", s_Wrong, s_Changes);
    CHECK_MSG(s_Requests < s_Changes * 2, "%d requests for %d changes", s_Requests, s_Changes);
    CHECK_MSG(s_Destroyed <= s_Changes, "%d destroyed for %d changes", s_Destroyed, s_Changes);
}

static int HeldRandomRun(uint32_t p_Seed, int& p_Changes, int& p_Requests, int& p_Destroyed) {
    HeldSim s;
    s.answerFrames = 1 + static_cast<int>(p_Seed % 20);
    s.loaded = { { c_Pistol, k_Pistol }, { c_Pistol2, k_Pistol }, { c_Rifle, k_Rifle }, { c_Case, k_Case } };
    s.neverAnswers = { "NEVER-PISTOL" };
    const std::vector<std::pair<std::string, int>> s_Items = { { c_Pistol, k_Pistol }, { c_Rifle, k_Rifle }, { c_Case, k_Case },
        { c_Sniper, k_Sniper }, { "THEIRS-PISTOL", k_Pistol }, { "NEVER-PISTOL", k_Pistol } };
    uint32_t s_Rand = 777 + p_Seed * 7919;
    const auto Next = [&] { s_Rand = s_Rand * 1664525u + 1013904223u; return s_Rand >> 8; };
    int s_Wrong = 0, s_Changes = 0;
    std::string s_Want;

    while (s.t < 600.0) {
        const uint32_t r = Next() % 10;

        if (r < 4)
            s_Want.clear(); // holster
        else {
            const auto& [s_Repo, s_Kind] = s_Items[Next() % s_Items.size()];
            s_Want = JoinHeld(s_Repo, s_Kind);
        }

        ++s_Changes;
        const double s_For = 1.0 + (Next() % 600) / 100.0;
        s.Run(s_Want, s_For);

        // Settled: what is seen fits what they hold.
        std::string s_Repo;
        int s_Kind = 0;
        SplitHeld(s_Want, s_Repo, s_Kind);
        const std::string s_Seen = s.Seen();
        bool s_Ok;

        if (s_Want.empty())
            s_Ok = s_Seen.empty();
        else if (s.loaded.count(s_Repo))
            s_Ok = s_Seen == s_Repo;
        else if (s_Repo == c_Sniper)
            s_Ok = s_Seen.empty();
        else
            s_Ok = s.loaded.count(s_Seen) && s.loaded.at(s_Seen) == s_Kind; // one of its kind (or theirs once it's made)

        // Something that never comes is allowed 5 s to be given up first.
        if (!s_Ok && s_Repo == "NEVER-PISTOL" && s_For < 5.5)
            s_Ok = true;

        if (!s_Ok && std::getenv("HELD_TRACE")) std::fprintf(stderr, "t=%.1f want [%s] for %.1f s seen [%s] failedFor [%s] fbFailed [%s] retryAt %.1f req %d\n", s.t, s_Want.c_str(), s_For, s_Seen.c_str(), s.slot.failedFor.c_str(), s.slot.fallbackFailed.c_str(), s.slot.retryAt, s.requests);
        s_Wrong += s_Ok ? 0 : 1;
    }

    p_Changes += s_Changes;
    p_Requests += s.requests;
    p_Destroyed += s.destroyed;
    return s_Wrong;
}

// ---- The script sync's filter (coop::PinFilter) --------------------------------------------------

#include "coop/PinFilter.h"

namespace {

struct PinSim {
    PinFilter filter;
    uint64_t now = 100000;
    std::vector<PinFire> told;

    PinVerdict Fire(uint64_t p_Key, float p_Distance, bool p_Shared = true, bool p_On = true, bool p_ValueOk = true) {
        bool s_Note = false;
        return filter.Fired({ p_Key, 7, 0, 0 }, now, p_Shared, p_On, p_ValueOk, p_Distance, s_Note);
    }

    void Wait(uint64_t p_Ms) {
        for (uint64_t s_End = now + p_Ms; now < s_End;) {
            now += 16;
            filter.Due(now, told);
        }
    }
};

} // namespace

// Our 47 presses a switch it stands at: told once it stays single (1.6 s).
TEST(Pins_PressIsTold) {
    PinSim s;
    CHECK(s.Fire(1, 1.2f) == PinVerdict::Candidate);
    s.Wait(1200);
    CHECK(s.told.empty());
    s.Wait(500);
    CHECK(s.told.size() == 1 && s.told[0].key == 1);
}

// The level's script pulsed the painting's switch twice while loading (taken for the script's own),
// then nothing for a while: our 47's press later is told (it never was: players pressed it in
// both games).
TEST(Pins_SwitchPulsedAtLoadIsSharedLater) {
    PinSim s;
    s.Fire(2, -1.f);
    s.now += 300;
    CHECK(s.Fire(2, -1.f) == PinVerdict::Repeats);
    s.Wait(25000);
    CHECK(s.Fire(2, 1.f) == PinVerdict::Candidate);
    s.Wait(2000);
    CHECK(s.told.size() == 1);
}

// A pin the script fires all the time (a prompt): never told, and not told when it stops a moment
// and starts again (the pending one is withdrawn when it repeats).
TEST(Pins_ScriptsOwnRepeatsNeverTold) {
    PinSim s;

    for (int i = 0; i < 300; ++i) {
        s.Fire(3, 1.f);
        s.Wait(100);
    }

    s.Wait(5000); // a pause shorter than 20 s
    s.Fire(3, 1.f);
    s.Wait(100);
    s.Fire(3, 1.f);
    s.Wait(2000);
    CHECK(s.told.empty());
    CHECK(s.filter.Repeating() == 1);
}

// Fired with our 47 elsewhere, or with no place to tell: the script's own (it fires in the
// partner's game too).
TEST(Pins_NotOursWhenFarOrPlaceless) {
    PinSim s;
    CHECK(s.Fire(4, 12.f) == PinVerdict::NotAtIt);
    CHECK(s.Fire(5, -1.f) == PinVerdict::NoPlace);
    CHECK(s.Fire(6, 2.f, false) == PinVerdict::NotSharedKind);
    CHECK(s.Fire(7, 2.f, true, false) == PinVerdict::SharingOff);
    CHECK(s.Fire(8, 2.f, true, true, false) == PinVerdict::ValueCantSend);
    s.Wait(2000);
    CHECK(s.told.empty());
}

// A camera target (Dubai's window controls) is scanned from across the room: our doing within 40 m,
// where a switch must be within 4 m. The scan fires its pin once; it's told, and only once.
TEST(Pins_CameraScanFromAfarIsTold) {
    PinSim s;
    bool s_Note = false;
    CHECK(s.filter.Fired({ 20, 7, 0, 0 }, s.now, true, true, true, 18.f, s_Note, PinTuning::cameraReach) == PinVerdict::Candidate);
    CHECK(s.filter.Fired({ 21, 7, 0, 0 }, s.now, true, true, true, 18.f, s_Note) == PinVerdict::NotAtIt);  // a switch: too far
    CHECK(s.filter.Fired({ 22, 7, 0, 0 }, s.now, true, true, true, 55.f, s_Note, PinTuning::cameraReach) == PinVerdict::NotAtIt);
    s.Wait(2000);
    CHECK(s.told.size() == 1 && s.told[0].key == 20);
}

// Applied for the partner: when our game's script then fires it here, it isn't told back.
TEST(Pins_AppliedIsNotEchoed) {
    PinSim s;
    s.filter.Applied(9, 7, s.now);
    CHECK(s.Fire(9, 1.f) == PinVerdict::JustDone);
    s.Wait(1000);
    CHECK(s.told.empty());
    // Pressed again by our 47 later: told.
    s.Wait(3000);
    CHECK(s.Fire(9, 1.f) == PinVerdict::Candidate);
    s.Wait(2000);
    CHECK(s.told.size() == 1);
}

// Held (the press fires it twice within 1.5 s): the script's own pattern, not a press: not told.
// Two presses 3 s apart: both told.
TEST(Pins_TwoPressesApart) {
    PinSim s;
    s.Fire(10, 1.f);
    s.Wait(3000);
    s.Fire(10, 1.f);
    s.Wait(2000);
    CHECK(s.told.size() == 2);
}

// A minute in a busy level: 50 interactions the script pulses at random, 5 switches our 47
// presses now and then. Every press is told, nothing else is.
TEST(Pins_BusyLevel) {
    PinSim s;
    uint32_t r = 99;
    const auto Next = [&] { r = r * 1664525u + 1013904223u; return r >> 8; };
    std::vector<uint64_t> s_Pressed;

    // The script: interactions 100..149, each firing on its own beat (every 100 ms to 1 s, a little
    // early or late each time), from the level's start.
    std::vector<int> s_NextFire(50, 0);

    for (int s_Tick = 0; s_Tick < 3750; ++s_Tick) { // 60 s at 16 ms
        for (uint64_t k = 100; k < 150; ++k) {
            int& s_At = s_NextFire[k - 100];

            if (s_Tick >= s_At) {
                s.Fire(k, (k % 2) ? 2.f : -1.f);
                const int s_Period = 6 + static_cast<int>(k % 57);
                s_At = s_Tick + s_Period * (7 + static_cast<int>(Next() % 7)) / 10;
            }
        }

        // Our 47: one of switches 20..24, now and then (at least 2 s apart each).
        if (s_Tick % 400 == 200) {
            const uint64_t k = 20 + (s_Tick / 400) % 5;
            CHECK(s.Fire(k, 1.5f) == PinVerdict::Candidate);
            s_Pressed.push_back(k);
        }

        s.Wait(16);
    }

    s.Wait(2000);
    size_t s_Ours = 0, s_Script = 0;

    for (const auto& f : s.told)
        (f.key >= 20 && f.key < 25 ? s_Ours : s_Script)++;

    CHECK_MSG(s_Ours == s_Pressed.size() && s_Script == 0, "%zu of %zu presses told, %zu script pulses told", s_Ours, s_Pressed.size(), s_Script);
}

// Taken down and dragged off at once, mostly while still "falling" (the first 4 s): where it ends up
// is told once it lies still, however little of the drag came after the fall (it wasn't: the body
// lay where it fell in the partner's game whenever the drag's stream didn't get there).
TEST(Bodies_DragRightAfterTheTakedownIsTold) {
    BodySim s;
    s.Scan();
    s.t += 0.1;
    s.Drag(4.4f, 1.2f, true); // 3.7 s of drag, 0.3 m of it past the fall time
    s.Wait(3.0);
    CHECK_MSG(s.Count(BodyTold::Moved) == 1 && s.Count(BodyTold::Rest) == 0, "moved %zu, rest %zu", s.Count(BodyTold::Moved), s.Count(BodyTold::Rest));
    CHECK(!s.told.empty() && std::fabs(s.told.back().xf.pos.x - s.scan.xf.pos.x) < 0.01f);
    // And only once.
    s.Wait(30.0);
    CHECK(s.Count(BodyTold::Moved) == 1);
}

// Dartmoor: a knocked-out puppet's ragdoll landed 2.7 km away in one game, and the other game moved
// its body there too (where the game then counted it "dumped in the ocean").
TEST(Bodies_FlungBodyGoesBackAndIsntFollowed) {
    BodyRecord s_Body;
    CHECK(!BodyFlung(s_Body, { 2000.f, 0.f, 0.f }));          // no scan yet: nothing to compare
    s_Body.scanKnown = true;
    s_Body.scanPos = { 10.f, 20.f, 1.f };
    CHECK(!BodyFlung(s_Body, { 12.f, 21.f, 1.f }));           // dragged along
    CHECK(!BodyFlung(s_Body, { 10.f, 20.f, -60.f }));         // fell off a ledge, a long way
    CHECK(BodyFlung(s_Body, { 1700.f, 900.f, -40.f }));       // flung
    CHECK(!PeerBodyTooFar(1.6f));
    CHECK(!PeerBodyTooFar(600.f));                            // pushed off Dubai's tower
    CHECK(PeerBodyTooFar(2683.8f));
}

// ---- 0.15.0 sync fix 12.7: a body the partner drags keeps up with their stand-in -----------------
// Dartmoor (12.6): the body followed the stand-in 1.5-2 m behind all along a drag, and caught up only
// once they let go. A rough model of the game: a ragdoll lying on the ground (sliding friction mu),
// each frame given alpha * strength * (the speed change asked for); its speed measured over ~80 ms
// as the plugin does. alpha (how the game turns our pushes into speed) isn't known: tried over a
// range, from too weak to keep up at all to plenty.
namespace {
struct PullRun { float lagMean = 0.f, lagMax = 0.f, overshoot = 0.f, endOff = 0.f; };

// p_Old: 12.6's pull (a lead of 0.12 s, then min(4 x distance, 3.5 m/s), at most 2 m/s more a frame).
PullRun ModelDrag(bool p_Old, float p_Alpha, float p_Mu, float p_Strength) {
    using namespace coop;
    const float dt = 1.f / 60.f;
    Vec3 x {}, v {}, vs {}, want { 0.7f, 0.f, 0.f }, wantVel {};
    PullRun r;
    int n = 0;

    for (int i = 0; i < 60 * 9; ++i) {
        const float t = i * dt;
        const float pace = (t > 0.5f && t < 6.5f) ? 1.3f : 0.f; // dragged 6 s at 1.3 m/s, then let go
        want.x += pace * dt;
        wantVel.x += (pace - wantVel.x) * 0.3f;
        Vec3 change;

        if (p_Old) {
            const float lead = std::clamp(wantVel.x * 0.12f, -0.5f, 0.5f);
            const float e = want.x + lead - x.x;
            const float desired = std::fabs(e) > 0.12f ? std::copysign(std::min(4.f * std::fabs(e), 3.5f), e) : 0.f;
            change = { std::clamp(desired - vs.x, -2.f, 2.f), 0.f, 0.f };
        }
        else
            change = PullChange(x, vs, want, wantVel, t < 6.5f, true);

        v.x += p_Alpha * change.x * (p_Old ? 1.f : p_Strength) * 0.25f;
        const float f = p_Mu * 9.8f * dt;
        v.x = std::fabs(v.x) <= f ? 0.f : v.x - std::copysign(f, v.x);
        x.x += v.x * dt;
        vs.x += (v.x - vs.x) * (1.f - std::exp(-dt / 0.08f));

        if (t > 1.5f && t < 6.5f) {
            r.lagMean += want.x - x.x;
            r.lagMax = std::max(r.lagMax, std::fabs(want.x - x.x));
            ++n;
        }

        if (t > 6.5f)
            r.overshoot = std::max(r.overshoot, x.x - want.x);
    }

    r.lagMean /= static_cast<float>(n);
    r.endOff = std::fabs(want.x - x.x);
    return r;
}
}

TEST(Bodies_DraggedBodyKeepsUpWithTheDrag) {
    for (const float s_Mu : { 0.6f, 1.0f }) {
        for (const float s_Alpha : { 0.2f, 0.5f, 1.f, 2.f }) {
            const PullRun s_Old = ModelDrag(true, s_Alpha, s_Mu, 1.5f);
            const PullRun s_New = ModelDrag(false, s_Alpha, s_Mu, 1.5f);

            // Never further behind than 12.6's, and no more than 0.75 m behind on average.
            CHECK_MSG(s_New.lagMean <= s_Old.lagMean + 0.01f, "mu %.1f alpha %.1f: %.2f m behind, 12.6 %.2f", s_Mu, s_Alpha, s_New.lagMean, s_Old.lagMean);
            CHECK_MSG(s_New.lagMean < 0.75f, "mu %.1f alpha %.1f: %.2f m behind the drag", s_Mu, s_Alpha, s_New.lagMean);
            // Let go: it stops where it was left, not past it, and doesn't lie off.
            CHECK_MSG(s_New.overshoot < 0.1f, "mu %.1f alpha %.1f: slid %.2f m past the place", s_Mu, s_Alpha, s_New.overshoot);
            CHECK_MSG(s_New.endOff < 0.6f, "mu %.1f alpha %.1f: lies %.2f m off", s_Mu, s_Alpha, s_New.endOff);
        }
    }

    // Where 12.6's couldn't keep up at all (it fell metres behind), the new one does.
    const PullRun s_Old = ModelDrag(true, 0.2f, 1.0f, 1.5f), s_New = ModelDrag(false, 0.2f, 1.0f, 1.5f);
    CHECK_MSG(s_Old.lagMean > 1.5f, "12.6's kept up in the model (%.2f m): the model isn't the case seen", s_Old.lagMean);
    CHECK_MSG(s_New.lagMean < 0.75f, "%.2f m behind", s_New.lagMean);
}

// Not held (put where the partner left it): as before, at walking pace, and it stops there.
TEST(Bodies_MovedBodyStillEasesIntoPlace) {
    using namespace coop;
    const Vec3 s_Far = PullChange({ 0, 0, 0 }, { 0, 0, 0 }, { 5, 0, 0 }, { 0, 0, 0 }, false, false);
    CHECK(std::fabs(s_Far.x - 2.f) < 1e-4f); // (2.5 m/s wanted, at most 2 m/s more a frame)
    const Vec3 s_There = PullChange({ 0, 0, 0 }, { 0, 0, 0 }, { 0.1f, 0, 0 }, { 0, 0, 0 }, false, false);
    CHECK(std::fabs(s_There.x) < 1e-4f);
    // Held and the drag stands still, close: nothing.
    const Vec3 s_Rest = PullChange({ 0, 0, 0 }, { 0, 0, 0 }, { 0.05f, 0, 0 }, { 0, 0, 0 }, true, true);
    CHECK(std::fabs(s_Rest.x) < 1e-4f);
}

// ---- 0.15.0 sync fix 12.10: a dragged body lies the way the partner's does -----------------------
namespace {
coop::Quat Yaw(float p_Rad) { return { 0.f, 0.f, std::sin(p_Rad * 0.5f), std::cos(p_Rad * 0.5f) }; }
// Lying on its back: rolled 90 degrees about its length (local x), then turned p_Rad about the
// vertical. (Two of its axes lie flat then, its length and its width: either reads the turn.)
coop::Quat Lying(float p_Rad) {
    const coop::Quat r { std::sin(0.785398f), 0.f, 0.f, std::cos(0.785398f) }; // 90 deg about x
    const coop::Quat y = Yaw(p_Rad);
    // y * r (Hamilton): r first, then the turn.
    return coop::Normalize({ y.w * r.x + y.x * r.w + y.y * r.z - y.z * r.y, y.w * r.y - y.x * r.z + y.y * r.w + y.z * r.x,
        y.w * r.z + y.x * r.y - y.y * r.x + y.z * r.w, y.w * r.w - y.x * r.x - y.y * r.y - y.z * r.z });
}
}

TEST(Bodies_TurnMathMatchesTheGame) {
    using namespace coop;
    // A turn of 30 degrees about the vertical: its x axis points 30 degrees round from x, anticlockwise.
    const Vec3 x = AxisOf(Yaw(0.5236f), 0);
    CHECK(std::fabs(x.x - 0.866f) < 1e-3f && std::fabs(x.y - 0.5f) < 1e-3f && std::fabs(x.z) < 1e-3f);
    float h = 0.f;
    CHECK(AxisHeading(Yaw(0.5236f), 0, h) && std::fabs(h - 0.5236f) < 1e-3f);
    // Standing upright, z is no use as a heading; lying, the length is found and read.
    CHECK(!AxisHeading(Yaw(0.3f), 2, h));
    const int a = LyingAxis(Lying(1.f));
    CHECK(a >= 0);
    CHECK(AxisHeading(Lying(1.f), a, h));
    float h2 = 0.f;
    CHECK(AxisHeading(Lying(1.4f), a, h2) && std::fabs(HeadingDiff(h2, h) - 0.4f) < 1e-3f);
    // Wrapped the short way round.
    CHECK(std::fabs(HeadingDiff(3.0f, -3.0f) - (6.0f - 6.2831853f)) < 1e-4f);
    CHECK(std::fabs(HeadingDiff(-3.0f, 3.0f) + (6.0f - 6.2831853f)) < 1e-4f);
}

// A rough model of a ragdoll turning on the ground (spin friction, each frame given alpha times the
// change asked for), its turning speed measured over ~80 ms as the plugin does. 12.7: nothing
// turned it, it swung on as it was set going. Now it comes round to the partner's heading and
// stays there, also while their drag turns it.
namespace {
struct TurnRun { float settleOff = 0.f, overshoot = 0.f, followOff = 0.f; };
TurnRun ModelTurn(float p_Alpha, float p_StartOff, float p_StartRate, bool p_Turned) {
    const float dt = 1.f / 60.f;
    float th = p_StartOff, w = p_StartRate, ws = p_StartRate, want = 0.f;
    TurnRun r;

    for (int i = 0; i < 60 * 8; ++i) {
        const float t = i * dt;
        if (t > 4.f && t < 6.f)
            want += 0.6f * dt; // the partner rounds a corner
        const float off = coop::HeadingDiff(want, th);
        if (p_Turned)
            w += p_Alpha * coop::TurnChange(off, ws) * 0.25f;
        const float f = 1.5f * dt; // spin friction
        w = std::fabs(w) <= f ? 0.f : w - std::copysign(f, w);
        th += w * dt;
        ws += (w - ws) * (1.f - std::exp(-dt / 0.08f));
        if (t > 2.5f && t < 4.f)
            r.settleOff = std::max(r.settleOff, std::fabs(coop::HeadingDiff(want, th)));
        if (t > 4.5f && t < 6.f)
            r.followOff = std::max(r.followOff, std::fabs(coop::HeadingDiff(want, th)));
        if (t < 4.f && std::copysign(1.f, coop::HeadingDiff(want, th)) != std::copysign(1.f, p_StartOff == 0.f ? -p_StartRate : -p_StartOff))
            r.overshoot = std::max(r.overshoot, std::fabs(coop::HeadingDiff(want, th)));
    }

    return r;
}
}

TEST(Bodies_DraggedBodyTurnsToLieAsTheirsDoes) {
    for (const float s_Alpha : { 0.5f, 1.f, 2.f }) {
        // 2 rad off (115 degrees), and swinging the wrong way at 3 rad/s.
        const TurnRun s_Run = ModelTurn(s_Alpha, 2.f, 3.f, true);
        CHECK_MSG(s_Run.settleOff < 0.2f, "alpha %.1f: still %.2f rad off after 2.5 s", s_Alpha, s_Run.settleOff);
        CHECK_MSG(s_Run.followOff < 0.45f, "alpha %.1f: %.2f rad behind the partner's turn", s_Alpha, s_Run.followOff);
    }

    // Without the turning, the model is the case seen: it ends wherever its swing left it.
    const TurnRun s_Loose = ModelTurn(1.f, 2.f, 3.f, false);
    CHECK_MSG(s_Loose.settleOff > 0.5f, "the loose body came round by itself in the model (%.2f rad)", s_Loose.settleOff);
}

// ---- 0.15.0 sync fix 12.11: the partner sitting down doesn't sit our 47 down --------------------
// The pins of Player 2's interactions in Mendoza, as Player 2's log has them (times in s).
namespace {
using Pins = std::vector<std::pair<double, uint32_t>>;

// Fed in, then run on until all is due; returns the pins done here, and the interactions dropped.
std::vector<coop::HeldPin> RunPins(coop::PostureFilter& f, uint64_t p_Key, const Pins& p_Pins, std::vector<uint64_t>& p_Dropped) {
    std::vector<coop::HeldPin> s_Out;
    size_t i = 0;
    const double s_End = p_Pins.back().first + 1.0;

    for (double t = p_Pins.front().first; t < s_End; t += 1.0 / 60.0) {
        while (i < p_Pins.size() && p_Pins[i].first <= t) {
            f.Add({ p_Key, p_Pins[i].second, 0, 0, p_Pins[i].first });
            ++i;
        }

        f.Due(t, s_Out, p_Dropped);
    }

    return s_Out;
}

constexpr uint32_t c_Started = 0x7b2baf46, c_Completed = 0xb809decd;
}

TEST(Script_PartnerSittingDownIsntDoneHere) {
    coop::PostureFilter f;
    std::vector<uint64_t> s_Dropped;

    // 16:19:16 sat down on the bench, 16:19:40 stood up: Started, Completed and d3852fa2 at once.
    auto s_Done = RunPins(f, 7, { { 16.459, c_Started }, { 16.459, c_Completed }, { 16.4595, 0xd3852fa2 } }, s_Dropped);
    CHECK(s_Done.empty());
    CHECK(s_Dropped.size() == 1 && s_Dropped[0] == 7);
    s_Done = RunPins(f, 7, { { 40.121, c_Started }, { 40.121, c_Completed }, { 40.1215, 0xd3852fa2 } }, s_Dropped);
    CHECK(s_Done.empty());
    CHECK(s_Dropped.size() == 2);
    CHECK(f.Held() == 0);
}

TEST(Script_PartnersSwitchIsStillDoneHere) {
    coop::PostureFilter f;
    std::vector<uint64_t> s_Dropped;

    // 16:14:25, five pins over 0.4 s: all done here, in order.
    const Pins s_Lever = { { 25.948, 0xd3852fa2 }, { 25.9481, c_Started }, { 26.218, 0x74ac6561 }, { 26.2181, 0x65b54393 }, { 26.313, c_Completed } };
    auto s_Done = RunPins(f, 9, s_Lever, s_Dropped);
    CHECK(s_Dropped.empty());
    CHECK_MSG(s_Done.size() == s_Lever.size(), "%zu of %zu done", s_Done.size(), s_Lever.size());

    for (size_t i = 0; i < s_Done.size() && i < s_Lever.size(); ++i)
        CHECK(s_Done[i].pin == s_Lever[i].second);

    // 16:25:46, seven pins over 2.4 s: all done here.
    const Pins s_Hold = { { 46.683, 0xd3852fa2 }, { 47.544, c_Started }, { 47.999, 0x03ab55f7 }, { 48.311, 0x9aa2044d },
        { 48.624, 0xeda534db }, { 48.653, 0x74ac6561 }, { 49.092, c_Completed } };
    s_Done = RunPins(f, 11, s_Hold, s_Dropped);
    CHECK(s_Dropped.empty());
    CHECK(s_Done.size() == s_Hold.size());

    // Held only a moment: the first is done here 0.2 s after it came.
    coop::PostureFilter g;
    g.Add({ 3, 0xd3852fa2, 0, 0, 10.0 });
    std::vector<coop::HeldPin> s_Out;
    g.Due(10.15, s_Out, s_Dropped);
    CHECK(s_Out.empty());
    g.Due(10.21, s_Out, s_Dropped);
    CHECK(s_Out.size() == 1);
}

TEST(Script_InteractionThatMovedOur47IsBlocked) {
    coop::PostureFilter f;
    f.Block(5);
    CHECK(!f.Add({ 5, 0x74ac6561, 0, 0, 1.0 }));
    CHECK(f.Add({ 6, 0x74ac6561, 0, 0, 1.0 }));
    f.Clear();
    CHECK(f.Add({ 5, 0x74ac6561, 0, 0, 1.0 })); // a new mission
}

// ---- 0.15.0 sync fix 15 -------------------------------------------------------------------------
TEST(Pins15_SwitchThroughAFreezeIsStillDone) {
    std::vector<uint64_t> s_Dropped;
    std::vector<coop::HeldPin> s_Out;

    // A lever: 0.4 s from start to end in the partner's game, but both came in one frame here.
    coop::PostureFilter f;
    CHECK(f.Add({ 9, c_Started, 0, 0, 30.0, 25.948 }));
    CHECK(f.Add({ 9, 0x74ac6561, 0, 0, 30.0, 26.218 }));
    CHECK(f.Add({ 9, c_Completed, 0, 0, 30.0, 26.313 }));
    f.Due(30.5, s_Out, s_Dropped);
    CHECK(s_Dropped.empty());
    CHECK(s_Out.size() == 3);

    // Sitting down: at once there, apart here.
    s_Out.clear();
    CHECK(f.Add({ 7, c_Started, 0, 0, 40.0, 35.0 }));
    CHECK(f.Add({ 7, c_Completed, 0, 0, 40.12, 35.0 }));
    f.Due(40.5, s_Out, s_Dropped);
    CHECK(s_Out.empty());
    CHECK(s_Dropped.size() == 1);

    // From a partner with an older version (no time told): by when they came.
    CHECK(f.Add({ 5, c_Started, 0, 0, 50.0 }));
    CHECK(f.Add({ 5, c_Completed, 0, 0, 50.0 }));
    f.Due(50.5, s_Out, s_Dropped);
    CHECK(s_Dropped.size() == 2);
}

TEST(Pins15_TimeSetOffIsKept) {
    coop::PinFilter f;
    bool s_Note = false;
    CHECK(f.Fired({ 9, c_Started, 0, 0 }, 123456, true, true, true, 0.5f, s_Note) == coop::PinVerdict::Candidate);
    std::vector<coop::PinFire> s_Out;
    f.Due(130000, s_Out);
    CHECK(s_Out.size() == 1 && s_Out[0].at == 123456);
}

TEST(Doors15_NpcsDoorIsToldAndNotEchoed) {
    using namespace coop;
    DoorState a, b; // a: the game that runs the NPC; b: where it is a puppet
    CHECK(!DoorNews(a, false, 0.0));
    CHECK(!DoorNews(b, false, 0.0));

    // Opened by the NPC: told, and done there.
    CHECK(DoorNews(a, true, 1.0));
    CHECK(WhoseDoor(a, true, false, true, false) == DoorTold::OurNpc);
    CHECK(PeerDoor(b, true, true, false, 1.0));

    // The door there needs a moment: that isn't somebody closing it.
    CHECK(!DoorNews(b, false, 1.1));
    CHECK(!DoorNews(b, false, 1.4));
    CHECK(!DoorNews(b, true, 1.5));
    CHECK(!DoorNews(b, true, 9.0));

    // Falls shut after the NPC has walked on: told too, once.
    CHECK(DoorNews(a, false, 5.0));
    CHECK(WhoseDoor(a, false, false, false, false) == DoorTold::OurNpc);
    CHECK(!DoorNews(a, false, 5.1));
    CHECK(PeerDoor(b, false, true, true, 5.0));
    CHECK(!DoorNews(b, false, 5.2));

    // And both know it was used, for a partner who comes back.
    CHECK(a.changed && b.changed);
}

TEST(Doors15_OnlyOursAreTold) {
    using namespace coop;
    DoorState d;
    DoorNews(d, false, 0.0);
    CHECK(DoorNews(d, true, 1.0));
    CHECK(WhoseDoor(d, true, false, false, true) == DoorTold::No); // by a puppet
    CHECK(DoorNews(d, false, 2.0));
    CHECK(WhoseDoor(d, false, false, false, false) == DoorTold::No); // by nobody near
    CHECK(!d.changed);
    CHECK(DoorNews(d, true, 3.0));
    CHECK(WhoseDoor(d, true, true, false, false) == DoorTold::Ours);
    CHECK(d.changed);

    // Refused here (locked): taken as it is, the partner's isn't shut for it.
    DoorState e;
    DoorNews(e, false, 0.0);
    CHECK(PeerDoor(e, true, true, false, 1.0));
    CHECK(!DoorNews(e, false, 1.5));
    CHECK(!DoorNews(e, false, 2.6));
    CHECK(!DoorNews(e, false, 3.0));
    CHECK(!e.changed);

    // Our 47 closes it again after it opened: told.
    DoorState g;
    DoorNews(g, false, 0.0);
    CHECK(PeerDoor(g, true, true, false, 1.0));
    CHECK(!DoorNews(g, true, 1.2));
    CHECK(DoorNews(g, false, 1.4));
    CHECK(WhoseDoor(g, false, true, false, false) == DoorTold::Ours);

    // Already so: nothing to do.
    CHECK(!PeerDoor(g, false, true, false, 2.0));
}

TEST(Doors20_LockShotOpenIsTold) {
    using namespace coop;
    DoorState a, b; // a: the player who shoots the lock; b: the partner's game
    CHECK(!LockNews(a, true, 8.f, 0.0)); // found locked: no news
    CHECK(!LockNews(b, true, 30.f, 0.0));
    CHECK(!DoorNews(a, false, 0.0));
    CHECK(!DoorNews(b, false, 0.0));

    CHECK(LockNews(a, false, 8.f, 10.0));
    CHECK(!LockNews(a, false, 8.f, 10.1)); // once
    CHECK(PeerUnlock(b, true, true));

    // The lock there may take a frame more: at worst told back once, and that asks nothing of a.
    LockNews(b, true, 30.f, 10.2);
    LockNews(b, false, 30.f, 10.3);
    CHECK(!PeerUnlock(a, true, false));
    CHECK(!LockNews(a, false, 8.f, 10.4));

    // It swings open 8 m away with nobody at it: that shot's, told and done there.
    CHECK(DoorNews(a, true, 11.0));
    CHECK(ShotOpen(a, true, false, 8.f, 11.0));
    CHECK(WhoseDoor(a, true, ShotOpen(a, true, false, 8.f, 11.0), false, false) == DoorTold::Ours);
    CHECK(PeerDoor(b, true, true, false, 11.0));
    CHECK(!DoorNews(b, true, 11.5));
}

TEST(Doors20_ScriptsLocksStayTheScripts) {
    using namespace coop;
    DoorState d;
    LockNews(d, true, 90.f, 0.0);
    CHECK(!LockNews(d, false, 90.f, 1.0)); // far from our 47
    CHECK(!d.unlocked);
    CHECK(!ShotOpen(d, true, false, 10.f, 2.0));   // nobody shot it
    CHECK(ShotOpen(d, true, true, 10.f, 2.0));     // burst
    CHECK(!ShotOpen(d, true, true, 60.f, 2.0));    // burst out of our reach
    CHECK(!ShotOpen(d, false, true, 10.f, 2.0));   // shutting isn't a shot's doing

    // Locks again: a partner who comes back isn't told of the old unlock.
    LockNews(d, true, 5.f, 3.0);
    CHECK(LockNews(d, false, 5.f, 4.0));
    CHECK(d.unlocked);
    CHECK(!ShotOpen(d, true, false, 5.f, 30.0));   // long after
    LockNews(d, true, 5.f, 31.0);
    CHECK(!d.unlocked);
}

TEST(Doors20_UnlockNeverAskedOfADoorWithoutALock) {
    using namespace coop;
    DoorState d;
    CHECK(!PeerUnlock(d, false, false));
    CHECK(!PeerUnlock(d, false, true));
    CHECK(!PeerUnlock(d, true, false)); // already open
    CHECK(PeerUnlock(d, true, true));
}

TEST(Doors21_OpenedWithALockpick) {
    using namespace coop;
    // The lock gives up under the pick: told at once, and opening the door has nothing to add.
    DoorState a;
    LockNews(a, true, 1.f, 0.0);
    CHECK(LockNews(a, false, 1.f, 5.0));
    CHECK(!UnlockedByOpening(a, true, true, false));

    // It had given up before the doors were found: told by the opening, once.
    DoorState b;
    LockNews(b, false, 1.f, 0.0);
    CHECK(!UnlockedByOpening(b, false, true, false)); // closing says nothing
    CHECK(!UnlockedByOpening(b, true, false, false)); // no lock to speak of
    CHECK(!UnlockedByOpening(b, true, true, true));   // still locked behind our 47: as it is
    CHECK(UnlockedByOpening(b, true, true, false));
    CHECK(!UnlockedByOpening(b, true, true, false));

    // There: undone if it is locked, nothing if it isn't.
    DoorState c;
    LockNews(c, true, 40.f, 0.0);
    CHECK(PeerUnlock(c, true, true));
}

namespace {
coop::Transform At(float x, float y, float z) {
    coop::Transform s_Xf;
    s_Xf.pos = { x, y, z };
    s_Xf.rot = { 0.f, 0.f, 0.f, 1.f };
    return s_Xf;
}
}

TEST(HandProps21_UmbrellaShownInTheHand) {
    using namespace coop;
    HandProp u;
    const Vec3 far { 5.f, 0.f, 0.f }, spot { 0.f, 0.f, 0.f };
    const Transform hand = At(0.2f, -0.3f, 1.2f);

    CHECK(WatchHandProp(u, false, hand, far, 0.0) == PropNews::None);  // hidden, 47 on its way
    CHECK(WatchHandProp(u, false, hand, spot, 1.0) == PropNews::None);
    CHECK(WatchHandProp(u, true, hand, spot, 1.1) == PropNews::None);  // shown: not told on a flicker
    CHECK(WatchHandProp(u, true, hand, spot, 1.5) == PropNews::Held);
    CHECK(WatchHandProp(u, true, hand, spot, 1.6) == PropNews::None);
    CHECK(WatchHandProp(u, true, At(0.2f, -0.25f, 1.2f), spot, 1.7) == PropNews::Moved);
    CHECK(WatchHandProp(u, true, At(0.2f, -0.25f, 1.2f), spot, 6.0) == PropNews::Moved); // told again now and then
    CHECK(WatchHandProp(u, false, hand, spot, 7.0) == PropNews::None);
    CHECK(WatchHandProp(u, false, hand, spot, 7.4) == PropNews::Gone);
    CHECK(WatchHandProp(u, false, hand, spot, 9.0) == PropNews::None);

    // And again the next time.
    WatchHandProp(u, true, hand, spot, 10.0);
    CHECK(WatchHandProp(u, true, hand, spot, 10.4) == PropNews::Held);
}

TEST(HandProps21_FurnitureIsLeftAlone) {
    using namespace coop;
    HandProp table, leaning, ground;
    const Vec3 spot { 0.f, 0.f, 0.f };

    // A bar table right beside 47: always shown there.
    for (double t = 0.0; t < 5.0; t += 0.1)
        CHECK(WatchHandProp(table, true, At(0.5f, 0.f, 0.9f), spot, t) == PropNews::None);

    // Something on the ground that comes on (a marker): not in a hand.
    WatchHandProp(ground, false, At(0.f, 0.f, 0.f), spot, 0.0);
    for (double t = 0.1; t < 2.0; t += 0.1)
        CHECK(WatchHandProp(ground, true, At(0.f, 0.f, 0.05f), spot, t) == PropNews::None);

    // Leaning by the wall and taken up: held; put back: gone.
    CHECK(WatchHandProp(leaning, true, At(0.8f, 0.2f, 0.5f), spot, 0.0) == PropNews::None);
    WatchHandProp(leaning, true, At(0.2f, -0.2f, 1.1f), spot, 1.0);
    CHECK(WatchHandProp(leaning, true, At(0.2f, -0.2f, 1.1f), spot, 1.4) == PropNews::Held);
    WatchHandProp(leaning, true, At(0.8f, 0.2f, 0.5f), spot, 2.0);
    CHECK(WatchHandProp(leaning, true, At(0.8f, 0.2f, 0.5f), spot, 2.4) == PropNews::Gone);
    CHECK(WatchHandProp(leaning, true, At(0.8f, 0.2f, 0.5f), spot, 3.0) == PropNews::None);
}

TEST(HandProps21_TextThereAndBack) {
    using namespace coop;
    uint64_t s_Key = 0;
    bool s_Held = false;
    Transform s_At, s_Out;
    s_At.pos = { -123.456f, 78.9f, -3.2f };
    s_At.rot = { 0.5f, -0.5f, 0.5f, 0.5f };
    CHECK(SplitHandProp(JoinHandProp(0xFEDCBA9876543211ull, &s_At), s_Key, s_Held, s_Out));
    CHECK(s_Key == 0xFEDCBA9876543211ull && s_Held);
    CHECK(Distance(s_At.pos, s_Out.pos) < 0.002f);
    CHECK(std::fabs(s_Out.rot.y + 0.5f) < 0.001f);
    CHECK(SplitHandProp(JoinHandProp(42, nullptr), s_Key, s_Held, s_Out) && s_Key == 42 && !s_Held);

    for (const char* s_Bad : { "", "x", "0 -", "5", "5 1 2 3", "5 1 2 3 0 0 0 0", "5 nan 2 3 0 0 0 1", "5 1e9 0 0 0 0 0 1", "5 1 2 3 0 0 0 9", "5 --" })
        CHECK(!SplitHandProp(s_Bad, s_Key, s_Held, s_Out));

    CHECK(!SplitHandProp(std::string(5000, '1'), s_Key, s_Held, s_Out));
}

TEST(HandProps21_KeptFarAwayUntilUsed) {
    using namespace coop;
    // Parked at the level's origin (taken as shown there, nobody looks) and brought into the hand.
    HandProp u;
    const Vec3 spot { 100.f, 50.f, 3.f };
    const Transform hand = At(100.2f, 49.8f, 4.2f);
    CHECK(WatchHandProp(u, true, At(0.f, 0.f, 0.f), spot, 0.0) == PropNews::None);
    WatchHandProp(u, true, hand, spot, 1.0);
    CHECK(WatchHandProp(u, true, hand, spot, 1.4) == PropNews::Held);

    // 47 walks off and leaves it hanging there: out of its hands.
    const Vec3 away { 103.f, 50.f, 3.f };
    WatchHandProp(u, true, hand, away, 2.0);
    CHECK(WatchHandProp(u, true, hand, away, 2.4) == PropNews::Gone);
}

// The times are those of the session on 28 December 2026 in Whittleton Creek and Berlin.
TEST(Finds22_CluesAreToldFromSodaCans) {
    using namespace coop;
    const std::string c_Documents = "d41bf28a-67bb-4ce9-980d-301237f7c272", c_Can = "004ecac9-6aee-4b30-a073-4399a94535d8",
        c_Box = "0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f", c_Earpiece = "7bb00000-0000-0000-0000-000000000001";
    FindWatch w;

    w.OnEvent("ItemPickedUp", c_Can, 73.1, 10.0);
    w.OnEvent("HoldingIllegalWeapon", "", 73.1, 10.0);
    w.OnEvent("setpieces", "", 73.1, 10.0);
    CHECK(!w.TakeFind(c_Can, 10.1));

    w.OnEvent("ItemPickedUp", c_Documents, 80.25, 17.0);
    w.OnEvent("One_Clue_Found", "", 80.25, 17.0);
    w.OnEvent("When_Clue_Found", "", 80.25, 17.0);
    CHECK(!w.TakeFind(c_Can, 17.1));
    CHECK(w.TakeFind("D41BF28A-67BB-4CE9-980D-301237F7C272", 17.2)); // the item list writes them in capitals
    CHECK(!w.TakeFind(c_Documents, 17.3));                            // once

    // The level's word may come first.
    w.OnEvent("Two_Clues_Found", "", 236.8, 60.0);
    w.OnEvent("ItemPickedUp", c_Box, 236.8, 60.0);
    CHECK(w.TakeFind(c_Box, 60.2));

    w.OnEvent("ItemPickedUp", c_Earpiece, 185.490875, 90.0);
    w.OnEvent("EarpieceObjectiveComplete", "", 185.490875, 90.0);
    CHECK(w.TakeFind(c_Earpiece, 90.2));

    // A level's event a moment later has nothing to do with it, and an old pick is forgotten.
    w.OnEvent("ItemPickedUp", c_Can, 300.0, 100.0);
    w.OnEvent("Three_Clues_Found", "", 300.4, 100.4);
    CHECK(!w.TakeFind(c_Can, 100.5));
    w.OnEvent("ItemPickedUp", c_Box, 400.0, 200.0);
    w.OnEvent("Three_Clues_Found", "", 400.0, 200.0);
    CHECK(!w.TakeFind(c_Box, 204.0));
    CHECK(w.PickedSince(c_Box, 199.9));
    CHECK(!w.PickedSince(c_Box, 200.1));

    // Events without a time say nothing.
    w.OnEvent("ItemPickedUp", c_Can, 0.0, 300.0);
    w.OnEvent("One_Clue_Found", "", 0.0, 300.0);
    CHECK(!w.TakeFind(c_Can, 300.1));
}

TEST(Finds22_AnObjectiveIsNeverLeftUnfinishable) {
    using namespace coop;
    CHECK(AfterGiving(true, false, false, 0.5) == FindEnd::Wait);
    CHECK(AfterGiving(true, true, false, 0.5) == FindEnd::Hide);
    CHECK(AfterGiving(true, false, true, 2.5) == FindEnd::Leave); // the game never saw it: ours stays to be taken
    CHECK(AfterGiving(false, false, true, 2.5) == FindEnd::Hide);
    CHECK(AfterGiving(false, false, false, 2.5) == FindEnd::Leave); // our 47 got none (sync fix 25): never lost
    CHECK(OneForEach("1066917F-2E04-4C54-B8CB-55CB1DCC2F26"));
    CHECK(!OneForEach("0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f"));

    uint64_t s_Key = 0;
    std::string s_Id;
    CHECK(SplitFind("6672714803861258242 0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f", s_Key, s_Id));
    CHECK(s_Key == 6672714803861258242ull && s_Id == "0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f");

    for (const char* s_Bad : { "", " ", "5", "0 0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f", "x 0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f", "5 0f901c2c",
             "5 0f901c2c-3bcc-42f8-abc0-1f9b81fcd72fa", "5 0f901c2c-3bcc-42f8-abc0_1f9b81fcd72f", "5 zf901c2c-3bcc-42f8-abc0-1f9b81fcd72f",
             "123456789012345678901 0f901c2c-3bcc-42f8-abc0-1f9b81fcd72f" })
        CHECK(!SplitFind(s_Bad, s_Key, s_Id));
}

TEST(Cameras22_BrokenForBoth) {
    using namespace coop;
    DeviceState a, b;
    CHECK(WatchDevice(a, false, false) == DeviceNews::None);
    CHECK(WatchDevice(b, false, false) == DeviceNews::None);
    CHECK(WatchDevice(a, true, false) == DeviceNews::Destroyed);
    CHECK(WatchDevice(a, true, false) == DeviceNews::None);
    CHECK(PeerDevice(b, DeviceNews::Destroyed));
    CHECK(WatchDevice(b, true, false) == DeviceNews::None); // not told back
    CHECK(!PeerDevice(b, DeviceNews::Destroyed));           // told again (a rejoin): nothing

    // Broken before it was first looked at: no news.
    DeviceState c;
    CHECK(WatchDevice(c, true, false) == DeviceNews::None);

    // One not found here is never commanded.
    DeviceState d;
    CHECK(!PeerDevice(d, DeviceNews::Destroyed));

    // The recorder: on tape in both, wiped by one.
    DeviceState r, s;
    WatchDevice(r, false, false);
    CHECK(WatchDevice(r, false, true) == DeviceNews::None);
    WatchDevice(s, false, true);
    CHECK(WatchDevice(r, false, false) == DeviceNews::Erased);
    CHECK(PeerDevice(s, DeviceNews::Erased));
    CHECK(WatchDevice(s, false, false) == DeviceNews::None);
    CHECK(!PeerDevice(s, DeviceNews::Erased));

    // Smashed with the tape in it: that is all there is to say.
    DeviceState t;
    WatchDevice(t, false, true);
    CHECK(WatchDevice(t, true, false) == DeviceNews::Destroyed);
}

TEST(Kills22_NeckSnappedWhileOut) {
    using namespace coop;
    HeldDownState s;
    CHECK(!KilledWhileOut(s, false, true));  // put down this instant, the game hasn't caught up
    CHECK(!KilledWhileOut(s, true, true));   // out cold (the game calls that "dead" too)
    CHECK(!KilledWhileOut(s, true, true));
    CHECK(KilledWhileOut(s, false, true));   // and now dead
    HeldDownState w;
    CHECK(!KilledWhileOut(w, true, true));
    CHECK(!KilledWhileOut(w, false, false)); // woken up: not killed
}

// ---- 0.15.0 sync fix 23: every clue, things thrown, cases put down, body bags ----------------------------
#include "coop/Flights.h"
#include "coop/GameEvents.h"
#include "coop/LevelNews.h"
#include "coop/LevelStates.h"

// The names every mission's objectives and challenges wait for: which are for both players.
TEST(News23_WhichAnnouncementsAreShared) {
    for (const char* s_Name : { "One_Clue_Found", "Three_Clues_Found", "AllCluesCollected", "ButlerRoomCluesFound", "RebeckaRoomCluesFound", "EmmaGregoryRoomCluesFound",
             "ZacharyRoomClueFound", "GreenHouseClueFound", "TreasureFound", "KeyPieceFound", "DiskPieceFound", "IntelGatheredEvent", "UncoveredEvidence", "LaptopHacked",
             "CaseFileAcquired", "BothCasePartsAcquired", "DataGot", "McGuffinGotEvent", "EarpieceObjectiveComplete", "VirusDestroyed", "ConstantSecured", "QRCODE_03",
             "IdentifyMaelstrom", "Event_DugUp", "BunkerUnlocked", "MilitiaAgendaRevealed", "TokensFound", "C_Tokens_Found", "DIARYFOUND",
             "Who_Clue_Found", "What_Clue_Found", "When_Clue_Found", "All_Clues_Found_Optional", "FirstPieceFound", "SecretTunnel_Event", "UNLOCK_KEYPAD" })
        CHECK_MSG(coop::IsLevelNews(s_Name), "%s not shared", s_Name);

    // One player's own, an NPC's, a clock's, or gone wrong.
    for (const char* s_Name : { "Kill", "ItemPickedUp", "BodyFound", "AccidentBodyFound", "TargetEscaped", "TargetPicked", "StartingSuit", "DiamondsSecured", "Laptop_Destroyed",
             "BeginTimer", "EndTimer", "exit_gate", "Soders_Dead", "47_Infected", "Guard_FoundItem", "KatanaLost", "FailThis", "Diana_Fail", "Coop_Find", "ArtefactPiecesFound",
             "LASER_TIMER_ON", "Deactivate_NoBodyFound", "", "x", "Two Clues Found", "Clue\"Found" })
        CHECK_MSG(!coop::IsLevelNews(s_Name), "%s shared", s_Name);

    CHECK(coop::NewsFamily("One_Clue_Found") == coop::NewsFamily("Two_Clues_Found") && coop::NewsFamily("Three_Clues_Found") == coop::NewsFamily("Two_Clues_Found"));
    CHECK(coop::NewsFamily("ButlerRoomCluesFound") != coop::NewsFamily("RebeckaRoomCluesFound"));
}

// Two levels, each counting its own clues ("One_Clue_Found", "Two_Clues_Found"...). Some finds one level counts
// for both by itself (the find was given, the switch shared), others only the finder's does.
TEST(News23_BothLevelsEndWithTheSameCount) {
    static const char* c_Names[] = { "One_Clue_Found", "Two_Clues_Found", "Three_Clues_Found" };
    std::mt19937 s_Rng(23);
    int s_Replays = 0;

    for (int s_Run = 0; s_Run < 400; ++s_Run) {
        coop::LevelNews s_News[2];
        int s_Counter[2] {}, s_Total[2] {}, s_Steps[2] {};
        struct Later { double at; int who; std::string text; };
        std::vector<Later> s_Mail, s_OwnCount;
        double s_FindAt[3];
        int s_Who[3];
        bool s_Alone[3];
        double t = 5.0;

        for (int i = 0; i < 3; ++i) {
            s_FindAt[i] = t;
            t += 7.0 + (s_Rng() % 100) * 0.2;
            s_Who[i] = s_Rng() % 2;
            s_Alone[i] = s_Rng() % 3 == 0;
        }

        const auto s_Announce = [&](int w, const std::string& p_Name, double now) {
            ++(p_Name == "DataGot" ? s_Steps : s_Total)[w];

            if (s_News[w].OnOwn(p_Name))
                s_Mail.push_back({ now + 0.02, 1 - w, s_News[w].Text(p_Name) });
        };

        for (double now = 0.0; now < t + 30.0; now += 0.1) {
            for (int i = 0; i < 3; ++i) {
                if (now >= s_FindAt[i]) {
                    s_FindAt[i] = 1e9;
                    s_Announce(s_Who[i], c_Names[s_Counter[s_Who[i]]++], now);

                    if (!s_Alone[i])
                        s_OwnCount.push_back({ now + 0.1 + (s_Rng() % 20) * 0.1, 1 - s_Who[i], "" });

                    if (i == 1)
                        s_Announce(s_Who[i], "DataGot", now);
                }
            }

            for (auto& s_Later : s_OwnCount)
                if (s_Later.at <= now && s_Later.at > 0.0) {
                    s_Later.at = -1.0;
                    s_Announce(s_Later.who, c_Names[s_Counter[s_Later.who]++], now);
                }

            for (size_t i = 0; i < s_Mail.size(); ++i)
                if (s_Mail[i].at <= now && s_Mail[i].at > 0.0) {
                    s_Mail[i].at = -1.0;
                    CHECK(s_News[s_Mail[i].who].OnPeer(s_Mail[i].text, now));
                }

            for (int w = 0; w < 2; ++w)
                for (const auto& s_Due : s_News[w].Take(now)) {
                    CHECK(!s_Due.giveUp);
                    ++s_Replays;
                    s_Announce(w, s_Due.name, now);
                }
        }

        CHECK_MSG(s_Total[0] == 3 && s_Total[1] == 3, "run %d: %d and %d clues counted, 3 found", s_Run, s_Total[0], s_Total[1]);
        CHECK(s_Steps[0] == 1 && s_Steps[1] == 1);
    }

    CHECK_MSG(s_Replays > 400, "%d", s_Replays);
}

TEST(News23_LetBeWhenItCannot) {
    coop::LevelNews s;
    CHECK(s.OnPeer("2 TreasureFound", 10.0));
    CHECK(s.Take(12.0).empty()); // ours gets time to count it itself
    auto a = s.Take(14.1);
    CHECK(a.size() == 1 && a[0].name == "TreasureFound" && !a[0].giveUp);
    CHECK(s.Take(14.2).empty());
    s.OnOwn("TreasureFound"); // that one worked: once more for the second
    a = s.Take(16.0);
    CHECK(a.size() == 1 && !a[0].giveUp);
    CHECK(s.Take(17.6).size() == 1);
    a = s.Take(19.2);
    CHECK(a.size() == 1 && a[0].giveUp);
    CHECK(s.Take(30.0).empty());

    for (const char* s_Bad : { "", "TreasureFound", "0 TreasureFound", "999 TreasureFound", "-1 TreasureFound", "1 Kill", "1  TreasureFound", "1 ContractEnd", "61 TreasureFound" })
        CHECK_MSG(!s.OnPeer(s_Bad, 40.0), "[%s] taken", s_Bad);

    // Told again to one who comes back.
    CHECK(s.All().size() == 1 && s.All()[0] == "1 TreasureFound");
}

// A cigar box out of a grave has no place in the level both games know: the game has to say it was picked
// up. What our 47 brought along never was.
TEST(Finds23_FoundInsideSomething) {
    CHECK(coop::MayBeFind(true, false));
    CHECK(coop::MayBeFind(false, true));
    CHECK(!coop::MayBeFind(false, false));
    CHECK(coop::IsObjectiveItem("9278D474-0511-469A-9004-146D9B8B69FC")); // the Key Collector's
}

TEST(Items23_CasePutDownGoes) {
    CHECK(coop::GoesWhenPutDown(coop::JoinHeld("8E2CCFC2-67D9-4AC1-87DB-76E7535CD18D", 17)));
    CHECK(!coop::GoesWhenPutDown(coop::JoinHeld("6B93848C-8F1D-42EB-816F-BAB61B56D8A5", 6)));
    CHECK(!coop::GoesWhenPutDown("D3DC2EF7-DA65-4CDF-BF47-771AA5797AE0"));
    CHECK(!coop::GoesWhenPutDown(""));
}

// A thing thrown 12 m in 0.9 s, seen by the partner: against how it was (a jump ten times a second).
TEST(Flights23_SmoothInTheAir) {
    const auto s_At = [](double t) {
        coop::Transform x;
        const double f = std::clamp(t, 0.0, 0.9);
        x.pos = { static_cast<float>(13.0 * f), 0.f, static_cast<float>(1.5 + 3.0 * f - 4.9 * f * f) };
        x.rot = coop::Normalize(coop::Quat { std::sin(static_cast<float>(f) * 4.f), 0.f, 0.f, std::cos(static_cast<float>(f) * 4.f) });
        return x;
    };

    std::mt19937 s_Rng(5);
    coop::Flight s_Flight;
    coop::FlightTold s_Told;
    std::vector<std::pair<double, std::string>> s_Mail;
    size_t s_Next = 0;
    int s_Sent = 0;
    float s_Worst = 0.f, s_BiggestStep = 0.f;
    coop::Transform s_Was;
    bool s_Any = false;

    for (double t = 100.0; t < 103.0; t += 1.0 / 144.0) {
        if (coop::TellFlight(s_Told, s_At(t - 100.0), t)) {
            s_Mail.push_back({ t + 0.004 + (s_Rng() % 12) * 0.001, coop::JoinFlight(0x77, static_cast<uint32_t>(t * 1000.0), s_At(t - 100.0)) });
            ++s_Sent;
        }

        for (; s_Next < s_Mail.size() && s_Mail[s_Next].first <= t; ++s_Next)
            coop::ForEachFlight(s_Mail[s_Next].second, [&](uint64_t p_Id, uint32_t p_Ms, const coop::Transform& p_At) {
                CHECK(p_Id == 0x77);
                s_Flight.Hear(p_Ms, p_At, t);
            });

        coop::Transform s_Shown;

        if (!s_Flight.Where(t, s_Shown))
            continue;

        // Along the real path, a moment behind.
        float s_Off = 1e9f;

        for (double d = 0.0; d < 0.14; d += 0.002)
            s_Off = std::min(s_Off, coop::Distance(s_Shown.pos, s_At(t - 100.0 - d).pos));

        s_Worst = std::max(s_Worst, s_Off);

        if (s_Any)
            s_BiggestStep = std::max(s_BiggestStep, coop::Distance(s_Shown.pos, s_Was.pos));

        s_Was = s_Shown;
        s_Any = true;
    }

    CHECK_MSG(s_Worst < 0.05f, "%.3f m off its path", s_Worst);
    CHECK_MSG(s_BiggestStep < 0.16f, "a step of %.3f m (13 m/s is 0.09 m a frame)", s_BiggestStep); // it was 1.3 m, ten times a second
    CHECK(coop::Distance(s_Was.pos, s_At(0.9).pos) < 0.02f); // and lands where it landed
    CHECK_MSG(s_Sent < 35, "%d sent", s_Sent);               // lying still it is not told
    CHECK(s_Flight.Over(103.0));
}

TEST(Flights23_TextThereAndBack) {
    coop::Transform a;
    a.pos = { -1234.567f, 0.25f, 88.f };
    a.rot = { 0.f, 0.7071f, 0.f, -0.7071f };
    int s_Count = 0;
    const std::string s_One = coop::JoinFlight(6672714803861258242ull, 4294967295u, a);
    CHECK(s_One.size() * coop::FlightTuning::most + 8 < 900); // fits one message
    coop::ForEachFlight(s_One + ";" + s_One + ";rubbish;" + s_One, [&](uint64_t p_Id, uint32_t p_Ms, const coop::Transform& p_At) {
        ++s_Count;
        CHECK(p_Id == 6672714803861258242ull && p_Ms == 4294967295u && coop::Distance(p_At.pos, a.pos) < 0.01f && coop::AngleBetween(p_At.rot, a.rot) < 0.01f);
    });
    CHECK(s_Count == 3);

    for (const char* s_Bad : { "", ";", ";;;", "0 1 1 1 1 0 0 0 1", "5 1 nan 1 1 0 0 0 1", "5 1 1 1 1 0 0 0 0", "5 1 1 1 1 0 0 0", "5 1 1e30 1 1 0 0 0 1", "a b c" })
        coop::ForEachFlight(s_Bad, [&](uint64_t, uint32_t, const coop::Transform&) { CHECK_MSG(false, "[%s] taken", s_Bad); });
}

// Guards find a body, bag it and carry it off: told, though our 47 never touched it.
TEST(Bodies23_CarriedOffByGuards) {
    BodySim s;
    s.Wait(10.0);
    REQUIRE(s.Count(BodyTold::Rest) == 1);
    s.scan.local = { 60.f, 60.f, 0.f }; // our 47 is elsewhere

    for (int i = 0; i < 100; ++i) {
        s.scan.xf.pos.x += 0.12f;
        s.Wait(0.1);
    }

    CHECK(s.Count(BodyTold::Carried) == 0); // on its way
    s.Wait(3.0);
    CHECK_MSG(s.Count(BodyTold::Carried) == 1, "told %zu times", s.Count(BodyTold::Carried));
    CHECK(std::fabs(s.told.back().xf.pos.x - s.scan.xf.pos.x) < 0.01f && !(s.told.back().flags & ItemFlag_BodyHidden));
    s.Wait(30.0);
    CHECK(s.Count(BodyTold::Carried) == 1);
}

// Pulled to where the partner's lies, or in their hands: that is theirs, never told back.
TEST(Bodies23_PulledForThePartnerIsNotCarried) {
    for (const bool s_Hands : { false, true }) {
        BodySim s;
        s.Wait(10.0);
        s.scan.local = { 60.f, 60.f, 0.f };
        (s_Hands ? s.scan.partnersHands : s.scan.beingPulled) = true;

        for (int i = 0; i < 60; ++i) {
            s.scan.xf.pos.x += 0.12f;
            s.Wait(0.1);
        }

        s.scan.partnersHands = s.scan.beingPulled = false;
        s.Wait(8.0);
        CHECK_MSG(s.Count(BodyTold::Carried) == 0 && s.Count(BodyTold::Moved) == 0, "hands %d", s_Hands);
    }
}

// The game doesn't mark the quotes of a nickname (Whittleton Creek).
TEST(Events23_NicknameInQuotes) {
    std::string s_Name;
    CHECK(coop::GameEvents::String(R"({"Name":"Kill","Value":{"ActorId":1.0,"ActorName":"Spencer "The Hammer" Green"},"UserId":"0"})", "ActorName", s_Name));
    CHECK_MSG(s_Name == "Spencer \"The Hammer\" Green", "[%s]", s_Name.c_str());
    CHECK(coop::GameEvents::String(R"({"ActorName":"Spencer "The Hammer"","X":1})", "ActorName", s_Name) && s_Name == "Spencer \"The Hammer\"");
    CHECK(coop::GameEvents::String(R"({"ActorName":"Stan Rodgers" , "X":"y"})", "ActorName", s_Name) && s_Name == "Stan Rodgers");
}

// Every map's challenge items (sync fix 24): which are given, which lie there for each, which are nothing special.
TEST(Finds24_ChallengeItemsOfEveryMap) {
    CHECK(std::is_sorted(std::begin(coop::c_ChallengeFinds), std::end(coop::c_ChallengeFinds)));
    CHECK(std::is_sorted(std::begin(coop::c_ChallengeThings), std::end(coop::c_ChallengeThings)));

    for (const auto& s_List : { std::vector<std::string_view>(std::begin(coop::c_ChallengeFinds), std::end(coop::c_ChallengeFinds)) })
        for (const auto s_Id : s_List) {
            std::string s_Upper(s_Id);
            std::transform(s_Upper.begin(), s_Upper.end(), s_Upper.begin(), [](unsigned char c) { return std::toupper(c); });
            CHECK(coop::IsRepositoryId(s_Id) && coop::IsMissionFind(s_Upper) && !coop::OneForEach(s_Upper)); // (the game writes them in capitals)
        }

    for (const auto s_Id : coop::c_ChallengeThings)
        CHECK(coop::IsRepositoryId(s_Id) && coop::OneForEach(std::string(s_Id)) && !coop::IsMissionFind(std::string(s_Id)));

    CHECK(!coop::IsMissionFind("8b37a3a8-8a20-4262-81c5-0fcd15f4bba9") && !coop::OneForEach("8b37a3a8-8a20-4262-81c5-0fcd15f4bba9")); // rat poison
    CHECK(coop::OneForEach("1066917F-2E04-4C54-B8CB-55CB1DCC2F26"));
}

// Sync fix 25: any quest item on any map, by what the game says of it (every line as the user's own logs have it).
TEST(Finds25_TheGameSaysWhatIsAQuestItem) {
    const auto s_Says = [](const char* p_Type, const char* p_Traits, const char* p_Reward) {
        const std::string s_Json = std::string(R"({"Name":"ItemPickedUp","Value":{"InstanceId":"","ItemType":")") + p_Type + R"(","ItemName":"X","OnlineTraits":)" + p_Traits +
            R"(,"Category":null,"ActionRewardType":")" + p_Reward + R"("},"UserId":"0"})";
        std::string s_Type, s_Reward;
        CHECK(coop::GameEvents::String(s_Json, "ItemType", s_Type) && coop::GameEvents::String(s_Json, "ActionRewardType", s_Reward));
        return coop::SaidToBeQuestItem(s_Type, coop::EventList(s_Json, "OnlineTraits"), s_Reward);
    };

    CHECK(s_Says("eOther_GenericPickup", R"(["NONE"])", "AR_None"));   // Lawsuit Documents, A Letter From Janus
    CHECK(s_Says("Unrecognized Item type", R"(["NONE"])", "AR_None")); // Burner Phone
    CHECK(s_Says("CC_Brick", R"(["melee_nonlethal"])", "AR_QuestItem"));
    CHECK(s_Says("X", "[]", "AR_Key") && s_Says("X", "[]", "AR_Keycard"));
    CHECK(!s_Says("Detonator", R"(["distraction"])", "AR_None"));      // coin
    CHECK(!s_Says("CC_BaseballBat", R"(["melee_nonlethal","throw_nonlethal_deprecated"])", "AR_None")); // shovel
    CHECK(!s_Says("Unrecognized Item type", R"(["case"])", "AR_None")); // briefcase
    CHECK(!s_Says("CC_Bottle", R"(["poison","consumable_poison"])", "AR_None"));
    CHECK(!s_Says("Gun_HardBaller_01", R"(["pistol"])", "AR_None") && !s_Says("Rifle_HK416", R"(["assaultrifle"])", "AR_None"));
    CHECK(!s_Says("eCC_Brick", "[]", "AR_None") && coop::EventList("{}", "OnlineTraits").empty());
}

TEST(Finds25_ByItsOwnSettings) {
    coop::ItemFacts f;
    f.reward = 1;
    CHECK(!coop::QuestByFacts(f)); // not known: another build of the game
    f.known = true;
    CHECK(coop::QuestByFacts(f));
    f.reward = 0;
    CHECK(!coop::QuestByFacts(f));
    f.questStorage = true;
    CHECK(coop::QuestByFacts(f) && !coop::TooBigToGive(f));
    f.small = false;
    CHECK(!coop::TooBigToGive(f)); // a rolled up painting: the game keeps it in the quest storage all the same
    f.questStorage = false;
    CHECK(coop::TooBigToGive(f));  // a wreath of flowers, a rifle an objective names
    f.known = false;
    CHECK(!coop::TooBigToGive(f));
}

TEST(Finds25_NeverSeenInThePocket) {
    const std::string s_Phone = "678CD6BF-5DAA-46D4-9962-6C7DDD9C2720", s_Card = "3882a95e-99a0-409e-87b1-74d320463347";
    coop::QuestPicks q;
    q.Picked(s_Phone, 10.0);
    CHECK(!q.Take(s_Card, 10.0));
    CHECK(q.Take(coop::LowerId(s_Phone), 10.1) && !q.Take(s_Phone, 10.1)); // the usual way, once
    CHECK(q.Overdue(20.0).empty());

    q.Picked(s_Card, 30.0); // straight into the mission's own store
    CHECK(q.Overdue(30.5).empty());
    const auto s_Late = q.Overdue(31.3);
    CHECK(s_Late.size() == 1 && s_Late[0] == s_Card);
    CHECK(q.Overdue(40.0).empty());

    q.Picked(s_Card, 50.0); // our own again, dropped a moment before
    q.NoFind(s_Card, 50.1);
    CHECK(q.Overdue(55.0).empty());
    q.Picked("1066917f-2e04-4c54-b8cb-55cb1dcc2f26", 60.0); // a shovel: one for each
    q.Picked("rubbish", 60.0);
    CHECK(q.Overdue(65.0).empty());
}

TEST(Script25_LateOnesHaveOneNameInBothGames) {
    const std::vector<uint64_t> s_Lever { 0x1122, 0x3344, 0x5566 };
    const uint64_t s_A = coop::LateActionKey(s_Lever, 12.34f, -56.78f, 9.1f);
    CHECK(s_A != 0 && s_A == coop::LateActionKey(s_Lever, 12.34f, -56.78f, 9.1f));
    CHECK(s_A != coop::LateActionKey(s_Lever, 13.34f, -56.78f, 9.1f)); // the same lever elsewhere
    CHECK(s_A != coop::LateActionKey({ 0x1122, 0x3344 }, 12.34f, -56.78f, 9.1f));
    CHECK(s_A != coop::LateActionKey({ 0x3344, 0x1122, 0x5566 }, 12.34f, -56.78f, 9.1f));
    CHECK(coop::LateActionKey({}, 1.f, 2.f, 3.f) == 0 && coop::LateActionKey(s_Lever, NAN, 2.f, 3.f) == 0);
}

// Every map's own items, as read out of the level files (sync fix 25).
TEST(Finds25_EveryMapsItems) {
    CHECK(std::is_sorted(std::begin(coop::c_MapFinds), std::end(coop::c_MapFinds)) && std::is_sorted(std::begin(coop::c_MapThings), std::end(coop::c_MapThings)));
    CHECK(std::size(coop::c_MapFinds) > 450 && std::size(coop::c_MapThings) > 25);

    for (const auto s_Id : coop::c_MapFinds)
        CHECK_MSG(coop::IsRepositoryId(s_Id) && coop::IsMissionFind(std::string(s_Id)) && !coop::OneForEach(std::string(s_Id)), "%s", std::string(s_Id).c_str());

    for (const auto s_Id : coop::c_MapThings)
        CHECK_MSG(coop::IsRepositoryId(s_Id) && coop::OneForEach(std::string(s_Id)) && !coop::IsMissionFind(std::string(s_Id)), "%s", std::string(s_Id).c_str());

    // What went wrong in Whittleton Creek, a few from other maps, and things that stay ordinary.
    for (const char* s_Id : { "0F901C2C-3BCC-42F8-ABC0-1F9B81FCD72F", "79FC044C-E3CC-4F92-8402-394A1699D4C3", "D41BF28A-67BB-4CE9-980D-301237F7C272" })
        CHECK(coop::IsMissionFind(s_Id)); // the cigar box, Janus' letter, the lawsuit documents

    CHECK(!coop::IsMissionFind("8e2ccfc2-67d9-4ac1-87db-76e7535cd18d") && !coop::OneForEach("8e2ccfc2-67d9-4ac1-87db-76e7535cd18d")); // the briefcase
    CHECK(!coop::IsMissionFind("dda002e9-02b1-4208-82a5-cf059f3c79cf") && !coop::IsMissionFind("6b93848c-8f1d-42eb-816f-bab61b56d8a5"));   // coin, rifle
}

// A safe opened with its code, a terminal used: open in both games, told once, never back and forth.
TEST(States25_KeypadsAndTerminals) {
    for (size_t i = 1; i < std::size(coop::c_LevelStates); ++i)
        CHECK(coop::c_LevelStates[i - 1].watch < coop::c_LevelStates[i].watch);

    for (const auto& s_Row : coop::c_LevelStates)
        CHECK(s_Row.act != 0 && coop::FindLevelState(s_Row.watch) == &s_Row && coop::ActsForLevelState(s_Row.act) == (s_Row.act != s_Row.watch));

    CHECK(!coop::FindLevelState(0) && !coop::FindLevelState(0x1234) && !coop::ActsForLevelState(0x1234));

    coop::LevelStateSeen a, b;
    CHECK(!coop::PeerLevelState(b)); // not looked at yet
    CHECK(!coop::WatchLevelState(a, false) && !coop::WatchLevelState(b, false));
    CHECK(coop::WatchLevelState(a, true) && !coop::WatchLevelState(a, true)); // the code typed in game a: told once
    CHECK(coop::PeerLevelState(b) && !coop::PeerLevelState(b));               // and done in game b, once
    CHECK(!coop::WatchLevelState(b, true) && !b.told);                        // which isn't told back
    CHECK(!coop::PeerLevelState(a));                                          // open already

    coop::LevelStateSeen c; // open from the start: nothing to tell
    CHECK(!coop::WatchLevelState(c, true) && !coop::WatchLevelState(c, true) && !c.told);
}

// ---- Sync fix 26: guns and gadgets ------------------------------------------------------------------------
#include "coop/ItemPins.h"
#include "coop/Shots.h"

TEST(Shots26_ToldAndRead) {
    std::vector<coop::Shot> s_Shots { { 0, { 1.5f, -2.25f, 3.f }, true }, { 0x105b5b884721c5d1ull, { -120.5f, 44.f, 0.5f }, false } };
    const auto s_Read = coop::SplitShots(coop::JoinShots(s_Shots));
    REQUIRE(s_Read.size() == 2);
    CHECK(s_Read[0].who == 0 && s_Read[0].bullet && coop::Distance(s_Read[0].at, s_Shots[0].at) < 0.02f);
    CHECK(s_Read[1].who == 0x105b5b884721c5d1ull && !s_Read[1].bullet && coop::Distance(s_Read[1].at, s_Shots[1].at) < 0.02f);

    // Garbage: nothing of it.
    for (const char* s_Bad : { "", ";", "x", "0 1 2 3", "0 nan 2 3 1", "0 1e30 2 3 1", "0 inf 2 3 1", ";;;;", "-" })
        CHECK_MSG(coop::SplitShots(s_Bad).empty(), "'%s'", s_Bad);

    CHECK(coop::SplitShots("rubbish;0 1 2 3 1").size() == 1);
    CHECK(coop::SplitShots(std::string(5000, '1')).empty());
    std::string s_Long;

    while (s_Long.size() < 1200)
        s_Long += "0 1 2 3 1;";

    CHECK(coop::SplitShots(s_Long).empty()); // longer than any we send

    // A minigun's worth: the newest of them, and never too long a message.
    std::vector<coop::Shot> s_Many;

    for (int i = 0; i < 100; ++i)
        s_Many.push_back({ 0xFFFFFFFFFFFFFFFFull, { static_cast<float>(i), -99999.99f, -99999.99f }, true });

    const std::string s_Text = coop::JoinShots(s_Many);
    const auto s_Newest = coop::SplitShots(s_Text);
    CHECK(s_Text.size() < kMaxEventJson && s_Newest.size() == coop::ShotTuning::atOnce && s_Newest.back().at.x == 99.f);
}

// Test version: shots that end in an NPC say in whom and where.
TEST(ShotsTest_InWhomAndWhere) {
    coop::Shot s_Shot { 0, { 10.f, 20.f, 1.5f }, false };
    s_Shot.hit = 0x105b5b884721c5d1ull;
    s_Shot.spot = { 0.1f, -0.2f, 1.45f };
    const auto s_Read = coop::SplitShots(coop::JoinShots({ s_Shot, { 0, { 1.f, 2.f, 3.f }, true } }));
    REQUIRE(s_Read.size() == 2);
    CHECK(s_Read[0].hit == s_Shot.hit && !s_Read[0].bullet && coop::Distance(s_Read[0].spot, s_Shot.spot) < 0.02f);
    CHECK(!s_Read[1].hit && s_Read[1].bullet);

    // A spot that is on nobody, or half a message: seen and heard, nothing more.
    for (const char* s_Bad : { "0 1 2 3 2 77 9 0 1", "0 1 2 3 2 77 0 0 nan", "0 1 2 3 2 77 0 0", "0 1 2 3 2", "0 1 2 3 2 77 0 0 9" }) {
        const auto s_One = coop::SplitShots(s_Bad);
        CHECK_MSG(s_One.size() == 1 && !s_One[0].hit && !s_One[0].bullet, "'%s'", s_Bad);
    }

    // The longest there can be still fits.
    std::vector<coop::Shot> s_Many(30, s_Shot);

    for (auto& s_One : s_Many) {
        s_One.who = s_One.hit = 0xFFFFFFFFFFFFFFFFull;
        s_One.at = { -99999.99f, -99999.99f, -99999.99f };
        s_One.spot = { -2.49f, -2.49f, -0.99f };
    }

    const std::string s_Text = coop::JoinShots(s_Many);
    CHECK(s_Text.size() < kMaxEventJson && coop::SplitShots(s_Text).size() == coop::ShotTuning::atOnce);
}

TEST(Shots26_NoMoreThanTheLinkTakes) {
    coop::ShotBatch s_Batch;
    int s_Messages = 0;
    size_t s_Told = 0;

    for (int i = 0; i < 600; ++i) { // 10 s at 60 frames, a shot in each
        s_Batch.Add({ 0, { static_cast<float>(i), 0.f, 0.f }, true });

        if (const std::string s_Text = s_Batch.Due(i / 60.0); !s_Text.empty()) {
            ++s_Messages;
            s_Told += coop::SplitShots(s_Text).size();
        }
    }

    CHECK(s_Messages <= 335 && s_Told >= 595);
    CHECK(s_Batch.Due(20.0).size() || s_Batch.Due(20.1).empty());
}

TEST(Shots26_WhoIsInTheWay) {
    const coop::Vec3 s_Gun { 0.f, 0.f, 1.4f };
    // Head, chest, feet; a miss by half a metre; behind the gun; behind the wall it ends in.
    CHECK(std::fabs(coop::ThroughBody(s_Gun, { 20.f, 0.f, 1.4f }, { 10.f, 0.f, 0.f }) - 10.f) < 0.3f);
    CHECK(coop::ThroughBody(s_Gun, { 20.f, 0.f, -1.f }, { 10.f, 0.f, 0.f }) > 0.f);
    CHECK(coop::ThroughBody(s_Gun, { 20.f, 0.f, 1.4f }, { 10.f, 0.6f, 0.f }) < 0.f);
    CHECK(coop::ThroughBody(s_Gun, { 20.f, 0.f, 1.4f }, { -2.f, 0.f, 0.f }) < 0.f);
    CHECK(coop::ThroughBody(s_Gun, { 8.f, 0.f, 1.4f }, { 10.f, 0.f, 0.f }) < 0.f);
    CHECK(coop::ThroughBody(s_Gun, { 9.8f, 0.f, 1.4f }, { 10.f, 0.f, 0.f }) > 9.f); // it ended on his jacket
    CHECK(coop::ThroughBody(s_Gun, { 20.f, 0.f, 1.4f }, { 10.f, 0.f, -4.f }) < 0.f); // on the floor below
}

TEST(Shots26_BombsOfThePartner) {
    const std::vector<coop::Blast> s_Blasts { { { 10.f, 0.f, 0.f }, 5.0 } };
    CHECK(coop::InBlast(s_Blasts, { 20.f, 0.f, 0.f }, 4.9) && !coop::InBlast(s_Blasts, { 20.f, 0.f, 0.f }, 5.0));
    CHECK(!coop::InBlast(s_Blasts, { 40.f, 0.f, 0.f }, 4.0) && !coop::InBlast({}, { 10.f, 0.f, 0.f }, 4.0));
}

TEST(Guns26_DrawnAndPutAway) {
    coop::GunSeen a, b;
    CHECK(!coop::WatchGun(a, false) && !a.told);                             // never drawn: no news
    CHECK(coop::WatchGun(a, true) && !coop::WatchGun(a, true) && a.told);    // once
    CHECK(coop::WatchGun(a, false) && !coop::WatchGun(a, false));
    CHECK(coop::WatchGun(b, true));                                          // out when first looked at
}

TEST(Items26_EveryGadgetHasItsTrigger) {
    CHECK(std::size(coop::c_ItemTriggers) > 150 && std::size(coop::c_FragileItems) > 40);

    for (size_t i = 0; i < std::size(coop::c_ItemTriggers); ++i) {
        const auto& s_Row = coop::c_ItemTriggers[i];
        CHECK(coop::FindItemTrigger(s_Row.watch, s_Row.pin) == &s_Row);
        CHECK(coop::IsTriggerPart(s_Row.watch) && coop::IsItemPart(s_Row.watch) && coop::IsItemPart(s_Row.act));
        CHECK(s_Row.actPin < std::size(coop::c_TriggerPins) && s_Row.act != 0);

        if (i)
            CHECK(coop::c_ItemTriggers[i - 1].watch < s_Row.watch || (coop::c_ItemTriggers[i - 1].watch == s_Row.watch && coop::c_ItemTriggers[i - 1].pin < s_Row.pin));
    }

    CHECK(!coop::FindItemTrigger(1, 2) && !coop::IsTriggerPart(coop::c_ItemKey) && !coop::IsItemPart(coop::c_ItemKey));
    CHECK(std::is_sorted(std::begin(coop::c_FragileItems), std::end(coop::c_FragileItems)) && std::is_sorted(std::begin(coop::c_SpilledItems), std::end(coop::c_SpilledItems)));

    for (const auto s_Id : coop::c_FragileItems)
        CHECK(coop::IsRepositoryId(s_Id) && coop::IsFragile(s_Id));

    for (const auto s_Id : coop::c_SpilledItems)
        CHECK(coop::IsRepositoryId(s_Id) && coop::IsSpilled(s_Id) && !coop::IsFragile(s_Id));

    CHECK(!coop::IsFragile("") && !coop::IsSpilled("6b93848c-8f1d-42eb-816f-bab61b56d8a5"));
}

TEST(Items26_PartsHaveTheirNamesBothWays) {
    for (const uint64_t s_In : { uint64_t { 1 }, uint64_t { 0xFEDCBA9876543210ull }, uint64_t { 0 } })
        for (const uint64_t s_Id : { uint64_t { 0x2C761CCE6714B2EDull }, uint64_t { 7 } })
            CHECK(coop::PartParent(coop::PartKey(s_In, s_Id), s_Id) == s_In);
}

TEST(Items26_WordsAreOnlyThoseThatAreShared) {
    CHECK(coop::PinId("Started") == 0x7b2baf46u && coop::PinId("Completed") == 0xb809decdu);
    CHECK(coop::c_IntoCasePin == 0x858f503du && coop::c_OutOfCasePin == 0x1ca30035u && coop::PinId("ThrowImpact") == 0xede688bdu); // as in the game's own list
    const auto& s_Row = coop::c_ItemTriggers[5];
    coop::ItemWord s_Out;
    REQUIRE(coop::SplitItemWord(coop::JoinItemWord({ 0xABCDEF0123456789ull, s_Row.watch, s_Row.pin }), s_Out));
    CHECK(s_Out.item == 0xABCDEF0123456789ull && s_Out.part == s_Row.watch && s_Out.pin == s_Row.pin);
    REQUIRE(coop::SplitItemWord(coop::JoinItemWord({ 5, coop::c_ItemKey, coop::PinId("ThrowImpact") }), s_Out));
    CHECK(s_Out.item == 5 && s_Out.part == coop::c_ItemKey);

    // Anything else an item could be told to do: refused.
    CHECK(!coop::SplitItemWord(coop::JoinItemWord({ 5, coop::c_ItemKey, coop::PinId("ImpactBack") }), s_Out));
    CHECK(!coop::SplitItemWord(coop::JoinItemWord({ 5, coop::c_ItemKey, coop::PinId("Destroy") }), s_Out));
    CHECK(!coop::SplitItemWord(coop::JoinItemWord({ 5, s_Row.watch, s_Row.pin + 1 }), s_Out));
    CHECK(!coop::SplitItemWord(coop::JoinItemWord({ 0, s_Row.watch, s_Row.pin }), s_Out));
    CHECK(!coop::SplitItemWord("", s_Out) && !coop::SplitItemWord("1 2", s_Out) && !coop::SplitItemWord(std::string(200, '9'), s_Out));
}

// A bomb goes off in game a, the word gets to b, whose own bomb goes off and says so too: once in each.
TEST(Items26_OnceInEachGame) {
    coop::ItemWords a, b;
    const coop::ItemWord s_Bomb { 77, coop::c_ItemTriggers[0].watch, coop::c_ItemTriggers[0].pin };
    CHECK(a.Fresh(s_Bomb, 10.0));
    CHECK(b.Fresh(s_Bomb, 10.1) && !b.Fresh(s_Bomb, 10.6)); // done there, and its own echo a fuse later
    CHECK(!a.Fresh(s_Bomb, 10.7));                          // even if that came back

    // A coin thrown again and again, two coins at once.
    const coop::ItemWord s_Coin { 78, coop::c_ItemKey, coop::PinId("ThrowImpact") }, s_Other { 79, coop::c_ItemKey, coop::PinId("ThrowImpact") };
    CHECK(a.Fresh(s_Coin, 11.0) && a.Fresh(s_Other, 11.0) && !a.Fresh(s_Coin, 11.1) && a.Fresh(s_Coin, 11.5));

    for (int i = 0; i < 3000; ++i)
        a.Fresh({ static_cast<uint64_t>(1000 + i), coop::c_ItemKey, 1 }, 12.0 + i * 0.1);

    CHECK(a.Fresh(s_Bomb, 400.0));
}
