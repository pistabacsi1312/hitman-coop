#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <random>

#include "SimNetwork.h"
#include "TestFramework.h"
#include "coop/CodeSearch.h"
#include "coop/Connection.h"
#include "coop/FramePace.h"
#include "coop/Interpolation.h"
#include "coop/LinkGrade.h"
#include "coop/LiveSocket.h"
#include "coop/PoseMath.h"
#include "coop/Protocol.h"

using namespace coop;

TEST(Bytes_RoundTrip) {
    ByteWriter w;
    w.U8(0xAB);
    w.U16(0xBEEF);
    w.U32(0xDEADBEEF);
    w.U64(0x0123456789ABCDEFull);
    w.I16(-1234);
    w.I32(-123456789);
    w.F32(3.5f);
    w.Bool(true);
    w.Str("assembly:/_pro/scenes/missions/miami/scene_flamingo.entity");

    ByteReader r(w.Data());
    uint8_t a; uint16_t b; uint32_t c; uint64_t d; int16_t e; int32_t f; float g; bool h; std::string s;

    CHECK(r.U8(a) && a == 0xAB);
    CHECK(r.U16(b) && b == 0xBEEF);
    CHECK(r.U32(c) && c == 0xDEADBEEF);
    CHECK(r.U64(d) && d == 0x0123456789ABCDEFull);
    CHECK(r.I16(e) && e == -1234);
    CHECK(r.I32(f) && f == -123456789);
    CHECK(r.F32(g) && g == 3.5f);
    CHECK(r.Bool(h) && h);
    CHECK(r.Str(s, 512) && s == "assembly:/_pro/scenes/missions/miami/scene_flamingo.entity");
    CHECK(r.AtEnd());
}

TEST(Bytes_ReaderFailsSafely) {
    const uint8_t s_Data[] = { 1, 2, 3 };
    ByteReader r(s_Data, sizeof(s_Data));
    uint32_t v;
    CHECK(!r.U32(v));
    CHECK(!r.Ok());

    uint8_t b;
    CHECK(!r.U8(b)); // stays failed

    // String longer than the limit.
    ByteWriter w;
    w.Str(std::string(100, 'x'));
    ByteReader r2(w.Data());
    std::string s;
    CHECK(!r2.Str(s, 99));

    // String length pointing past the end.
    const uint8_t s_Bad[] = { 0xFF, 0x00, 'a' };
    ByteReader r3(s_Bad, sizeof(s_Bad));
    CHECK(!r3.Str(s, 1000));
}

TEST(Bytes_RejectsNonFiniteFloats) {
    for (float s_Bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                          -std::numeric_limits<float>::infinity() }) {
        ByteWriter w;
        w.F32(s_Bad);
        ByteReader r(w.Data());
        float f;
        CHECK(!r.F32(f));
    }
}

TEST(Protocol_RoundTripAll) {
    {
        MsgHello m { kProtocolVersion, "0.1.0", "3.240.1", "Alice" }, o;
        CHECK(Decode(Encode(m), o) && o.protocol == m.protocol && o.modVersion == "0.1.0" && o.gameVersion == "3.240.1" &&
            o.playerName == "Alice");
    }
    {
        MsgSceneInfo m, o;
        m.epoch = 7;
        m.scene.scene = "assembly:/_pro/scenes/missions/paris/_scene_paris.entity";
        m.scene.bricks = { "assembly:/_pro/scenes/missions/paris/mission_peacock.brick", "b2" };
        m.scene.codename = "peacock";
        CHECK(Decode(Encode(m), o) && o.epoch == 7 && o.scene.SameAs(m.scene) && o.scene.codename == "peacock");
    }
    {
        MsgAvatarState m, o;
        m.epoch = 3;
        m.stamp = 99;
        m.xf.pos = { 1.5f, -2.25f, 30.f };
        m.xf.rot = Normalize({ 0.1f, 0.7f, -0.2f, 0.6f });
        CHECK(Decode(Encode(m), o));
        CHECK(o.epoch == 3 && o.stamp == 99);
        CHECK(Distance(o.xf.pos, m.xf.pos) < 1e-6f);
        CHECK(AngleBetween(o.xf.rot, m.xf.rot) < 0.001f);
    }
    {
        MsgNpcSnapshot m, o;
        m.epoch = 2;
        m.tick = 5;

        for (uint16_t i = 0; i < kMaxNpcsPerSnapshot; ++i) {
            NpcState s;
            s.id = 0xFEEDE71590000000ull + i;
            s.xf.pos = { static_cast<float>(i), 1.f, 2.f };
            s.flags = NpcFlag_Alive;
            m.npcs.push_back(s);
        }

        const auto s_Bytes = Encode(m);
        CHECK(s_Bytes.size() <= kMaxMessageSize);
        CHECK(Decode(s_Bytes, o) && o.npcs.size() == kMaxNpcsPerSnapshot && o.npcs[31].id == m.npcs[31].id);

        m.npcs.push_back(m.npcs[0]); // one over the cap
        CHECK(!Decode(Encode(m), o));
    }
    {
        MsgOutfit m { { "fd56a934-f402-4b02-bdf7-9bf3d6ed9a2b", 2, 1 } }, o;
        CHECK(Decode(Encode(m), o) && o.outfit == m.outfit);

        m.outfit.charset = -1;
        CHECK(!Decode(Encode(m), o));
    }
    {
        MsgNpcDied m { 4, 0x1234 }, o;
        CHECK(Decode(Encode(m), o) && o.epoch == 4 && o.id == 0x1234);
    }
    {
        MsgMissionEvent m { "ContractEnd", "{\"x\":1}" }, o;
        CHECK(Decode(Encode(m), o) && o.name == m.name && o.json == m.json);
    }
    {
        MsgChat m { 1, "Wait for me" }, o;
        CHECK(Decode(Encode(m), o) && o.quick == 1 && o.text == m.text);
        m.text.assign(kMaxChatLen + 1, 'x');
        CHECK(!Decode(Encode(m), o));
    }
    {
        MsgMark m { 3, 0x1002, { 1.f, -2.f, 3.5f } }, o;
        CHECK(Decode(Encode(m), o) && o.epoch == 3 && o.id == 0x1002 && Distance(o.pos, m.pos) < 1e-6f);
        m.pos.x = 1e7f;
        CHECK(!Decode(Encode(m), o));
    }
    {
        MsgBusy m { 120 }, o;
        CHECK(Decode(Encode(m), o) && o.seconds == 120 && o.stage == LoadStage_None && o.scene.empty());
        m = { 60, LoadStage_Preparing, "assembly:/_pro/scenes/missions/paris/_scene_paris.entity" };
        CHECK(Decode(Encode(m), o) && o.stage == LoadStage_Preparing && o.scene == m.scene);
        m.stage = LoadStage_Count;
        CHECK(!Decode(Encode(m), o));
    }
    {
        // Marks: their kind, and never a NaN or far-off place.
        MsgMark m { 3, 7, { 1.f, 2.f, 3.f }, MarkKind_Danger }, o;
        CHECK(Decode(Encode(m), o) && o.kind == MarkKind_Danger);
        m.kind = 9;
        CHECK(!Decode(Encode(m), o));
        m.kind = MarkKind_Remove;
        m.pos.y = std::numeric_limits<float>::quiet_NaN();
        CHECK(!Decode(Encode(m), o));
    }
    {
        // A NaN position anywhere a transform is read is refused (the game's physics can't take one).
        MsgAvatarState m, o;
        m.xf.pos = { 1.f, std::numeric_limits<float>::quiet_NaN(), 0.f };
        CHECK(!Decode(Encode(m), o));
        m.xf.pos = { 1.f, std::numeric_limits<float>::infinity(), 0.f };
        CHECK(!Decode(Encode(m), o));
        MsgNpcSnapshot s, so;
        NpcState n;
        n.xf.pos = { std::numeric_limits<float>::quiet_NaN(), 0.f, 0.f };
        s.npcs.push_back(n);
        CHECK(!Decode(Encode(s), so));
    }
    {
        MsgPlayerState m, o;
        m.flags = PlayerFlag_Trespassing;
        m.threat = Threat_Hunted;
        m.menu = 4;
        m.stats.kills = 3;
        m.stats.challenges = 65535;
        m.colour = 0x3080FF;
        m.flags |= PlayerFlag_Away;
        m.heldItem = "73875794-5A86-410E-84A4-1B5B2F7E5A54";
        CHECK(Decode(Encode(m), o) && o == m && o.heldItem == m.heldItem);
        m.heldItem = std::string(65, 'x'); // longer than any repository id
        CHECK(!Decode(Encode(m), o));
        m.heldItem.clear();
        m.colour = 0x1000000;
        CHECK(!Decode(Encode(m), o));
        m.colour = 0;
        m.threat = Threat_Count;
        CHECK(!Decode(Encode(m), o));
        m.threat = 0;
        m.flags = 0x80;
        CHECK(!Decode(Encode(m), o));
    }
    {
        // NPC snapshots pack rotations into 32 bits: still well within a degree.
        MsgNpcSnapshot m, o;
        NpcState s;
        s.id = 7;
        s.xf.pos = { -310.25f, 12.5f, 4.f };
        s.xf.rot = Normalize({ 0.f, 0.f, 0.38f, 0.92f });
        s.flags = NpcFlag_Alive | NpcFlag_Pacified;
        m.npcs.push_back(s);
        CHECK(Decode(Encode(m), o) && o.npcs.size() == 1 && Distance(o.npcs[0].xf.pos, s.xf.pos) < 1e-6f);
        CHECK(AngleBetween(o.npcs[0].xf.rot, s.xf.rot) < 0.01f && o.npcs[0].flags == s.flags);
    }
}

TEST(Math_QuatPackingIsAccurate) {
    std::mt19937 s_Rng(7);
    std::uniform_real_distribution<float> s_Dist(-1.f, 1.f);
    float s_Worst = 0.f;

    for (int i = 0; i < 20000; ++i) {
        const Quat s_Q = Normalize({ s_Dist(s_Rng), s_Dist(s_Rng), s_Dist(s_Rng), s_Dist(s_Rng) });
        s_Worst = std::max(s_Worst, AngleBetween(s_Q, UnpackQuat(PackQuat(s_Q))));
    }

    // Identity and its negation survive exactly enough.
    CHECK(AngleBetween(UnpackQuat(PackQuat({ 0.f, 0.f, 0.f, 1.f })), {}) < 0.002f);
    CHECK(AngleBetween(UnpackQuat(PackQuat({ 0.f, 0.f, 0.f, -1.f })), {}) < 0.002f);
    CHECK_MSG(s_Worst < 0.25f * 3.14159265f / 180.f, "worst error %.3f degrees", s_Worst * 180.f / 3.14159265f);
}

