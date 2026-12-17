// Split-screen (two copies of the game on one PC, started by Nucleus Co-op): the first copy hosts
// by itself, the second joins it at 127.0.0.1, whichever comes up first, and they find each other
// again after either copy's game restarts.

#include <cstdio>
#include <cstdlib>
#include <memory>

#include "FakeWorld.h"
#include "SimNetwork.h"
#include "TestFramework.h"
#include "coop/AutoSession.h"
#include "coop/PointerGate.h"
#include "coop/Session.h"

using namespace coop;

namespace {

const SceneDesc c_Scene { "assembly:/_pro/scenes/missions/paris/_scene_paris.entity",
    { "assembly:/_pro/scenes/missions/paris/mission_peacock.brick" }, "peacock" };

const Endpoint c_Loopback { 0x7F000001, kDefaultPort };

// One copy of the game with the mod in it, as the plugin drives it: AutoSession says what to do,
// and a new Session is made for each host or join (the plugin's ProcessCommands).
struct GameCopy {
    GameCopy(std::shared_ptr<SimNetwork> p_Net, const char* p_Name, AutoMode p_Mode) :
        net(std::move(p_Net)), world(p_Name), name(p_Name), autoSession(p_Mode) {}

    std::shared_ptr<SimNetwork> net;
    FakeWorld world;
    const char* name;
    AutoSession autoSession;
    std::unique_ptr<Session> session;
    bool up = false;        // the game is running (and the mod's engine hooks are in)
    bool portBusy = false;  // hosting can't open its UDP port
    int hosts = 0, joins = 0;
    uint16_t nextPort = 50000;

    AutoSeen Seen() const {
        if (!session)
            return AutoSeen::NoSession;

        switch (session->Status().state) {
            case SessionState::Connected: return AutoSeen::Connected;
            case SessionState::Failed: return AutoSeen::Failed;
            case SessionState::Idle: return AutoSeen::NoSession;
            default: return AutoSeen::Busy;
        }
    }

    void Start(double p_Now) {
        up = true;
        world.LoadScene(c_Scene, 12, 0.f);
        (void) p_Now;
    }

    // The game closes (or crashes): the mod and its session go with it.
    void Stop() {
        up = false;
        session.reset();
        world.inScene = false;
        autoSession = AutoSession(autoSession.Mode());
    }

    void Tick(double p_Now, float p_Dt) {
        if (!up)
            return;

        world.StepNpcs(p_Dt);
        const AutoAction s_Action = autoSession.Update(p_Now, up, Seen());

        if (s_Action == AutoAction::Host) {
            ++hosts;
            session.reset();

            if (!portBusy) {
                SessionConfig s_Config;
                s_Config.playerName = name;
                session = std::make_unique<Session>(world, s_Config);
                session->Host(net->Open(c_Loopback));
                session->OnLocalSceneLoaded();
            }
        }
        else if (s_Action == AutoAction::Join) {
            ++joins;
            SessionConfig s_Config;
            s_Config.playerName = name;
            session = std::make_unique<Session>(world, s_Config);
            // A new ephemeral port each try, as the plugin's UdpSocket::Open(0) gets.
            session->Join(net->Open({ 0x7F000001, nextPort++ }), c_Loopback, p_Now);
            session->OnLocalSceneLoaded();
        }

        if (session)
            session->Tick(p_Now, p_Dt);
    }

    bool Together() const { return session && session->Status().state == SessionState::Connected && session->Synced(); }
};

struct Bench {
    explicit Bench(uint32_t p_Seed, double p_Loss = 0.0) : net(SimNetwork::Create(p_Seed)), host(net, "Player 1", AutoMode::Host), client(net, "Player 2", AutoMode::Join) {
        // One PC: the loopback, under a millisecond, unless a test asks for a bad day.
        net->config = { 0.0002, 0.001, p_Loss, 0.0, false };
    }

    std::shared_ptr<SimNetwork> net;
    GameCopy host, client;
    double t = 0.0;
    const double dt = 1.0 / 60.0;

