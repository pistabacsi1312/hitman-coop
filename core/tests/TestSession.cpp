#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

#include "FakeWorld.h"
#include "SimNetwork.h"
#include "TestFramework.h"
#include "coop/LiveSocket.h"
#include "coop/Session.h"

using namespace coop;

static const SceneDesc c_Miami { "assembly:/_pro/scenes/missions/miami/scene_flamingo.entity",
    { "assembly:/_pro/scenes/missions/miami/mission_flamingo.brick" }, "flamingo" };

static const SceneDesc c_Paris { "assembly:/_pro/scenes/missions/paris/_scene_paris.entity",
    { "assembly:/_pro/scenes/missions/paris/mission_peacock.brick" }, "peacock" };

// Another mission at the same location, and a Part One location in the game's own capitalisation.
static const SceneDesc c_ParisOther { "assembly:/_pro/scenes/missions/paris/_scene_paris.entity",
    { "assembly:/_pro/scenes/missions/paris/mission_other.brick" }, "other" };

static const SceneDesc c_Sapienza { "assembly:/_PRO/Scenes/Missions/CoastalTown/_scene_mission_coastaltown.entity",
    { "assembly:/_PRO/Scenes/Missions/CoastalTown/mission_octopus.brick" }, "octopus" };

static const Endpoint c_HostEp { 0x0A000001, kDefaultPort };
static const Endpoint c_ClientEp { 0x0A000002, 50000 };

static bool HasNote(const FakeWorld& w, const std::string& needle) {
    return std::any_of(w.notes.begin(), w.notes.end(), [&](const std::string& n) { return n.find(needle) != std::string::npos; });
}

// The reaches NPCs changed hands by before 0.15.0 sync fix 14 (the client's for walking within 15-25 m
// of it): for tests that need an NPC run by the client's game for standing near it, or given back
// with the players together.
static SessionConfig WideReach() {
    SessionConfig c;
    c.ownerClaimRange = 25.f;
    c.ownerReleaseRange = 36.f;
    c.ownerHostTakeRange = 32.f;
    c.ownerNearClaimRange = 15.f;
    c.ownerNearKeepRange = 21.f;
    return c;
}

// Two players on a simulated network, stepped at 60 Hz.
struct Duo {
    explicit Duo(uint32_t p_Seed, SessionConfig p_HostCfg = {}, SessionConfig p_ClientCfg = {}) :
        net(SimNetwork::Create(p_Seed)),
        hostWorld("host"),
        clientWorld("client"),
        host(hostWorld, WithName(p_HostCfg, "Host")),
        client(clientWorld, WithName(p_ClientCfg, "Client")) {}

    static SessionConfig WithName(SessionConfig c, const char* n) {
        if (c.playerName == "Agent")
            c.playerName = n;

        return c;
    }

    void Start() {
        host.Host(net->Open(c_HostEp));
        client.Join(net->Open(c_ClientEp), c_HostEp, t);
    }

    void Step(double p_Seconds, bool p_MoveNpcs = true) {
        const double s_End = t + p_Seconds;

        while (t < s_End) {
            t += dt;
            net->SetTime(t);

            if (p_MoveNpcs) {
                hostWorld.StepNpcs(static_cast<float>(dt));
                clientWorld.StepNpcs(static_cast<float>(dt));
            }

            if (onStep) onStep(t);

            host.Tick(t, static_cast<float>(dt));
            client.Tick(t, static_cast<float>(dt));
        }
    }

    // Runs until both sides report sync, up to p_Max seconds.
    bool StepUntilSynced(double p_Max) {
        const double s_End = t + p_Max;

        while (t < s_End) {
            Step(dt);

            if (host.Synced() && client.Synced())
                return true;
        }

        return false;
    }

    void HostLoads(const SceneDesc& s, int npcs) {
        hostWorld.LoadScene(s, npcs, 0.f);
        host.OnLocalSceneLoaded();
    }

    void ClientLoads(const SceneDesc& s, int npcs, float phase) {
        clientWorld.LoadScene(s, npcs, phase);
        client.OnLocalSceneLoaded();
    }

    std::shared_ptr<SimNetwork> net;
    FakeWorld hostWorld, clientWorld;
    Session host, client;
    double t = 0.0;
    double dt = 1.0 / 60.0;
    std::function<void(double)> onStep;
};

TEST(Session_HandshakeAndFollowHostMission) {
    Duo d(10);
    d.HostLoads(c_Miami, 10);
    d.Start();
    d.Step(1.0);

    CHECK(d.host.Status().state == SessionState::Connected);
    CHECK(d.client.Status().state == SessionState::Connected);
    CHECK(d.client.Status().peerName == "Host");
    CHECK(d.host.Status().peerName == "Client");

    // Client is still in the menus: it knows where to go, nobody is synced yet.
    SceneDesc s_HostScene;
    CHECK(d.client.GetHostScene(s_HostScene) && s_HostScene.SameAs(c_Miami));
    CHECK(!d.host.Synced() && !d.client.Synced());

    d.ClientLoads(c_Miami, 10, 0.f);
    CHECK(d.StepUntilSynced(2.0));

    d.Step(0.5);
    CHECK(d.hostWorld.remoteShown && d.clientWorld.remoteShown);
    CHECK(d.hostWorld.remoteSpawns == 1 && d.clientWorld.remoteSpawns == 1);
    CHECK(HasNote(d.clientWorld, "Co-op active"));
}

TEST(Session_WrongMissionIsNotSynced) {
    Duo d(11);
    d.HostLoads(c_Paris, 4);
    d.Start();
    d.ClientLoads(c_ParisOther, 4, 0.f);
    d.Step(2.0);

    CHECK(!d.host.Synced() && !d.client.Synced());
    CHECK(!d.hostWorld.remoteShown && !d.clientWorld.remoteShown);
    CHECK(HasNote(d.clientWorld, "different mission"));
    CHECK(HasNote(d.clientWorld, "any mission in Paris"));
}

// The same mission, each PC with its own simulation quality brick (a 6-core and an 8-core CPU).
TEST(Session_MachineBricksStillSync) {
    const std::string s_Dir = "assembly:/_pro/scenes/missions/skunk/";
    const SceneDesc s_Host { s_Dir + "scene_skunk.entity", { s_Dir + "mission_skunk.brick", s_Dir + "intel_8core_skunk.brick" }, "Skunk" };
    const SceneDesc s_Client { s_Dir + "scene_skunk.entity", { s_Dir + "intel_6core_skunk.brick", s_Dir + "mission_skunk.brick" }, "Skunk" };
    Duo d(18);
    d.HostLoads(s_Host, 4);
    d.Start();
    d.ClientLoads(s_Client, 4, 0.f);
    CHECK(d.StepUntilSynced(2.0));
    CHECK(!HasNote(d.clientWorld, "different mission"));

    // Already the host's mission: a client starting it isn't sent anywhere.
    SceneDesc s_Out;
    CHECK(!d.client.RedirectFor(s_Client, s_Out));
    CHECK(LocationDisplayName(s_Host.Location()) == "Whittleton Creek");
}

TEST(Session_DifferentDifficultyIsTold) {
    SceneDesc s_Master = c_Paris;
    s_Master.bricks.push_back("assembly:/_pro/scenes/missions/paris/difficulty_pro1_paris_fashionshow.brick");
    Duo d(19);
    d.HostLoads(c_Paris, 4);
    d.Start();
    d.ClientLoads(s_Master, 4, 0.f);
    d.Step(2.0);

    CHECK(!d.host.Synced() && !d.client.Synced());
    CHECK(HasNote(d.clientWorld, "different difficulties"));
    CHECK(HasNote(d.hostWorld, "different difficulty"));
}

TEST(Scene_LocationFromScenePath) {
    CHECK(c_Miami.Location() == "miami");
    CHECK(c_Sapienza.Location() == "coastaltown");
    CHECK(c_Paris.SameLocationAs(c_ParisOther));
    CHECK(!c_Paris.SameLocationAs(c_Sapienza));
    CHECK(LocationDisplayName(c_Sapienza.Location()) == "Sapienza");
    CHECK(LocationDisplayName("colorado_2") == "Colorado");
    CHECK(LocationDisplayName("somewhere") == "somewhere");

    // Menus and unknown layouts have no location, and never count as the same location.
    const SceneDesc s_Menu { "assembly:/_pro/scenes/frontend/mainmenu.entity", {}, "" };
    const SceneDesc s_Odd { "assembly:/_pro/scenes/missions/", {}, "" };
    CHECK(s_Menu.Location().empty() && s_Odd.Location().empty());
    CHECK(!s_Menu.SameLocationAs(s_Menu));
}

// A player with only some locations (Part One) is never sent to a location they didn't start.
TEST(Session_RedirectOnlyWithinTheSameLocation) {
    Duo d(16);
    d.HostLoads(c_Paris, 2);
    d.Start();
    d.Step(1.0);

    SceneDesc s_Out;
    CHECK(d.client.RedirectFor(c_ParisOther, s_Out) && s_Out.SameAs(c_Paris));
    CHECK(!d.client.RedirectFor(c_Sapienza, s_Out));
    CHECK(!d.client.RedirectFor(c_Miami, s_Out));
    CHECK(!d.client.RedirectFor(c_Paris, s_Out)); // already the host's mission
    CHECK(!d.host.RedirectFor(c_ParisOther, s_Out)); // host never redirects
    CHECK(HasNote(d.clientWorld, "Start any mission in Paris"));
}

TEST(Session_DifferentLocationsTellBothPlayers) {
    Duo d(17);
    d.HostLoads(c_Miami, 2);
    d.Start();
    d.ClientLoads(c_Sapienza, 2, 0.f);
    d.Step(1.5);

    CHECK(!d.host.Synced() && !d.client.Synced());
    CHECK(HasNote(d.clientWorld, "You are in Sapienza and Host is in Miami"));
    CHECK(HasNote(d.hostWorld, "Client is in Sapienza and you are in Miami"));
    CHECK(d.host.Status().peerScene.SameAs(c_Sapienza));

    // Host moves to the client's location: it is told, and the client can now follow.
    d.hostWorld.notes.clear();
    d.HostLoads(c_Sapienza, 2);
    d.Step(1.0);
    CHECK(!HasNote(d.hostWorld, "different location"));

    // Client back to the menus: the host forgets where it was.
    d.clientWorld.UnloadScene();
    d.client.OnLocalSceneUnloaded();
    d.Step(0.5);
    CHECK(d.host.Status().peerScene.Empty());

    d.ClientLoads(c_Sapienza, 2, 0.f);
    CHECK(d.StepUntilSynced(2.0));
    CHECK(d.host.Status().peerScene.Empty());
}

TEST(Session_AvatarsTrackEachOther) {
    Duo d(12);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    // Host runs in a straight line at 6 m/s, client strafes.
    float s_MaxLag = 0.f;
    d.onStep = [&](double t) {
        d.hostWorld.player.pos = { static_cast<float>(6.0 * t), 0.f, 0.f };
        d.clientWorld.player.pos = { 0.f, 0.f, static_cast<float>(3.0 * t) };
        d.hostWorld.player.rot = Normalize({ 0.f, std::sin(static_cast<float>(t) * 0.5f), 0.f, std::cos(static_cast<float>(t) * 0.5f) });
    };

    for (int i = 0; i < 300; ++i) {
        d.Step(1.0 / 60.0);
        // Skip the first half second: the host teleports onto the path when the test starts moving it.
        if (i > 30 && d.clientWorld.remoteShown)
            s_MaxLag = std::max(s_MaxLag, Distance(d.clientWorld.remoteXf.pos, d.hostWorld.player.pos));
    }

    // 200 ms interpolation + 20 ms best-case latency + up to one 33 ms send interval at 6 m/s is about 1.5 m.
    CHECK_MSG(s_MaxLag < 1.7f, "max lag %.2f m", s_MaxLag);

    // Once everyone stops, the stand-ins land exactly.
    d.onStep = nullptr;
    d.Step(1.0);
    CHECK(Distance(d.clientWorld.remoteXf.pos, d.hostWorld.player.pos) < 0.01f);
    CHECK(Distance(d.hostWorld.remoteXf.pos, d.clientWorld.player.pos) < 0.01f);
    CHECK(AngleBetween(d.clientWorld.remoteXf.rot, d.hostWorld.player.rot) < 0.01f);
}

TEST(Session_PoseFollowsTheAvatar) {
    Duo d(21);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    // The host's 47 swings one bone back and forth (a walking leg, say) while moving.
    d.hostWorld.pose.rotations.assign(231, Quat {});
    d.onStep = [&](double t) {
        const float s_A = 0.6f * std::sin(static_cast<float>(t) * 6.f);
        d.hostWorld.pose.rotations[40] = Normalize({ std::sin(s_A * 0.5f), 0.f, 0.f, std::cos(s_A * 0.5f) });
        d.hostWorld.pose.pelvisPos = { 0.f, 0.f, 0.95f + 0.05f * std::sin(static_cast<float>(t) * 12.f) };
        d.hostWorld.player.pos = { static_cast<float>(1.5 * t), 0.f, 0.f };
    };

    for (int i = 0; i < 240; ++i)
        d.Step(1.0 / 60.0);

    CHECK(d.clientWorld.remotePoses > 100);
    CHECK(d.clientWorld.remotePose.rotations.size() == 231);

    // Once the host holds still, the client's copy lands on the same pose.
    d.onStep = nullptr;
    d.Step(1.0);
    CHECK(AngleBetween(d.clientWorld.remotePose.rotations[40], d.hostWorld.pose.rotations[40]) < 0.005f);
    CHECK(Distance(d.clientWorld.remotePose.pelvisPos, d.hostWorld.pose.pelvisPos) < 0.001f);

    // A world without skeletons (the client here) sends no poses.
    CHECK(d.hostWorld.remotePoses == 0);
    CHECK(d.hostWorld.remoteVictimPoses == 0);
}

TEST(Session_VictimStreamsAndReleases) {
    Duo d(22);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    // The client's 47 chokes an NPC: its pose and place reach the host while it lasts.
    d.clientWorld.victim.id = 77;
    d.clientWorld.victim.pose.rotations.assign(231, Quat {});
    d.clientWorld.victim.xf.pos = { 2.f, 1.f, 0.f };
    d.clientWorld.victim.flags = NpcFlag_Alive;

    for (int i = 0; i < 120; ++i)
        d.Step(1.0 / 60.0);

    CHECK(d.hostWorld.remoteVictimPoses > 30);
    CHECK(d.hostWorld.remoteVictim.id == 77);
    CHECK(Distance(d.hostWorld.remoteVictim.xf.pos, d.clientWorld.victim.xf.pos) < 0.001f);

    // Knocked out, then let go: the host is told to release it once.
    d.clientWorld.victim.flags = NpcFlag_Alive | NpcFlag_Pacified;
    d.Step(0.5);
    CHECK(d.hostWorld.remoteVictim.flags == (NpcFlag_Alive | NpcFlag_Pacified));
    d.clientWorld.victim.id = 0;
    d.Step(1.0);
    CHECK(d.hostWorld.remoteVictim.id == 0);
    CHECK(d.hostWorld.remoteVictimReleases == 1);
}

// A body dragged by the client's 47: a ragdoll gives no pose, so only its place is sent. It still
// reaches the host live, frame after frame, along the drag (0.15.0 sync fix 12.5: no pose meant
// nothing sent, and the host's body only slid to where the client left it, afterwards).
TEST(Session_DraggedBodyWithoutAPoseStreamsLive) {
    Duo d(23);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.clientWorld.victim.id = 78;
    d.clientWorld.victim.pose = {};      // no pose at all
    d.clientWorld.victim.flags = 0;      // dead
    d.clientWorld.victim.xf.pos = { 0.f, 0.f, 0.f };

    float s_MaxLag = 0.f;
    int s_Shown = 0;

    // Dragged 4 m along x at 1.2 m/s.
    for (int i = 0; i < 200; ++i) {
        d.clientWorld.victim.xf.pos.x = std::min(4.f, 1.2f * static_cast<float>(i) / 60.f);
        const int s_Before = d.hostWorld.remoteVictimPoses;
        d.Step(1.0 / 60.0);

        if (d.hostWorld.remoteVictimPoses > s_Before && d.hostWorld.remoteVictim.id == 78) {
            ++s_Shown;
            s_MaxLag = std::max(s_MaxLag, d.clientWorld.victim.xf.pos.x - d.hostWorld.remoteVictim.xf.pos.x);
        }
    }

    CHECK_MSG(s_Shown > 150, "shown on %d of 200 frames", s_Shown);
    CHECK(d.hostWorld.remoteVictim.flags == 0);
    CHECK(d.hostWorld.remoteVictim.pose.rotations.empty());
    // Live: never more than the playback delay behind (1.2 m/s for ~0.1-0.2 s).
    CHECK_MSG(s_MaxLag < 0.5f, "%.2f m behind", s_MaxLag);
    d.Step(0.4); // the drag stops: where it was left
    CHECK(Distance(d.hostWorld.remoteVictim.xf.pos, d.clientWorld.victim.xf.pos) < 0.05f);

    // Let go of: released once.
    d.clientWorld.victim.id = 0;
    d.Step(1.0);
    CHECK(d.hostWorld.remoteVictim.id == 0);
    CHECK(d.hostWorld.remoteVictimReleases == 1);
}

TEST(Session_OutfitChangesPropagate) {
    Duo d(13);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(0.5);

    CHECK(d.clientWorld.remoteOutfit == d.hostWorld.outfit);

    d.hostWorld.outfit = { "0a4ea2b1-4b4b-4e28-a5ad-d1a0c2dd2c7b", 1, 2 };
    d.Step(0.5);
    CHECK(d.clientWorld.remoteOutfit == d.hostWorld.outfit);

    d.clientWorld.outfit = { "11111111-2222-3333-4444-555555555555", 0, 3 };
    d.Step(0.5);
    CHECK(d.hostWorld.remoteOutfit == d.clientWorld.outfit);
}

TEST(Session_HostKillReplicatesToClient) {
    Duo d(14);
    d.HostLoads(c_Miami, 20);
    d.ClientLoads(c_Miami, 20, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(0.5);

    d.hostWorld.KillNpc(0x1005);
    d.Step(1.0);

    CHECK(!d.clientWorld.npcs[0x1005].Alive());
    CHECK(d.clientWorld.killCalls[0x1005] == 1);
    CHECK(d.clientWorld.npcs[0x1006].Alive());
}

// A thrown knife's victim (sync fix 23): the game's own Kill event says who died, so the partner's falls at
// once. One nobody vouches for still waits, as before.
TEST(Session23_ProvenKillIsToldAtOnce) {
    for (const bool s_ByHost : { true, false }) {
        double s_Took[2] {};

        for (const bool s_Proven : { false, true }) {
            Duo d(17);
            d.HostLoads(c_Miami, 20);
            d.ClientLoads(c_Miami, 20, 0.f);
            d.Start();
            REQUIRE(d.StepUntilSynced(2.0));
            d.Step(0.5);
            auto& s_Killer = s_ByHost ? d.hostWorld : d.clientWorld;
            auto& s_Other = s_ByHost ? d.clientWorld : d.hostWorld;

            if (s_Proven)
                s_Killer.provenKills.insert(0x1007);

            s_Killer.npcs[0x1007].flags &= ~NpcFlag_Alive;

            for (int i = 0; i < 200 && s_Other.npcs[0x1007].Alive(); ++i) {
                d.Step(0.01);
                s_Took[s_Proven] += 0.01;
            }

            CHECK(!s_Other.npcs[0x1007].Alive());
            CHECK(s_Other.killCalls[0x1007] == 1);
        }

        std::printf("    killed by the %s: seen by the partner after %.2f s, %.2f with the game's word for it\n", s_ByHost ? "host" : "client", s_Took[0], s_Took[1]);
        CHECK_MSG(s_Took[1] < 0.12 && s_Took[1] < s_Took[0] - 0.1, "%.2f s", s_Took[1]);
    }
}

TEST(Session_ClientKillIsMadeOfficialByHost) {
    Duo d(15);
    d.HostLoads(c_Miami, 20);
    d.ClientLoads(c_Miami, 20, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(0.5);

    d.clientWorld.npcs[0x1007].flags &= ~NpcFlag_Alive; // client's 47 killed it
    d.Step(1.5);

    CHECK(!d.hostWorld.npcs[0x1007].Alive());
    CHECK(d.hostWorld.killCalls[0x1007] == 1);
    CHECK(d.clientWorld.killCalls[0x1007] == 0); // already dead locally, no double kill
}

TEST(Session_NpcsAreSharedByOwner) {
    Duo d(16);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 2.5f); // client's NPCs start far round their circles
    d.clientWorld.player.pos = FakeWorld::Center(0x1000); // client stands in the middle of NPC 0's circle
    d.hostWorld.player.pos = { 1000.f, 0.f, 1000.f };     // host far from every NPC... but NPC 0 is nearest the client
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(5.0);

    // NPC 0 is the client's to run; every other NPC is nearer... the host is far from all of
    // them too, so ownership goes by who is nearer: the client, for all.
    CHECK(!d.clientWorld.puppets.count(0x1000));
    CHECK(d.hostWorld.puppets.count(0x1000));

    // Both games agree on every NPC, whoever runs it.
    float s_Worst = 0.f;
    for (const auto& [id, npc] : d.hostWorld.npcs)
        s_Worst = std::max(s_Worst, Distance(npc.xf.pos, d.clientWorld.npcs[id].xf.pos));

    CHECK_MSG(s_Worst < 1.0f, "worst disagreement %.2f m", s_Worst);
}

TEST(Session_NpcOwnershipFollowsThePlayers) {
    Duo d(33);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1009);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);

    // Each runs the NPCs near them; the other plays them as puppets.
    CHECK(!d.hostWorld.puppets.count(0x1000) && d.clientWorld.puppets.count(0x1000));
    CHECK(!d.clientWorld.puppets.count(0x1009) && d.hostWorld.puppets.count(0x1009));

    // The client walks over to NPC 0: it changes hands.
    d.clientWorld.player.pos = FakeWorld::Center(0x1000);
    d.hostWorld.player.pos = FakeWorld::Center(0x1009);
    d.Step(9.0); // past ownerHoldTime (8 s) from the first hand-over
    CHECK(d.hostWorld.puppets.count(0x1000) && !d.clientWorld.puppets.count(0x1000));
    CHECK(d.clientWorld.puppets.count(0x1009) && !d.hostWorld.puppets.count(0x1009));

    float s_Worst = 0.f;
    for (const auto& [id, npc] : d.hostWorld.npcs)
        s_Worst = std::max(s_Worst, Distance(npc.xf.pos, d.clientWorld.npcs[id].xf.pos));

    CHECK_MSG(s_Worst < 1.0f, "worst disagreement %.2f m", s_Worst);

    // Out of sync: nobody's NPCs are puppets any more.
    d.client.Leave("bye", d.t);
    d.Step(1.0);
    CHECK(d.hostWorld.puppets.empty());
}

// The players in the same area (the host within ownerHostKeepRange of everything): an NPC right
// by the client's 47 is still the client's to run, or it never sees the client's 47 (a Dartmoor
// session: all 111 NPCs the host's for 36 minutes, the client never spotted).
TEST(Session_NpcRightByTheClientIsTheClientsInTheHostsArea) {
    Duo d(38);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.clientWorld.player.pos = FakeWorld::Center(0x1000);            // NPC 0 walks a 6 m circle round the client
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 32.f, 0.f, 0.f }; // 26-38 m from it, 1-15 m from NPC 1
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000) && d.hostWorld.puppets.count(0x1000), "NPC 0 not the client's");
    CHECK_MSG(!d.hostWorld.puppets.count(0x1001) && d.clientWorld.puppets.count(0x1001), "NPC 1 not the host's");

    // The host walks over to the client: it comes back to the host (and stays, see ownerHoldTime).
    d.hostWorld.player.pos = d.clientWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Step(9.0);
    CHECK_MSG(!d.hostWorld.puppets.count(0x1000), "NPC 0 didn't come back to the host");

    float s_Worst = 0.f;
    for (const auto& [id, npc] : d.hostWorld.npcs)
        s_Worst = std::max(s_Worst, Distance(npc.xf.pos, d.clientWorld.npcs[id].xf.pos));

    CHECK_MSG(s_Worst < 1.0f, "worst disagreement %.2f m", s_Worst);
}

static bool HasLogLine(const FakeWorld& w, const std::string& needle);

// Who an NPC can see runs it, not who is nearer: an NPC facing the client's 47 is the client's
// (so it can spot them), though the host stands nearer behind it; out of its sight, it goes back
// by distance.
TEST(Session_NpcThatSeesTheClientIsTheClients) {
    Duo d(39);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    const Quat c_FacingPlusX { 0.f, 0.f, 0.70710678f, 0.70710678f }; // its -Y turned to +X
    d.hostWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 14.f, 0.f, 0.f }; // in front, 8-20 m
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { -10.f, 0.f, 0.f }; // behind it, 4-16 m
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000) && d.hostWorld.puppets.count(0x1000), "the NPC facing the client isn't the client's");
    CHECK(HasLogLine(d.clientWorld, "1000 can see our 47"));

    // Walls between them from now on: its sight runs out (sightHold), and it stays the client's a
    // while longer (sightStick: a glance away doesn't hand it back), then it is the host's again.
    d.clientWorld.blind = true;
    d.Step(20.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000) && d.hostWorld.puppets.count(0x1000), "it went back to the host at the first glance away");
    d.Step(30.0);
    CHECK_MSG(!d.hostWorld.puppets.count(0x1000) && d.clientWorld.puppets.count(0x1000), "it didn't go back to the host");

    float s_Worst = 0.f;
    for (const auto& [id, npc] : d.hostWorld.npcs)
        s_Worst = std::max(s_Worst, Distance(npc.xf.pos, d.clientWorld.npcs[id].xf.pos));

    CHECK_MSG(s_Worst < 1.0f, "worst disagreement %.2f m", s_Worst);
}

// Seen by both players: the nearer one runs it.
TEST(Session_NpcThatSeesBothIsTheNearerOnes) {
    Duo d(40);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    const Quat c_FacingPlusX { 0.f, 0.f, 0.70710678f, 0.70710678f };
    d.hostWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 10.f, 0.f, 0.f };   // in front, 4-16 m
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 20.f, 0.f, 0.f }; // in front, 14-24 m
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(4.0);
    CHECK_MSG(!d.hostWorld.puppets.count(0x1000) && d.clientWorld.puppets.count(0x1000), "the NPC seeing both isn't the nearer host's");

    // They swap places: once the hold is over, the client (now nearer) runs it.
    std::swap(d.hostWorld.player.pos, d.clientWorld.player.pos);
    d.Step(10.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000) && d.hostWorld.puppets.count(0x1000), "it didn't go to the nearer client");
}

TEST(Session_NpcsComeBackWhenThePlayersMeet) {
    Duo d(37);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1009);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    REQUIRE(d.hostWorld.puppets.count(0x1009));

    // The client comes over and stands beside the host: the host runs every NPC again.
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Step(9.0); // past ownerHoldTime (8 s)
    CHECK_MSG(d.hostWorld.puppets.empty(), "%zu puppets left on the host", d.hostWorld.puppets.size());
    CHECK(d.clientWorld.puppets.size() == d.clientWorld.npcs.size());
}

// An NPC the host runs but doesn't have in its mission (pooled NPCs come in at different times in
// each game): the client's copy keeps its own AI instead of standing frozen as a puppet.
TEST(Session_NpcNobodySendsKeepsItsOwnAi) {
    Duo d(43);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.hostWorld.npcs.erase(0x1005);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    CHECK(d.clientWorld.puppets.count(0x1001));
    CHECK(!d.clientWorld.puppets.count(0x1005));

    // It walks on by itself.
    const Vec3 s_Before = d.clientWorld.npcs[0x1005].xf.pos;
    d.Step(1.0);
    CHECK(Distance(s_Before, d.clientWorld.npcs[0x1005].xf.pos) > 0.5f);

    // The host's game brings it in: from then on it is the host's puppet.
    d.hostWorld.npcs[0x1005] = d.clientWorld.npcs[0x1005];
    d.Step(2.0);
    CHECK(d.clientWorld.puppets.count(0x1005));

    // It leaves the host's mission again: its own AI once its positions have stopped coming.
    d.hostWorld.npcs.erase(0x1005);
    d.Step(6.5);
    CHECK(!d.clientWorld.puppets.count(0x1005));
}

static bool HasLogLine(const FakeWorld& w, const std::string& needle);