TEST(Protocol_PoseFitsAndRoundTrips) {
    std::mt19937 s_Rng(3);
    std::uniform_real_distribution<float> s_Dist(-1.f, 1.f);
    MsgPose m, o;
    m.epoch = 9;
    m.stamp = 1234;
    m.pose.rootPos = { 0.f, 0.f, 0.02f };
    m.pose.pelvisPos = { 0.01f, -0.03f, 0.95f };

    for (int i = 0; i < 231; ++i)
        m.pose.rotations.push_back(Normalize({ s_Dist(s_Rng), s_Dist(s_Rng), s_Dist(s_Rng), s_Dist(s_Rng) }));

    const auto s_Bytes = Encode(m);
    CHECK_MSG(s_Bytes.size() <= kMaxMessageSize, "%zu bytes", s_Bytes.size());
    REQUIRE(Decode(s_Bytes, o));
    CHECK(o.epoch == 9 && o.stamp == 1234 && o.pose.rotations.size() == 231);
    CHECK(Distance(o.pose.pelvisPos, m.pose.pelvisPos) < 1e-6f);

    float s_Worst = 0.f;
    for (size_t i = 0; i < 231; ++i)
        s_Worst = std::max(s_Worst, AngleBetween(o.pose.rotations[i], m.pose.rotations[i]));
    CHECK(s_Worst < 0.004f);

    // The largest rig still fits; a pelvis kilometres away doesn't decode.
    m.pose.rotations.resize(kMaxPoseBones);
    CHECK(Encode(m).size() <= kMaxMessageSize);
    m.pose.pelvisPos.z = 5000.f;
    CHECK(!Decode(Encode(m), o));
}


TEST(Protocol_NpcClaimRoundTripsAndRejectsNoId) {
    MsgNpcClaim m { 7, 0x1234abcdull, 450 }, o;
    REQUIRE(Decode(Encode(m), o));
    CHECK(o.epoch == 7 && o.id == 0x1234abcdull && o.tenths == 450);
    // An id of 0 names no NPC: refused, not applied to "nobody".
    CHECK(!Decode(Encode(MsgNpcClaim { 7, 0 }), o));
    // Cut short: refused.
    auto s_Bytes = Encode(m);
    s_Bytes.pop_back();
    CHECK(!Decode(s_Bytes, o));
}

TEST(Protocol_NpcPoseCarriesOnlyChangedBones) {
    MsgNpcPose m, o;
    m.epoch = 3;
    m.stamp = 1234;
    m.id = 0xfeedfacecafebeefull;
    m.full = true;
    m.boneCount = 231;
    m.rootPos = { 0.001f, -0.25f, 0.f };
    m.pelvisPos = { 0.f, 0.02f, 1.05f };
    m.rotations.assign(231, Quat {});
    m.rotations[7] = Normalize(Quat { 0.2f, 0.1f, 0.f, 0.97f });

    // A whole one: every bone, and it fits a packet.
    auto s_Bytes = Encode(m);
    CHECK_MSG(s_Bytes.size() <= kMaxMessageSize, "%zu bytes", s_Bytes.size());
    REQUIRE(Decode(s_Bytes, o));
    CHECK(o.full && o.boneCount == 231 && o.rotations.size() == 231 && o.id == m.id);
    CHECK(std::fabs(o.pelvisPos.z - 1.05f) < 0.001f && std::fabs(o.rootPos.y + 0.25f) < 0.001f);
    Pose s_Have;
    REQUIRE(o.ApplyTo(s_Have));
    CHECK(s_Have.rotations.size() == 231 && std::fabs(Dot(s_Have.rotations[7], m.rotations[7])) > 0.9999f);

    // Three bones changed: a small message, laid over the whole one.
    MsgNpcPose c;
    c.epoch = 3;
    c.stamp = 1300;
    c.id = m.id;
    c.full = false;
    c.boneCount = 231;
    c.pelvisPos = { 0.f, 0.03f, 1.04f };
    c.changed.assign((231 + 7) / 8, 0);
    const Quat s_Turned = Normalize(Quat { 0.f, 0.38f, 0.f, 0.92f });

    for (const int b : { 1, 100, 230 }) {
        c.changed[b / 8] |= static_cast<uint8_t>(1u << (b % 8));
        c.rotations.push_back(s_Turned);
    }

    s_Bytes = Encode(c);
    CHECK_MSG(s_Bytes.size() < 80, "%zu bytes", s_Bytes.size());
    REQUIRE(Decode(s_Bytes, o));
    CHECK(!o.full && o.rotations.size() == 3);
    REQUIRE(o.ApplyTo(s_Have));
    CHECK(std::fabs(Dot(s_Have.rotations[100], s_Turned)) > 0.9999f && std::fabs(Dot(s_Have.rotations[230], s_Turned)) > 0.9999f);
    CHECK(std::fabs(Dot(s_Have.rotations[7], m.rotations[7])) > 0.9999f); // untouched
    CHECK(std::fabs(s_Have.pelvisPos.z - 1.04f) < 0.001f);

    // Changes for a pose of another size (or none yet) can't be laid down.
    Pose s_None;
    CHECK(!o.ApplyTo(s_None));

    // A bit past the last bone is a broken message.
    c.boneCount = 230;
    c.changed.assign((230 + 7) / 8, 0);
    c.changed.back() = 0x80;
    c.rotations.assign(1, Quat {});
    auto s_Bad = Encode(c);
    CHECK(!Decode(s_Bad, o));
}

TEST(Protocol_VictimPoseFitsAndRoundTrips) {
    MsgVictimPose m, o;
    m.body.epoch = 4;
    m.body.stamp = 77;
    m.body.pose.rotations.assign(231, Quat {});
    m.id = 0x1234567890abcdefull;
    m.xf.pos = { 3.f, -2.f, 1.f };
    m.flags = NpcFlag_Pacified;

    const auto s_Bytes = Encode(m);
    CHECK_MSG(s_Bytes.size() <= kMaxMessageSize, "%zu bytes", s_Bytes.size());
    REQUIRE(Decode(s_Bytes, o));
    CHECK(o.id == m.id && o.flags == NpcFlag_Pacified && o.body.pose.rotations.size() == 231);
    CHECK(Distance(o.xf.pos, m.xf.pos) < 1e-6f);
}

TEST(Protocol_RejectsTrailingBytes) {
    auto s_Bytes = Encode(MsgSceneReady { 5 });
    s_Bytes.push_back(0);
    MsgSceneReady o;
    CHECK(!Decode(s_Bytes, o));
}

TEST(Protocol_RejectsAbsurdPositions) {
    MsgAvatarState m;
    m.xf.pos = { 1e9f, 0.f, 0.f };
    MsgAvatarState o;
    CHECK(!Decode(Encode(m), o));
}

TEST(Protocol_SceneCompareIgnoresCase) {
    SceneDesc a { "assembly:/_PRO/Scenes/Missions/Miami/scene_flamingo.entity", { "assembly:/_PRO/a.brick" }, "" };
    SceneDesc b { "assembly:/_pro/scenes/missions/miami/scene_flamingo.entity", { "assembly:/_pro/a.brick" }, "x" };
    CHECK(a.SameAs(b));
    b.bricks.push_back("extra");
    CHECK(!a.SameAs(b));
}

// New York, Whittleton Creek and others add a brick for the PC's core count: two PCs with
// different CPUs are still in the same mission (both were told they weren't, 0.11.0).
TEST(Protocol_SceneCompareIgnoresMachineBricks) {
    const std::string s_Mission = "assembly:/_PRO/scenes/missions/skunk/mission_skunk.brick";
    SceneDesc a { "assembly:/_pro/scenes/missions/skunk/scene_skunk.entity",
        { s_Mission, "assembly:/_pro/scenes/missions/skunk/intel_8core_skunk.brick" }, "Skunk" };
    SceneDesc b { "assembly:/_pro/scenes/missions/skunk/scene_skunk.entity", { s_Mission }, "Skunk" };
    CHECK(a.SameAs(b) && b.SameAs(a));

    b.bricks.push_back("assembly:/_pro/scenes/missions/skunk/intel_6core_skunk.brick");
    CHECK(a.SameAs(b));
    CHECK(SceneDesc::IsMachineBrick("assembly:/_pro/scenes/missions/miami/scenario_flamingo_intel_6cores.brick"));
    CHECK(SceneDesc::IsMachineBrick("assembly:/_pro/scenes/missions/Greedy/mission_raccoon/intel_8core_racoon.brick"));
    CHECK(!SceneDesc::IsMachineBrick(s_Mission));
    CHECK(!SceneDesc::IsMachineBrick("assembly:/_pro/scenes/missions/x/intel_core.brick"));
    CHECK(!SceneDesc::IsMachineBrick("assembly:/_pro/intel_8core/mission.brick")); // only the file name counts

    // Order doesn't matter either; another mission brick does.
    SceneDesc c { a.scene, { "y.brick", "x.brick" }, "" };
    SceneDesc d { a.scene, { "X.brick", "y.brick" }, "" };
    CHECK(c.SameAs(d));
    d.bricks.push_back("z.brick");
    CHECK(!c.SameAs(d) && !c.DiffersInDifficulty(d));
}

TEST(Protocol_SceneDifficultyDifference) {
    const std::string s_Scene = "assembly:/_pro/scenes/missions/Greedy/mission_raccoon/scene_raccoon_basic.entity";
    const std::string s_Mission = "assembly:/_pro/scenes/missions/Greedy/mission_raccoon/mission_raccoon.brick";
    SceneDesc s_Normal { s_Scene, { s_Mission }, "Raccoon" };
    SceneDesc s_Master { s_Scene, { s_Mission, "assembly:/_pro/scenes/missions/Greedy/mission_raccoon/difficulty_hard_raccoon.brick" }, "Raccoon" };
    CHECK(!s_Normal.SameAs(s_Master));
    CHECK(s_Normal.DiffersInDifficulty(s_Master) && s_Master.DiffersInDifficulty(s_Normal));
    CHECK(!s_Normal.DiffersInDifficulty(s_Normal));
}

template <class T>
static void FuzzDecoder(std::mt19937& p_Rng, const std::vector<uint8_t>& p_Seed, int p_Iterations) {
    std::uniform_int_distribution<int> s_Byte(0, 255);

    for (int i = 0; i < p_Iterations; ++i) {
        std::vector<uint8_t> s_Data = p_Seed;
        const int s_Mutations = 1 + static_cast<int>(p_Rng() % 8);

        for (int m = 0; m < s_Mutations; ++m) {
            switch (p_Rng() % 4) {
                case 0:
                    if (!s_Data.empty())
                        s_Data[p_Rng() % s_Data.size()] = static_cast<uint8_t>(s_Byte(p_Rng));
                    break;
                case 1:
                    if (!s_Data.empty())
                        s_Data.resize(p_Rng() % s_Data.size());
                    break;
                case 2:
                    s_Data.push_back(static_cast<uint8_t>(s_Byte(p_Rng)));
                    break;
                default:
                    s_Data.insert(s_Data.begin() + (s_Data.empty() ? 0 : p_Rng() % s_Data.size()),
                        static_cast<uint8_t>(s_Byte(p_Rng)));
                    break;
            }
        }

        T s_Out;
        Decode(s_Data, s_Out); // must not crash or overread; result doesn't matter
    }
}

