#pragma once

#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "coop/BodyTracker.h"
#include "coop/Session.h"

// Stands in for HITMAN: a player, an optional partner stand-in, and NPCs walking circles.
class FakeWorld final : public coop::IGameWorld {
public:
    explicit FakeWorld(std::string p_Name) : name(std::move(p_Name)) {}

    bool IsInScene() const override { return inScene; }
    coop::SceneDesc CurrentScene() const override { return scene; }

    // The session's log lines ("category: text"), the last 4000 kept (the bot runs for hours).
    bool LogEnabled(coop::LogLevel p_Level) const override { return p_Level <= logLevel; }
    void Log(coop::LogLevel p_Level, const char* p_Category, const std::string& p_Text) override {
        logLines.push_back(std::string(coop::LogLevelName(p_Level)) + " " + p_Category + ": " + p_Text);

        if (logLines.size() > 4000)
            logLines.erase(logLines.begin(), logLines.begin() + 1000);
    }

    bool GetLocalAvatar(coop::Transform& p_Out) const override {
        if (!inScene)
            return false;

        p_Out = player;
        return true;
    }

    bool GetLocalOutfit(coop::OutfitDesc& p_Out) const override {
        if (!inScene || outfit.repositoryId.empty())
            return false;

        p_Out = outfit;
        return true;
    }

    void ShowRemoteAvatar(const coop::Transform& p_Xf) override {
        if (!remoteShown)
            ++remoteSpawns;

        remoteShown = true;
        remoteXf = p_Xf;
    }

    void HideRemoteAvatar() override {
        remoteShown = false;
        ++remoteHides;
    }

    bool GetLocalPose(coop::Pose& p_Out) override {
        if (!inScene || pose.rotations.empty())
            return false;

        p_Out = pose;
        return true;
    }

    void ShowRemotePose(const coop::Pose& p_Pose) override {
        remotePose = p_Pose;
        ++remotePoses;
    }

    bool GetLocalVictim(uint64_t& p_Id, coop::Transform& p_Xf, coop::Pose& p_Pose, uint8_t& p_Flags) override {
        if (!inScene || !victim.id)
            return false;

        p_Id = victim.id;
        p_Xf = victim.xf;
        p_Pose = victim.pose;
        p_Flags = victim.flags;
        return true;
    }

    void ShowRemoteVictim(uint64_t p_Id, const coop::Transform& p_Xf, const coop::Pose& p_Pose, uint8_t p_Flags) override {
        remoteVictim = { p_Id, p_Xf, p_Pose, p_Flags };
        ++remoteVictimPoses;
    }

    void ReleaseRemoteVictim() override {
        remoteVictim = {};
        ++remoteVictimReleases;
    }

    void SetRemoteOutfit(const coop::OutfitDesc& p_Outfit) override {
        remoteOutfit = p_Outfit;
        ++remoteOutfitChanges;
    }

    void ListNpcs(std::vector<coop::NpcState>& p_Out) const override {
        if (!inScene)
            return;

        for (const auto& [s_Id, s_Npc] : npcs) {
            p_Out.push_back(s_Npc);

            // The game's own eyes (see StepEyes): told to the session only when the world can tell.
            if (eyes) {
                const auto s_It = noticed.find(s_Id);
                p_Out.back().noticed = s_It == noticed.end() ? uint8_t(0) : static_cast<uint8_t>(s_It->second.first * 100.f);
                p_Out.back().seesUs = s_It != noticed.end() && s_It->second.second;
            }
        }
    }

    // How the game's own NPCs notice its 47, with the numbers of the game's files (HITMAN 3's shared sensor and
    // vision settings), for every NPC, a puppet too: far ahead within 30 degrees either side up to 25 m, all round
    // the front (95 degrees) up to 8 m, touching distance behind; one in ten knows 47's disguise is false (up to
    // 15 m). Full after 0.2 s at 5 m, 1 s at 10, 5 s at 25 for one trespassing; twice as fast in a fight; gone in 0.5 s.
    bool eyes = false;
    std::map<uint64_t, std::pair<float, bool>> noticed;