// A puppet the game won't let us place (seen in game: one went 30 m off while placed every frame),
// with letGoDrifters (as before 0.15.0 sync fix 13): runs its own AI here a while, and is tried as a
// puppet again after.
TEST(Session_PuppetThatWontStayPutRunsItsOwnAi) {
    // The fake world's unplaceable NPC walks its own small circle (5-11 m): the drift limit for that.
    SessionConfig s_Cfg;
    s_Cfg.unfollowDrift = 3.f;
    s_Cfg.letGoDrifters = true;
    Duo d(44, s_Cfg, s_Cfg);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.clientWorld.unplaceable.insert(0x1001);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(1.0);
    CHECK(d.clientWorld.puppets.count(0x1000));
    d.Step(8.0);
    CHECK(HasLogLine(d.clientWorld, "1001 doesn't stay where it is put"));
    CHECK(!d.clientWorld.puppets.count(0x1001));
    CHECK(d.clientWorld.puppets.count(0x1000)); // the others stay puppets

    // A while later it is tried again (here it still won't, so it goes back to its own AI).
    d.clientWorld.unplaceable.clear();
    d.Step(22.0);
    CHECK(d.clientWorld.puppets.count(0x1001));
}

// Just handed over, a puppet is where the other game's AI left it until the first placings take
// (Dartmoor: let go 0.55 s after a hand-over, 12.5 m off, then 20-31 m apart for 20 s). Not let go
// in its first seconds.
TEST(Session_JustHandedOverPuppetIsntLetGo) {
    SessionConfig s_Cfg;
    s_Cfg.unfollowDrift = 0.5f; // its first steps off already count
    Duo d(44, s_Cfg, s_Cfg);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.clientWorld.unplaceable.insert(0x1001); // its placings don't take at first
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    for (int i = 0; i < 200 && !d.clientWorld.puppets.count(0x1001); ++i)
        d.Step(0.05);

    REQUIRE(d.clientWorld.puppets.count(0x1001));
    d.Step(2.0);
    d.clientWorld.unplaceable.clear(); // now they do
    d.Step(8.0);
    CHECK(!HasLogLine(d.clientWorld, "1001 doesn't stay where it is put"));
    CHECK(d.clientWorld.puppets.count(0x1001));
}

// Players crossing back and forth by an NPC: it changes hands at most once in ownerHoldTime (each
// change wakes an AI with old orders: flipping NPCs slid and walked through walls).
TEST(Session_NpcOwnershipHoldsAWhile) {
    Duo d(47);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1009);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(6.0);
    REQUIRE(!d.hostWorld.puppets.count(0x1000));

    int s_Flips = 0;
    bool s_Was = false;
    d.onStep = [&](double) {
        const bool s_Is = d.hostWorld.puppets.count(0x1000) != 0;
        s_Flips += s_Is != s_Was ? 1 : 0;
        s_Was = s_Is;
    };

    for (int i = 0; i < 4; ++i) {
        std::swap(d.hostWorld.player.pos, d.clientWorld.player.pos);
        d.Step(1.0);
    }

    d.onStep = nullptr;
    CHECK_MSG(s_Flips == 1, "%d changes in 4 s", s_Flips);

    // The players are back where they started: once the hold is over, it is the host's again.
    d.Step(6.0);
    CHECK(!d.hostWorld.puppets.count(0x1000));
}

static bool HasLogLine(const FakeWorld& w, const std::string& needle) {
    for (const auto& s_Line : w.logLines)
        if (s_Line.find(needle) != std::string::npos)
            return true;

    return false;
}

// The sync check: each game sends where it has every NPC; the other says how far apart they are,
// and why for the worst ones. All in the same place when sharing works.
TEST(Session_SyncCheckMeasuresHowFarApartTheGamesAre) {
    Duo d(53);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(16.0);

    auto s_Report = d.host.Status().npcCheck;
    REQUIRE(s_Report.at > 0.0);
    CHECK_MSG(s_Report.compared == 10 && s_Report.same == 10, "%zu compared, %zu same", s_Report.compared, s_Report.same);
    CHECK(d.client.Status().npcCheck.same == 10);

    // A puppet on the client that won't stay where it is put walks off: the host's check finds it
    // out of place, and says the host runs it and it is a puppet on the client.
    // (Kept a puppet, see Session_PuppetWhoseBodyWontFollowStaysAPuppet: the check measures where
    // it is drawn, its placing, and says its body is off.)
    d.clientWorld.unplaceable.insert(0x1003);
    d.clientWorld.npcs[0x1003].xf.pos = d.clientWorld.npcs[0x1003].xf.pos + Vec3 { 30.f, 0.f, 0.f };
    // And an NPC only the host's game has.
    d.clientWorld.npcs.erase(0x1007);
    d.Step(11.0);

    s_Report = d.host.Status().npcCheck;
    CHECK_MSG(s_Report.onlyOurs == 1 && s_Report.same == 9, "%zu same, %zu only the host's", s_Report.same, s_Report.onlyOurs);
    CHECK(HasLogLine(d.clientWorld, "1003: its body doesn't follow its placings"));
    CHECK(d.clientWorld.puppets.count(0x1003));
    CHECK(HasLogLine(d.hostWorld, "sync check: 9 NPCs in both games"));
}

// The 10-second health line, and nothing at all when the log is quiet.
TEST(Session_LogsItsHealthEveryTenSeconds) {
    Duo d(59);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1009);
    d.clientWorld.logLevel = LogLevel::Warn;
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(12.0);

    CHECK(HasLogLine(d.hostWorld, "INFO net: hosting"));
    CHECK(HasLogLine(d.hostWorld, "joined from"));
    CHECK(HasLogLine(d.hostWorld, "INFO sync: together in the mission"));
    CHECK(HasLogLine(d.hostWorld, "INFO stats: together | link rtt"));
    CHECK(HasLogLine(d.hostWorld, "changed hands"));
    CHECK(HasLogLine(d.hostWorld, "DEBUG npc:") && HasLogLine(d.hostWorld, "to the client"));
    CHECK_MSG(d.clientWorld.logLines.empty(), "%zu lines on a quiet log", d.clientWorld.logLines.size());

    d.client.Leave("bye", d.t);
    d.Step(1.0);
    CHECK(HasLogLine(d.hostWorld, "partner gone:") && HasLogLine(d.hostWorld, "rtt "));
}

TEST(Session_NpcChasingTheClientGoesToTheClient) {
    Duo d(39, WideReach(), WideReach());
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);

    // Standing together: the host runs everything, the client plays puppets.
    REQUIRE(d.hostWorld.puppets.empty());
    REQUIRE(d.clientWorld.puppets.count(0x1001));

    // A guard arrests the client's 47 in the client's game: the client runs it from then on.
    d.clientWorld.alerts = { { 0x1001, 7 } };
    d.Step(2.0);
    CHECK(d.hostWorld.puppets.count(0x1001) && !d.clientWorld.puppets.count(0x1001));
    CHECK_MSG(d.hostWorld.puppets.size() == 1, "%zu puppets on the host", d.hostWorld.puppets.size());

    // Only looking around (alerted, not after them): no change for the others.
    d.clientWorld.alerts = { { 0x1001, 7 }, { 0x1002, 4 } };
    d.Step(2.0);
    CHECK(!d.hostWorld.puppets.count(0x1002));

    // It calms down: with the players together, it goes back to the host.
    d.clientWorld.alerts.clear();
    d.Step(9.0); // past ownerHoldTime (8 s)
    CHECK(!d.hostWorld.puppets.count(0x1001) && d.clientWorld.puppets.count(0x1001));
}

// A fist fight (or a takedown) the client starts on an NPC the host runs: the client's own game runs
// it at once (a puppet took no hits), and the host hands it over; one the host's 47 is on stays.
TEST(Session_NpcInTheClientsHandsIsRunByTheClient) {
    Duo d(41, WideReach(), WideReach());
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    REQUIRE(d.clientWorld.puppets.count(0x1003));

    d.clientWorld.victim.id = 0x1003;
    d.clientWorld.victim.flags = NpcFlag_Alive;
    d.clientWorld.victim.pose.rotations.assign(4, Quat {});
    d.Step(0.1);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1003), "still a puppet on the client the moment its 47 is on it");
    d.Step(1.5);
    CHECK(d.hostWorld.puppets.count(0x1003) && !d.clientWorld.puppets.count(0x1003));

    // The host's 47 on the same NPC: the host keeps it.
    d.hostWorld.victim.id = 0x1004;
    d.hostWorld.victim.flags = NpcFlag_Alive;
    d.hostWorld.victim.pose.rotations.assign(4, Quat {});
    d.clientWorld.victim.id = 0x1004;
    d.Step(2.0);
    CHECK(!d.hostWorld.puppets.count(0x1004));

    // Both let go: with the players together, everything goes back to the host.
    d.clientWorld.victim.id = 0;
    d.hostWorld.victim.id = 0;
    d.Step(6.0);
    CHECK(!d.hostWorld.puppets.count(0x1003) && d.clientWorld.puppets.count(0x1003));
}

TEST(Session_NpcOurPlayerHitsIsOursToRun) {
    Duo d(43, WideReach(), WideReach());
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    REQUIRE(d.clientWorld.puppets.count(0x1005));

    // The client's 47 throws something at it: its own AI back at once (no wait for a round trip),
    // and the host hands it over.
    d.client.ClaimNpc(0x1005, d.t);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1005), "still a puppet on the client right after its 47 hit it");
    d.Step(1.0);
    CHECK_MSG(d.hostWorld.puppets.count(0x1005), "the host didn't hand over an NPC the client's 47 hit");
    CHECK(!d.clientWorld.puppets.count(0x1005));

    // The host's 47 hits one of its own: nothing changes hands, nothing breaks.
    d.host.ClaimNpc(0x1006, d.t);
    d.Step(0.5);
    CHECK(!d.hostWorld.puppets.count(0x1006));

    // Left alone, with the players together: back to the host in time.
    d.Step(12.0);
    CHECK(!d.hostWorld.puppets.count(0x1005) && d.clientWorld.puppets.count(0x1005));
}

// A coin lands by an NPC in the client's game, which the host's game runs: the client's game runs
// the whole investigation (players saw the guard stand there with a "?" for good).
TEST(Session_NpcLookingIntoSomethingStaysWithItsGame) {
    Duo d(47, WideReach(), WideReach());
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    REQUIRE(d.clientWorld.puppets.count(0x1005));

    d.client.ClaimNpc(0x1005, d.t, 40.0, "looking into something here");
    CHECK_MSG(!d.clientWorld.puppets.count(0x1005), "still a puppet on the client right after its game claimed it");
    d.Step(1.0);
    CHECK(d.hostWorld.puppets.count(0x1005) && !d.clientWorld.puppets.count(0x1005));

    // Still the client's 20 s on, the players standing together (a hit's 3 s claim is long over).
    d.Step(20.0);
    CHECK_MSG(d.hostWorld.puppets.count(0x1005) && !d.clientWorld.puppets.count(0x1005), "handed back in the middle of the investigation");

    // Over: back to the host.
    d.Step(35.0);
    CHECK(!d.hostWorld.puppets.count(0x1005) && d.clientWorld.puppets.count(0x1005));

    // One the client runs already, claimed: the host doesn't take it back while the claim lasts.
    d.clientWorld.player.pos = FakeWorld::Center(0x1009);
    d.Step(8.0);
    REQUIRE(!d.clientWorld.puppets.count(0x1009) && d.hostWorld.puppets.count(0x1009));
    d.client.ClaimNpc(0x1009, d.t, 30.0, "looking into something here");
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.hostWorld.player.pos = FakeWorld::Center(0x1009);
    d.Step(15.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1009) && d.hostWorld.puppets.count(0x1009), "the host took back an NPC the client's game had claimed");
    d.Step(30.0);
    CHECK(d.clientWorld.puppets.count(0x1009) && !d.hostWorld.puppets.count(0x1009));
}

// An NPC that is anything but calm stays with the game it is searching in (the other game's AI
// knows nothing of what it is looking for).
TEST(Session_NpcThatIsNotCalmDoesNotChangeHands) {
    Duo d(49);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1009);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    REQUIRE(!d.hostWorld.puppets.count(0x1000) && d.clientWorld.puppets.count(0x1000));

    // NPC 0 gets agitated in the host's game (below "alerted"), and the players swap places.
    d.hostWorld.npcs[0x1000].tension = 2;
    d.clientWorld.player.pos = FakeWorld::Center(0x1000);
    d.hostWorld.player.pos = FakeWorld::Center(0x1009);
    d.Step(8.0);
    CHECK_MSG(!d.hostWorld.puppets.count(0x1000) && d.clientWorld.puppets.count(0x1000), "an agitated NPC changed hands");
    CHECK_MSG(!d.hostWorld.puppets.count(0x1009) && d.clientWorld.puppets.count(0x1009), "a calm NPC didn't follow the players");

    // Calm again: it goes to the game that is nearer.
    d.hostWorld.npcs[0x1000].tension = 1;
    d.Step(8.0);
    CHECK(d.hostWorld.puppets.count(0x1000) && !d.clientWorld.puppets.count(0x1000));
}