TEST(Fuzz_AllDecoders) {
    std::mt19937 s_Rng(1234);
    constexpr int c_Iterations = 20000;

    MsgSceneInfo s_Scene;
    s_Scene.scene.scene = "assembly:/_pro/scenes/missions/paris/_scene_paris.entity";
    s_Scene.scene.bricks = { "a", "b", "c" };

    MsgNpcSnapshot s_Snapshot;
    s_Snapshot.npcs.resize(5);

    FuzzDecoder<MsgHello>(s_Rng, Encode(MsgHello { 1, "0.1.0", "3.240.1", "Bob" }), c_Iterations);
    FuzzDecoder<MsgWelcome>(s_Rng, Encode(MsgWelcome { "Host", "3.240.1" }), c_Iterations);
    FuzzDecoder<MsgReject>(s_Rng, Encode(MsgReject { "nope" }), c_Iterations);
    FuzzDecoder<MsgSceneInfo>(s_Rng, Encode(s_Scene), c_Iterations);
    FuzzDecoder<MsgSceneReady>(s_Rng, Encode(MsgSceneReady { 1 }), c_Iterations);
    FuzzDecoder<MsgAvatarState>(s_Rng, Encode(MsgAvatarState {}), c_Iterations);
    {
        MsgPose s_Pose;
        s_Pose.pose.rotations.resize(40);
        FuzzDecoder<MsgPose>(s_Rng, Encode(s_Pose), c_Iterations);
    }
    FuzzDecoder<MsgOutfit>(s_Rng, Encode(MsgOutfit {}), c_Iterations);
    FuzzDecoder<MsgNpcSnapshot>(s_Rng, Encode(s_Snapshot), c_Iterations);
    FuzzDecoder<MsgNpcDied>(s_Rng, Encode(MsgNpcDied { 1, 2 }), c_Iterations);
    FuzzDecoder<MsgMissionEvent>(s_Rng, Encode(MsgMissionEvent { "Kill", "{}" }), c_Iterations);
    FuzzDecoder<MsgChat>(s_Rng, Encode(MsgChat { 0, "hello there" }), c_Iterations);
    FuzzDecoder<MsgMark>(s_Rng, Encode(MsgMark { 1, 2, { 3.f, 4.f, 5.f } }), c_Iterations);
    FuzzDecoder<MsgBusy>(s_Rng, Encode(MsgBusy { 60, LoadStage_Loading, "scene" }), c_Iterations);
    FuzzDecoder<MsgPlayerState>(s_Rng, Encode(MsgPlayerState { PlayerFlag_Trespassing, 2, 3, {} }), c_Iterations);
}

// Drives two Connections over the simulated network.
struct ConnectionPair {
    ConnectionPair(uint32_t p_Seed, uint16_t p_Seq, uint16_t p_RelId) :
        net(SimNetwork::Create(p_Seed)),
        sa(net->Open({ 1, 1 })),
        sb(net->Open({ 2, 2 })),
        a({ 2, 2 }, p_Seq, p_RelId),
        b({ 1, 1 }, static_cast<uint16_t>(p_Seq + 31000), p_RelId) {}

    void Step(double p_Now) {
        net->SetTime(p_Now);
        Pump(*sa, a, p_Now, inboxA);
        Pump(*sb, b, p_Now, inboxB);

        std::vector<std::vector<uint8_t>> s_Out;
        a.Flush(p_Now, s_Out);
        for (auto& d : s_Out) sa->SendTo({ 2, 2 }, d.data(), d.size());

        s_Out.clear();
        b.Flush(p_Now, s_Out);
        for (auto& d : s_Out) sb->SendTo({ 1, 1 }, d.data(), d.size());
    }

    static void Pump(IDatagramSocket& p_Sock, Connection& p_Conn, double p_Now, std::vector<Message>& p_Inbox) {
        uint8_t s_Buf[2048];
        Endpoint s_From;
        int n;

        while ((n = p_Sock.RecvFrom(s_From, s_Buf, sizeof(s_Buf))) >= 0) {
            p_Conn.Receive(s_Buf, static_cast<size_t>(n), p_Now);
            Message m;
            while (p_Conn.PopMessage(m)) p_Inbox.push_back(std::move(m));
        }
    }

    std::shared_ptr<SimNetwork> net;
    std::unique_ptr<IDatagramSocket> sa, sb;
    Connection a, b;
    std::vector<Message> inboxA, inboxB;
};

static void RunReliableChaos(uint32_t p_Seed, uint16_t p_Seq, uint16_t p_RelId, double p_Loss, int p_Count) {
    ConnectionPair p(p_Seed, p_Seq, p_RelId);
    p.net->config = { 0.01, 0.2, p_Loss, 0.1, false };

    int s_Sent = 0;
    int s_Unreliable = 0;
    double t = 0.0;

    for (; t < 120.0; t += 1.0 / 60.0) {
        // Feed a few messages per tick in both directions, mixed with unreliable traffic.
        for (int k = 0; k < 4 && s_Sent < p_Count; ++k, ++s_Sent) {
            ByteWriter w;
            w.U32(static_cast<uint32_t>(s_Sent));
            p.a.SendReliable(MsgType::MissionEvent, w.Data());
            p.b.SendReliable(MsgType::MissionEvent, w.Data());
        }

        ByteWriter u;
        u.U32(static_cast<uint32_t>(s_Unreliable++));
        p.a.SendUnreliable(MsgType::AvatarState, u.Data());

        p.Step(t);

        if (s_Sent == p_Count && p.a.Stats().reliablePending == 0 && p.b.Stats().reliablePending == 0)
            break;
    }

    const auto s_Check = [&](const std::vector<Message>& p_Inbox, const char* p_Side) {
        uint32_t s_Expected = 0;
        bool s_InOrder = true;
        int64_t s_LastUnreliable = -1;
        bool s_UnreliableMonotonic = true;
        size_t s_Late = 0;

        for (const auto& m : p_Inbox) {
            ByteReader r(m.payload);
            uint32_t v = 0;
            r.U32(v);

            if (m.type == MsgType::MissionEvent) {
                if (v != s_Expected) s_InOrder = false;
                ++s_Expected;
            }
            // Unreliable ones arrive newest first, each newer than the last, except those marked
            // late (in a packet a newer one overtook), which are older.
            else if (m.late) {
                if (static_cast<int64_t>(v) >= s_LastUnreliable) s_UnreliableMonotonic = false;
                ++s_Late;
            }
            else {
                if (static_cast<int64_t>(v) <= s_LastUnreliable) s_UnreliableMonotonic = false;
                s_LastUnreliable = v;
            }
        }

        CHECK_MSG(s_InOrder && s_Expected == static_cast<uint32_t>(p_Count), "%s got %u of %d reliable, in order=%d",
            p_Side, s_Expected, p_Count, s_InOrder);
        CHECK_MSG(s_UnreliableMonotonic, "%s saw stale unreliable messages not marked late (%zu late)", p_Side, s_Late);
    };

    s_Check(p.inboxB, "B");
    s_Check(p.inboxA, "A");
    CHECK_MSG(t < 120.0, "did not drain within 120 s (pending a=%zu b=%zu)", p.a.Stats().reliablePending,
        p.b.Stats().reliablePending);
}

TEST(Connection_ReliableInOrderUnderChaos) {
    RunReliableChaos(1, 0, 0, 0.25, 3000);
}

TEST(Connection_ReliableSurvivesSequenceWrap) {
    RunReliableChaos(2, 65400, 64000, 0.2, 4000);
}

TEST(Connection_ReliableUnderHeavyLoss) {
    RunReliableChaos(3, 100, 100, 0.5, 600);
}

TEST(Connection_MeasuresRtt) {
    ConnectionPair p(4, 0, 0);
    p.net->config = { 0.05, 0.05, 0.0, 0.0, false };

    for (double t = 0.0; t < 3.0; t += 1.0 / 60.0)
        p.Step(t);

    // 50 ms each way plus up to one tick of ack delay on each side.
    const double s_Rtt = p.a.Stats().rttMs;
    CHECK_MSG(s_Rtt > 95.0 && s_Rtt < 140.0, "rtt %.1f ms", s_Rtt);
}

// The partner sends (and so acks) only every 100 ms, as a quiet client does: the ping players see
// stays the link's own round trip, the playback estimate covers the ack wait too ("double ping").
TEST(Connection_PingIsTheLinkNotTheAckWait) {
    ConnectionPair p(5, 0, 0);
    p.net->config = { 0.03, 0.03, 0.0, 0.0, false };
    int s_Tick = 0;

    for (double t = 0.0; t < 6.0; t += 1.0 / 60.0, ++s_Tick) {
        p.net->SetTime(t);
        ConnectionPair::Pump(*p.sa, p.a, t, p.inboxA);
        ByteWriter u;
        u.U32(static_cast<uint32_t>(s_Tick));
        p.a.SendUnreliable(MsgType::AvatarState, u.Data());
        std::vector<std::vector<uint8_t>> s_Out;
        p.a.Flush(t, s_Out);
        for (auto& d : s_Out) p.sa->SendTo({ 2, 2 }, d.data(), d.size());

        // B takes in and answers only every sixth tick.
        if (s_Tick % 6 == 0) {
            ConnectionPair::Pump(*p.sb, p.b, t, p.inboxB);
            s_Out.clear();
            p.b.Flush(t, s_Out);
            for (auto& d : s_Out) p.sb->SendTo({ 1, 1 }, d.data(), d.size());
        }
    }

    const auto s_Stats = p.a.Stats();
    CHECK_MSG(s_Stats.pingMs > 55.0 && s_Stats.pingMs < 95.0, "ping %.1f ms (link 60 ms)", s_Stats.pingMs);
    CHECK_MSG(s_Stats.rttMs > s_Stats.pingMs + 15.0, "rtt %.1f ms should cover the ack wait over ping %.1f", s_Stats.rttMs, s_Stats.pingMs);
}

TEST(Connection_RejectsOversizedMessages) {
    Connection c({ 1, 1 });
    CHECK(!c.SendReliable(MsgType::MissionEvent, std::vector<uint8_t>(kMaxMessageSize + 1)));
    CHECK(c.SendReliable(MsgType::MissionEvent, std::vector<uint8_t>(kMaxMessageSize)));

    std::vector<std::vector<uint8_t>> s_Out;
    c.Flush(0.0, s_Out);
    REQUIRE(!s_Out.empty());

    for (const auto& d : s_Out)
        CHECK(d.size() <= kMaxPacketSize);
}

