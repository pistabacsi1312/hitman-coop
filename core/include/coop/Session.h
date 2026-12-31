#pragma once

#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Connection.h"
#include "Interpolation.h"
#include "LinkGrade.h"
#include "Log.h"
#include "Protocol.h"
#include "Socket.h"

namespace coop {

// Everything the session needs from the game. The real implementation talks to ZHMModSDK;
// the tests use a fake world, so the sync logic runs and is tested without the game.
// A player an NPC that sees them would react to: trespassing, hunted or fought, or a weapon out.
bool PlayerNoticeable(const MsgPlayerState& p_State);

class IGameWorld {
public:
    virtual ~IGameWorld() = default;

    // The mod's log. The session asks LogEnabled first, so a quiet log costs no formatting.
    // p_Category is one word (net, sync, npc, ...), for filtering.
    virtual bool LogEnabled(LogLevel /*p_Level*/) const { return false; }
    virtual void Log(LogLevel /*p_Level*/, const char* /*p_Category*/, const std::string& /*p_Text*/) {}

    // True once the local 47 exists in a loaded mission scene.
    virtual bool IsInScene() const = 0;
    virtual SceneDesc CurrentScene() const = 0;

    virtual bool GetLocalAvatar(Transform& p_Out) const = 0;
    virtual bool GetLocalOutfit(OutfitDesc& p_Out) const = 0;

    // Spawns the partner's stand-in on first call, then moves it.
    virtual void ShowRemoteAvatar(const Transform& p_Xf) = 0;
    virtual void HideRemoteAvatar() = 0;
    virtual void SetRemoteOutfit(const OutfitDesc& p_Outfit) = 0;

    // Skeleton pose of the local 47 / for the partner's stand-in. Optional: a world without
    // skeletons (the connection test) keeps the defaults.
    virtual bool GetLocalPose(Pose& /*p_Out*/) { return false; }
    // Our 47's skeleton (each bone's parent), the layout GetLocalPose is in; false if not known.
    virtual bool GetLocalSkeleton(std::vector<int16_t>& /*p_Out*/) { return false; }
    // The partner's, whenever it changes (empty: not known).
    virtual void SetRemoteSkeleton(const std::vector<int16_t>& /*p_Parents*/) {}
    virtual void ShowRemotePose(const Pose& /*p_Pose*/) {}

    // An NPC the local 47 is choking, killing or dragging (flags are NpcFlag_*), and the partner's
    // one shown here. Release comes once the partner's stream stops.
    virtual bool GetLocalVictim(uint64_t& /*p_Id*/, Transform& /*p_Xf*/, Pose& /*p_Pose*/, uint8_t& /*p_Flags*/) { return false; }
    virtual void ShowRemoteVictim(uint64_t /*p_Id*/, const Transform& /*p_Xf*/, const Pose& /*p_Pose*/, uint8_t /*p_Flags*/) {}
    virtual void ReleaseRemoteVictim() {}

    // Nothing solid between the two points (walls, doors, floors), by the game's own collision.
    // An NPC's line of sight to our 47 (see sightRange). A world that can't tell says yes.
    virtual bool LineOfSight(const Vec3& p_From, const Vec3& p_To) const { (void)p_From; (void)p_To; return true; }

    // Mission NPCs only; the partner's stand-in must not be listed.
    virtual void ListNpcs(std::vector<NpcState>& p_Out) const = 0;
    virtual void SetNpcTransform(uint64_t p_Id, const Transform& p_Xf) = 0;
    virtual void KillNpc(uint64_t p_Id) = 0;
    // The game itself said the NPC was killed here, a moment ago (its Kill event). A world that
    // can't tell says yes.
    virtual bool KilledHere(uint64_t p_Id) const { (void)p_Id; return true; }
    // The same, and there is no doubt which NPC it was: told at once, without deathConfirm (sync fix 23: a
    // thrown knife's victim stood for another quarter of a second in the partner's game).
    virtual bool KillProven(uint64_t p_Id) const { (void)p_Id; return false; }

    // Shared NPCs. A puppet is an NPC the partner's game runs: its AI is off here and it is
    // placed and posed from their stream; released, its AI runs here again (we own it now).
    virtual void SetNpcPuppet(uint64_t /*p_Id*/, bool /*p_Puppet*/) {}
    virtual void ShowNpcPose(uint64_t /*p_Id*/, const Pose& /*p_Pose*/) {}
    virtual void ClearNpcPose(uint64_t /*p_Id*/) {}
    // NPCs we own whose skeleton poses we send (near the partner): recorded from now on, and
    // their latest pose read back. Optional.
    virtual void WatchNpcPoses(const std::vector<uint64_t>& /*p_Ids*/) {}
    virtual bool GetNpcPose(uint64_t /*p_Id*/, Pose& /*p_Out*/) { return false; }

    virtual void OnPeerMissionEvent(const std::string& p_Name, const std::string& p_Json) = 0;

    // Scene items our player took or put back since the last call (see ItemChange).
    virtual void CollectItemChanges(std::vector<ItemChange>& p_Out) { (void)p_Out; }
    // The partner took one (hide it here) or put it back (show it there).
    virtual void ApplyPeerItem(const ItemChange& p_Change) { (void)p_Change; }
    // Out of sync (the partner left, restarted, went elsewhere): what they held is back here, and
    // what we hold gets reported again next time.
    virtual void ResetItems() {}
    // NPCs alert in our game by its own doing (not alerts we copied from the partner).
    virtual void CollectAlerts(std::vector<NpcAlert>& p_Out) { (void)p_Out; }
    // The partner's: the full set, replacing the last (empty: none, or the link is gone).
    virtual void ApplyPeerAlerts(const std::vector<NpcAlert>& p_Alerts) { (void)p_Alerts; }
    virtual void Notify(const std::string& p_Text) = 0;

    // Our player has paused (a pause menu is open); the partner has, so hold ours paused too.
    virtual bool IsLocallyPaused() const { return false; }
    virtual void SetPartnerPaused(bool /*p_Paused*/) {}
    // The partner restarted the mission we are both in: restart ours the way the pause menu does.
    virtual void RestartMission() {}