    void Step(double p_Seconds) {
        for (const double s_End = t + p_Seconds; t < s_End;) {
            t += dt;
            net->SetTime(t);
            host.Tick(t, static_cast<float>(dt));
            client.Tick(t, static_cast<float>(dt));
        }
    }

    // Seconds until both copies are together (synced), or -1 within p_Max.
    double Until(double p_Max) {
        const double s_From = t;

        for (const double s_End = t + p_Max; t < s_End;) {
            Step(dt);

            if (host.Together() && client.Together())
                return t - s_From;
        }

        return -1.0;
    }
};

} // namespace

TEST(Auto_ParsesTheMode) {
    CHECK(ParseAutoMode("host") == AutoMode::Host);
    CHECK(ParseAutoMode(" Host ") == AutoMode::Host);
    CHECK(ParseAutoMode("JOIN") == AutoMode::Join);
    CHECK(ParseAutoMode("client") == AutoMode::Join);
    CHECK(ParseAutoMode("") == AutoMode::Off);
    CHECK(ParseAutoMode("off") == AutoMode::Off);
    CHECK(ParseAutoMode("hots") == AutoMode::Off);
    CHECK(std::string(AutoModeName(AutoMode::Join)) == "join");
}

TEST(Auto_OffDoesNothing) {
    AutoSession s_Auto(AutoMode::Off);

    for (double t = 0; t < 60; t += 0.5)
        CHECK(s_Auto.Update(t, true, AutoSeen::NoSession) == AutoAction::None);
}

TEST(Auto_WaitsForTheGameThenStartsOnce) {
    AutoSession s_Auto(AutoMode::Host);
    CHECK(s_Auto.Update(0.0, false, AutoSeen::NoSession) == AutoAction::None);
    CHECK(s_Auto.Update(5.0, false, AutoSeen::NoSession) == AutoAction::None);
    CHECK(s_Auto.Update(5.5, true, AutoSeen::NoSession) == AutoAction::None);  // just up
    CHECK(s_Auto.Update(7.4, true, AutoSeen::NoSession) == AutoAction::None);  // 2 s settle
    CHECK(s_Auto.Update(7.6, true, AutoSeen::NoSession) == AutoAction::Host);
    CHECK(s_Auto.Update(7.7, true, AutoSeen::Busy) == AutoAction::None);       // hosting, waiting
    CHECK(s_Auto.Update(60.0, true, AutoSeen::Busy) == AutoAction::None);
    CHECK(s_Auto.Tries() == 1);
}

TEST(Auto_HostTriesAgainWhenThePortWasBusy) {
    AutoSession s_Auto(AutoMode::Host);
    s_Auto.Update(0.0, true, AutoSeen::NoSession);
    CHECK(s_Auto.Update(2.0, true, AutoSeen::NoSession) == AutoAction::Host);
    CHECK(s_Auto.Update(2.1, true, AutoSeen::NoSession) == AutoAction::None); // couldn't open it
    CHECK(s_Auto.Update(6.9, true, AutoSeen::NoSession) == AutoAction::None);
    CHECK(s_Auto.Update(7.2, true, AutoSeen::NoSession) == AutoAction::Host); // 5 s later
}