// A burst of unreliable messages bigger than one flush goes out over the next flushes, in order;
// only what is still waiting after kUnreliableHold is dropped.
TEST(Connection_UnreliableBurstSpreadsOverFlushes) {
    Connection s_Sender({ 1, 1 });
    Connection s_Receiver({ 2, 2 });

    for (int i = 0; i < 40; ++i) {
        std::vector<uint8_t> s_Payload(1000, static_cast<uint8_t>(i));
        s_Sender.SendUnreliable(MsgType::NpcSnapshot, std::move(s_Payload));
    }

    std::vector<std::vector<uint8_t>> s_Out;
    s_Sender.Flush(0.0, s_Out);
    CHECK_MSG(s_Out.size() <= Connection::kMaxPacketsPerFlush + 1, "%zu packets in one flush", s_Out.size());
    const size_t s_First = s_Out.size();

    for (double t = 1.0 / 60.0; t < 0.1; t += 1.0 / 60.0)
        s_Sender.Flush(t, s_Out);

    for (const auto& d : s_Out)
        s_Receiver.Receive(d.data(), d.size(), 0.2);

    Message s_Msg;
    int s_Got = 0, s_Expected = 0;
    bool s_InOrder = true;

    while (s_Receiver.PopMessage(s_Msg)) {
        if (s_Msg.type != MsgType::NpcSnapshot)
            continue;

        s_InOrder &= !s_Msg.payload.empty() && s_Msg.payload[0] == s_Expected;
        ++s_Expected;
        ++s_Got;
    }

    CHECK_MSG(s_Got == 40, "%d of 40 arrived (first flush %zu packets)", s_Got, s_First);
    CHECK(s_InOrder);
    CHECK(s_Sender.Stats().unreliableDropped == 0 && s_Sender.Stats().unreliableDeferred > 0);

    // Waiting longer than the hold: stale, dropped.
    for (int i = 0; i < 40; ++i)
        s_Sender.SendUnreliable(MsgType::NpcSnapshot, std::vector<uint8_t>(1000, 1));

    s_Out.clear();
    s_Sender.Flush(1.0, s_Out);
    s_Sender.Flush(1.0 + Connection::kUnreliableHold + 0.05, s_Out);
    CHECK(s_Sender.Stats().unreliableDropped > 0);
}

TEST(Fuzz_ConnectionReceive) {
    std::mt19937 s_Rng(99);

    // Real packets to mutate.
    Connection s_Sender({ 1, 1 });
    for (int i = 0; i < 20; ++i) {
        s_Sender.SendReliable(MsgType::Outfit, Encode(MsgOutfit {}));
        s_Sender.SendUnreliable(MsgType::AvatarState, Encode(MsgAvatarState {}));
    }

    std::vector<std::vector<uint8_t>> s_Seeds;
    s_Sender.Flush(0.0, s_Seeds);
    REQUIRE(!s_Seeds.empty());

    Connection s_Victim({ 2, 2 });

    for (int i = 0; i < 100000; ++i) {
        std::vector<uint8_t> d = s_Seeds[s_Rng() % s_Seeds.size()];

        if (i % 3 == 0) {
            d.resize(s_Rng() % 64);
            for (auto& b : d) b = static_cast<uint8_t>(s_Rng());
            if (d.size() >= 2) { d[0] = kPacketMagic & 0xFF; d[1] = kPacketMagic >> 8; }
        }
        else {
            const int s_Mut = 1 + static_cast<int>(s_Rng() % 6);
            for (int m = 0; m < s_Mut && !d.empty(); ++m) d[2 + s_Rng() % (d.size() - 2)] = static_cast<uint8_t>(s_Rng());
            if (s_Rng() % 4 == 0) d.resize(s_Rng() % (d.size() + 1));
        }

        s_Victim.Receive(d.data(), d.size(), i * 0.001);

        Message m;
        while (s_Victim.PopMessage(m)) {
            CHECK(m.payload.size() <= kMaxMessageSize);
        }
    }

    CHECK(s_Victim.Stats().packetsMalformed > 0);
}

TEST(Interpolation_PlaysBackWithDelay) {
    SnapshotBuffer b(0.1);
    Transform x0, x1;
    x0.pos = { 0, 0, 0 };
    x1.pos = { 10, 0, 0 };

    Transform out;
    CHECK(!b.Sample(0.0, out));

    b.Push(1.0, 1000, x0);
    b.Push(2.0, 2000, x1);

    CHECK(b.Sample(1.05, out) && out.pos.x == 0.f);           // before the first snapshot + delay
    CHECK(b.Sample(1.6, out) && std::fabs(out.pos.x - 5.f) < 1e-4f); // halfway (1.5 + 0.1)
    CHECK(b.Sample(5.0, out) && out.pos.x == 10.f);           // holds the last pose

    // Out-of-order snapshots are dropped.
    Transform stale;
    stale.pos = { -100, 0, 0 };
    b.Push(2.1, 1000, stale);
    CHECK(b.Sample(5.0, out) && out.pos.x == 10.f);
}

// NPCs are sent only while they move: one standing 1.5 s and then walking must stand still in
// playback until it really walks, not glide across the whole gap.
TEST(Interpolation_StillGapIsHeld) {
    SnapshotBuffer b(0.1);
    b.SetHoldGap(0.6);
    Transform x;
    Transform out;

    x.pos = { 0, 0, 0 };
    b.Push(1.0, 1000, x); // stops here
    x.pos = { 0.1f, 0, 0 };
    b.Push(2.5, 2500, x); // walks off 1.5 s later
    x.pos = { 0.2f, 0, 0 };
    b.Push(2.567, 2567, x);

    // 1.0 s into the stand (sender time 2.0, played back at 2.1): still where it stopped.
    CHECK(b.Sample(2.1, out) && out.pos.x == 0.f);
    // And just after it set off, moving as sent.
    CHECK(b.Sample(2.6, out) && out.pos.x > 0.05f && out.pos.x <= 0.1f);

    // Without the hold (the avatar stream, sent all the time), a gap is played across as before.
    SnapshotBuffer c(0.1);
    x.pos = { 0, 0, 0 };
    c.Push(1.0, 1000, x);
    x.pos = { 0.1f, 0, 0 };
    c.Push(2.5, 2500, x);
    CHECK(c.Sample(2.1, out) && out.pos.x > 0.f);
}

TEST(Interpolation_SmoothUnderJitter) {
    // Sender moves at 6 m/s and sends every 33 ms; each packet takes 20-80 ms.
    // Jitter (60 ms) plus the send interval fits inside the 100 ms playback delay.
    SnapshotBuffer b(0.1);
    std::mt19937 s_Rng(5);
    std::uniform_real_distribution<double> s_Latency(0.02, 0.08);

    struct Pending { double arrive; uint32_t ms; float x; };
    std::vector<Pending> s_InFlight;
    float s_MaxJump = 0.f, s_Prev = 0.f;
    bool s_HavePrev = false;
    const double c_Clock = 5000.0; // sender clock runs 5000 s ahead of ours

    for (int frame = 0; frame < 600; ++frame) {
        const double t = frame / 60.0;

        if (frame % 2 == 0)
            s_InFlight.push_back({ t + s_Latency(s_Rng), static_cast<uint32_t>((t + c_Clock) * 1000.0), static_cast<float>(6.0 * t) });

        std::sort(s_InFlight.begin(), s_InFlight.end(), [](auto& a, auto& b) { return a.arrive < b.arrive; });

        while (!s_InFlight.empty() && s_InFlight.front().arrive <= t) {
            Transform x;
            x.pos.x = s_InFlight.front().x;
            b.Push(t, s_InFlight.front().ms, x);
            s_InFlight.erase(s_InFlight.begin());
        }

        Transform out;
        if (frame > 30 && b.Sample(t, out)) {
            if (s_HavePrev) s_MaxJump = std::max(s_MaxJump, std::fabs(out.pos.x - s_Prev));
            s_Prev = out.pos.x;
            s_HavePrev = true;
        }
    }

    // Ideal per-frame step is 0.1 m; a stall would show up as a 0.2 m catch-up step.
    CHECK_MSG(s_MaxJump < 0.12f, "max per-frame jump %.3f m", s_MaxJump);
}

TEST(Interpolation_CorrectionPolicy) {
    NpcCorrectionPolicy p;
    using A = NpcCorrectionPolicy::Action;

    CHECK(p.Decide(0.2f, 50.f) == A::None);  // tiny drift
    CHECK(p.Decide(2.f, 50.f) == A::Blend);  // drift, far from the player
    CHECK(p.Decide(20.f, 50.f) == A::Snap);  // way off
    CHECK(p.Decide(20.f, 3.f) == A::None);   // near the local player: leave it alone

    Transform a, b;
    b.pos = { 10, 0, 0 };
    const auto s_Half = p.Blend(a, b, 0.125f); // 4/s * 0.125 s = halfway
    CHECK(std::fabs(s_Half.pos.x - 5.f) < 1e-4f);
}

// Nothing received yet, a connection must not ack the other end's packet 0: the host's Welcome
// went in its first packet, and lost, it was taken for acked by the client's Hello resends and
// never sent again (a join stuck on "No answer from the host").
TEST(Connection_NoAckBeforeAnythingCame) {
    Connection s_Host(Endpoint { 0x0A000002, 50000 });
    Connection s_Client(Endpoint { 0x0A000001, kDefaultPort });
    std::vector<std::vector<uint8_t>> s_Out;

    s_Host.SendReliable(MsgType::Welcome, { 1, 2, 3 });
    s_Host.Flush(0.0, s_Out); // packet 0, with the Welcome: lost
    s_Out.clear();

    // The client's Hello (resent): it has heard nothing yet.
    s_Client.SendReliable(MsgType::Hello, { 4 });
    s_Client.Flush(0.1, s_Out);
    REQUIRE(!s_Out.empty());

    for (const auto& s_Datagram : s_Out)
        s_Host.Receive(s_Datagram.data(), s_Datagram.size(), 0.15);

    // The Welcome goes again and arrives.
    bool s_Welcomed = false;

    for (double s_Now = 0.2; s_Now < 3.0 && !s_Welcomed; s_Now += 0.05) {
        s_Out.clear();
        s_Host.Flush(s_Now, s_Out);

        for (const auto& s_Datagram : s_Out)
            s_Client.Receive(s_Datagram.data(), s_Datagram.size(), s_Now);

        Message s_Msg;
        while (s_Client.PopMessage(s_Msg))
            s_Welcomed = s_Welcomed || s_Msg.type == MsgType::Welcome;
    }

    CHECK_MSG(s_Welcomed, "the Welcome lost in the host's first packet was never sent again");
}