    static float Curve(float p_At, std::initializer_list<std::pair<float, float>> p_Points) {
        std::pair<float, float> s_Last { 0.f, 0.f };

        for (const auto& s_Point : p_Points) {
            if (p_At <= s_Point.first)
                return s_Last.second + (s_Point.second - s_Last.second) * (p_At - s_Last.first) / std::max(0.01f, s_Point.first - s_Last.first);

            s_Last = s_Point;
        }

        return -1.f; // beyond the last: never
    }

    void StepEyes(float p_Dt, const coop::MsgPlayerState& p_Player) {
        const bool s_Fight = p_Player.threat != coop::Threat_Calm;

        for (const auto& [s_Id, s_Npc] : npcs) {
            auto& [s_Much, s_Sees] = noticed[s_Id];
            const coop::Vec3 s_To = player.pos - s_Npc.xf.pos;
            const float s_Dist = coop::Length(s_To);
            s_Sees = false;

            // (Further and wider for one that is alert: 35 m, 60 degrees.)
            if (s_Npc.Alive() && !(s_Npc.flags & coop::NpcFlag_Pacified) && s_Dist <= (s_Fight ? 35.f : 25.f)) {
                // Its -Y, as in the game.
                const coop::Quat& q = s_Npc.xf.rot;
                const coop::Vec3 s_Facing { -2.f * (q.x * q.y - q.w * q.z), -(1.f - 2.f * (q.x * q.x + q.z * q.z)), -2.f * (q.y * q.z + q.w * q.x) };
                const float s_Cos = s_Dist > 0.01f ? coop::Dot(s_Facing, s_To) / s_Dist : 1.f;
                s_Sees = (s_Dist < 1.2f || (s_Dist <= 8.f && s_Cos >= -0.087f) || s_Cos >= (s_Fight ? 0.5f : 0.866f)) && LineOfSight(s_Npc.xf.pos, player.pos);
            }

            float s_Time = -1.f;

            if (s_Sees && s_Fight)
                s_Time = Curve(s_Dist, { { 5.f, 0.1f }, { 10.f, 0.5f }, { 15.f, 1.f }, { 20.f, 1.5f }, { 50.f, 2.f } });
            else if (s_Sees && (p_Player.flags & coop::PlayerFlag_Trespassing))
                s_Time = Curve(s_Dist, { { 5.f, 0.2f }, { 10.f, 1.f }, { 15.f, 2.f }, { 20.f, 3.5f }, { 25.f, 5.f } });
            else if (s_Sees && s_Id % 10 == 3)
                s_Time = Curve(s_Dist, { { 5.f, 0.5f }, { 8.f, 5.f }, { 15.f, 8.f } });

            s_Much = std::clamp(s_Much + (s_Time >= 0.f ? p_Dt / std::max(0.05f, s_Time) : -p_Dt / 0.5f), 0.f, 1.f);
        }
    }

    void SetNpcTransform(uint64_t p_Id, const coop::Transform& p_Xf) override {
        // A puppet whose placing doesn't take (as one whose legs walk it off between placings).
        if (unplaceable.count(p_Id))
            return;

        // Its body still walks out the orders it had when it became a puppet (see legs).
        if (const auto s_Legs = legsUntil.find(p_Id); s_Legs != legsUntil.end() && s_Legs->second > now)
            return;

        if (auto s_It = npcs.find(p_Id); s_It != npcs.end()) {
            s_It->second.xf = p_Xf;
            npcPhase[p_Id] = PhaseFromPosition(p_Id, p_Xf.pos);
            ++npcCorrections;
        }
    }

    void SetNpcPuppet(uint64_t p_Id, bool p_Puppet) override {
        if (p_Puppet) {
            // One in legsOneIn walks on for 4 to 30 s (as seen in the game's logs).
            if (puppets.insert(p_Id).second && legsOneIn > 0 && (p_Id * 7919 + ++legsCount * 104729) % legsOneIn == 0)
                legsUntil[p_Id] = now + 4.0 + static_cast<double>((p_Id + legsCount) % 27);
        }
        else {
            puppets.erase(p_Id);
            legsUntil.erase(p_Id);
        }
    }