TEST(Auto_JoinWaitsLongerEachTimeUpToTenSeconds) {
    AutoSession s_Auto(AutoMode::Join);
    s_Auto.Update(0.0, true, AutoSeen::NoSession);
    CHECK(s_Auto.Update(2.0, true, AutoSeen::NoSession) == AutoAction::Join);

    // Each try fails at once (no answer), so the waits show: 2, 4, 8, 10, 10.
    double t = 2.0;
    const double c_Waits[] = { 2.0, 4.0, 8.0, 10.0, 10.0 };

    for (const double s_Wait : c_Waits) {
        t += 0.1;
        CHECK(s_Auto.Update(t, true, AutoSeen::Failed) == AutoAction::None);
        CHECK_MSG(s_Auto.Update(t + s_Wait - 0.05, true, AutoSeen::Failed) == AutoAction::None, "wait %.0f", s_Wait);
        CHECK_MSG(s_Auto.Update(t + s_Wait + 0.05, true, AutoSeen::Failed) == AutoAction::Join, "wait %.0f", s_Wait);
        t += s_Wait + 0.05;
    }

    // Together, then dropped: the shortest wait again.
    CHECK(s_Auto.Update(t + 1.0, true, AutoSeen::Connected) == AutoAction::None);
    CHECK(s_Auto.Update(t + 50.0, true, AutoSeen::Failed) == AutoAction::None);
    CHECK(s_Auto.Update(t + 52.1, true, AutoSeen::Failed) == AutoAction::Join);
}

TEST(Auto_LeavesADroppedGameToTheModsOwnReconnect) {
    AutoSession s_Auto(AutoMode::Join);
    s_Auto.Update(0.0, true, AutoSeen::NoSession);
    CHECK(s_Auto.Update(2.0, true, AutoSeen::NoSession) == AutoAction::Join);
    CHECK(s_Auto.Update(3.0, true, AutoSeen::Connected) == AutoAction::None);

    // Lost; the mod's reconnect has its tries lined up for a minute: nothing from us meanwhile.
    for (double t = 10.0; t < 70.0; t += 0.25)
        CHECK(s_Auto.Update(t, true, AutoSeen::Failed, true) == AutoAction::None);

    // It gave up: we carry on.
    CHECK(s_Auto.Update(70.0, true, AutoSeen::Failed, false) == AutoAction::None);
    CHECK(s_Auto.Update(72.1, true, AutoSeen::Failed, false) == AutoAction::Join);
}

TEST(Auto_StopsForGoodOnceThePlayerTakesOver) {
    AutoSession s_Auto(AutoMode::Join);
    s_Auto.Update(0.0, true, AutoSeen::NoSession);
    CHECK(s_Auto.Update(2.0, true, AutoSeen::NoSession) == AutoAction::Join);
    s_Auto.UserTookOver();
    CHECK(!s_Auto.Active());

    for (double t = 3.0; t < 120.0; t += 0.5)
        CHECK(s_Auto.Update(t, true, t < 40 ? AutoSeen::Failed : AutoSeen::NoSession) == AutoAction::None);
}

TEST(Split_HostFirstThenClient) {
    int s_Worst = 0;

    for (uint32_t s_Seed = 1; s_Seed <= 20; ++s_Seed) {
        Bench b(s_Seed);
        b.host.Start(b.t);
        b.Step(3.0 + s_Seed % 5);
        b.client.Start(b.t);
        const double s_Took = b.Until(30.0);
        CHECK_MSG(s_Took >= 0.0 && s_Took < 8.0, "seed %u: together after %.1f s", s_Seed, s_Took);
        CHECK_MSG(b.host.hosts == 1 && b.client.joins == 1, "seed %u: %d hosts, %d joins", s_Seed, b.host.hosts, b.client.joins);
        s_Worst = std::max(s_Worst, static_cast<int>(s_Took * 10));
    }

    if (std::getenv("SPLIT_TRACE"))
        std::fprintf(stderr, "host first: together within %.1f s at worst\n", s_Worst / 10.0);
}

TEST(Split_ClientFirstWaitsForTheHost) {
    for (uint32_t s_Seed = 1; s_Seed <= 20; ++s_Seed) {
        Bench b(s_Seed);
        b.client.Start(b.t);
        // The host copy still loading (Nucleus starts the copies one after another, and HITMAN
        // takes a while): 5 to 62 s.
        b.Step(5.0 + 3.0 * s_Seed);
        CHECK(!b.client.Together());
        b.host.Start(b.t);
        const double s_Took = b.Until(40.0);
        // The longest a waiting join sleeps is 10 s, a try that finds no host answer takes a few.
        CHECK_MSG(s_Took >= 0.0 && s_Took < 25.0, "seed %u: together %.1f s after the host came up", s_Seed, s_Took);
        CHECK_MSG(b.host.hosts == 1, "seed %u: %d hosts", s_Seed, b.host.hosts);
        CHECK_MSG(b.client.joins < 20, "seed %u: %d joins", s_Seed, b.client.joins);
    }
}

