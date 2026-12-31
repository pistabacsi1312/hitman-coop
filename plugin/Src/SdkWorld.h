#pragma once

#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <tuple>
#include <atomic>
#include <unordered_map>
#include <unordered_set>

#include "coop/BodyTracker.h"
#include "coop/DoorTracker.h"
#include "coop/PinFilter.h"
#include "coop/HeldItems.h"
#include "coop/Flights.h"
#include "coop/HandProps.h"
#include "coop/ItemPins.h"
#include "coop/LevelNews.h"
#include "coop/LevelStates.h"
#include "coop/SharedFinds.h"
#include "coop/Shots.h"
#include "coop/Session.h"

#include "ItemWatch.h"
#include "Log.h"
#include "PartnerPuppet.h"
#include "PoseHook.h"
#include "WorldScript.h"

#include "Glacier/EntityFactory.h"
#include "Glacier/Enums.h"
#include "Glacier/ZEntity.h"
#include "Glacier/ZMath.h"
#include "Glacier/ZResource.h"

class ZActor;
class ZHM5ItemWeapon;
class ZGlobalOutfitKit;
class ZTemplateEntityFactory;
class IItem;
class IItemBase;

// IGameWorld backed by the running game through ZHMModSDK. Game thread only,
// except the toast list which the render thread reads under m_ToastMutex.
class SdkWorld final : public coop::IGameWorld {
public:
    // coop::IGameWorld
    bool IsInScene() const override { return m_InScene; }
    bool LogEnabled(coop::LogLevel p_Level) const override { return CoopLog::On(p_Level); }
    void Log(coop::LogLevel p_Level, const char* p_Category, const std::string& p_Text) override { CoopLog::Write(p_Level, p_Category, p_Text); }
    coop::SceneDesc CurrentScene() const override { return m_Scene; }
    bool GetLocalAvatar(coop::Transform& p_Out) const override;
    bool GetLocalOutfit(coop::OutfitDesc& p_Out) const override;
    void ShowRemoteAvatar(const coop::Transform& p_Xf) override;
    void HideRemoteAvatar() override;
    void SetRemoteOutfit(const coop::OutfitDesc& p_Outfit) override;
    bool GetLocalPose(coop::Pose& p_Out) override;
    void ShowRemotePose(const coop::Pose& p_Pose) override;
    bool GetLocalSkeleton(std::vector<int16_t>& p_Out) override;
    void SetRemoteSkeleton(const std::vector<int16_t>& p_Parents) override;
    bool GetLocalVictim(uint64_t& p_Id, coop::Transform& p_Xf, coop::Pose& p_Pose, uint8_t& p_Flags) override;
    void ShowRemoteVictim(uint64_t p_Id, const coop::Transform& p_Xf, const coop::Pose& p_Pose, uint8_t p_Flags) override;
    void ReleaseRemoteVictim() override;
    void ListNpcs(std::vector<coop::NpcState>& p_Out) const override;
    void SetNpcTransform(uint64_t p_Id, const coop::Transform& p_Xf) override;
    void SetNpcPuppet(uint64_t p_Id, bool p_Puppet) override;
    bool IsLocallyPaused() const override;
    void SetPartnerPaused(bool p_Paused) override;
    void RestartMission() override;
    // A restart we made for the partner: not told back to them (see HitmanCoop's scene load).
    bool TakeRestartForPartner() {
        const bool s_Was = m_RestartForPartner;
        m_RestartForPartner = false;
        return s_Was;
    }
    bool m_RestartForPartner = false;
    // The partner's restart, made from the frame update once our mission is playing and nothing of
    // ours holds it paused (see UpdateRestart).
    void UpdateRestart(bool p_Playing);
    double m_RestartAskedAt = -1.0;
    void ShowNpcPose(uint64_t p_Id, const coop::Pose& p_Pose) override;
    void ClearNpcPose(uint64_t p_Id) override;
    void WatchNpcPoses(const std::vector<uint64_t>& p_Ids) override;
    bool GetNpcPose(uint64_t p_Id, coop::Pose& p_Out) override;
    // Puppets asked for before the mission has run a few seconds (their AI must have set itself
    // up first, like the stand-in's), applied once it has.
    std::unordered_map<uint64_t, bool> m_PendingPuppets;
    // NPCs the session made puppets (run by the partner's game), so letting go of the partner's
    // victim leaves one of them a puppet.
    std::unordered_set<uint64_t> m_SessionPuppets;
    // Alert levels we raised for the partner's alerts (see ApplyPeerAlerts): let down again once
    // their alert ends, and never told back as ours.
    std::unordered_map<uint64_t, int32_t> m_RaisedForPeer;
    double m_PeerAlertsAt = -100.0;
    double m_SceneReadyAt = 0.0;
    void ApplyPendingPuppets();
    std::vector<PoseHook::Bone> m_NpcPoseBones;
    void KillNpc(uint64_t p_Id) override;
    void OnPeerMissionEvent(const std::string& p_Name, const std::string& p_Json) override;
    void CollectItemChanges(std::vector<coop::ItemChange>& p_Out) override;
    void ApplyPeerItem(const coop::ItemChange& p_Change) override;
    void ResetItems() override;
    void CollectAlerts(std::vector<coop::NpcAlert>& p_Out) override;
    void ApplyPeerAlerts(const std::vector<coop::NpcAlert>& p_Alerts) override;
    size_t m_PeerAlertCount = 0; // NPCs kept alert for the partner (test channel)
    void Notify(const std::string& p_Text) override;
    void KnockOutNpc(uint64_t p_Id) override;
    void ResendBodies(bool p_OwnOnly) override {
        m_ResendBodies = true;
        m_ResendOwnOnly = p_OwnOnly;
    }
    bool IsTarget(uint64_t p_Id) const override;
    std::string NpcName(uint64_t p_Id) const override;
    void OnPeerChat(const std::string& p_Text, bool p_Quick) override;
    void OnPeerMark(uint64_t p_Id, const coop::Vec3& p_Pos, uint8_t p_Kind) override;

    // Notifications come in kinds, each its own colour; the same line again within a few seconds
    // counts up instead of stacking.
    enum class ToastKind { Info, Partner, Chat, Warning };
    void NotifyAs(ToastKind p_Kind, const std::string& p_Text);

    // Marks: an NPC (followed as it moves) or a place, by our player or the partner, shown on
    // both screens for a while (Settings: how long, and how many each).
    void SetMarkRules(double p_Seconds, int p_Max) { m_MarkSeconds = p_Seconds; m_MaxMarks = p_Max; }
    double MarkSeconds() const { return m_MarkSeconds; }
    // What our player is aiming at (the screen centre): the NPC nearest the line of sight, or the
    // floor where that line meets it. False if neither.
    bool PickAimed(uint64_t& p_Id, coop::Vec3& p_Pos, std::string& p_Label);
    void AddMark(uint64_t p_Id, const coop::Vec3& p_Pos, bool p_Ours, const std::string& p_Label, bool p_Danger = false);
    // Our own mark on that NPC (or, for a place, within a few metres of it), if one is up: how
    // long ago it was made and whether it warns of danger.
    bool OurMarkOn(uint64_t p_Id, const coop::Vec3& p_Pos, double& p_Age, bool& p_Danger) const;
    // That one mark of ours or the partner's taken away.
    void RemoveMark(bool p_Ours, uint64_t p_Id, const coop::Vec3& p_Pos);
    // Once a frame: a marked NPC that went down takes its mark with it (and both are told).
    void UpdateMarks();
    void SetViewSize(float p_Width, float p_Height) { m_ViewWidth = p_Width; m_ViewHeight = p_Height; }
    // The partner's disguise as the game names it ("Kitchen Assistant"), or "their suit".
    std::string PartnerDisguise() const;
    // Our partner's pause holds ours this long at most (an AFK partner can't freeze our game).
    static constexpr double c_PauseHoldMax = 120.0;
    void UpdatePauseCap();
    // Soft system sounds for the partner's chat, marks and alerts.
    void SetSounds(bool p_On) { m_Sounds = p_On; }
    // The partner asked where we are (or we asked): their name tag and arrow pulse a few seconds.
    void Pulse() { m_PulseUntil = m_Now + 5.0; }
    // Distances said in feet instead of metres.
    void SetFeet(bool p_On) { m_Feet = p_On; }
    std::string Distance(float p_Metres) const;
    // Which partner notifications show (the chat log and history keep everything).
    void SetToastFilter(bool p_KillFeed, bool p_Challenges, bool p_Alerts, bool p_Chat) {
        m_ToastKillFeed = p_KillFeed;
        m_ToastChallenges = p_Challenges;
        m_ToastAlerts = p_Alerts;
        m_ToastChat = p_Chat;
    }
    // The partner's pause holds ours unless it is only their map or notebook and we said so.
    void SetPartnerMenuIgnored(bool p_Ignored) { m_PartnerMenuIgnored = p_Ignored; }
    // Mission events of ours first (ready checks, countdowns ...): true when it handled one.
    std::function<bool(const std::string&, const std::string&)> m_EventHook;
    // The partner's signal (Signal_*) over their head, and since when.
    int m_PartnerSignal = -1;
    double m_PartnerSignalAt = -100.0;
    // Living mission targets, for the radar's target assist.
    bool m_ListTargets = false;