    // An NPC knocked out in the partner's game (by any means): knock ours out too.
    virtual void KnockOutNpc(uint64_t /*p_Id*/) {}
    // Every body here, where it lies and whether it is put away, to be told to the partner again
    // with the next item changes: a partner who (re)joined mid-mission started the mission over,
    // and its copies of our dead and knocked-out NPCs fell wherever they stood there.
    // p_OwnOnly: only bodies of this game's own doing (killed, knocked out, dragged or put away by
    // our 47), not those put down here for the partner (the client's, whose mission may have
    // started over: those lie where its NPCs stood, not where the host's bodies are).
    virtual void ResendBodies(bool p_OwnOnly) { (void)p_OwnOnly; }
    // One of the mission's targets (a contract target): its death must reach both games, whoever's
    // game runs it, or the mission can't be finished in one of them.
    virtual bool IsTarget(uint64_t /*p_Id*/) const { return false; }
    // The NPC's name in the game ("Tamara Vidal"), for the logs; empty if unknown.
    virtual std::string NpcName(uint64_t /*p_Id*/) const { return {}; }
    // The partner's chat line or quick message, and an NPC (id) or place (id 0) they marked
    // (p_Kind: MarkKind_*, MarkKind_Remove when they took it back).
    virtual void OnPeerChat(const std::string& /*p_Text*/, bool /*p_Quick*/) {}
    virtual void OnPeerMark(uint64_t /*p_Id*/, const Vec3& /*p_Pos*/, uint8_t /*p_Kind*/) {}
};

struct SessionConfig {
    std::string playerName = "Agent";
    std::string modVersion = "0.15.0";
    std::string gameVersion = "unknown";