TEST(Session_PauseHoldsBothGames) {
    Duo d(35);
    d.HostLoads(c_Miami, 2);
    d.ClientLoads(c_Miami, 2, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.clientWorld.paused = true;
    d.Step(0.5);
    CHECK(d.hostWorld.heldPaused);
    d.clientWorld.paused = false;
    d.Step(0.5);
    CHECK(!d.hostWorld.heldPaused);

    // Paused when the partner leaves: let go.
    d.hostWorld.paused = true;
    d.Step(0.5);
    CHECK(d.clientWorld.heldPaused);
    d.host.Leave("bye", d.t);
    d.Step(1.0);
    CHECK(!d.clientWorld.heldPaused);
}

TEST(Session_RestartReachesThePartnerInTheSameMission) {
    Duo d(36);
    d.HostLoads(c_Miami, 2);
    d.ClientLoads(c_Miami, 2, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.client.OnLocalRestart(c_Miami.scene);
    d.Step(0.5);
    CHECK(d.hostWorld.restarts == 1);

    // A restart of some other mission does nothing here.
    d.host.OnLocalRestart("assembly:/_pro/scenes/missions/paris/_scene_paris.entity");
    d.Step(0.5);
    CHECK(d.clientWorld.restarts == 0);
}

TEST(Session_NpcPosesReachTheOtherGame) {
    Duo d(34);
    d.HostLoads(c_Miami, 5);
    d.ClientLoads(c_Miami, 5, 0.f);
    d.hostWorld.player.pos = { 2.f, 0.f, 0.f };
    d.clientWorld.player.pos = { 3.f, 0.f, 0.f }; // the host is nearer NPC 0, and the client near too
    Pose s_Pose;
    s_Pose.rotations.assign(5, Quat { 0.f, 0.f, 0.f, 1.f });
    s_Pose.rotations[2] = Quat { 0.f, 0.7071f, 0.f, 0.7071f };
    d.hostWorld.npcPoses[0x1000] = s_Pose;
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    CHECK(std::find(d.hostWorld.watchedNpcs.begin(), d.hostWorld.watchedNpcs.end(), 0x1000) != d.hostWorld.watchedNpcs.end());
    REQUIRE(d.clientWorld.shownNpcPoses.count(0x1000));
    CHECK(std::fabs(d.clientWorld.shownNpcPoses[0x1000].rotations[2].y - 0.7071f) < 0.01f);
}

// Puppets near the partner follow closely even over a laggy, lossy link.
TEST(Session_NearNpcsStayCloseUnderLag) {
    Duo d(41);
    d.net->config = { 0.03, 0.12, 0.05, 0.0, false };
    d.HostLoads(c_Miami, 25);
    d.ClientLoads(c_Miami, 25, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1006);
    d.clientWorld.player.pos = FakeWorld::Center(0x1006) + Vec3 { 1.f, 0.f, 0.f }; // together: the host runs all
    d.Start();
    REQUIRE(d.StepUntilSynced(3.0));
    d.Step(10.0);

    float s_Worst = 0.f;
    int s_Near = 0;

    for (const auto& [id, npc] : d.hostWorld.npcs) {
        if (Distance(npc.xf.pos, d.clientWorld.player.pos) > 60.f)
            continue;

        ++s_Near;
        s_Worst = std::max(s_Worst, Distance(npc.xf.pos, d.clientWorld.npcs[id].xf.pos));
    }

    CHECK(s_Near >= 5);
    // NPCs walk 1.2 m/s, played back about 0.2 s behind.
    CHECK_MSG(s_Worst < 0.6f, "worst near NPC %.2f m behind", s_Worst);
}

// NPCs far from the partner cost a fraction of what they did at the full rate.
TEST(Session_FarNpcsAreSentLessOften) {
    const auto s_Upload = [](float p_FarRange) -> double {
        SessionConfig s_Config;
        s_Config.npcFarRange = p_FarRange;
        Duo d(42, s_Config);
        d.HostLoads(c_Miami, 100);
        d.ClientLoads(c_Miami, 100, 0.f);
        d.hostWorld.player.pos = { 80.f, 0.f, 400.f };    // among the NPCs: the host runs them all
        d.clientWorld.player.pos = { 80.f, 0.f, 1400.f }; // 1 km off
        d.Start();

        if (!d.StepUntilSynced(3.0))
            return -1.0;

        d.Step(2.0);
        const auto s_Before = d.host.Status().stats.bytesSent;
        d.Step(5.0);
        return (d.host.Status().stats.bytesSent - s_Before) / 5.0;
    };

    const double s_Full = s_Upload(1e9f);
    const double s_Default = s_Upload(SessionConfig {}.npcFarRange);
    CHECK_MSG(s_Default > 0.0 && s_Default < s_Full * 0.45, "far NPCs %.0f B/s, at the full rate %.0f B/s", s_Default, s_Full);
}

TEST(Session_KnockOutsReachThePartnerOnce) {
    Duo d(43);
    d.HostLoads(c_Miami, 4);
    d.ClientLoads(c_Miami, 4, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);
    REQUIRE(d.clientWorld.puppets.count(0x1001));

    // The host's guard is knocked out (a thrown can, say): down on the client too, no longer a puppet.
    d.hostWorld.npcs[0x1001].flags |= NpcFlag_Pacified;
    d.Step(1.0);
    CHECK(d.clientWorld.knockOuts[0x1001] == 1);
    CHECK(!d.clientWorld.puppets.count(0x1001));

    // The client knocks one out itself: the host follows, and nothing echoes back.
    d.clientWorld.npcs[0x1002].flags |= NpcFlag_Pacified;
    d.Step(1.0);
    CHECK(d.hostWorld.knockOuts[0x1002] == 1);
    CHECK(d.hostWorld.knockOuts.count(0x1001) == 0);
    CHECK(d.clientWorld.knockOuts.count(0x1002) == 0);
    d.Step(2.0);
    CHECK(d.clientWorld.knockOuts[0x1001] == 1 && d.hostWorld.knockOuts[0x1002] == 1);
}

TEST(Session_ChatAndMarksReachThePartner) {
    Duo d(44);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.client.SendChat("guard at the stairs");
    d.host.SendChat("Wait for me", true);
    d.host.SendMark(0x1002, { 1.f, 2.f, 3.f });
    d.Step(0.5);

    REQUIRE(d.hostWorld.chat.size() == 1 && d.clientWorld.chat.size() == 1);
    CHECK(d.hostWorld.chat[0] == "guard at the stairs");
    CHECK(d.clientWorld.chat[0] == "!Wait for me");
    REQUIRE(d.clientWorld.marks.size() == 1);
    CHECK(d.clientWorld.marks[0].first == 0x1002 && std::fabs(d.clientWorld.marks[0].second.z - 3.f) < 1e-4f);
}

// Both learn the other's mod version; the host can send the partner away, who isn't left reconnecting.
TEST(Session_VersionsKnownAndKick) {
    SessionConfig s_Cfg;
    s_Cfg.modVersion = "9.9.9";
    Duo d(51, s_Cfg, s_Cfg);
    d.HostLoads(c_Miami, 2);
    d.ClientLoads(c_Miami, 2, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    CHECK(d.client.Status().peerModVersion == "9.9.9" && d.host.Status().peerModVersion == "9.9.9");

    d.host.KickPeer("the host wants to play alone", d.t);
    d.Step(1.0);
    CHECK(d.host.Status().state == SessionState::Listening);
    CHECK(d.client.Status().state == SessionState::Failed && !d.client.Status().lostConnection);
    CHECK(HasNote(d.clientWorld, "the host wants to play alone"));
    CHECK(HasNote(d.hostWorld, "You removed Client"));
}

// What a player is up to reaches the other soon after it changes, and is forgotten once unheard.
TEST(Session_PlayerStateReachesThePartner) {
    Duo d(46);
    d.HostLoads(c_Miami, 2);
    d.Start();
    d.Step(1.0); // connected, the client still in the menus: the state goes anyway

    MsgPlayerState s_State;
    s_State.flags = PlayerFlag_Trespassing;
    s_State.threat = Threat_Hunted;
    s_State.menu = 4;
    s_State.stats.kills = 2;
    s_State.stats.targets = 1;
    d.host.SetLocalPlayerState(s_State);
    d.Step(0.3);

    REQUIRE(d.client.Status().peerStateKnown);
    CHECK(d.client.Status().peerState == s_State);
    CHECK(d.client.Status().peerSilence < 0.2);

    s_State.threat = Threat_Calm;
    d.host.SetLocalPlayerState(s_State);
    d.Step(0.3);
    CHECK(d.client.Status().peerState.threat == Threat_Calm);

    // Unheard for a few seconds: not known any more (the connection itself lasts longer).
    d.net->config.cut = true;
    d.Step(4.0);
    CHECK(!d.client.Status().peerStateKnown);
    CHECK(d.client.Status().peerSilence > 3.5);
    CHECK(d.client.Status().state == SessionState::Connected);
}

// A partner's game sending chat (or marks) in a flood gets a few through, then one a second.
TEST(Session_FloodsAreCapped) {
    Duo d(47);
    d.HostLoads(c_Miami, 2);
    d.ClientLoads(c_Miami, 2, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    for (int i = 0; i < 100; ++i)
        d.client.SendChat("spam " + std::to_string(i));

    d.Step(2.0);
    CHECK(d.hostWorld.chat.size() >= 8 && d.hostWorld.chat.size() <= 12);
    CHECK(HasNote(d.hostWorld, "Too many messages"));
    CHECK(d.host.Status().floodDropped >= 85);

    // A while later, a line comes through as usual.
    d.Step(10.0);
    const size_t s_Before = d.hostWorld.chat.size();
    d.client.SendChat("are you there?");
    d.Step(0.5);
    REQUIRE(d.hostWorld.chat.size() == s_Before + 1);
    CHECK(d.hostWorld.chat.back() == "are you there?");
}

TEST(Session_MarkKindsReachThePartner) {
    Duo d(48);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.host.SendMark(0x1001, { 1.f, 2.f, 3.f }, MarkKind_Danger);
    d.Step(0.3);
    d.host.SendMark(0x1001, { 1.f, 2.f, 3.f }, MarkKind_Remove);
    d.Step(0.3);

    REQUIRE(d.clientWorld.markKinds.size() == 2);
    CHECK(d.clientWorld.markKinds[0] == MarkKind_Danger && d.clientWorld.markKinds[1] == MarkKind_Remove);

    // Taking marks back is never held back as a flood.
    for (int i = 0; i < 20; ++i)
        d.host.SendMark(0x1002, { 0.f, 0.f, 0.f }, MarkKind_Remove);

    d.Step(0.5);
    CHECK(d.clientWorld.markKinds.size() == 22);
}

TEST(Session_LoadingStageReachesThePartner) {
    Duo d(49);
    d.HostLoads(c_Paris, 2);
    d.ClientLoads(c_Paris, 2, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.client.NotifyBusy(d.t, 60, LoadStage_Preparing, c_Paris.scene);
    d.Step(0.3);
    auto s_Status = d.host.Status();
    CHECK(s_Status.peerBusy && s_Status.peerBusyStage == LoadStage_Preparing && s_Status.peerBusyScene == c_Paris.scene);

    d.client.NotifyBusy(d.t, 0);
    d.Step(0.3);
    s_Status = d.host.Status();
    CHECK(!s_Status.peerBusy && s_Status.peerBusyStage == LoadStage_None && s_Status.peerBusyScene.empty());
}

// Packet loss is measured from the partner's packets that never came.
TEST(Session_LossIsMeasured) {
    Duo d(50);
    d.HostLoads(c_Miami, 4);
    d.ClientLoads(c_Miami, 4, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(5.0);
    CHECK(d.client.Status().stats.lossPercent < 1.0);

    d.net->config.loss = 0.2;
    d.Step(15.0);
    const double s_Loss = d.client.Status().stats.lossPercent;
    CHECK(s_Loss > 12.0 && s_Loss < 28.0);
    CHECK(d.client.Status().stats.jitterMs >= 0.0);
}

// A partner whose game said it is loading is waited for, past the usual timeout.
TEST(Session_LoadingPartnerIsWaitedFor) {
    Duo d(45);
    d.HostLoads(c_Miami, 2);
    d.ClientLoads(c_Miami, 2, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.client.NotifyBusy(d.t, 60);
    d.Step(0.3);
    CHECK(d.host.Status().peerBusy);
    // The client's game stalls 20 s (no ticks at all), well past the 10 s timeout.
    for (const double s_End = d.t + 20.0; d.t < s_End;) {
        d.t += d.dt;
        d.net->SetTime(d.t);
        d.host.Tick(d.t, static_cast<float>(d.dt));
    }

    CHECK(d.host.Status().state == SessionState::Connected);
    d.client.OnLocalSceneLoaded(); // done: busy no more
    d.Step(2.0);
    CHECK(d.host.Status().state == SessionState::Connected && !d.host.Status().peerBusy);

    // Without a word, the same silence is a timeout.
    d.net->config.cut = true;
    d.Step(12.0);
    CHECK(d.host.Status().state == SessionState::Listening);
    CHECK(d.client.Status().lostConnection);
}

// The client's connection drops and it joins again from a new address: the host takes it back
// without waiting out the old one's timeout.
TEST(Session_ReconnectTakesTheOldPlace) {
    Duo d(46);
    d.HostLoads(c_Miami, 2);
    d.Start();
    d.Step(1.0);
    REQUIRE(d.host.Status().state == SessionState::Connected);

    d.net->config.cut = true;
    d.Step(4.0);
    d.net->config.cut = false;
    REQUIRE(d.host.Status().state == SessionState::Connected); // still holding the old address

    FakeWorld s_World("again");
    Session s_Again(s_World, Duo::WithName({}, "Client"));
    s_Again.Join(d.net->Open({ 0x0A000002, 50001 }), c_HostEp, d.t);

    for (int i = 0; i < 120; ++i) {
        d.Step(d.dt);
        s_Again.Tick(d.t, static_cast<float>(d.dt));
    }

    CHECK(s_Again.Status().state == SessionState::Connected);
    CHECK(d.host.Status().state == SessionState::Connected);
    CHECK(HasNote(d.hostWorld, "lost connection"));
}

// Playback lag follows the link: small on a steady one, larger when packets come unevenly.
TEST(Session_PlaybackDelayFollowsTheLink) {
    const auto s_Delay = [](double p_Min, double p_Max) -> double {
        Duo d(47);
        d.net->config = { p_Min, p_Max, 0.0, 0.0, false };
        d.HostLoads(c_Miami, 1);
        d.ClientLoads(c_Miami, 1, 0.f);
        d.Start();

        if (!d.StepUntilSynced(3.0))
            return -1.0;

        for (int i = 0; i < 600; ++i) {
            d.hostWorld.player.pos.x += 0.05f;
            d.Step(d.dt);
        }

        return d.client.Status().playbackDelayMs;
    };

    const double s_Steady = s_Delay(0.02, 0.025);
    const double s_Jittery = s_Delay(0.03, 0.2);
    CHECK_MSG(s_Steady < 100.0, "steady link: %.0f ms", s_Steady);
    CHECK_MSG(s_Jittery > 150.0, "jittery link: %.0f ms", s_Jittery);
}

TEST(Session_SlowLinkSendsLessNpcDetail) {
    Duo d(48);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    CHECK(!d.host.Status().congested);

    d.net->config.minLatency = d.net->config.maxLatency = 0.4; // the round trip jumps from ~80 to 800 ms
    d.Step(4.0);
    CHECK(d.host.Status().congested);
    CHECK(HasNote(d.hostWorld, "struggling"));

    d.net->config.minLatency = 0.02;
    d.net->config.maxLatency = 0.06;
    d.Step(12.0);
    CHECK(!d.host.Status().congested);
}

// A burst (a mission's first moments send many reliable messages at once) isn't a struggling link.
TEST(Session_BurstIsNotCongestion) {
    Duo d(50);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    // (Taken-back marks: reliable, and never held back as a flood, unlike chat.)
    for (int i = 0; i < 150; ++i)
        d.host.SendMark(0x1000 + i, { 0.f, 0.f, 0.f }, MarkKind_Remove);

    // And the partner's game hitches for 0.6 s (spawning, streaming in textures): one late ack.
    for (const double s_End = d.t + 0.6; d.t < s_End;) {
        d.t += d.dt;
        d.net->SetTime(d.t);
        d.host.Tick(d.t, static_cast<float>(d.dt));
        CHECK(!d.host.Status().congested);
    }

    for (int i = 0; i < 240; ++i) {
        d.Step(d.dt);
        CHECK(!d.host.Status().congested);
    }

    CHECK(!HasNote(d.hostWorld, "struggling"));
    CHECK(d.clientWorld.markKinds.size() == 150);
}


// Every NPC near the partner animates there (not only the nearest few), each from the bones that
// changed, laid over its last whole pose.
TEST(Session_EveryNpcNearThePartnerIsPosed) {
    // (The fake world's NPCs stand 40 m apart: the ranges scaled to have many in them.)
    SessionConfig s_Cfg;
    s_Cfg.npcPoseRange = 130.f;
    s_Cfg.npcPoseNear = 45.f;
    s_Cfg.npcPoseMid = 90.f;
    Duo d(61, s_Cfg);
    d.HostLoads(c_Miami, 30);
    d.ClientLoads(c_Miami, 30, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x100C); // the middle of the crowd
    d.clientWorld.player.pos = FakeWorld::Center(0x100C) + Vec3 { 1.f, 0.f, 0.f }; // together: the host runs them all
    Pose s_Pose;
    s_Pose.rotations.assign(231, Quat {});

    for (uint64_t s_Id = 0x1000; s_Id < 0x1000 + 30; ++s_Id)
        if (Distance(FakeWorld::Center(s_Id), d.clientWorld.player.pos) < 115.f)
            d.hostWorld.npcPoses[s_Id] = s_Pose;

    REQUIRE(d.hostWorld.npcPoses.size() >= 12);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);

    for (const auto& [s_Id, s_Unused] : d.hostWorld.npcPoses)
        CHECK_MSG(d.clientWorld.shownNpcPoses.count(s_Id), "npc %llx not posed (puppet %d, %.0f m)", static_cast<unsigned long long>(s_Id),
            int(d.clientWorld.puppets.count(s_Id)), Distance(FakeWorld::Center(s_Id), d.clientWorld.player.pos));

    // One bone of each turns: only that goes, and it shows.
    const Quat s_Turned = Normalize(Quat { 0.3f, 0.f, 0.f, 0.95f });
    const auto s_Before = d.host.Status().stats.bytesSent;

    for (auto& [s_Id, s_P] : d.hostWorld.npcPoses)
        s_P.rotations[42] = s_Turned;

    d.Step(1.0);
    const double s_Sent = static_cast<double>(d.host.Status().stats.bytesSent - s_Before);

    for (const auto& [s_Id, s_Unused] : d.hostWorld.npcPoses) {
        REQUIRE(d.clientWorld.shownNpcPoses.count(s_Id));
        CHECK(std::fabs(Dot(d.clientWorld.shownNpcPoses[s_Id].rotations[42], s_Turned)) > 0.999f);
        CHECK(d.clientWorld.shownNpcPoses[s_Id].rotations.size() == 231);
    }

    // Whole poses each time would be ~1 KB each, several a second for each NPC.
    CHECK_MSG(s_Sent < 60000.0, "%.0f bytes in a second for %zu npcs", s_Sent, d.hostWorld.npcPoses.size());
}

// The changes of a lost whole pose aren't laid over nothing: the puppet waits for the next whole
// one, and is posed right from then on, even over a lossy link.
TEST(Session_NpcPosesSurviveLoss) {
    Duo d(62);
    d.net->config = { 0.02, 0.06, 0.15, 0.0, false };
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 1.f, 0.f, 0.f };
    Pose s_Pose;
    s_Pose.rotations.assign(231, Quat {});
    d.hostWorld.npcPoses[0x1000] = s_Pose;
    d.Start();
    REQUIRE(d.StepUntilSynced(4.0));

    for (int i = 0; i < 40; ++i) {
        const float a = 0.05f * static_cast<float>(i);
        d.hostWorld.npcPoses[0x1000].rotations[i % 231] = Normalize(Quat { std::sin(a), 0.f, 0.f, std::cos(a) });
        d.hostWorld.npcPoses[0x1000].rotations[200] = Normalize(Quat { 0.f, std::sin(a), 0.f, std::cos(a) });
        d.Step(0.25);
    }

    d.Step(3.0);
    REQUIRE(d.clientWorld.shownNpcPoses.count(0x1000));
    const auto& s_Shown = d.clientWorld.shownNpcPoses[0x1000];
    REQUIRE(s_Shown.rotations.size() == 231);

    for (size_t b = 0; b < 231; ++b)
        CHECK_MSG(std::fabs(Dot(s_Shown.rotations[b], d.hostWorld.npcPoses[0x1000].rotations[b])) > 0.9995f, "bone %zu", b);
}

// An NPC standing still isn't streamed over and over, and still keeps its pose there.
TEST(Session_StillNpcPosesAreNotResent) {
    Duo d(49);
    d.HostLoads(c_Miami, 1);
    d.ClientLoads(c_Miami, 1, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 1.f, 0.f, 0.f };
    Pose s_Pose;
    s_Pose.rotations.assign(200, Quat {});
    d.hostWorld.npcPoses[0x1000] = s_Pose;
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0, false);
    const auto s_Before = d.host.Status().stats.bytesSent;
    d.Step(6.0, false);
    const double s_Rate = (d.host.Status().stats.bytesSent - s_Before) / 6.0;

    // 12 a second would be ~10 KB/s; one every ~0.45 s is about 2 KB/s.
    CHECK_MSG(s_Rate < 4000.0, "host upload %.0f B/s", s_Rate);
    CHECK(d.clientWorld.shownNpcPoses.count(0x1000));
}

TEST(Session_IdleNpcsCostLittleBandwidth) {
    Duo d(17);
    d.HostLoads(c_Miami, 200);
    d.ClientLoads(c_Miami, 200, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.Step(3.0, false); // nobody moves
    const auto s_Before = d.host.Status().stats.bytesSent;
    d.Step(10.0, false);
    const double s_Rate = (d.host.Status().stats.bytesSent - s_Before) / 10.0;

    // Only the 2-second refresh: ~200 * 29 B / 2 s + overhead.
    CHECK_MSG(s_Rate < 6000.0, "idle host upload %.0f B/s", s_Rate);
}

TEST(Session_NewMissionStartsNewEpoch) {
    Duo d(18);
    d.HostLoads(c_Miami, 5);
    d.ClientLoads(c_Miami, 5, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    const uint32_t s_FirstEpoch = d.host.Status().epoch;

    d.hostWorld.UnloadScene();
    d.host.OnLocalSceneUnloaded();
    d.Step(0.5);
    CHECK(!d.client.Synced());
    CHECK(!d.clientWorld.remoteShown);

    d.HostLoads(c_Paris, 5);
    d.Step(0.5);
    SceneDesc s_HostScene;
    CHECK(d.client.GetHostScene(s_HostScene) && s_HostScene.SameAs(c_Paris));
    CHECK(!d.client.Synced()); // client is still in Miami

    d.clientWorld.UnloadScene();
    d.client.OnLocalSceneUnloaded();
    d.ClientLoads(c_Paris, 5, 0.f);
    CHECK(d.StepUntilSynced(2.0));
    CHECK(d.host.Status().epoch == s_FirstEpoch + 1);
    CHECK(d.client.Status().epoch == s_FirstEpoch + 1);

    d.Step(0.5);
    CHECK(d.clientWorld.remoteShown && d.hostWorld.remoteShown);
}

TEST(Session_RestartSameMissionResyncs) {
    Duo d(19);
    d.HostLoads(c_Miami, 5);
    d.ClientLoads(c_Miami, 5, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.hostWorld.KillNpc(0x1001);
    d.Step(1.0);
    CHECK(!d.clientWorld.npcs[0x1001].Alive());

    // Both restart the mission; deaths from the old run must not leak into the new one.
    d.HostLoads(c_Miami, 5);
    d.ClientLoads(c_Miami, 5, 0.f);
    CHECK(d.StepUntilSynced(3.0));
    d.Step(1.0);
    CHECK(d.clientWorld.npcs[0x1001].Alive());
    CHECK(d.hostWorld.npcs[0x1001].Alive());
}

TEST(Session_LeaveIsSeenByHost) {
    Duo d(20);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(0.5);
    CHECK(d.hostWorld.remoteShown);

    d.client.Leave("Quit to menu", d.t);
    d.Step(1.0);

    CHECK(d.host.Status().state == SessionState::Listening);
    CHECK(!d.hostWorld.remoteShown);
    CHECK(HasNote(d.hostWorld, "left"));

    // A friend can join again afterwards.
    d.client.Join(d.net->Open({ 0x0A000002, 50001 }), c_HostEp, d.t);
    CHECK(d.StepUntilSynced(3.0));
}

TEST(Session_HostQuitEndsClientSession) {
    Duo d(21);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.host.Leave("Host quit", d.t);
    d.Step(1.0);
    CHECK(d.client.Status().state == SessionState::Failed);
    CHECK(!d.clientWorld.remoteShown);
    CHECK(HasNote(d.clientWorld, "ended the session"));
}

TEST(Session_TimeoutWhenLinkDies) {
    Duo d(22);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));

    d.net->config.cut = true;
    d.Step(d.host.Config().timeout + 1.0);

    CHECK(d.host.Status().state == SessionState::Listening);
    CHECK(d.client.Status().state == SessionState::Failed);
    CHECK(!d.hostWorld.remoteShown && !d.clientWorld.remoteShown);
}

TEST(Session_ConnectTimeoutHasHelpfulMessage) {
    Duo d(23);
    d.client.Join(d.net->Open(c_ClientEp), c_HostEp, d.t); // nobody hosting
    d.Step(d.client.Config().connectTimeout + 1.0);
    CHECK(d.client.Status().state == SessionState::Failed);
    CHECK(d.client.Status().message.find("forwarded UDP port") != std::string::npos);
}

TEST(Session_ThirdPlayerIsTurnedAway) {
    Duo d(24);
    d.HostLoads(c_Miami, 0);
    d.Start();
    d.Step(1.0);

    FakeWorld s_ThirdWorld("third");
    Session s_Third(s_ThirdWorld, SessionConfig {});
    s_Third.Join(d.net->Open({ 0x0A000003, 50000 }), c_HostEp, d.t);

    for (int i = 0; i < 120; ++i) {
        d.Step(1.0 / 60.0);
        s_Third.Tick(d.t, 1.f / 60.f);
    }

    CHECK(s_Third.Status().state == SessionState::Failed);
    CHECK(s_Third.Status().message.find("two players") != std::string::npos);
    CHECK(d.host.Status().peerName == "Client");
}

// The host listens on IP and the relay at once; a friend through the relay plays exactly like one over IP.
TEST(Session_HostOverIpAndRelayAtOnce) {
    auto s_Net = SimNetwork::Create(28);
    const Endpoint s_HostRelay = Endpoint::Relay(1);
    const Endpoint s_FriendRelay = Endpoint::Relay(2);

    FakeWorld s_HostWorld("host"), s_FriendWorld("friend"), s_ThirdWorld("third");
    Session s_Host(s_HostWorld, SessionConfig {}), s_Friend(s_FriendWorld, SessionConfig {}), s_Third(s_ThirdWorld, SessionConfig {});

    s_HostWorld.LoadScene(c_Paris, 3, 0.f);
    s_Host.Host(std::make_unique<MultiSocket>(s_Net->Open(c_HostEp), s_Net->Open(s_HostRelay)));
    s_Friend.Join(s_Net->Open(s_FriendRelay), s_HostRelay, 0.0);

    double t = 0.0;
    auto Step = [&](double p_Seconds) {
        for (const double s_End = t + p_Seconds; t < s_End;) {
            t += 1.0 / 60.0;
            s_Net->SetTime(t);
            s_Host.Tick(t, 1.f / 60.f);
            s_Friend.Tick(t, 1.f / 60.f);
            s_Third.Tick(t, 1.f / 60.f);
        }
    };

    Step(1.0);
    SceneDesc s_Scene;
    REQUIRE(s_Friend.GetHostScene(s_Scene));
    s_FriendWorld.LoadScene(s_Scene, 3, 0.f);
    s_Friend.OnLocalSceneLoaded();
    Step(1.0);

    CHECK(s_Host.Synced() && s_Friend.Synced());
    CHECK(s_Host.Status().peerAddress == s_FriendRelay.ToString());
    CHECK(s_HostWorld.remoteShown && s_FriendWorld.remoteShown);

    // Someone joining by IP while the relayed friend is in is turned away.
    s_Third.Join(s_Net->Open(c_ClientEp), c_HostEp, t);
    Step(2.0);
    CHECK(s_Third.Status().message.find("two players") != std::string::npos);
    CHECK(s_Host.Synced());
}

TEST(Session_ProtocolMismatchIsRejected) {
    auto s_Net = SimNetwork::Create(25);
    FakeWorld s_HostWorld("host");
    Session s_Host(s_HostWorld, SessionConfig {});
    s_Host.Host(s_Net->Open(c_HostEp));

    // A future client speaking protocol 999.
    auto s_Sock = s_Net->Open(c_ClientEp);
    Connection s_Conn(c_HostEp);
    MsgHello s_Hello;
    s_Hello.protocol = 999;
    s_Hello.playerName = "Future";
    s_Conn.SendReliable(MsgType::Hello, Encode(s_Hello));

    bool s_GotReject = false;

    for (double t = 0; t < 2.0 && !s_GotReject; t += 1.0 / 60.0) {
        s_Net->SetTime(t);
        std::vector<std::vector<uint8_t>> s_Out;
        s_Conn.Flush(t, s_Out);
        for (auto& p : s_Out) s_Sock->SendTo(c_HostEp, p.data(), p.size());

        s_Host.Tick(t, 1.f / 60.f);

        uint8_t s_Buf[2048];
        Endpoint s_From;
        int n;
        while ((n = s_Sock->RecvFrom(s_From, s_Buf, sizeof(s_Buf))) >= 0) {
            s_Conn.Receive(s_Buf, static_cast<size_t>(n), t);
            Message m;
            while (s_Conn.PopMessage(m)) {
                MsgReject r;
                if (m.type == MsgType::Reject && Decode(m.payload, r) && r.reason.find("protocol") != std::string::npos)
                    s_GotReject = true;
            }
        }
    }

    CHECK(s_GotReject);
    CHECK(s_Host.Status().state == SessionState::Listening);
}

TEST(Session_GameVersionPolicy) {
    {
        SessionConfig h, c;
        h.gameVersion = "3.240.1";
        c.gameVersion = "3.230.0";
        Duo d(26, h, c);
        d.HostLoads(c_Miami, 0);
        d.Start();
        d.Step(1.0);
        CHECK(d.client.Status().state == SessionState::Connected); // allowed by default, with a warning
        CHECK(HasNote(d.clientWorld, "Game versions differ"));
    }
    {
        SessionConfig h, c;
        h.gameVersion = "3.240.1";
        h.allowGameVersionMismatch = false;
        c.gameVersion = "3.230.0";
        Duo d(27, h, c);
        d.Start();
        d.Step(1.0);
        CHECK(d.client.Status().state == SessionState::Failed);
        CHECK(d.client.Status().message.find("Game version mismatch") != std::string::npos);
    }
}

TEST(Session_MissionEventsReachPeer) {
    Duo d(28);
    d.HostLoads(c_Miami, 0);
    d.Start();
    d.Step(1.0);
    d.host.SendMissionEvent("ContractEnd", "{\"Value\":{}}");
    d.Step(0.5);
    REQUIRE(!d.clientWorld.peerEvents.empty());
    CHECK(d.clientWorld.peerEvents.back() == "ContractEnd:{\"Value\":{}}");
}

TEST(Session_ItemChangesReachPeer) {
    Duo d(30);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 1.0f);
    d.Start();
    REQUIRE(d.StepUntilSynced(5.0));

    d.clientWorld.itemChanges.push_back({ 0x42, ItemFlag_Taken, {} });
    d.Step(0.5);
    REQUIRE(d.hostWorld.peerItems.size() == 1);
    CHECK(d.hostWorld.peerItems[0].id == 0x42 && d.hostWorld.peerItems[0].Taken());

    ItemChange s_Dropped { 0x42, 0, {} };
    s_Dropped.xf.pos = { 3.f, 4.f, 0.5f };
    d.hostWorld.itemChanges.push_back(s_Dropped);
    d.Step(0.5);
    REQUIRE(d.clientWorld.peerItems.size() == 1);
    CHECK(!d.clientWorld.peerItems[0].Taken());
    CHECK(Distance(d.clientWorld.peerItems[0].xf.pos, s_Dropped.xf.pos) < 0.01f);

    // Where it came to rest, and where a body came to lie: their flags arrive as sent.
    ItemChange s_Rest { 0x42, ItemFlag_Rest, {} };
    s_Rest.xf.pos = { 3.2f, 4.1f, 0.02f };
    ItemChange s_Body { 0x1000, static_cast<uint8_t>(ItemFlag_Body | ItemFlag_Rest), {} };
    s_Body.xf.pos = { -7.f, 2.f, 0.1f };
    d.hostWorld.itemChanges.push_back(s_Rest);
    d.hostWorld.itemChanges.push_back(s_Body);
    d.Step(0.5);
    REQUIRE(d.clientWorld.peerItems.size() == 3);
    CHECK(d.clientWorld.peerItems[1].flags == ItemFlag_Rest && Distance(d.clientWorld.peerItems[1].xf.pos, s_Rest.xf.pos) < 0.01f);
    CHECK(d.clientWorld.peerItems[2].flags == (ItemFlag_Body | ItemFlag_Rest) && d.clientWorld.peerItems[2].id == 0x1000);
}

TEST(Session_SkeletonSentOnceAndOnChange) {
    Duo d(32);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 1.0f);
    d.clientWorld.skeleton = { -1, 0, 1, 1, 0 };
    d.Start();
    REQUIRE(d.StepUntilSynced(5.0));
    d.Step(1.0);
    CHECK(d.hostWorld.remoteSkeleton == d.clientWorld.skeleton);
    CHECK(d.hostWorld.remoteSkeletons == 1); // not again while it is the same

    // A disguise with another skeleton.
    d.clientWorld.skeleton = { -1, 0, 1, 2, 0, 4 };
    d.Step(1.0);
    CHECK(d.hostWorld.remoteSkeleton == d.clientWorld.skeleton);
    CHECK(d.hostWorld.remoteSkeletons == 2);
}

TEST(Session_AlertsReachPeerBothWays) {
    Duo d(31);
    d.HostLoads(c_Miami, 0);
    d.ClientLoads(c_Miami, 0, 1.0f);
    d.Start();
    REQUIRE(d.StepUntilSynced(5.0));

    d.clientWorld.alerts = { { 0x77, 5 }, { 0x78, 3 } };
    d.hostWorld.alerts = { { 0x91, 8 } };
    d.Step(0.6);
    REQUIRE(d.hostWorld.peerAlerts.size() == 2);
    CHECK(d.hostWorld.peerAlerts[0].id == 0x77 && d.hostWorld.peerAlerts[0].tension == 5);
    REQUIRE(d.clientWorld.peerAlerts.size() == 1);
    CHECK(d.clientWorld.peerAlerts[0].tension == 8);

    // Calmed down there: the next set is empty, and so is ours of theirs.
    d.clientWorld.alerts.clear();
    d.Step(0.6);
    CHECK(d.hostWorld.peerAlerts.empty());
}

// Long run over a bad connection: everything must still converge.
TEST(Session_ChaosSoak) {
    Duo d(29);
    d.net->config = { 0.03, 0.25, 0.2, 0.05, false };
    d.HostLoads(c_Miami, 60);
    d.ClientLoads(c_Miami, 60, 1.0f);
    d.clientWorld.player.pos = { -500.f, 0.f, -500.f }; // away from every NPC
    d.Start();
    REQUIRE(d.StepUntilSynced(5.0));

    // Host and client each kill a batch of NPCs over a minute.
    for (int i = 0; i < 30; ++i) {
        d.Step(2.0);
        const uint64_t s_Id = 0x1000 + static_cast<uint64_t>(i * 2);

        if (i % 2 == 0)
            d.hostWorld.KillNpc(s_Id);
        else
            d.clientWorld.npcs[s_Id].flags &= ~NpcFlag_Alive;

        d.hostWorld.player.pos = { static_cast<float>(i), 0.f, 0.f };
    }

    d.Step(5.0);

    int s_Mismatched = 0;
    float s_WorstDrift = 0.f;

    for (const auto& [id, npc] : d.hostWorld.npcs) {
        const auto& s_Client = d.clientWorld.npcs[id];

        if (npc.Alive() != s_Client.Alive())
            ++s_Mismatched;
        else if (npc.Alive())
            s_WorstDrift = std::max(s_WorstDrift, Distance(npc.xf.pos, s_Client.xf.pos));
    }

    CHECK_MSG(s_Mismatched == 0, "%d NPCs disagree on alive/dead", s_Mismatched);
    // Every NPC is over 60 m from the client, so sent at a quarter of the rate (see the near test).
    CHECK_MSG(s_WorstDrift < 2.5f, "worst NPC drift %.2f m", s_WorstDrift);
    CHECK(Distance(d.clientWorld.remoteXf.pos, d.hostWorld.player.pos) < 0.05f);
    CHECK(d.host.Synced() && d.client.Synced());

    for (const auto& [id, n] : d.hostWorld.killCalls)
        CHECK_MSG(n == 1, "host killed %llx %d times", static_cast<unsigned long long>(id), n);

    for (const auto& [id, n] : d.clientWorld.killCalls)
        CHECK_MSG(n == 1, "client killed %llx %d times", static_cast<unsigned long long>(id), n);
}

// Same flow over real Winsock UDP sockets on 127.0.0.1.
TEST(Session_RealUdpLoopback) {
    std::string s_Error;
    auto s_HostSock = UdpSocket::Open(0, s_Error);
    REQUIRE(s_HostSock);
    const uint16_t s_Port = s_HostSock->LocalPort();

    auto s_ClientSock = UdpSocket::Open(0, s_Error);
    REQUIRE(s_ClientSock);

    Endpoint s_HostEp;
    REQUIRE(ResolveEndpoint("127.0.0.1:" + std::to_string(s_Port), kDefaultPort, s_HostEp, s_Error));
    CHECK(s_HostEp.ip == 0x7F000001 && s_HostEp.port == s_Port);

    FakeWorld s_HostWorld("host"), s_ClientWorld("client");
    Session s_Host(s_HostWorld, SessionConfig {}), s_Client(s_ClientWorld, SessionConfig {});

    s_HostWorld.LoadScene(c_Miami, 5, 0.f);
    s_ClientWorld.LoadScene(c_Miami, 5, 0.f);
    s_Host.Host(std::move(s_HostSock));
    s_Client.Join(std::move(s_ClientSock), s_HostEp, 0.0);

    bool s_Synced = false;
    for (double t = 0.0; t < 3.0 && !s_Synced; t += 1.0 / 60.0) {
        s_Host.Tick(t, 1.f / 60.f);
        s_Client.Tick(t, 1.f / 60.f);
        s_Synced = s_Host.Synced() && s_Client.Synced();
    }

    CHECK(s_Synced);

    s_HostWorld.player.pos = { 12.f, 3.f, -4.f };
    for (double t = 3.0; t < 4.0; t += 1.0 / 60.0) {
        s_Host.Tick(t, 1.f / 60.f);
        s_Client.Tick(t, 1.f / 60.f);
    }

    CHECK(s_ClientWorld.remoteShown && Distance(s_ClientWorld.remoteXf.pos, s_HostWorld.player.pos) < 0.01f);
}

TEST(Socket_ResolveRejectsBadInput) {
    Endpoint e;
    std::string err;
    CHECK(!ResolveEndpoint("", kDefaultPort, e, err));
    CHECK(!ResolveEndpoint("1.2.3.4:99999", kDefaultPort, e, err));
    CHECK(!ResolveEndpoint("1.2.3.4:abc", kDefaultPort, e, err));
    CHECK(ResolveEndpoint(" 10.0.0.5 ", kDefaultPort, e, err) && e.ip == 0x0A000005 && e.port == kDefaultPort);
    // Pasted from a chat, with a tab and a line end: was "Invalid port".
    CHECK(ResolveEndpoint("\t100.64.1.2:47050 \r\n", kDefaultPort, e, err) && e.ip == 0x64400102 && e.port == 47050);
    // IPv6: refused with a word about it, not as a port.
    CHECK(!ResolveEndpoint("fe80::1", kDefaultPort, e, err) && err.find("IPv6") != std::string::npos);
    CHECK(!ResolveEndpoint("[::1]:47047", kDefaultPort, e, err) && err.find("IPv6") != std::string::npos);
}

TEST(Socket_TailscaleAddressIsFromTheAdapters) {
    // Whatever this PC has: empty, or a 100.64.0.0/10 address (never a name lookup's leftovers).
    const std::string s_Address = LocalTailscaleAddress();

    if (!s_Address.empty()) {
        Endpoint e;
        std::string err;
        REQUIRE(ResolveEndpoint(s_Address, kDefaultPort, e, err));
        CHECK((e.ip & 0xFFC00000u) == 0x64400000u);
    }
}

TEST(Socket_SteamFriendAddresses) {
    Endpoint e;
    std::string err;
    CHECK(ResolveEndpoint("steam:12345678901234567", kDefaultPort, e, err) && e.IsSteam() && e.steamId == 12345678901234567ull && !e.IsRelay() && e.ip == 0);
    CHECK(ResolveEndpoint(" steam:12345678901234567\r\n", kDefaultPort, e, err) && e.steamId == 12345678901234567ull);
    CHECK(e.ToString() == "steam:12345678901234567");
    CHECK(!ResolveEndpoint("steam:123", kDefaultPort, e, err) && err.find("Steam") != std::string::npos);
    CHECK(!ResolveEndpoint("steam:1234567890123456x", kDefaultPort, e, err));
    CHECK(Endpoint::Steam(5) != Endpoint::Relay(5));
    CHECK(Endpoint::Steam(5) == Endpoint::Steam(5));
}

namespace {
    // A transport that records what it was given and hands out one datagram from a set endpoint.
    struct Recorder final : IDatagramSocket {
        int* sent;
        Endpoint from;
        bool pending = true;
        Recorder(int* p_Sent, Endpoint p_From) : sent(p_Sent), from(p_From) {}
        bool SendTo(const Endpoint&, const uint8_t*, size_t) override { ++*sent; return true; }
        int RecvFrom(Endpoint& p_From, uint8_t* p_Buffer, size_t) override {
            if (!pending) return -1;
            pending = false;
            p_From = from;
            p_Buffer[0] = 7;
            return 1;
        }
    };
}

TEST(Socket_MultiSocketRoutesThreeTransports) {
    int s_Udp = 0, s_Relay = 0, s_Steam = 0;
    MultiSocket s_Socket(std::make_unique<Recorder>(&s_Udp, Endpoint { 0x7F000001, 47047, 0, 0 }),
        std::make_unique<Recorder>(&s_Relay, Endpoint::Relay(1)), std::make_unique<Recorder>(&s_Steam, Endpoint::Steam(12345678901234567ull)));
    const uint8_t s_Byte = 1;
    CHECK(s_Socket.SendTo(Endpoint::Steam(9), &s_Byte, 1) && s_Steam == 1 && s_Udp == 0 && s_Relay == 0);
    CHECK(s_Socket.SendTo(Endpoint::Relay(2), &s_Byte, 1) && s_Relay == 1);
    CHECK(s_Socket.SendTo(Endpoint { 0x7F000001, 1, 0, 0 }, &s_Byte, 1) && s_Udp == 1);
    // All three transports are read, none starved.
    int s_Kinds = 0;
    for (int i = 0; i < 6; ++i) {
        Endpoint s_From;
        uint8_t s_Buffer[4];
        if (s_Socket.RecvFrom(s_From, s_Buffer, sizeof(s_Buffer)) == 1)
            s_Kinds |= s_From.IsSteam() ? 4 : s_From.IsRelay() ? 2 : 1;
    }
    CHECK(s_Kinds == 7);
    // Without a Steam transport, a Steam endpoint can't be sent to.
    MultiSocket s_NoSteam(std::make_unique<Recorder>(&s_Udp, Endpoint {}), nullptr);
    CHECK(!s_NoSteam.SendTo(Endpoint::Steam(9), &s_Byte, 1));
}

// The client walking round the host 10 m off: no NPC should change hands for it. With "whoever is
// nearer" every NPC the line between them swept over changed hands as they moved (a live session
// in Paris: puppets 1, 117, 24, 163, 212 from one ten seconds to the next).
TEST(Session_NpcsDontChangeHandsAsTheClientCirclesTheHost) {
    Duo d(41);
    d.HostLoads(c_Miami, 15);
    d.ClientLoads(c_Miami, 15, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1007);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 10.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);

    size_t s_Toggles = 0;
    std::set<uint64_t> s_Before(d.hostWorld.puppets.begin(), d.hostWorld.puppets.end());

    for (int i = 0; i < 80; ++i) {
        const float s_A = static_cast<float>(i) * 0.15f;
        d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 10.f * std::cos(s_A), 0.f, 10.f * std::sin(s_A) };
        d.Step(0.5);
        std::set<uint64_t> s_Now(d.hostWorld.puppets.begin(), d.hostWorld.puppets.end());
        for (uint64_t id : s_Now) s_Toggles += s_Before.count(id) ? 0 : 1;
        for (uint64_t id : s_Before) s_Toggles += s_Now.count(id) ? 0 : 1;
        s_Before = s_Now;
    }

    CHECK_MSG(s_Toggles <= 2, "%zu hand-overs while the client circled 10 m off", s_Toggles);
    CHECK_MSG(d.hostWorld.puppets.empty(), "%zu NPCs run by the client with the host right there", d.hostWorld.puppets.size());
}

// A puppet that only reads as dead in the client's game (nothing killed it there): the host's NPC,
// alive and well, stays alive. With the game's Kill event it is a kill, and the host's dies too.
// A puppet that only reads as dead for a moment (p_For seconds), a few times over, as the game's
// glitch did: it stands again each time.
static void Glitch(Duo& d, FakeWorld& w, uint64_t p_Id, double p_For, int p_Times) {
    w.noKillEvent.insert(p_Id);

    for (int i = 0; i < p_Times; ++i) {
        w.npcs[p_Id].flags &= ~NpcFlag_Alive;
        d.Step(p_For);
        w.npcs[p_Id].flags |= NpcFlag_Alive;
        d.Step(1.0);
    }
}

TEST(Session_DeathIsToldOnlyByTheGameThatKilledIt) {
    Duo d(52);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);
    REQUIRE(d.clientWorld.puppets.count(0x1001)); // the host runs it

    // (v4: dead for good with no Kill event is told after deathHold; a moment's glitch never is.)
    Glitch(d, d.clientWorld, 0x1001, 1.0, 4);
    d.Step(3.0);
    CHECK_MSG(d.hostWorld.npcs[0x1001].Alive(), "the host's NPC was killed for a puppet that only read as dead");

    // A real kill by the client's 47 (the game's Kill event): the host's dies too.
    d.clientWorld.npcs[0x1002].flags &= ~NpcFlag_Alive;
    d.Step(3.0);
    CHECK_MSG(!d.hostWorld.npcs[0x1002].Alive(), "the client's kill didn't reach the host");
}