    // What the overlay draws, gathered on the game thread each frame for the render thread.
    struct Overlay {
        bool inMission = false;
        bool hidden = false;        // a game menu or a cutscene: nothing drawn over it
        bool partnerShown = false;
        coop::Vec3 partnerHead;
        coop::Vec3 partnerFeet;
        float partnerDistance = 0.f;
        float partnerHeight = 0.f;  // metres above our 47 (below: negative)
        std::string partnerDisguise;
        // The partner's silhouette while our Instinct is held: their stand-in's bones in the world,
        // each with its parent's index (-1 for the root).
        bool instinct = false;
        bool gameGlow = false;      // the game's own Instinct glow shows the partner: nothing drawn over it
        std::vector<coop::Vec3> partnerBones;
        std::vector<int32_t> partnerParents;
        bool pulse = false;         // "where are you?": the partner's tag stands out
        int signal = -1;            // the partner's signal over their head (Signal_*), -1: none
        float signalAge = 0.f;
        float markSeconds = 20.f;
        std::vector<coop::Vec3> targets; // target assist (radar), if on
        coop::Vec3 camera;
        coop::Vec3 cameraForward;
        coop::Vec3 cameraRight;     // the screen's right, in the world (the radar's sideways)
        coop::Vec3 local;
        struct Marker {
            coop::Vec3 pos;
            coop::Vec3 ground;      // where it is on the ground (the radar)
            std::string label;
            bool ours = false;
            bool danger = false;
            bool target = false;
            float age = 0.f;
            float distance = 0.f;
        };
        std::vector<Marker> marks;
    };
    Overlay BuildOverlay() const;

    // Our 47 just behind the partner's stand-in, facing their way. False (and why) if it can't.
    bool RegroupToPartner(std::string& p_Why);
    // Off: the partner's pause menu doesn't pause our game (they are told it is open).
    void SetPauseTogether(bool p_On);
    // Whether our game should be held for the partner now (their pause, and our settings).
    bool WantPartnerHold() const { return m_PartnerWantsPause && m_PauseTogether && !m_PauseCapped && !m_PartnerMenuIgnored; }
    bool PartnerHoldsPause() const { return m_PartnerWantsPause; }
    double PartnerPausedFor() const { return m_PartnerWantsPause && m_PartnerPauseSince >= 0.0 ? m_Now - m_PartnerPauseSince : 0.0; }

    struct ChatLine {
        std::string text;
        bool ours = false;
        bool quick = false;
        double time = 0.0;
    };
    void AddChat(const std::string& p_Text, bool p_Ours, bool p_Quick);
    std::deque<ChatLine> CopyChat() const;
    void ClearChat();
    // The partner's lines so far (all of them, not just those kept): what is new since the Chat tab was seen.
    size_t PartnerChatCount() const;
    size_t m_PartnerChatCount = 0; // under m_ToastMutex

    // Called by the plugin.
    void OnSceneLoading(const coop::SceneDesc& p_Scene);
    void OnSceneCleared();

    // Polls whether the local 47 now exists. Returns true on the frame the mission becomes playable.
    bool UpdateSceneState();

    bool IsPartnerActor(const void* p_Character) const;
    void SetPartnerName(const std::string& p_Name) { m_PartnerName = p_Name; }
    // The partner's silhouette in Instinct: the game's own glow on their stand-in (a type of
    // ERenderGlowTypes; 0 off), shown only while our Instinct is held, like the game's targets.
    // -1: automatic (the game's own glow, allies type, once its colour is the partner's; the mod's
    // drawn silhouette until then or when the game's settings can't be found). 0: always drawn.
    // 1..29: that glow type of the game's (tests).
    void SetPartnerGlow(int p_Type) { m_PartnerGlow = p_Type; m_PartnerGlowAt = -100.0; }
    int PartnerGlow() const { return m_PartnerGlow < 0 ? (m_GlowColoured > 0 ? 2 : 0) : m_PartnerGlow; }
    void UpdatePartnerGlow(bool p_Show = true);
    bool InstinctHeld() const;
    // Instinct set to toggle in the game's options: each press turns it on or off ([partner] instinct_toggle).
    void SetInstinctToggle(bool p_Toggle) { m_InstinctToggle = p_Toggle; }
    bool m_InstinctToggle = false;
    mutable bool m_InstinctOn = false, m_InstinctWasDown = false;
    // Test: every property of the scene's entities whose name mentions glow, instinct or outline.
    std::string DescribeGlowProperties() const;
    // The game's own Instinct colours (its render settings entities, m_Glow<Type>Color...): which
    // class holds them, how many are loaded, and the colours of the types co-op may take over.
    std::string DescribeGlowSettings() const;
    // The "allies" glow type (no mission uses it) recoloured in the game's render settings, so the
    // partner glows in the game's own Instinct, in the partner colour. Number of settings changed.
    int ApplyPartnerGlowColour();
    void SetPartnerGlowColour(float p_R, float p_G, float p_B) { m_GlowColour[0] = p_R; m_GlowColour[1] = p_G; m_GlowColour[2] = p_B; m_GlowColouredAt = -100.0; m_GlowColoured = 0; }
    int GlowColoured() const { return m_GlowColoured; }
    // Test: the stand-in's raw pose (each bone's rotation, position and parent) and world matrix.
    std::string DumpStandInPose() const;
    void UpdatePeerAlerts();

    // For the test channel.
    bool HasPartner() const { return static_cast<bool>(m_Partner) && !m_PartnerHidden; }
    bool PartnerSpawnFailed() const { return m_PartnerSpawnFailed; }
    // For diagnostics: the stand-in's state, and why it isn't shown if it isn't.
    std::string DescribeStandIn() const;
    std::string ItemOwnersTest() const;
    size_t LastNpcCount() const { return m_NpcsById.size(); }
    bool GetPartnerPosition(coop::Vec3& p_Out) const;
    coop::Vec3 PartnerWanted() const { return m_PartnerWanted; }
    std::string DescribeNotAliveNpcs() const;
    std::string DescribePartner() const;
    std::string DumpRemoteBones(size_t p_Count) const; // test: the partner's pose as last given
    // Test channel: the stand-in's actor disabled or enabled the way level scripts do it
    // (ZActorPickerEffectState), or its geometry shown.
    std::string StandInTest(const std::string& p_What);
    // Test channel: the next stand-in spawns without its behaviour tree (1), its HTN domain (2) or both (3).
    void SetBrainless(int p_Mask) { m_Brainless = p_Mask; }
    int m_Brainless = 0;
    // Test channel: animation data of 47, the stand-in and one NPC.
    std::string DumpBones(size_t p_Bytes) const;
    std::string DumpAnimators();
    // Test channel: KillActor on the nearest NPC with a given damage event and death behaviour,
    // then what state it ended in.
    std::string TakedownTest(int p_DamageEvent, int p_DeathBehavior);
    std::string DescribeNearestNpc() const;
    std::string DescribeVictim() const;
    std::string KnockOutTest(uint32_t p_DeathType, uint32_t p_DeathContext);
    // Test channel: the stand-in copies the local 47's skeleton pose every frame.
    void SetMirror(bool p_On) { m_Mirror = p_On; m_PoseIdentity = false; }
    // Test: the partner's victim (the bot echoing our own takedown) is played by the nearest other
    // NPC whose skeleton fits, since our own victim is busy being ours.
    void SetVictimTest(bool p_On) { m_VictimTest = p_On; }
    // Test: 0 applies both the partner's victim transform and pose, 1 the pose only, 2 the move only.
    void SetVictimTestApply(int p_Mode) { m_VictimTestApply = p_Mode; }
    // Test: stops sending our victim, as walking away from the body would.
    void SetVictimSend(bool p_On) { m_VictimSendOff = !p_On; }
    void AddPartnerGuards() { GuardPartnerAi(true); }
    void SetGuardOnSpawn(bool p_On) { m_GuardOnSpawn = p_On; }
    // Test: the stand-in wears 47's own suit when the partner does (crashed before the AI guards).
    void SetHeroSuitStandIn(bool p_On) { m_HeroSuitStandIn = p_On; }
    bool m_HeroSuitStandIn = false;
    // TEST VERSION: 47's real suits on the stand-in. The game crashed with an NPC in one of 47's suits, as it
    // reads things of a suit that only NPC outfits have (what he says, what he is). So the stand-in stays an NPC
    // in an NPC's outfit as far as the game is concerned, and only its looks are the suit's: see ApplyPartnerOutfit.
    bool m_SuitLook = true;             // [partner] suit_look
    std::unordered_set<std::string> m_SuitRefused; // its body never came (15 s): the local outfit instead
    std::string m_SuitWorn;             // the suit the stand-in looks like now, "" for none
    const void* m_SuitBodyWas = nullptr; // its body before...
    double m_SuitAskedAt = -1.0;        // ...and since when the new one is waited for
    ZRuntimeResourceID m_SuitLookId;
    static bool SuitLook(const coop::OutfitDesc& p_Wanted, ZRuntimeResourceID& p_Look);
    static int SuitStatus(const ZRuntimeResourceID& p_Look); // EResourceStatus; -1: not among the files this mission has
    void WatchSuit();
    // Test: the nearest item as if the partner took it (true), or put it back (false).
    std::string ItemTest(bool p_Take);
    std::string DoorTest();
    std::string RigScanTest();
    std::string DoorToggleTest();
    void ApplyPeerUnlock(uint64_t p_Key);
    // What the level puts in our 47's hands while it blends in (coop/HandProps.h, 0.15.0 sync fix 21).
    struct LevelProp : coop::HandProp {
        ZEntityRef ref;
    };
    struct PeerProp {
        ZEntityRef ref;
        coop::Transform at;
        double heardAt = 0.0;
        coop::Transform restAt;    // as it was here before
        bool restShown = false;
        std::vector<ZEntityRef> parents; // hidden ones it hangs under, shown with it
    };
    std::unordered_map<uint64_t, LevelProp> m_LevelProps; // by their place in the scene
    std::vector<coop::Vec3> m_BlendSpots;
    std::unordered_map<uint64_t, PeerProp> m_PeerProps;
    double m_BlendNoteAt = -100.0;
    void WatchLevelProps();
    void ApplyPeerProp(const std::string& p_Text);
    void HoldPeerProps();
    void PutBackPeerProp(PeerProp& p_Prop);
    void ForgetLevelProps();
    // One step of the walk through the scene: a thing made of others, and its name.
    struct WalkStep {
        ZEntityType** entity = nullptr;
        ZEntityBlueprintFactoryBase* blueprint = nullptr;
        uint64_t key = 0;
    };
    // A walk through every entity of the level (2 million in Paris), a few milliseconds of it a frame. All at once
    // both games stood still for it: a quarter of a second as each mission began and whenever a part of the level
    // streamed in, over a second with the PC short of memory (Whittleton Creek, 29 December; sync fix 29).
    struct SceneWalk {
        struct At {
            WalkStep step;
            int next = 0;
            int64_t count = 0;
        };
        std::vector<ZRuntimeResourceID> bricks; // the level's parts still to go through
        size_t brick = 0;
        std::vector<At> stack;  // from the part's own root down to the thing whose parts we are at
        uint64_t id = 0;        // the id of the entity we are at
        size_t seen = 0;        // for the log
        int slices = 0;
        double took = 0.0, longest = 0.0; // ms
    };
    void BeginWalk(SceneWalk& p_Walk, const std::unordered_set<uint64_t>& p_Without) const;
    // On with it for about p_Ms. True: all of it is done.
    template <class F>
    bool Walk(SceneWalk& p_Walk, double p_Ms, F&& p_Do) const;