TEST(Split_HostsPortBusyForAWhile) {
    for (uint32_t s_Seed = 1; s_Seed <= 10; ++s_Seed) {
        Bench b(s_Seed);
        b.host.portBusy = true;
        b.host.Start(b.t);
        b.client.Start(b.t);
        b.Step(12.0);
        CHECK(!b.client.Together());
        CHECK_MSG(b.host.hosts >= 2, "seed %u: %d tries to host", s_Seed, b.host.hosts);
        b.host.portBusy = false;
        const double s_Took = b.Until(40.0);
        CHECK_MSG(s_Took >= 0.0 && s_Took < 22.0, "seed %u: together %.1f s after the port came free", s_Seed, s_Took);
    }
}

TEST(Split_EitherGameRestartsAndTheyFindEachOtherAgain) {
    for (uint32_t s_Seed = 1; s_Seed <= 20; ++s_Seed) {
        Bench b(s_Seed);
        b.host.Start(b.t);
        b.client.Start(b.t);
        REQUIRE(b.Until(20.0) >= 0.0);
        b.Step(5.0);

        // The host's game crashes and is started again (Nucleus' "restart" or by hand): 20-40 s.
        b.host.Stop();
        b.Step(20.0 + s_Seed);
        b.host.Start(b.t);
        double s_Took = b.Until(60.0);
        CHECK_MSG(s_Took >= 0.0 && s_Took < 30.0, "seed %u: host back, together after %.1f s", s_Seed, s_Took);

        // Now the client's.
        b.Step(5.0);
        b.client.Stop();
        b.Step(15.0 + s_Seed % 7);
        b.client.Start(b.t);
        s_Took = b.Until(60.0);
        CHECK_MSG(s_Took >= 0.0 && s_Took < 15.0, "seed %u: client back, together after %.1f s", s_Seed, s_Took);
    }
}

TEST(Split_StaysTogetherOnABadDay) {
    // Not the loopback's usual: losing packets (an overloaded PC dropping UDP), still finds and
    // keeps the other copy.
    for (uint32_t s_Seed = 1; s_Seed <= 10; ++s_Seed) {
        Bench b(s_Seed, 0.05);
        b.client.Start(b.t);
        b.Step(4.0);
        b.host.Start(b.t);
        CHECK_MSG(b.Until(40.0) >= 0.0, "seed %u", s_Seed);
        b.Step(60.0);
        CHECK_MSG(b.host.Together() && b.client.Together(), "seed %u: still together a minute later", s_Seed);
        CHECK_MSG(b.client.joins <= 6, "seed %u: %d joins", s_Seed, b.client.joins);
    }
}

TEST(Split_ThePlayerCanStillLeave) {
    Bench b(7);
    b.host.Start(b.t);
    b.client.Start(b.t);
    REQUIRE(b.Until(20.0) >= 0.0);

    // Player 2 leaves from the co-op window: the mod tells AutoSession, and nothing joins again.
    b.client.autoSession.UserTookOver();
    b.client.session->Leave("Left the session", b.t);
    b.client.session.reset();
    const int s_Joins = b.client.joins;
    b.Step(60.0);
    CHECK(b.client.joins == s_Joins);
    CHECK(!b.client.session);
}