    // Puppets whose bodies finish their old orders first, whatever the placings say.
    int legsOneIn = 0;
    uint64_t legsCount = 0;
    std::map<uint64_t, double> legsUntil;

    void ShowNpcPose(uint64_t p_Id, const coop::Pose& p_Pose) override { shownNpcPoses[p_Id] = p_Pose; }
    void ClearNpcPose(uint64_t p_Id) override { shownNpcPoses.erase(p_Id); }
    void WatchNpcPoses(const std::vector<uint64_t>& p_Ids) override { watchedNpcs = p_Ids; }

    bool GetNpcPose(uint64_t p_Id, coop::Pose& p_Out) override {
        const auto s_It = npcPoses.find(p_Id);

        if (s_It == npcPoses.end())
            return false;

        p_Out = s_It->second;
        return true;
    }

    // NPCs the game gave no Kill event for here (a puppet that only reads as dead).
    std::unordered_set<uint64_t> noKillEvent;
    bool KilledHere(uint64_t p_Id) const override { return !noKillEvent.count(p_Id); }
    std::unordered_set<uint64_t> provenKills; // the game's Kill event named this very NPC
    bool KillProven(uint64_t p_Id) const override { return provenKills.count(p_Id) != 0; }
    // Walls everywhere: no NPC sees our player (beyond SessionConfig::sightNear).
    bool blind = false;
    // Rooms: walls between half of the world's 12 m squares.
    bool walls = false;
    // NPCs face the way they walk (else they all face this world's up, and see no one beyond
    // sightNear): the soak test, where who they see hands them over all the time.
    bool faceWalk = false;
    bool LineOfSight(const coop::Vec3&, const coop::Vec3&) const override; // blind, walls

    // How many KillNpc calls for an NPC do nothing first (the game's kill didn't take: a target
    // in a setpiece or a scripted act, say).
    std::unordered_map<uint64_t, int> killFails;

    void KillNpc(uint64_t p_Id) override {
        ++killCalls[p_Id];
        // As in the game: a kill made for the partner raises no Kill event of ours (see KilledHere).
        noKillEvent.insert(p_Id);

        if (auto s_Fail = killFails.find(p_Id); s_Fail != killFails.end() && s_Fail->second > 0) {
            --s_Fail->second;
            return;
        }

        if (auto s_It = npcs.find(p_Id); s_It != npcs.end()) {
            s_It->second.flags &= ~coop::NpcFlag_Alive;
            downForPartner.insert(p_Id);
        }
    }

    int bodyResends = 0;
    void ResendBodies(bool p_OwnOnly) override {
        ++bodyResends;

        // As the plugin's ResendAllBodies: every body, where it lies and whether it is put away
        // (own only: not those put down for the partner that our 47 never handled).
        if (bodySync)
            for (const auto& [s_Id, s_Npc] : npcs)
                if (Down(s_Npc) && !draggedNow.count(s_Id) &&
                    !(p_OwnOnly && downForPartner.count(s_Id) && bodies[s_Id].handledAt < 0.0)) {
                    auto& s_Body = bodies[s_Id];
                    s_Body.agreed = s_Body.last = s_Npc.xf.pos;
                    s_Body.hidden = hiddenNpc.count(s_Id) != 0;
                    s_Body.handled = false;
                    itemChanges.push_back({ s_Id, static_cast<uint8_t>(coop::ItemFlag_Body | coop::ItemFlag_Again | (s_Body.hidden ? coop::ItemFlag_BodyHidden : 0)), s_Npc.xf });
                }
    }

    // Bodies (bodySync): what is told of them goes through coop::ScanBody as in the plugin, and the
    // partner's word is applied as the plugin's ApplyPeerBody does (a body moved where theirs is,
    // put away where they put it away).
    bool bodySync = false;
    double now = 0.0;                          // advanced by StepNpcs
    std::map<uint64_t, coop::BodyRecord> bodies;
    std::set<uint64_t> draggedNow;             // in our 47's hands this moment
    std::set<uint64_t> hiddenNpc;              // put away (in a container)
    std::set<uint64_t> downForPartner;         // killed or knocked out here for the partner
    std::map<uint64_t, coop::ItemChange> peerBodiesHeld; // the partner's word, waiting for our 47 to let go
    static bool Down(const coop::NpcState& n) { return !n.Alive() || (n.flags & coop::NpcFlag_Pacified); }