    // The look through the level a few seconds into a mission, and all it finds on the way (see FindDoors).
    struct LevelWalk;
    std::shared_ptr<LevelWalk> m_LevelWalk;
    double m_LevelRan = 0.0; // s the mission has run
    void BeginLevelWalk();
    void VisitLevel(uint64_t p_Key, const ZEntityRef& p_Ref);
    bool SettleLevel(double p_Until); // what the walk found made of; false: not all of it yet
    void EndLevelWalk();
    bool StepLevelWalk(double p_Ms);
    // What the partner's game told that needs the level known: done once it is.
    std::vector<std::function<void()>> m_AfterWalk;
    bool WhenLevelKnown(std::function<void()> p_Do);
    // The render settings with the glow colours, and which parts of the level have been looked through for them.
    std::vector<std::pair<uint64_t, ZEntityRef>> m_GlowRefs; // with the part of the level each is in
    std::unordered_set<uint64_t> m_GlowLooked;
    std::unique_ptr<SceneWalk> m_GlowWalk;
    void StepGlowWalk(double p_Ms);
    bool BrickLoaded(uint64_t p_Id) const;
    bool HasGlowSettings(const ZEntityRef& p_Ref) const;
    mutable std::unordered_map<const void*, bool> m_GlowClasses;

    bool GatherSpotProps(LevelWalk& p_Walk, double p_Until);
    // Finds, cameras and kills for both (coop/SharedFinds.h, 0.15.0 sync fix 22).
    void NoteMissionEvent(const std::string& p_Name, const std::string& p_Json);
    struct JustTaken {
        uint64_t key = 0;
        std::string repo;
        double at = 0.0;
        bool forEach = false; // told whatever the level says (a key, a document)
        bool placed = true;   // in the level from the start; else the game itself has to say it was picked up
    };
    struct GivenFind {
        std::string repo;
        double at = 0.0;
        bool done = false;
    };
    struct NearItem {
        coop::Vec3 pos;
        std::string repo;
        bool forEach = false;
    };
    struct Device {
        ZEntityRef ref;
        const uint8_t* base = nullptr;
        bool recorder = false;
        coop::DeviceState state;
    };
    std::vector<JustTaken> m_JustTaken;
    std::unordered_map<uint64_t, GivenFind> m_GivenFinds;
    coop::FindWatch m_FindWatch;
    std::unordered_map<uint64_t, Device> m_Devices; // cameras and recorders, by their place in the scene
    mutable std::unordered_map<uint64_t, coop::HeldDownState> m_HeldStates;
    void TellFinds();
    void ApplyPeerFind(const std::string& p_Text);
    void CheckGivenFinds();
    // What the level itself announces (coop/LevelNews.h, 0.15.0 sync fix 23).
    struct NewsSender {
        std::vector<std::pair<ZEntityRef, const char*>> refs; // and the pin that sets each off
        size_t next = 0;
    };
    coop::LevelNews m_LevelNews;
    std::unordered_map<std::string, NewsSender> m_NewsSenders;
    void UpdateLevelNews();
    coop::QuestPicks m_QuestPicks; // quest items on any map, by the game's own word (sync fix 25)
    // Interactions that weren't found in the walk through the scene, or came into the level since.
    void WatchLateActions();
    void NoteQuestItems() const;
    // What a code or a terminal changed (coop/LevelStates.h).
    struct LevelState {
        ZEntityRef ref;
        const coop::LevelStateRow* row = nullptr;
        uint64_t in = 0; // what it is a part of (its key): what is told is a part of the same, if it isn't the only one
        coop::LevelStateSeen seen;
    };
    std::unordered_map<uint64_t, LevelState> m_LevelStates; // by their place in the scene
    std::unordered_map<uint64_t, ZEntityRef> m_LevelStateActs; // by their id in the level files
    std::unordered_map<uint64_t, ZEntityRef> m_LevelStateActsIn; // by their place in the scene (sync fix 26)
    void WatchLevelStates();
    void ApplyPeerLevelState(const std::string& p_Text);
    std::unordered_set<const void*> m_KnownActions; // found in the scene
    std::unordered_set<const void*> m_LateSeen;     // looked at since
    std::unordered_map<uint64_t, void*> m_LateActions; // those of them that are shared, by their name
    double m_NextActionLook = 0.0;
    std::unordered_set<uint64_t> m_LetGo; // things our 47 had and let go of: picked up again, no find
    void WatchDevices();
    void ApplyPeerDevice(const std::string& p_Text);
    static bool ReadDevice(const Device& p_Device, bool& p_Destroyed, bool& p_Evidence);
    void NoteKilledWhileOut(uint64_t p_Id, ZActor* p_Actor) const;
    std::vector<std::string> m_ToldFinds; // told again to a partner who comes back
    std::string DoorState();
    std::string GoToDoorTest();

    // Doors (sent along with items, see coop::ItemFlag_Door), by their scene key.
    bool m_ScriptDice = true; // [sync] same_dice

    // Late in the frame, after the game's AI and movement: puppets it moved off are put back, so they
    // are drawn, seen and bumped into where the partner's game has them (0.15.0 sync fix 18).
    void PlaceStrayPuppets();
    bool m_LatePlace = true; // [sync] late_place
    // The stand-in's helpers made ready behind the loading screen (0.15.0 sync fix 18).
    void PrepareStandIn();
    struct Stray {
        uint32_t frames = 0;      // put back so many frames in a row
        float off = 0.f;          // how far it had gone, the last time
        double since = 0.0, seenAt = 0.0, toldAt = -100.0;
    };
    std::unordered_map<uint64_t, Stray> m_Strays;