TEST(Split_ClientGameBackBeforeTheHostNoticedItWasGone) {
    // The client copy restarts in a few seconds (a quick crash and Nucleus' restart): its first
    // tries reach a host still holding the old connection ("two players already"), and it gets in
    // as soon as that one goes.
    for (uint32_t s_Seed = 1; s_Seed <= 20; ++s_Seed) {
        Bench b(s_Seed);
        b.host.Start(b.t);
        b.client.Start(b.t);
        REQUIRE(b.Until(20.0) >= 0.0);
        b.Step(3.0);
        b.client.Stop();
        b.Step(1.0 + (s_Seed % 4));
        b.client.Start(b.t);
        const double s_Took = b.Until(60.0);
        CHECK_MSG(s_Took >= 0.0 && s_Took < 30.0, "seed %u: back together after %.1f s", s_Seed, s_Took);
        CHECK_MSG(b.host.hosts == 1, "seed %u: the host hosted %d times", s_Seed, b.host.hosts);

        if (std::getenv("SPLIT_TRACE"))
            std::fprintf(stderr, "seed %u: back after %.1f s, %d joins\n", s_Seed, s_Took, b.client.joins);
    }
}

// Two copies on one PC, one mouse pointer: only the copy in front touches it, and one that loses
// the front lets go of its confinement once, so the pointer can reach the other window.
TEST(Pointer_OnlyTheWindowInFrontHasIt) {
    // A small model of Windows' one pointer and its confinement, and of two copies that each
    // confine it to their own window every frame (what HITMAN does when it thinks it has the focus).
    struct Rect { int l, t, r, b; };
    const Rect c_Windows[2] = { { 0, 0, 1920, 540 }, { 0, 540, 1920, 1080 } };
    PointerGate s_Gates[2];
    bool s_Clipped = false;
    Rect s_Clip {};
    int s_X = 960, s_Y = 540;

    const auto s_Frame = [&](int p_Front) {
        for (int c = 0; c < 2; ++c) {
            const bool s_InFront = c == p_Front;

            if (s_Gates[c].LetGo(s_InFront))
                s_Clipped = false;

            if (s_Gates[c].Allow(s_InFront)) {
                s_Clip = c_Windows[c];
                s_Clipped = true;
                s_Gates[c].Clipped(true);
                s_X = (s_Clip.l + s_Clip.r) / 2;
                s_Y = (s_Clip.t + s_Clip.b) / 2;
            }
        }
    };

    const auto s_Inside = [&](int c) {
        return s_X >= c_Windows[c].l && s_X < c_Windows[c].r && s_Y >= c_Windows[c].t && s_Y < c_Windows[c].b;
    };

    // Player 1's window in front: the pointer stays in it, frame after frame.
    for (int f = 0; f < 100; ++f) {
        s_Frame(0);
        CHECK(s_Inside(0));
    }

    // Alt+Tab to player 2's window: player 1's copy lets go, player 2's takes it.
    s_Frame(1);
    CHECK(s_Inside(1));
    CHECK(!s_Gates[0].Holding());
    CHECK(s_Gates[1].Holding());

    // The desktop in front (Nucleus' input lock does that): nobody takes it, the last one lets go.
    s_Frame(-1);
    CHECK(!s_Gates[0].Holding() && !s_Gates[1].Holding());
    CHECK(!s_Clipped);

    for (int f = 0; f < 10; ++f)
        s_Frame(-1);

    CHECK(!s_Clipped);

    // Back to player 1.
    s_Frame(0);
    CHECK(s_Inside(0) && s_Clipped);
}

// ---- 0.15.0 sync fix 12.8: the keyboard and mouse reach only the copy in front -------------------
// Dartmoor: player 1 played with keyboard and mouse, player 2 with a controller; player 1's keys
// moved player 2's 47 too (both copies think they have the focus, Nucleus makes them).
#include "coop/InputGate.h"

namespace {
std::vector<coop::InputEvent> Events(std::initializer_list<std::pair<uint32_t, uint32_t>> p_List) {
    std::vector<coop::InputEvent> s_Out;

    for (const auto& [s_Ofs, s_Data] : p_List)
        s_Out.push_back({ s_Ofs, s_Data, static_cast<int>(s_Out.size()) });

    return s_Out;
}

bool Has(const std::vector<coop::InputEvent>& p_Events, uint32_t p_Ofs, uint32_t p_Data) {
    for (const auto& s_Event : p_Events)
        if (s_Event.ofs == p_Ofs && s_Event.data == p_Data)
            return true;

    return false;
}

constexpr uint32_t c_W = 0x11, c_A = 0x1E, c_Down = 0x80, c_Up = 0x00;
}