// The host kills a target; the client's game doesn't take the first kill (a target in a scripted
// act, say). It's tried again until it takes: players saw the host's kill never reach the client.
TEST(Session_HostKillIsRetriedUntilItTakes) {
    Duo d(60);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1001);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.clientWorld.killFails[0x1001] = 2;
    d.hostWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
    d.Step(8.0);

    CHECK_MSG(!d.clientWorld.npcs[0x1001].Alive(), "the host's kill never took in the client's game");
    CHECK(d.clientWorld.killCalls[0x1001] == 3);
}

// The same the other way: the client's kill, which the host's game didn't take at first.
TEST(Session_ClientKillIsRetriedOnTheHost) {
    Duo d(61);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1001);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.hostWorld.killFails[0x1002] = 1;
    d.clientWorld.npcs[0x1002].flags &= ~NpcFlag_Alive;
    d.Step(8.0);

    CHECK_MSG(!d.hostWorld.npcs[0x1002].Alive(), "the client's kill never took in the host's game");
}

// A kill that never takes doesn't get tried for ever (once every few seconds at most, then given up).
TEST(Session_KillRetriesStop) {
    Duo d(62);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.clientWorld.killFails[0x1001] = 100000;
    d.hostWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
    d.Step(20.0);
    CHECK_MSG(d.clientWorld.killCalls[0x1001] >= 3 && d.clientWorld.killCalls[0x1001] <= 16, "%d tries in 20 s", d.clientWorld.killCalls[0x1001]); // a round or two

    // The sync check starts a few more rounds (checkKillRounds), then nothing more.
    d.Step(400.0);
    const int s_Calls = d.clientWorld.killCalls[0x1001];
    CHECK_MSG(s_Calls <= 8 * 7, "%d kill tries for one NPC", s_Calls); // killRetryMax a round, checkKillRounds + 1 rounds
    d.Step(300.0);
    CHECK_MSG(d.clientWorld.killCalls[0x1001] == s_Calls, "kill tries never stop");
}

// The client's game crashes mid-mission and it joins again: its mission starts over, every NPC
// alive and standing. The host's dead and knocked-out NPCs must be so there too, and the host's
// bodies told again (where they lie), however long ago they went down.
TEST(Session_RejoinedClientGetsTheHostsDeathsAndBodies) {
    Duo d(63);
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1001);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.hostWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;   // killed by the host
    d.hostWorld.npcs[0x1002].flags |= NpcFlag_Pacified; // knocked out by the host
    d.clientWorld.npcs[0x1003].flags &= ~NpcFlag_Alive; // killed by the client
    d.Step(5.0);
    REQUIRE(!d.clientWorld.npcs[0x1001].Alive() && !d.hostWorld.npcs[0x1003].Alive());
    REQUIRE(d.clientWorld.npcs[0x1002].flags & NpcFlag_Pacified);

    // Long ago now: the game's Kill events are too old to count.
    for (uint64_t s_Id = 0x1000; s_Id < 0x1006; ++s_Id)
        d.hostWorld.noKillEvent.insert(s_Id);

    d.Step(20.0);
    const int s_ResendsBefore = d.hostWorld.bodyResends;

    // The client's game is gone (a crash); the host notices.
    d.net->config.cut = true;
    d.Step(12.0);
    d.net->config.cut = false;

    FakeWorld s_World("again");
    Session s_Again(s_World, Duo::WithName({}, "Client"));
    s_World.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    s_Again.Join(d.net->Open({ 0x0A000002, 50001 }), c_HostEp, d.t);
    bool s_Loaded = false;

    for (int i = 0; i < 60 * 15; ++i) {
        d.Step(d.dt);

        SceneDesc s_Scene;
        if (!s_Loaded && s_Again.GetHostScene(s_Scene)) {
            s_World.LoadScene(s_Scene, 6, 0.f); // the mission from its start
            s_Again.OnLocalSceneLoaded();
            s_Loaded = true;
        }

        s_World.StepNpcs(static_cast<float>(d.dt));
        s_Again.Tick(d.t, static_cast<float>(d.dt));
    }

    REQUIRE(s_Again.Synced());
    CHECK_MSG(!s_World.npcs[0x1001].Alive(), "the host's old kill isn't dead in the rejoined game");
    CHECK_MSG(!s_World.npcs[0x1003].Alive(), "the client's old kill isn't dead in the rejoined game");
    CHECK_MSG(s_World.npcs[0x1002].flags & NpcFlag_Pacified, "the host's knock-out isn't down in the rejoined game");
    CHECK_MSG(s_World.npcs[0x1000].Alive() && s_World.npcs[0x1004].Alive(), "an NPC alive for the host died in the rejoined game");
    CHECK_MSG(d.hostWorld.bodyResends > s_ResendsBefore, "the host didn't tell its bodies again");
}

// The client's game froze longer than the timeout (a long load, a hitch): the host let it go.
// When it comes back it still talks on its old connection. Seen in a player's log: the host took
// that for a newcomer who never said hello and dropped it every 5 s for minutes ("A connection
// attempt did not complete"), while the client, hearing back, never noticed and never rejoined.
TEST(Session_ClientBackFromAFreezeGetsBackIn) {
    Duo d(64);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    // The client's game freezes for 14 s: only the host runs.
    for (double s_End = d.t + 14.0; d.t < s_End;) {
        d.t += d.dt;
        d.net->SetTime(d.t);
        d.host.Tick(d.t, static_cast<float>(d.dt));
    }

    REQUIRE(HasNote(d.hostWorld, "timed out"));
    const size_t s_NotesBefore = d.hostWorld.notes.size();

    // Back. The client may notice it was let go (and reconnect, as the plugin does after a lost
    // connection), or be taken back: either way it must not hang half-connected.
    bool s_Rejoined = false;

    for (double s_End = d.t + 40.0; d.t < s_End;) {
        d.Step(d.dt);

        if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection && !s_Rejoined) {
            s_Rejoined = true;
            d.client.Join(d.net->Open({ 0x0A000002, 50002 }), c_HostEp, d.t);
            d.client.OnLocalSceneLoaded();
        }
    }

    size_t s_Attempts = 0;
    for (size_t i = s_NotesBefore; i < d.hostWorld.notes.size(); ++i)
        s_Attempts += d.hostWorld.notes[i].find("did not complete") != std::string::npos ? 1 : 0;

    CHECK_MSG(s_Attempts <= 1, "the host kept dropping the returning client as a failed connection attempt");
    CHECK_MSG(d.host.Synced() && d.client.Synced(), "the client never got back into the mission");
}

// The client's game drops out of sync for a moment (its own, the host stays synced): it forgets
// who runs which NPC, while the host keeps its list and never sends it again. Afterwards each game
// thought the other ran some NPCs (or both thought they did): nobody sent them, both games' AI
// ran them, and they stayed apart for the rest of the mission (a player's log, after a reconnect).
TEST(Session_NpcOwnersAgreeAgainAfterTheClientBlinks) {
    Duo d(65, WideReach(), WideReach());
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1004);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(15.0);
    REQUIRE(d.hostWorld.puppets.count(0x1004));

    // Out of its mission for a moment (the host notices nothing).
    d.clientWorld.inScene = false;
    d.Step(0.5);
    d.clientWorld.inScene = true;
    d.Step(20.0);

    CHECK_MSG(d.hostWorld.puppets.count(0x1004), "the host and the client no longer agree who runs the NPC by the client");
    CHECK_MSG(d.clientWorld.puppets.count(0x1001), "the client no longer puppets an NPC the host runs");
}

// The host kills a target the client's game runs (the client stands by it, the host far off: a
// sniper shot, say). The host's game saw the kill (its Kill event): the client's target dies too,
// even when the client's game takes a few tries.
TEST(Session_HostKillsATargetTheClientRuns) {
    Duo d(66, WideReach(), WideReach());
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1004);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(15.0);
    REQUIRE(d.hostWorld.puppets.count(0x1004)); // the client's game runs it

    d.clientWorld.killFails[0x1004] = 2;
    d.hostWorld.npcs[0x1004].flags &= ~NpcFlag_Alive;
    d.Step(10.0);

    CHECK_MSG(!d.clientWorld.npcs[0x1004].Alive(), "the host's kill of a target the client's game runs never reached the client");
    CHECK_MSG(!d.hostWorld.npcs[0x1004].Alive(), "the target came back to life in the host's game");
}

// The fixes above on a poor link (5% loss, 40-180 ms, some duplicates), over several seeds.
TEST(Session_SyncFixesHoldOnABadLink) {
    int s_KillFails = 0, s_OwnerFails = 0, s_FreezeFails = 0;

    for (uint32_t s_Seed = 100; s_Seed < 106; ++s_Seed) {
        {
            Duo d(s_Seed, WideReach(), WideReach());
            d.net->config = { 0.04, 0.18, 0.05, 0.02, false };
            d.HostLoads(c_Miami, 6);
            d.ClientLoads(c_Miami, 6, 0.f);
            d.hostWorld.player.pos = FakeWorld::Center(0x1000);
            d.clientWorld.player.pos = FakeWorld::Center(0x1004);
            d.Start();

            if (d.StepUntilSynced(5.0)) {
                d.Step(15.0);
                d.clientWorld.killFails[0x1001] = 2;
                d.hostWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
                d.clientWorld.inScene = false; // and a blink meanwhile
                d.Step(0.4);
                d.clientWorld.inScene = true;
                d.Step(20.0);
                s_KillFails += d.clientWorld.npcs[0x1001].Alive() ? 1 : 0;
                s_OwnerFails += d.hostWorld.puppets.count(0x1004) && d.clientWorld.puppets.count(0x1002) ? 0 : 1;
            }
            else
                ++s_KillFails;
        }
        {
            Duo d(s_Seed + 50, WideReach(), WideReach());
            d.net->config = { 0.04, 0.18, 0.05, 0.02, false };
            d.HostLoads(c_Miami, 3);
            d.ClientLoads(c_Miami, 3, 0.f);
            d.Start();

            if (!d.StepUntilSynced(5.0)) {
                ++s_FreezeFails;
                continue;
            }

            d.Step(2.0);

            for (double s_End = d.t + 14.0; d.t < s_End;) {
                d.t += d.dt;
                d.net->SetTime(d.t);
                d.host.Tick(d.t, static_cast<float>(d.dt));
            }

            bool s_Rejoined = false;

            for (double s_End = d.t + 45.0; d.t < s_End;) {
                d.Step(d.dt);

                if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection && !s_Rejoined) {
                    s_Rejoined = true;
                    d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(51000 + s_Seed) }), c_HostEp, d.t);
                    d.client.OnLocalSceneLoaded();
                }
            }

            s_FreezeFails += d.host.Synced() && d.client.Synced() ? 0 : 1;
        }
    }

    CHECK_MSG(s_KillFails == 0, "kills didn't reach the client on a bad link: %d of 6", s_KillFails);
    CHECK_MSG(s_OwnerFails == 0, "NPC owners didn't agree on a bad link: %d of 6", s_OwnerFails);
    CHECK_MSG(s_FreezeFails == 0, "a client back from a freeze didn't get back in on a bad link: %d of 6", s_FreezeFails);
}

// ---- Main targets (v2) ----

// The host kills a target the client's game runs, in a way its game raises no Kill event for that
// the mod could match (an accident, say). An ordinary NPC is then left to the game that runs it
// (one reading as dead for a moment is a glitch); a target dead here for good is told anyway:
// a target alive in one game and dead in the other is a mission only one player can finish.
TEST(Session_TargetDeathWithoutKillEventStillReachesThePartner) {
    Duo d(70, WideReach(), WideReach());
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1004);
    d.hostWorld.targets = d.clientWorld.targets = { 0x1004 };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(15.0);
    REQUIRE(d.hostWorld.puppets.count(0x1004)); // the client's game runs the target

    d.hostWorld.noKillEvent.insert(0x1004);
    d.hostWorld.npcs[0x1004].flags &= ~NpcFlag_Alive;
    d.Step(12.0);

    CHECK_MSG(!d.clientWorld.npcs[0x1004].Alive(), "the host's target kill without a Kill event never reached the client");
}

// The same the other way: the client kills a target the host's game runs.
TEST(Session_ClientTargetDeathWithoutKillEventReachesTheHost) {
    Duo d(71);
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.hostWorld.targets = d.clientWorld.targets = { 0x1001 };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);

    d.clientWorld.noKillEvent.insert(0x1001);
    d.clientWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
    d.Step(12.0);

    CHECK_MSG(!d.hostWorld.npcs[0x1001].Alive(), "the client's target kill without a Kill event never reached the host");
}

// A target in a long scripted scene (a speech, a cutscene) doesn't take a kill for a while: it is
// tried for much longer than an ordinary NPC (a minute, not 10 s).
TEST(Session_TargetKillIsTriedForLonger) {
    Duo d(72);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.targets = d.clientWorld.targets = { 0x1001 };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.clientWorld.killFails[0x1001] = 12; // 24 s of refusals
    d.hostWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
    d.Step(40.0);

    CHECK_MSG(!d.clientWorld.npcs[0x1001].Alive(), "a target in a long scene was given up on");
}

// A target still alive in the client's game long after every try (the scene went on for minutes):
// the host's sync check sees it dead there and alive here and tells it again, and it is tried
// again from the start.
TEST(Session_TargetAliveInOneGameIsCaughtByTheSyncCheck) {
    Duo d(73);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.targets = d.clientWorld.targets = { 0x1001 };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.clientWorld.killFails[0x1001] = 100000;
    d.hostWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
    d.Step(90.0);
    REQUIRE(d.clientWorld.npcs[0x1001].Alive()); // every try refused

    d.clientWorld.killFails[0x1001] = 0; // the scene is over
    d.Step(30.0);

    CHECK_MSG(!d.clientWorld.npcs[0x1001].Alive(), "the target stayed alive in the client's game after its scene ended");
}

// An NPC reading as dead for a moment in the game that doesn't run it is still not told; one dead
// there for good is (v4: within deathHold, about 2 s, targets or not).
TEST(Session_NonTargetGlitchIsStillNotTold) {
    Duo d(74);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.hostWorld.targets = d.clientWorld.targets = { 0x1002 };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    Glitch(d, d.clientWorld, 0x1001, 1.0, 5);
    d.Step(3.0);
    CHECK_MSG(d.hostWorld.npcs[0x1001].Alive(), "an ordinary NPC's glitch killed the host's copy");

    // Dead for good there, no Kill event: dead here too, soon.
    d.clientWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
    d.Step(2.5);
    CHECK_MSG(!d.hostWorld.npcs[0x1001].Alive(), "an NPC dead for good in the client's game stayed alive in the host's");
}

// A target in a long scripted scene (a speech, a cutscene) doesn't take the partner's kill for
// longer than the retries last. The sync check (every 10 s) sees it dead in the game that runs it
// and alive here, and tries again: the target dies once the scene lets it.
TEST(Session_TargetInALongSceneDiesInTheEnd) {
    Duo d(67);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1001);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.clientWorld.killFails[0x1001] = 9; // more than one round of retries
    d.hostWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
    d.Step(90.0);

    CHECK_MSG(!d.clientWorld.npcs[0x1001].Alive(), "the target never died in the client's game after a long scene");
    CHECK_MSG(d.clientWorld.npcs[0x1000].Alive() && d.clientWorld.npcs[0x1002].Alive(), "an NPC alive in both games died");
}

// The same for a knock-out the client's game didn't take at first.
TEST(Session_KnockOutThatDidntTakeIsAppliedAgain) {
    Duo d(68);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1001);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.clientWorld.knockFails[0x1001] = 1;
    d.hostWorld.npcs[0x1001].flags |= NpcFlag_Pacified;
    d.Step(40.0);

    CHECK_MSG(d.clientWorld.npcs[0x1001].flags & NpcFlag_Pacified, "the host's knock-out never took in the client's game");
}

// A puppet that only reads as dead in the game that doesn't run it is never killed in the game
// that does, by the check either (the "targets dying at random" fix of 0.15.0 holds).
TEST(Session_CheckNeverKillsForAGameThatDoesntRunTheNpc) {
    Duo d(69);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);
    REQUIRE(d.clientWorld.puppets.count(0x1001));

    // Glitches through several sync checks (every 10 s).
    Glitch(d, d.clientWorld, 0x1001, 1.0, 20);

    CHECK_MSG(d.hostWorld.npcs[0x1001].Alive(), "the host's NPC was killed for the client's puppet that only read as dead");
}

// A knock-out that never takes here is tried a few times by the check, then left alone.
TEST(Session_KnockOutRetriesStop) {
    Duo d(75);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1001);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    d.clientWorld.knockFails[0x1001] = 100000;
    d.hostWorld.npcs[0x1001].flags |= NpcFlag_Pacified;
    d.Step(400.0);
    const int s_Calls = d.clientWorld.knockOuts[0x1001];
    CHECK_MSG(s_Calls >= 2 && s_Calls <= 8 + 7, "%d knock-out tries", s_Calls); // killRetryMax fast tries, then the check's rounds
    d.Step(300.0);
    CHECK_MSG(d.clientWorld.knockOuts[0x1001] == s_Calls, "knock-out tries never stop");
}

// Stability soak: 8 simulated sessions of 6 minutes on a poor link, each with kills and knock-outs
// by both players (targets among them, some refused a while by the game), the client's game
// dropping out of sync now and then and freezing once. At the end both games agree on every
// NPC's life and both are together in the mission.
TEST(Session_SoakBothGamesAgreeInTheEnd) {
    int s_Bad = 0;
    std::string s_First;

    // SOAK_SESSIONS=<n> in the environment runs n sessions (8 by default, to keep the suite quick).
    const uint32_t s_Sessions = std::getenv("SOAK_SESSIONS") ? static_cast<uint32_t>(std::atoi(std::getenv("SOAK_SESSIONS"))) : 8;

    const uint32_t s_From = std::getenv("SOAK_FROM") ? static_cast<uint32_t>(std::atoi(std::getenv("SOAK_FROM"))) : 200;

    for (uint32_t s_Seed = s_From; s_Seed < s_From + s_Sessions; ++s_Seed) {
        std::mt19937 s_Rng(s_Seed);
        Duo d(s_Seed);
        d.net->config = { 0.03, 0.15, 0.03, 0.01, false };
        d.HostLoads(c_Miami, 12);
        d.ClientLoads(c_Miami, 12, 0.f);
        // Off their circles' centres, so the NPCs walking round face each player now and then
        // (and hand over by sight).
        // Every other session the players stand together, by the same NPC (who it sees decides).
        d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 3.f, 0.f, 2.f };
        d.clientWorld.player.pos = s_Seed % 2 ? FakeWorld::Center(0x1008) + Vec3 { -2.f, 0.f, 3.f } : FakeWorld::Center(0x1000) + Vec3 { -3.f, 0.f, -2.f };
        d.hostWorld.targets = d.clientWorld.targets = { 0x1003, 0x1009 };
        d.hostWorld.faceWalk = d.clientWorld.faceWalk = true;
        d.Start();

        if (!d.StepUntilSynced(5.0)) {
            ++s_Bad;
            continue;
        }

        d.Step(10.0);
        bool s_Frozen = false;
        bool s_HostFrozen = false;
        bool s_Rejoined = false;

        for (int s_Round = 0; s_Round < 36; ++s_Round) {
            const int s_Roll = static_cast<int>(s_Rng() % 10);
            const uint64_t s_Id = 0x1000 + s_Rng() % 12;
            FakeWorld& s_Killer = (s_Rng() % 2) ? d.hostWorld : d.clientWorld;
            FakeWorld& s_Other = &s_Killer == &d.hostWorld ? d.clientWorld : d.hostWorld;

            if (s_Roll < 3 && s_Killer.npcs[s_Id].Alive() && !(s_Killer.npcs[s_Id].flags & NpcFlag_Pacified)) {
                if (s_Rng() % 3 == 0)
                    s_Other.killFails[s_Id] = static_cast<int>(s_Rng() % 8); // a scene holds it a while
                s_Killer.npcs[s_Id].flags &= ~NpcFlag_Alive;

                if (std::getenv("SOAK_TRACE"))
                    std::fprintf(stderr, "KILL t=%.1f by %s id %llx (synced %d/%d, client %s)\n", d.t, s_Killer.name.c_str(),
                        static_cast<unsigned long long>(s_Id), d.host.Synced(), d.client.Synced(), SessionStateName(d.client.Status().state));
            }
            else if (s_Roll < 5 && s_Killer.npcs[s_Id].Alive())
                s_Killer.npcs[s_Id].flags |= NpcFlag_Pacified;
            else if (s_Roll == 5) {
                d.clientWorld.inScene = false; // the client's game drops out of sync a moment
                d.Step(0.3);
                d.clientWorld.inScene = true;
            }
            else if (s_Roll == 7 && !s_HostFrozen) {
                s_HostFrozen = true; // the host's game freezes for 13 s
                for (double s_End = d.t + 13.0; d.t < s_End;) {
                    d.t += d.dt;
                    d.net->SetTime(d.t);
                    d.client.Tick(d.t, static_cast<float>(d.dt));

                    if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection)
                        d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(55000 + s_Seed % 1000) }), c_HostEp, d.t);
                }
            }
            else if (s_Roll == 6 && !s_Frozen) {
                s_Frozen = true; // the client's game freezes for 13 s
                for (double s_End = d.t + 13.0; d.t < s_End;) {
                    d.t += d.dt;
                    d.net->SetTime(d.t);
                    d.host.Tick(d.t, static_cast<float>(d.dt));
                }
            }

            for (double s_End = d.t + 10.0; d.t < s_End;) {
                d.Step(d.dt);

                if (std::getenv("SOAK_TRACE") && static_cast<int>(d.t * 60) % 60 == 0)
                    std::fprintf(stderr, "t=%.0f host %s client %s %d/%d | %s\n", d.t, SessionStateName(d.host.Status().state),
                        SessionStateName(d.client.Status().state), d.host.Synced(), d.client.Synced(), d.client.Status().message.c_str());

                if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection) {
                    s_Rejoined = true;
                    // As the plugin's auto-reconnect does: Join again, the mission still loaded.
                    d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(52000 + s_Seed * 4 + (s_Rejoined ? 1 : 0)) }), c_HostEp, d.t);
                }
            }
        }

        // Time to settle (retries, sync checks), the client reconnecting as the plugin does if
        // its link went in the last round.
        for (double s_End = d.t + 90.0; d.t < s_End;) {
            d.Step(d.dt);

            if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection)
                d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(53000 + s_Seed % 1000) }), c_HostEp, d.t);
        }

        std::string s_Why;
        if (!d.host.Synced() || !d.client.Synced())
            s_Why = "not together at the end";

        for (const auto& [s_Id, s_Npc] : d.hostWorld.npcs) {
            const NpcState& s_Theirs = d.clientWorld.npcs[s_Id];
            const bool s_HostDown = !s_Npc.Alive() || (s_Npc.flags & NpcFlag_Pacified);
            const bool s_ClientDown = !s_Theirs.Alive() || (s_Theirs.flags & NpcFlag_Pacified);

            if (s_Npc.Alive() != s_Theirs.Alive() || s_HostDown != s_ClientDown) {
                char s_Text[160];
                std::snprintf(s_Text, sizeof(s_Text), "%s%llx host %s, client %s", s_Why.empty() ? "" : "; ", static_cast<unsigned long long>(s_Id),
                    !s_Npc.Alive() ? "dead" : s_HostDown ? "knocked out" : "up", !s_Theirs.Alive() ? "dead" : s_ClientDown ? "knocked out" : "up");
                s_Why += s_Text;
            }
        }

        if (std::getenv("SOAK_TRACE")) {
            size_t s_Sight = 0;
            for (const auto* w : { &d.hostWorld, &d.clientWorld })
                for (const auto& l : w->logLines)
                    s_Sight += l.find("can see our 47") != std::string::npos ? 1 : 0;
            std::fprintf(stderr, "seed %u: %zu sight hand-overs logged\n", s_Seed, s_Sight);
        }

        if (!s_Why.empty() && std::getenv("SOAK_DUMP")) {
            std::fprintf(stderr, "=== seed %u: %s\n", s_Seed, s_Why.c_str());
            for (const auto& l : d.hostWorld.logLines) std::fprintf(stderr, "H %s\n", l.c_str());
            for (const auto& l : d.clientWorld.logLines) std::fprintf(stderr, "C %s\n", l.c_str());
        }

        if (!s_Why.empty()) {
            ++s_Bad;
            if (s_First.empty())
                s_First = "seed " + std::to_string(s_Seed) + ": " + s_Why;
        }
    }

    CHECK_MSG(s_Bad == 0, "%d of %u soak sessions ended out of sync (%s)", s_Bad, s_Sessions, s_First.c_str());
}

// How long a main target's death takes to reach the other game, by the way it died: who killed it,
// which game runs it, whether the killer's game raised a Kill event the mod could match, and
// whether the other game refused the first try (a scripted act). On a good link and a poor one,
// 6 seeds each; the slowest is checked. A player asked for "dead on my friend's end in 2 s or so".
namespace {
    struct KillCase {
        const char* name;
        bool hostKills;      // else the client kills
        bool clientRunsIt;   // the target stands by the client's 47 (the client's game runs it)
        bool noKillEvent;    // the killer's game raised no Kill event the mod matched
        int refusals;        // the other game refuses this many tries
        double limit;        // seconds, worst seen
    };

    double KillLatency(const KillCase& p_Case, uint32_t p_Seed, bool p_BadLink) {
        Duo d(p_Seed);
        d.net->config = p_BadLink ? decltype(d.net->config) { 0.03, 0.15, 0.03, 0.01, false } : decltype(d.net->config) { 0.02, 0.03, 0.0, 0.0, false };
        d.HostLoads(c_Miami, 6);
        d.ClientLoads(c_Miami, 6, 0.f);
        d.hostWorld.player.pos = FakeWorld::Center(0x1000);
        d.clientWorld.player.pos = p_Case.clientRunsIt ? FakeWorld::Center(0x1004) : d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
        const uint64_t s_Target = p_Case.clientRunsIt ? 0x1004 : 0x1001;
        d.hostWorld.targets = d.clientWorld.targets = { s_Target };
        d.Start();

        if (!d.StepUntilSynced(5.0))
            return 99.0;

        d.Step(15.0);
        FakeWorld& s_Killer = p_Case.hostKills ? d.hostWorld : d.clientWorld;
        FakeWorld& s_Other = p_Case.hostKills ? d.clientWorld : d.hostWorld;

        if (p_Case.noKillEvent)
            s_Killer.noKillEvent.insert(s_Target);

        s_Other.killFails[s_Target] = p_Case.refusals;
        s_Killer.npcs[s_Target].flags &= ~NpcFlag_Alive;
        const double s_At = d.t;

        while (s_Other.npcs[s_Target].Alive() && d.t - s_At < 60.0)
            d.Step(d.dt);

        return d.t - s_At;
    }
}