    struct Door : coop::DoorState {
        // (Never filled from a braced list: since sync fix 15 that put the door into the first field of
        // the base, and every door was kept without its reference. No door was shared from 15 to 19.)
        Door() = default;
        Door(const ZEntityRef& p_Ref, bool p_Wide) : ref(p_Ref), wide(p_Wide) {}
        ZEntityRef ref;
        const uint8_t* base = nullptr; // the class's own start, where its state was found to lie (or null)
        bool wide = false;           // a double door or gate: opened from further off its middle
        double untoldLoggedAt = -100.0;
    };
    uint64_t m_DoorRound = 0;
    std::unordered_map<uint64_t, Door> m_Doors;
    bool m_DoorsFound = false;
    void FindDoors(); // the rest of the walk at once (tests)
    // Every frame while co-op runs: the level looked through piece by piece. p_Quiet: nobody is playing just now.
    // p_Ran: how long the mission itself has run since the last time (0: it stands still).
    void StepLevel(double p_Ran, bool p_Quiet);
    void CollectDoorChanges(std::vector<coop::ItemChange>& p_Out);
    void ApplyPeerDoor(const coop::ItemChange& p_Change);
    void ForEachSceneEntity(const std::function<void(uint64_t, const ZEntityRef&)>& p_Do) const;

    // Bodies (NPCs down), where each was last agreed to lie: moved in our game since (dragged,
    // dumped, put away), the partner is told once it rests. Moved by the partner, ours is moved
    // there (see MovedBody); put away by them, ours is hidden. A ragdoll set somewhere goes back to
    // where it lay (its matrix set once, every frame, or with the ragdoll off and on again in the
    // same frame: Paris, 3.280.0), so it is moved with its ragdoll off.
    // Where each body lies and what was told of it (see coop::BodyRecord, coop::ScanBody), and what
    // it wears.
    struct Body : coop::BodyRecord {
        double flungToldAt = -100.0;
        // What it wears: 47 taking its clothes changes it (the partner is told, see BodyOutfit).
        bool outfitKnown = false;
        const void* kit = nullptr;
        int32_t charset = -1;
        int32_t variation = -1;
        bool unseen = false; // the AI "unseen" switch pointed at it (see ApplyPeerBody)
        // Still in its clothes (ZActor's m_bHasClothOutfit), watched on every scan: however the
        // game strips a body, this goes off, and the partner is told.
        bool clothKnown = false;
        bool cloth = true;
    };
    std::unordered_map<uint64_t, Body> m_Bodies;
    // The partner's word on a body that was in our 47's hands, applied once our 47 lets go of it.
    std::unordered_map<uint64_t, coop::ItemChange> m_PeerBodiesHeld;
    // Bodies we put down for the partner (their kill or knock-out, shown here): where theirs
    // lies is where ours should.
    std::unordered_set<uint64_t> m_DownForPartner;