    void ScanBodies() {
        if (!bodySync || !inScene)
            return;

        // The partner's word on bodies that were in our 47's hands: applied now it let go.
        for (auto s_Held = peerBodiesHeld.begin(); s_Held != peerBodiesHeld.end();) {
            if (draggedNow.count(s_Held->first) || coop::BodyInOurHands(bodies[s_Held->first], now)) {
                ++s_Held;
                continue;
            }

            const coop::ItemChange s_Change = s_Held->second;
            s_Held = peerBodiesHeld.erase(s_Held);

            if (s_Change.flags & coop::ItemFlag_BodyHidden)
                ApplyPeerBody(s_Change);
        }

        for (const auto& [s_Id, s_Npc] : npcs) {
            if (!Down(s_Npc))
                continue;

            const auto [s_It, s_New] = bodies.try_emplace(s_Id);
            coop::BodyScan s_Scan;
            s_Scan.xf = s_Npc.xf;
            s_Scan.dragFlag = draggedNow.count(s_Id) != 0;
            s_Scan.hiddenFlag = hiddenNpc.count(s_Id) != 0;
            s_Scan.downForPartner = downForPartner.count(s_Id) != 0;
            s_Scan.haveLocal = true;
            s_Scan.local = player.pos;
            coop::ScanBody(s_Id, s_It->second, s_New, s_Scan, now, itemChanges);
        }
    }

    void ApplyPeerBody(const coop::ItemChange& p_Change) {
        auto s_It = npcs.find(p_Change.id);

        if (s_It == npcs.end() || !Down(s_It->second) || coop::PeerBodyIsStale(bodies[p_Change.id], p_Change.flags, now))
            return;

        // In our 47's hands: kept until it lets go (as the plugin does).
        if (!(p_Change.flags & coop::ItemFlag_Rest) && (draggedNow.count(p_Change.id) || coop::BodyInOurHands(bodies[p_Change.id], now))) {
            peerBodiesHeld[p_Change.id] = p_Change;
            return;
        }

        if (draggedNow.count(p_Change.id))
            return;

        auto& s_Body = bodies[p_Change.id];

        if (p_Change.flags & coop::ItemFlag_Rest) {
            if (downForPartner.count(p_Change.id) && !s_Body.handled && !s_Body.hidden && !s_Body.peerHidden)
                s_It->second.xf.pos = p_Change.xf.pos;

            return;
        }

        s_It->second.xf.pos = p_Change.xf.pos;
        s_Body.agreed = s_Body.last = p_Change.xf.pos;
        s_Body.stillSince = now;
        s_Body.handled = false;

        if (p_Change.flags & coop::ItemFlag_BodyHidden) {
            hiddenNpc.insert(p_Change.id);
            s_Body.hidden = s_Body.peerHidden = true;
        }
    }

    // The mission's targets (contract targets).
    std::unordered_set<uint64_t> targets;
    bool IsTarget(uint64_t p_Id) const override { return targets.count(p_Id) != 0; }
    // NPC names, for the logs.
    std::unordered_map<uint64_t, std::string> names;
    std::string NpcName(uint64_t p_Id) const override {
        const auto s_It = names.find(p_Id);
        return s_It != names.end() ? s_It->second : std::string();
    }

    void CollectItemChanges(std::vector<coop::ItemChange>& p_Out) override {
        ScanBodies();
        p_Out.insert(p_Out.end(), itemChanges.begin(), itemChanges.end());
        itemChanges.clear();
    }

    void ApplyPeerItem(const coop::ItemChange& p_Change) override {
        peerItems.push_back(p_Change);

        if (bodySync && (p_Change.flags & coop::ItemFlag_Body))
            ApplyPeerBody(p_Change);
    }
    void ResetItems() override { ++itemResets; }
    void CollectAlerts(std::vector<coop::NpcAlert>& p_Out) override { p_Out = alerts; }
    bool GetLocalSkeleton(std::vector<int16_t>& p_Out) override {
        p_Out = skeleton;
        return !skeleton.empty();
    }
    void SetRemoteSkeleton(const std::vector<int16_t>& p_Parents) override {
        remoteSkeleton = p_Parents;
        ++remoteSkeletons;
    }
    void ApplyPeerAlerts(const std::vector<coop::NpcAlert>& p_Alerts) override { peerAlerts = p_Alerts; }