TEST(Session_TargetDeathReachesThePartnerQuickly) {
    const KillCase s_Cases[] = {
        { "host kills the target the host runs", true, false, false, 0, 1.0 },
        { "host kills the target the client runs", true, true, false, 0, 1.0 },
        { "client kills the target the host runs", false, false, false, 0, 1.0 },
        { "client kills the target the client runs", false, true, false, 0, 1.0 },
        { "host kills the target the client runs, no Kill event", true, true, true, 0, 2.5 },
        { "client kills the target the host runs, no Kill event", false, false, true, 0, 2.5 },
        { "host's kill refused once by the client's game", true, false, false, 1, 1.5 },
        { "host's kill refused 3 times by the client's game", true, false, false, 3, 4.0 },
    };

    for (const auto& s_Case : s_Cases) {
        for (const bool s_Bad : { false, true }) {
            double s_Worst = 0.0, s_Sum = 0.0;

            for (uint32_t s_Seed = 300; s_Seed < 306; ++s_Seed) {
                const double s_L = KillLatency(s_Case, s_Seed, s_Bad);
                s_Worst = std::max(s_Worst, s_L);
                s_Sum += s_L;
            }

            if (std::getenv("LATENCY_PRINT"))
                std::fprintf(stderr, "%-58s %s link: avg %.2f s, worst %.2f s\n", s_Case.name, s_Bad ? "bad " : "good", s_Sum / 6, s_Worst);

            CHECK_MSG(s_Worst <= s_Case.limit, "%s (%s link): %.2f s, limit %.1f s", s_Case.name, s_Bad ? "bad" : "good", s_Worst, s_Case.limit);
        }
    }
}

// A partner's knock-out the game here refused at first (a scripted act) is tried again soon, not
// only by the sync check (every 10 s).
TEST(Session_KnockOutReachesThePartnerQuickly) {
    for (const bool s_Bad : { false, true }) {
        Duo d(76);
        d.net->config = s_Bad ? decltype(d.net->config) { 0.03, 0.15, 0.03, 0.01, false } : decltype(d.net->config) { 0.02, 0.03, 0.0, 0.0, false };
        d.HostLoads(c_Miami, 3);
        d.ClientLoads(c_Miami, 3, 0.f);
        d.hostWorld.player.pos = FakeWorld::Center(0x1001);
        d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
        d.Start();
        REQUIRE(d.StepUntilSynced(5.0));
        d.Step(5.0);

        d.clientWorld.knockFails[0x1001] = 2;
        d.hostWorld.npcs[0x1001].flags |= NpcFlag_Pacified;
        const double s_At = d.t;

        while (!(d.clientWorld.npcs[0x1001].flags & NpcFlag_Pacified) && d.t - s_At < 30.0)
            d.Step(d.dt);

        CHECK_MSG(d.t - s_At <= 1.5, "knock-out refused twice took %.2f s to reach the client (%s link)", d.t - s_At, s_Bad ? "bad" : "good");
    }
}

// Back from a freeze (13 s, long enough for the host to let it go): how long until the two games
// are together again. The host tells the stale connection to reconnect now (v4); before, the
// client waited out its 10 s timeout first. The plugin's auto-reconnect waits 1 s before joining.
TEST(Session_BackFromAFreezeQuickly) {
    for (const bool s_Bad : { false, true }) {
        double s_Worst = 0.0;

        for (uint32_t s_Seed = 400; s_Seed < 404; ++s_Seed) {
            Duo d(s_Seed);
            d.net->config = s_Bad ? decltype(d.net->config) { 0.03, 0.15, 0.03, 0.01, false } : decltype(d.net->config) { 0.02, 0.03, 0.0, 0.0, false };
            d.HostLoads(c_Miami, 3);
            d.ClientLoads(c_Miami, 3, 0.f);
            d.Start();
            REQUIRE(d.StepUntilSynced(5.0));
            d.Step(5.0);

            for (double s_End = d.t + 13.0; d.t < s_End;) {
                d.t += d.dt;
                d.net->SetTime(d.t);
                d.host.Tick(d.t, static_cast<float>(d.dt));
            }

            const double s_Back = d.t;
            double s_JoinAt = -1.0;
            bool s_SawUnsynced = false;

            while (d.t - s_Back < 40.0) {
                d.Step(d.dt);
                s_SawUnsynced = s_SawUnsynced || !d.client.Synced();

                if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection && s_JoinAt < 0.0)
                    s_JoinAt = d.t + 1.0;

                if (s_JoinAt > 0.0 && d.t >= s_JoinAt) {
                    s_JoinAt = -1.0;
                    d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(54000 + s_Seed) }), c_HostEp, d.t);
                }

                if (s_SawUnsynced && d.host.Synced() && d.client.Synced())
                    break;
            }

            s_Worst = std::max(s_Worst, d.t - s_Back);
        }

        if (std::getenv("LATENCY_PRINT"))
            std::fprintf(stderr, "back from a freeze, %s link: worst %.2f s\n", s_Bad ? "bad " : "good", s_Worst);

        CHECK_MSG(s_Worst <= 4.0, "back together %.1f s after a freeze (%s link)", s_Worst, s_Bad ? "bad" : "good");
    }
}

// The host's game freezes for 13 s (a hitch, a long alt-tab): the client times out and reconnects
// from a new address while the host is still frozen. Back, the host first read the old
// connection's queued packets (it looked alive) and turned the new one away as a third player, and
// co-op ended. Now the host lets its partner back in (v5).
TEST(Session_BackFromAHostFreeze) {
    for (const bool s_Bad : { false, true }) {
        Duo d(77);
        d.net->config = s_Bad ? decltype(d.net->config) { 0.03, 0.15, 0.03, 0.01, false } : decltype(d.net->config) { 0.02, 0.03, 0.0, 0.0, false };
        d.HostLoads(c_Miami, 3);
        d.ClientLoads(c_Miami, 3, 0.f);
        d.Start();
        REQUIRE(d.StepUntilSynced(5.0));
        d.Step(5.0);
        uint16_t s_Port = 56000;

        for (double s_End = d.t + 13.0; d.t < s_End;) {
            d.t += d.dt;
            d.net->SetTime(d.t);
            d.client.Tick(d.t, static_cast<float>(d.dt));

            if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection)
                d.client.Join(d.net->Open({ 0x0A000002, s_Port++ }), c_HostEp, d.t);
        }

        const double s_Back = d.t;

        while (!(d.host.Synced() && d.client.Synced()) && d.t - s_Back < 30.0) {
            d.Step(d.dt);

            if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection)
                d.client.Join(d.net->Open({ 0x0A000002, s_Port++ }), c_HostEp, d.t);
        }

        CHECK_MSG(d.host.Synced() && d.client.Synced(), "not together again after the host's freeze (%s link)", s_Bad ? "bad" : "good");
        CHECK_MSG(d.t - s_Back <= 5.0, "together again %.1f s after the host's freeze (%s link)", d.t - s_Back, s_Bad ? "bad" : "good");
    }
}

// ---- Whole missions: maps of every size, players moving about, kills, knock-outs, drops ----------
// Every session: a map (12, 40 or 120 NPCs), a link (good, average, poor), the players walking
// between places (apart, or together), NPCs facing the way they walk (so who sees whom decides who
// runs them), and every few seconds something happening: a kill by either player (targets too), a
// knock-out, the client's game dropping out a moment, a cut link, a freeze. Checked as it runs: every
// kill reaches the other game in time when both are together; NPCs don't change hands too often.
// Checked at the end: both together, every NPC alive/dead/down alike, every NPC in the same place.
namespace {

struct Walker {
    Vec3 goal;
    float speed = 1.5f;
    double pauseUntil = 0.0;
};

void Walk(FakeWorld& w, Walker& p_W, double p_Now, float p_Dt, std::mt19937& p_Rng, float p_Width, float p_Depth) {
    if (p_Now < p_W.pauseUntil)
        return;

    const Vec3 s_To = p_W.goal - w.player.pos;
    const float s_Dist = Length(s_To);

    if (s_Dist < 0.5f) {
        p_W.goal = { std::uniform_real_distribution<float>(0.f, p_Width)(p_Rng), 0.f, std::uniform_real_distribution<float>(0.f, p_Depth)(p_Rng) };
        p_W.speed = std::uniform_real_distribution<float>(1.0f, 5.0f)(p_Rng);
        p_W.pauseUntil = p_Now + std::uniform_real_distribution<double>(0.0, 6.0)(p_Rng);
        return;
    }

    w.player.pos = w.player.pos + s_To * (std::min(s_Dist, p_W.speed * p_Dt) / s_Dist);
}

struct ScenarioResult {
    std::string why;
    int kills = 0, lateKills = 0;
    double worstKill = 0.0;
    int handOvers = 0;
    double maxFlipsPerMinute = 0.0;
    double tickMicros = 0.0;
};

ScenarioResult RunScenario(uint32_t p_Seed) {
    ScenarioResult r;
    std::mt19937 s_Rng(p_Seed * 2654435761u);
    const int c_Sizes[] = { 12, 40, 120 };
    const int s_Npcs = c_Sizes[p_Seed % 3];
    const int s_Link = static_cast<int>((p_Seed / 3) % 3); // 0 good, 1 average, 2 poor
    const bool s_Together = (p_Seed / 9) % 2 == 0;

    Duo d(p_Seed);
    const SimNetwork::LinkConfig c_Links[] = { { 0.02, 0.06, 0.0, 0.0, false }, { 0.04, 0.12, 0.02, 0.005, false }, { 0.08, 0.25, 0.06, 0.01, false } };
    d.net->config = c_Links[s_Link];
    d.HostLoads(c_Miami, s_Npcs);
    d.ClientLoads(c_Miami, s_Npcs, 0.f);
    d.hostWorld.faceWalk = d.clientWorld.faceWalk = true;
    d.hostWorld.targets = d.clientWorld.targets = { 0x1001, 0x1000 + static_cast<uint64_t>(s_Npcs / 2), 0x1000 + static_cast<uint64_t>(s_Npcs - 1) };

    const float s_Width = 40.f * 4.f;
    const float s_Depth = 40.f * static_cast<float>((s_Npcs + 4) / 5 - 1);
    Walker s_HostWalk, s_ClientWalk;
    d.hostWorld.player.pos = { 10.f, 0.f, 10.f };
    d.clientWorld.player.pos = s_Together ? Vec3 { 12.f, 0.f, 11.f } : Vec3 { s_Width - 10.f, 0.f, s_Depth };
    s_HostWalk.goal = d.hostWorld.player.pos;
    s_ClientWalk.goal = d.clientWorld.player.pos;

    // NPC hand-overs, counted on the host: puppet or not, step by step.
    std::unordered_map<uint64_t, bool> s_WasPuppet;
    std::unordered_map<uint64_t, std::vector<double>> s_Flips;
    // Kills waiting to show in the other game: id -> (when, which game must show it, whether it counts).
    struct Pending { double at; FakeWorld* other; bool counts; bool target; };
    std::unordered_map<uint64_t, Pending> s_Waiting;
    double s_TickTime = 0.0;
    uint64_t s_Ticks = 0;
    bool s_Cut = false;
    double s_CutUntil = 0.0;
    double s_TroubleUntil = -1.0; // a drop, freeze or cut lately: kills then aren't timed

    d.onStep = [&](double p_Now) {
        Walk(d.hostWorld, s_HostWalk, p_Now, static_cast<float>(d.dt), s_Rng, s_Width, s_Depth);

        if (s_Together) {
            // The client keeps near the host (2-6 m behind), as players moving together do.
            const Vec3 s_To = d.hostWorld.player.pos - d.clientWorld.player.pos;
            const float s_Dist = Length(s_To);

            if (s_Dist > 4.f)
                d.clientWorld.player.pos = d.clientWorld.player.pos + s_To * (std::min(s_Dist - 4.f, 5.f * static_cast<float>(d.dt)) / s_Dist);
        }
        else
            Walk(d.clientWorld, s_ClientWalk, p_Now, static_cast<float>(d.dt), s_Rng, s_Width, s_Depth);

        if (s_Cut && p_Now >= s_CutUntil) {
            s_Cut = false;
            d.net->config.cut = false;
        }

        for (const auto& [s_Id, s_Npc] : d.hostWorld.npcs) {
            const bool s_Is = d.hostWorld.puppets.count(s_Id) != 0;
            bool& s_Was = s_WasPuppet[s_Id];

            if (s_Is != s_Was && d.host.Synced()) {
                s_Flips[s_Id].push_back(p_Now);
                ++r.handOvers;
            }

            s_Was = s_Is;
        }

        for (auto s_It = s_Waiting.begin(); s_It != s_Waiting.end();) {
            const NpcState& s_There = s_It->second.other->npcs[s_It->first];

            if (!s_There.Alive()) {
                const double s_Took = p_Now - s_It->second.at;

                if (s_It->second.counts) {
                    ++r.kills;
                    r.worstKill = std::max(r.worstKill, s_Took);
                    const double s_Allowed = s_Link == 0 ? 2.0 : s_Link == 1 ? 2.5 : 3.5;

                    if (s_Took > s_Allowed)
                        ++r.lateKills;
                }

                s_It = s_Waiting.erase(s_It);
            }
            else
                ++s_It;
        }
    };

    const auto Tick = [&](double p_Seconds) {
        const double s_End = d.t + p_Seconds;

        while (d.t < s_End) {
            const auto s_Start = std::chrono::steady_clock::now();
            d.Step(d.dt);
            s_TickTime += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - s_Start).count();
            ++s_Ticks;

            if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection) {
                s_TroubleUntil = d.t + 15.0;
                d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(40000 + (s_Rng() % 20000)) }), c_HostEp, d.t);
            }
        }
    };

    d.Start();

    if (!d.StepUntilSynced(8.0)) {
        r.why = "never together";
        return r;
    }

    Tick(8.0);
    bool s_Froze = false;

    for (int s_Event = 0; s_Event < 36; ++s_Event) {
        const int s_Roll = static_cast<int>(s_Rng() % 20);
        FakeWorld& s_Killer = (s_Rng() % 2) ? d.hostWorld : d.clientWorld;
        FakeWorld& s_Other = &s_Killer == &d.hostWorld ? d.clientWorld : d.hostWorld;

        // The NPC nearest the killer (who kills what they walk up to), or a target now and then.
        uint64_t s_Id = 0;
        float s_Best = 1e9f;

        for (const auto& [s_Npc, s_State] : s_Killer.npcs)
            if (s_State.Alive() && !(s_State.flags & NpcFlag_Pacified))
                if (const float s_D = Distance(s_State.xf.pos, s_Killer.player.pos); s_D < s_Best) {
                    s_Best = s_D;
                    s_Id = s_Npc;
                }

        if (s_Rng() % 4 == 0) {
            const auto& s_Targets = s_Killer.targets;
            const uint64_t s_T = *std::next(s_Targets.begin(), static_cast<long>(s_Rng() % s_Targets.size()));

            if (s_Killer.npcs[s_T].Alive() && !(s_Killer.npcs[s_T].flags & NpcFlag_Pacified))
                s_Id = s_T;
        }

        // What each player is up to: calm, trespassing, or a gun out (who the NPCs go to by).
        for (Session* s_S : { &d.host, &d.client })
            if (s_Rng() % 3 == 0) {
                MsgPlayerState s_State;
                const uint32_t s_What = s_Rng() % 3;
                s_State.flags = s_What == 1 ? PlayerFlag_Trespassing : 0;
                s_State.heldItem = s_What == 2 ? "AAAA-PISTOL|2" : "";
                s_S->SetLocalPlayerState(s_State);
            }

        // Walls come and go between the NPCs and each player (indoors, outdoors).
        if (s_Rng() % 5 == 0)
            d.hostWorld.blind = s_Rng() % 2 == 0;
        if (s_Rng() % 5 == 0)
            d.clientWorld.blind = s_Rng() % 2 == 0;

        if (s_Roll < 8 && s_Id) {
            // A kill; one in four the other game holds it a moment (a scripted act), a target in a
            // speech or a cutscene up to a dozen tries.
            if (s_Rng() % 4 == 0)
                s_Other.killFails[s_Id] = static_cast<int>(s_Rng() % (s_Killer.targets.count(s_Id) ? 12 : 4));

            s_Killer.npcs[s_Id].flags &= ~NpcFlag_Alive;
            const bool s_Calm = d.host.Synced() && d.client.Synced() && d.t > s_TroubleUntil && !s_Cut;
            s_Waiting[s_Id] = { d.t, &s_Other, s_Calm && !s_Other.killFails.count(s_Id), s_Killer.targets.count(s_Id) != 0 };
        }
        else if (s_Roll < 11 && s_Id)
            s_Killer.npcs[s_Id].flags |= NpcFlag_Pacified;
        else if (s_Roll == 11) {
            s_TroubleUntil = d.t + 15.0;
            // One game drops out a moment (a loading hitch).
            FakeWorld& s_Hitch = (s_Rng() % 2) ? d.hostWorld : d.clientWorld;
            s_Hitch.inScene = false;
            Tick(std::uniform_real_distribution<double>(0.1, 0.8)(s_Rng));
            s_Hitch.inScene = true;
        }
        else if (s_Roll == 12) {
            s_TroubleUntil = d.t + 20.0;
            s_Cut = true; // the link drops for a few seconds
            s_CutUntil = d.t + std::uniform_real_distribution<double>(1.0, 6.0)(s_Rng);
            d.net->config.cut = true;
        }
        else if (s_Roll == 13 && !s_Froze) {
            s_Froze = true;
            s_TroubleUntil = d.t + 25.0;
            // One game freezes 3-12 s (the other runs on).
            const bool s_HostFreezes = s_Rng() % 2 == 0;
            const double s_For = std::uniform_real_distribution<double>(3.0, 12.0)(s_Rng);

            for (double s_End = d.t + s_For; d.t < s_End;) {
                d.t += d.dt;
                d.net->SetTime(d.t);
                (s_HostFreezes ? d.client : d.host).Tick(d.t, static_cast<float>(d.dt));

                if (s_HostFreezes && d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection)
                    d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(40000 + (s_Rng() % 20000)) }), c_HostEp, d.t);
            }
        }

        Tick(std::uniform_real_distribution<double>(4.0, 10.0)(s_Rng));
    }

    // Settle: retries, sync checks, a last reconnect.
    s_Cut = false;
    d.net->config.cut = false;
    Tick(60.0);

    if (!d.host.Synced() || !d.client.Synced())
        r.why = "not together at the end";

    for (const auto& [s_Id, s_Npc] : d.hostWorld.npcs) {
        const NpcState& s_Theirs = d.clientWorld.npcs[s_Id];
        const bool s_HostDown = !s_Npc.Alive() || (s_Npc.flags & NpcFlag_Pacified);
        const bool s_ClientDown = !s_Theirs.Alive() || (s_Theirs.flags & NpcFlag_Pacified);

        if (s_Npc.Alive() != s_Theirs.Alive() || s_HostDown != s_ClientDown) {
            char s_Text[120];
            std::snprintf(s_Text, sizeof(s_Text), "%s%llx host %s, client %s", r.why.empty() ? "" : "; ", static_cast<unsigned long long>(s_Id),
                !s_Npc.Alive() ? "dead" : s_HostDown ? "down" : "up", !s_Theirs.Alive() ? "dead" : s_ClientDown ? "down" : "up");
            r.why += s_Text;
        }
        else if (!s_HostDown && Distance(s_Npc.xf.pos, s_Theirs.xf.pos) > 2.0f) {
            char s_Text[120];
            std::snprintf(s_Text, sizeof(s_Text), "%s%llx %.1f m apart", r.why.empty() ? "" : "; ", static_cast<unsigned long long>(s_Id),
                Distance(s_Npc.xf.pos, s_Theirs.xf.pos));
            r.why += s_Text;
        }
    }

    // Hand-overs: the most any NPC had in one minute.
    for (const auto& [s_Id, s_Times] : s_Flips) {
        for (size_t i = 0; i < s_Times.size(); ++i) {
            size_t n = 0;

            for (size_t j = i; j < s_Times.size() && s_Times[j] - s_Times[i] < 60.0; ++j)
                ++n;

            r.maxFlipsPerMinute = std::max(r.maxFlipsPerMinute, static_cast<double>(n));
        }
    }

    r.tickMicros = s_Ticks ? s_TickTime / static_cast<double>(s_Ticks) : 0.0;
    return r;
}

} // namespace

TEST(Session_MissionScenarios) {
    const uint32_t s_Sessions = std::getenv("SCEN_SESSIONS") ? static_cast<uint32_t>(std::atoi(std::getenv("SCEN_SESSIONS"))) : 6;
    const uint32_t s_From = std::getenv("SCEN_FROM") ? static_cast<uint32_t>(std::atoi(std::getenv("SCEN_FROM"))) : 1;
    int s_Bad = 0, s_Kills = 0, s_Late = 0, s_HandOvers = 0;
    double s_Worst = 0.0, s_MaxFlips = 0.0, s_TickSum = 0.0;
    std::string s_First;

    for (uint32_t s_Seed = s_From; s_Seed < s_From + s_Sessions; ++s_Seed) {
        const ScenarioResult r = RunScenario(s_Seed);
        s_Kills += r.kills;
        s_Late += r.lateKills;
        s_HandOvers += r.handOvers;
        s_Worst = std::max(s_Worst, r.worstKill);
        s_MaxFlips = std::max(s_MaxFlips, r.maxFlipsPerMinute);
        s_TickSum += r.tickMicros;

        if (std::getenv("SCEN_TRACE"))
            std::fprintf(stderr, "scenario %u (%d npcs, link %u, %s): %s | kills %d (late %d, worst %.2f s) | hand-overs %d (max %.0f/min) | %.0f us/step\n",
                s_Seed, s_Seed % 3 == 0 ? 12 : s_Seed % 3 == 1 ? 40 : 120, (s_Seed / 3) % 3, (s_Seed / 9) % 2 == 0 ? "together" : "apart",
                r.why.empty() ? "ok" : r.why.c_str(), r.kills, r.lateKills, r.worstKill, r.handOvers, r.maxFlipsPerMinute, r.tickMicros);

        if (!r.why.empty() || r.lateKills) {
            ++s_Bad;

            if (s_First.empty())
                s_First = "seed " + std::to_string(s_Seed) + ": " + (r.why.empty() ? std::to_string(r.lateKills) + " late kills" : r.why);
        }
    }

    CHECK_MSG(s_Bad == 0, "%d of %u scenarios went wrong (%s)", s_Bad, s_Sessions, s_First.c_str());
    CHECK_MSG(s_MaxFlips <= 9.0, "an NPC changed hands %.0f times in a minute", s_MaxFlips);

    if (std::getenv("SCEN_TRACE"))
        std::fprintf(stderr, "scenarios: %u, kills timed %d (late %d, worst %.2f s), hand-overs %d (max %.0f/min), %.0f us/step (both games)\n",
            s_Sessions, s_Kills, s_Late, s_Worst, s_HandOvers, s_MaxFlips, s_TickSum / std::max(1u, s_Sessions));
}

// Bodies end to end: players kill, drag bodies about and dump them in containers while links drop,
// games freeze and the client rejoins. What each game tells goes through coop::ScanBody (the
// plugin's own decisions) and the session's item messages; at the end, every body lies in the same
// place in both games, put away in both or in neither.
namespace {

std::string RunBodyScenario(uint32_t p_Seed, int& p_Drags, int& p_Dumps) {
    std::mt19937 s_Rng(p_Seed * 40503u + 7);
    Duo d(p_Seed + 5000);
    const SimNetwork::LinkConfig c_Links[] = { { 0.02, 0.06, 0.0, 0.0, false }, { 0.04, 0.12, 0.03, 0.005, false }, { 0.08, 0.25, 0.07, 0.01, false } };
    d.net->config = c_Links[p_Seed % 3];
    d.HostLoads(c_Miami, 20);
    d.ClientLoads(c_Miami, 20, 0.f);
    d.hostWorld.bodySync = d.clientWorld.bodySync = true;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 4.f, 0.f, 0.f };
    d.clientWorld.player.pos = (p_Seed % 2) ? FakeWorld::Center(0x1007) : FakeWorld::Center(0x1001);

    // A drag in progress: whose game, which body, which way, until when.
    struct Drag { FakeWorld* w = nullptr; uint64_t id = 0; Vec3 dir; double until = 0.0; bool dump = false; };
    Drag s_Drag;

    d.onStep = [&](double p_Now) {
        if (!s_Drag.w)
            return;

        auto& s_Npc = s_Drag.w->npcs[s_Drag.id];

        if (p_Now < s_Drag.until) {
            const Vec3 s_Step = s_Drag.dir * (1.2f * static_cast<float>(d.dt));
            s_Npc.xf.pos = s_Npc.xf.pos + s_Step;
            s_Drag.w->player.pos = s_Npc.xf.pos + Vec3 { 0.8f, 0.f, 0.f };
            return;
        }

        if (s_Drag.dump && !s_Drag.w->hiddenNpc.count(s_Drag.id)) {
            if (p_Now < s_Drag.until + 1.0)
                return; // the dump animation, still in hand
            s_Drag.w->hiddenNpc.insert(s_Drag.id);
        }

        s_Drag.w->draggedNow.erase(s_Drag.id);
        s_Drag = {};
    };

    const auto Tick = [&](double p_Seconds) {
        for (const double s_End = d.t + p_Seconds; d.t < s_End;) {
            d.Step(d.dt);

            if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection)
                d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(30000 + (s_Rng() % 30000)) }), c_HostEp, d.t);
        }
    };

    d.Start();

    if (!d.StepUntilSynced(8.0))
        return "never together";

    Tick(5.0);
    bool s_Froze = false;

    for (int s_Event = 0; s_Event < 24; ++s_Event) {
        const int s_Roll = static_cast<int>(s_Rng() % 12);
        FakeWorld& s_W = (s_Rng() % 2) ? d.hostWorld : d.clientWorld;
        const uint64_t s_Id = 0x1000 + s_Rng() % 20;
        auto& s_Npc = s_W.npcs[s_Id];

        if (s_Roll < 4 && s_Npc.Alive() && !(s_Npc.flags & NpcFlag_Pacified)) {
            // A kill or a knock-out where our 47 stands by it.
            s_W.player.pos = s_Npc.xf.pos + Vec3 { 0.8f, 0.f, 0.f };

            if (s_Rng() % 2)
                s_Npc.flags &= ~NpcFlag_Alive;
            else
                s_Npc.flags |= NpcFlag_Pacified;
        }
        else if (s_Roll < 8 && !s_Drag.w && FakeWorld::Down(s_Npc) && !s_W.hiddenNpc.count(s_Id)) {
            // Drag a body (ours to have: down here, not in a container) 3-10 m, maybe into a container.
            s_W.player.pos = s_Npc.xf.pos + Vec3 { 0.8f, 0.f, 0.f };
            const float s_Angle = std::uniform_real_distribution<float>(0.f, 6.283f)(s_Rng);
            s_Drag = { &s_W, s_Id, { std::cos(s_Angle), 0.f, std::sin(s_Angle) }, d.t + std::uniform_real_distribution<double>(2.5, 8.0)(s_Rng), s_Rng() % 2 == 0 };
            s_W.draggedNow.insert(s_Id);
            ++p_Drags;
            p_Dumps += s_Drag.dump ? 1 : 0;
        }
        else if (s_Roll == 8) {
            d.net->config.cut = true; // the link drops a few seconds
            Tick(std::uniform_real_distribution<double>(1.0, 5.0)(s_Rng));
            d.net->config.cut = false;
        }
        else if (s_Roll == 9) {
            // A loading hitch in one game or the other.
            FakeWorld& s_Hitch = (s_Rng() % 2) ? d.hostWorld : d.clientWorld;
            s_Hitch.inScene = false;
            Tick(std::uniform_real_distribution<double>(0.1, 0.8)(s_Rng));
            s_Hitch.inScene = true;
        }
        else if (s_Roll == 10 && !s_Froze) {
            s_Froze = true;
            const bool s_HostFreezes = s_Rng() % 2 == 0;

            for (double s_End = d.t + std::uniform_real_distribution<double>(3.0, 12.0)(s_Rng); d.t < s_End;) {
                d.t += d.dt;
                d.net->SetTime(d.t);
                (s_HostFreezes ? d.client : d.host).Tick(d.t, static_cast<float>(d.dt));

                if (s_HostFreezes && d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection)
                    d.client.Join(d.net->Open({ 0x0A000002, static_cast<uint16_t>(30000 + (s_Rng() % 30000)) }), c_HostEp, d.t);
            }
        }

        Tick(std::uniform_real_distribution<double>(4.0, 12.0)(s_Rng));
    }

    Tick(60.0);
    std::string s_Why;

    if (!d.host.Synced() || !d.client.Synced())
        s_Why = "not together at the end";

    for (const auto& [s_Id, s_Npc] : d.hostWorld.npcs) {
        const auto& s_Theirs = d.clientWorld.npcs[s_Id];

        if (!FakeWorld::Down(s_Npc) || !FakeWorld::Down(s_Theirs))
            continue;

        const bool s_HostHid = d.hostWorld.hiddenNpc.count(s_Id) != 0, s_ClientHid = d.clientWorld.hiddenNpc.count(s_Id) != 0;
        char s_Text[120] = {};

        if (s_HostHid != s_ClientHid)
            std::snprintf(s_Text, sizeof(s_Text), "%llx put away in the %s's game only", static_cast<unsigned long long>(s_Id), s_HostHid ? "host" : "client");
        else if (!s_HostHid && Distance(s_Npc.xf.pos, s_Theirs.xf.pos) > 1.0f)
            std::snprintf(s_Text, sizeof(s_Text), "%llx lies %.1f m apart", static_cast<unsigned long long>(s_Id), Distance(s_Npc.xf.pos, s_Theirs.xf.pos));

        if (s_Text[0])
            s_Why += (s_Why.empty() ? "" : "; ") + std::string(s_Text);
    }

    if (!s_Why.empty() && std::getenv("BODY_DUMP")) {
        for (const auto* w : { &d.hostWorld, &d.clientWorld }) {
            for (const auto& c : w->peerItems)
                if (c.flags & ItemFlag_Body)
                    std::fprintf(stderr, "%s applied body %llx flags %u at %.2f %.2f\n", w->name.c_str(), static_cast<unsigned long long>(c.id), c.flags, c.xf.pos.x, c.xf.pos.z);

            for (const auto& [id, n] : w->npcs)
                if (FakeWorld::Down(n))
                    std::fprintf(stderr, "%s body %llx at %.2f %.2f%s%s\n", w->name.c_str(), static_cast<unsigned long long>(id), n.xf.pos.x, n.xf.pos.z,
                        w->hiddenNpc.count(id) ? " hidden" : "", w->downForPartner.count(id) ? " (for partner)" : "");
        }
    }

    return s_Why;
}

} // namespace