    // A body put where the partner has theirs: dragged on their screen (followed frame by frame),
    // or left lying somewhere else than ours fell. Pulled there by pushes on its ragdoll (nothing
    // else moves a body: see PullBody), then checked: one that won't come is hidden as before if it
    // was being moved out of sight.
    struct MovedBody {
        ZActor* actor = nullptr;
        coop::Transform want;
        double since = 0.0;        // when this stage began
        double lastHeld = -100.0;  // the partner's stream last placed it (a drag)
        enum Stage { Held, Settling, Waiting } stage = Held; // Waiting: a retry after a pull that stalled
        bool hiddenMove = false;   // moved out of sight (no one near): shown once it lies there
        bool drag = false;
        coop::Vec3 prev {}, vel {};
        bool hasPrev = false;
        float startOff = 0.f;
        coop::Vec3 startPos {}; // where it lay when the pull began (how far it really went)
        // The partner's drag: where their body is heading (their stream's speed), so ours follows
        // where it is going instead of trailing behind and being yanked.
        coop::Vec3 wantPrev {}, wantVel {};
        double wantAt = -1.0;
        // Unsticking: the best it got to, when it last got nearer, hops tried.
        float bestOff = 1e9f;
        double progressAt = 0.0, hopUntil = -1.0;
        int hops = 0, tries = 0;
        // Held: how far behind the partner's drag it followed (logged when they let go).
        float gapMax = 0.f, gapSum = 0.f;
        int gapCount = 0;
        // Held: turned to lie as the partner's body does (see coop::TurnChange). The axis of it
        // that lies flat, chosen when the drag begins; its heading last frame; its turning speed.
        int turnAxis = -1;
        float heading = 0.f, turnRate = 0.f;
        bool hasHeading = false;
        float turnOffMax = 0.f, turnOffSum = 0.f;
        int turnCount = 0;
        // The game may not update a dragged body's facing at all (Mendoza: the same angle all
        // along every drag): turned 0.6 s and its heading didn't move, it isn't turned blind.
        float turnFirstHeading = 0.f, turnPushed = 0.f;
        bool turnBlind = false;
    };
    std::unordered_map<uint64_t, MovedBody> m_MovedBodies;
    // Test: 0 as it should, 2 hidden as before (moved bodies hidden, drags not followed).
    int m_BodyMoveMode = 0;
    bool m_BodiesStuck = false;
    uint32_t m_BodyMovesOk = 0, m_BodyMovesFailed = 0, m_BodyHops = 0, m_BodyRetries = 0;
    double m_LastBodyPull = 0.0;
    double m_NextUnitCheck = 0.0;
    // Where on the body the pushes go (metres above its root) and on how many of its bones: tunable
    // from the test channel ("bodymove lever 0.3", "bodymove bones 12").
    float m_PullLever = 0.15f;
    uint32_t m_PullBoneCount = 12;
    float m_DragStrength = 1.5f; // [bodies] drag_strength: pushes on a body the partner drags (1 = 12.6's)
    float m_DragTurn = 0.0f;     // [bodies] drag_turn: how hard it is turned to lie as theirs does (0: not turned; see TurnBody)
    bool CanMoveBodies() const;
    float PullBody(MovedBody& p_Body, float p_Dt);
    void TurnBody(MovedBody& p_Body, const coop::Transform& p_Is, float p_Dt, float p_Gain);
    void HoldBody(uint64_t p_Id, ZActor* p_Actor, const coop::Transform& p_Xf);
    void LetGoBody(uint64_t p_Id);
    // Unseen to our AI (the switch the stand-in has): a body that lies elsewhere in the partner's
    // game, or is put away there, raises no alarm here.
    void MakeBodyUnseen(uint64_t p_Id, ZActor* p_Actor);
    // The shared id of one of the level's NPCs (0 if it isn't one, or is the stand-in).
    uint64_t NpcIdOf(ZActor* p_Actor) const;
    // A hit (an SHitInfo) dealt by our own 47: its weapon owner, read through the game's type info.
    bool HitByOurPlayer(const void* p_HitInfo) const;
    // Our 47 or the partner's stand-in within p_Range of p_Pos (someone would see a body move).
    bool SomeoneNear(const coop::Vec3& p_Pos, float p_Range) const;
    void MoveBodyTo(uint64_t p_Id, ZActor* p_Actor, const coop::Transform& p_Xf, bool p_Hidden = true);
    void UpdateMovedBodies();
    void ForgetMovedBody(uint64_t p_Id);
    void HideBodyForPartner(uint64_t p_Id, ZActor* p_Actor, bool p_PutAway);
    std::string DescribeMovedBodies() const;
    // Items the partner moved, held where they said for a moment (see ApplyPeerItem).
    struct PinnedItem {
        coop::Transform xf;
        double until = 0.0;
    };
    std::unordered_map<uint64_t, PinnedItem> m_PinnedItems;
    void HoldPinnedItems();
    // Things thrown, put down or let fall, on their way (coop/Flights.h, 0.15.0 sync fix 23).
    void TellFlights();
    void ApplyPeerFlight(const std::string& p_Text);
    void HoldFlights();
    std::unordered_map<uint64_t, coop::FlightTold> m_FlightTold;
    std::unordered_map<uint64_t, coop::Flight> m_Flights;
    double m_NextFlightLook = 0.0;
    double m_QuickScanUntil = -100.0;
    uint64_t m_BodyDragTestId = 0;
    double m_BodyDragTestUntil = 0.0;
    void UpdateBodyDragTest();
    struct BodyProbe {
        bool active = false;
        uint64_t id = 0;
        ZActor* actor = nullptr;
        int method = 0;
        int frame = 0;
        coop::Transform from, to;
    } m_Probe;
    void UpdateBodyProbe();
    std::vector<ZEntityRef> m_BodyUnseen; // the scene's, freed with it
    void RememberBodyOutfit(Body& p_Body, ZActor* p_Actor);
    void CollectBodyChanges(std::vector<coop::ItemChange>& p_Out);
    // Every body told again with the next collection (see ResendBodies).
    bool m_ResendBodies = false;
    bool m_ResendOwnOnly = false;
    // How often each NPC was killed here for the partner (see KillNpc): each try a different way.
    std::unordered_map<uint64_t, int> m_KillTries;
    void ResendAllBodies(std::vector<coop::ItemChange>& p_Out);
    void ApplyPeerBody(const coop::ItemChange& p_Change);
    void AgreeBody(uint64_t p_Id, ZActor* p_Actor);
    std::string BodyTest(const std::string& p_Arg);
    // Team events the world wants sent to the partner (name, text), taken each frame while synced.
    std::vector<std::pair<std::string, std::string>> TakeOutgoingEvents() { return std::exchange(m_OutgoingEvents, {}); }
    // A body's outfit changed in the partner's game (47 took its clothes): "id repositoryId charset
    // variation nude". Kept and tried again for a while when that body isn't down here yet.
    void ApplyPeerBodyOutfit(const std::string& p_Text);
    bool ApplyPeerBodyOutfitNow(const std::string& p_Text);
    std::vector<std::pair<double, std::string>> m_PendingBodyOutfits; // (until, text)
    void RetryPeerBodyOutfits();
    // What the partner's 47 carries on its back (a rifle, a shotgun), on the stand-in's back.
    void SetPartnerLeftItem(const std::string& p_RepositoryId) { m_LeftSlot.wanted = p_RepositoryId; }
    void SetPartnerBackItem(const std::string& p_RepositoryId) { m_BackSlot.wanted = p_RepositoryId; }
    // An item the partner dropped that our game doesn't have (from their loadout, or one they
    // threw): a copy of it put where theirs lies. "id repositoryId x y z qx qy qz qw".
    void ApplyPeerItemSpawn(const std::string& p_Text);
    std::string ItemSyncTest() const;
    // The game set an actor's outfit (ZActor_SetOutfit, hooked): a body's, told to the partner.
    void OnActorOutfitSet(ZActor* p_Actor, ZGlobalOutfitKit* p_Kit, int32_t p_Charset, int32_t p_Variation, bool p_Nude);
    // What the partner's 47 has in hand, in the stand-in's: a copy of it made here (by repository id)
    // and given to the stand-in the way the game gives NPCs their items, in its right hand.
    void SetPartnerHeldItem(const std::string& p_RepositoryId);
    // The running game's version (see DestroyWorldItem: game 3.300 needs its own item destroy).
    static void SetGameVersion(const std::string& p_Version);
    // What our own 47 has in hand: its repository id, empty if nothing.
    std::string LocalHeldItem() const;
    std::string HeldItemsTest() const;
    std::string StandInItemTest(const std::string& p_Arg);
    // An item made for the stand-in to carry: in its right hand, or on its back.
    // What a slot shows and why (see coop::HeldSlot, coop::PlanHeldSlot), and the game's side of it.
    struct StandInSlot : coop::HeldSlot {
        TEntityRef<IItem> item;
        uint32_t ticket = 0;
        int attach = 0; // EAttachLocation
        bool weapon = false;
        double hiddenAt = -100.0;   // when it was put out of sight
        double hiddenLook = -100.0; // when its parts were last looked at since
    };
    static StandInSlot BackSlot() {
        StandInSlot s_Slot;
        s_Slot.attach = 3;
        return s_Slot;
    }
    static StandInSlot LeftSlot() {
        StandInSlot s_Slot;
        s_Slot.attach = 1;
        return s_Slot;
    }
    // Shows or hides what the stand-in holds (its pickup stays off).
    void ShowStandInItem(StandInSlot& p_Slot, bool p_Shown);
    // An item of this kind (EAnimSetType) this game has made already, to stand in for one it
    // can't make: empty if none.
    std::string LoadedItemOfKind(int p_Kind, const std::string& p_Not) const;
    // Every ticket we asked the game for (the stand-in's pending list may hold the game's own too).
    std::unordered_set<uint32_t> m_StandInTickets;
    // Drops our pending entries whose ticket no slot waits for any more (given up, or answered late).
    void PruneStandInPending();
    // The game's attach of everything pending, once every pending entry has its item.
    void FinalizeStandInPending();
    StandInSlot m_HandSlot;
    StandInSlot m_BackSlot = BackSlot(); // eALBack
    StandInSlot m_LeftSlot = LeftSlot(); // eALLeftHand: a briefcase, mostly (0.15.0 sync fix 20)
    mutable std::string m_LeftItem;      // what our 47 has in its left hand
    std::string m_LeftItemSent;
    double m_LeftItemSentAt = -100.0;
    mutable std::string m_HandsLogged;
    mutable bool m_HandsProven = false; // the game's record of our 47's hands has named an item of ours
    // One value of a door's own (a TEntityRef<ZValueBool> property). False: it has none.
    static bool ReadDoorValue(const ZEntityRef& p_Door, const char* p_Name, bool& p_Value);
    static bool ReadDoor(const Door& p_Door, bool& p_Open);
    // Where each puppet was last put (see SetNpcTransform), for the pose hook's world pins.
    struct NpcPin {
        void* animator = nullptr;
        coop::Transform xf;
        double at = -100.0;
        double lookedUpAt = -100.0;
        double placedAt = -100.0; // its body, that is (see SetNpcTransform)
    };
    std::unordered_map<uint64_t, NpcPin> m_NpcPins;
    float FromOur47(const coop::Vec3& p_Pos);
    double m_Our47At = -1.0;
    bool m_Our47Known = false;
    coop::Vec3 m_Our47Pos;
    NpcPin m_PartnerPin; // the partner's stand-in, while the partner's pose arrives
    std::vector<PoseHook::Pin> m_PinScratch;
    float m_PinTestYaw = 0.f; // test: puppets are put down turned by this many degrees
    // The script sync (WorldScript.h): the level's interactions by their place in the scene.
    std::unordered_map<uint64_t, ZEntityRef> m_ScriptRefs;
    std::vector<WorldScript::Fired> m_ScriptFired;
    struct PendingPin {
        uint64_t key;
        uint32_t pin;
        double at;
        int kind = 0;
        uint32_t bits = 0;
    };
    std::vector<PendingPin> m_PendingPins;
    coop::PostureFilter m_Postures;        // the partner's pins, held a moment (see ApplyPeerScriptPin)
    std::vector<coop::HeldPin> m_PinsDue;
    std::vector<uint64_t> m_PinsDropped;
    uint64_t m_ReplayWatchKey = 0;         // the partner's interaction done here last, watched a moment
    double m_ReplayWatchUntil = 0.0;
    coop::Vec3 m_ReplayHeroLast {};
    bool m_ReplayHeroKnown = false;
    void UpdateScriptSync();
    void FlushPeerScriptPins();
    void FirePeerScriptPin(uint64_t p_Key, uint32_t p_Pin, int p_Kind, uint32_t p_Bits);
    void ApplyPeerScriptPin(const std::string& p_Text);
    void RetryPeerScriptPins();
    double m_NextNpcTable = 0.0;
    void NoteNpcTable();
    void FlushNpcPins();
    bool m_StandInItemsOff = false; // the game faulted attaching one: none until the next mission
    double m_StandInChangedAt = -100.0; // the stand-in last shown, hidden or given an item (see UpdateRestart)
    int ForgetStandInItem(const ZEntityRef& p_Item);
    void UpdateStandInItem();
    void UpdateStandInSlot(StandInSlot& p_Slot, const char* p_Where);
    void DropStandInItem(StandInSlot& p_Slot);
    void DropStandInItem() { DropStandInItem(m_HandSlot); }
    void OnStandInItemCreated(uint32_t p_Ticket, TEntityRef<IItemBase> p_Item);
    int m_StandInAttach = 0; // EAttachLocation (test: other places)
    bool m_StandInWeapon = false;
    mutable double m_HeldCheckAt = 0.0;
    mutable std::string m_HeldItem;
    mutable std::string m_BackItem; // on our 47's back (see LocalHeldItem)
    std::string m_BackItemSent;
    double m_BackItemSentAt = -100.0;
    uint64_t m_ItemTestId = 0;
    coop::Transform m_ItemTestXf;
    // True for an event about an NPC we killed only to mirror the partner's game.
    // p_EvenTargets: also a target's (which still count here, but aren't sent back to the partner).
    bool IsPartnerKillEvent(const std::string& p_EventJson, bool p_EvenTargets = false) const;
    // The NPCs, up and about, that one of the game's own events names (by repository id): our
    // game's AI is doing something with them. At most p_Max.
    std::vector<uint64_t> NpcsNamedIn(const std::string& p_EventJson, size_t p_Max = 6) const;
    std::vector<uint64_t> BodiesNamedIn(const std::string& p_EventJson) const;
    std::vector<uint64_t> NamedIn(const std::string& p_EventJson, size_t p_Max, bool p_Bodies) const;
    void OnGameBodyHidden(const std::string& p_EventJson);
    // Calm NPCs in earshot of something our 47 threw since the last call.
    std::vector<uint64_t> TakeNoiseClaims();
    // Our 47 fired a weapon: the shot and where it lands are noises (see TakeNoiseClaims).
    void OnOwnShot();
    // "3 of 35 NPCs ..." for the diagnostics.
    std::string DescribeNpcIds() const;
    std::string ScriptTest(const std::string& p_Arg);
    std::string PinTest(const std::string& p_Arg);
    std::string GotoTest(const std::string& p_Arg);
    std::string PickupTest(const std::string& p_Arg);
    // The Kill or Pacify event of the partner's victim came: its repository id (which later events
    // name it by) is kept, for an NPC with a name of its own. A crowd's "John Doe" is waited for
    // once only: kept by name, every later John Doe of ours was taken for the partner's.
    void AddPartnerKillKey(const std::string& p_Key, const std::string& p_EventJson);
    void NotePartnerVictim(ZActor* p_Actor);
    bool SharedName(const std::string& p_Name) const;
    std::vector<std::pair<std::string, double>> m_PendingSharedKills; // (name, until)
    // A Pacify (true) or Kill (false) event from our game: that NPC is knocked out, or no longer
    // just knocked out. IsPacified() doesn't say so.
    void NotePacified(const std::string& p_EventJson, bool p_Pacified);
    bool KilledHere(uint64_t p_Id) const override;
    bool KillProven(uint64_t p_Id) const override;
    // Nothing solid between, by the game's collision (glass doesn't block): an NPC's sight.
    bool LineOfSight(const coop::Vec3& p_From, const coop::Vec3& p_To) const override;
    // The game's Kill events of the last seconds, by the victim's name (the event has no id).
    std::unordered_map<std::string, double> m_KillEventsByName;
    // Test channel: every bone of the stand-in gets an identity rotation, to see the override.
    void SetPoseIdentity(bool p_On) { m_PoseIdentity = p_On; m_Mirror = p_On; }
    // Once a frame on the game thread: points the pose hook at the local 47 and the stand-in.
    void UpdatePoses();
    std::string BodyMoveTest(const std::string& p_Arg);
    std::string BodyProbeStart(const std::string& p_Arg);
    void SetBodyMoveMode(int p_Mode) { m_BodyMoveMode = p_Mode; m_BodiesStuck = false; }
    void SetDragStrength(float p_Strength) { m_DragStrength = std::clamp(p_Strength, 0.5f, 3.f); }
    void SetDragTurn(float p_Turn) { m_DragTurn = std::clamp(p_Turn, 0.f, 3.f); }
    std::string DescribeVictims() const;
    // Test: puts our 47 that far behind the nearest standing NPC, facing the same way (ready to subdue).
    std::string StepBehindNearestNpc(float p_Distance, bool p_Loneliest = false);
    // 2 s of grace: a network gap must not hand the stand-in to its own AI (it walked off, then snapped back).
    bool PartnerPosed() const { return m_Now - m_RemotePoseTime < 2.0; }
    std::string DescribeActorAi() const;
    // Test channel trace: notifications and stand-in lifecycle, so a crash can be placed in time.
    void SetTrace(std::function<void(const std::string&)> p_Trace) { m_Trace = std::move(p_Trace); }
    // Test channel: "partner off" never spawns the stand-in, to tell its effects apart from the rest.
    void SetPartnerEnabled(bool p_Enabled) { m_PartnerEnabled = p_Enabled; }
    // Test channel: our 47's outfit can't be named (as on some players' PCs).
    void SetOutfitUnknownTest(bool p_On) { m_OutfitUnknownTest = p_On; }
    // Test channel: walk the stand-in with the game's AI instead of teleporting it.
    void SetPuppetMode(bool p_On) { m_PuppetMode = p_On; }
    PartnerPuppet& Puppet() { return m_Puppet; }
    // Test channel: log every frame of the stand-in's tracking to a CSV for a while.
    void StartTrackLog(const std::string& p_Path, double p_Seconds) { m_TrackPath = p_Path; m_TrackUntil = m_Now + p_Seconds; m_TrackStart = m_Now; }
    // The active camera's position and axes as JSON, for aiming test screenshots.
    std::string DescribeCamera() const;