TEST(Input_KeysGoOnlyToTheWindowInFront) {
    using coop::Front;
    // Player 1's copy (the keyboard player) and player 2's.
    CHECK(coop::KeysAllowed(Front::Ours, true));
    CHECK(coop::KeysAllowed(Front::Ours, false));      // player 2's window clicked: theirs
    CHECK(!coop::KeysAllowed(Front::OtherGame, true));  // player 2's window in front: not player 1's
    CHECK(!coop::KeysAllowed(Front::OtherGame, false)); // the Dartmoor case: player 1 in front
    CHECK(coop::KeysAllowed(Front::Neither, true));     // input lock (desktop in front): player 1's
    CHECK(!coop::KeysAllowed(Front::Neither, false));
}

TEST(Input_ShutOutCopyGetsNoPressesAndNothingSticks) {
    coop::InputGateFilter f;

    // In front: all of it, as read.
    auto s_Out = f.Filter(Events({ { c_W, c_Down }, { c_A, c_Down } }), true, false, 16);
    CHECK(s_Out.size() == 2);
    CHECK(f.HeldDown() == 2);

    // The other window comes in front while W and A are held: the game gets their release (so 47
    // stops), and the new press of D isn't let through.
    s_Out = f.Filter(Events({ { 0x20, c_Down } }), false, false, 16);
    CHECK(Has(s_Out, c_W, c_Up) && Has(s_Out, c_A, c_Up));
    CHECK(!Has(s_Out, 0x20, c_Down));
    CHECK(s_Out.size() == 2);

    // Released for real later: through (harmless), nothing added again.
    s_Out = f.Filter(Events({ { c_W, c_Up } }), false, false, 16);
    CHECK(s_Out.size() == 1 && Has(s_Out, c_W, c_Up));
    s_Out = f.Filter({}, false, false, 16);
    CHECK(s_Out.empty());

    // In front again: all of it.
    s_Out = f.Filter(Events({ { c_W, c_Down } }), true, false, 16);
    CHECK(s_Out.size() == 1 && Has(s_Out, c_W, c_Down));
}

TEST(Input_ShutOutMouseDoesntTurnTheCamera) {
    coop::InputGateFilter f;
    // DIMOFS_X 0, DIMOFS_Y 4, DIMOFS_Z 8 (wheel), DIMOFS_BUTTON0 12.
    auto s_Out = f.Filter(Events({ { 0, 25 }, { 4, 0xFFFFFFF0u }, { 12, c_Down } }), true, true, 16);
    CHECK(s_Out.size() == 3);

    s_Out = f.Filter(Events({ { 0, 40 }, { 4, 3 }, { 8, 120 }, { 13, c_Down } }), false, true, 16);
    CHECK(!Has(s_Out, 0, 40) && !Has(s_Out, 4, 3) && !Has(s_Out, 8, 120)); // no turning, no wheel
    CHECK(!Has(s_Out, 13, c_Down));                                          // no new click
    CHECK(Has(s_Out, 12, c_Up));                                             // the held button let go
    CHECK(s_Out.size() == 1);
}

TEST(Input_ReleasesThatDontFitComeNextTime) {
    coop::InputGateFilter f;
    f.Filter(Events({ { 1, c_Down }, { 2, c_Down }, { 3, c_Down } }), true, false, 16);
    auto s_Out = f.Filter({}, false, false, 2);
    CHECK(s_Out.size() == 2);
    s_Out = f.Filter({}, false, false, 2);
    CHECK(s_Out.size() == 1);
    s_Out = f.Filter({}, false, false, 2);
    CHECK(s_Out.empty());
}