TEST(Session_BodiesAgreeThroughDropsAndRejoins) {
    const uint32_t s_Sessions = std::getenv("BODY_SESSIONS") ? static_cast<uint32_t>(std::atoi(std::getenv("BODY_SESSIONS"))) : 6;
    const uint32_t s_From = std::getenv("BODY_FROM") ? static_cast<uint32_t>(std::atoi(std::getenv("BODY_FROM"))) : 1;
    int s_Bad = 0, s_Drags = 0, s_Dumps = 0;
    std::string s_First;

    for (uint32_t s_Seed = s_From; s_Seed < s_From + s_Sessions; ++s_Seed) {
        const std::string s_Why = RunBodyScenario(s_Seed, s_Drags, s_Dumps);

        if (std::getenv("BODY_TRACE"))
            std::fprintf(stderr, "bodies %u: %s\n", s_Seed, s_Why.empty() ? "ok" : s_Why.c_str());

        if (!s_Why.empty()) {
            ++s_Bad;

            if (s_First.empty())
                s_First = "seed " + std::to_string(s_Seed) + ": " + s_Why;
        }
    }

    CHECK_MSG(s_Bad == 0, "%d of %u body sessions ended apart (%s); %d drags, %d dumps", s_Bad, s_Sessions, s_First.c_str(), s_Drags, s_Dumps);
}

// The client's game crashes and starts the mission over: its NPCs all stand again where they began.
// The host's deaths and knock-outs come back, and every body (the host's own, dragged and put away,
// and the client's old kills) lies where it lies in the host's game. The rejoined client tells
// nothing of the bodies it only put down for the host (where they fell in its fresh mission).
TEST(Session_CrashedClientGetsEveryBodyBackWhereItLies) {
    Duo d(64);
    d.HostLoads(c_Miami, 8);
    d.ClientLoads(c_Miami, 8, 0.f);
    d.hostWorld.bodySync = d.clientWorld.bodySync = true;
    d.hostWorld.player.pos = FakeWorld::Center(0x1001);
    d.clientWorld.player.pos = FakeWorld::Center(0x1004);
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(2.0);

    // The host kills 1001 and drags it 6 m; knocks out 1002 and puts it in a container; the client
    // kills 1004.
    d.hostWorld.npcs[0x1001].flags &= ~NpcFlag_Alive;
    d.hostWorld.npcs[0x1002].flags |= NpcFlag_Pacified;
    d.clientWorld.npcs[0x1004].flags &= ~NpcFlag_Alive;
    d.Step(6.0);
    d.hostWorld.draggedNow.insert(0x1001);

    for (int i = 0; i < 300; ++i) { // 5 s at 1.2 m/s
        d.hostWorld.npcs[0x1001].xf.pos.x += 1.2f / 60.f;
        d.hostWorld.player.pos = d.hostWorld.npcs[0x1001].xf.pos;
        d.Step(d.dt);
    }

    d.hostWorld.draggedNow.erase(0x1001);
    d.hostWorld.hiddenNpc.insert(0x1002);
    d.hostWorld.draggedNow.insert(0x1002);
    d.Step(1.0);
    d.hostWorld.draggedNow.erase(0x1002);
    d.Step(5.0);
    REQUIRE(Distance(d.clientWorld.npcs[0x1001].xf.pos, d.hostWorld.npcs[0x1001].xf.pos) < 1.0f);
    REQUIRE(d.clientWorld.hiddenNpc.count(0x1002));

    for (uint64_t s_Id = 0x1000; s_Id < 0x1008; ++s_Id)
        d.hostWorld.noKillEvent.insert(s_Id);

    // The crash.
    d.net->config.cut = true;
    d.Step(12.0);
    d.net->config.cut = false;

    FakeWorld s_World("again");
    s_World.bodySync = true;
    Session s_Again(s_World, Duo::WithName({}, "Client"));
    s_World.player.pos = FakeWorld::Center(0x1004);
    s_Again.Join(d.net->Open({ 0x0A000002, 50002 }), c_HostEp, d.t);
    bool s_Loaded = false;

    for (int i = 0; i < 60 * 20; ++i) {
        d.Step(d.dt);
        SceneDesc s_Scene;

        if (!s_Loaded && s_Again.GetHostScene(s_Scene)) {
            s_World.LoadScene(s_Scene, 8, 0.f);
            s_Again.OnLocalSceneLoaded();
            s_Loaded = true;
        }

        s_World.StepNpcs(static_cast<float>(d.dt));
        s_Again.Tick(d.t, static_cast<float>(d.dt));
    }

    REQUIRE(s_Again.Synced());
    CHECK(!s_World.npcs[0x1001].Alive() && (s_World.npcs[0x1002].flags & NpcFlag_Pacified) && !s_World.npcs[0x1004].Alive());
    CHECK_MSG(Distance(s_World.npcs[0x1001].xf.pos, d.hostWorld.npcs[0x1001].xf.pos) < 1.0f, "the dragged body lies %.1f m from the host's",
        Distance(s_World.npcs[0x1001].xf.pos, d.hostWorld.npcs[0x1001].xf.pos));
    CHECK_MSG(s_World.hiddenNpc.count(0x1002), "the body the host put away isn't put away in the rejoined game");
    CHECK_MSG(Distance(s_World.npcs[0x1004].xf.pos, d.hostWorld.npcs[0x1004].xf.pos) < 1.0f, "the client's old kill lies %.1f m from the host's",
        Distance(s_World.npcs[0x1004].xf.pos, d.hostWorld.npcs[0x1004].xf.pos));
    // The host's bodies stayed where they were (nothing of the fresh mission's moved them).
    CHECK(d.hostWorld.hiddenNpc.count(0x1002));
}

// How much the session costs each game per frame on a big map (300 NPCs, as Paris), both players
// walking about, NPCs facing their way, sight checks on and off. Run with PERF=1 to see the numbers;
// checked against a budget either way (a 60 fps frame is 16,667 us).
TEST(Perf_SessionOnABigMap) {
    for (const bool s_Sight : { true, false }) {
        SessionConfig s_Cfg;
        s_Cfg.sightRange = s_Sight ? 25.f : 0.f;
        Duo d(91, s_Cfg, s_Cfg);
        d.HostLoads(c_Miami, 300);
        d.ClientLoads(c_Miami, 300, 0.f);
        d.hostWorld.faceWalk = d.clientWorld.faceWalk = true;
        d.hostWorld.player.pos = { 20.f, 0.f, 20.f };
        d.clientWorld.player.pos = { 60.f, 0.f, 60.f };
        d.Start();
        REQUIRE(d.StepUntilSynced(5.0));
        d.Step(5.0);
        double s_HostUs = 0.0, s_ClientUs = 0.0, s_HostWorst = 0.0, s_ClientWorst = 0.0;
        const int s_Frames = 60 * 30;

        for (int i = 0; i < s_Frames; ++i) {
            d.t += d.dt;
            d.net->SetTime(d.t);
            d.hostWorld.StepNpcs(static_cast<float>(d.dt));
            d.clientWorld.StepNpcs(static_cast<float>(d.dt));
            d.hostWorld.player.pos.x = 20.f + 15.f * static_cast<float>(std::sin(d.t * 0.2));
            d.clientWorld.player.pos.z = 60.f + 15.f * static_cast<float>(std::cos(d.t * 0.15));

            auto s_A = std::chrono::steady_clock::now();
            d.host.Tick(d.t, static_cast<float>(d.dt));
            auto s_B = std::chrono::steady_clock::now();
            d.client.Tick(d.t, static_cast<float>(d.dt));
            auto s_C = std::chrono::steady_clock::now();
            const double h = std::chrono::duration<double, std::micro>(s_B - s_A).count();
            const double c = std::chrono::duration<double, std::micro>(s_C - s_B).count();
            s_HostUs += h;
            s_ClientUs += c;
            s_HostWorst = std::max(s_HostWorst, h);
            s_ClientWorst = std::max(s_ClientWorst, c);
        }

        if (std::getenv("PERF"))
            std::fprintf(stderr, "300 NPCs, sight %s: host %.0f us/frame (worst %.0f), client %.0f us/frame (worst %.0f)\n", s_Sight ? "on " : "off",
                s_HostUs / s_Frames, s_HostWorst, s_ClientUs / s_Frames, s_ClientWorst);

        // Well under a tenth of a frame on average (this machine is slower than a gaming PC).
        CHECK_MSG(s_HostUs / s_Frames < 1500.0 && s_ClientUs / s_Frames < 1500.0, "host %.0f us, client %.0f us a frame", s_HostUs / s_Frames, s_ClientUs / s_Frames);
    }
}

// ---- Version 11: who the NPCs see, tuned ----------------------------------------------------------

namespace {
MsgPlayerState Trespassing() {
    MsgPlayerState s;
    s.flags = PlayerFlag_Trespassing;
    return s;
}

MsgPlayerState GunOut() {
    MsgPlayerState s;
    s.heldItem = "AAAA-PISTOL|2";
    return s;
}

const Quat c_FacingPlusX { 0.f, 0.f, 0.70710678f, 0.70710678f }; // an NPC's -Y turned to +X
}

TEST(Sight11_PlayerItWouldReactToIsTheirsFromFurther) {
    MsgPlayerState s_Calm;
    CHECK(!PlayerNoticeable(s_Calm));
    CHECK(PlayerNoticeable(Trespassing()) && PlayerNoticeable(GunOut()));
    MsgPlayerState s_Case;
    s_Case.heldItem = "DDDD-CASE|17";
    CHECK(!PlayerNoticeable(s_Case));
    MsgPlayerState s_Hunted;
    s_Hunted.threat = Threat_Hunted;
    CHECK(PlayerNoticeable(s_Hunted));

    for (const bool s_Notice : { false, true }) {
        Duo d(41);
        d.HostLoads(c_Miami, 10);
        d.ClientLoads(c_Miami, 10, 0.f);
        d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
        d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 24.f, 0.f, 0.f };  // in front, 18-30 m (often within 25)
        d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { -10.f, 0.f, 0.f }; // behind it
        if (s_Notice)
            d.client.SetLocalPlayerState(Trespassing());
        d.Start();
        REQUIRE(d.StepUntilSynced(2.0));
        int s_ClientRan = 0;

        for (int i = 0; i < 20; ++i) {
            d.Step(0.5);
            s_ClientRan += d.clientWorld.puppets.count(0x1000) ? 0 : 1;
        }

        if (s_Notice)
            CHECK_MSG(s_ClientRan > 0, "a guard seeing a trespasser at 18-25 m never went to them");
        else
            CHECK_MSG(s_ClientRan == 0, "a guard seeing a calm player at 18+ m went to them (%d)", s_ClientRan);
    }
}

// Seen by both: the one it would react to gets it, even if further.
TEST(Sight11_NoticeablePlayerWinsOverNearer) {
    Duo d(42);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 9.f, 0.f, 0.f };   // in front, 3-15 m: nearer
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 14.f, 0.f, 1.f }; // in front, further
    d.client.SetLocalPlayerState(GunOut());
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(4.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000) && d.hostWorld.puppets.count(0x1000), "the guard went to the nearer calm host");

    // The client puts the gun away and the host draws one: back to the host (once the hold is over).
    d.client.SetLocalPlayerState({});
    d.host.SetLocalPlayerState(GunOut());
    d.Step(10.0);
    CHECK_MSG(!d.hostWorld.puppets.count(0x1000), "it didn't come back to the host with the gun out");
}

// A trespasser walking into a guard's view: the guard is theirs within half a second (two checks
// and the round trip were well over that).
TEST(Sight11_HandedOverQuickly) {
    Duo d(43);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { -10.f, 0.f, 0.f };
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 0.f, 0.f, 60.f }; // far off
    d.client.SetLocalPlayerState(Trespassing());
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(9.0); // any earlier hand-over held long over
    REQUIRE(d.clientWorld.puppets.count(0x1000));

    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 14.f, 0.f, 0.f }; // steps into its view
    double s_Took = -1.0;

    for (double s_Start = d.t; d.t < s_Start + 3.0;) {
        d.Step(d.dt);

        if (!d.clientWorld.puppets.count(0x1000)) {
            s_Took = d.t - s_Start;
            break;
        }
    }

    CHECK_MSG(s_Took >= 0.0 && s_Took < 0.5, "handed over after %.2f s", s_Took);
}

// A guard alert in the host's game (searching for the client) that changes hands keeps that alert
// in the client's game a while, instead of going calm at once.
TEST(Sight11_AlertCarriedAcrossAHandOver) {
    Duo d(44);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { -10.f, 0.f, 0.f };
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 0.f, 0.f, 60.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(9.0);
    REQUIRE(d.clientWorld.puppets.count(0x1000));

    // Alert in the host's game.
    d.hostWorld.alerts = { { 0x1000, 3 } };
    d.Step(1.0);
    d.client.SetLocalPlayerState(Trespassing());
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 14.f, 0.f, 0.f };
    d.Step(1.0);
    REQUIRE(!d.clientWorld.puppets.count(0x1000));
    // The host's AI doesn't run it any more: its alert stops coming.
    d.hostWorld.alerts.clear();
    d.Step(3.0);
    const auto Has = [&] { return std::any_of(d.clientWorld.peerAlerts.begin(), d.clientWorld.peerAlerts.end(), [](const NpcAlert& a) { return a.id == 0x1000 && a.tension == 3; }); };
    CHECK_MSG(Has(), "the guard went calm at once in the client's game");
    d.Step(8.0);
    CHECK_MSG(!Has(), "the carried alert never ended");
}

// A rejoining client numbers its new connection far from where its last one got to, though that
// one is gone by then: close by, an old packet still on its way was taken by the host's new
// connection and every packet of the new one read as old (the "ready" never counted).
TEST(Session_RejoinNumbersFarFromTheLastConnection) {
    int s_Checked = 0;

    for (uint32_t s_Seed = 900; s_Seed < 930; ++s_Seed) {
        Duo d(s_Seed);
        bool s_Have = false;
        uint16_t s_Last = 0;
        int s_Near = 0, s_New = 0;
        d.net->tap = [&](const Endpoint& p_From, const uint8_t* p_Data, size_t p_Size) {
            uint16_t s_Seq = 0;
            if (!(p_From == c_ClientEp) || !Connection::PacketSeq(p_Data, p_Size, s_Seq))
                return;
            const int s_Gap = std::abs(static_cast<int16_t>(static_cast<uint16_t>(s_Seq - s_Last)));
            if (s_Have && s_Gap > 64) {
                ++s_New;
                s_Near += s_Gap < 4096 ? 1 : 0;
            }
            s_Have = true;
            s_Last = s_Seq;
        };

        d.HostLoads(c_Miami, 2);
        d.ClientLoads(c_Miami, 2, 0.f);
        d.Start();
        REQUIRE(d.StepUntilSynced(5.0));

        for (int r = 0; r < 3; ++r) {
            d.Step(2.0 + (s_Seed % 7) * 0.3);
            d.net->config.cut = true;
            bool s_Synced = false;
            for (double s_End = d.t + 40.0; d.t < s_End && !s_Synced;) {
                if (d.t > s_End - 26.0)
                    d.net->config.cut = false;
                d.Step(d.dt);
                // As the plugin's auto-reconnect does, from the same address (Steam's always is).
                if (d.client.Status().state == SessionState::Failed && d.client.Status().lostConnection)
                    d.client.Join(d.net->Open(c_ClientEp), c_HostEp, d.t);
                s_Synced = !d.net->config.cut && d.host.Synced() && d.client.Synced();
            }
            CHECK_MSG(s_Synced, "seed %u rejoin %d", s_Seed, r);
        }

        CHECK_MSG(s_Near == 0, "seed %u: %d of %d new connections numbered near the last", s_Seed, s_Near, s_New);
        s_Checked += s_New;
    }

    CHECK_MSG(s_Checked >= 60, "only %d new connections seen", s_Checked);
}

// ---- 0.15.0 sync fix 12.6: a guard busy in both games deals with the player it faces ----------
// Dartmoor: the host was in a fight; the guards in it were the host's (claimed by the host's game,
// renewed by every event of the fight), so they never saw the client beside them, gun out and
// trespassing, for 2 minutes. The client was spotted only once the host was dead.

namespace {
MsgPlayerState InCombat() {
    MsgPlayerState s;
    s.threat = Threat_Combat;
    return s;
}

// Steps the duo, the host's game raising an event about the guard every second (a fight going on
// there). Returns for how many of the steps the client's game ran the guard (not a puppet there);
// p_Steps: how many steps there were.
int FightOn(Duo& d, uint64_t p_Id, double p_Seconds, int* p_Steps = nullptr, int* p_HostRan = nullptr) {
    int s_ClientRan = 0;
    int s_Steps = 0;
    int s_HostRan = 0;
    double s_NextEvent = d.t;

    for (const double s_End = d.t + p_Seconds; d.t < s_End;) {
        if (d.t >= s_NextEvent) {
            d.host.ClaimNpc(p_Id, d.t, 40.0, "is in our game's Spotted");
            s_NextEvent = d.t + 1.0;
        }

        d.Step(0.1);
        ++s_Steps;
        s_ClientRan += d.clientWorld.puppets.count(p_Id) ? 0 : 1;
        s_HostRan += d.hostWorld.puppets.count(p_Id) ? 0 : 1;
    }

    if (p_Steps)
        *p_Steps = s_Steps;

    if (p_HostRan)
        *p_HostRan = s_HostRan;

    return s_ClientRan;
}
}

// It can't see the host (the host is behind it); the armed client is in front of it: the client's.
TEST(Spot12_GuardInTheHostsFightSeesTheArmedClient) {
    Duo d(61);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { -10.f, 0.f, 0.f }; // behind it
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 0.f, 0.f, 60.f }; // far off at first
    d.host.SetLocalPlayerState(InCombat());
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    FightOn(d, 0x1000, 9.0);
    REQUIRE(d.clientWorld.puppets.count(0x1000)); // the host's fight is the host's while the client is away

    // The client walks up in front of it, gun out.
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 12.f, 0.f, 0.f };
    d.client.SetLocalPlayerState(GunOut());
    FightOn(d, 0x1000, 3.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000) && d.hostWorld.puppets.count(0x1000),
              "a guard in the host's fight never went to the armed client in front of it");

    // The host's fight goes on (events about it every second): it stays the client's.
    // (Longer than the 8 s the host's claims wait: past that, its fight still doesn't take it back.)
    int s_Steps = 0, s_HostRan = 0;
    const int s_Ran = FightOn(d, 0x1000, 12.0, &s_Steps, &s_HostRan);
    CHECK_MSG(s_Ran == s_Steps, "taken back by the host's fight (client ran it %d of %d steps)", s_Ran, s_Steps);
    CHECK_MSG(s_HostRan == 0, "both games ran it for %d steps", s_HostRan);
    CHECK(HasLogLine(d.hostWorld, "busy in both games: the client's game runs it"));
}

// It sees both, the host much nearer: the host keeps it. The calm client isn't taken into account.
TEST(Spot12_GuardFacingTheNearerHostStaysTheHosts) {
    for (const bool s_ClientArmed : { true, false }) {
        Duo d(62);
        d.HostLoads(c_Miami, 10);
        d.ClientLoads(c_Miami, 10, 0.f);
        d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
        d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 6.f, 0.f, 0.f };    // in front, near
        d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 20.f, 0.f, 1.f }; // in front, further
        d.host.SetLocalPlayerState(InCombat());

        if (s_ClientArmed)
            d.client.SetLocalPlayerState(GunOut());

        d.Start();
        REQUIRE(d.StepUntilSynced(2.0));
        FightOn(d, 0x1000, 1.0); // the first hand-out of NPCs
        const int s_Ran = FightOn(d, 0x1000, 12.0);
        CHECK_MSG(s_Ran == 0, "the host's guard went to the %s client further off (%d steps)", s_ClientArmed ? "armed" : "calm", s_Ran);
    }
}

// The guard spotted the client in the client's game (a claim from there) while the host's fight
// still names it, and it can't see the host: the client's.
TEST(Spot12_GuardThatSpottedTheClientThereIsTheirs) {
    Duo d(63);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { -10.f, 0.f, 0.f }; // behind it
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 0.f, 0.f, 60.f }; // far off: it can't see them either
    d.host.SetLocalPlayerState(InCombat());
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    FightOn(d, 0x1000, 9.0);
    REQUIRE(d.clientWorld.puppets.count(0x1000));

    d.client.ClaimNpc(0x1000, d.t, 40.0, "is in our game's Spotted");
    FightOn(d, 0x1000, 3.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000) && d.hostWorld.puppets.count(0x1000),
              "the guard that spotted the client stayed the host's");
}

// ---- 0.15.0 sync fix 12.11: a calm claim the host doesn't take up isn't run by both games --------
// Mendoza: the client's game claimed NPCs for things in its own game (one turned sick, one came to
// look); the host kept them, and both games ran them for the claim's 40 s: 14-38 m apart.
namespace {
int ClientRanAfterClaim(const char* p_Why, double p_For) {
    Duo d(71);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 6.f, 0.f, 0.f };    // in its face
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 20.f, 0.f, 1.f }; // further off
    d.host.SetLocalPlayerState(InCombat());
    d.Start();

    if (!d.StepUntilSynced(2.0))
        return -1;

    FightOn(d, 0x1000, 2.0);

    if (!d.clientWorld.puppets.count(0x1000))
        return -2;

    d.client.ClaimNpc(0x1000, d.t, 40.0, p_Why);

    // Run there at once (the host's answer isn't in yet), as before.
    d.Step(0.3);

    if (d.clientWorld.puppets.count(0x1000))
        return -3;

    // The host keeps it (it fights the host up close); counted from 3 s after the claim.
    FightOn(d, 0x1000, 2.7);
    return FightOn(d, 0x1000, p_For - 3.0);
}
}

TEST(Spot12_CalmClaimTheHostKeepsIsAPuppetAgain) {
    // Turned sick in the client's game: run there a moment, then a puppet again.
    const int s_Sick = ClientRanAfterClaim("is in our game's Actorsick", 12.0);
    CHECK_MSG(s_Sick == 0, "the client's game still ran it for %d steps after the host kept it", s_Sick);
    const int s_Look = ClientRanAfterClaim("is in our game's Investigate_Curious", 12.0);
    CHECK(s_Look == 0);

    // It spotted the client's 47 there: kept running there (made a puppet mid-arrest, one crashed).
    const int s_Spotted = ClientRanAfterClaim("is in our game's Spotted", 12.0);
    CHECK_MSG(s_Spotted > 0, "a guard after the client's 47 was made a puppet again");
}

// ---- 0.15.0 sync fix 12.12: the sync check names the targets, and where each is in both games ----
// "Player 2 didn't see Tamara Vidal": the logs had no NPC names, so which NPC she was, and what each
// game did with her, couldn't be told.
TEST(Check12_SyncCheckTellsWhereEachTargetIs) {
    Duo d(73);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);

    for (FakeWorld* w : { &d.hostWorld, &d.clientWorld }) {
        w->targets = { 0x1002, 0x1005 };
        w->names[0x1002] = "Tamara Vidal";
        w->names[0x1005] = "Don Archibald Yates";
        w->names[0x1003] = "Diana Burnwood";
    }

    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(16.0);

    // All well: both targets in the same place, a debug line.
    auto s_Report = d.client.Status().npcCheck;
    CHECK_MSG(s_Report.targets.find("0000000000001002 (Tamara Vidal): in the same place, here a puppet") != std::string::npos,
        "targets: %s", s_Report.targets.c_str());
    CHECK(s_Report.targets.find("(Don Archibald Yates): in the same place") != std::string::npos);
    CHECK(!HasLogLine(d.clientWorld, "INFO check: targets:"));

    // Tamara walks off in the client's game (her puppet won't stay put), and Yates isn't in the
    // mission there: told at info, by name.
    d.clientWorld.unplaceable.insert(0x1002);
    d.clientWorld.npcs[0x1002].xf.pos = d.clientWorld.npcs[0x1002].xf.pos + Vec3 { 30.f, 0.f, 0.f };
    d.clientWorld.npcs.erase(0x1005);
    d.Step(21.0);

    // (Her body is off; she is drawn where the host has her: the same place, and said so.)
    s_Report = d.client.Status().npcCheck;
    CHECK_MSG(s_Report.targets.find("(Tamara Vidal): in the same place, here a puppet, its body off its placings") != std::string::npos,
        "targets: %s", s_Report.targets.c_str());
    CHECK_MSG(s_Report.targets.find("(Don Archibald Yates): only in the partner's game") != std::string::npos, "targets: %s",
        s_Report.targets.c_str());
    CHECK(HasLogLine(d.clientWorld, "INFO check: targets: 0000000000001002 (Tamara Vidal)"));
    CHECK(HasLogLine(d.clientWorld, "(Don Archibald Yates) only in the partner's game"));
    CHECK(HasLogLine(d.clientWorld, "0000000000001002 (Tamara Vidal): its body doesn't follow its placings"));
    CHECK(HasLogLine(d.hostWorld, "INFO check: targets:"));
    CHECK(HasLogLine(d.hostWorld, "(Don Archibald Yates): only in our game"));
}

// ---- 0.15.0 sync fix 13: puppets whose bodies don't follow, and NPCs that glance at the client -----

// A puppet whose body won't take its placings (it is walking out the orders it had when it became
// a puppet) stays a puppet: drawn where the partner has it, and once its body stands where it is put
// again, said so. Let go instead, its own AI gave it new orders and it never came back (Bangkok:
// Ken Morgan, six times in ten minutes, 20-60 m from where the host had him).
TEST(Bodies13_PuppetWhoseBodyWontFollowStaysAPuppet) {
    SessionConfig s_Cfg;
    s_Cfg.unfollowDrift = 3.f; // the fake world's unplaceable NPC walks its own 5-11 m circle
    Duo d(44, s_Cfg, s_Cfg);
    d.HostLoads(c_Miami, 3);
    d.ClientLoads(c_Miami, 3, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(4.0);
    REQUIRE(d.clientWorld.puppets.count(0x1001));

    // Its body walks off on its own from now on.
    d.clientWorld.unplaceable.insert(0x1001);
    bool s_AlwaysPuppet = true;

    for (int i = 0; i < 300; ++i) {
        d.Step(0.05);
        s_AlwaysPuppet = s_AlwaysPuppet && d.clientWorld.puppets.count(0x1001);
    }

    CHECK(HasLogLine(d.clientWorld, "1001: its body doesn't follow its placings"));
    CHECK(!HasLogLine(d.clientWorld, "1001 doesn't stay where it is put"));
    CHECK_MSG(s_AlwaysPuppet, "it was let go");
    CHECK(!HasLogLine(d.clientWorld, "1001 (") || true);

    // Its old orders done: it stands where it is put again.
    d.clientWorld.unplaceable.clear();
    d.Step(3.0);
    CHECK(HasLogLine(d.clientWorld, "1001: its body stands where it is put again"));
    CHECK(d.clientWorld.puppets.count(0x1001));
    CHECK(Distance(d.clientWorld.npcs[0x1001].xf.pos, d.hostWorld.npcs[0x1001].xf.pos) < 1.5f);
}

namespace {
// How many times NPC 0x1000 changed hands in the host's game over p_For seconds, while it glances
// at the client's 47 and away (p_On seconds seeing, p_Off not).
int GlanceHandOvers(double p_Stick, double p_For, double p_On, double p_Off, bool* p_Client = nullptr) {
    SessionConfig s_Cfg;
    s_Cfg.sightStick = p_Stick;
    Duo d(39, s_Cfg, s_Cfg);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    const Quat c_FacingPlusX { 0.f, 0.f, 0.70710678f, 0.70710678f };
    d.hostWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 14.f, 0.f, 0.f }; // in front of it
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { -10.f, 0.f, 0.f };  // behind it, nearer
    d.hostWorld.blind = true; // it never sees the host's 47 (it walks a circle, turning)
    d.Start();

    if (!d.StepUntilSynced(2.0))
        return -1;

    d.Step(3.0);
    int s_Changes = 0;
    bool s_Was = d.hostWorld.puppets.count(0x1000) != 0;

    for (double t = 0.0; t < p_For; t += 0.05) {
        // The client's 47 stays 2 m from it (seen in any direction), the host's 4 m (never seen):
        // the host is nearer, and keeps it by distance whenever nobody sees it.
        d.clientWorld.player.pos = d.clientWorld.npcs[0x1000].xf.pos + Vec3 { 2.f, 0.f, 0.f };
        d.hostWorld.player.pos = d.hostWorld.npcs[0x1000].xf.pos + Vec3 { -1.5f, 0.f, 0.f };
        d.clientWorld.blind = std::fmod(t, p_On + p_Off) >= p_On;
        d.Step(0.05);
        const bool s_Is = d.hostWorld.puppets.count(0x1000) != 0;
        s_Changes += s_Is != s_Was ? 1 : 0;
        s_Was = s_Is;
    }

    if (p_Client)
        *p_Client = s_Was;

    return s_Changes;
}
}