    struct Toast {
        std::string text;
        double time;
        ToastKind kind = ToastKind::Info;
        int count = 1;
    };

    std::deque<Toast> CopyToasts() const;
    // Every notification of the session (the last 100), for the CO-OP window.
    std::deque<Toast> CopyHistory() const;
    void SetClock(double p_Now) { m_Now = p_Now; }

    // ---- Guns, gadgets and tools (SdkWorldGear.inl, 0.15.0 sync fix 26) ----
    // From the game's hooks, on any thread.
    void OnWeaponFired(ZHM5ItemWeapon* p_Weapon);
    bool HitForPartner(const void* p_HitInfo); // true: it does nothing here
    // Each: [guns] shots, [guns] npc_guns, [gadgets] shared.
    void SetGearRules(bool p_Shots, bool p_NpcGuns, bool p_Gadgets) {
        m_ShareShots = p_Shots;
        m_ShareNpcGuns = p_NpcGuns;
        m_ShareGadgets = p_Gadgets;
    }
    // NPCs we run that are sick (true) or lured somewhere (false): ours until that is over.
    std::vector<std::pair<uint64_t, bool>> TakeErrands();
    std::string DescribeGear() const;
    // TEST VERSION: a bullet of the partner's that lands in an NPC here leaves its wound and blood (the hit is
    // "taken" as far as the bullet knows, and hurts no one). [guns] wounds.
    bool m_ShowWounds = true;
    // Whether that hit, one of HitForPartner's, was a bullet's.
    bool BulletForPartner(const void* p_HitInfo);
    // Not kept for a partner who is still loading in: shots and the like are over by then.
    void ForgetMoments();
    static void PrepareGear(); // the game's code for it looked up, before any mission

private:
    struct FiredShot {
        ZActor* actor = nullptr; // who fired, when it wasn't our 47
        bool ours = false;
        bool aimed = false;
        coop::Vec3 from, at;
    };
    // A weapon fired here for the partner: what it hits is theirs.
    struct FiredFor {
        uint64_t who = 0;
        const void* weapon = nullptr; // its entity
        const void* raw = nullptr;    // itself
        double shotAt = 0.0, until = 0.0;
        bool sounding = false;
    };
    struct PeerLine {
        coop::Vec3 from, to;
        double until = 0.0;
    };
    struct PeerGun {
        bool out = false;
        int tries = 0;
        double next = 0.0;
        double heardAt = 0.0;
    };
    struct WatchedItem {
        uint64_t id = 0;
        std::string repo;
        coop::Vec3 pos;
        double oursAt = -100.0;
        uint64_t spilled = 0; // a puddle of ours, as the partner knows it
        uint32_t round = 0;
        int triggers = 0;
        bool parts = false;
        bool blast = false; // one of them hurts
    };
    struct GunCounts {
        uint32_t wounds = 0, told = 0, npcTold = 0, fired = 0, shown = 0, noGun = 0, moved = 0, itemsTold = 0, itemsDone = 0, blows = 0;
        std::atomic<uint32_t> spared { 0 };
    };
    void TellShots();
    coop::Shot WhereItGoes(const FiredShot& p_Shot, uint64_t p_Who) const;
    void ApplyPeerShots(const std::string& p_Text);
    ZHM5ItemWeapon* WeaponOf(uint64_t p_Who, ZActor*& p_Actor, ZEntityRef& p_Ref);
    void FirePeerShots();
    void FireFor(ZActor* p_Actor, ZHM5ItemWeapon* p_Weapon, const ZEntityRef& p_Ref, const coop::Shot& p_Shot);
    void AddBlast(const coop::Vec3& p_At);
    void WatchGuns();
    void RetellGuns();
    void ApplyPeerGuns(const std::string& p_Text);
    void WatchItems(std::vector<coop::ItemChange>& p_Out);
    void TellItemWords();
    void ApplyPeerItemWord(const std::string& p_Text);
    void ApplyItemWords();
    void ApplyPeerBlow(const std::string& p_Text);
    void ApplyPeerHack(const std::string& p_Text);
    void ClearGear();
    bool m_ShareShots = true, m_ShareNpcGuns = true, m_ShareGadgets = true;
    bool m_GunsFaulted = false;
    std::mutex m_GunMutex; // the six after it: the game's hooks use them too
    std::vector<FiredShot> m_FiredShots;
    std::vector<FiredFor> m_FiredFor;
    std::vector<coop::Blast> m_Blasts;
    std::vector<PeerLine> m_PeerLines;
    std::vector<std::pair<ItemWatch::Part, uint32_t>> m_ItemsHeard;
    std::unordered_set<const void*> m_InCase; // items in a briefcase (coop::c_IntoCasePin)
    std::atomic<bool> m_PartnerFire { false }; // any of m_FiredFor and m_Blasts
    coop::ShotBatch m_ShotsOut;
    std::vector<std::pair<coop::Shot, double>> m_ShotsIn;
    std::unordered_map<uint64_t, coop::GunSeen> m_GunsSeen;
    std::unordered_map<uint64_t, PeerGun> m_PeerGuns;
    double m_NextGunLook = 0.0, m_NextErrandLook = 0.0;
    std::unordered_map<const void*, WatchedItem> m_WatchedItems;
    std::unordered_map<const void*, std::pair<WatchedItem, double>> m_ItemsGone;
    std::vector<std::pair<coop::ItemWord, double>> m_ItemWordsIn;
    coop::ItemWords m_ItemWords;
    std::unordered_map<uint64_t, ZEntityRef> m_Hacks;    // by their place in the scene
    std::unordered_map<const void*, uint64_t> m_HackKeys;
    uint32_t m_ItemRound = 0;
    size_t m_GadgetsSeen = 0;
    bool m_GadgetsLogged = false, m_ItemListener = false;
    GunCounts m_GunCount;

public:
    static bool IsMissionScene(const std::string& p_Scene);
    static coop::Transform ToTransform(const SMatrix& p_Matrix);
    static SMatrix ToMatrix(const coop::Transform& p_Xf);

private:
    std::vector<std::pair<std::string, std::string>> m_OutgoingEvents;
    // Queued for the partner (at most 256 waiting: the oldest go first while nobody takes them).
    void Tell(const char* p_Name, std::string p_Text);
    bool m_ApplyingBodyOutfit = false; // our own ZActor_SetOutfit call, not told back
    enum class Spawn { Done, Waiting, Failed };