// A packet of an earlier connection from the same address, still on its way, arrives just after a
// new connection began: it must not move the new one's count, or every real packet after it reads
// as an old duplicate (a rejoined client's "ready" never reached the host).
TEST(Connection_StrayPacketOfAnOldConnectionIsIgnored) {
    const Endpoint s_Peer { 0x0A000002, 50000 };
    Connection s_Old(Endpoint { 0x0A000001, kDefaultPort }, 9000); // the client's old connection, far along
    Connection s_New(Endpoint { 0x0A000001, kDefaultPort });       // its new one
    Connection s_Host(s_Peer);
    std::vector<std::vector<uint8_t>> s_Out;

    s_New.SendReliable(MsgType::Hello, { 1 });
    s_New.Flush(0.0, s_Out);
    for (const auto& s_D : s_Out) s_Host.Receive(s_D.data(), s_D.size(), 0.01);
    s_Out.clear();

    // The stray one.
    s_Old.SendUnreliable(MsgType::AvatarState, { 2 });
    s_Old.Flush(0.02, s_Out);
    for (const auto& s_D : s_Out) s_Host.Receive(s_D.data(), s_D.size(), 0.03);
    s_Out.clear();

    // The new connection goes on: its next reliable message arrives.
    s_New.SendReliable(MsgType::SceneReady, { 3 });
    s_New.Flush(0.05, s_Out);
    for (const auto& s_D : s_Out) s_Host.Receive(s_D.data(), s_D.size(), 0.06);

    bool s_Ready = false;
    Message s_Msg;
    while (s_Host.PopMessage(s_Msg))
        s_Ready = s_Ready || s_Msg.type == MsgType::SceneReady;

    CHECK_MSG(s_Ready, "a stray packet of the old connection hid the new connection's messages");
}

// After a quiet spell (our own game froze) a big jump in the count is still taken: the peer went on
// sending and most of it was lost meanwhile.
TEST(Connection_BigJumpAfterAQuietSpellIsTaken) {
    Connection s_A(Endpoint { 0x0A000001, kDefaultPort });
    Connection s_B(Endpoint { 0x0A000002, 50000 });
    std::vector<std::vector<uint8_t>> s_Out;

    s_A.SendUnreliable(MsgType::AvatarState, { 1 });
    s_A.Flush(0.0, s_Out);
    for (const auto& s_D : s_Out) s_B.Receive(s_D.data(), s_D.size(), 0.0);

    // 2000 packets lost while B was frozen.
    for (int i = 0; i < 2000; ++i) {
        s_Out.clear();
        s_A.SendUnreliable(MsgType::AvatarState, { 1 });
        s_A.Flush(0.01 * i, s_Out);
    }

    s_Out.clear();
    s_A.SendReliable(MsgType::Chat, { 5 });
    s_A.Flush(20.0, s_Out);
    for (const auto& s_D : s_Out) s_B.Receive(s_D.data(), s_D.size(), 20.0);

    bool s_Got = false;
    Message s_Msg;
    while (s_B.PopMessage(s_Msg))
        s_Got = s_Got || s_Msg.type == MsgType::Chat;

    CHECK_MSG(s_Got, "after a quiet spell, the peer's packets were taken for strays");
}

// A claim by sight carries one byte more; a plain claim reads (and is sent) exactly as before.
TEST(Protocol_NpcClaimBySight) {
    MsgNpcClaim s_Plain { 7, 0x1234, 30 };
    const auto s_PlainBytes = Encode(s_Plain);
    CHECK(s_PlainBytes.size() == 14);
    MsgNpcClaim s_Read;
    CHECK(Decode(s_PlainBytes, s_Read) && s_Read.id == 0x1234 && !s_Read.bySight);

    MsgNpcClaim s_Seen { 7, 0x1234, 100 };
    s_Seen.bySight = true;
    const auto s_SeenBytes = Encode(s_Seen);
    CHECK(s_SeenBytes.size() == 15);
    MsgNpcClaim s_Read2;
    CHECK(Decode(s_SeenBytes, s_Read2) && s_Read2.bySight && s_Read2.tenths == 100);
}

// A joining client takes only the host's answers to its own packets: the host's packets on a
// connection made for an earlier try from the same address are turned away; a refusal (a host
// connection that has heard nothing) and the real answer are taken.
TEST(Connection_JoinerTakesOnlyAnswersToItsOwnPackets) {
    const Endpoint c_Host { 0x0A000001, 47047 }, c_Client { 0x0A000002, 50000 };
    std::vector<std::vector<uint8_t>> s_Out;

    // The host's connection for an earlier try (numbered 30000 there), which got that try's hello.
    Connection s_OldTry(c_Host, 30000), s_HostForOld(c_Client, 9000);
    s_OldTry.SendReliable(MsgType::Hello, { 1 });
    s_OldTry.Flush(0.0, s_Out);
    REQUIRE(s_HostForOld.Receive(s_Out[0].data(), s_Out[0].size(), 0.0));
    s_Out.clear();

    // This try, numbered elsewhere, says hello.
    Connection s_Try(c_Host, 1000);
    s_Try.RequireAnswer();
    s_Try.SendReliable(MsgType::Hello, { 2 });
    s_Try.Flush(0.1, s_Out);
    const auto s_TryHello = s_Out[0];
    s_Out.clear();

    // The old host connection's welcome reaches this try: not taken.
    s_HostForOld.SendReliable(MsgType::Welcome, { 3 });
    s_HostForOld.Flush(0.2, s_Out);
    CHECK(!s_Try.Receive(s_Out[0].data(), s_Out[0].size(), 0.2));
    CHECK(!s_Try.HasReceived());
    s_Out.clear();

    // A refusal from a connection made just to send it: taken.
    {
        Connection s_Refuse(c_Client);
        s_Refuse.SendReliable(MsgType::Reject, { 4 });
        s_Refuse.Flush(0.25, s_Out);
        Connection s_Probe(c_Host, 1000);
        s_Probe.RequireAnswer();
        CHECK(s_Probe.Receive(s_Out[0].data(), s_Out[0].size(), 0.25));
        s_Out.clear();
    }

    // The host's connection for this try (it got this try's hello): its welcome is taken.
    Connection s_HostForTry(c_Client, 20000);
    REQUIRE(s_HostForTry.Receive(s_TryHello.data(), s_TryHello.size(), 0.3));
    s_HostForTry.SendReliable(MsgType::Welcome, { 5 });
    s_HostForTry.Flush(0.3, s_Out);
    CHECK(s_Try.Receive(s_Out[0].data(), s_Out[0].size(), 0.3));
    Message s_Msg;
    CHECK(s_Try.PopMessage(s_Msg) && s_Msg.type == MsgType::Welcome);
}

// "Back again" on a scene-ready rides as one more byte; a plain one reads as before.
TEST(Protocol_SceneReadyAgain) {
    MsgSceneReady s_Plain { 5 };
    CHECK(Encode(s_Plain).size() == 4);
    MsgSceneReady s_Read;
    CHECK(Decode(Encode(s_Plain), s_Read) && s_Read.epoch == 5 && !s_Read.again);
    MsgSceneReady s_Again { 5 };
    s_Again.again = true;
    CHECK(Encode(s_Again).size() == 5);
    CHECK(Decode(Encode(s_Again), s_Read) && s_Read.epoch == 5 && s_Read.again);
}

// A connection takes no packet that answers one of ours it never sent: an old connection's
// packet from the same address, still on its way when the partner's new one began. Taken, it
// moved the count past every packet of the new one, which all read as old from then on.
TEST(Connection_TakesNoPacketAnsweringNumbersItNeverSent) {
    const Endpoint c_Host { 0x0A000001, 47047 }, c_Client { 0x0A000002, 50000 };
    std::vector<std::vector<uint8_t>> s_Out;

    // The old pair, a while into their connection.
    Connection s_OldClient(c_Host, 25000), s_OldHost(c_Client, 39000);
    for (int i = 0; i < 40; ++i) {
        s_OldClient.SendUnreliable(MsgType::Pose, { 1 });
        s_OldClient.Flush(i * 0.05, s_Out);
        for (auto& p : s_Out) s_OldHost.Receive(p.data(), p.size(), i * 0.05);
        s_Out.clear();
        s_OldHost.SendUnreliable(MsgType::Pose, { 2 });
        s_OldHost.Flush(i * 0.05, s_Out);
        for (auto& p : s_Out) s_OldClient.Receive(p.data(), p.size(), i * 0.05);
        s_Out.clear();
    }

    // The old client's last packet, held up on the way.
    s_OldClient.SendUnreliable(MsgType::Pose, { 3 });
    s_OldClient.Flush(2.0, s_Out);
    const auto s_Late = s_Out[0];
    s_Out.clear();

    // The client's new connection, numbered just below the old one, says hello; the host's new
    // connection takes it and answers.
    Connection s_Client(c_Host, 24990), s_Host(c_Client, 44000);
    s_Client.RequireAnswer();
    s_Client.SendReliable(MsgType::Hello, { 4 });
    s_Client.Flush(2.1, s_Out);
    REQUIRE(s_Host.Receive(s_Out[0].data(), s_Out[0].size(), 2.1));
    s_Out.clear();
    s_Host.SendReliable(MsgType::Welcome, { 5 });
    s_Host.Flush(2.1, s_Out);
    REQUIRE(s_Client.Receive(s_Out[0].data(), s_Out[0].size(), 2.15));
    s_Out.clear();

    // The old packet comes: not taken.
    CHECK(!s_Host.Receive(s_Late.data(), s_Late.size(), 2.2));

    // The new connection's next message still counts.
    s_Client.SendReliable(MsgType::SceneReady, { 6 });
    s_Client.Flush(2.25, s_Out);
    for (auto& p : s_Out) CHECK(s_Host.Receive(p.data(), p.size(), 2.3));
    Message s_Msg;
    bool s_Ready = false;
    while (s_Host.PopMessage(s_Msg)) s_Ready |= s_Msg.type == MsgType::SceneReady;
    CHECK(s_Ready);
}

// ---- 0.15.0 sync fix 29: the line between the two games --------------------------------------------------

// Finding code: the same places as looking at every byte, whatever the pattern and wherever it lies.
TEST(Search29_FindsWhatAPlainSearchFinds) {
    std::mt19937 s_Rng(2901);
    std::vector<uint8_t> s_Code(6000);
    // (Few different bytes: many near misses.)
    static constexpr uint8_t c_Bytes[] = { 0x48, 0x8B, 0x05, 0xE8, 0xC3, 0x00, 0x74 };
    int s_Found = 0;

    for (int s_Round = 0; s_Round < 60; ++s_Round) {
        for (auto& b : s_Code)
            b = c_Bytes[s_Rng() % std::size(c_Bytes)];

        const size_t s_Size = 1 + s_Rng() % 40;
        std::string s_Text;
        std::vector<int> s_Plain;

        // Half of them taken from the code itself, from anywhere up to its very last byte.
        const size_t s_From = s_Round % 4 == 0 ? s_Code.size() - s_Size : s_Rng() % (s_Code.size() - s_Size);

        for (size_t i = 0; i < s_Size; ++i) {
            const bool s_Any = s_Rng() % 4 == 0;
            const int s_Byte = s_Round % 2 ? c_Bytes[s_Rng() % std::size(c_Bytes)] : s_Code[s_From + i];
            char s_Hex[8];
            std::snprintf(s_Hex, sizeof(s_Hex), s_Any ? "? " : "%02X ", s_Byte);
            s_Text += s_Hex;
            s_Plain.push_back(s_Any ? -1 : s_Byte);
        }

        const CodePattern s_Pattern(s_Text.c_str());
        CHECK(s_Pattern.Size() == s_Size);

        for (size_t s_Start = 0; s_Start + s_Size <= s_Code.size();) {
            ptrdiff_t s_Want = -1;

            for (size_t i = s_Start; i + s_Size <= s_Code.size() && s_Want < 0; ++i) {
                bool s_Fits = true;

                for (size_t k = 0; k < s_Size && s_Fits; ++k)
                    s_Fits = s_Plain[k] < 0 || s_Code[i + k] == s_Plain[k];

                if (s_Fits)
                    s_Want = static_cast<ptrdiff_t>(i);
            }

            const ptrdiff_t s_Got = s_Pattern.FirstIn(s_Code.data(), s_Code.size(), s_Start);
            REQUIRE(s_Got == s_Want);

            if (s_Got < 0)
                break;

            ++s_Found;
            s_Start = static_cast<size_t>(s_Got) + 1 + (s_Size < 5 ? 97 : 0);
        }
    }

    CHECK(s_Found > 100);
    // Longer than all there is; nothing at all.
    const uint8_t s_Two[] = { 1, 2 };
    CHECK(CodePattern("01 02 03").FirstIn(s_Two, 2) == -1);
    CHECK(CodePattern("01 02").FirstIn(s_Two, 2) == 0);
    CHECK(CodePattern("").FirstIn(s_Two, 2) == -1);
}