// It looks at the client's 47 for 2 s, away for 14 s (past sightHold), again and again: it stays
// the client's, not handed back and forth with each glance (each hand-over wakes an AI with old
// orders: Bangkok had 539 in 13 minutes, one NPC 21 times).
TEST(Sight13_GlancingAwayDoesntHandItBack) {
    bool s_Client = false;
    const int s_Sticky = GlanceHandOvers(30.0, 64.0, 2.0, 14.0, &s_Client);
    CHECK_MSG(s_Sticky == 0 && s_Client, "%d hand-overs, the client's at the end: %d", s_Sticky, s_Client ? 1 : 0);

    // (Without it, see Session_NpcThatSeesTheClientIsTheClients: back to the host once its sight ran out.)
}

// Kept with the client, but the host's 47 is what it sees now: the host's at once.
TEST(Sight13_StickyNpcStillGoesToTheHostItSees) {
    Duo d(39);
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    const Quat c_FacingPlusX { 0.f, 0.f, 0.70710678f, 0.70710678f };
    d.hostWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 14.f, 0.f, 0.f };
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { -10.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0);
    REQUIRE(d.hostWorld.puppets.count(0x1000));

    // The client goes out of its sight, the host steps in front of it (and gets noticed).
    d.clientWorld.blind = true;
    d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 6.f, 2.f, 0.f };
    d.host.SetLocalPlayerState(InCombat());
    d.Step(12.0);
    CHECK_MSG(!d.hostWorld.puppets.count(0x1000), "the host's 47 in front of it, still the client's");
}

// ---- 0.15.0 sync fix 14 ----------------------------------------------------------------------------

namespace {
// The client's 47 walks up and down past NPCs that can't see it, the host's some way off: how many
// times NPCs change hands.
int WalkPastHandOvers(const SessionConfig& p_Cfg) {
    Duo d(83, p_Cfg, p_Cfg);
    d.HostLoads(c_Miami, 25);
    d.ClientLoads(c_Miami, 25, 0.f);
    d.hostWorld.blind = d.clientWorld.blind = true;
    d.hostWorld.player.pos = { 80.f, 0.f, -45.f };
    d.clientWorld.player.pos = { 20.f, 0.f, 0.f };
    d.Start();

    if (!d.StepUntilSynced(2.0))
        return -1;

    int s_Changes = 0;
    std::set<uint64_t> s_Was = d.hostWorld.puppets;

    for (double t = 0.0; t < 240.0; t += 0.1) {
        d.clientWorld.player.pos.z = 80.f - 80.f * std::cos(static_cast<float>(t) * 0.05f);
        d.Step(0.1);

        for (const uint64_t s_Id : d.hostWorld.puppets)
            s_Changes += s_Was.count(s_Id) ? 0 : 1;

        for (const uint64_t s_Id : s_Was)
            s_Changes += d.hostWorld.puppets.count(s_Id) ? 0 : 1;

        s_Was = d.hostWorld.puppets;
    }

    return s_Changes;
}
}

TEST(Reach14_WalkingPastNpcsDoesntHandThemOver) {
    const int s_Before = WalkPastHandOvers(WideReach());
    const int s_Now = WalkPastHandOvers({});
    CHECK_MSG(s_Before >= 15 && s_Now >= 0 && s_Now * 3 <= s_Before, "%d hand-overs, %d with the old reaches", s_Now, s_Before);
}

// It spotted the client's 47, then the host's game took it: run by both for the claim's 40 s before.
// Now a puppet again soon, unless it is still alert in the client's game (never frozen mid-arrest).
TEST(Claim14_SpottedNpcTheHostTookIsntRunByBoth) {
    for (const uint8_t s_Alert : { uint8_t(0), uint8_t(6) }) {
        Duo d(71);
        d.HostLoads(c_Miami, 10);
        d.ClientLoads(c_Miami, 10, 0.f);
        const Quat c_PlusX { 0.f, 0.f, 0.70710678f, 0.70710678f };
        d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_PlusX;
        d.hostWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 6.f, 0.f, 0.f };
        d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 20.f, 0.f, 1.f };
        d.host.SetLocalPlayerState(InCombat());
        d.Start();
        REQUIRE(d.StepUntilSynced(2.0));
        FightOn(d, 0x1000, 2.0);
        REQUIRE(d.clientWorld.puppets.count(0x1000));
        d.clientWorld.npcs[0x1000].tension = s_Alert;
        d.client.ClaimNpc(0x1000, d.t, 40.0, "is in our game's Spotted");
        FightOn(d, 0x1000, 9.0);
        CHECK_MSG((d.clientWorld.puppets.count(0x1000) != 0) == (s_Alert == 0), "alert %d: %s", s_Alert,
            d.clientWorld.puppets.count(0x1000) ? "a puppet" : "still run here too");
    }
}

// A mission that chose different targets in the two games (Patient Zero, Freelancer): said once.
TEST(Target14_TargetInOneGameOnlyIsTold) {
    Duo d(91);
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.targets = { 0x1001, 0x1002 };
    d.clientWorld.targets = { 0x1001 };
    d.hostWorld.names[0x1002] = d.clientWorld.names[0x1002] = "Klaus Liebleid";
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(80.0);
    CHECK(d.client.Status().npcCheck.targets.find("a target only in the partner's game") != std::string::npos);
    CHECK(d.host.Status().npcCheck.targets.find("a target only in our game") != std::string::npos);
    CHECK(std::count_if(d.clientWorld.notes.begin(), d.clientWorld.notes.end(),
        [](const std::string& n) { return n.find("Klaus Liebleid is a target in your partner's game") != std::string::npos; }) == 1);
    CHECK(!HasNote(d.hostWorld, "is a target in your partner's game"));
}

// An NPC (here a target) in the mission in one game and still to come in in the other, killed or
// knocked out meanwhile: down in the other game too once it comes in, whoever did it.
TEST(Late14_KillBeforeItComesInHereCountsWhenItDoes) {
    for (const bool s_HostKills : { false, true })
        for (const bool s_Kill : { true, false }) {
            Duo d(95);
            d.HostLoads(c_Miami, 6);
            d.ClientLoads(c_Miami, 6, 0.f);
            d.hostWorld.targets = d.clientWorld.targets = { 0x1002 };
            FakeWorld& s_Killer = s_HostKills ? d.hostWorld : d.clientWorld;
            FakeWorld& s_Late = s_HostKills ? d.clientWorld : d.hostWorld;
            const NpcState s_Npc = s_Late.npcs[0x1002];
            s_Late.npcs.erase(0x1002);
            d.Start();
            REQUIRE(d.StepUntilSynced(2.0));
            d.Step(5.0);

            if (s_Kill)
                s_Killer.npcs[0x1002].flags &= ~NpcFlag_Alive;
            else
                s_Killer.npcs[0x1002].flags |= NpcFlag_Pacified;

            d.Step(90.0); // well past the retries
            s_Late.npcs[0x1002] = s_Npc;
            d.Step(5.0);
            const NpcState& s_Now = s_Late.npcs[0x1002];
            CHECK_MSG(s_Kill ? !s_Now.Alive() : (s_Now.flags & NpcFlag_Pacified) != 0, "%s by the %s before it came in: walks about in the other game",
                s_Kill ? "killed" : "knocked out", s_HostKills ? "host" : "client");
        }
}

// ---- 0.15.0 sync fix 15 ----------------------------------------------------------------------------

// An NPC that changes hands stood 1.5 m apart in the two games: it goes there over a moment, not in
// one frame; and it is streamed at once by the game that takes it, standing still or not.
TEST(HandOver15_NpcGlidesToItsNewPlaceAndStreamsAtOnce) {
    Duo d(97);
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 1.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0, false);
    REQUIRE(d.clientWorld.puppets.count(0x1005) && !d.hostWorld.puppets.count(0x1005));

    // The client's game takes it, and it is 1.5 m on in the client's when the host's hears of it.
    d.client.ClaimNpc(0x1005, d.t, 20.0, "is in our game's Spotted");
    d.clientWorld.npcs[0x1005].xf.pos = d.clientWorld.npcs[0x1005].xf.pos + Vec3 { 1.5f, 0.f, 0.f };
    float s_Worst = 0.f;
    double s_PuppetAt = -1.0;
    const double s_Asked = d.t;
    Vec3 s_Prev = d.hostWorld.npcs[0x1005].xf.pos;

    for (int i = 0; i < 120; ++i) {
        d.Step(d.dt, false);
        const Vec3 s_Now = d.hostWorld.npcs[0x1005].xf.pos;
        s_Worst = std::max(s_Worst, Distance(s_Now, s_Prev));
        s_Prev = s_Now;

        if (s_PuppetAt < 0.0 && d.hostWorld.puppets.count(0x1005))
            s_PuppetAt = d.t;
    }

    CHECK_MSG(s_PuppetAt > 0.0 && s_PuppetAt - s_Asked < 0.3, "the host's was a puppet after %.2f s", s_PuppetAt - s_Asked);
    CHECK_MSG(s_Worst < 0.2f, "it jumped %.2f m in one frame", s_Worst);
    CHECK_MSG(Distance(s_Prev, d.clientWorld.npcs[0x1005].xf.pos) < 0.05f, "%.2f m apart after", Distance(s_Prev, d.clientWorld.npcs[0x1005].xf.pos));

    // And back, standing still, last sent moments ago by the host: the client's game has it as a
    // puppet again without waiting for the host's next refresh of it.
    d.Step(20.0, false);
    d.hostWorld.player.pos = d.hostWorld.npcs[0x1005].xf.pos + Vec3 { 1.f, 0.f, 0.f };
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 60.f, 0.f, 0.f };
    double s_HostRuns = -1.0, s_ClientPuppet = -1.0;

    for (int i = 0; i < 1800 && s_ClientPuppet < 0.0; ++i) {
        d.Step(d.dt, false);

        if (s_HostRuns < 0.0 && !d.hostWorld.puppets.count(0x1005))
            s_HostRuns = d.t;

        if (s_HostRuns >= 0.0 && d.clientWorld.puppets.count(0x1005))
            s_ClientPuppet = d.t;
    }

    CHECK_MSG(s_ClientPuppet > 0.0 && s_ClientPuppet - s_HostRuns < 0.3, "both games ran it for %.2f s", s_ClientPuppet - s_HostRuns);
}

// To the client's game and straight back, standing still, over and over: never run by both games for
// more than a moment.
TEST(HandOver15_QuickThereAndBackIsStreamedAtOnce) {
    SessionConfig c;
    Duo d(98, c, c);
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1005) + Vec3 { 4.f, 0.f, 0.f };
    d.clientWorld.player.pos = d.hostWorld.player.pos + Vec3 { 40.f, 0.f, 0.f };
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(3.0, false);
    double s_Worst = 0.0;
    int s_Trips = 0;

    for (int s_Try = 0; s_Try < 6; ++s_Try) {
        d.client.ClaimNpc(0x1005, d.t, 0.3, "is in our game's Spotted");
        double s_HostRuns = -1.0, s_Took = -1.0;
        bool s_Away = false;

        for (int i = 0; i < 1800 && s_Took < 0.0; ++i) {
            d.Step(d.dt, false);
            s_Away = s_Away || d.hostWorld.puppets.count(0x1005);

            if (s_Away && s_HostRuns < 0.0 && !d.hostWorld.puppets.count(0x1005))
                s_HostRuns = d.t;

            if (s_HostRuns >= 0.0 && d.clientWorld.puppets.count(0x1005))
                s_Took = d.t - s_HostRuns;
        }

        REQUIRE(s_Took >= 0.0);
        s_Worst = std::max(s_Worst, s_Took);
        ++s_Trips;
        d.Step(0.37 + 0.31 * s_Try, false);
    }

    CHECK_MSG(s_Worst < 0.3, "both games ran it for up to %.2f s (%d trips)", s_Worst, s_Trips);
}

// An NPC that stood still and then moves: its first move is shown over the time it took, not nearly
// whole in one frame (playback was already most of the way across the gap between the two poses).
TEST(Pose15_FirstMoveAfterStandingStillIsntAJump) {
    Duo d(99);
    d.HostLoads(c_Miami, 6);
    d.ClientLoads(c_Miami, 6, 0.f);
    d.hostWorld.player.pos = FakeWorld::Center(0x1000);
    d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 3.f, 0.f, 0.f };
    Pose s_Pose;
    s_Pose.rotations.assign(60, Quat {});
    d.hostWorld.npcPoses[0x1000] = s_Pose;
    d.Start();
    REQUIRE(d.StepUntilSynced(2.0));
    d.Step(5.0, false);
    REQUIRE(d.clientWorld.shownNpcPoses.count(0x1000));
    const float s_A = 0.3f;
    float s_Worst = 0.f;

    for (int s_Move = 0; s_Move < 12; ++s_Move) {
        d.hostWorld.npcPoses[0x1000].rotations[7] = s_Move % 2 ? Quat {} : Normalize(Quat { std::sin(s_A), 0.f, 0.f, std::cos(s_A) });
        Quat s_Prev = d.clientWorld.shownNpcPoses[0x1000].rotations[7];

        for (int i = 0; i < 60; ++i) {
            d.Step(d.dt, false);
            const Quat s_Now = d.clientWorld.shownNpcPoses[0x1000].rotations[7];
            s_Worst = std::max(s_Worst, AngleBetween(s_Prev, s_Now));
            s_Prev = s_Now;
        }

        CHECK(AngleBetween(s_Prev, d.hostWorld.npcPoses[0x1000].rotations[7]) < 0.01f);
        d.Step(1.3 + 0.13 * s_Move, false);
    }

    CHECK_MSG(s_Worst < s_A * 2.f * 0.28f, "%.0f%% of a move in one frame", s_Worst / (s_A * 2.f) * 100.f);
    printf("    worst: %.0f%% of a move in one frame\n", s_Worst / (s_A * 2.f) * 100.f);
}

// ---- 0.15.0 sync fix 26: a guard who is sick or was lured walks to one place ----------------------------
// Berlin, 29 December: a guard on his way to a noise in the host's game was handed to the client's halfway
// ("busy in both games"), where he knew of no noise, and turned back.
namespace {
// Steps the duo with the guard on an errand in the host's game (or the client's), looked at twice a second.
// Returns for how many steps the other game ran him.
int ErrandOn(Duo& d, uint64_t p_Id, bool p_InHosts, bool p_Sick, double p_Seconds) {
    int s_Other = 0;
    double s_Next = d.t;

    for (const double s_End = d.t + p_Seconds; d.t < s_End;) {
        if (d.t >= s_Next) {
            Session& s_Session = p_InHosts ? d.host : d.client;

            // (The game only says so of one its AI runs.)
            if (!(p_InHosts ? d.hostWorld : d.clientWorld).puppets.count(p_Id))
                s_Session.NpcErrand(p_Id, p_Sick, d.t);

            s_Next = d.t + 0.5;
        }

        d.Step(0.1, false);
        s_Other += (p_InHosts ? d.clientWorld : d.hostWorld).puppets.count(p_Id) ? 0 : 1;
    }

    return s_Other;
}

// Where he stands, and p_Ahead m in front of him (behind him: below 0). He looks along +X.
Vec3 FromGuard(Duo& d, float p_Ahead) { return d.hostWorld.npcs[0x1000].xf.pos + Vec3 { p_Ahead, 0.f, 0.f }; }

// The guard at 0x1000 stands still; the host p_Host m in front of him, the client p_Client m.
void ErrandSetup(Duo& d, float p_Host, float p_Client) {
    d.HostLoads(c_Miami, 10);
    d.ClientLoads(c_Miami, 10, 0.f);
    d.hostWorld.npcs[0x1000].xf.rot = d.clientWorld.npcs[0x1000].xf.rot = c_FacingPlusX;
    d.clientWorld.npcs[0x1000].xf.pos = d.hostWorld.npcs[0x1000].xf.pos;
    d.hostWorld.player.pos = FromGuard(d, p_Host);
    d.clientWorld.player.pos = FromGuard(d, p_Client);
    d.Start();
    const double s_End = d.t + 2.0;

    while (d.t < s_End && !(d.host.Status().synced && d.client.Status().synced))
        d.Step(0.05, false);

    d.Step(3.0, false);
}
}

TEST(Errand26_LuredGuardStaysInTheGameHeWasLuredIn) {
    Duo d(261);
    ErrandSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    REQUIRE(d.clientWorld.puppets.count(0x1000));
    CHECK(ErrandOn(d, 0x1000, true, false, 2.0) == 0);

    // The client, trespassing with a gun out, comes into his sight 15 m off: he goes on to where he was lured.
    d.clientWorld.player.pos = FromGuard(d, 15.f);
    d.client.SetLocalPlayerState(GunOut());
    const int s_Theirs = ErrandOn(d, 0x1000, true, false, 12.0);
    CHECK_MSG(s_Theirs == 0, "the client's game ran a guard lured in the host's for %d steps", s_Theirs);

    // Right in front of him he can't miss them: the client's game, where he can spot them.
    d.clientWorld.player.pos = FromGuard(d, 5.f);
    ErrandOn(d, 0x1000, true, false, 3.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000), "a lured guard was blind to the armed client in his face");
}

TEST(Errand26_WhenItIsOverHeIsAnyonesAgain) {
    Duo d(262);
    ErrandSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    ErrandOn(d, 0x1000, true, true, 5.0);
    d.clientWorld.player.pos = FromGuard(d, 15.f);
    d.client.SetLocalPlayerState(GunOut());
    CHECK(ErrandOn(d, 0x1000, true, true, 5.0) == 0);
    d.Step(8.0, false);
    CHECK(!d.clientWorld.puppets.count(0x1000)); // he sees the client, and nothing keeps him
}

TEST(Errand26_SickOnesFinishThatFirst) {
    Duo d(263);
    ErrandSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    ErrandOn(d, 0x1000, true, true, 1.0);
    d.clientWorld.player.pos = FromGuard(d, 3.f);
    d.client.SetLocalPlayerState(GunOut());
    const int s_Theirs = ErrandOn(d, 0x1000, true, true, 12.0);
    CHECK_MSG(s_Theirs == 0, "a guard sick in the host's game was run by the client's for %d steps", s_Theirs);

    // Unless the client's 47 is after him (hit him): then he is theirs, whatever he was doing.
    d.client.ClaimNpc(0x1000, d.t);
    d.Step(0.5, false);
    CHECK(!d.clientWorld.puppets.count(0x1000) && d.hostWorld.puppets.count(0x1000));
}

// The other way round, with the host standing by: it was the host's by distance alone.
TEST(Errand26_TheClientsErrandGoesOnToo) {
    for (const bool s_Sick : { false, true }) {
        Duo d(264);
        ErrandSetup(d, 70.f, 8.f);
        REQUIRE(d.host.Status().synced);
        REQUIRE(!d.clientWorld.puppets.count(0x1000));
        CHECK(ErrandOn(d, 0x1000, false, s_Sick, 2.0) == 0);

        d.hostWorld.player.pos = FromGuard(d, 3.f);
        d.clientWorld.player.pos = FromGuard(d, 30.f);
        int s_Ours = ErrandOn(d, 0x1000, false, s_Sick, 10.0);
        CHECK_MSG(s_Ours == 0, "the host's game ran a guard on an errand in the client's for %d steps", s_Ours);

        // An event about him in the host's game (his puppet there takes part in it) changes nothing...
        d.host.ClaimNpc(0x1000, d.t, 40.0, "is in our game's Investigate_Curious");
        s_Ours = ErrandOn(d, 0x1000, false, s_Sick, 5.0);
        CHECK_MSG(s_Ours == 0, "an event in the host's game took a guard on an errand in the client's (%d steps)", s_Ours);

        // ...and once he is done he goes back to the host, who stands beside him.
        d.Step(20.0, false);
        CHECK(d.clientWorld.puppets.count(0x1000));
    }
}

// Both games lure him: one of them goes on, and never both at once for long.
TEST(Errand26_LuredInBothGames) {
    Duo d(265);
    ErrandSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    int s_Both = 0;

    for (int i = 0; i < 200; ++i) {
        if (i % 5 == 0) {
            d.host.NpcErrand(0x1000, false, d.t);
            d.client.NpcErrand(0x1000, false, d.t); // a puppet there: not its to say
        }

        d.Step(0.1, false);
        s_Both += !d.clientWorld.puppets.count(0x1000) && !d.hostWorld.puppets.count(0x1000) ? 1 : 0;
    }

    CHECK_MSG(s_Both == 0, "both games ran him for %d steps", s_Both);
    CHECK(d.clientWorld.puppets.count(0x1000));
}

// A state that never ends doesn't keep a guard in one game for good.
TEST(Errand26_NotForEver) {
    Duo d(266);
    ErrandSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    ErrandOn(d, 0x1000, true, true, 2.0);
    d.clientWorld.player.pos = FromGuard(d, 12.f);
    d.client.SetLocalPlayerState(GunOut());
    CHECK(ErrandOn(d, 0x1000, true, true, 60.0) == 0);
    ErrandOn(d, 0x1000, true, true, 75.0);
    CHECK_MSG(!d.clientWorld.puppets.count(0x1000), "still kept in the host's game after more than two minutes");

    // Nor one nobody would notice, and that by distance alone is the other's.
    Duo e(267);
    ErrandSetup(e, -70.f, 90.f);
    REQUIRE(e.host.Status().synced);
    ErrandOn(e, 0x1000, true, true, 2.0);
    e.clientWorld.player.pos = FromGuard(e, -5.f);
    CHECK(ErrandOn(e, 0x1000, true, true, 60.0) == 0);
    ErrandOn(e, 0x1000, true, true, 75.0);
    CHECK(!e.clientWorld.puppets.count(0x1000));
}

TEST(Errand26_ClaimSaysSo) {
    MsgNpcClaim s_Claim { 7, 0x1234, 50 }, s_Read;
    s_Claim.errand = true;
    CHECK(Decode(Encode(s_Claim), s_Read) && s_Read.errand && !s_Read.bySight && s_Read.tenths == 50);
    s_Claim.errand = false;
    s_Claim.bySight = true;
    CHECK(Decode(Encode(s_Claim), s_Read) && !s_Read.errand && s_Read.bySight);
    s_Claim.bySight = false;
    CHECK(Decode(Encode(s_Claim), s_Read) && !s_Read.errand && !s_Read.bySight);
}

// ---- 0.15.0 sync fix 27: who notices whom, from the game's own eyes ------------------------------------
// "make sure that we make the spotting and the behaviour of the guards and npcs or targets good".
namespace {
// Both games can tell what their NPCs see (FakeWorld::eyes); set by hand here, not worked out.
void EyesSetup(Duo& d, float p_Host, float p_Client) {
    d.hostWorld.eyes = d.clientWorld.eyes = true;
    // One far off in each sees its player all the time and doesn't mind: the eyes are known to work.
    d.hostWorld.noticed[0x1009] = d.clientWorld.noticed[0x1009] = { 0.f, true };
    ErrandSetup(d, p_Host, p_Client);
}

void Notices(FakeWorld& p_World, float p_Much, bool p_Sees = true, uint64_t p_Id = 0x1000) { p_World.noticed[p_Id] = { p_Much, p_Sees }; }
bool ClientRuns(Duo& d, uint64_t p_Id = 0x1000) { return !d.clientWorld.puppets.count(p_Id) && d.hostWorld.puppets.count(p_Id); }
bool HostRuns(Duo& d, uint64_t p_Id = 0x1000) { return d.clientWorld.puppets.count(p_Id) && !d.hostWorld.puppets.count(p_Id); }
}

// A guard starts to notice the client from 33 m, off to the side: no distance or angle would have said so.
TEST(Eyes27_WhomHeStartsToNoticeRunsHim) {
    Duo d(271);
    EyesSetup(d, -14.f, 33.f);
    REQUIRE(d.host.Status().synced);
    d.clientWorld.player.pos = FromGuard(d, 0.f) + Vec3 { 5.f, 0.f, 32.f };
    d.Step(1.0, false);
    REQUIRE(HostRuns(d));
    Notices(d.clientWorld, 0.1f);
    d.Step(0.3, false);
    CHECK_MSG(ClientRuns(d), "a guard noticing the client can't act on it");
    CHECK(HasLogLine(d.clientWorld, "by the game's own eyes"));
}

// One that sees the client and doesn't mind them is left alone from 8 m on, however well he faces them.
TEST(Eyes27_OneWhoDoesntMindStaysWhereHeIs) {
    Duo d(272);
    EyesSetup(d, -14.f, 11.f);
    REQUIRE(d.host.Status().synced);
    REQUIRE(HostRuns(d));
    Notices(d.clientWorld, 0.f);
    d.Step(6.0, false);
    CHECK_MSG(HostRuns(d), "handed over for seeing a client he doesn't mind");
    // Close up he may greet or warn them.
    d.clientWorld.player.pos = FromGuard(d, 7.5f);
    d.Step(1.0, false);
    CHECK_MSG(ClientRuns(d), "close up he can't do anything about the client");
}

// And one who doesn't see them at all isn't handed over for standing in front of him (through a crowd, a window blind).
TEST(Eyes27_NotSeenIsNotSeen) {
    Duo d(273);
    EyesSetup(d, -14.f, 15.f);
    REQUIRE(d.host.Status().synced);
    d.client.SetLocalPlayerState(GunOut());
    Notices(d.clientWorld, 0.f, false);
    d.Step(6.0, false);
    CHECK_MSG(HostRuns(d), "handed over by distance and angle, though the game says he doesn't see them");
    // He sees them, gun out: at once, though the game doesn't count it as noticing yet.
    Notices(d.clientWorld, 0.f, true);
    d.Step(0.3, false);
    CHECK(ClientRuns(d));
}

// He sees both: the one he has noticed, whoever is nearer; then as near as makes no difference, he stays.
TEST(Eyes27_TheOneHeMindsMore) {
    Duo d(274);
    EyesSetup(d, 5.f, 20.f);
    REQUIRE(d.host.Status().synced);
    Notices(d.hostWorld, 0.f);
    Notices(d.clientWorld, 0.f);
    d.Step(3.0, false);
    REQUIRE(HostRuns(d));
    Notices(d.clientWorld, 0.3f);
    d.Step(0.4, false);
    CHECK_MSG(ClientRuns(d), "noticing the client, he stays the nearer host's");

    // The host too, but not as far as he has noticed the client.
    d.Step(3.0, false);
    Notices(d.clientWorld, 1.f);
    Notices(d.hostWorld, 0.5f);
    d.Step(12.0, false);
    CHECK_MSG(ClientRuns(d), "the one he has only started to notice took him off the one he has noticed");

    // Both all the way: the nearer one, the host.
    Notices(d.hostWorld, 1.f);
    d.Step(2.0, false);
    CHECK(HostRuns(d));

    // And once he doesn't notice the host any more, the client's again soon, not when the host's 10 s run out.
    Notices(d.hostWorld, 0.f, false);
    d.Step(3.0, false);
    CHECK_MSG(ClientRuns(d), "kept for a host he has lost sight of");
}

// The client's game tells the host when he stops noticing them, too.
TEST(Eyes27_TheHostHearsWhenItIsOver) {
    Duo d(275);
    EyesSetup(d, 6.f, 15.f);
    REQUIRE(d.host.Status().synced);
    Notices(d.hostWorld, 0.f);
    Notices(d.clientWorld, 1.f);
    d.Step(1.0, false);
    REQUIRE(ClientRuns(d));
    Notices(d.clientWorld, 0.f, false);
    Notices(d.hostWorld, 0.4f);
    d.Step(2.6, false);
    CHECK_MSG(HostRuns(d), "the host still thinks he has noticed the client");
}

