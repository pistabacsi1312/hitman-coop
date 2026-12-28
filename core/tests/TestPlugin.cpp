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
    CHECK(AfterGiving(true, false, 0.5) == FindEnd::Wait);
    CHECK(AfterGiving(true, true, 0.5) == FindEnd::Hide);
    CHECK(AfterGiving(true, false, 2.5) == FindEnd::Leave); // the game never saw it: ours stays to be taken
    CHECK(AfterGiving(false, false, 2.5) == FindEnd::Hide);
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