TEST(Pose29_FourAtATimeIsTheSame) {
    std::mt19937 s_Rng(2902);
    std::uniform_real_distribution<float> s_Dist(-1.f, 1.f);
    const auto Any = [&] { return Normalize(Quat { s_Dist(s_Rng), s_Dist(s_Rng), s_Dist(s_Rng), s_Dist(s_Rng) }); };
    std::vector<Quat> a, b, s_Out(231);

    for (int i = 0; i < 231; ++i) {
        a.push_back(Any());
        b.push_back(i % 5 == 0 ? Quat { -a[i].x, -a[i].y, -a[i].z, -a[i].w } : Any());
    }

    // (Opposite each other: no way between them to speak of, but still a rotation.)
    a[7] = { 0.f, 0.f, 0.f, 1.f };
    b[7] = { 0.f, 0.f, 0.f, 0.f };

    for (const float t : { 0.f, 0.3f, 0.5f, 1.f }) {
        NlerpAll(a.data(), b.data(), s_Out.data(), a.size(), t);

        for (size_t i = 0; i < a.size(); ++i) {
            CHECK_MSG(i == 7 || AngleBetween(s_Out[i], Nlerp(a[i], b[i], t)) < 0.002f, "bone %zu at %.1f", i, t);
            CHECK(std::fabs(Dot(s_Out[i], s_Out[i]) - 1.f) < 0.001f);
        }
    }

    // Which bones turned: those turned by more than the least, no others.
    std::vector<Quat> s_Now = a;
    // (Turned about X first: q * (sin, 0, 0, cos).)
    const auto Turned = [](const Quat& q, float p_Angle) {
        const float s = std::sin(p_Angle * 0.5f), c = std::cos(p_Angle * 0.5f);
        return Normalize(Quat { q.x * c + q.w * s, q.y * c + q.z * s, q.z * c - q.y * s, q.w * c - q.x * s });
    };
    const float s_Same = std::cos(0.01f * 0.5f);
    size_t s_Want = 0;

    for (size_t i = 0; i < s_Now.size(); ++i) {
        const float s_By = i % 3 == 0 ? 0.03f : i % 3 == 1 ? 0.003f : 0.f;
        s_Now[i] = Turned(a[i], s_By);
        s_Want += i % 3 == 0;
    }

    std::vector<uint8_t> s_Bits(29, 0xFF);
    CHECK(ChangedBones(s_Now.data(), a.data(), a.size(), s_Same, s_Bits.data()) == s_Want);

    for (size_t i = 0; i < a.size(); ++i)
        CHECK(((s_Bits[i / 8] >> (i % 8)) & 1) == (i % 3 == 0));
}

TEST(Pose29_DeltaRoundTripsAndLiesOnItsBase) {
    std::mt19937 s_Rng(2903);
    std::uniform_real_distribution<float> s_Dist(-1.f, 1.f);
    Pose s_Base;

    for (int i = 0; i < 231; ++i)
        s_Base.rotations.push_back(Normalize(Quat { s_Dist(s_Rng), s_Dist(s_Rng), s_Dist(s_Rng), s_Dist(s_Rng) }));

    MsgPoseDelta m, o;
    m.epoch = 3;
    m.stamp = 0xFFFFFFF0u;
    m.number = 200;
    m.base = 198;
    m.full = false;
    m.pose = s_Base;
    m.pose.pelvisPos = { 0.f, 0.1f, 0.9f };
    m.changed.assign(29, 0);

    for (const int i : { 0, 9, 100, 230 }) {
        m.pose.rotations[i] = Quat { 0.6f, 0.f, 0.8f, 0.f };
        m.changed[i / 8] |= static_cast<uint8_t>(1u << (i % 8));
    }

    const auto s_Bytes = Encode(m);
    CHECK_MSG(s_Bytes.size() < 90, "%zu bytes", s_Bytes.size());
    REQUIRE(Decode(s_Bytes, o));
    CHECK(o.stamp == 0xFFFFFFF0u && o.number == 200 && o.base == 198 && !o.full);
    REQUIRE(o.Lay(s_Base));

    for (size_t i = 0; i < 231; ++i)
        CHECK(AngleBetween(o.pose.rotations[i], m.pose.rotations[i]) < 0.005f);

    // Another skeleton's pose is no base for it, and every whole one fits a packet.
    Pose s_Other;
    s_Other.rotations.resize(60);
    REQUIRE(Decode(s_Bytes, o));
    CHECK(!o.Lay(s_Other));
    m.full = true;
    m.pose.rotations.resize(kMaxPoseBones);
    CHECK(Encode(m).size() <= kMaxMessageSize);

    // Broken ones don't get through.
    m.full = false;
    m.pose.rotations.resize(12);
    m.changed = { 0xFF, 0xFF }; // bits past the last bone
    CHECK(!Decode(Encode(m), o));
}

namespace {
// Two connections with p_Loss of the packets lost and p_Delay s one way, stepped at 100 Hz. How long each reliable
// message took is told to p_Took.
struct Lossy {
    // (Their counts begin anywhere, as in a session.)
    Connection a, b;
    std::mt19937 rng;
    double loss, delay, t = 0.0;
    std::vector<std::pair<double, std::vector<uint8_t>>> toA, toB;
    std::map<int, double> sentAt;
    std::vector<double> took;
    int next = 0;

    Lossy(uint32_t p_Seed, double p_Loss, double p_Delay, uint16_t p_First = 0) :
        a(Endpoint { 1, 1 }, p_First), b(Endpoint { 2, 2 }, static_cast<uint16_t>(p_First + 777)), rng(p_Seed), loss(p_Loss), delay(p_Delay) {}

    void Send() {
        ByteWriter w;
        w.U32(static_cast<uint32_t>(next));
        sentAt[next++] = t;
        a.SendReliable(MsgType::MissionEvent, w.Data());
    }

    void Step() {
        t += 0.01;
        std::uniform_real_distribution<double> s_Unit(0.0, 1.0);

        for (int s_Side = 0; s_Side < 2; ++s_Side) {
            Connection& s_From = s_Side ? b : a;
            auto& s_Way = s_Side ? toA : toB;
            // (Something goes each way all the time, as in a mission.)
            s_From.SendUnreliable(MsgType::AvatarState, std::vector<uint8_t>(40, 1), { 1, static_cast<uint64_t>(next) });
            std::vector<std::vector<uint8_t>> s_Out;
            s_From.Flush(t, s_Out);

            for (auto& s_Packet : s_Out)
                if (s_Unit(rng) >= loss)
                    s_Way.push_back({ t + delay, std::move(s_Packet) });
        }

        for (int s_Side = 0; s_Side < 2; ++s_Side) {
            Connection& s_To = s_Side ? a : b;
            auto& s_Way = s_Side ? toA : toB;

            for (auto s_It = s_Way.begin(); s_It != s_Way.end();) {
                if (s_It->first > t) {
                    ++s_It;
                    continue;
                }

                s_To.Receive(s_It->second.data(), s_It->second.size(), t);
                s_It = s_Way.erase(s_It);
            }
        }

        Message m;

        while (a.PopMessage(m)) {}

        while (b.PopMessage(m))
            if (m.type == MsgType::MissionEvent) {
                ByteReader r(m.payload);
                uint32_t s_Id = 0;
                r.U32(s_Id);
                took.push_back(t - sentAt[static_cast<int>(s_Id)]);
            }
    }
};
}

// A lost event is noticed by the packets after it, not by waiting for it; with spare copies most never wait at all.
TEST(Link29_LostEventsGoAgainAtOnce) {
    double s_Average[2] {}, s_Worst[2] {};
    uint64_t s_Spares[2] {};

    // (What they take on a line that loses nothing, in these steps.)
    Lossy s_Clean(1, 0.0, 0.05);
    double s_Least = 0.0;

    for (int i = 0; i < 40000; ++i) {
        if (i % 20 == 0)
            s_Clean.Send();

        s_Clean.Step();
    }

    for (const double s_Took : s_Clean.took)
        s_Least += s_Took / s_Clean.took.size();

    for (int s_Safe = 0; s_Safe < 2; ++s_Safe) {
        Lossy l(2904, 0.12, 0.05);
        l.a.SetLossy(s_Safe != 0);

        for (int i = 0; i < 40000; ++i) {
            if (i % 20 == 0)
                l.Send();

            l.Step();
        }

        for (int i = 0; i < 300; ++i)
            l.Step();

        CHECK_MSG(l.took.size() == 2000, "%zu of 2000 came", l.took.size());

        for (const double s_Took : l.took) {
            s_Average[s_Safe] += s_Took / l.took.size();
            s_Worst[s_Safe] = std::max(s_Worst[s_Safe], s_Took);
        }

        s_Spares[s_Safe] = l.a.Stats().spares;
        CHECK_MSG(std::fabs(l.a.Stats().outLossPercent - 12.0) < 6.0, "%.1f%% lost", l.a.Stats().outLossPercent);
        CHECK(l.a.Stats().packetsLost > 3000);
    }

    CHECK(s_Spares[0] == 0 && s_Spares[1] >= 1700);
    CHECK_MSG(s_Average[0] < s_Least + 0.035, "%.0f ms on average, %.0f at worst", s_Average[0] * 1000.0, s_Worst[0] * 1000.0);
    CHECK_MSG(s_Average[1] < s_Least + 0.008, "%.0f ms on average, %.0f at worst", s_Average[1] * 1000.0, s_Worst[1] * 1000.0);
    printf("    12%% lost: events take %.0f ms on average, %.0f with spare copies, %.0f when nothing is lost\n", s_Average[0] * 1000.0, s_Average[1] * 1000.0, s_Least * 1000.0);
}