    double connectTimeout = 10.0;
    double timeout = 10.0;
    double avatarInterval = 1.0 / 30.0;
    double alertInterval = 0.2;
    double npcInterval = 1.0 / 15.0;
    double ownerCheckInterval = 0.5;
    // Host: the whole list of who runs which NPC, sent again this often (only changes were sent:
    // one the client missed, or forgot when its game dropped out of sync for a moment, left both
    // games running that NPC, or neither placing it, for the rest of the mission).
    double ownerRefreshInterval = 5.0;
    // Metres nearer the other player before an NPC changes hands, and the least time it then stays:
    // every change wakes an AI whose orders are as old as the hand-over (4 m and no wait had NPCs
    // between the players flip back and forth, sliding and walking through walls on resuming).
    float ownerHysteresis = 8.f;
    double ownerHoldTime = 8.0;
    // Who runs an NPC by where the players stand (the host leads): within ownerHostKeepRange of the
    // host's 47 it is the host's. The client runs those within ownerClaimRange of its own 47 that
    // aren't, and gives them back beyond ownerReleaseRange or once the host comes within
    // ownerHostTakeRange. "Whoever is nearer" (any distance) had every NPC a line between the two
    // players swept over change hands as they moved: puppets went 1, 117, 24, 163, 212 from one ten
    // seconds to the next in Paris, each change restarting an NPC's routine (seen in a live session's log).
    //
    // Shorter reaches to take one, a much longer one to give it back (0.15.0 sync fix 14): it was 25
    // to claim, 36 to release, 32 for the host to take back, 15 near the client. That was from before
    // who an NPC can see decided (sightRange), which does what the distances were for. In
    // simulated sessions on every map 85% of all hand-overs were these distances alone, players
    // walking past NPCs that took no notice of them; with these values there are 58% fewer.
    float ownerHostKeepRange = 40.f;
    float ownerClaimRange = 8.f;
    float ownerReleaseRange = 120.f;
    float ownerHostTakeRange = 8.f;
    // Near the client's 47 it is the client's even within ownerHostKeepRange of the host: an NPC
    // only sees the 47 of the game that runs it, and with every NPC near both players the host's,
    // the client's 47 was never spotted (a whole Dartmoor session: 111 of 111 NPCs the host's). The
    // client runs those within ownerNearClaimRange of its 47 and ownerHysteresis nearer to it, and
    // keeps them while within ownerNearKeepRange and still half that margin nearer.
    float ownerNearClaimRange = 6.f;
    float ownerNearKeepRange = 24.f;
    // Who an NPC can see decides who runs it, whatever the distances: an NPC only reacts to the 47
    // of the game that runs it, so one run by the other game that has our 47 in front of it (within
    // sightRange, inside sightCone degrees either side of where it faces, or within sightNear in any
    // direction) with nothing solid between, two checks running (sightInterval apart), is taken
    // over for sightHold seconds (renewed while it still sees us). The game's own AI then decides
    // whether it spots our 47 (disguise, trespassing, what 47 is doing). Seen by both players: the
    // nearer one gets it (the one who has it keeps it unless the other is sightSwitchMargin nearer).
    // At most sightRaysPerCheck line-of-sight tests a check, nearest first.
    double sightInterval = 0.15;
    float sightRange = 25.f;
    // Who the NPCs see, tuned (version 11):
    //  - a player doing nothing an NPC reacts to (calm, not trespassing, no weapon out) is taken
    //    over only within sightRangeCalm (a disguise is checked up close): fewer hand-overs, fewer
    //    sliding NPCs; one an NPC would react to, within sightRange, and on the first check that
    //    sees them (not two in a row), so the guard is theirs before its suspicion builds;
    //  - an NPC that sees both players goes to the one it would react to, if only one is such;
    //  - an NPC that changes hands keeps the alert it had in the other game for alertCarry seconds
    //    (it was reset to calm at once).
    float sightRangeCalm = 12.f;
    // Host: an NPC the client's game took over because it could see the client's 47 stays the
    // client's this long after it last saw them (unless our 47 is on it, or it can see ours, or
    // the client is past ownerReleaseRange): it glanced away and back, and each glance handed it
    // over and back, every hand-over waking an AI with old orders (Bangkok: 539 hand-overs in 13
    // minutes, 282 of them by sight; one NPC 21 times). 0.15.0 sync fix 13.
    double sightStick = 30.0;
    bool sightTuned = true;
    double alertCarry = 8.0;
    float sightCone = 70.f;
    float sightNear = 3.f;
    double sightHold = 10.0;
    float sightSwitchMargin = 4.f;
    size_t sightRaysPerCheck = 8;
    // The game's own eyes (sync fix 27, NpcState::noticed): the game works out for every NPC, a puppet too, whether
    // it has this game's 47 in sight and how far it has noticed them (trespassing: 0.2 s at 5 m, 1 s at 10, 5 s at
    // 25; an enforcer of 47's disguise 0.5 s at 5 m, 8 s at 12; hunted: up to 50 m), by its own rules. What a
    // puppet can't do is act on it. So where a world can tell (sightNative), nothing is guessed:
    //  - one that starts to notice our 47 is ours to run at once, at any distance (Sight_Notices), checked every
    //    sightIntervalNative; noticed all the way (Sight_Full) beats one the other game's is only starting on;
    //  - one that sees our 47 and doesn't mind them only within sightCalmNative, so it can greet, warn or frisk them;
    //  - one that doesn't see them stays where it is, whatever the distances and angles would say.
    // The guesses above (sightRange, sightCone, sightRangeCalm) go on until the game's eyes have been seen to
    // work (the log says so if they saw nothing in sightNativeTrial checks in which the guesses did).
    bool sightNative = true;
    double sightIntervalNative = 0.05;
    float sightCalmNative = 8.f;
    int sightNativeTrial = 60;
    // One that has stopped noticing us counts as only seeing us after this long (a glance away isn't the end of it).
    double sightLevelDrop = 1.5;
    // Host: one the client's game claimed, that has noticed our 47 all the way and no longer sees theirs, is let go
    // of once they have said nothing of it this long (hits and grips are told again and again while they last).
    double claimQuiet = 4.0;
    // Whoever is in a fight's reach goes to the game the fight is in: a guard fighting or arresting one player calls
    // the others round him, and frightens everyone else, only in the game that runs them; run by the other game they
    // stood by, calm (sync fix 27). Not one the other player's 47 is noticed by, hit, or that is busy there itself.
    float fightJoinRange = 20.f;
    double fightJoinHold = 2.0;  // changed hands this lately: not yet
    double fightStay = 10.0;     // stays this long after
    // A puppet this far from where it was put, three checks running, runs its own AI for
    // unfollowTime, doubling each time it happens again up to unfollowTimeMax. 3 m let go 41 of a
    // session's 64 puppets for being 4 to 5 m off, though the pose pins draw a puppet where the
    // partner has it whatever its body does; let go for good after 20 s, 70 times (seen in live sessions).
    float unfollowDrift = 10.f;
    // Let such a puppet go at all (0.15.0 sync fix 13: no, by default). Its body is walking out the
    // orders it had when it became a puppet, and the game moves it there whatever we place: once
    // those are done it stands where it is put again (the "came back" above). Let go, its own AI
    // gave it new orders, so it never came back: Bangkok, Ken Morgan was let go six times in ten
    // minutes, 20-60 m from where the host had him, for the rest of the mission. Kept a puppet,
    // its skeleton is drawn where the partner has it meanwhile (PoseHook pins).
    bool letGoDrifters = false;
    // ...but not in its first seconds as a puppet: just handed over, it is still where the other
    // game's AI left it, a few metres from where the partner has it, until the first placings take
    // (Dartmoor: one let go 0.55 s after a hand-over, 12.5 m off, and 20-31 m apart for 20 s).
    double unfollowGrace = 2.5;
    // Client: a calm claim (sick, curious) the host doesn't take up holds the NPC here this long.
    double calmClaimGrace = 2.0;
    // An NPC on an errand (sick, on its way to a toilet or a bin; lured by a coin, a radio, someone's word) is
    // run by the game it is on it in until it is over: each look at it claims it this long...
    double errandHold = 5.0;
    // ...up to this long in one go (a state that never ends)...
    double errandMax = 120.0;
    // ...unless the other player's 47 is after it or it after them, or a lured one could notice that 47 (gun
    // out, trespassing) this near. (Berlin, 29 December: a guard on his way to a noise in the host's game was
    // handed over halfway for seeing the client from afar, and went back to his post in the client's.)
    float errandNotice = 8.f;
    // ... and any other claim (it spotted our 47, a fight) this long, then only while the NPC is
    // still alert here: kept for the claim's whole 40 s, both games ran one that had calmed down
    // or that the host's 47 had drawn off (found by the map simulation, 0.15.0 sync fix 14).
    double hotClaimGrace = 5.0;
    // A death is told once the NPC has read as dead this long (a knock-out reads as dead at first,
    // until the game's Pacify event comes: told as a death, the partner's game killed it), or
    // deathConfirmDown for one already known knocked out or dead at first sight. It is a game's to
    // tell only when that game runs the NPC, or the game itself said it was killed there (its Kill
    // event); otherwise it waits killEvidenceWait for that event and tells nothing: a puppet that
    // reads as dead for a moment is this game's mistake, and "the target randomly got eliminated"
    // in the game where it was fine.
    double deathConfirm = 0.25;
    double deathConfirmDown = 1.0;
    double killEvidenceWait = 3.0;
    // A partner's kill applied here that didn't take (the NPC still alive: a target in a scripted
    // act or a setpiece, an NPC not yet found by its id) is tried again this often, this many times
    // in all. Tried once only, the host's target kill never reached the client's game.
    double killRetryInterval = 2.0;
    double killRetryFirst = 0.25; // the first retry this soon, each next one twice as late (up to killRetryInterval)
    int killRetryMax = 8;
    // After the partner (re)joins a mission under way: when our bodies are told again (seconds
    // after sync starts; twice, the second for kills that took a retry or two there).
    // Main targets (contract targets): a target alive in one game and dead in the other is a
    // mission only one player can finish, so a partner's target kill is tried for
    // targetKillRetryMax tries (a minute), not killRetryMax: a speech or a cutscene can hold it.
    // Any NPC (targets too) dead this long in a game that doesn't run it, with no Kill event matched,
    // is told all the same (see MayTellDeath).
    double deathHold = 1.5;
    int targetKillRetryMax = 30;
    // The sync check (every 10 s): an NPC down in the game that runs it, two checks running, and
    // still up here, is put down here again, with a fresh round of tries (at most this many rounds).
    int checkKillRounds = 6;
    double bodyResendFirst = 4.0;
    double bodyResendSecond = 12.0;
    double bodyResendHostAfter = 2.0; // the host's told this much after the client's (see ScheduleBodyResend)
    double unfollowTime = 20.0;
    double unfollowTimeMax = 160.0;
    // An NPC at this alert level or above stays with the game that runs it (2: agitated, so
    // anything but calm): its search or fight is in that game's AI only, and handed over
    // mid-search it stood where it was with the other game's AI knowing nothing (was 4: alerted).
    uint8_t ownerBusyTension = 2;
    // A puppet whose stream has stopped this long runs its own AI again (the partner's copy isn't
    // in their mission yet, or no longer: frozen here it stood or slid where nobody put it).
    double puppetDataTimeout = 5.0;
    double npcPoseInterval = 1.0 / 12.0;
    // Poses are sent for owned NPCs this near the other player, the nearest this many: an NPC
    // without one walks on its puppet's own legs (its last orders), moonwalking and sliding.
    float npcPoseRange = 50.f;
    size_t npcPoseMax = 32;
    float npcPoseNear = 15.f;        // the nearest few within this get every round, within npcPoseMid every
    float npcPoseMid = 30.f;         // other round, the rest every third
    double npcPoseFullEvery = 2.0;   // a whole pose this often (between, only the bones that changed)
    float puppetNearRange = 150.f;   // puppets nearer the local player are placed every frame
    double npcScanRate = 30.0;      // local NPC scans per second (deaths, drift correction)
    double interpolationDelay = 0.2; // 0.1 froze and jumped over the internet (Tailscale) whenever packets bunched up
    // Playback delay follows the link between these: about 70 ms on a LAN, more when packets bunch up.
    bool adaptiveDelay = true;
    double interpolationMin = 0.08;
    double interpolationMax = 0.35;
    float npcFarRange = 60.f;        // owned NPCs farther than this from the partner are sent at a quarter of the rate
    size_t npcPoseFullRate = 8;      // at most this many poses at the full rate
    int npcPoseFullBudget = 5;       // whole poses a round (the rest wait for the next)
    float npcMoveThreshold = 0.05f;  // an NPC that moved less than this isn't sent again yet
    // One that becomes a puppet goes to where the partner has it over this long, not in one frame:
    // the two games' copies are 0.3 m to a few metres apart at that moment (the playback delay, and
    // what its AI did here meanwhile), and every hand-over showed as a small jump. Further apart
    // than handOverBlendMax it is put there at once. 0.15.0 sync fix 15.
    double handOverBlend = 0.4;
    float handOverBlendMax = 4.f;
    // Waiting this long, at most, for a partner whose game said it is loading.
    double busyGraceMax = 180.0;
    // ... and for one whose game says nothing while their PC still answers (its network thread does, LiveSocket):
    // a load or a freeze nobody announced. Their game gone, nothing answers, and it is the timeout above.
    double frozenGraceMax = 90.0;
    // How much detail goes to the partner: 0 to 3 (see ApplyLinkQuality), 4: found out by the line itself
    // (LinkGrade.h), below 0: the intervals and ranges here as they were set.
    int quality = -1;