    Spawn SpawnPartner(const coop::Transform& p_Xf);
    static const TEntityRef<ZGlobalOutfitKit>* FindOutfitKit(const std::string& p_RepositoryId);
    coop::OutfitDesc StandInOutfit(const coop::OutfitDesc& p_Wanted);
    ZTemplateEntityFactory* PartnerTemplate(bool& p_Failed);
    void ApplyPartnerOutfit();
    ZActor* FindNpc(uint64_t p_Id) const;
    ZActor* NearestNpc(float* p_Distance) const;
    std::string OutfitKitToRepositoryId(ZGlobalOutfitKit* p_Kit) const;

    bool m_InScene = false;
    bool m_SceneLoading = false;
    coop::SceneDesc m_Scene;

    ZEntityRef m_Partner;
    ZActor* m_PartnerActor = nullptr;
    bool m_PartnerSpawnFailed = false;
    bool m_PartnerHidden = false;
    bool m_PartnerEnabled = true;
    bool m_OutfitUnknownTest = false;
    // Without poses from the partner (an older game build the hook can't attach to), the
    // stand-in walks by the game's AI instead.
    bool m_PuppetMode = true;
    bool m_PuppetFailed = false;
    double m_PuppetRequestStart = -1.0;
    TResourcePtr<ZTemplateEntityFactory> m_VrAnimatorFactory;
    ZEntityRef m_VrAnimator;
    ZActor* m_TakedownVictim = nullptr;
    bool m_Mirror = false;
    bool m_VictimTest = false;
    int m_VictimTestApply = 0;
    bool m_VictimSendOff = false;
    bool m_RemoteVictimLay = false; // the partner's victim already lay here when their stream began
    bool m_VictimDragTold = false; // "sent live to the partner" logged for this victim
    bool m_PoseIdentity = false;
    bool m_PoseHookFailed = false;
    std::vector<PoseHook::Bone> m_PoseScratch;
    std::vector<PoseHook::Bone> m_LocalBones;
    std::vector<PoseHook::Bone> m_RemoteBones;
    // The NPC our 47 is choking, killing or dragging, streamed to the partner.
    void PickLocalVictim();
    ZActor* m_LocalVictim = nullptr;
    uint64_t m_LocalVictimId = 0;
    double m_LocalVictimDownAt = -1.0;
    std::vector<PoseHook::Bone> m_VictimBones;
    // The partner's victim, posed and placed as on their screen.
    ZActor* m_RemoteVictim = nullptr;
    uint64_t m_RemoteVictimId = 0;
    uint8_t m_RemoteVictimFlags = 0;
    std::vector<PoseHook::Bone> m_RemoteVictimBones;
    uint64_t m_VictimPosesShown = 0;
    int m_RemoteVictimRig = 0; // 0: not checked yet, 1: its skeleton fits the pose, -1: it doesn't
    int m_RemoteVictimRigDiffer = 0;
    std::unordered_set<ZActor*> m_RigRejected; // test only
    coop::Transform m_PartnerSentXf; // where the partner said they are, before the stand-in follows
    bool m_HasPartnerSentXf = false;

    // Scene items (see coop::ItemChange). Ours: what our 47 holds, and ones it let go of, followed
    // while they move. The partner's: hidden here while they hold them.
    struct TrackedItem {
        bool ours = false;
        double followUntil = 0.0;
        coop::Transform sent;
        coop::Vec3 from {};  // where our 47 let go of it
        coop::Vec3 last {};  // where it was at the last look
        bool landed = false; // thrown, and come down: its noise was told (see TakeNoiseClaims)
    };
    // Where things our 47 threw are flying and landing: NPCs in earshot are ours to run.
    std::vector<coop::Vec3> m_NoiseSpots;
    // Each NPC's repository id (the game's own events name NPCs by it), and back.
    std::unordered_set<uint64_t> m_HiddenByGame; // bodies our game said were put away (its BodyHidden event)
    mutable std::unordered_map<std::string, uint64_t> m_NpcByRepo;
    mutable double m_NpcByRepoAt = -100.0;
    mutable size_t m_NpcByRepoFor = 0;
    mutable const char* m_RepoProperty = nullptr;
    void RefreshNpcRepoIds() const;
    std::unordered_map<uint64_t, TrackedItem> m_Items;
    std::unordered_set<uint64_t> m_PeerHeldItems;
    double m_NextItemScan = 0.0;
    double m_NextDoorScan = 0.0, m_NextBodyScan = 0.0;
    void CollectOwnItems(std::vector<coop::ItemChange>& p_Out);
    class ZHM5Item* FindItem(uint64_t p_Id, ZEntityRef& p_Ref) const;
    // Every item placed in the scene, by its place in the scene (as doors are, see
    // ForEachSceneEntity): an item's own entity id repeats for each copy of its template (the
    // tools on the table at the start of Freeform Training share theirs), and those weren't synced
    // at all. Found once a mission, with the doors.
    std::unordered_map<const void*, uint64_t> m_ItemKeys;
    std::unordered_set<uint64_t> m_SceneItemKeys;
    bool m_ItemKeysReady = false;
    uint64_t ItemKeyOf(const ZEntityRef& p_Ref) const;
    template <class F>
    void ForEachItem(F&& p_Do, bool p_All = false) const;
    // Placed items within reach of our 47 at the last scan: one gone from the world since (picked
    // up into a stack, used up) was taken by us.
    std::unordered_map<uint64_t, NearItem> m_NearItems;
    // Our own items that the partner's game doesn't have (our loadout's, thrown ones): told with
    // their repository id when we let go of them, so a copy appears there.
    std::unordered_map<uint64_t, std::string> m_DynamicTold;
    // Copies of the partner's such items, by the partner's id for them.
    struct ItemCopy {
        uint32_t ticket = 0; // the game making it (as the stand-in's own items are made)
        ZEntityRef item;
        coop::Transform xf;
        std::string repo;
        double askedAt = 0.0;
        bool hidden = false;
        double wentOffAt = -100.0; // it blew up, broke, hissed (sync fix 26): let it finish...
        double removeAt = -1.0;    // ...and gone then
        bool seen = false;         // among the world's items at the last look
    };
    std::unordered_map<uint64_t, ItemCopy> m_Copies;
    // Not touched once the game has taken it out of the world by itself (a grenade, sync fix 26).
    static bool InWorld(const ZEntityRef& p_Item);
    // Spawns waiting for the stand-in (copies are made through it), with until when.
    std::vector<std::pair<double, std::string>> m_PendingSpawns;
    void OnCopyCreated(uint32_t p_Ticket, TEntityRef<IItemBase> p_Item);
    std::unordered_map<const void*, uint64_t> m_CopyByItem;
    void UpdateCopies();
    void RemoveCopy(uint64_t p_Id);
    std::string ItemRepository(const class ZHM5Item* p_Item) const;

    // The stand-in's skeleton against the partner's pose, after each outfit change.
    void CheckPartnerSkeleton();