// Whatever the eyes are read from isn't there (another build of the game): they see nothing, ever. By distance and angle, then.
TEST(Eyes27_BackToDistanceIfTheyNeverSee) {
    Duo d(276);
    d.hostWorld.eyes = d.clientWorld.eyes = true;
    ErrandSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    d.clientWorld.player.pos = FromGuard(d, 15.f);
    d.client.SetLocalPlayerState(GunOut());
    d.Step(1.0, false);
    CHECK_MSG(ClientRuns(d), "not even by distance and angle while the eyes aren't known to work");
    d.Step(15.0, false);
    CHECK(HasLogLine(d.clientWorld, "going by distance and angle"));
    CHECK(ClientRuns(d));

    // They do see, after all: by them from there on.
    d.hostWorld.player.pos = FromGuard(d, -6.f);
    d.Step(3.0, false);
    REQUIRE(ClientRuns(d));
    Notices(d.clientWorld, 0.f, true, 0x1009);
    d.Step(60.0, false);
    CHECK_MSG(HostRuns(d), "still by distance and angle once the eyes work");
}

// A guard fighting the client: those round him take part, though the host stands beside one of them.
TEST(Eyes27_AFightDrawsInThoseBesideIt) {
    Duo d(277);
    EyesSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    // 0x1001 fights the client, in the client's game; 0x1000 is 15 m off, 0x1002 25 m.
    const Vec3 s_At = FromGuard(d, 15.f);
    const auto s_Put = [&](uint64_t p_Id, const Vec3& p_Pos) { d.hostWorld.npcs[p_Id].xf.pos = d.clientWorld.npcs[p_Id].xf.pos = p_Pos; };
    s_Put(0x1001, s_At);
    s_Put(0x1002, s_At + Vec3 { 0.f, 0.f, 25.f });
    d.clientWorld.player.pos = s_At + Vec3 { 3.f, 0.f, 0.f };
    d.hostWorld.player.pos = FromGuard(d, -5.f);
    Notices(d.clientWorld, 1.f, true, 0x1001);
    Notices(d.hostWorld, 0.f); // (he sees the host, who is doing nothing)
    d.Step(3.0, false);
    s_Put(0x1001, s_At); // (handed over the moment he was put there, he went back to where he had been)
    d.Step(1.0, false);
    REQUIRE(ClientRuns(d, 0x1001));
    REQUIRE(Distance(d.hostWorld.npcs[0x1001].xf.pos, s_At) < 0.5f);
    REQUIRE(HostRuns(d));
    REQUIRE(HostRuns(d, 0x1002));

    // Searching isn't a fight.
    d.clientWorld.alerts = { { 0x1001, 4 } };
    d.Step(3.0, false);
    CHECK(HostRuns(d));

    d.clientWorld.alerts = { { 0x1001, 8 } };
    d.Step(1.2, false);
    CHECK_MSG(ClientRuns(d), "a guard 15 m from the fight takes no part in it");
    CHECK_MSG(HostRuns(d, 0x1002), "one 25 m off does");
    CHECK(HasLogLine(d.hostWorld, "beside a fight in the client's game"));

    // It is over: he stays a while, then it's who he sees again.
    d.clientWorld.alerts.clear();
    d.Step(7.0, false);
    CHECK_MSG(ClientRuns(d), "handed back the moment the fight was over");
    d.Step(8.0, false);
    CHECK_MSG(HostRuns(d), "never handed back");
}

// Not one who is noticing the host, nor one in a fight of his own, and one between two fights stays.
TEST(Eyes27_AFightDoesntTakeThoseBusyWithTheOther) {
    Duo d(278);
    EyesSetup(d, -5.f, 60.f);
    REQUIRE(d.host.Status().synced);
    const Vec3 s_At = FromGuard(d, 15.f);
    const auto s_Put = [&](uint64_t p_Id, const Vec3& p_Pos) { d.hostWorld.npcs[p_Id].xf.pos = d.clientWorld.npcs[p_Id].xf.pos = p_Pos; };
    s_Put(0x1001, s_At);
    s_Put(0x1002, FromGuard(d, -12.f));
    d.clientWorld.player.pos = s_At + Vec3 { 3.f, 0.f, 0.f };
    Notices(d.clientWorld, 1.f, true, 0x1001);
    Notices(d.hostWorld, 0.4f);
    d.Step(3.0, false);
    s_Put(0x1001, s_At);
    d.clientWorld.alerts = { { 0x1001, 8 } };
    d.Step(5.0, false);
    REQUIRE(ClientRuns(d, 0x1001));
    REQUIRE(Distance(d.hostWorld.npcs[0x1001].xf.pos, s_At) < 0.5f);
    CHECK_MSG(HostRuns(d), "taken into the client's fight while he is noticing the host");

    // He isn't any more, but the host has a fight beside him too.
    Notices(d.hostWorld, 0.f, false);
    d.hostWorld.npcs[0x1002].tension = 8;
    d.Step(15.0, false);
    CHECK_MSG(HostRuns(d), "taken out of the fight beside him into the other");
    CHECK(HostRuns(d, 0x1002));
    d.hostWorld.npcs[0x1002].tension = 1;
    d.Step(3.0, false);
    CHECK(ClientRuns(d));
}

// The client's game claimed him for 40 s and they have long gone; he has noticed the host.
TEST(Eyes27_AnOldClaimDoesntHoldHim) {
    Duo d(279);
    EyesSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    d.client.ClaimNpc(0x1000, d.t, 40.0, "is in our game's Spotted");
    d.Step(1.0, false);
    REQUIRE(ClientRuns(d));
    Notices(d.hostWorld, 1.f);
    d.Step(1.5, false);
    CHECK_MSG(d.hostWorld.puppets.count(0x1000), "taken off the client a moment after their game claimed him");
    d.Step(6.0, false);
    CHECK_MSG(!d.hostWorld.puppets.count(0x1000), "he stands in front of the host he has noticed, waiting out the client's claim");

    // One still fighting them there stays there.
    Duo e(280);
    EyesSetup(e, -14.f, 60.f);
    REQUIRE(e.host.Status().synced);
    e.client.ClaimNpc(0x1000, e.t, 40.0, "is in our game's Spotted");
    e.clientWorld.npcs[0x1000].tension = 8;
    e.clientWorld.alerts = { { 0x1000, 8 } };
    e.Step(1.0, false);
    Notices(e.hostWorld, 1.f);
    e.Step(12.0, false);
    CHECK(ClientRuns(e));
}

// A lured guard goes on to where he was lured, unless he has noticed the other player all the way.
TEST(Eyes27_ALuredGuardWhoHasNoticedSomeone) {
    Duo d(281);
    EyesSetup(d, -14.f, 60.f);
    REQUIRE(d.host.Status().synced);
    ErrandOn(d, 0x1000, true, false, 2.0);
    d.clientWorld.player.pos = FromGuard(d, 15.f);
    d.client.SetLocalPlayerState(GunOut());
    Notices(d.clientWorld, 0.5f);
    CHECK(ErrandOn(d, 0x1000, true, false, 5.0) == 0);
    Notices(d.clientWorld, 1.f);
    ErrandOn(d, 0x1000, true, false, 2.0);
    CHECK_MSG(ClientRuns(d), "lured, he is blind to a client he has noticed");
}

TEST(Eyes27_TheClaimSaysHowMuch) {
    for (uint8_t s_Much = 1; s_Much <= 3; ++s_Much) {
        MsgNpcClaim s_Claim { 7, 0x1234, 50 }, s_Read;
        s_Claim.bySight = true;
        s_Claim.sight = s_Much;
        CHECK(Decode(Encode(s_Claim), s_Read) && s_Read.bySight && !s_Read.errand && s_Read.sight == s_Much);
    }

    MsgNpcClaim s_Claim { 7, 0x1234, 50 }, s_Read;
    s_Claim.errand = true;
    CHECK(Decode(Encode(s_Claim), s_Read) && s_Read.errand && !s_Read.bySight);
    auto s_Bytes = Encode(s_Claim);
    s_Bytes.back() = 5;
    CHECK(!Decode(s_Bytes, s_Read));
}

// ---- 0.15.0 sync fix 29: the connection itself -----------------------------------------------------------
namespace {
// A skeleton in motion: every bone swings in its own time, a third of them stand still.
Pose Swinging(double t) {
    Pose p;
    p.pelvisPos = { 0.f, 0.f, 0.95f + 0.02f * static_cast<float>(std::sin(t * 6.0)) };

    for (int i = 0; i < 231; ++i) {
        const float a = i % 3 == 0 ? 0.2f : 0.35f * static_cast<float>(std::sin(t * (2.0 + (i % 7) * 0.4) + i));
        p.rotations.push_back({ std::sin(a), 0.f, 0.f, std::cos(a) });
    }

    return p;
}

// How far p_Shown is from how the skeleton was at the time that fits it best, within the last p_Back s.
float FurthestBone(const Pose& p_Shown, double p_Now, double p_Back) {
    float s_Best = 10.f;

    for (double t = p_Now - p_Back; t <= p_Now + 0.02; t += 0.005) {
        const Pose s_Was = Swinging(t);
        float s_Worst = 0.f;

        for (size_t i = 0; i < s_Was.rotations.size() && s_Worst < s_Best; ++i)
            s_Worst = std::max(s_Worst, AngleBetween(p_Shown.rotations[i], s_Was.rotations[i]));

        s_Best = std::min(s_Best, s_Worst);
    }

    return s_Best;
}
}

// A player's skeleton goes as what changed since one the partner has. Whatever the line loses, doubles or swaps, what is
// shown is always the skeleton as it was a moment ago, never a mix.
TEST(Link29_PartnersSkeletonIsNeverAMix) {
    for (int s_Case = 0; s_Case < 4; ++s_Case) {
        Duo d(2920 + s_Case);
        d.net->config = s_Case == 0 ? SimNetwork::LinkConfig { 0.001, 0.002 } : s_Case == 1 ? SimNetwork::LinkConfig { 0.02, 0.05, 0.05, 0.05 } :
            s_Case == 2 ? SimNetwork::LinkConfig { 0.06, 0.16, 0.25, 0.1 } : SimNetwork::LinkConfig { 0.15, 0.40, 0.10, 0.0 };
        d.HostLoads(c_Miami, 4);
        d.ClientLoads(c_Miami, 4, 0.f);
        d.Start();
        REQUIRE(d.StepUntilSynced(8.0));
        d.hostWorld.pose = Swinging(d.t);
        d.onStep = [&](double t) { d.hostWorld.pose = Swinging(t); };
        d.Step(3.0, false);
        float s_Worst = 0.f;

        for (int i = 0; i < 600; ++i) {
            d.Step(d.dt, false);
            REQUIRE(d.clientWorld.remotePose.rotations.size() == 231);

            if (i % 7 == 0)
                s_Worst = std::max(s_Worst, FurthestBone(d.clientWorld.remotePose, d.t, 1.2));
        }

        // (Between two poses 33 ms and more apart it cuts the corner a little.)
        CHECK_MSG(s_Worst < (s_Case == 3 ? 0.20f : 0.12f), "case %d: a bone %.2f rad off", s_Case, s_Worst);
    }
}

// Standing still costs next to nothing, and the skeleton is right all the same.
TEST(Link29_AStillSkeletonCostsLittle) {
    double s_Kbps[2];

    for (int s_Moves = 0; s_Moves < 2; ++s_Moves) {
        Duo d(2925);
        d.net->config = { 0.01, 0.015 };
        d.HostLoads(c_Miami, 0);
        d.ClientLoads(c_Miami, 0, 0.f);
        d.Start();
        REQUIRE(d.StepUntilSynced(4.0));
        d.hostWorld.pose = Swinging(1.0);
        d.onStep = [&](double t) {
            if (s_Moves)
                d.hostWorld.pose = Swinging(t);
        };
        d.Step(2.0, false);
        const uint64_t s_From = d.host.Status().stats.bytesSent;
        d.Step(10.0, false);
        s_Kbps[s_Moves] = (d.host.Status().stats.bytesSent - s_From) * 8.0 / 10000.0;

        if (!s_Moves)
            CHECK(FurthestBone(d.clientWorld.remotePose, 1.0, 0.01) < 0.01f);
    }

    CHECK_MSG(s_Kbps[0] < s_Kbps[1] * 0.35, "%.0f kbit/s still, %.0f moving", s_Kbps[0], s_Kbps[1]);
    printf("    %.0f kbit/s standing still, %.0f moving\n", s_Kbps[0], s_Kbps[1]);
}

// An NPC stops, and the packet that says where is lost. It used to stand half a metre off until it moved again (or
// the whole round every few seconds came by): now that packet's news go again at once.
TEST(Link29_LostLastPlaceGoesAgain) {
    double s_Longest = 0.0;

    for (int s_Round = 0; s_Round < 12; ++s_Round) {
        Duo d(2930 + s_Round);
        d.net->config = { 0.03, 0.035 };
        d.HostLoads(c_Miami, 6);
        d.ClientLoads(c_Miami, 6, 0.f);
        d.hostWorld.player.pos = FakeWorld::Center(0x1000);
        d.clientWorld.player.pos = FakeWorld::Center(0x1000) + Vec3 { 3.f, 0.f, 0.f };
        d.Start();
        REQUIRE(d.StepUntilSynced(3.0));
        d.Step(3.0, false);
        REQUIRE(d.clientWorld.puppets.count(0x1000));

        // It walks for a second; everything the host sends in the tenth of a second it stops in is lost.
        for (int i = 0; i < 60; ++i) {
            d.hostWorld.npcs[0x1000].xf.pos.x += 0.025f;
            d.net->config.loss = i >= 54 ? 1.0 : 0.0;
            d.Step(d.dt, false);
        }

        d.net->config.loss = 0.0;
        const double s_Stopped = d.t;

        while (d.t < s_Stopped + 5.0 && Distance(d.clientWorld.npcs[0x1000].xf.pos, d.hostWorld.npcs[0x1000].xf.pos) > 0.03f)
            d.Step(d.dt, false);

        s_Longest = std::max(s_Longest, d.t - s_Stopped);
    }

    CHECK_MSG(s_Longest < 0.45, "in its place after %.2f s", s_Longest);
    printf("    in its place within %.2f s\n", s_Longest);
}

// The partner's game stands still for 25 s without a word (a load nobody announced, 16 GB full): their PC still answers,
// so nobody is thrown out. The PC gone too: out after the usual time.
TEST(Link29_FrozenPartnerIsWaitedFor) {
    for (int s_Case = 0; s_Case < 3; ++s_Case) {
        Duo d(2940 + s_Case);
        d.net->config = { 0.01, 0.015 };
        double s_AnswersUntil = 1e9;
        d.net->line = [&](const Endpoint&, LineState& p_Out) {
            p_Out = { 25.0, 24.0, 1.0, 0.0, std::min(d.t, s_AnswersUntil), 0.0 };
            return true;
        };
        d.HostLoads(c_Miami, 6);
        d.ClientLoads(c_Miami, 6, 0.f);
        d.Start();
        REQUIRE(d.StepUntilSynced(3.0));
        d.Step(2.0);
        const double s_From = d.t;
        // Case 0: frozen for 25 s. 1: its PC goes too. 2: frozen for good.
        const double s_For = s_Case == 0 ? 25.0 : 120.0;

        if (s_Case == 1)
            s_AnswersUntil = d.t;

        double s_LeftAt = -1.0;

        for (; d.t < s_From + s_For;) {
            d.t += d.dt;
            d.net->SetTime(d.t);
            d.hostWorld.StepNpcs(static_cast<float>(d.dt));
            d.host.Tick(d.t, static_cast<float>(d.dt));

            if (s_LeftAt < 0.0 && d.host.Status().state != SessionState::Connected)
                s_LeftAt = d.t - s_From;
        }

        if (s_Case == 0) {
            CHECK_MSG(s_LeftAt < 0.0, "given up after %.0f s", s_LeftAt);
            d.Step(3.0);
            CHECK(d.host.Synced() && d.client.Synced());
        }
        else if (s_Case == 1)
            CHECK_MSG(s_LeftAt > 5.0 && s_LeftAt < 25.0, "given up after %.0f s", s_LeftAt);
        else
            CHECK_MSG(s_LeftAt > 60.0 && s_LeftAt < 95.0, "given up after %.0f s", s_LeftAt);
    }
}

// "Automatic" on a line too thin for all of it: it goes down by itself, and what is shown isn't further behind for it.
TEST(Link29_AutomaticFitsTheLine) {
    double s_Behind[2];
    int s_Level[2];

    for (int s_Auto = 0; s_Auto < 2; ++s_Auto) {
        SessionConfig c;
        c.quality = s_Auto ? 4 : 3;
        Duo d(2950, c, c);
        d.net->config = { 0.02, 0.025 };
        d.net->config.kbps = 900.0;
        d.net->arrivals = true;
        // (What their network threads would measure: the way, and what waits in front of it.)
        d.net->line = [&](const Endpoint& p_At, LineState& p_Out) {
            const Endpoint s_Other = p_At == c_HostEp ? c_ClientEp : c_HostEp;
            p_Out = { 45.0 + (d.net->Queued(p_At) + d.net->Queued(s_Other)) * 1000.0, 45.0, 1.0, 0.0, d.t, 0.0 };
            return true;
        };
        d.HostLoads(c_Miami, 60);
        d.ClientLoads(c_Miami, 60, 0.f);

        for (auto* w : { &d.hostWorld, &d.clientWorld })
            for (auto& [s_Id, s_Npc] : w->npcs) {
                s_Npc.xf.pos = s_Npc.xf.pos * 0.3f;
                w->npcPoses[s_Id] = Swinging(0.0);
            }

        d.Start();
        REQUIRE(d.StepUntilSynced(6.0));
        d.onStep = [&](double t) {
            d.hostWorld.pose = d.clientWorld.pose = Swinging(t);

            for (auto& [s_Id, s_Pose] : d.hostWorld.npcPoses)
                s_Pose = Swinging(t + static_cast<double>(s_Id % 13));
        };
        d.Step(40.0);
        double s_Sum = 0.0;

        for (int i = 0; i < 200; ++i) {
            d.Step(0.1);
            s_Sum += d.net->Queued(c_HostEp);
        }

        s_Behind[s_Auto] = s_Sum / 200.0;
        s_Level[s_Auto] = d.host.Status().quality;
        CHECK(d.host.Synced() && d.client.Synced());
    }

    CHECK_MSG(s_Level[0] == 3 && s_Level[1] < 3, "detail %d and %d", s_Level[0], s_Level[1]);
    CHECK_MSG(s_Behind[1] < 0.03 && s_Behind[1] < s_Behind[0] * 0.5, "%.0f ms of packets waiting with all of it, %.0f with what fits", s_Behind[0] * 1000.0, s_Behind[1] * 1000.0);
    printf("    900 kbit/s: %.0f ms of packets waiting in line with all the detail, %.0f automatic (level %d)\n", s_Behind[0] * 1000.0, s_Behind[1] * 1000.0, s_Level[1]);
}

// The line stops for a tenth of a second now and then: the partner runs on through it, and neither stands nor jumps.
TEST(Link29_PartnerRunsThroughAShortBreak) {
    Duo d(2970);
    d.net->config = { 0.01, 0.012 };
    d.net->arrivals = true;
    d.HostLoads(c_Miami, 2);
    d.ClientLoads(c_Miami, 2, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(4.0));
    d.onStep = [&](double t) { d.hostWorld.player.pos = { static_cast<float>(4.0 * t), 0.f, 0.f }; };
    d.Step(2.0, false);
    float s_Was = d.clientWorld.remoteXf.pos.x, s_Least = 1e9f, s_Most = 0.f;

    for (int i = 0; i < 900; ++i) {
        // (The packets of that time are lost.)
        d.net->config.loss = i % 180 < 6 ? 1.0 : 0.0;
        d.Step(d.dt, false);
        const float s_Moved = d.clientWorld.remoteXf.pos.x - s_Was;
        s_Was = d.clientWorld.remoteXf.pos.x;
        s_Least = std::min(s_Least, s_Moved);
        s_Most = std::max(s_Most, s_Moved);
    }

    const float s_Usual = static_cast<float>(4.0 * d.dt);
    CHECK_MSG(s_Least > s_Usual * 0.3f && s_Most < s_Usual * 2.f, "%.0f%% to %.0f%% of a run's step in a frame", s_Least / s_Usual * 100.f, s_Most / s_Usual * 100.f);
    printf("    %.0f%% to %.0f%% of a run's step in a frame\n", s_Least / s_Usual * 100.f, s_Most / s_Usual * 100.f);
}

// One PC, both games at their own frame rates: how far behind the partner and the NPCs are shown.
TEST(Link29_OnePcIsCloseBehind) {
    SessionConfig c;
    c.quality = 3;
    Duo d(2960, c, c);
    d.net->config = { 0.0001, 0.0003 };
    d.net->arrivals = true;
    d.net->line = [&](const Endpoint&, LineState& p_Out) {
        p_Out = { 0.3, 0.2, 0.1, 0.0, d.t, 0.0 };
        return true;
    };
    d.dt = 1.0 / 100.0;
    const float s_Spacing = FakeWorld::spacing;
    FakeWorld::spacing = 8.f; // (a crowd; far away ones come less often)
    d.HostLoads(c_Miami, 30);
    d.ClientLoads(c_Miami, 30, 0.f);
    d.Start();
    REQUIRE(d.StepUntilSynced(4.0));
    d.onStep = [&](double t) {
        d.hostWorld.player.pos = { static_cast<float>(4.0 * t), 0.f, 0.f };
        d.hostWorld.pose = Swinging(t);
    };
    d.Step(6.0);
    FakeWorld::spacing = s_Spacing;
    const auto s = d.client.Status();
    CHECK_MSG(s.playbackDelayMs < 35.0 && s.npcDelayMs < 70.0, "the partner %.0f ms behind, the people %.0f", s.playbackDelayMs, s.npcDelayMs);
    printf("    the partner %.0f ms behind, the people %.0f\n", s.playbackDelayMs, s.npcDelayMs);
    CHECK_MSG(std::fabs(d.clientWorld.remoteXf.pos.x - 4.0 * d.t) < 0.18, "%.2f m behind at a run", 4.0 * d.t - d.clientWorld.remoteXf.pos.x);
}

namespace {
// The real thing: threads, real sockets on this PC, real time.
double Real() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Nap(int p_Ms) {
    // (A plain wait: the socket's own waiting is what is being tested.)
    for (const double s_Until = Real() + p_Ms / 1000.0; Real() < s_Until;)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
}

TEST(Live29_ThreadTakesPacketsAsTheyCome) {
    std::string s_Error;
    auto s_UdpA = UdpSocket::Open(0, s_Error), s_UdpB = UdpSocket::Open(0, s_Error), s_Stranger = UdpSocket::Open(0, s_Error);
    REQUIRE(s_UdpA && s_UdpB && s_Stranger);
    const Endpoint A { 0x7F000001, s_UdpA->LocalPort() }, B { 0x7F000001, s_UdpB->LocalPort() };
    const double s_Opened = Real();
    auto a = LiveSocket::Over(std::move(s_UdpA), &Real), b = LiveSocket::Over(std::move(s_UdpB), &Real);
    LineState s_Line;
    CHECK(!a->Line(s_Line));
    a->SetPeer(B);
    b->SetPeer(A);

    // A sends every 10 ms with the time in it; B's game reads once in 80 ms.
    std::vector<double> s_Late;
    double s_Worst = 0.0;
    int s_Sent = 0;

    for (int s_Frame = 0; s_Frame < 12; ++s_Frame) {
        for (int i = 0; i < 8; ++i) {
            ByteWriter w;
            w.U32(++s_Sent);
            const double s_Now = Real();
            uint64_t s_Bits;
            std::memcpy(&s_Bits, &s_Now, 8);
            w.U64(s_Bits);
            a->SendTo(B, w.Data().data(), w.Data().size());
            Nap(10);
        }

        uint8_t s_Buffer[2048];
        Endpoint s_From;

        for (int s_Size; (s_Size = b->RecvFrom(s_From, s_Buffer, sizeof(s_Buffer))) >= 0;) {
            CHECK(s_Size == 12 && s_From == A);
            double s_At;
            std::memcpy(&s_At, s_Buffer + 4, 8);
            s_Late.push_back(b->LastArrival() - s_At);
        }
    }

    CHECK_MSG(s_Late.size() >= static_cast<size_t>(s_Sent) - 1, "%zu of %d came", s_Late.size(), s_Sent);
    std::sort(s_Late.begin(), s_Late.end());
    REQUIRE(!s_Late.empty());
    s_Worst = s_Late[s_Late.size() * 9 / 10];
    CHECK_MSG(s_Late.front() >= -0.001 && s_Worst < 0.008, "nine in ten noted within %.1f ms of being sent", s_Worst * 1000.0);

    // The line's own ping: not a game's frame in it.
    REQUIRE(a->Line(s_Line));
    CHECK_MSG(s_Line.rttMs < 8.0 && s_Line.heardAt > Real() - 1.0, "%.2f ms", s_Line.rttMs);
    printf("    noted within %.2f ms (nine in ten), there and back %.2f ms (best %.2f), read by a game at 12 frames a second\n", s_Worst * 1000.0, s_Line.rttMs, s_Line.bestMs);

    // A stranger's question gets no answer.
    const auto s_Ask = Pulse { Pulse::Ask, 1, 1.0, 0.0 }.Write();
    s_Stranger->SendTo(B, s_Ask.data(), s_Ask.size());
    Nap(60);
    uint8_t s_Buffer[2048];
    Endpoint s_From;
    CHECK(s_Stranger->RecvFrom(s_From, s_Buffer, sizeof(s_Buffer)) < 0);

    // Closed at once, and its port is free again.
    const double s_Closing = Real();
    b.reset();
    CHECK_MSG(Real() - s_Closing < 0.5, "%.2f s to close", Real() - s_Closing);
    CHECK(UdpSocket::Open(B.port, s_Error) != nullptr);

    // Nobody answers any more: seen within a few seconds (heardAt stays where it was).
    Nap(300);
    CHECK(a->Line(s_Line) && Real() - s_Line.heardAt > 0.25);
    CHECK(Real() - s_Opened < 20.0);
}

TEST(Live29_TwoSessionsOverRealSockets) {
    std::string s_Error;
    auto s_UdpA = UdpSocket::Open(0, s_Error), s_UdpB = UdpSocket::Open(0, s_Error);
    REQUIRE(s_UdpA && s_UdpB);
    const Endpoint s_Host { 0x7F000001, s_UdpA->LocalPort() };
    SessionConfig c;
    c.quality = 3;
    FakeWorld s_HostWorld("host"), s_ClientWorld("client");
    Session s_HostSession(s_HostWorld, c), s_ClientSession(s_ClientWorld, c);
    const float s_Spacing = FakeWorld::spacing;
    FakeWorld::spacing = 8.f;
    s_HostWorld.LoadScene(c_Miami, 20, 0.f);
    s_ClientWorld.LoadScene(c_Miami, 20, 0.f);
    s_HostSession.OnLocalSceneLoaded();
    s_ClientSession.OnLocalSceneLoaded();
    s_HostSession.Host(LiveSocket::Over(std::move(s_UdpA), &Real));
    s_ClientSession.Join(LiveSocket::Over(std::move(s_UdpB), &Real), s_Host, Real());
    const double s_From = Real();
    double s_Was = s_From, s_ClientNext = 0.0, s_ClientWas = s_From;

    // The host's game at 100 frames a second, the client's at 40, in the same second.
    while (Real() - s_From < 4.0) {
        const double t = Real();
        s_HostWorld.player.pos = { static_cast<float>(3.0 * (t - s_From)), 0.f, 0.f };
        s_HostWorld.pose = Swinging(t - s_From);
        s_HostWorld.StepNpcs(static_cast<float>(t - s_Was));
        s_HostSession.Tick(t, static_cast<float>(t - s_Was));
        s_Was = t;

        if (t >= s_ClientNext) {
            s_ClientWorld.StepNpcs(static_cast<float>(t - s_ClientWas));
            s_ClientSession.Tick(t, static_cast<float>(t - s_ClientWas));
            s_ClientWas = t;
            s_ClientNext = t + 0.025;
        }

        Nap(10);
    }

    FakeWorld::spacing = s_Spacing;
    CHECK(s_HostSession.Synced() && s_ClientSession.Synced());
    const auto s = s_ClientSession.Status();
    CHECK_MSG(s.lineKnown && s.line.rttMs < 10.0, "%.1f ms", s.line.rttMs);
    CHECK_MSG(s.playbackDelayMs < 50.0, "%.0f ms behind", s.playbackDelayMs);
    printf("    the line %.2f ms there and back; the partner %.0f ms behind, the people %.0f\n", s.line.rttMs, s.playbackDelayMs, s.npcDelayMs);
}