    // Different game builds can still play together; NPCs whose ids differ simply don't sync.
    bool allowGameVersionMismatch = true;

    NpcCorrectionPolicy npcPolicy;
};

// The intervals and ranges of a level of detail: 0 low, 1 normal, 2 high, 3 all of it (one PC, one home).
void ApplyLinkQuality(SessionConfig& p_Config, int p_Level);

enum class SessionRole { None, Host, Client };
enum class SessionState { Idle, Listening, Connecting, Connected, Failed };

const char* SessionStateName(SessionState p_State);

// The last sync check (MsgNpcCheck): the partner's NPC positions against ours.
struct NpcSyncReport {
    double at = -1.0;          // session time it was made; below 0: none yet
    bool complete = true;      // every part of the partner's check arrived
    size_t compared = 0;       // NPCs alive (or dead) in both games
    size_t same = 0;           // within 1 m of each other
    size_t fewMetres = 0;  // 1 to 5 m apart
    size_t outOfPlace = 0; // more than 5 m apart
    size_t onlyTheirs = 0;     // the partner's game lists it, ours doesn't
    size_t onlyOurs = 0;
    size_t lifeDiffers = 0;    // alive in one game, dead or knocked out in the other
    std::string worst;         // the worst few, with why
    std::string targets;       // the mission's targets: where each is, in both games
    std::string oneGameOnly;   // NPCs in one game only (a few, named)
};

struct SessionStatus {
    SessionRole role = SessionRole::None;
    SessionState state = SessionState::Idle;
    std::string message;
    std::string peerName;
    std::string peerGameVersion;
    std::string peerModVersion;
    std::string peerAddress;
    bool synced = false;
    uint32_t epoch = 0;
    SceneDesc hostScene;
    SceneDesc peerScene; // host: the mission the client last said it is in, if it isn't ours
    size_t npcsTracked = 0;
    uint64_t posesReceived = 0;
    // Shared NPCs: how many each game runs, and the last ownership check (host).
    size_t npcsPuppeted = 0;
    size_t npcsOwnedByClient = 0;
    std::string ownerCheck;
    NpcSyncReport npcCheck;
    ConnectionStats stats;
    bool peerBusy = false;       // the partner's game is loading
    bool peerPaused = false;     // the partner has their pause menu open
    bool congested = false;      // the link is struggling: NPC detail is sent less often
    bool lostConnection = false; // failed by a timeout or overload (worth reconnecting), not refused or ended
    double playbackDelayMs = 0.0;
    double sendKbps = 0.0;
    // The line itself, where it can be measured (LiveSocket), and the level of detail in use.
    bool lineKnown = false;
    LineState line;
    int quality = 1;
    double npcDelayMs = 0.0;     // how far behind the partner's NPCs are shown, on average
    // What the partner's loading is at (LoadStage_*), and the scene, while peerBusy.
    uint8_t peerBusyStage = LoadStage_None;
    std::string peerBusyScene;
    // What the partner is up to (their alert level, menu, mission stats), if heard lately.
    bool peerStateKnown = false;
    MsgPlayerState peerState;
    // Seconds since the partner was last heard from (connected only).
    double peerSilence = 0.0;
    uint32_t floodDropped = 0; // chat lines, marks and events of theirs dropped as a flood
};

class Session {
public:
    Session(IGameWorld& p_World, SessionConfig p_Config);
    ~Session();

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Host on an already-bound socket.
    void Host(std::unique_ptr<IDatagramSocket> p_Socket);
    void Join(std::unique_ptr<IDatagramSocket> p_Socket, const Endpoint& p_Host, double p_Now);
    void Leave(const std::string& p_Reason, double p_Now);
    // Host: sends the partner away (they are told why) and waits for someone else.
    void KickPeer(const std::string& p_Reason, double p_Now);

    void Tick(double p_Now, float p_Dt);

    // The game calls these when a mission finishes loading and when it is torn down.
    void OnLocalSceneLoaded();
    void OnLocalSceneUnloaded();

    void SendMissionEvent(const std::string& p_Name, const std::string& p_Json);
    void SendChat(const std::string& p_Text, bool p_Quick = false);
    // An NPC (id) or a place (id 0) our player marked for the partner (or took back: MarkKind_Remove).
    void SendMark(uint64_t p_Id, const Vec3& p_Pos, uint8_t p_Kind = MarkKind_Normal);
    // Our game is about to stall for up to p_Seconds (a load), or is done (0): the partner waits.
    // With what the load is at, and the scene it loads if known.
    void NotifyBusy(double p_Now, uint16_t p_Seconds, uint8_t p_Stage = LoadStage_Loading, const std::string& p_Scene = {});
    // What our player is up to, sent to the partner a few times a second (and soon after it changes).
    void SetLocalPlayerState(const MsgPlayerState& p_State) { m_LocalState = p_State; }
    // Our player restarted p_Scene (not one restarted for the partner): theirs restarts too.
    void OnLocalRestart(const std::string& p_Scene);

    // Our game has a reason to run an NPC itself: our 47 hit it (a shot, a thrown item, a blow),
    // or it started looking into something only our game knows of (a coin our 47 threw). If the
    // partner's game runs it (a puppet here, whose AI is off and ignores all that), ours runs it
    // from now on for p_Seconds, and the host is told (a client's claim). One we run already stays
    // ours that long too, however the players stand. Called again, it keeps the claim.
    void ClaimNpc(uint64_t p_Id, double p_Now, double p_Seconds = 3.0, const char* p_Why = "hit by our 47");
    // An NPC our game runs is sick, or was lured somewhere: called every half second or so while it is
    // (0.15.0 sync fix 26, see SessionConfig::errandHold).
    void NpcErrand(uint64_t p_Id, bool p_Sick, double p_Now);

    // Client only: the mission the host is in.
    bool GetHostScene(SceneDesc& p_Out) const;