// On a line that loses nothing next to nothing is sent twice, though packets overtake each other.
TEST(Link29_OvertakingIsNoLoss) {
    for (const double s_Most : { 0.03, 0.08 }) {
        Lossy l(2905, 0.0, 0.04);
        std::uniform_real_distribution<double> s_Jitter(0.0, s_Most);

        for (int i = 0; i < 3000; ++i) {
            if (i % 15 == 0)
                l.Send();

            l.Step();

            for (auto* s_Way : { &l.toA, &l.toB })
                if (!s_Way->empty())
                    s_Way->back().first = l.t + 0.04 + s_Jitter(l.rng);
        }

        // (Up to eight places back: one in a hundred.)
        const uint64_t s_Taken = l.a.Stats().packetsLost + l.b.Stats().packetsLost;
        CHECK_MSG(s_Taken < (s_Most < 0.05 ? 5u : 120u), "%llu of 6000 taken for lost", static_cast<unsigned long long>(s_Taken));
        CHECK_MSG(l.a.Stats().resends < 10, "%llu sent again", static_cast<unsigned long long>(l.a.Stats().resends));
    }
}

// Losses are noticed from the start, wherever the packets' count begins.
TEST(Link29_LossesAreSeenWhereverTheCountBegins) {
    for (const uint32_t s_First : { 0u, 5u, 9000u, 32760u, 32768u, 33000u, 50000u, 65530u }) {
        Lossy l(2911, 0.2, 0.03, static_cast<uint16_t>(s_First));

        for (int i = 0; i < 500; ++i)
            l.Step();

        CHECK_MSG(l.a.Stats().packetsLost > 60 && l.b.Stats().packetsLost > 60, "from %u: %llu and %llu of about 100 seen", s_First,
            static_cast<unsigned long long>(l.a.Stats().packetsLost), static_cast<unsigned long long>(l.b.Stats().packetsLost));
    }
}

// What went in a packet is told back once: arrived or lost, never both, never neither.
TEST(Link29_FateOfEverythingSentIsTold) {
    for (const double s_Loss : { 0.0, 0.3 }) {
        Lossy l(2906, s_Loss, 0.03);
        std::map<int, int> s_Fate;
        int s_Sent = 0;

        for (int i = 0; i < 900; ++i) {
            if (i < 700) {
                l.a.SendUnreliable(MsgType::Pose, std::vector<uint8_t>(20, 2), { 7, static_cast<uint64_t>(s_Sent) });
                ++s_Sent;
            }

            l.Step();

            for (const auto& s_Tag : l.a.TakeArrived())
                if (s_Tag.kind == 7)
                    s_Fate[static_cast<int>(s_Tag.value)] += 1;

            for (const auto& s_Tag : l.a.TakeLost())
                if (s_Tag.kind == 7)
                    s_Fate[static_cast<int>(s_Tag.value)] += 1000;
        }

        int s_Arrived = 0, s_Lost = 0, s_Odd = 0;

        for (const auto& [s_Id, s_Times] : s_Fate)
            ++(s_Times == 1 ? s_Arrived : s_Times == 1000 ? s_Lost : s_Odd);

        CHECK_MSG(s_Odd == 0, "%d told twice", s_Odd);
        CHECK_MSG(s_Arrived + s_Lost >= s_Sent - 2, "%d of %d told", s_Arrived + s_Lost, s_Sent);
        CHECK(s_Loss > 0.0 ? s_Lost > 120 : s_Lost == 0);
    }
}

namespace {
// A runner at 4 m/s sent every p_Every s, each update coming p_Late(i) s later than the line's 20 ms, shown at
// 100 frames a second. What it looked like from second 2 on.
struct Shown {
    double behind = 0.0;   // s, on average
    double unevenest = 0.0; // the fastest it ever moved against how fast it runs
    double stood = 0.0;    // s it didn't move at all
    double back = 0.0;     // m, the furthest it went backwards
};

Shown ShowRunner(double p_Every, const std::function<double(int)>& p_Late, double p_Carry) {
    SnapshotBuffer b(0.1);
    b.SetStamps(kStampsPerSecond);
    b.SetHoldGap(0.35);
    b.SetCarry(p_Carry);
    struct Coming {
        double at;
        uint32_t stamp;
        Transform xf;
    };
    std::vector<Coming> s_Way;

    for (int i = 0; i * p_Every < 14.0; ++i) {
        Transform x;
        x.pos = { static_cast<float>(4.0 * i * p_Every), 0.f, 0.f };
        s_Way.push_back({ i * p_Every + 0.02 + p_Late(i), static_cast<uint32_t>(std::lround(i * p_Every * kStampsPerSecond)), x });
    }

    std::stable_sort(s_Way.begin(), s_Way.end(), [](const Coming& a, const Coming& c) { return a.at < c.at; });
    Shown s;
    size_t s_Next = 0;
    double s_Was = 0.0;
    int s_Frames = 0;

    for (double t = 0.0; t < 13.0; t += 0.01) {
        for (; s_Next < s_Way.size() && s_Way[s_Next].at <= t; ++s_Next)
            b.Push(s_Way[s_Next].at, s_Way[s_Next].stamp, s_Way[s_Next].xf);

        b.Retarget(b.Wanted(0.0, 0.5));
        Transform x;

        if (!b.Sample(t, x))
            continue;

        if (t > 2.0) {
            const double s_Speed = (x.pos.x - s_Was) / 0.01 / 4.0;
            s.behind += t - x.pos.x / 4.0;
            s.unevenest = std::max(s.unevenest, s_Speed);
            s.stood += s_Speed < 0.02 ? 0.01 : 0.0;
            s.back = std::max(s.back, s_Was - x.pos.x);
            ++s_Frames;
        }

        s_Was = x.pos.x;
    }

    s.behind /= std::max(1, s_Frames);
    return s;
}
}

TEST(Playback29_CloseBehindAndSmooth) {
    // One PC: every 11 ms, on time.
    Shown s = ShowRunner(1.0 / 90.0, [](int) { return 0.0; }, 0.1);
    CHECK_MSG(s.behind < 0.045, "%.0f ms behind", s.behind * 1000.0);
    CHECK_MSG(s.unevenest < 1.12 && s.stood == 0.0 && s.back <= 0.0, "up to %.2f times its speed, stood %.2f s", s.unevenest, s.stood);

    // A home network's jitter.
    std::mt19937 s_Rng(2907);
    std::uniform_real_distribution<double> s_Jitter(0.0, 0.012);
    s = ShowRunner(1.0 / 60.0, [&](int) { return s_Jitter(s_Rng); }, 0.1);
    CHECK_MSG(s.behind < 0.07, "%.0f ms behind", s.behind * 1000.0);
    CHECK_MSG(s.unevenest < 1.2 && s.stood == 0.0 && s.back <= 0.0, "up to %.2f times its speed, stood %.2f s", s.unevenest, s.stood);
}

// The line stops for a tenth of a second now and then (Wi-Fi does), and everything comes at once after it.
TEST(Playback29_AShortBreakIsRunThrough) {
    const auto s_Breaks = [](int i) {
        const double s_In = std::fmod(i / 60.0, 3.0);
        return s_In > 2.0 && s_In < 2.1 ? 2.1 - s_In : 0.0;
    };
    const Shown s_With = ShowRunner(1.0 / 60.0, s_Breaks, 0.1), s_Without = ShowRunner(1.0 / 60.0, s_Breaks, 0.0);
    CHECK_MSG(s_With.stood == 0.0, "stood %.2f s", s_With.stood);
    CHECK_MSG(s_With.unevenest < 1.6, "up to %.2f times its speed", s_With.unevenest);
    CHECK_MSG(s_With.back < 0.002, "%.3f m back", s_With.back);
    CHECK_MSG(s_Without.stood > 0.0, "the test means nothing: it never ran dry");
    printf("    a break of 100 ms every 3 s: %.0f ms behind, at most %.2f times its speed (without carrying on: %.2f, stood %.2f s)\n", s_With.behind * 1000.0, s_With.unevenest,
        s_Without.unevenest, s_Without.stood);
}

// Our own slow frame reads four packets at once: they came in time, and nothing is shown further behind for it.
TEST(Playback29_OurSlowFramesArentTheLines) {
    double s_Delay[2];

    for (int s_Knows = 0; s_Knows < 2; ++s_Knows) {
        SnapshotBuffer b(0.1);
        b.SetStamps(kStampsPerSecond);
        int s_Next = 0;

        for (double t = 0.0; t < 6.0; t += std::fmod(t, 1.0) < 0.01 ? 0.12 : 0.01) {
            for (; s_Next / 60.0 + 0.005 <= t; ++s_Next) {
                Transform x;
                b.Push(s_Knows ? s_Next / 60.0 + 0.005 : t, static_cast<uint32_t>(std::lround(s_Next / 60.0 * kStampsPerSecond)), x);
            }

            b.Retarget(b.Wanted(0.0, 0.5));
            Transform x;
            b.Sample(t, x);
        }

        s_Delay[s_Knows] = b.Delay();
    }

    CHECK_MSG(s_Delay[1] < 0.035 && s_Delay[0] > s_Delay[1] * 1.5, "%.0f ms when it knows when they came, %.0f when not", s_Delay[1] * 1000.0, s_Delay[0] * 1000.0);
}

// The clock runs out after five days, and nothing that is shown is kept twice.
TEST(Playback29_ClockWrapsAndOldOnesGo) {
    SnapshotBuffer b(0.05);
    b.SetStamps(kStampsPerSecond);
    uint32_t s_Stamp = 0xFFFFFFFFu - 5000;

    for (int i = 0; i < 300; ++i) {
        Transform x;
        x.pos.x = static_cast<float>(i);
        b.Push(i * 0.01, s_Stamp, x);
        s_Stamp += 100;
        REQUIRE(b.Sample(i * 0.01, x));

        if (i > 20)
            CHECK_MSG(std::fabs(x.pos.x - (i - 5)) < 1.1f, "%d shows %.1f", i, x.pos.x);
    }

    CHECK_MSG(b.Kept() < 12, "%zu kept", b.Kept());
}

// Two games on one PC, the frame rates they could do together (the second one has the harder time).
namespace {
struct Shared29 {
    FramePace a, b;
    FrameGrid gridA, gridB;
    double aWork, bWork; // s of work a frame takes with the PC to itself
    double t = 0.0;
    // Each one's frame in progress: work left, when it may begin.
    double leftA = 0.0, leftB = 0.0, untilA = 0.0, untilB = 0.0, startA = 0.0, startB = 0.0, waitA = 0.0, waitB = 0.0;
    std::vector<double> framesA, framesB;

    Shared29(double p_A, double p_B) : aWork(p_A), bWork(p_B) {
        leftA = p_A;
        leftB = p_B;
    }