    void OnPeerMissionEvent(const std::string& p_Name, const std::string& p_Json) override {
        peerEvents.push_back(p_Name + ":" + p_Json);
    }

    void Notify(const std::string& p_Text) override { notes.push_back(p_Text); }
    bool IsLocallyPaused() const override { return paused; }
    void SetPartnerPaused(bool p_Paused) override { heldPaused = p_Paused; }
    void RestartMission() override { ++restarts; }
    std::unordered_map<uint64_t, int> knockFails; // like killFails, for knock-outs
    void KnockOutNpc(uint64_t p_Id) override {
        ++knockOuts[p_Id];

        if (auto s_Fail = knockFails.find(p_Id); s_Fail != knockFails.end() && s_Fail->second > 0) {
            --s_Fail->second;
            return;
        }

        if (auto s_It = npcs.find(p_Id); s_It != npcs.end()) {
            s_It->second.flags |= coop::NpcFlag_Pacified;
            downForPartner.insert(p_Id);
        }
    }
    void OnPeerChat(const std::string& p_Text, bool p_Quick) override { chat.push_back((p_Quick ? "!" : "") + p_Text); }
    void OnPeerMark(uint64_t p_Id, const coop::Vec3& p_Pos, uint8_t p_Kind) override {
        marks.push_back({ p_Id, p_Pos });
        markKinds.push_back(p_Kind);
    }

    // Test helpers.
    void LoadScene(const coop::SceneDesc& p_Scene, int p_NpcCount, float p_PhaseOffset) {
        inScene = true;
        scene = p_Scene;
        npcs.clear();
        npcPhase.clear();

        for (int i = 0; i < p_NpcCount; ++i) {
            const uint64_t s_Id = 0x1000 + i;
            npcPhase[s_Id] = p_PhaseOffset;
            coop::NpcState s_Npc;
            s_Npc.id = s_Id;
            s_Npc.flags = coop::NpcFlag_Alive;
            s_Npc.xf.pos = NpcPosition(s_Id, p_PhaseOffset);
            npcs[s_Id] = s_Npc;
        }
    }

    void UnloadScene() {
        inScene = false;
        scene = {};
        npcs.clear();
    }

    // Every NPC walks its own circle at 1.2 m/s.
    void StepNpcs(float p_Dt) {
        now += p_Dt;

        for (auto& [s_Id, s_Npc] : npcs) {
            // Dead or knocked out: lies where it fell.
            const auto s_Legs = legsUntil.find(s_Id);
            const bool s_OnLegs = s_Legs != legsUntil.end() && s_Legs->second > now;

            if (!s_Npc.Alive() || (s_Npc.flags & coop::NpcFlag_Pacified) || (puppets.count(s_Id) && !s_OnLegs))
                continue;

            float& s_Phase = npcPhase[s_Id];
            s_Phase += p_Dt * 1.2f / Radius(s_Id);
            s_Npc.xf.pos = NpcPosition(s_Id, s_Phase);

            // Facing the way it walks (its -Y along its circle, in this world's x-z ground).
            if (faceWalk) {
                const float s_Yaw = 3.14159265f - s_Phase;
                const float s_C = std::cos(s_Yaw * 0.5f), s_B = std::sin(s_Yaw * 0.5f), s_S = 0.70710678f;
                s_Npc.xf.rot = { s_C * s_S, s_B * s_S, -s_B * s_S, s_C * s_S };
            }
        }
    }

    // How NPCs are spread out (the map tests set these for each map's size and crowd).
    static inline float spacing = 40.f;
    static inline float columns = 5.f;

    static float Radius(uint64_t p_Id) { return 5.f + static_cast<float>(p_Id % 7); }