    // Client only: when the client starts p_Loading, should it load the host's mission instead?
    // Only within the same location: players can each own different locations (for example
    // one has the full game and the other only Part One), and nobody is sent somewhere they
    // didn't start themselves.
    bool RedirectFor(const SceneDesc& p_Loading, SceneDesc& p_Out) const;

    SessionStatus Status() const;

    // Client only: the host's NPCs as last received (for tools such as the test bot).
    void GetHostNpcs(std::vector<NpcState>& p_Out) const;
    bool Active() const { return m_Role != SessionRole::None; }
    bool Synced() const { return IsSynced(); }

    SessionConfig& Config() { return m_Config; }

private:
    void ReceivePackets(double p_Now);
    // p_At: when it came off the line (its packet's arrival).
    void HandleMessage(const Message& p_Msg, double p_Now, double p_At);
    // Host: a connection with a newcomer.
    void StartConnection(const Endpoint& p_With, double p_Now);
    // What our packets' fate says: poses the partner has, and what must go again.
    void TakeFates();
    void SendOwnPose(double p_Now, uint32_t p_Stamp);
    void SendNpcPoses(double p_Now);
    void SendNpcSnapshot(double p_Now);
    void ForgetPoses();
    bool PeerPcAnswers(double p_Now) const;
    void HandleHello(const MsgHello& p_Hello, double p_Now);
    void RejectStranger(const Endpoint& p_From, const std::string& p_Reason);

    // Host: a partner we let go (timed out: their game froze, a long load) who carries on on the
    // old connection instead of saying hello again. Answered, their old connection took our
    // packets for signs of life and never timed out, and we dropped them as a failed attempt
    // every 5 s for minutes (a player's log). So we stay silent to them while they do (each such
    // packet extends it a little): their game times out, reconnects, and its Hello is let in.
    void MuteStalePeer(double p_Now);
    static bool CarriesHello(const Endpoint& p_From, const uint8_t* p_Data, size_t p_Size, double p_Now);
    static bool ReadHello(const Endpoint& p_From, const uint8_t* p_Data, size_t p_Size, double p_Now, MsgHello& p_Out);
    void SendReconnectKick(const Endpoint& p_To, double p_Now);
    uint16_t NewSeqBase(double p_Now);
    uint64_t m_ConnCount = 0;
    uint16_t m_LastSeqSent = 0; // where our last connection's numbering got to (see NewSeqBase)
    bool m_HaveLastSeq = false;
    // Host: tries turned away lately (who from, and their latest packet's number): their later
    // packets are ignored (see ReceivePackets).
    struct RefusedHello {
        Endpoint from;
        uint16_t seq = 0;
        double at = 0.0;
    };
    std::vector<RefusedHello> m_RefusedHellos;
    double m_LastKickAt = -100.0;
    // The connection we last let go: its address and the number our next packet on it would have
    // carried, so "reconnect now" reads as its next packet there (see SendReconnectKick).
    Endpoint m_DroppedFrom {};
    uint16_t m_DroppedSeq = 0;
    int m_KicksSent = 0;
    Endpoint m_StaleFrom {};
    double m_StaleUntil = -1.0;
    bool m_StaleTold = false;

    void UpdateScene();
    void UpdateAvatar(double p_Now);
    void UpdateOutfit();
    void UpdateSkeleton(double p_Now);
    void UpdateNpcsHost(double p_Now);
    void UpdateNpcsClient(float p_Dt);
    void UpdateItems();
    // Shared NPCs: ownership (host), sending ours, playing the partner's.
    void UpdateSharedNpcs(double p_Now);
    // Which of the NPCs the other game runs can see our 47 (see sightRange): taken over.
    void UpdateSight(double p_Now);
    // Our bodies told again soon (see bodyResendFirst), the host's after the client's.
    void ScheduleBodyResend(double p_Now);
    void SetOwners(const std::vector<NpcOwnership>& p_Changes);
    void ReconcilePuppets();
    bool Streaming(uint64_t p_Id) const; // the partner's positions for this NPC are arriving
    bool Unfollowing(uint64_t p_Id) const; // a puppet that wouldn't stay put, running its own AI a while
    void ReleasePuppets();
    void UpdatePuppets(double p_Now);
    uint8_t MyOwner() const { return m_Role == SessionRole::Client ? NpcOwner_Client : NpcOwner_Host; }
    uint8_t OwnerOf(uint64_t p_Id) const {
        const auto s_It = m_NpcOwner.find(p_Id);
        return s_It == m_NpcOwner.end() ? static_cast<uint8_t>(NpcOwner_Host) : s_It->second;
    }
    void UpdateAlerts(double p_Now);
    void UpdatePause();
    bool m_SentPause = false;
    bool m_PartnerPaused = false;

    // Every NPC, listed once a tick at most (each list walks every actor in the level).
    const std::vector<NpcState>& Npcs();
    std::vector<NpcState> m_NpcCache;
    bool m_NpcCacheValid = false;

    // The log (see IGameWorld::Log): printf-style, formatted only when that level is on.
    template <class... A>
    void Log(LogLevel p_Level, const char* p_Category, const char* p_Format, A... p_Args) const {
        if (!m_World.LogEnabled(p_Level))
            return;

        char s_Text[768];
        std::snprintf(s_Text, sizeof(s_Text), p_Format, p_Args...);
        m_World.Log(p_Level, p_Category, s_Text);
    }

    // What the 10-second health line (LogStats) reports, counted since the last one.
    struct LogCounters {
        uint32_t snapshotsOut = 0, npcsOut = 0, snapshotsIn = 0, npcsIn = 0;
        uint32_t posesOut = 0, posesIn = 0;
        uint32_t posesFullOut = 0, poseBonesOut = 0, posesWaiting = 0; // waiting: changes for a pose we hadn't got
        uint32_t posesLost = 0; // on the way to the partner: sent again
        uint32_t unfollowing = 0; // puppets that didn't stay where they were put, given their AI back
        uint32_t bodiesAway = 0;  // ... or kept puppets, drawn in place while their bodies walk out old orders
        uint32_t claims = 0;      // NPCs our 47 hit, taken over from the partner's game
        uint32_t sharedClaims = 0; // busy in both games: given to the one it faces (see the owner check)
        uint32_t sightClaims = 0; // NPCs that could see our 47, taken over from the partner's game
        uint32_t noticeClaims = 0; // of those, by the game's own eyes: noticing our 47 (see sightNative)
        uint32_t fightJoins = 0;  // drawn into a fight in the other game (see fightJoinRange)
        uint32_t ownerChanges = 0, puppetsOn = 0, puppetsOff = 0, staleReleased = 0;
        // How far puppets had got from where we last put them (their legs keep walking).
        double driftSum = 0.0;
        uint32_t driftCount = 0;
        float driftMax = 0.f;
    };
    LogCounters m_LogCount;
    double m_NextStatsLog = 0.0;
    double m_ConnectedAt = -1.0;
    double m_LastStatsAt = -1.0;
    uint64_t m_StatsBytesIn = 0;
    uint64_t m_StatsBytesOut = 0;
    void LogStats(double p_Now);