    // The PC gives all of itself to whoever works, half each when both do.
    void Run(double p_Seconds) {
        constexpr double c_Step = 0.0001;
        framesA.clear();
        framesB.clear();

        for (const double s_End = t + p_Seconds; t < s_End;) {
            t += c_Step;
            const bool s_A = t >= untilA, s_B = t >= untilB;
            const double s_Each = s_A && s_B ? c_Step * 0.5 : c_Step;

            if (s_A && (leftA -= s_Each) <= 0.0)
                Next(a, gridA, aWork, leftA, untilA, startA, waitA, framesA);

            if (s_B && (leftB -= s_Each) <= 0.0)
                Next(b, gridB, bWork, leftB, untilB, startB, waitB, framesB);

            PaceNews s_News;

            if (a.NewsDue(t, s_News))
                b.Partner(s_News, t);

            if (b.NewsDue(t, s_News))
                a.Partner(s_News, t);
        }
    }

    void Next(FramePace& p, FrameGrid& g, double p_Work, double& p_Left, double& p_Until, double& p_Start, double& p_Wait, std::vector<double>& p_Frames) {
        const double s_Until = std::max(t, g.Next(t, p.Least()));
        const double s_Waited = s_Until - t;
        p.Frame(s_Until - p_Start, s_Waited, t);
        p_Frames.push_back(s_Until - p_Start);
        p_Start = p_Until = s_Until;
        p_Wait = s_Waited;
        p_Left = p_Work;
    }

    static double Fps(const std::vector<double>& p_Frames) {
        double s_Sum = 0.0;

        for (const double f : p_Frames)
            s_Sum += f;

        return p_Frames.empty() ? 0.0 : p_Frames.size() / s_Sum;
    }
};
}

TEST(Pace29_TheFasterGameMakesRoomForTheSlower) {
    // One has 4 ms of work a frame, the other 7: side by side 125 and 71 frames a second.
    Shared29 s_Off(0.004, 0.007), s_On(0.004, 0.007);
    s_On.a.even = s_On.b.even = true;
    s_Off.Run(20.0);
    s_On.Run(20.0);
    s_Off.Run(10.0);
    s_On.Run(10.0);
    const double a0 = Shared29::Fps(s_Off.framesA), b0 = Shared29::Fps(s_Off.framesB), a1 = Shared29::Fps(s_On.framesA), b1 = Shared29::Fps(s_On.framesB);
    CHECK_MSG(b1 > b0 * 1.08, "the slower one: %.0f before, %.0f now", b0, b1);
    CHECK_MSG(a1 >= b1 * 0.97, "the faster one fell behind: %.0f against %.0f", a1, b1);
    // (Never more than a quarter given, by its own measure of what it could do.)
    CHECK_MSG(a1 > a0 * 0.68, "the faster one: %.0f before, %.0f now", a0, a1);
    printf("    %.0f and %.0f frames a second before, %.0f and %.0f with the faster one making room\n", a0, b0, a1, b1);
}

TEST(Pace29_LeavesThemAloneOtherwise) {
    // Alike already: neither is held, and neither drags the other down and down.
    Shared29 s_Alike(0.005, 0.0051);
    s_Alike.a.even = s_Alike.b.even = true;
    s_Alike.Run(60.0);
    const double s_A = Shared29::Fps(s_Alike.framesA), s_B = Shared29::Fps(s_Alike.framesB);
    CHECK_MSG(s_A > 95.0 && s_B > 93.0, "%.0f and %.0f of 100", s_A, s_B);

    // The other one crawls: 60 a second is the least, whatever it does.
    FramePace p;
    p.even = true;
    double t = 0.0;

    for (int i = 0; i < 4000; ++i) {
        const double s_Took = std::max(1.0 / 140.0, p.Least());
        t += s_Took;
        p.Partner({ 20.0, 20.0 }, t);
        p.Frame(s_Took, std::max(0.0, s_Took - 1.0 / 140.0), t);
    }

    CHECK_MSG(p.Fps() > 100.0 && p.Fps() < 110.0, "%.0f of 140", p.Fps());

    // It stops telling (it left): let go within seconds.
    for (int i = 0; i < 3000; ++i) {
        const double s_Took = std::max(1.0 / 140.0, p.Least());
        t += s_Took;
        p.Frame(s_Took, std::max(0.0, s_Took - 1.0 / 140.0), t);
    }

    CHECK_MSG(p.Fps() > 138.0, "%.0f of 140", p.Fps());

    // One the player themselves limited to 60, though it could do as much: no reason to hold this one.
    for (int i = 0; i < 3000; ++i) {
        const double s_Took = std::max(1.0 / 140.0, p.Least());
        t += s_Took;
        p.Partner({ 60.0, 140.0 }, t);
        p.Frame(s_Took, std::max(0.0, s_Took - 1.0 / 140.0), t);
    }

    CHECK_MSG(p.Fps() > 138.0, "%.0f of 140", p.Fps());

    // Switched off, and the player's own limit.
    p.even = false;
    CHECK(p.Least() == 0.0);
    p.limit = 60.0;
    CHECK(std::fabs(p.Least() - 1.0 / 60.0) < 1e-9);

    PaceNews n;
    CHECK(DecodePace(EncodePace({ 87.3, 140.2 }), n) && std::fabs(n.fps - 87.3) < 0.06 && std::fabs(n.could - 140.2) < 0.06);
    CHECK(!DecodePace("", n) && !DecodePace("nan 5", n) && !DecodePace("60 -1", n) && !DecodePace("60", n));
}

TEST(Pace29_GridIsEven) {
    FrameGrid g;
    // Frames ready at uneven times, all in time for a 10 ms grid: shown exactly on it.
    std::mt19937 s_Rng(2908);
    std::uniform_real_distribution<double> s_Work(0.004, 0.0095);
    double t = 0.0, s_Last = -1.0;

    for (int i = 0; i < 500; ++i) {
        t = std::max(t, g.Next(t, 0.01));

        if (i > 2)
            CHECK_MSG(std::fabs(t - s_Last - 0.01) < 1e-6, "%.2f ms", (t - s_Last) * 1000.0);

        s_Last = t;
        t += s_Work(s_Rng);
    }

    // A long one isn't made up for by a burst of short ones.
    t += 0.08;
    s_Last = std::max(t, g.Next(t, 0.01));

    for (int i = 0; i < 5; ++i) {
        t = std::max(s_Last + 0.004, g.Next(s_Last + 0.004, 0.01));
        CHECK_MSG(t - s_Last > 0.0045, "%.2f ms", (t - s_Last) * 1000.0);
        s_Last = t;
    }

    CHECK(g.Next(5.0, 0.0) == 5.0);
}

TEST(Line29_MeasuresTheLine) {
    LineWatch w;
    LineState s;
    CHECK(!w.State(0.0, s));
    std::mt19937 s_Rng(2909);
    std::uniform_real_distribution<double> s_Unit(0.0, 1.0);
    std::vector<std::pair<double, Pulse>> s_Way;
    int s_Asked = 0;

    // 40 ms there and back, up to 6 more now and then, a tenth lost, the partner's clock 100 s ahead.
    for (double t = 0.0; t < 30.0; t += 0.001) {
        if (Pulse p; w.Due(t, p)) {
            ++s_Asked;

            if (s_Unit(s_Rng) >= 0.1) {
                const double s_Trip = 0.04 + s_Unit(s_Rng) * 0.006;
                p.kind = Pulse::Answer;
                p.answered = t + s_Trip * 0.5 + 100.0;
                s_Way.push_back({ t + s_Trip, p });
            }
        }

        for (auto s_It = s_Way.begin(); s_It != s_Way.end();) {
            if (s_It->first > t) {
                ++s_It;
                continue;
            }

            w.Answered(s_It->second, t);
            w.Answered(s_It->second, t); // (a copy of it)
            s_It = s_Way.erase(s_It);
        }
    }

    REQUIRE(w.State(30.0, s));
    CHECK_MSG(s_Asked > 140 && s_Asked < 170, "%d asked in 30 s", s_Asked);
    CHECK_MSG(s.rttMs > 40.0 && s.rttMs < 47.0 && s.bestMs >= 40.0 && s.bestMs < 42.0, "%.1f ms, best %.1f", s.rttMs, s.bestMs);
    CHECK_MSG(s.lossPercent > 1.0 && s.lossPercent < 25.0, "%.1f%% lost", s.lossPercent);
    CHECK_MSG(std::fabs(s.aheadBy - 100.0) < 0.004, "ahead by %.3f s", s.aheadBy);
    CHECK(s.heardAt > 28.0);

    // An answer to a question never asked, or with the time changed, counts for nothing.
    const double s_Was = s.rttMs;
    w.Answered({ Pulse::Answer, 99999, 29.0, 0.0 }, 30.0);
    CHECK(w.State(30.0, s) && s.rttMs == s_Was);

    // Packets that aren't questions.
    Pulse p { Pulse::Ask, 5, 1.0, 2.0 };
    const auto s_Bytes = p.Write();
    Pulse q;
    CHECK(q.Read(s_Bytes.data(), s_Bytes.size()) && q.id == 5 && q.asked == 1.0 && q.answered == 2.0);
    CHECK(!q.Read(s_Bytes.data(), s_Bytes.size() - 1));
    CHECK(!Connection::IsPacket(s_Bytes.data(), s_Bytes.size()));
}

TEST(Grade29_FindsWhatTheLineCarries) {
    // One home: all of it at once.
    LinkGrade g;
    CHECK(g.Level() == LinkGrade::kNormal);
    g.Step({ true, 3.0, 2.0, 0.0, false }, 1.0);
    CHECK(g.Level() == LinkGrade::kMost);

    // The internet, clean: up a step at a time.
    g.Reset();
    double t = 0.0;
    int s_At10 = -1;

    for (; t < 60.0; t += 0.5) {
        g.Step({ true, 45.0, 40.0, 0.5, false }, t);

        if (t == 10.0)
            s_At10 = g.Level();
    }

    CHECK_MSG(s_At10 == LinkGrade::kHigh && g.Level() == LinkGrade::kMost, "%d after 10 s, %d after a minute", s_At10, g.Level());

    // It can't carry the most: down in seconds, and tried again more and more seldom.
    int s_Changes = 0, s_Bad = 0, s_Steps = 0;

    for (const double s_End = t + 600.0; t < s_End; t += 0.5) {
        const int s_Was = g.Level();
        const bool s_Full = s_Was == LinkGrade::kMost;
        g.Step({ true, s_Full ? 160.0 : 45.0, 40.0, 0.5, false }, t);
        s_Changes += g.Level() != s_Was;
        s_Bad += s_Full;
        ++s_Steps;
    }

    CHECK_MSG(s_Changes <= 16 && s_Bad < s_Steps / 25, "changed %d times in ten minutes, too much for %.0f s", s_Changes, s_Bad * 0.5);

    // A poor radio: packets lost here and there don't lower it (sending less brings none of them back).
    const int s_Before = g.Level();

    for (const double s_End = t + 60.0; t < s_End; t += 0.5)
        g.Step({ true, 48.0, 40.0, 5.0, false }, t);

    CHECK(g.Level() >= s_Before);

    // Struggling for good: down to the least.
    for (const double s_End = t + 30.0; t < s_End; t += 0.5)
        g.Step({ true, 45.0, 40.0, 0.0, true }, t);

    CHECK(g.Level() == LinkGrade::kLow);
}