    // Makes the stand-in deaf, blind and unseen to the AI (see SdkWorld.cpp).
    void GuardPartnerAi(bool p_Unseen);
    bool m_GuardOnSpawn = true; // test: off with "noguards", added later with "guards"
    ZEntityRef m_PartnerAi;
    ZEntityRef m_PartnerUnseen;
    // Their templates, loaded once and kept for good (see SpawnQn, OnSceneCleared).
    struct QnFactories {
        TResourcePtr<ZTemplateEntityBlueprintFactory> blueprint;
        TResourcePtr<ZTemplateEntityFactory> factory;
        bool loaded = false;
    };
    QnFactories m_AiFactories;
    QnFactories m_UnseenFactories;
    static ZEntityRef SpawnQn(const char* p_Json, const char* p_Name, ZEntityRef p_Parent, QnFactories& p_Keep);
    int m_PartnerRig = 0; // 0: skeletons not compared yet, 1: compared (m_BoneMap)
    std::vector<int32_t> m_RigParents; // the stand-in's skeleton
    std::vector<int32_t> m_BoneMap;    // its bone -> the partner's 47 bone (empty: the same)
    double m_PartnerRigCheckAt = 0.0;
    // Hidden until its skeleton is matched and posed: a new body (joining, or a disguise change,
    // which rebuilds it) first shows in its raw arms-out pose, and the old match no longer fits.
    bool m_RigHidden = false;
    // Since when it waits for a match. Never more than a few seconds: a player saw no partner at
    // all, so after that it is shown as it is.
    double m_RigHiddenSince = -1.0;
    double m_PartnerRigReadyAt = 0.0;
    const void* m_RigBody = nullptr;     // the animated actor and animator the match was made for
    const void* m_RigAnimator = nullptr;
    const void* m_RigSkeleton = nullptr;  // its animator's rig (+0x50), which a new outfit replaces
    uint32_t m_RigBones = 0;              // and its bone count when matched
    int m_SkeletonRematches = 0;          // since spawn or the last outfit: more than a few, stop watching
    // The partner's 47's skeleton (its poses are in that layout), as they sent it. Matched against
    // ours only when they haven't: our 47's isn't theirs when they wear another outfit (a
    // disguise's has 231 bones, the suit's 233), and that twisted the stand-in's arms up.
    std::vector<int32_t> m_RemoteParents;
    double m_LayoutMismatchSince = -1.0;
    // Ours, sent to them; found again when our rig changes.
    std::vector<int16_t> m_LocalParents;
    const void* m_LocalParentsRig = nullptr;
    uint32_t m_LocalParentsBones = 0;
    void ResetPartnerRig(double p_CheckIn);
    std::unordered_set<std::string> m_PartnerKills; // actor names and repository ids, for this mission
    void KillForPartner(ZActor* p_Actor, EDamageEvent p_Event, EDeathBehavior p_Behavior);
    bool PacifyForPartner(ZActor* p_Actor);
    // Knocks out (alive) or kills the partner's victim here, as it is on their screen.
    void PutDown(ZActor* p_Actor, uint64_t p_Id, uint8_t p_Flags);
    bool m_RemoteVictimDowned = false; // put down here already
    bool m_RemoteVictimDragged = false; // and moved since (a drag), so posed again
    // Its AI held still while the partner has it: standing beside our 47's takedown, it saw that
    // and raised the alarm, though the partner was taking it down at the same moment.
    bool m_RemoteVictimStilled = false;
    coop::Vec3 m_RemoteVictimDownPos;
    // Knocked out by the partner. There is no way to knock an NPC out on command, so here it is
    // killed without a ragdoll and held in the partner's last pose, but still reported as alive.
    mutable std::unordered_set<uint64_t> m_HeldDown;
    double m_RemotePoseTime = -100.0;
    double m_PartnerShownTime = 0.0;
    std::string m_TrackPath;
    double m_TrackUntil = 0.0;
    double m_TrackStart = 0.0;
    coop::Vec3 m_PartnerWanted {};
    double m_PartnerWantedTime = 0.0;
    float m_PartnerSpeed = 0.f;
    coop::Vec3 m_PartnerVelocity {};
    PartnerPuppet m_Puppet;
    // Held for the whole game, so the template stays loaded and is only requested once.
    // (ZResourcePtr has no safe copy-assignment, so it is never reassigned.)
    TResourcePtr<ZTemplateEntityFactory> m_PartnerTemplate;
    bool m_PartnerTemplateRequested = false;
    double m_PartnerTemplateRequestTime = 0.0;
    bool m_HasPartnerOutfit = false;
    double m_PartnerOutfitWaitStart = -1.0;
    // What the stand-in waits for before it can be spawned (logged and told if it takes long), or
    // why it couldn't be; and the outfit it wears.
    Spawn WaitFor(const char* p_What);
    const char* m_SpawnWait = nullptr;
    double m_SpawnWaitSince = -1.0;
    int m_SpawnWaitTold = 0; // 1: logged, 2: told too
    std::string m_SpawnFailure;
    std::string m_StandInWears;
    bool m_StandInShownLogged = false;
    bool m_ToldCivilianStandIn = false;
    bool m_HasCivilianOutfit = false;
    double m_CivilianSearchAt = -100.0;
    bool m_CivilianNoneTold = false;
    coop::OutfitDesc m_CivilianOutfit;
    coop::OutfitDesc m_PartnerOutfit;
    std::string m_PartnerName = "Partner";
    int m_PartnerGlow = -1;
    double m_PartnerGlowAt = -100.0;
    int m_PartnerGlowSet = -1;
    float m_GlowColour[3] { 0.71f, 0.40f, 1.0f };
    int m_GlowColoured = 0;          // render settings recoloured in this scene
    size_t m_GlowBricks = 0;         // the scene's parts loaded when they were last looked for
    double m_GlowLookAt = 0.0;
    std::unordered_map<uint64_t, void*> m_PosedAnimators; // whose animator each posed puppet's slot is for
    double m_GlowColouredAt = -100.0;
    coop::Vec3 m_VictimPickPrev {};  // our 47 at the last victim pick (its speed)
    double m_VictimPickAt = -100.0;
    mutable std::vector<int32_t> m_SilhouetteParents;
    mutable const void* m_SilhouetteParentsOf = nullptr;
    mutable std::string m_SilhouetteWhy, m_SilhouetteTold; // why the partner's silhouette is or isn't drawn (the log)
    void* m_PartnerGlowOn = nullptr;

    mutable std::unordered_map<uint64_t, ZActor*> m_NpcsById;
    // Every actor's name and whether it is a target, kept for those not in the mission yet too (for
    // the logs: the sync check names the targets and the NPCs in one game only). Per scene.
    mutable std::unordered_map<uint64_t, std::string> m_NpcNames;
    // Puppet placings since the perf line last asked: set, and left (already standing there).
    std::atomic<uint32_t> m_Places { 0 }, m_PlacesSkipped { 0 }, m_PlacesLater { 0 };

public:
    std::tuple<uint32_t, uint32_t, uint32_t> TakePlaceStats() { return { m_Places.exchange(0), m_PlacesSkipped.exchange(0), m_PlacesLater.exchange(0) }; }

private:
    mutable std::unordered_set<uint64_t> m_TargetIds;
    // Actors that share their entity id with another: the key each goes by instead (see ListNpcs).
    std::unordered_map<const void*, uint64_t> m_ActorKeys;
    uint64_t ActorId(const ZEntityRef& p_Ref) const;
    std::unordered_map<uint64_t, std::pair<uint32_t, double>> m_PlaceUndone; // puppets their placings don't hold: frames running, told at
    mutable std::unordered_map<uint64_t, int> m_IdCountScratch; // kept to avoid reallocating every scan
    // What the NPC list leaves out (told in the log when it changes, at most every 10 s): actors
    // sharing an id (never synced), and disabled ones (not in the mission yet).
    mutable size_t m_ListLogged[3] = { SIZE_MAX, SIZE_MAX, SIZE_MAX };
    mutable double m_NextListLog = 0.0;
    mutable std::unordered_map<ZGlobalOutfitKit*, std::string> m_OutfitIdCache;
    mutable std::unordered_set<ZGlobalOutfitKit*> m_OutfitIdTold; // traced once: named another way, or not at all

    // "Viktor Novikov (guard)", or just "a guard" for the crowd's "John Doe".
    static std::string NpcLabel(const ZActor* p_Actor);
    struct MarkState {
        uint64_t id = 0;
        coop::Vec3 pos;
        double time = 0.0;
        bool ours = false;
        std::string label;
        bool danger = false;
        bool target = false;
        bool down = false; // marked already down (a body): not cleared for being down
    };
    bool m_Sounds = true;
    bool m_Feet = false;
    bool m_ToastKillFeed = true, m_ToastChallenges = true, m_ToastAlerts = true, m_ToastChat = true;
    bool m_PartnerMenuIgnored = false;
    double m_MarkSeconds = 20.0;
    int m_MaxMarks = 1;
    double m_PulseUntil = 0.0;
    double m_PartnerPauseSince = -1.0;
    bool m_PauseCapped = false;
    std::deque<Toast> m_History; // under m_ToastMutex
    std::vector<MarkState> m_Marks;
    float m_ViewWidth = 0.f;
    float m_ViewHeight = 0.f;
    bool m_PauseTogether = true;
    bool m_PartnerWantsPause = false;
    std::deque<ChatLine> m_Chat; // under m_ToastMutex

    double m_Now = 0.0;
    std::function<void(const std::string&)> m_Trace;
    mutable std::mutex m_ToastMutex;
    std::deque<Toast> m_Toasts;
};