    // The sync check: ours to the partner every 10 s, theirs put together and compared.
    void SendNpcCheck(double p_Now);
    void OnNpcCheck(const MsgNpcCheck& p_Msg, double p_Now);
    void FinishNpcCheck(double p_Now);
    double m_NextNpcCheck = 0.0;
    std::deque<std::vector<uint8_t>> m_CheckOut; // its parts, one a frame
    uint16_t m_NpcCheckRound = 0;
    struct CheckIn {
        uint16_t round = 0;
        uint8_t parts = 0;
        uint8_t got = 0;
        bool open = false;
        double startedAt = 0.0;
        std::vector<NpcCheckEntry> npcs;
    } m_CheckIn;
    NpcSyncReport m_LastCheck;
    uint16_t m_CheckDone = 0; // the last round finished
    void MeasurePuppetDrift();
    std::string LinkSummary() const;

    // The link: congestion (less NPC detail while it lasts) and the bandwidth we use.
    void UpdateLink(double p_Now);
    double RateScale() const { return m_Congested ? 2.0 : 1.0; }
    bool m_Congested = false;
    int m_StruggleChecks = 0;
    double m_CongestedSeen = -100.0;
    LinkGrade m_Grade;
    int m_Quality = 1;
    double m_NextLinkCheck = 0.0;
    double m_MinRtt = 1e9;
    uint64_t m_LinkBytes = 0;
    double m_LinkBytesAt = 0.0;
    double m_SendKbps = 0.0;
    double m_CongestionToldAt = -1000.0;

    // Our player's state for the partner, and theirs.
    void UpdatePlayerState(double p_Now);
    MsgPlayerState m_LocalState;
    MsgPlayerState m_LocalStateSent;
    double m_NextStateSend = 0.0;
    double m_LastStateSend = -100.0;
    MsgPlayerState m_PeerState;
    double m_PeerStateAt = -1.0;

    // A partner (or a stranger's game) flooding us: chat, marks and events past a sane rate are dropped.
    struct RateGate {
        double tokens = -1.0;
        double last = 0.0;

        bool Take(double p_Now, double p_PerSecond, double p_Burst) {
            if (tokens < 0.0)
                tokens = p_Burst;

            tokens = std::min(p_Burst, tokens + std::max(0.0, p_Now - last) * p_PerSecond);
            last = p_Now;

            if (tokens < 1.0)
                return false;

            tokens -= 1.0;
            return true;
        }
    };
    bool Admit(RateGate& p_Gate, double p_Now, double p_PerSecond, double p_Burst);
    RateGate m_ChatGate, m_MarkGate, m_EventGate;
    uint32_t m_FloodDropped = 0;
    double m_FloodToldAt = -100.0;

    // Stalls: the partner's announced load, and our own frame gaps (packets waited unread meanwhile).
    double m_PeerBusyUntil = 0.0;
    uint8_t m_PeerBusyStage = LoadStage_None;
    std::string m_PeerBusyScene;
    double m_LastTick = -1.0;
    double m_StallGraceUntil = 0.0;
    bool m_LostConnection = false;

    // NPCs known knocked out in either game (announced once).
    std::unordered_set<uint64_t> m_KnownDown;
    struct SentPose {
        Pose pose;           // as the partner has it (packed and unpacked, as on the wire)
        double time = -100.0;
        double fullAt = -100.0;
    };
    std::unordered_map<uint64_t, SentPose> m_PoseSent; // the last pose sent of each NPC we run
    uint64_t m_PoseCount = 0;
    // The NPCs near the partner and how often each one's pose goes. They take turns, each at its own moment: all at
    // once they made every tenth frame of the game that runs them a slow one.
    struct PoseTurn {
        uint64_t id = 0;
        double every = 0.0;
        double nextAt = 0.0;
    };
    std::vector<PoseTurn> m_PoseTurns;
    double m_FullPoses = 0.0; // whole ones that may go now
    double m_FullPosesAt = 0.0;
    // What each message of a while back carried, for when it is lost.
    enum TagKind : uint8_t { Tag_OwnPose = 1, Tag_NpcPose, Tag_Snapshot };
    struct PoseNote {
        uint64_t count = 0, id = 0;
        bool full = false;
        std::array<uint8_t, (kMaxPoseBones + 7) / 8> changed {};
    };
    std::vector<PoseNote> m_PoseNotes;
    struct SnapshotNote {
        uint64_t count = 0;
        std::vector<uint64_t> ids;
    };
    std::vector<SnapshotNote> m_SnapshotNotes;
    uint64_t m_SnapshotCount = 0;
    // Our own skeleton's last poses as the partner got them, and theirs as we did (see MsgPoseDelta).
    struct KnownPose {
        uint64_t count = 0; // 0: none
        Pose pose;
    };
    static constexpr size_t c_KnownPoses = 64;
    std::array<KnownPose, c_KnownPoses> m_OwnPoses, m_TheirPoses;
    uint64_t m_OwnPoseCount = 0, m_OwnPoseArrived = 0;
    double m_OwnPoseFullAt = -100.0;
    Pose m_OwnPoseRead;
    MsgPoseDelta m_OwnPoseSend;
    // A transform stream and its pose stream played back on one delay, the one the worse needs.
    void PlayPair(SnapshotBuffer& p_Xf, PoseBuffer& p_Pose);

    void SendSceneInfo();
    void SendSceneReady(uint32_t p_Epoch);
    void SendClientScene();
    void OnSyncChanged(bool p_Synced);

    void DropPeer(const std::string& p_Reason);
    void Fail(const std::string& p_Reason);
    void ResetSceneState();
    void FlushTo(double p_Now);

    bool IsSynced() const;
    uint32_t SyncedEpoch() const;

    IGameWorld& m_World;
    SessionConfig m_Config;

    std::unique_ptr<IDatagramSocket> m_Socket;
    std::unique_ptr<Connection> m_Conn;

    SessionRole m_Role = SessionRole::None;
    SessionState m_State = SessionState::Idle;
    std::string m_Message;
    std::string m_PeerName;
    std::string m_PeerGameVersion;
    std::string m_PeerModVersion;
    double m_ConnectStart = 0.0;
    double m_PeerAcceptedAt = 0.0;
    bool m_PeerHandshaken = false;

    // Scene. The host owns the epoch counter; every mission load gets a new epoch so
    // late packets from a previous mission can never touch the current one.
    bool m_LocalInScene = false;
    uint32_t m_Epoch = 0;           // host: current scene epoch; client: host's epoch
    SceneDesc m_HostScene;          // client: host's mission (empty when host is in menus)
    uint32_t m_PeerReadyEpoch = 0;  // host: epoch the client reported ready for
    uint32_t m_LocalReadyEpoch = 0; // client: epoch we told the host we are ready for
    bool m_WasSynced = false;
    bool m_ToldAboutMismatch = false;
    SceneDesc m_PeerScene;          // host: where the client says it is when that isn't our mission