    static coop::Vec3 Center(uint64_t p_Id) {
        const float s_I = static_cast<float>(p_Id - 0x1000);
        return { spacing * std::fmod(s_I, columns), 0.f, spacing * std::floor(s_I / columns) };
    }

    static coop::Vec3 NpcPosition(uint64_t p_Id, float p_Phase) {
        const coop::Vec3 s_C = Center(p_Id);
        const float s_R = Radius(p_Id);
        return { s_C.x + s_R * std::cos(p_Phase), 0.f, s_C.z + s_R * std::sin(p_Phase) };
    }

    static float PhaseFromPosition(uint64_t p_Id, coop::Vec3 p_Pos) {
        const coop::Vec3 s_C = Center(p_Id);
        return std::atan2(p_Pos.z - s_C.z, p_Pos.x - s_C.x);
    }

    std::string name;
    bool inScene = false;
    coop::SceneDesc scene;
    coop::Transform player;
    coop::OutfitDesc outfit { "fd56a934-f402-4b02-bdf7-9bf3d6ed9a2b", 0, 0 };

    bool remoteShown = false;
    coop::Transform remoteXf;
    coop::OutfitDesc remoteOutfit;
    coop::Pose pose;
    coop::Pose remotePose;
    int remotePoses = 0;

    struct Victim {
        uint64_t id = 0;
        coop::Transform xf;
        coop::Pose pose;
        uint8_t flags = 0;
    };
    Victim victim;       // the NPC our 47 is taking down (id 0: none)
    Victim remoteVictim; // the partner's, as last shown
    int remoteVictimPoses = 0;
    std::vector<coop::ItemChange> itemChanges; // ours, waiting to be collected
    std::vector<coop::ItemChange> peerItems;   // the partner's, as applied
    int itemResets = 0;
    std::vector<coop::NpcAlert> alerts;     // ours
    std::set<uint64_t> puppets;             // NPCs the partner runs (AI off here)
    std::set<uint64_t> unplaceable;         // SetNpcTransform does nothing for these
    coop::LogLevel logLevel = coop::LogLevel::Debug;
    std::vector<std::string> logLines;
    bool paused = false;                    // our player has a pause menu open
    bool heldPaused = false;                // held paused for the partner
    int restarts = 0;                       // restarted for the partner
    std::map<uint64_t, int> knockOuts;      // knocked out for the partner
    std::vector<std::string> chat;          // the partner's lines ("!" first: a quick message)
    std::vector<std::pair<uint64_t, coop::Vec3>> marks;
    std::vector<uint8_t> markKinds;
    std::map<uint64_t, coop::Pose> npcPoses;      // our NPCs' poses, as GetNpcPose gives them
    std::map<uint64_t, coop::Pose> shownNpcPoses; // the partner's NPCs' poses, as shown here
    std::vector<uint64_t> watchedNpcs;
    std::vector<int16_t> skeleton;          // ours
    std::vector<int16_t> remoteSkeleton;    // the partner's, as last received
    int remoteSkeletons = 0;
    std::vector<coop::NpcAlert> peerAlerts; // the partner's, as last applied
    int remoteVictimReleases = 0;
    int remoteSpawns = 0;
    int remoteHides = 0;
    int remoteOutfitChanges = 0;

    std::map<uint64_t, coop::NpcState> npcs;
    std::map<uint64_t, float> npcPhase;
    std::map<uint64_t, int> killCalls;
    int npcCorrections = 0;

    std::vector<std::string> notes;
    std::vector<std::string> peerEvents;
};

inline bool FakeWorld::LineOfSight(const coop::Vec3& a, const coop::Vec3& b) const {
    if (blind)
        return false;

    if (!walls)
        return true;

    const auto s_Cell = [](const coop::Vec3& v) { return static_cast<uint32_t>(static_cast<int>(std::floor(v.x / 12.f))) * 73856093u ^ static_cast<uint32_t>(static_cast<int>(std::floor(v.z / 12.f))) * 19349663u; };
    const uint32_t s_A = s_Cell(a), s_B = s_Cell(b);
    return s_A == s_B || ((s_A ^ s_B) >> 3) % 2 == 0;
}