    // Avatar
    double m_NextAvatarSend = 0.0;
    SnapshotBuffer m_RemoteAvatar;
    PoseBuffer m_RemotePose;
    Pose m_PoseScratch;
    uint64_t m_PosesReceived = 0;
    SnapshotBuffer m_VictimXf;
    PoseBuffer m_VictimPose;
    uint64_t m_VictimId = 0;
    uint8_t m_VictimFlags = 0;
    double m_VictimLastReceive = -100.0;
    bool m_VictimShown = false;
    Transform m_VictimXfScratch;
    Pose m_VictimPoseScratch;
    MsgVictimPose m_VictimSend;

    void ResetVictim();
    bool m_RemoteAvatarShown = false;
    bool m_HasLocalOutfitSent = false;
    OutfitDesc m_LastSentOutfit;
    bool m_HasRemoteOutfit = false;
    std::vector<int16_t> m_LastSentSkeleton;
    bool m_HasLocalSkeletonSent = false;
    double m_NextSkeletonCheck = 0.0;
    std::vector<int16_t> m_SkeletonScratch;
    OutfitDesc m_RemoteOutfit;

    // NPCs
    uint32_t m_NpcTick = 0;
    double m_NextNpcSend = 0.0;
    double m_NextNpcScan = 0.0;
    float m_NpcScanDt = 0.f;
    std::unordered_map<uint64_t, bool> m_HostNpcAlive;      // host: last seen alive state
    std::unordered_map<uint64_t, NpcState> m_HostNpcs;      // client: latest host state
    std::unordered_set<uint64_t> m_HostDead;                // client: deaths announced by the host
    std::unordered_map<uint64_t, bool> m_ClientNpcAlive;    // client: last seen local alive state
    std::unordered_map<uint64_t, double> m_DeadSince;      // NPCs reading as dead here, not told yet: since when
    // Whether this game may tell the partner an NPC died (see deathConfirm); false = not yet.
    // p_Decided is set when it is settled either way.
    bool MayTellDeath(uint64_t p_Id, bool p_FirstSight, double p_Now, uint8_t p_Ours, bool& p_Decided);
    std::unordered_set<uint64_t> m_KillRequested;           // client: kill requests already sent

    // A partner's kill being applied here: when it was last tried and how often. Tried again while
    // the NPC stays alive (see killRetryInterval). Client: the host's deaths; host: the client's
    // kill requests.
    struct KillTry {
        double at = 0.0;
        int tries = 0;
    };
    std::unordered_map<uint64_t, KillTry> m_KillApplied;
    std::unordered_set<uint64_t> m_KillsAwaited; // host: killed by the client before they came into the mission here
    // Kills the partner's NPC there: now, or again if the last try didn't take. False once given up.
    void ApplyPartnerKill(uint64_t p_Id, bool p_AliveHere, double p_Now);
    // The same for a partner's knock-out (v4): retried soon while it stays standing here.
    std::unordered_map<uint64_t, KillTry> m_KoApplied;
    void RetryPartnerKnockOut(const NpcState& p_Npc, double p_Now);
    // The sync check found it down in the game that runs it and up here (see checkKillRounds).
    void PutDownForCheck(uint64_t p_Id, bool p_KnockedOut, double p_Now);
    // Deaths and knock-outs this game told the partner in this mission (kept across reconnects,
    // cleared with the scene), told again whenever a sync starts (see RetellOwnDowns).
    std::unordered_set<uint64_t> m_MyDeathsTold;
    std::unordered_set<uint64_t> m_MyDownsTold;
    bool m_RetellDue = false;
    void RetellOwnDowns();
    // While a mission we played together goes on without the partner (the link is down, they are
    // reconnecting or reloading): our own kills and knock-outs are noted all the same, to be told
    // when we are together again (see RetellOwnDowns). Each NPC's last state, and since when it
    // reads as dead.
    struct OwnSeen {
        bool alive = true;
        bool down = false;
        double deadAt = -1.0;
        double downAt = -1.0;
    };
    std::unordered_map<uint64_t, OwnSeen> m_OwnSeen;
    bool m_CoopMission = false; // together in this mission at some point (cleared with the scene)
    double m_NextOwnScan = 0.0;
    void ObserveOwnDowns(double p_Now, bool p_Synced);

    // Host: when to tell our bodies again after the partner (re)joined (see bodyResendFirst); 0: not due.
    double m_NextOwnerRefresh = 0.0; // host: when the whole owner list goes again (see ownerRefreshInterval)
    // NPCs the partner's sync check had down there (their game runs them) and up here: how many
    // checks running, and how many fresh rounds of tries the check started (see checkKillRounds).
    std::unordered_map<uint64_t, int> m_CheckDownSeen;
    std::unordered_map<uint64_t, int> m_CheckRounds;
    double m_BodyResendAt = 0.0;
    double m_BodyResendAgainAt = 0.0;

    struct SentNpc {
        Transform xf;
        double time;
        uint64_t in = 0; // the snapshot it went in
    };

    std::unordered_map<uint64_t, SentNpc> m_NpcSent;        // what the partner last got of the NPCs we run

    std::vector<NpcState> m_NpcScratch;

    // Shared NPCs
    std::unordered_map<uint64_t, uint8_t> m_NpcOwner; // both: who runs each NPC (absent: the host)
    struct Puppet {
        // NPCs are sent only while they move (and every 2 s): a longer gap means it stood still.
        // Poses too: a still NPC's go out every half second, and its first move was spread back over
        // that whole wait (it began to turn before it did in the other game).
        Puppet() {
            xf.SetHoldGap(0.6);
            pose.SetHoldGap(0.4, 2.5);
            xf.SetStamps(kStampsPerSecond);
            pose.SetStamps(kStampsPerSecond);
            xf.SetMargin(0.01);
            pose.SetMargin(0.01);
        }
        SnapshotBuffer xf { 0.2 };
        PoseBuffer pose { 0.2 };
        Pose poseNow;               // the stream's latest whole pose (changes laid over the last full one)
        uint32_t poseStamp = 0;
        bool hasPoseStamp = false;
        double lastPose = -100.0;
        double lastData = -100.0; // when its last position arrived
        Transform placed;         // where we last put it (for the log's drift figure)
        bool hasPlaced = false;
        int offPlace = 0;           // drift checks in a row it was far from where we put it
        bool posed = false;
        Transform from;             // where it stood here when it became a puppet (see handOverBlend)
        double fromAt = -1.0;
    };
    std::unordered_map<uint64_t, double> m_OwnerChangedAt; // host: when each NPC last changed hands
    bool m_ReconcileDue = false; // positions of an NPC that isn't a puppet yet have come
    double m_TickNow = 0.0;                                 // the time of the tick under way
    std::unordered_map<uint64_t, Puppet> m_Puppets;   // NPCs the partner runs, as they stream them
    std::unordered_set<uint64_t> m_Puppeted;          // NPCs the world has as puppets now
    // Puppets that don't stay where they're put (the game moves them itself: a scripted walk, a
    // ladder, a vehicle): their own AI runs until then, so at least their legs match their path.
    std::unordered_map<uint64_t, double> m_UnfollowingUntil;
    // Puppets whose bodies don't follow their placings (see letGoDrifters): since when, how far.
    struct BodyAway {
        double since = 0.0;
        float drift = 0.f;
        int backChecks = 0;
    };
    std::unordered_map<uint64_t, BodyAway> m_BodyAway;
    Puppet& PuppetOf(uint64_t p_Id); // the one there is, or a new one that knows the line already
    Vec3 DrawnAt(const NpcState& p_Npc) const; // where it is drawn: its body, or a puppet's placing while its body is away
    // Host: until when an NPC the client saw stays the client's (see sightStick).
    std::unordered_map<uint64_t, double> m_ClientSightKeep;
    std::unordered_map<uint64_t, int> m_UnfollowCount; // times each was let go (the next time doubles)
    std::unordered_map<uint64_t, double> m_ClaimYieldedUntil; // host: left to the client's game, our claims wait
    std::unordered_map<uint64_t, double> m_PuppetedAt; // when each became a puppet here (see unfollowGrace)
    Transform m_RemoteAvatarLast;
    bool m_HaveRemoteAvatar = false;
    double m_NextOwnerCheck = 0.0;
    // Host: NPCs the client's game says are after the client's 47 (hunting, arresting, fighting),
    // and until when (the client sends its alerts a few times a second).
    std::unordered_map<uint64_t, double> m_ClientChasedUntil;
    std::unordered_map<uint64_t, double> m_ClientClaimAt; // when it last claimed each (not by sight)
    // Sight (see sightRange): when the next check is, the NPCs that saw our 47 at the last one,
    // until when each sees it (host: our 47, kept apart from claims, which win over the client's;
    // client: a claim the host hears of as usual), and which of the client's claims are by sight
    // (host: those give way to the host's sight when the host is nearer).
    // The epoch we were last together in (back in it after a hitch: the partner is asked to tell
    // everything again, see MsgSceneReady::again).
    uint32_t m_SyncedInEpoch = 0;
    enum Sight : uint8_t { Sight_None, Sight_Sees, Sight_Notices, Sight_Full };
    struct Seen {
        uint8_t level = Sight_None;
        double at = -1e9; // when it was last this much
    };
    std::unordered_map<uint64_t, Seen> m_SeesUsHow;     // for m_SeesUsUntil
    std::unordered_map<uint64_t, uint8_t> m_ClientSeenHow; // for m_ClientSeenUntil
    uint8_t SeesOurs(uint64_t p_Id, double p_Now) const;   // Sight_* (our own 47)
    uint8_t SeesClients(uint64_t p_Id, double p_Now) const; // host: the client's
    void SawUs(const NpcState& p_Npc, float p_Dist, uint8_t p_Level, double p_Now, bool p_ByGame);
    // The game's own eyes: seen to work; saw nothing so far though they should have (see sightNative).
    bool m_EyesWork = false, m_EyesOff = false;
    int m_EyesMissed = 0;
    // Host: until when one that was drawn into a fight stays with the game the fight is in (see fightJoinRange).
    std::unordered_map<uint64_t, double> m_FightKeep;
    double m_NextSightCheck = 0.0;
    std::unordered_set<uint64_t> m_SawUsLast;
    std::unordered_map<uint64_t, double> m_SeesUsUntil;
    std::unordered_map<uint64_t, double> m_ClientSeenUntil;
    // The partner's alerts as last received, and those of NPCs that came to us from the partner,
    // held a while after (see alertCarry): id -> (tension, until).
    std::vector<NpcAlert> m_LastPeerAlerts;
    std::unordered_map<uint64_t, std::pair<uint8_t, double>> m_CarriedAlerts;
    void ApplyAlerts();
    // The NPC our 47 is in contact with (fighting, choking, subduing), standing, and until when:
    // it must be run by our own game. On the client it was a puppet whose AI the partner's game
    // ran, and fists went through it without a reaction. The host keeps its own; a client's is
    // handed to it (and its own copy stops being a puppet at once).
    uint64_t m_ContactId = 0;
    double m_ContactUntil = -1.0;
    // NPCs our 47 hit (ClaimNpc), ours to run until then.
    std::unordered_map<uint64_t, double> m_ClaimedUntil;
    std::unordered_map<uint64_t, double> m_ClaimToldUntil; // client: what the host was last told
    bool Claimed(uint64_t p_Id) const {
        const auto s_It = m_ClaimedUntil.find(p_Id);
        return s_It != m_ClaimedUntil.end() && m_LastTick < s_It->second;
    }
    bool InContact(uint64_t p_Id) const { return p_Id != 0 && ((p_Id == m_ContactId && m_LastTick < m_ContactUntil) || Claimed(p_Id)); }
    bool HoldsHere(uint64_t p_Id);
    struct Errand {
        double since = -100.0, seenAt = -100.0;
        bool sick = false;
    };
    std::unordered_map<uint64_t, Errand> m_Errands;              // of NPCs we run
    std::unordered_map<uint64_t, double> m_ClientErrandUntil;    // host: of those the client runs
    std::unordered_map<uint64_t, double> m_HitUntil;             // our 47 hit it: before any errand
    bool OnErrand(uint64_t p_Id, double p_Now) const {
        const auto s_It = m_Errands.find(p_Id);
        return s_It != m_Errands.end() && p_Now - s_It->second.seenAt < 1.5 && p_Now - s_It->second.since < m_Config.errandMax;
    }
    std::string Who(uint64_t p_Id) const; // "0123456789abcdef (Tamara Vidal)": its id and, if known, its name
    std::unordered_map<uint64_t, int> m_TargetDiffers;     // the partner's targets that aren't ours: checks running
    std::unordered_map<uint64_t, double> m_HotClaimSince;  // client: the other claims, since when
    std::unordered_map<uint64_t, double> m_CalmClaimSince; // client: calm claims (see HoldsHere), since when
    double m_NextNpcPoseSend = 0.0;
    uint32_t m_PuppetFrame = 0;
    std::vector<uint64_t> m_PoseIds;
    MsgNpcPose m_NpcPoseSend;
    Pose m_NpcPoseScratch;
    Pose m_NpcPoseRead;
    std::vector<NpcState> m_SharedScratch;
    std::string m_OwnerCheck;
    std::vector<ItemChange> m_ItemScratch;
    MsgAlerts m_AlertSend;
    double m_NextAlertSend = 0.0;
    std::vector<std::vector<uint8_t>> m_OutScratch;
};

} // namespace coop
