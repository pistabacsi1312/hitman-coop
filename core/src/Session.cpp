#include "coop/Session.h"

#include "coop/PoseMath.h"

#include <cstring>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include <limits>

namespace coop {

namespace {
// Hunting, arresting or fighting (EGameTension 6 and up): after a 47, not just looking around.
constexpr uint8_t c_ChasingTension = 6;
constexpr uint8_t c_FightTension = 7; // an arrest, a fight
constexpr uint8_t NpcOwner_Nobody = 255;
}


// NPCs that haven't moved are still resent this often, so a lost snapshot can't leave one stale forever.
static constexpr double c_NpcRefreshInterval = 2.0;
static constexpr float c_NpcTurnThreshold = 0.035f; // about 2 degrees
static constexpr double c_HandshakeTimeout = 5.0;
// A newcomer may take the place of a partner silent this long (they are likely the same player
// reconnecting, whose old address the host still holds).
static constexpr double c_ReplaceSilence = 2.5;
// A frame gap this long is our own stall: the partner isn't timed out for what we didn't read.
static constexpr double c_StallGap = 1.5;
// Silent to a partner on a stale connection while they keep sending on it, and this long after
// (see MuteStalePeer).
static constexpr double c_StaleQuiet = 3.0;
// What the host's "reconnect now" to a partner on a stale connection says (see SendReconnectKick).
// The client that reads it reconnects at once, instead of after its 10 s timeout.
static const char* const c_FullReason = "This session already has two players.";
static const char* const c_ReconnectReason = "reconnect: the host let this connection go";
static constexpr double c_PoseHold = 1.5; // a puppet keeps its last pose this long without a new one
// A bone counts as turned from about half a degree on for an NPC, a quarter for the players (seen from close up):
// the cosine of half of it.
static constexpr float c_NpcPoseSame = 0.99999f;
static constexpr float c_OwnPoseSame = 0.9999975f;
static constexpr double c_OwnPoseFullEvery = 2.0;
// The partner goes on the way they were going for this long when their next position is late.
static constexpr double c_Carry = 0.06;
// Listing every NPC of the level is dear: what needs the list this soon takes the one there is.
static constexpr double c_ListAhead = 0.006;

// A position's time, by the sender's clock: tenths of a millisecond. (Whole ones, at 90 a second, made a run
// a tenth faster and slower from one to the next.)
static uint32_t Stamp(double p_Now) {
    return static_cast<uint32_t>(static_cast<uint64_t>(p_Now * kStampsPerSecond));
}

// Tools (the connection test, the bot) send no game version, so they never trigger the warning.
static bool VersionsDiffer(const std::string& p_A, const std::string& p_B) {
    return !p_A.empty() && !p_B.empty() && p_A != p_B;
}

const char* SessionStateName(SessionState p_State) {
    switch (p_State) {
        case SessionState::Idle: return "Idle";
        case SessionState::Listening: return "Hosting, waiting for a friend";
        case SessionState::Connecting: return "Connecting";
        case SessionState::Connected: return "Connected";
        case SessionState::Failed: return "Failed";
        default: return "Unknown";
    }
}

Session::Session(IGameWorld& p_World, SessionConfig p_Config) :
    m_World(p_World),
    m_Config(std::move(p_Config)),
    m_RemoteAvatar(m_Config.interpolationDelay),
    m_RemotePose(m_Config.interpolationDelay, 48),
    m_VictimXf(m_Config.interpolationDelay),
    m_VictimPose(m_Config.interpolationDelay, 48),
    m_PoseNotes(2048),
    m_SnapshotNotes(256) {
    for (SnapshotBuffer* s_Path : { &m_RemoteAvatar, &m_VictimXf })
        s_Path->SetStamps(kStampsPerSecond);

    for (PoseBuffer* s_Poses : { &m_RemotePose, &m_VictimPose })
        s_Poses->SetStamps(kStampsPerSecond);

    m_RemoteAvatar.SetCarry(c_Carry);
    m_VictimXf.SetCarry(c_Carry);
}

void ApplyLinkQuality(SessionConfig& p_Config, int p_Level) {
    struct Level {
        double npcs, poses, players; // a second
        size_t most;                 // poses of this many NPCs...
        float range;                 // ... within this far of the partner
        size_t fullRate;             // this many of them, within "close", at the full rate; "middle" half, the rest a third
        float close, middle;
        int whole;                   // whole poses in the time of one round
        float far;                   // positions of those beyond: a quarter as often
        float moved;
    };
    static constexpr Level c_Levels[] = {
        { 10.0, 8.0, 30.0, 16, 35.f, 8, 15.f, 30.f, 5, 60.f, 0.05f },
        { 15.0, 12.0, 45.0, 32, 50.f, 8, 15.f, 30.f, 5, 60.f, 0.05f },
        { 20.0, 15.0, 60.0, 40, 60.f, 16, 25.f, 45.f, 6, 75.f, 0.03f },
        { 40.0, 30.0, 90.0, 96, 90.f, 96, 95.f, 95.f, 9, 95.f, 0.02f },
    };
    const Level& l = c_Levels[std::clamp(p_Level, 0, 3)];
    p_Config.npcInterval = 1.0 / l.npcs;
    p_Config.npcPoseInterval = 1.0 / l.poses;
    p_Config.avatarInterval = 1.0 / l.players;
    p_Config.npcPoseMax = l.most;
    p_Config.npcPoseRange = l.range;
    p_Config.npcPoseFullRate = l.fullRate;
    p_Config.npcPoseNear = l.close;
    p_Config.npcPoseMid = l.middle;
    p_Config.npcPoseFullBudget = l.whole;
    p_Config.npcFarRange = l.far;
    p_Config.npcMoveThreshold = l.moved;
    // How far behind to show things is found out by itself (TimedBuffer::Wanted).
    p_Config.interpolationMin = 0.02;
}

// Both sides' lists of poses begin with the connection: a pose is told by its number on it.
void Session::ForgetPoses() {
    for (auto* s_List : { &m_OwnPoses, &m_TheirPoses })
        for (auto& s_Known : *s_List)
            s_Known.count = 0;

    m_OwnPoseCount = m_OwnPoseArrived = 0;
    m_OwnPoseFullAt = -100.0;
    m_CheckOut.clear();
    m_Grade.Reset();
}

void Session::StartConnection(const Endpoint& p_With, double p_Now) {
    m_Conn = std::make_unique<Connection>(p_With, NewSeqBase(p_Now));
    m_PeerAcceptedAt = p_Now;
    m_PeerHandshaken = false;
    ForgetPoses();
}

// Their game says nothing, but the thread at their end of the line does.
bool Session::PeerPcAnswers(double p_Now) const {
    LineState s_Line;
    return m_Socket && m_Socket->Line(s_Line) && p_Now - s_Line.heardAt < 2.5;
}

void Session::ResetVictim() {
    if (m_VictimShown)
        m_World.ReleaseRemoteVictim();

    m_VictimShown = false;
    m_VictimId = 0;
    m_VictimXf.Clear();
    m_VictimPose.Clear();
}

Session::~Session() = default;

void Session::Host(std::unique_ptr<IDatagramSocket> p_Socket) {
    m_Socket = std::move(p_Socket);
    m_Conn.reset();
    m_Role = SessionRole::Host;
    m_State = SessionState::Listening;
    m_Message = "Hosting. Waiting for a friend to join.";
    m_PeerHandshaken = false;
    m_PeerReadyEpoch = 0;

    // The host may already be in a mission when it starts hosting.
    m_LocalInScene = m_World.IsInScene();

    if (m_LocalInScene && ++m_Epoch == 0)
        ++m_Epoch;

    Log(LogLevel::Info, "net", "hosting (mod %s, protocol %u, game %s, %s)", m_Config.modVersion.c_str(), kProtocolVersion,
        m_Config.gameVersion.c_str(), m_LocalInScene ? "already in a mission" : "not in a mission yet");
}

void Session::Join(std::unique_ptr<IDatagramSocket> p_Socket, const Endpoint& p_Host, double p_Now) {
    m_Socket = std::move(p_Socket);
    m_Conn = std::make_unique<Connection>(p_Host, NewSeqBase(p_Now));
    m_Conn->RequireAnswer();
    ForgetPoses();
    m_Role = SessionRole::Client;
    m_State = SessionState::Connecting;
    m_Message = "Connecting to " + p_Host.ToString() + "...";
    m_ConnectStart = p_Now;
    m_LostConnection = false;
    m_PeerStateAt = -1.0;
    m_PeerBusyUntil = 0.0;
    m_Epoch = 0;
    m_HostScene = {};
    m_LocalReadyEpoch = 0;
    m_LocalInScene = m_World.IsInScene();

    Log(LogLevel::Info, "net", "joining %s %s (mod %s, protocol %u, game %s)", p_Host.IsSteam() ? "through Steam," : p_Host.IsRelay() ? "through the co-op server," : "directly,",
        p_Host.ToString().c_str(), m_Config.modVersion.c_str(), kProtocolVersion, m_Config.gameVersion.c_str());

    MsgHello s_Hello;
    s_Hello.modVersion = m_Config.modVersion;
    s_Hello.gameVersion = m_Config.gameVersion;
    s_Hello.playerName = m_Config.playerName;
    m_Conn->SendReliable(MsgType::Hello, Encode(s_Hello));

    FlushTo(p_Now);
}

void Session::Leave(const std::string& p_Reason, double p_Now) {
    Log(LogLevel::Info, "net", "leaving: %s%s", p_Reason.c_str(), LinkSummary().c_str());

    if (m_Conn) {
        MsgReject s_Bye { p_Reason };
        m_Conn->SendReliable(MsgType::Disconnect, Encode(s_Bye));
        FlushTo(p_Now);
    }

    ResetSceneState();
    m_Conn.reset();
    m_Socket.reset();
    m_Role = SessionRole::None;
    m_State = SessionState::Idle;
    m_Message = p_Reason;
    m_LostConnection = false;
    m_PeerStateAt = -1.0;
    m_PeerName.clear();
    m_PeerGameVersion.clear();
    m_PeerHandshaken = false;
    m_Epoch = 0;
    m_HostScene = {};
    m_PeerReadyEpoch = 0;
    m_LocalReadyEpoch = 0;
    m_HasRemoteOutfit = false;
}

void Session::KickPeer(const std::string& p_Reason, double p_Now) {
    if (m_Role != SessionRole::Host || !m_Conn || !m_PeerHandshaken)
        return;

    const std::string s_Name = m_PeerName;
    m_Conn->SendReliable(MsgType::Disconnect, Encode(MsgReject { p_Reason }));
    FlushTo(p_Now);
    DropPeer("You removed " + s_Name + ".");
}

void Session::Fail(const std::string& p_Reason) {
    Log(LogLevel::Warn, "net", "session ended: %s%s", p_Reason.c_str(), LinkSummary().c_str());
    ResetSceneState();
    m_Conn.reset();
    m_Socket.reset();
    m_Role = SessionRole::None;
    m_State = SessionState::Failed;
    m_Message = p_Reason;
    m_PeerStateAt = -1.0;
    m_PeerHandshaken = false;
    m_HasRemoteOutfit = false;
    m_World.Notify(p_Reason);
}

void Session::DropPeer(const std::string& p_Reason) {
    Log(LogLevel::Info, "net", "partner gone: %s%s", p_Reason.c_str(), LinkSummary().c_str());

    if (m_Conn) {
        m_DroppedFrom = m_Conn->Remote();
        m_DroppedSeq = m_Conn->NextLocalSeq();
        m_KicksSent = 0;
    }
    ResetSceneState();
    m_PeerScene = {};
    m_Conn.reset();
    m_State = SessionState::Listening;
    m_Message = p_Reason + " Waiting for a friend to join.";
    m_PeerStateAt = -1.0;
    m_PeerBusyUntil = 0.0;
    m_PeerName.clear();
    m_PeerGameVersion.clear();
    m_PeerHandshaken = false;
    m_PeerReadyEpoch = 0;
    m_HasRemoteOutfit = false;
    m_World.Notify(p_Reason);
}

void Session::ResetSceneState() {
    if (m_WasSynced)
        OnSyncChanged(false);

    m_WasSynced = false;
    m_RemoteAvatar.Clear();
    m_RemotePose.Clear();
    ResetVictim();
    m_HostNpcAlive.clear();
    m_DeadSince.clear();
    m_HostNpcs.clear();
    m_HostDead.clear();
    m_ClientNpcAlive.clear();
    m_KillRequested.clear();
    m_KillApplied.clear();
    m_KillsAwaited.clear();
    m_KoApplied.clear();
    m_CheckDownSeen.clear();
    m_CheckRounds.clear();
    m_BodyResendAt = 0.0;
    m_BodyResendAgainAt = 0.0;
    m_NpcSent.clear();
    m_KnownDown.clear();
    m_PoseSent.clear();
    m_NpcCacheValid = false;
    m_ToldAboutMismatch = false;
}

void Session::OnLocalSceneLoaded() {
    ResetSceneState();
    m_MyDeathsTold.clear();
    m_MyDownsTold.clear();
    m_OwnSeen.clear();
    m_CoopMission = false;
    m_LocalInScene = true;

    if (m_Role == SessionRole::Host) {
        ++m_Epoch;

        if (m_Epoch == 0)
            ++m_Epoch;

        SendSceneInfo();

        if (!m_PeerScene.Empty() && !m_PeerScene.SameLocationAs(m_World.CurrentScene())) {
            m_World.Notify(m_PeerName + " is in " + LocationDisplayName(m_PeerScene.Location()) +
                ", a different location. Pick a location you both own.");
        }
    }
    else if (m_Role == SessionRole::Client) {
        m_LocalReadyEpoch = 0;
    }

    // Our load is done: the partner stops waiting.
    if (m_Conn && m_State == SessionState::Connected)
        m_Conn->SendReliable(MsgType::Busy, Encode(MsgBusy { 0 }));
}

void Session::OnLocalSceneUnloaded() {
    ResetSceneState();
    m_MyDeathsTold.clear();
    m_MyDownsTold.clear();
    m_OwnSeen.clear();
    m_CoopMission = false;
    m_LocalInScene = false;

    if (m_Role == SessionRole::Host) {
        SendSceneInfo();
    }
    else if (m_Role == SessionRole::Client) {
        if (m_LocalReadyEpoch != 0) {
            SendSceneReady(0);
            m_LocalReadyEpoch = 0;
        }

        SendClientScene(); // back in the menus
    }
}

void Session::SendMissionEvent(const std::string& p_Name, const std::string& p_Json) {
    if (m_State != SessionState::Connected || !m_Conn)
        return;

    MsgMissionEvent s_Event { p_Name, p_Json.size() > kMaxEventJson ? p_Json.substr(0, kMaxEventJson) : p_Json };
    m_Conn->SendReliable(MsgType::MissionEvent, Encode(s_Event));
}

void Session::ClaimNpc(uint64_t p_Id, double p_Now, double p_Seconds, const char* p_Why) {
    if (p_Id == 0 || !IsSynced() || !m_Conn)
        return;

    p_Seconds = std::clamp(p_Seconds, 0.5, 120.0);

    if (p_Why && std::strstr(p_Why, "hit by")) {
        std::erase_if(m_HitUntil, [&](const auto& p_Hit) { return p_Hit.second < p_Now; });
        m_HitUntil[p_Id] = p_Now + p_Seconds;
    }
    else if (m_Role == SessionRole::Host && OwnerOf(p_Id) == NpcOwner_Client) {
        // On an errand in the client's game (sick, lured): a puppet here, whose part in something here (an
        // event names it) is no reason to take it off that.
        if (const auto s_Errand = m_ClientErrandUntil.find(p_Id); s_Errand != m_ClientErrandUntil.end() && s_Errand->second > p_Now)
            return;
    }

    // Host: just left to the client's game, busy with their 47 (see the owner check): our game's
    // next reasons for it don't take it back meanwhile.
    // Nor once that wait is over, while it is still busy with the client's 47 and can't see ours.
    if (m_Role == SessionRole::Host && OwnerOf(p_Id) == NpcOwner_Client) {
        const auto s_Yield = m_ClaimYieldedUntil.find(p_Id);

        if (s_Yield != m_ClaimYieldedUntil.end() && s_Yield->second > p_Now)
            return;

        if (s_Yield != m_ClaimYieldedUntil.end()) {
            const auto s_Chase = m_ClientChasedUntil.find(p_Id);
            const bool s_TheirBusy = (s_Chase != m_ClientChasedUntil.end() && s_Chase->second > p_Now) ||
                SeesClients(p_Id, p_Now) >= Sight_Notices;
            const bool s_SeesOurs = SeesOurs(p_Id, p_Now) != Sight_None;

            if (s_TheirBusy && !s_SeesOurs) {
                s_Yield->second = p_Now + m_Config.ownerHoldTime;
                return;
            }
        }
    }

    // Client: a claim for something calm in our game (it turned sick, it came to look at a
    // noise) is held here only a moment if the host keeps the NPC (see HoldsHere).
    if (m_Role == SessionRole::Client) {
        const bool s_Calm = p_Why && (std::strstr(p_Why, "sick") || std::strstr(p_Why, "Sick") || std::strstr(p_Why, "Curious"));

        if (!s_Calm) {
            // One that turns hot, or a new one: from now. One kept going: since it began.
            if (m_CalmClaimSince.erase(p_Id) || !Claimed(p_Id) || !m_HotClaimSince.count(p_Id))
                m_HotClaimSince[p_Id] = p_Now;
        }
        else if (!Claimed(p_Id)) {
            m_CalmClaimSince[p_Id] = p_Now;
            m_HotClaimSince.erase(p_Id);
        }
    }

    const bool s_New = !Claimed(p_Id);
    double& s_Until = m_ClaimedUntil[p_Id];
    s_Until = std::max(s_Until, p_Now + p_Seconds);
    const bool s_Theirs = OwnerOf(p_Id) != MyOwner();

    // Client: the host hears of a new claim, and of one kept going before what it knows runs out.
    if (m_Role == SessionRole::Client) {
        double& s_Told = m_ClaimToldUntil[p_Id];

        if (s_New || s_Told < p_Now + 1.5 || s_Until > s_Told + 5.0) {
            const double s_For = std::clamp(s_Until - p_Now, 0.5, 120.0);
            MsgNpcClaim s_Claim { m_Epoch, p_Id, static_cast<uint16_t>(s_For * 10.0) };
            s_Claim.errand = OnErrand(p_Id, p_Now) && !m_HotClaimSince.count(p_Id);
            m_Conn->SendReliable(MsgType::NpcClaim, Encode(s_Claim));
            s_Told = s_Until;
        }
    }

    if (!s_New)
        return;

    ++m_LogCount.claims;
    Log(LogLevel::Debug, "npc", "%016llx %s%s (ours for %.0f s)", static_cast<unsigned long long>(p_Id), p_Why ? p_Why : "claimed",
        s_Theirs ? ": ours to run from now" : "", p_Seconds);

    // A puppet here: its own AI back at once, before the hit's reaction is decided.
    if (m_Puppeted.count(p_Id))
        ReconcilePuppets();

    // Host: the owners are looked at now, so the client's game hears straight away that this NPC
    // is ours (both games ran it until the next look).
    if (m_Role == SessionRole::Host && s_Theirs)
        m_NextOwnerCheck = std::min(m_NextOwnerCheck, p_Now);

    // Old claims go (a long fight keeps renewing its own).
    std::erase_if(m_ClaimedUntil, [&](const auto& p_Claim) { return p_Claim.second < p_Now - 10.0; });
    std::erase_if(m_ClaimYieldedUntil, [&](const auto& p_Yield) { return p_Yield.second < p_Now - 10.0; });
    std::erase_if(m_ClaimToldUntil, [&](const auto& p_Claim) { return p_Claim.second < p_Now - 10.0; });
    std::erase_if(m_CalmClaimSince, [&](const auto& p_Calm) { return !Claimed(p_Calm.first); });
    std::erase_if(m_HotClaimSince, [&](const auto& p_Hot) { return !Claimed(p_Hot.first); });
}

void Session::NpcErrand(uint64_t p_Id, bool p_Sick, double p_Now) {
    if (p_Id == 0 || !IsSynced() || OwnerOf(p_Id) != MyOwner())
        return;

    Errand& s_Errand = m_Errands[p_Id];

    if (p_Now - s_Errand.seenAt > 3.0) {
        s_Errand.since = p_Now;
        Log(LogLevel::Debug, "npc", "%s is %s here: our game runs it until that is over", Who(p_Id).c_str(), p_Sick ? "sick" : "lured somewhere");
    }

    s_Errand.seenAt = p_Now;
    s_Errand.sick = p_Sick;

    if (p_Now - s_Errand.since < m_Config.errandMax)
        ClaimNpc(p_Id, p_Now, m_Config.errandHold, p_Sick ? "is sick in our game" : "is Curious in our game, lured somewhere");

    if (m_Errands.size() > 64)
        std::erase_if(m_Errands, [&](const auto& p_Old) { return p_Now - p_Old.second.seenAt > 10.0; });
}

void Session::SendChat(const std::string& p_Text, bool p_Quick) {
    if (m_State != SessionState::Connected || !m_Conn || p_Text.empty())
        return;

    m_Conn->SendReliable(MsgType::Chat, Encode(MsgChat { static_cast<uint8_t>(p_Quick ? 1 : 0), p_Text.substr(0, kMaxChatLen) }));
}

void Session::SendMark(uint64_t p_Id, const Vec3& p_Pos, uint8_t p_Kind) {
    if (IsSynced())
        m_Conn->SendReliable(MsgType::Mark, Encode(MsgMark { m_Epoch, p_Id, p_Pos, p_Kind }));
}

void Session::NotifyBusy(double p_Now, uint16_t p_Seconds, uint8_t p_Stage, const std::string& p_Scene) {
    if (m_State != SessionState::Connected || !m_Conn)
        return;

    MsgBusy s_Busy { p_Seconds, p_Seconds == 0 ? static_cast<uint8_t>(LoadStage_None) : p_Stage, p_Seconds == 0 ? std::string() : p_Scene.substr(0, 256) };
    m_Conn->SendReliable(MsgType::Busy, Encode(s_Busy));
    FlushTo(p_Now); // now: the stall may come before the next tick
}

bool Session::Admit(RateGate& p_Gate, double p_Now, double p_PerSecond, double p_Burst) {
    if (p_Gate.Take(p_Now, p_PerSecond, p_Burst))
        return true;

    ++m_FloodDropped;

    if (p_Now - m_FloodToldAt > 30.0) {
        m_FloodToldAt = p_Now;
        m_World.Notify("Too many messages from " + (m_PeerName.empty() ? std::string("your partner") : m_PeerName) +
            " at once: some were left out.");
    }

    return false;
}

void Session::UpdatePlayerState(double p_Now) {
    if (!m_Conn)
        return;

    // Twice a second, and soon after a change (unreliable: a lost one is replaced by the next).
    const bool s_Changed = !(m_LocalState == m_LocalStateSent);

    if (p_Now < m_NextStateSend && !(s_Changed && p_Now - m_LastStateSend > 0.15))
        return;

    m_Conn->SendUnreliable(MsgType::PlayerState, Encode(m_LocalState));
    m_LocalStateSent = m_LocalState;
    m_LastStateSend = p_Now;
    m_NextStateSend = p_Now + 0.5;
}

bool Session::GetHostScene(SceneDesc& p_Out) const {
    if (m_Role != SessionRole::Client || m_State != SessionState::Connected || m_HostScene.Empty())
        return false;

    p_Out = m_HostScene;
    return true;
}

void Session::GetHostNpcs(std::vector<NpcState>& p_Out) const {
    for (const auto& [s_Id, s_Npc] : m_HostNpcs) {
        NpcState s_State = s_Npc;

        if (m_HostDead.count(s_Id))
            s_State.flags &= ~NpcFlag_Alive;

        p_Out.push_back(s_State);
    }
}

bool Session::RedirectFor(const SceneDesc& p_Loading, SceneDesc& p_Out) const {
    SceneDesc s_Host;

    if (!GetHostScene(s_Host) || s_Host.SameAs(p_Loading) || !s_Host.SameLocationAs(p_Loading))
        return false;

    p_Out = s_Host;
    return true;
}

SessionStatus Session::Status() const {
    SessionStatus s_Status;
    s_Status.role = m_Role;
    s_Status.state = m_State;
    s_Status.message = m_Message;
    s_Status.peerName = m_PeerName;
    s_Status.peerGameVersion = m_PeerGameVersion;
    s_Status.peerModVersion = m_PeerModVersion;
    s_Status.synced = IsSynced();
    s_Status.epoch = m_Epoch;
    s_Status.hostScene = m_Role == SessionRole::Client ? m_HostScene : SceneDesc {};
    s_Status.peerScene = m_Role == SessionRole::Host ? m_PeerScene : SceneDesc {};
    s_Status.npcsTracked = m_Role == SessionRole::Host ? m_HostNpcAlive.size() : m_HostNpcs.size();
    s_Status.posesReceived = m_PosesReceived;

    if (m_Conn) {
        s_Status.stats = m_Conn->Stats();
        s_Status.peerAddress = m_Conn->Remote().ToString();
    }

    s_Status.npcsPuppeted = m_Puppeted.size();
    s_Status.ownerCheck = m_OwnerCheck;
    s_Status.npcCheck = m_LastCheck;

    for (const auto& [s_Id, s_Owner] : m_NpcOwner)
        s_Status.npcsOwnedByClient += s_Owner == NpcOwner_Client ? 1 : 0;

    s_Status.peerBusy = m_PeerBusyUntil > m_LastTick;
    s_Status.peerPaused = m_PartnerPaused;
    s_Status.congested = m_Congested;
    s_Status.lostConnection = m_LostConnection;
    s_Status.playbackDelayMs = m_RemoteAvatar.Delay() * 1000.0;
    s_Status.sendKbps = m_SendKbps;
    s_Status.quality = m_Quality;
    s_Status.lineKnown = m_Socket && m_Conn && m_Socket->Line(s_Status.line);

    // The ping players know from other games: the line's, without the frames of the two games.
    if (s_Status.lineKnown) {
        s_Status.stats.pingMs = s_Status.line.rttMs;
        s_Status.stats.lossPercent = std::max(s_Status.line.lossPercent * 0.5, s_Status.stats.lossPercent);
    }

    {
        double s_Sum = 0.0;
        size_t s_Count = 0;

        for (const auto& [s_Id, s_Puppet] : m_Puppets)
            if (s_Puppet.hasPlaced) {
                s_Sum += s_Puppet.xf.Delay();
                ++s_Count;
            }

        s_Status.npcDelayMs = s_Count ? s_Sum / s_Count * 1000.0 : 0.0;
    }

    if (s_Status.peerBusy) {
        s_Status.peerBusyStage = m_PeerBusyStage;
        s_Status.peerBusyScene = m_PeerBusyScene;
    }

    s_Status.peerStateKnown = m_State == SessionState::Connected && m_PeerStateAt >= 0.0 && m_LastTick - m_PeerStateAt < 3.0;

    if (s_Status.peerStateKnown)
        s_Status.peerState = m_PeerState;

    if (m_Conn && m_State == SessionState::Connected && m_Conn->HasReceived())
        s_Status.peerSilence = std::max(0.0, m_LastTick - m_Conn->LastReceiveTime());

    s_Status.floodDropped = m_FloodDropped;
    return s_Status;
}

bool Session::IsSynced() const {
    if (m_State != SessionState::Connected || !m_LocalInScene || m_Epoch == 0 || !m_World.IsInScene())
        return false;

    if (m_Role == SessionRole::Host)
        return m_PeerReadyEpoch == m_Epoch;

    return !m_HostScene.Empty() && m_LocalReadyEpoch == m_Epoch;
}

uint32_t Session::SyncedEpoch() const {
    return IsSynced() ? m_Epoch : 0;
}

void Session::Tick(double p_Now, float p_Dt) {
    // Our own kills, even while the partner is away: see ObserveOwnDowns. Connected, it rides on
    // the NPC scan below (one walk of the level's actors a scan, the costliest thing the mod does);
    // otherwise (no session while reconnecting, or waiting for the partner) on its own, as often.
    const bool s_OwnScanDue = m_CoopMission && m_LocalInScene && m_World.IsInScene() && p_Now >= m_NextOwnScan;

    if (s_OwnScanDue)
        m_NextOwnScan = p_Now + 1.0 / m_Config.npcScanRate;

    if (m_Role == SessionRole::None) {
        if (s_OwnScanDue) {
            m_NpcCacheValid = false;
            ObserveOwnDowns(p_Now, false);
        }

        return;
    }

    m_TickNow = p_Now;

    // A long gap since the last tick is our own stall (a load): what the partner sent meanwhile is
    // only being read now, so their silence isn't counted until it has been.
    if (m_LastTick >= 0.0 && p_Now - m_LastTick > c_StallGap)
        m_StallGraceUntil = p_Now + 3.0;

    m_LastTick = p_Now;
    m_NpcCacheValid = false;

    if (m_Socket)
        m_Socket->SetPeer(m_Conn ? m_Conn->Remote() : Endpoint {});

    if (m_Config.quality >= 0) {
        m_Quality = m_Config.quality > 3 ? m_Grade.Level() : m_Config.quality;
        ApplyLinkQuality(m_Config, m_Quality);
    }

    ReceivePackets(p_Now);
    TakeFates();

    if (m_Role == SessionRole::None)
        return;

    if (m_Role == SessionRole::Client && m_State == SessionState::Connecting &&
        p_Now - m_ConnectStart > m_Config.connectTimeout) {
        if (m_Conn && m_Conn->Remote().IsSteam())
            Fail("No answer from your friend through Steam. Check that their game is still hosting, and that they have this HITMAN Co-op version too.");
        else if (m_Conn && m_Conn->Remote().IsRelay())
            Fail("No answer from the host through the co-op server. Check the join code, and that the host's game is still hosting.");
        else
            Fail("No answer from the host. Check the address, and that the host forwarded UDP port " +
                std::to_string(m_Conn ? m_Conn->Remote().port : kDefaultPort) + " or that you share a VPN like Tailscale.");

        m_LostConnection = true; // no answer, not a refusal: worth another try if this host was reachable before
        return;
    }

    if (m_Conn) {
        const bool s_Handshaken = m_Role == SessionRole::Client || m_PeerHandshaken;
        const double s_Silence = p_Now - m_Conn->LastReceiveTime();

        if (m_Role == SessionRole::Host && !m_PeerHandshaken && p_Now - m_PeerAcceptedAt > c_HandshakeTimeout) {
            DropPeer("A connection attempt did not complete.");
        }
        else if (m_Conn->Overflowed()) {
            if (m_Role == SessionRole::Host)
                DropPeer("Connection to your friend was overloaded.");
            else {
                Fail("Connection to the host was overloaded.");
                m_LostConnection = true;
            }

            return;
        }
        else if (s_Handshaken && m_State == SessionState::Connected && m_Conn->HasReceived() &&
            s_Silence > m_Config.timeout && p_Now >= m_StallGraceUntil && p_Now >= m_PeerBusyUntil &&
            (s_Silence > m_Config.frozenGraceMax || !PeerPcAnswers(p_Now))) {
            if (m_Role == SessionRole::Host)
                DropPeer(m_PeerName + " timed out.");
            else {
                Fail("Lost connection to the host.");
                m_LostConnection = true;
            }

            return;
        }
    }

    if (m_State == SessionState::Connected) {
        LogStats(p_Now);
        UpdateLink(p_Now);
        UpdatePlayerState(p_Now);
        UpdateScene();
        UpdateOutfit();
        UpdateSkeleton(p_Now);
        UpdateAvatar(p_Now);
        UpdateItems();
        UpdateAlerts(p_Now);
        UpdateSharedNpcs(p_Now);
        SendNpcCheck(p_Now);
        UpdatePause();

        // Walking every actor in the level is the most expensive thing the mod does, so it runs at
        // npcScanRate instead of every frame. The client's blend uses the time since the last scan.
        m_NpcScanDt += p_Dt;

        if (p_Now >= m_NextNpcScan - (m_NpcCacheValid ? c_ListAhead : 0.0)) {
            m_NextNpcScan = std::max(m_NextNpcScan + 1.0 / m_Config.npcScanRate, p_Now);

            if (m_CoopMission && m_LocalInScene && m_World.IsInScene())
                ObserveOwnDowns(p_Now, IsSynced());

            if (m_Role == SessionRole::Host)
                UpdateNpcsHost(p_Now);
            else
                UpdateNpcsClient(std::min(m_NpcScanDt, 0.25f));

            m_NpcScanDt = 0.f;
        }
    }
    else if (s_OwnScanDue)
        ObserveOwnDowns(p_Now, false); // connecting, or waiting for the partner to come back

    FlushTo(p_Now);
}

void Session::FlushTo(double p_Now) {
    if (!m_Conn || !m_Socket)
        return;

    m_OutScratch.clear();
    m_Conn->Flush(p_Now, m_OutScratch);

    for (const auto& s_Datagram : m_OutScratch)
        m_Socket->SendTo(m_Conn->Remote(), s_Datagram.data(), s_Datagram.size());

    m_LastSeqSent = m_Conn->NextLocalSeq();
    m_HaveLastSeq = true;
}

void Session::ReceivePackets(double p_Now) {
    uint8_t s_Buffer[2048];
    Endpoint s_From;

    for (int s_Guard = 0; s_Guard < 512 && m_Socket; ++s_Guard) {
        const int s_Size = m_Socket->RecvFrom(s_From, s_Buffer, sizeof(s_Buffer));

        if (s_Size < 0)
            break;

        if (!Connection::IsPacket(s_Buffer, static_cast<size_t>(s_Size)))
            continue;

        // When it came, not when we got to it (LiveSocket.h).
        const double s_Told = m_Socket->LastArrival();
        const double s_At = s_Told >= 0.0 ? std::min(s_Told, p_Now) : p_Now;

        if (m_Role == SessionRole::Host) {
            // A try we turned away ("already two players"), its packets still coming (its Hello
            // resent, or held up on the way): that try is over on their side (they heard no and try
            // again with a new connection), so it is never let in after. Let in a moment after its
            // refusal, it put us on a connection the client had dropped, and our answer reached
            // their next try, which took our packets for its own: nothing we sent counted there
            // again (deaths never applied: a soak session's find).
            bool s_RefusedTry = false;

            if (!m_RefusedHellos.empty()) {
                std::erase_if(m_RefusedHellos, [&](const RefusedHello& p_Refused) { return p_Now - p_Refused.at > 30.0; });
                uint16_t s_Seq = 0;
                s_RefusedTry = Connection::PacketSeq(s_Buffer, static_cast<size_t>(s_Size), s_Seq) &&
                    std::any_of(m_RefusedHellos.begin(), m_RefusedHellos.end(), [&](const RefusedHello& p_Refused) {
                        return p_Refused.from == s_From && std::abs(static_cast<int16_t>(static_cast<uint16_t>(s_Seq - p_Refused.seq))) < 64;
                    });
            }

            // A partner we let go, still on their old connection: silent to them until they say
            // hello again (see MuteStalePeer).
            if (m_StaleUntil > p_Now && s_From == m_StaleFrom && (!m_Conn || m_Conn->Remote() == s_From)) {
                if (!CarriesHello(s_From, s_Buffer, static_cast<size_t>(s_Size), p_Now)) {
                    m_StaleUntil = std::max(m_StaleUntil, p_Now + c_StaleQuiet);
                    SendReconnectKick(s_From, p_Now);
                    continue;
                }

                Log(LogLevel::Info, "net", "the partner we let go says hello again: letting them in");
                m_StaleUntil = -1.0;
                m_Conn.reset();
            }

            // Our partner, from the same address (Steam always is), saying hello again: their game
            // gave up on this connection (it timed out there first, or restarted) and starts a new
            // one. Their new packets went into the old connection here, the Hello was ignored, and
            // they got "No answer from the host" every try while their tries kept the old one alive.
            // Not the Hello this very connection began with, come again (resent, or a packet held up
            // on the way): numbered like this connection's packets, where a new connection's are
            // numbered far off (see NewSeqBase). Taken for a new one, the connection both games were
            // on was dropped here only: the client went on with it, everything we sent was
            // numbered as a new connection's and ignored there, and nothing of ours reached them
            // again (deaths never applied: a soak session's find).
            uint16_t s_HelloSeq = 0;
            const bool s_OurOwnHello = m_Conn && m_Conn->HasReceived() && Connection::PacketSeq(s_Buffer, static_cast<size_t>(s_Size), s_HelloSeq) &&
                std::abs(static_cast<int16_t>(static_cast<uint16_t>(s_HelloSeq - m_Conn->RemoteSeq()))) < static_cast<int>(Connection::kReliableWindow);

            if (m_Conn && m_PeerHandshaken && s_From == m_Conn->Remote() && p_Now - m_PeerAcceptedAt > c_HandshakeTimeout && !s_OurOwnHello && !s_RefusedTry &&
                CarriesHello(s_From, s_Buffer, static_cast<size_t>(s_Size), p_Now)) {
                Log(LogLevel::Info, "net", "the partner started a new connection (their game reconnected): the old one goes");
                DropPeer((m_PeerName.empty() ? std::string("Your friend") : m_PeerName) + " reconnected.");
            }

            if (!m_Conn && s_RefusedTry)
                continue;

            if (!m_Conn)
                StartConnection(s_From, p_Now);
            else if (s_From != m_Conn->Remote()) {
                // Our partner, silent a while, is most likely this newcomer reconnecting from a new
                // address: make room (a partner who said they are loading keeps their place). Or the
                // newcomer says hello with our partner's name: they reconnected (v5). After our own
                // freeze their old connection seemed alive (its queued packets were read just now)
                // and the new one was refused for good ("already has two players"), co-op over.
                MsgHello s_Again;
                // Names alone don't tell (everyone starts as "Agent"): only right after our own freeze
                // (when the old connection's latest packets were ones queued meanwhile) or with the old
                // connection quiet for a second, never with our partner plainly still there.
                const bool s_OldMayBeGone = p_Now < m_StallGraceUntil || p_Now - m_Conn->LastReceiveTime() > 1.0;
                const bool s_SamePlayer = m_PeerHandshaken && s_OldMayBeGone && ReadHello(s_From, s_Buffer, static_cast<size_t>(s_Size), p_Now, s_Again) &&
                    !m_PeerName.empty() && s_Again.playerName == m_PeerName;

                // A half-open one (no hello yet: stray packets of a connection we let go) holds no
                // partner: a newcomer's hello takes its place.
                const bool s_HalfOpen = !m_PeerHandshaken && CarriesHello(s_From, s_Buffer, static_cast<size_t>(s_Size), p_Now);

                if (!s_RefusedTry && (s_SamePlayer || s_HalfOpen || (p_Now - m_Conn->LastReceiveTime() > c_ReplaceSilence && p_Now >= m_PeerBusyUntil))) {
                    if (s_SamePlayer)
                        Log(LogLevel::Info, "net", "%s says hello again from %s: they reconnected, the old connection goes", m_PeerName.c_str(),
                            s_From.ToString().c_str());

                    DropPeer((m_PeerName.empty() ? std::string("Your friend") : m_PeerName) + " lost connection.");
                    StartConnection(s_From, p_Now);
                }
                else {
                    RejectStranger(s_From, c_FullReason);

                    // That try is turned away for good: they hear "already two players" and give
                    // it up, so its next packets aren't let in either (see above), even once our
                    // partner's old connection has gone quiet (a try let in a moment after its
                    // refusal was one the client had dropped).
                    if (uint16_t s_Seq = 0; Connection::PacketSeq(s_Buffer, static_cast<size_t>(s_Size), s_Seq)) {
                        const auto s_Same = std::find_if(m_RefusedHellos.begin(), m_RefusedHellos.end(), [&](const RefusedHello& p_Refused) {
                            return p_Refused.from == s_From && std::abs(static_cast<int16_t>(static_cast<uint16_t>(s_Seq - p_Refused.seq))) < 64;
                        });

                        if (s_Same != m_RefusedHellos.end())
                            *s_Same = { s_From, s_Seq, p_Now };
                        else if (m_RefusedHellos.size() < 32)
                            m_RefusedHellos.push_back({ s_From, s_Seq, p_Now });
                    }

                    continue;
                }
            }
        }
        else if (!m_Conn || s_From != m_Conn->Remote()) {
            continue;
        }

        if (!m_Conn->Receive(s_Buffer, static_cast<size_t>(s_Size), s_At))
            continue;

        Message s_Msg;

        while (m_Conn && m_Conn->PopMessage(s_Msg))
            HandleMessage(s_Msg, p_Now, s_At);
    }
}

void Session::MuteStalePeer(double p_Now) {
    if (!m_Conn)
        return;

    m_StaleFrom = m_Conn->Remote();
    m_StaleUntil = p_Now + c_StaleQuiet;
    SendReconnectKick(m_StaleFrom, p_Now);
    Log(LogLevel::Info, "net", "%s talks on the connection we let go instead of saying hello: silent to them until they reconnect",
        m_StaleFrom.ToString().c_str());

    if (!m_StaleTold) {
        m_StaleTold = true;
        m_World.Notify("Your friend's game is back, but on the old connection: it reconnects by itself in a few seconds.");
    }

    m_Conn.reset();
    m_PeerHandshaken = false;
    m_State = SessionState::Listening;
}

// A partner on a connection we let go: told to reconnect now (v4; before, they waited out their
// 10 s timeout, with us silent). Their old connection only reads packets numbered after the last
// it saw, which we don't know: so the message goes 4 times, numbered a quarter of the range apart,
// and one of those is always "next" to it. Unreliable (their old connection's reliable count is
// lost with ours). At most once a second.
// Where a new connection's packet numbers start (v6). From 0 every time, two connections from one
// address (a quick second join, a reconnect over Steam) used the same numbers: a packet of the one
// given up on was taken for the new one's (as a duplicate, and acked), and its "ready" never came.
// Different for every connection, and alike for the same moment and player (the tests repeat).
uint16_t Session::NewSeqBase(double p_Now) {
    uint64_t s_Mix = 0x9E3779B97F4A7C15ull ^ static_cast<uint64_t>(p_Now * 1000003.0) ^ (++m_ConnCount * 0xBF58476D1CE4E5B9ull);

    for (const char c : m_Config.playerName)
        s_Mix = (s_Mix ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;

    s_Mix ^= s_Mix >> 31;
    s_Mix *= 0x94D049BB133111EBull;
    s_Mix ^= s_Mix >> 29;
    uint16_t s_Base = static_cast<uint16_t>(s_Mix);

    // Far from where the connection it replaces had got to, so the partner never takes the new
    // one's first packets for the old one's (see the Hello check in ReceivePackets). Where the
    // last one got to is kept past its end: a client that rejoins has dropped its connection
    // before it picks the new one's numbers, and a pick 985 below the old one's let an old packet
    // still on the way move the host's new connection ahead of every packet the new one sent,
    // all of which then read as old duplicates (the client's "ready" never counted: a soak
    // session's find).
    const bool s_Known = m_Conn || m_HaveLastSeq;
    const uint16_t s_Old = m_Conn ? m_Conn->NextLocalSeq() : m_LastSeqSent;

    if (s_Known && std::abs(static_cast<int16_t>(static_cast<uint16_t>(s_Base - s_Old))) < 4096)
        s_Base = static_cast<uint16_t>(s_Base + 16384);

    return s_Base;
}

void Session::SendReconnectKick(const Endpoint& p_To, double p_Now) {
    if (!m_Socket || p_Now - m_LastKickAt < 1.0)
        return;

    m_LastKickAt = p_Now;

    // Numbered as our next packets on the connection we let go would have been (a few apart, as
    // the earlier tries may have been lost), and, for any other, a quarter of the range apart.
    std::vector<uint16_t> s_Bases;

    if (p_To == m_DroppedFrom) {
        s_Bases.push_back(static_cast<uint16_t>(m_DroppedSeq + 1 + m_KicksSent * 4));
        s_Bases.push_back(static_cast<uint16_t>(m_DroppedSeq + 3 + m_KicksSent * 4));
        ++m_KicksSent;
    }

    for (uint32_t s_Base = 0; s_Base < 65536; s_Base += 16384)
        s_Bases.push_back(static_cast<uint16_t>(s_Base));

    for (const uint16_t s_Base : s_Bases) {
        Connection s_Kick(p_To, s_Base);
        s_Kick.SendUnreliable(MsgType::Disconnect, Encode(MsgReject { c_ReconnectReason }));
        std::vector<std::vector<uint8_t>> s_Out;
        s_Kick.Flush(p_Now, s_Out);

        for (const auto& s_Datagram : s_Out)
            m_Socket->SendTo(p_To, s_Datagram.data(), s_Datagram.size());
    }
}

bool Session::CarriesHello(const Endpoint& p_From, const uint8_t* p_Data, size_t p_Size, double p_Now) {
    MsgHello s_Hello;
    return ReadHello(p_From, p_Data, p_Size, p_Now, s_Hello);
}

bool Session::ReadHello(const Endpoint& p_From, const uint8_t* p_Data, size_t p_Size, double p_Now, MsgHello& p_Out) {
    Connection s_Probe(p_From);

    if (!s_Probe.Receive(p_Data, p_Size, p_Now))
        return false;

    Message s_Msg;

    while (s_Probe.PopMessage(s_Msg))
        if (s_Msg.type == MsgType::Hello && Decode(s_Msg.payload, p_Out))
            return true;

    return false;
}

void Session::RejectStranger(const Endpoint& p_From, const std::string& p_Reason) {
    Connection s_Temp(p_From);
    s_Temp.SendReliable(MsgType::Reject, Encode(MsgReject { p_Reason }));

    std::vector<std::vector<uint8_t>> s_Out;
    s_Temp.Flush(0.0, s_Out);

    for (const auto& s_Datagram : s_Out)
        m_Socket->SendTo(p_From, s_Datagram.data(), s_Datagram.size());
}

void Session::HandleMessage(const Message& p_Msg, double p_Now, double p_At) {
    // Until the handshake is done, only handshake messages count. A connection's first messages
    // are its Hello (reliable, so delivered first): anything else is a partner we let go who
    // carries on on the old connection (see MuteStalePeer).
    if (m_Role == SessionRole::Host && !m_PeerHandshaken && p_Msg.type != MsgType::Hello) {
        if (m_Conn && !m_Conn->HasDeliveredReliable())
            MuteStalePeer(p_Now);

        return;
    }

    if (m_Role == SessionRole::Client && m_State == SessionState::Connecting && p_Msg.type != MsgType::Welcome &&
        p_Msg.type != MsgType::Reject)
        return;

    // Overtaken on the way: only streams that carry their own time (each value is placed on the
    // sender's timeline, older ones than held are dropped there) take it. A player's state or the
    // alerts would go back to what they were.
    if (p_Msg.late && p_Msg.type != MsgType::NpcSnapshot && p_Msg.type != MsgType::NpcPose && p_Msg.type != MsgType::Pose && p_Msg.type != MsgType::PoseDelta &&
        p_Msg.type != MsgType::AvatarState && p_Msg.type != MsgType::VictimPose && p_Msg.type != MsgType::NpcCheck)
        return;

    switch (p_Msg.type) {
        case MsgType::Hello: {
            MsgHello s_Hello;

            if (m_Role == SessionRole::Host && Decode(p_Msg.payload, s_Hello))
                HandleHello(s_Hello, p_Now);

            break;
        }

        case MsgType::Welcome: {
            MsgWelcome s_Welcome;

            if (m_Role != SessionRole::Client || m_State != SessionState::Connecting || !Decode(p_Msg.payload, s_Welcome))
                break;

            m_State = SessionState::Connected;
            m_PeerName = s_Welcome.hostName;
            m_PeerGameVersion = s_Welcome.gameVersion;
            m_PeerModVersion = s_Welcome.modVersion;
            m_ConnectedAt = p_Now;
            m_NextStatsLog = p_Now + 10.0;
            m_LogCount = {};
            Log(LogLevel::Info, "net", "connected to host '%s' in %.1f s: mod %s, game %s (ours %s)", m_PeerName.c_str(),
                p_Now - m_ConnectStart, s_Welcome.modVersion.c_str(), s_Welcome.gameVersion.c_str(), m_Config.gameVersion.c_str());
            m_Message = "Connected to " + m_PeerName + ".";
            m_World.Notify("Connected to " + m_PeerName + ".");

            if (VersionsDiffer(s_Welcome.gameVersion, m_Config.gameVersion)) {
                m_World.Notify("Game versions differ (host " + s_Welcome.gameVersion + ", you " + m_Config.gameVersion +
                    "). Some NPCs may not sync.");
            }

            break;
        }

        case MsgType::Reject: {
            MsgReject s_Reject;

            if (m_Role == SessionRole::Client && Decode(p_Msg.payload, s_Reject)) {
                Fail("The host refused the connection: " + s_Reject.reason);

                // Refused as a third player while the host still held our old connection (a race on
                // reconnecting): worth another try, the host lets that one go soon (v5).
                if (s_Reject.reason == c_FullReason)
                    m_LostConnection = true;
            }

            break;
        }

        case MsgType::Disconnect: {
            MsgReject s_Bye;
            Decode(p_Msg.payload, s_Bye);

            if (m_Role == SessionRole::Host)
                DropPeer(m_PeerName + " left (" + s_Bye.reason + ").");
            else if (s_Bye.reason == c_ReconnectReason) {
                // The host let our connection go while we were away (a freeze, a long load): a new
                // one at once (the plugin's auto-reconnect). Not on a connection a few seconds old: a
                // late copy of that message must not end the new connection it was meant to bring.
                if (m_State == SessionState::Connected && p_Now - m_ConnectedAt > 3.0) {
                    Fail("Your game was away for a moment: reconnecting.");
                    m_LostConnection = true;
                }
            }
            else
                Fail("The host ended the session (" + s_Bye.reason + ").");

            break;
        }

        case MsgType::SceneInfo: {
            MsgSceneInfo s_Info;

            if (!Decode(p_Msg.payload, s_Info))
                break;

            if (m_Role == SessionRole::Host) {
                // The client is somewhere other than our mission.
                const bool s_Changed = !s_Info.scene.SameAs(m_PeerScene);
                m_PeerScene = s_Info.scene;

                if (s_Changed && !m_PeerScene.Empty() && m_LocalInScene) {
                    const SceneDesc s_Mine = m_World.CurrentScene();

                    if (!m_PeerScene.SameLocationAs(s_Mine)) {
                        m_World.Notify(m_PeerName + " is in " + LocationDisplayName(m_PeerScene.Location()) + " and you are in " +
                            LocationDisplayName(s_Mine.Location()) + ". Pick a location you both own.");
                    }
                    else if (m_PeerScene.DiffersInDifficulty(s_Mine)) {
                        m_World.Notify(m_PeerName + " started this mission on a different difficulty. They have to start it again on yours.");
                    }
                }

                break;
            }

            if (m_Role != SessionRole::Client)
                break;

            if (s_Info.epoch != m_Epoch || !s_Info.scene.SameAs(m_HostScene)) {
                ResetSceneState();
                m_Epoch = s_Info.epoch;
                m_HostScene = s_Info.scene;

                if (m_LocalReadyEpoch != 0) {
                    SendSceneReady(0);
                    m_LocalReadyEpoch = 0;
                }

                if (m_HostScene.Empty()) {
                    m_World.Notify(m_PeerName + " is in the menus.");
                }
                else {
                    const std::string s_Where = LocationDisplayName(m_HostScene.Location());
                    m_World.Notify(m_PeerName + " started a mission in " + s_Where + ". Start any mission in " +
                        s_Where + " to join them.");
                }
            }

            break;
        }

        case MsgType::SceneReady: {
            MsgSceneReady s_Ready;

            // The host back after its own hitch: ours told again (as the host does for us below).
            if (m_Role == SessionRole::Client && Decode(p_Msg.payload, s_Ready) && s_Ready.again && s_Ready.epoch == m_Epoch && IsSynced()) {
                m_RetellDue = true;
                ScheduleBodyResend(p_Now);
                break;
            }

            if (m_Role == SessionRole::Host && Decode(p_Msg.payload, s_Ready)) {
                // Not while ours is reloading too (a restart takes both out of the mission a moment).
                if (s_Ready.epoch == 0 && m_PeerReadyEpoch != 0 && m_PeerReadyEpoch == m_Epoch && m_LocalInScene && m_World.IsInScene())
                    m_World.Notify(m_PeerName + " left the mission.");

                // Back in the mission after a moment out of it (a loading hitch), maybe so short we
                // never saw it out of sync: what we told meanwhile (deaths, where bodies lie) was
                // dropped there on arrival. Told again (a body scenario's find).
                if (s_Ready.again && s_Ready.epoch != 0 && s_Ready.epoch == m_Epoch) {
                    m_RetellDue = true;
                    ScheduleBodyResend(p_Now);
                    break;
                }

                m_PeerReadyEpoch = s_Ready.epoch;

                if (s_Ready.epoch != 0)
                    m_PeerScene = {};
            }

            break;
        }

        case MsgType::AvatarState: {
            MsgAvatarState s_State;

            if (Decode(p_Msg.payload, s_State) && IsSynced() && s_State.epoch == m_Epoch) {
                m_RemoteAvatar.Push(p_At, s_State.stamp, s_State.xf);

                if (!p_Msg.late) {
                    m_RemoteAvatarLast = s_State.xf;
                    m_HaveRemoteAvatar = true;
                }
            }

            break;
        }

        case MsgType::Pose: {
            MsgPose s_Pose;

            if (Decode(p_Msg.payload, s_Pose) && IsSynced() && s_Pose.epoch == m_Epoch) {
                m_RemotePose.Push(p_At, s_Pose.stamp, s_Pose.pose);
                ++m_PosesReceived;
            }

            break;
        }

        case MsgType::PoseDelta: {
            MsgPoseDelta s_Pose;

            if (!Decode(p_Msg.payload, s_Pose))
                break;

            // Kept whatever the missions are doing: the next ones stand on it (its packet is acked).
            // (Numbers in a list as long as two hundred are far apart here, so eight bits tell them.)
            const auto& s_Base = m_TheirPoses[s_Pose.base % c_KnownPoses];

            if (!s_Pose.full && (!s_Base.count || static_cast<uint8_t>(s_Base.count) != s_Pose.base || !s_Pose.Lay(s_Base.pose))) {
                ++m_LogCount.posesWaiting;
                break;
            }

            auto& s_Known = m_TheirPoses[s_Pose.number % c_KnownPoses];
            s_Known.count = 256u + s_Pose.number;
            s_Known.pose = s_Pose.pose;

            if (IsSynced() && s_Pose.epoch == m_Epoch) {
                m_RemotePose.Push(p_At, s_Pose.stamp, s_Pose.pose);
                ++m_PosesReceived;
            }

            break;
        }

        case MsgType::VictimPose: {
            MsgVictimPose s_Victim;

            if (Decode(p_Msg.payload, s_Victim) && IsSynced() && s_Victim.body.epoch == m_Epoch && (!p_Msg.late || s_Victim.id == m_VictimId)) {
                // A different NPC: start its playback afresh rather than blending between two.
                if (s_Victim.id != m_VictimId) {
                    ResetVictim();
                    m_VictimId = s_Victim.id;
                }

                m_VictimXf.Push(p_At, s_Victim.body.stamp, s_Victim.xf);
                m_VictimPose.Push(p_At, s_Victim.body.stamp, s_Victim.body.pose);

                if (!p_Msg.late)
                    m_VictimFlags = s_Victim.flags;
                m_VictimLastReceive = p_Now;

                // The client's 47 on a standing NPC: the client's game runs it (unless our 47 is
                // on it too: then ours does, see UpdateSharedNpcs).
                if (m_Role == SessionRole::Host && (s_Victim.flags & NpcFlag_Alive) && !(s_Victim.flags & NpcFlag_Pacified))
                    m_ClientChasedUntil[s_Victim.id] = p_Now + 1.5;
            }

            break;
        }

        case MsgType::Skeleton: {
            MsgSkeleton s_Skeleton;

            if (Decode(p_Msg.payload, s_Skeleton))
                m_World.SetRemoteSkeleton(s_Skeleton.parents);

            break;
        }

        case MsgType::Outfit: {
            MsgOutfit s_Outfit;

            if (!Decode(p_Msg.payload, s_Outfit))
                break;

            m_RemoteOutfit = s_Outfit.outfit;
            m_HasRemoteOutfit = true;

            if (IsSynced())
                m_World.SetRemoteOutfit(m_RemoteOutfit);

            break;
        }

        case MsgType::NpcSnapshot: {
            MsgNpcSnapshot s_Snapshot;

            if (!Decode(p_Msg.payload, s_Snapshot) || s_Snapshot.epoch != m_Epoch || !IsSynced())
                break;

            ++m_LogCount.snapshotsIn;
            m_LogCount.npcsIn += static_cast<uint32_t>(s_Snapshot.npcs.size());

            for (const auto& s_Npc : s_Snapshot.npcs) {
                // (A late one's state is older than what we have: only its position is placed.)
                if (m_Role == SessionRole::Client && !p_Msg.late)
                    m_HostNpcs[s_Npc.id] = s_Npc;

                // Only NPCs the sender runs are in it; one we took over since is ours to move.
                if (OwnerOf(s_Npc.id) != MyOwner()) {
                    auto& s_Puppet = PuppetOf(s_Npc.id);
                    s_Puppet.xf.Push(p_At, s_Snapshot.stamp, s_Npc.xf);

                    // Its first position (just handed over, or back after a gap): a puppet from this
                    // frame on. It waited for the next owner check, up to half a second with both
                    // games running it (0.15.0 sync fix 15).
                    if (p_Now - s_Puppet.lastData >= m_Config.puppetDataTimeout)
                        m_ReconcileDue = true;

                    s_Puppet.lastData = p_Now;
                }
            }

            break;
        }

        case MsgType::NpcCheck: {
            MsgNpcCheck s_Check;

            if (Decode(p_Msg.payload, s_Check) && s_Check.epoch == m_Epoch && IsSynced())
                OnNpcCheck(s_Check, p_Now);

            break;
        }

        case MsgType::Restart: {
            MsgRestart s_Restart;

            // Only into the same mission: the partner restarting something else changes nothing here.
            if (Decode(p_Msg.payload, s_Restart) && m_World.IsInScene() && m_World.CurrentScene().scene == s_Restart.scene) {
                m_World.Notify(m_PeerName + " restarted the mission.");
                m_World.RestartMission();
            }

            break;
        }

        case MsgType::Busy: {
            MsgBusy s_Busy;

            if (Decode(p_Msg.payload, s_Busy)) {
                m_PeerBusyUntil = s_Busy.seconds == 0 ? 0.0 : p_Now + std::min<double>(s_Busy.seconds, m_Config.busyGraceMax);
                m_PeerBusyStage = s_Busy.seconds == 0 ? static_cast<uint8_t>(LoadStage_None) : s_Busy.stage;
                m_PeerBusyScene = s_Busy.seconds == 0 ? std::string() : s_Busy.scene;
            }

            break;
        }

        case MsgType::Chat: {
            MsgChat s_Chat;

            // At most 8 at once, then one a second.
            if (Decode(p_Msg.payload, s_Chat) && !s_Chat.text.empty() && Admit(m_ChatGate, p_Now, 1.0, 8.0))
                m_World.OnPeerChat(s_Chat.text, s_Chat.quick != 0);

            break;
        }

        case MsgType::Mark: {
            MsgMark s_Mark;

            if (Decode(p_Msg.payload, s_Mark) && s_Mark.epoch == m_Epoch && IsSynced() &&
                (s_Mark.kind == MarkKind_Remove || Admit(m_MarkGate, p_Now, 1.5, 5.0)))
                m_World.OnPeerMark(s_Mark.id, s_Mark.pos, s_Mark.kind);

            break;
        }

        case MsgType::NpcKnockedOut: {
            MsgNpcDied s_Down;

            if (!Decode(p_Msg.payload, s_Down) || s_Down.epoch != m_Epoch || !IsSynced() || !m_KnownDown.insert(s_Down.id).second)
                break;

            // A body isn't a puppet: it lies where it fell here (a drag comes as the partner's victim).
            if (m_Puppeted.erase(s_Down.id)) {
                m_World.ClearNpcPose(s_Down.id);
                m_World.SetNpcPuppet(s_Down.id, false);
                m_Puppets.erase(s_Down.id);
            }

            m_World.KnockOutNpc(s_Down.id);
            m_KoApplied[s_Down.id] = { p_Now, 1 }; // tried again while it stays standing (RetryPartnerKnockOut)
            break;
        }

        case MsgType::PlayerState: {
            MsgPlayerState s_State;

            if (Decode(p_Msg.payload, s_State)) {
                m_PeerState = s_State;
                m_PeerStateAt = p_Now;
            }

            break;
        }

        case MsgType::Pause: {
            MsgPause s_Pause;

            if (Decode(p_Msg.payload, s_Pause) && IsSynced() && (s_Pause.paused != 0) != m_PartnerPaused) {
                m_PartnerPaused = s_Pause.paused != 0;
                m_World.SetPartnerPaused(m_PartnerPaused);
                m_World.Notify(m_PartnerPaused ? m_PeerName + " paused the game." : m_PeerName + " is back.");
            }

            break;
        }

        case MsgType::NpcOwners: {
            MsgNpcOwners s_Owners;

            if (m_Role == SessionRole::Client && Decode(p_Msg.payload, s_Owners) && s_Owners.epoch == m_Epoch && IsSynced()) {
                // Changes, or the host's whole list (see ownerRefreshInterval): only what differs
                // from ours is a change here.
                std::erase_if(s_Owners.owners, [&](const NpcOwnership& p_Own) { return OwnerOf(p_Own.id) == p_Own.owner; });

                if (!s_Owners.owners.empty())
                    Log(LogLevel::Info, "npc", "%zu NPCs change hands (as the host has them)", s_Owners.owners.size());

                SetOwners(s_Owners.owners);
            }

            break;
        }

        case MsgType::NpcPose: {
            MsgNpcPose s_Pose;

            if (!Decode(p_Msg.payload, s_Pose) || s_Pose.epoch != m_Epoch || !IsSynced() || OwnerOf(s_Pose.id) == MyOwner())
                break;

            auto& s_Puppet = PuppetOf(s_Pose.id);

            // Older than one already laid down (packets overtake each other): its changes are stale.
            if (s_Puppet.hasPoseStamp && static_cast<int32_t>(s_Pose.stamp - s_Puppet.poseStamp) <= 0)
                break;

            // Changes to a pose we haven't got (its full one lost, or the NPC new to us): wait for
            // the next full one.
            if (!s_Pose.ApplyTo(s_Puppet.poseNow)) {
                ++m_LogCount.posesWaiting;
                break;
            }

            s_Puppet.poseStamp = s_Pose.stamp;
            s_Puppet.hasPoseStamp = true;
            s_Puppet.pose.Push(p_At, s_Pose.stamp, s_Puppet.poseNow);
            s_Puppet.lastPose = p_Now;
            ++m_LogCount.posesIn;
            break;
        }

        case MsgType::NpcDied: {
            MsgNpcDied s_Died;

            if (m_Role == SessionRole::Client && Decode(p_Msg.payload, s_Died) && s_Died.epoch == m_Epoch) {
                m_HostDead.insert(s_Died.id);
                Log(LogLevel::Debug, "npc", "host says %016llx is dead", static_cast<unsigned long long>(s_Died.id));
            }

            break;
        }

        case MsgType::NpcKillRequest: {
            MsgNpcDied s_Request;

            if (m_Role != SessionRole::Host || !Decode(p_Msg.payload, s_Request) || s_Request.epoch != m_Epoch ||
                !IsSynced())
                break;

            // Only kill NPCs we know are alive; the death is then announced back by UpdateNpcsHost.
            // Tried again there while it stays alive (see ApplyPartnerKill).
            // (Not seen yet since the sync started: looked up now. A rejoining client tells its
            // kills again first thing, see RetellOwnDowns.)
            bool s_AliveHere = false;

            bool s_Known = true;

            if (const auto s_It = m_HostNpcAlive.find(s_Request.id); s_It != m_HostNpcAlive.end())
                s_AliveHere = s_It->second;
            else {
                s_Known = false;

                for (const auto& s_Npc : Npcs())
                    if (s_Npc.id == s_Request.id) {
                        s_Known = true;
                        s_AliveHere = s_Npc.Alive();
                    }
            }

            // Not in the mission here yet (NPCs come in at their own moment in each game): killed as
            // soon as it does. Dropped before, it then walked into the host's mission alive and well,
            // and a target would have left a mission only the client could finish (found by the map
            // simulation: 3 of 4196 sessions, 0.15.0 sync fix 14).
            if (!s_Known) {
                m_KillsAwaited.insert(s_Request.id);
                Log(LogLevel::Info, "npc", "client killed %s, which isn't in the mission here yet: killed here once it comes in", Who(s_Request.id).c_str());
                break;
            }

            if (s_AliveHere) {
                Log(LogLevel::Debug, "npc", "client killed %016llx: killed here too", static_cast<unsigned long long>(s_Request.id));
                ApplyPartnerKill(s_Request.id, true, p_Now);
            }
            else
                Log(LogLevel::Debug, "npc", "client asked to kill %016llx, which isn't alive here", static_cast<unsigned long long>(s_Request.id));

            break;
        }

        case MsgType::Alerts: {
            MsgAlerts s_Alerts;

            if (Decode(p_Msg.payload, s_Alerts) && s_Alerts.epoch == m_Epoch && IsSynced()) {
                m_LastPeerAlerts = s_Alerts.alerts;
                ApplyAlerts();

                if (m_Role == SessionRole::Host)
                    for (const auto& s_Alert : s_Alerts.alerts)
                        if (s_Alert.tension >= c_ChasingTension)
                            m_ClientChasedUntil[s_Alert.id] = p_Now + 2.0;
            }

            break;
        }

        case MsgType::Item: {
            MsgItem s_Item;

            if (Decode(p_Msg.payload, s_Item) && s_Item.epoch == m_Epoch && IsSynced())
                m_World.ApplyPeerItem(s_Item.change);

            break;
        }

        case MsgType::NpcClaim: {
            MsgNpcClaim s_Claim;

            // The client's game has a reason to run this one (its 47 hit it, or it is looking into
            // something only that game knows of): the client's game runs it that long (as for a
            // takedown), unless our own 47 is on it too.
            // By sight only (see sightRange): kept apart, as the host's own sight may win.
            if (m_Role == SessionRole::Host && Decode(p_Msg.payload, s_Claim) && s_Claim.epoch == m_Epoch && IsSynced()) {
                // On an errand in both games: the one it began here goes on.
                if (s_Claim.errand && OnErrand(s_Claim.id, p_Now)) {
                    Log(LogLevel::Debug, "npc", "%s is on an errand in the client's game too: ours goes on", Who(s_Claim.id).c_str());
                    break;
                }

                if (!s_Claim.bySight)
                    m_ClientClaimAt[s_Claim.id] = p_Now;

                if (s_Claim.errand)
                    m_ClientErrandUntil[s_Claim.id] = p_Now + std::clamp(s_Claim.tenths / 10.0, 0.5, 120.0);
                else if (!s_Claim.bySight)
                    m_ClientErrandUntil.erase(s_Claim.id);

                if (s_Claim.bySight) {
                    m_ClientSightKeep[s_Claim.id] = m_LastTick + s_Claim.tenths / 10.0 + m_Config.sightStick;
                    m_ClientSeenHow[s_Claim.id] = s_Claim.sight;
                }

                double& s_Until = (s_Claim.bySight ? m_ClientSeenUntil : m_ClientChasedUntil)[s_Claim.id];
                const bool s_New = s_Until <= p_Now;
                s_Until = std::max(s_Until, p_Now + std::clamp(s_Claim.tenths / 10.0, 0.5, 120.0));
                m_NextOwnerCheck = std::min(m_NextOwnerCheck, p_Now);

                if (!s_Claim.bySight || s_New)
                    Log(LogLevel::Debug, "npc", "%s claimed by the client's game for %.1f s%s", Who(s_Claim.id).c_str(),
                        s_Claim.tenths / 10.0, !s_Claim.bySight ? "" : s_Claim.sight >= Sight_Full ? " (it has noticed the client's 47)" : s_Claim.sight == Sight_Notices ? " (it is noticing the client's 47)" : " (it can see the client's 47)");
            }

            break;
        }

        case MsgType::MissionEvent: {
            MsgMissionEvent s_Event;

            // A big explosion is a burst of kills. 240 at once, then 40 a second (it was 60 and 15, and
            // switches, dropped items and taken clothes come this way too: one over the limit was gone
            // for good, 0.15.0 sync fix 15). A thing thrown is 30 a second on its own (Flights.h, sync fix 23).
            if (Decode(p_Msg.payload, s_Event) && Admit(m_EventGate, p_Now, 120.0, 400.0))
                m_World.OnPeerMissionEvent(s_Event.name, s_Event.json);

            break;
        }

        default:
            break;
    }
}

void Session::HandleHello(const MsgHello& p_Hello, double p_Now) {
    if (m_PeerHandshaken)
        return;

    std::string s_Reason;

    if (p_Hello.protocol != kProtocolVersion) {
        // The player's words first (versions as they see them), the protocol numbers after.
        s_Reason = "Different HITMAN Co-op versions: the host has " + m_Config.modVersion + ", you have " +
            (p_Hello.modVersion.empty() ? std::string("an older one") : p_Hello.modVersion) +
            ". Both players need the same version: get it from the HITMAN Co-op Discord or GitHub page and run its setup (mod protocol " +
            std::to_string(kProtocolVersion) + " vs " + std::to_string(p_Hello.protocol) + ").";
    }
    else if (!m_Config.allowGameVersionMismatch && p_Hello.gameVersion != m_Config.gameVersion) {
        s_Reason = "Game version mismatch (host " + m_Config.gameVersion + ", you " + p_Hello.gameVersion + ").";
    }

    if (!s_Reason.empty()) {
        Log(LogLevel::Warn, "net", "refused '%s' (mod %s, protocol %u, game %s): %s", p_Hello.playerName.c_str(),
            p_Hello.modVersion.c_str(), p_Hello.protocol, p_Hello.gameVersion.c_str(), s_Reason.c_str());
        m_Conn->SendReliable(MsgType::Reject, Encode(MsgReject { s_Reason }));
        FlushTo(p_Now);
        DropPeer("Refused " + p_Hello.playerName + ": " + s_Reason);
        return;
    }

    MsgWelcome s_Welcome;
    s_Welcome.hostName = m_Config.playerName;
    s_Welcome.gameVersion = m_Config.gameVersion;
    s_Welcome.modVersion = m_Config.modVersion;
    m_Conn->SendReliable(MsgType::Welcome, Encode(s_Welcome));

    m_PeerHandshaken = true;
    m_StaleTold = false;
    m_PeerName = p_Hello.playerName.empty() ? "Your friend" : p_Hello.playerName;
    m_PeerGameVersion = p_Hello.gameVersion;
    m_PeerModVersion = p_Hello.modVersion;
    m_PeerReadyEpoch = 0;
    m_State = SessionState::Connected;
    m_Message = m_PeerName + " joined.";
    m_ConnectedAt = p_Now;
    m_NextStatsLog = p_Now + 10.0;
    m_LogCount = {};
    Log(LogLevel::Info, "net", "'%s' joined from %s: mod %s, game %s (ours %s)", m_PeerName.c_str(),
        m_Conn->Remote().ToString().c_str(), p_Hello.modVersion.c_str(), p_Hello.gameVersion.c_str(), m_Config.gameVersion.c_str());
    m_World.Notify(m_PeerName + " joined.");

    if (VersionsDiffer(p_Hello.gameVersion, m_Config.gameVersion)) {
        m_World.Notify("Game versions differ (you " + m_Config.gameVersion + ", " + m_PeerName + " " +
            p_Hello.gameVersion + "). Some NPCs may not sync.");
    }

    SendSceneInfo();
}

void Session::SendSceneInfo() {
    if (m_Role != SessionRole::Host || m_State != SessionState::Connected || !m_Conn || !m_PeerHandshaken)
        return;

    MsgSceneInfo s_Info;
    s_Info.epoch = m_Epoch;

    if (m_LocalInScene)
        s_Info.scene = m_World.CurrentScene();

    m_Conn->SendReliable(MsgType::SceneInfo, Encode(s_Info));
}

// Client to host: "I'm in this mission, not yours", so the host can see why nobody is syncing.
void Session::SendClientScene() {
    if (m_Role != SessionRole::Client || m_State != SessionState::Connected || !m_Conn)
        return;

    MsgSceneInfo s_Info;
    s_Info.epoch = 0;

    if (m_LocalInScene && m_World.IsInScene())
        s_Info.scene = m_World.CurrentScene();

    m_Conn->SendReliable(MsgType::SceneInfo, Encode(s_Info));
}

void Session::SendSceneReady(uint32_t p_Epoch) {
    if (m_Conn && m_State == SessionState::Connected)
        m_Conn->SendReliable(MsgType::SceneReady, Encode(MsgSceneReady { p_Epoch }));
}

void Session::UpdateScene() {
    if (m_Role == SessionRole::Client && m_LocalInScene && m_World.IsInScene() && !m_HostScene.Empty()) {
        if (m_World.CurrentScene().SameAs(m_HostScene)) {
            if (m_LocalReadyEpoch != m_Epoch) {
                m_LocalReadyEpoch = m_Epoch;
                SendSceneReady(m_Epoch);
            }
        }
        else if (!m_ToldAboutMismatch) {
            m_ToldAboutMismatch = true;
            const SceneDesc s_Mine = m_World.CurrentScene();
            const std::string s_There = LocationDisplayName(m_HostScene.Location());

            if (s_Mine.DiffersInDifficulty(m_HostScene)) {
                m_World.Notify("You and " + m_PeerName + " picked different difficulties. Go back to the menu and start the mission "
                    "again on the same difficulty as them.");
            }
            else if (s_Mine.SameLocationAs(m_HostScene)) {
                m_World.Notify("You are in a different mission from " + m_PeerName + ". Go back to the menu and start any mission in " +
                    s_There + " to follow them.");
            }
            else {
                m_World.Notify("You are in " + LocationDisplayName(s_Mine.Location()) + " and " + m_PeerName + " is in " + s_There +
                    ". You can only play together at a location you both own.");
            }

            SendClientScene();
        }
    }

    const bool s_Synced = IsSynced();

    if (s_Synced != m_WasSynced) {
        m_WasSynced = s_Synced;
        OnSyncChanged(s_Synced);
    }
}

void Session::ScheduleBodyResend(double p_Now) {
    // The client's first, the host's a moment after (with the client's already applied): told at
    // once by both, a body one of them had moved meanwhile crossed on the way, each game took the
    // other's old place for it, and it lay apart for good (a body scenario's find).
    const double s_After = m_Role == SessionRole::Host ? m_Config.bodyResendHostAfter : 0.0;
    m_BodyResendAt = p_Now + m_Config.bodyResendFirst + s_After;
    m_BodyResendAgainAt = p_Now + m_Config.bodyResendSecond + s_After;
}

void Session::OnSyncChanged(bool p_Synced) {
    // Back together in the same mission after a moment out of it (our own loading hitch): what the
    // partner told meanwhile was dropped here, so they are asked to tell it again (either way: the
    // host's word reaches the client the same way, see MsgSceneReady::again).
    if (p_Synced && m_SyncedInEpoch == m_Epoch && m_Conn) {
        MsgSceneReady s_Again { m_Epoch };
        s_Again.again = true;
        m_Conn->SendReliable(MsgType::SceneReady, Encode(s_Again));
    }

    if (p_Synced)
        m_SyncedInEpoch = m_Epoch;

    if (p_Synced) {
        m_HasLocalOutfitSent = false;
        m_HasLocalSkeletonSent = false;
        m_NextAvatarSend = 0.0;
        m_NextNpcSend = 0.0;

        if (m_HasRemoteOutfit)
            m_World.SetRemoteOutfit(m_RemoteOutfit);

        // What this game told during this mission goes again (see RetellOwnDowns).
        m_RetellDue = true;
        m_CoopMission = true;

        // The partner's mission may have just started over (they joined late, or again after a
        // crash): our bodies lie where they lie, theirs where those NPCs stood. Told again once
        // their game has had time to apply our deaths and knock-outs.
        // The client tells again those of its own doing: told just before its link dropped, they
        // were lost on the way, and lay elsewhere in the host's game for good (a body scenario's find).
        ScheduleBodyResend(m_TickNow);

        Log(LogLevel::Info, "sync", "together in the mission (epoch %u, %s)", m_Epoch, m_World.CurrentScene().scene.c_str());
        m_World.Notify("Co-op active: " + m_PeerName + " is in the mission with you.");
        return;
    }

    Log(LogLevel::Info, "sync", "no longer together in a mission (epoch %u): %zu puppets released", m_Epoch, m_Puppeted.size());

    if (m_RemoteAvatarShown) {
        m_World.HideRemoteAvatar();
        m_RemoteAvatarShown = false;
    }

    m_World.ResetItems();
    m_World.ApplyPeerAlerts({});
    ReleasePuppets();

    // Never left paused by a partner who is gone; their next pause is told again.
    if (m_PartnerPaused)
        m_World.SetPartnerPaused(false);

    m_PartnerPaused = false;
    m_SentPause = false;

    m_RemoteAvatar.Clear();
    m_RemotePose.Clear();
    ResetVictim();
    m_HostNpcs.clear();
    m_NpcSent.clear();
    m_CheckIn = {};
    m_LastCheck = {};
}

void Session::UpdateOutfit() {
    if (!IsSynced())
        return;

    OutfitDesc s_Outfit;

    if (!m_World.GetLocalOutfit(s_Outfit))
        return;

    if (!m_HasLocalOutfitSent || s_Outfit != m_LastSentOutfit) {
        m_Conn->SendReliable(MsgType::Outfit, Encode(MsgOutfit { s_Outfit }));
        m_LastSentOutfit = s_Outfit;
        m_HasLocalOutfitSent = true;
    }
}

void Session::UpdateSkeleton(double p_Now) {
    // A few times a second: an outfit change can bring another skeleton a moment after the outfit.
    if (!IsSynced() || p_Now < m_NextSkeletonCheck)
        return;

    m_NextSkeletonCheck = p_Now + 0.25;
    m_SkeletonScratch.clear();

    if (!m_World.GetLocalSkeleton(m_SkeletonScratch) || m_SkeletonScratch.empty())
        return;

    if (!m_HasLocalSkeletonSent || m_SkeletonScratch != m_LastSentSkeleton) {
        m_Conn->SendReliable(MsgType::Skeleton, Encode(MsgSkeleton { m_SkeletonScratch }));
        m_LastSentSkeleton = m_SkeletonScratch;
        m_HasLocalSkeletonSent = true;
    }
}

void Session::UpdateAvatar(double p_Now) {
    if (!IsSynced())
        return;

    if (p_Now >= m_NextAvatarSend) {
        MsgAvatarState s_State;
        s_State.epoch = m_Epoch;
        s_State.stamp = Stamp(p_Now);

        if (m_World.GetLocalAvatar(s_State.xf)) {
            m_Conn->SendUnreliable(MsgType::AvatarState, Encode(s_State));

            // The pose goes with the same timestamp, so both play back in step.
            SendOwnPose(p_Now, s_State.stamp);

            m_VictimSend.body.epoch = m_Epoch;
            m_VictimSend.body.stamp = s_State.stamp;

            if (m_World.GetLocalVictim(m_VictimSend.id, m_VictimSend.xf, m_VictimSend.body.pose, m_VictimSend.flags)) {
                m_Conn->SendUnreliable(MsgType::VictimPose, Encode(m_VictimSend));

                // Standing (not yet down): ours to run while we are on it.
                if ((m_VictimSend.flags & NpcFlag_Alive) && !(m_VictimSend.flags & NpcFlag_Pacified)) {
                    const bool s_New = m_VictimSend.id != m_ContactId || !InContact(m_ContactId);
                    m_ContactId = m_VictimSend.id;
                    m_ContactUntil = p_Now + 1.5;

                    if (s_New && m_Role == SessionRole::Client)
                        ReconcilePuppets();
                }
            }
        }

        m_NextAvatarSend = std::max(m_NextAvatarSend + m_Config.avatarInterval, p_Now);
    }

    PlayPair(m_RemoteAvatar, m_RemotePose);
    PlayPair(m_VictimXf, m_VictimPose);
    Transform s_Xf;

    if (m_RemoteAvatar.Sample(p_Now, s_Xf)) {
        m_World.ShowRemoteAvatar(s_Xf);
        m_RemoteAvatarShown = true;

        if (m_RemotePose.Sample(p_Now, m_PoseScratch))
            m_World.ShowRemotePose(m_PoseScratch);
    }

    // The partner's takedown victim, played back on the same delay as the partner.
    if (m_VictimId != 0 && p_Now - m_VictimLastReceive > 0.6)
        ResetVictim();
    else if (m_VictimId != 0 && m_VictimXf.Sample(p_Now, m_VictimXfScratch) &&
             m_VictimPose.Sample(p_Now, m_VictimPoseScratch)) {
        m_World.ShowRemoteVictim(m_VictimId, m_VictimXfScratch, m_VictimPoseScratch, m_VictimFlags);
        m_VictimShown = true;
    }
}

void Session::UpdateItems() {
    // Only collected while synced: the first collection then reports what our player already
    // holds, so a partner who joins late still sees those items gone.
    if (!IsSynced())
        return;

    // Our bodies told again (see OnSyncChanged): they come with this round's item changes.
    for (double* s_At : { &m_BodyResendAt, &m_BodyResendAgainAt }) {
        if (*s_At > 0.0 && m_TickNow >= *s_At) {
            *s_At = 0.0;
            Log(LogLevel::Info, "npc", "telling the partner where every body lies again");
            m_World.ResendBodies(m_Role == SessionRole::Client);
        }
    }

    m_ItemScratch.clear();
    m_World.CollectItemChanges(m_ItemScratch);

    for (const auto& s_Change : m_ItemScratch)
        m_Conn->SendReliable(MsgType::Item, Encode(MsgItem { m_Epoch, s_Change }));
}

void Session::UpdateAlerts(double p_Now) {
    if (!IsSynced() || p_Now < m_NextAlertSend)
        return;

    m_NextAlertSend = p_Now + m_Config.alertInterval;
    m_AlertSend.epoch = m_Epoch;
    m_AlertSend.alerts.clear();
    m_World.CollectAlerts(m_AlertSend.alerts);
    m_Conn->SendUnreliable(MsgType::Alerts, Encode(m_AlertSend));
}

const std::vector<NpcState>& Session::Npcs() {
    if (!m_NpcCacheValid) {
        m_NpcCache.clear();
        m_World.ListNpcs(m_NpcCache);
        m_NpcCacheValid = true;
    }

    return m_NpcCache;
}

// Knocked out here by any means (a takedown, a thrown object, a sedative): the partner's copy
// goes down too. Either game announces it; the other only applies it.
static bool KnockedOut(const NpcState& p_Npc) { return p_Npc.Alive() && (p_Npc.flags & NpcFlag_Pacified) != 0; }

bool Session::MayTellDeath(uint64_t p_Id, bool p_FirstSight, double p_Now, uint8_t p_Ours, bool& p_Decided) {
    p_Decided = false;
    const double s_Since = m_DeadSince.try_emplace(p_Id, p_Now).first->second;
    const double s_Confirm = p_FirstSight || m_KnownDown.count(p_Id) ? m_Config.deathConfirmDown : m_Config.deathConfirm;

    if (p_Now - s_Since < s_Confirm && !m_World.KillProven(p_Id))
        return false;

    const bool s_Ours = OwnerOf(p_Id) == p_Ours;

    if (s_Ours || m_World.KilledHere(p_Id)) {
        p_Decided = true;
        m_DeadSince.erase(p_Id);
        return true;
    }

    // No Kill event here and not ours to run: told once it has stayed dead deathHold on end (every
    // NPC, targets or not). A puppet that only reads as dead does so for a moment, then stands
    // again (that was the "targets dying at random" of 0.13/0.14: told at once). One dead here
    // for good is dead, and a target alive in one game only is a mission one player can't finish.
    // Was: never told (8 s for targets); a player wanted the partner's kills within 2 s or so.
    if (p_Now - s_Since >= m_Config.deathHold) {
        p_Decided = true;
        m_DeadSince.erase(p_Id);
        Log(LogLevel::Info, "npc", "%s%016llx has stayed dead here %.1f s with no Kill event matched: told",
            m_World.IsTarget(p_Id) ? "target " : "", static_cast<unsigned long long>(p_Id), m_Config.deathHold);
        return true;
    }

    return false;
}

void Session::ObserveOwnDowns(double p_Now, bool p_Synced) {
    (void)p_Synced;

    for (const auto& s_Npc : Npcs()) {
        const bool s_Alive = s_Npc.Alive();
        const bool s_Down = KnockedOut(s_Npc);
        auto [s_It, s_New] = m_OwnSeen.try_emplace(s_Npc.id);
        OwnSeen& s_Seen = s_It->second;

        if (s_New) {
            s_Seen.alive = s_Alive;
            s_Seen.down = s_Down;
            continue;
        }

        // Noted together or not: a kill seen just before the link went (its tell was still
        // waiting, see deathConfirm) was told by nothing (a soak session's find).
        if (s_Seen.alive && !s_Alive)
            s_Seen.deadAt = p_Now;

        // Our game's own kill (its Kill event): kept to be told again. A partner's kill applied
        // here never counts (their Kill events aren't ours, see KilledHere).
        // Together, the usual way tells it first (UpdateNpcsHost/Client): a second later, one it
        // didn't (seen dead just as the link came back: it only tells what it sees die) goes now.
        const double s_Wait = p_Synced ? m_Config.deathConfirm + 1.0 : m_Config.deathConfirm;

        if (!s_Alive && s_Seen.deadAt >= 0.0) {
            if (p_Now - s_Seen.deadAt >= s_Wait && m_World.KilledHere(s_Npc.id)) {
                if (m_MyDeathsTold.insert(s_Npc.id).second) {
                    Log(LogLevel::Info, "npc", "%016llx killed here %s", static_cast<unsigned long long>(s_Npc.id),
                        p_Synced ? "and not told yet: told now" : "while the partner is away: told when we are together again");

                    if (p_Synced)
                        m_RetellDue = true;
                }

                s_Seen.deadAt = -1.0;
            }
            else if (p_Now - s_Seen.deadAt > m_Config.killEvidenceWait)
                s_Seen.deadAt = -1.0;
        }
        else if (s_Alive)
            s_Seen.deadAt = -1.0;

        // Knocked out, and not by the partner (theirs are known before they are applied here).
        if (!s_Seen.down && s_Down)
            s_Seen.downAt = p_Now;
        else if (!s_Down)
            s_Seen.downAt = -1.0;

        if (s_Seen.downAt >= 0.0 && p_Now - s_Seen.downAt >= (p_Synced ? 1.0 : 0.0)) {
            s_Seen.downAt = -1.0;

            if (!m_KnownDown.count(s_Npc.id) && m_MyDownsTold.insert(s_Npc.id).second && p_Synced)
                m_RetellDue = true;
        }

        s_Seen.alive = s_Alive;
        s_Seen.down = s_Down;
    }
}

// After a sync starts again (the partner reconnected, or rejoined after a crash): every death and
// knock-out this game told in this mission, told again if it still holds here. The partner's
// game may have started the mission over, and its record of what we told it went with the
// connection; deaths are only told when they happen, so nothing else would tell them again.
void Session::RetellOwnDowns() {
    std::unordered_map<uint64_t, const NpcState*> s_Here;

    for (const auto& s_Npc : Npcs())
        s_Here[s_Npc.id] = &s_Npc;

    size_t s_Deaths = 0, s_Downs = 0;
    std::string s_Ids;
    const auto s_Note = [&](uint64_t p_Id, const char* p_What) {
        if (s_Ids.size() < 300) {
            char s_Text[40];
            std::snprintf(s_Text, sizeof(s_Text), " %llx%s", static_cast<unsigned long long>(p_Id), p_What);
            s_Ids += s_Text;
        }
    };

    for (const uint64_t s_Id : m_MyDeathsTold) {
        const auto s_It = s_Here.find(s_Id);

        if (s_It == s_Here.end() || s_It->second->Alive())
            continue;

        if (m_Role == SessionRole::Host) {
            m_HostNpcAlive[s_Id] = false;
            m_Conn->SendReliable(MsgType::NpcDied, Encode(MsgNpcDied { m_Epoch, s_Id }));
        }
        else {
            m_ClientNpcAlive[s_Id] = false;
            m_KillRequested.insert(s_Id);
            m_Conn->SendReliable(MsgType::NpcKillRequest, Encode(MsgNpcDied { m_Epoch, s_Id }));
        }

        s_Note(s_Id, "(dead)");
        ++s_Deaths;
    }

    for (const uint64_t s_Id : m_MyDownsTold) {
        const auto s_It = s_Here.find(s_Id);

        if (s_It == s_Here.end() || !KnockedOut(*s_It->second))
            continue;

        m_KnownDown.insert(s_Id);
        m_Conn->SendReliable(MsgType::NpcKnockedOut, Encode(MsgNpcDied { m_Epoch, s_Id }));
        s_Note(s_Id, "(down)");
        ++s_Downs;
    }

    if (s_Deaths || s_Downs)
        Log(LogLevel::Info, "npc", "told the partner again of %zu deaths and %zu knock-outs from this mission:%s", s_Deaths, s_Downs, s_Ids.c_str());
}

void Session::PutDownForCheck(uint64_t p_Id, bool p_KnockedOut, double p_Now) {
    if (p_KnockedOut) {
        if (++m_CheckRounds[p_Id] > m_Config.checkKillRounds)
            return;

        Log(LogLevel::Info, "npc", "%016llx is knocked out in the game that runs it and still up here: knocked out again",
            static_cast<unsigned long long>(p_Id));
        m_KnownDown.insert(p_Id);
        m_World.KnockOutNpc(p_Id);
        return;
    }

    // A fresh round of tries once the last one is spent, a few rounds at most.
    const int s_Max = m_World.IsTarget(p_Id) ? m_Config.targetKillRetryMax : m_Config.killRetryMax;

    if (const auto s_It = m_KillApplied.find(p_Id); s_It != m_KillApplied.end() && s_It->second.tries >= s_Max) {
        if (++m_CheckRounds[p_Id] > m_Config.checkKillRounds)
            return;

        m_KillApplied.erase(s_It);
    }

    Log(LogLevel::Info, "npc", "%016llx is dead in the game that runs it and alive here (sync check): killed here again",
        static_cast<unsigned long long>(p_Id));

    if (m_Role == SessionRole::Client)
        m_HostDead.insert(p_Id); // and tried again from UpdateNpcsClient while it stays alive

    ApplyPartnerKill(p_Id, true, p_Now);
}

void Session::RetryPartnerKnockOut(const NpcState& p_Npc, double p_Now) {
    const auto s_It = m_KoApplied.find(p_Npc.id);

    if (s_It == m_KoApplied.end())
        return;

    // Down here now (or dead): done.
    if (!p_Npc.Alive() || KnockedOut(p_Npc)) {
        m_KoApplied.erase(s_It);
        return;
    }

    KillTry& s_Try = s_It->second;
    const double s_Interval = std::min(m_Config.killRetryInterval, m_Config.killRetryFirst * static_cast<double>(1 << std::min(s_Try.tries - 1, 8)));

    if (s_Try.tries >= m_Config.killRetryMax || p_Now - s_Try.at < s_Interval)
        return;

    Log(LogLevel::Info, "npc", "%016llx still stands here %.1f s after the partner's knock-out was applied: knocked out again (try %d of %d)",
        static_cast<unsigned long long>(p_Npc.id), p_Now - s_Try.at, s_Try.tries + 1, m_Config.killRetryMax);
    s_Try.at = p_Now;
    ++s_Try.tries;
    m_World.KnockOutNpc(p_Npc.id);
}

void Session::ApplyPartnerKill(uint64_t p_Id, bool p_AliveHere, double p_Now) {
    if (!p_AliveHere)
        return;

    auto [s_It, s_First] = m_KillApplied.try_emplace(p_Id);
    KillTry& s_Try = s_It->second;

    const int s_Max = m_World.IsTarget(p_Id) ? m_Config.targetKillRetryMax : m_Config.killRetryMax;

    if (!s_First) {
        // Soon at first (0.25 s, 0.5 s, 1 s), then every killRetryInterval: a scene that refuses
        // a kill often lets it go a moment later.
        const double s_Interval = std::min(m_Config.killRetryInterval, m_Config.killRetryFirst * static_cast<double>(1 << std::min(s_Try.tries - 1, 8)));

        if (s_Try.tries >= s_Max || p_Now - s_Try.at < s_Interval)
            return;

        Log(LogLevel::Info, "npc", "%016llx is still alive here %.1f s after the partner's kill was applied: killing it again (try %d of %d)",
            static_cast<unsigned long long>(p_Id), p_Now - s_Try.at, s_Try.tries + 1, s_Max);
    }

    s_Try.at = p_Now;
    ++s_Try.tries;
    m_World.KillNpc(p_Id);

    if (s_Try.tries >= s_Max && !s_First)
        Log(LogLevel::Warn, "npc", "%016llx: the partner's kill was tried %d times here and didn't take; giving up",
            static_cast<unsigned long long>(p_Id), s_Try.tries);
}

void Session::UpdateNpcsHost(double p_Now) {
    if (!IsSynced())
        return;

    if (m_RetellDue) {
        m_RetellDue = false;
        RetellOwnDowns();
    }

    for (const auto& s_Npc : Npcs()) {
        RetryPartnerKnockOut(s_Npc, m_TickNow);

        const bool s_Alive = s_Npc.Alive();
        // Alive until a death is told (or settled as not ours to tell); one dead at first sight too.
        auto [s_It, s_Inserted] = m_HostNpcAlive.try_emplace(s_Npc.id, true);

        if (s_Alive) {
            s_It->second = true;
            m_DeadSince.erase(s_Npc.id);

            // The client killed it and our game didn't take that yet: again. Or before it was in the
            // mission here: now.
            if (m_KillsAwaited.erase(s_Npc.id) || m_KillApplied.count(s_Npc.id))
                ApplyPartnerKill(s_Npc.id, true, p_Now);
        }
        else if (s_It->second) {
            bool s_Decided = false;

            if (MayTellDeath(s_Npc.id, s_Inserted, p_Now, NpcOwner_Host, s_Decided))
            {
                m_Conn->SendReliable(MsgType::NpcDied, Encode(MsgNpcDied { m_Epoch, s_Npc.id }));
                m_MyDeathsTold.insert(s_Npc.id);
            }

            if (s_Decided)
                s_It->second = false;
        }

        if (KnockedOut(s_Npc) && m_KnownDown.insert(s_Npc.id).second)
        {
            m_Conn->SendReliable(MsgType::NpcKnockedOut, Encode(MsgNpcDied { m_Epoch, s_Npc.id }));
            m_MyDownsTold.insert(s_Npc.id);
        }
    }
}

void Session::UpdateNpcsClient(float p_Dt) {
    if (!IsSynced())
        return;

    if (m_RetellDue) {
        m_RetellDue = false;
        RetellOwnDowns();
    }

    (void)p_Dt;

    for (const auto& s_Npc : Npcs()) {
        RetryPartnerKnockOut(s_Npc, m_TickNow);

        const bool s_Alive = s_Npc.Alive();
        const bool s_HostDead = m_HostDead.count(s_Npc.id) != 0;

        if (s_HostDead) {
            ApplyPartnerKill(s_Npc.id, s_Alive, m_TickNow);
        }
        else {
            const auto s_Prev = m_ClientNpcAlive.find(s_Npc.id);

            // Killed here: ask the host, who owns NPCs, to make it official (once it is ours to
            // tell: see MayTellDeath).
            if (s_Prev != m_ClientNpcAlive.end() && s_Prev->second && !s_Alive) {
                bool s_Decided = false;

                if (MayTellDeath(s_Npc.id, false, m_TickNow, NpcOwner_Client, s_Decided) && m_KillRequested.insert(s_Npc.id).second)
                {
                    m_Conn->SendReliable(MsgType::NpcKillRequest, Encode(MsgNpcDied { m_Epoch, s_Npc.id }));
                    m_MyDeathsTold.insert(s_Npc.id);
                }

                if (!s_Decided)
                    continue; // still alive to us until settled
            }
        }

        if (s_Alive)
            m_DeadSince.erase(s_Npc.id);

        m_ClientNpcAlive[s_Npc.id] = s_Alive;

        if (KnockedOut(s_Npc) && m_KnownDown.insert(s_Npc.id).second)
        {
            m_Conn->SendReliable(MsgType::NpcKnockedOut, Encode(MsgNpcDied { m_Epoch, s_Npc.id }));
            m_MyDownsTold.insert(s_Npc.id);
        }
    }
}

void Session::UpdateLink(double p_Now) {
    if (!m_Conn || p_Now < m_NextLinkCheck)
        return;

    m_NextLinkCheck = p_Now + 0.5;
    const ConnectionStats s_Stats = m_Conn->Stats();

    if (s_Stats.rttMs > 0.0)
        m_MinRtt = std::min(m_MinRtt, s_Stats.rttMs);

    // Reliable messages piling up, or the round trip well above its best, for 1.5 s on end: the
    // link can't carry what we send (a mission's first moments send a burst, and a hitch delays
    // one ack: neither counts). NPC detail goes at half the rate until it has been fine for 4 s.
    // Where the line itself is measured its own round trip counts, not one with the games' frames in it: every
    // load of either game read as a poor line. And while their game stands still nothing piles up but its answers.
    LineState s_Line;
    const bool s_Known = m_Socket && m_Socket->Line(s_Line);
    const bool s_TheyStand = s_Known && p_Now - m_Conn->LastReceiveTime() > 0.4 && p_Now - s_Line.heardAt < 1.0;
    const bool s_Slow = s_Known ? s_Line.rttMs > s_Line.bestMs * 2.0 + 80.0 :
        s_Stats.rttMs > 0.0 && m_MinRtt < 1e8 && s_Stats.rttMs > m_MinRtt * 2.0 + 120.0;
    const bool s_Struggling = !s_TheyStand && (s_Stats.reliablePending > 48 || s_Slow);

    // Automatic detail (LinkGrade.h), and spare copies of what must arrive on a line that loses or is long.
    if (!s_TheyStand && IsSynced()) {
        const double s_Loss = std::max(s_Known ? s_Line.lossPercent * 0.5 : 0.0, std::max(s_Stats.lossPercent, s_Stats.outLossPercent));
        const int s_Was = m_Grade.Level();
        const int s_Is = m_Grade.Step({ s_Known, s_Known ? s_Line.rttMs : s_Stats.rttMs, s_Known ? s_Line.bestMs : m_MinRtt < 1e8 ? m_MinRtt : 0.0, s_Loss,
            s_Struggling && m_StruggleChecks >= 1 }, p_Now);

        if (s_Is != s_Was && m_Config.quality > 3)
            Log(LogLevel::Info, "net", "detail %d -> %d (the line: %.0f ms, best %.0f, %.1f%% lost)", s_Was, s_Is, s_Known ? s_Line.rttMs : s_Stats.rttMs,
                s_Known ? s_Line.bestMs : m_MinRtt, s_Loss);

        m_Conn->SetLossy(s_Loss > 0.05 || (s_Known ? s_Line.bestMs : m_MinRtt) > 20.0);
    }

    m_StruggleChecks = s_Struggling ? m_StruggleChecks + 1 : 0;

    if (m_StruggleChecks >= 3) {
        m_CongestedSeen = p_Now;

        if (!m_Congested)
            Log(LogLevel::Info, "net", "link struggling, sending less NPC detail:%s", LinkSummary().c_str());

        if (!m_Congested && IsSynced() && p_Now - m_CongestionToldAt > 60.0) {
            m_CongestionToldAt = p_Now;
            m_World.Notify("The connection is struggling: sending less NPC detail until it recovers.");
        }

        m_Congested = true;
    }
    else if (m_Congested && p_Now - m_CongestedSeen > 4.0) {
        m_Congested = false;
        Log(LogLevel::Info, "net", "link recovered:%s", LinkSummary().c_str());
    }

    if (p_Now - m_LinkBytesAt >= 1.0) {
        if (m_LinkBytesAt > 0.0)
            m_SendKbps = static_cast<double>(s_Stats.bytesSent - m_LinkBytes) * 8.0 / 1000.0 / (p_Now - m_LinkBytesAt);

        m_LinkBytes = s_Stats.bytesSent;
        m_LinkBytesAt = p_Now;
    }
}

void Session::OnLocalRestart(const std::string& p_Scene) {
    if (m_Conn && m_State == SessionState::Connected)
        m_Conn->SendReliable(MsgType::Restart, Encode(MsgRestart { p_Scene }));
}

void Session::UpdatePause() {
    if (!IsSynced())
        return;

    if (const bool s_Paused = m_World.IsLocallyPaused(); s_Paused != m_SentPause) {
        m_SentPause = s_Paused;
        m_Conn->SendReliable(MsgType::Pause, Encode(MsgPause { static_cast<uint8_t>(s_Paused ? 1 : 0) }));
    }
}

void Session::SetOwners(const std::vector<NpcOwnership>& p_Changes) {
    m_LogCount.ownerChanges += static_cast<uint32_t>(p_Changes.size());

    if (!p_Changes.empty() && m_World.LogEnabled(LogLevel::Debug)) {
        size_t s_ToClient = 0;
        std::string s_Ids;

        for (const auto& s_Change : p_Changes) {
            s_ToClient += s_Change.owner == NpcOwner_Client ? 1 : 0;

            if (s_Ids.size() < 200) {
                char s_Id[24];
                std::snprintf(s_Id, sizeof(s_Id), " %llx%s", static_cast<unsigned long long>(s_Change.id), s_Change.owner == NpcOwner_Client ? ">c" : ">h");
                s_Ids += s_Id;
            }
        }

        Log(LogLevel::Debug, "npc", "%zu NPCs change hands (%zu to the client, %zu to the host):%s%s", p_Changes.size(), s_ToClient,
            p_Changes.size() - s_ToClient, s_Ids.c_str(), s_Ids.size() >= 200 ? " ..." : "");
    }

    for (const auto& s_Change : p_Changes) {
        const bool s_WasTheirs = OwnerOf(s_Change.id) != MyOwner();
        m_NpcOwner[s_Change.id] = s_Change.owner;
        m_OwnerChangedAt[s_Change.id] = m_TickNow;

        // Ours now: what the partner streamed is stale. And what we last sent of it (before it was
        // theirs) says nothing of what they have: it goes out at once. Taken for sent, one standing
        // still waited up to 2 s for its next refresh, with both games running it meanwhile.
        if (s_Change.owner == MyOwner()) {
            m_Puppets.erase(s_Change.id);

            if (s_WasTheirs) {
                m_NpcSent.erase(s_Change.id);
                m_PoseSent.erase(s_Change.id);
            }
        }

        // Come to us alert in the partner's game: it stays that alert here a while (its alert
        // stops coming from them now that their AI doesn't run it; it went calm here at once).
        if (m_Config.sightTuned && s_WasTheirs && s_Change.owner == MyOwner())
            for (const auto& s_Alert : m_LastPeerAlerts)
                if (s_Alert.id == s_Change.id && s_Alert.tension > 0)
                    m_CarriedAlerts[s_Change.id] = { s_Alert.tension, m_TickNow + m_Config.alertCarry };
    }

    ReconcilePuppets();
}

void Session::ApplyAlerts() {
    std::erase_if(m_CarriedAlerts, [&](const auto& p_Carried) { return p_Carried.second.second <= m_TickNow; });

    if (m_CarriedAlerts.empty()) {
        m_World.ApplyPeerAlerts(m_LastPeerAlerts);
        return;
    }

    std::vector<NpcAlert> s_All = m_LastPeerAlerts;

    for (const auto& [s_Id, s_Carried] : m_CarriedAlerts) {
        const auto s_It = std::find_if(s_All.begin(), s_All.end(), [&](const NpcAlert& a) { return a.id == s_Id; });

        if (s_It == s_All.end())
            s_All.push_back({ s_Id, s_Carried.first });
        else
            s_It->tension = std::max(s_It->tension, s_Carried.first);
    }

    m_World.ApplyPeerAlerts(s_All);
}

bool Session::Streaming(uint64_t p_Id) const {
    const auto s_It = m_Puppets.find(p_Id);
    return s_It != m_Puppets.end() && m_TickNow - s_It->second.lastData < m_Config.puppetDataTimeout;
}

// Every listed NPC that is alive and standing is a puppet exactly when the partner runs it and its
// positions are arriving. A knocked out one lies where it fell in each game. One the partner runs
// but doesn't send (not in their mission yet: pooled NPCs come in at different times) keeps its
// own AI here; made a puppet with no positions it stood frozen or slid on its last orders.
// Whether our game keeps running this NPC's AI itself for now, though the partner's game owns it:
// our 47 is on it, or our game claimed it. Client, a calm claim (it turned sick, it came to look
// at a noise): only for 2 s, the time the host takes to hand it over. Kept by the host past that,
// it is a puppet again: before, both games ran it for the claim's 40 s and it walked off 14-38 m
// apart (Mendoza, 0.15.0 sync fix 12.11). A claim for its going after our 47 (spotted, a fight, an
// arrest) is kept: one made a puppet mid-arrest froze and crashed the game.
std::string Session::Who(uint64_t p_Id) const {
    char s_Id[24];
    std::snprintf(s_Id, sizeof(s_Id), "%016llx", static_cast<unsigned long long>(p_Id));
    const std::string s_Name = m_World.NpcName(p_Id);
    return s_Name.empty() ? std::string(s_Id) : std::string(s_Id) + " (" + s_Name + ")";
}

bool Session::HoldsHere(uint64_t p_Id) {
    if (!InContact(p_Id))
        return false;

    if (m_Role != SessionRole::Client || OwnerOf(p_Id) == MyOwner() || (p_Id == m_ContactId && m_LastTick < m_ContactUntil))
        return true;

    const auto s_It = m_CalmClaimSince.find(p_Id);

    if (s_It != m_CalmClaimSince.end())
        return m_LastTick - s_It->second < m_Config.calmClaimGrace;

    if (const auto s_Hot = m_HotClaimSince.find(p_Id); s_Hot != m_HotClaimSince.end() && m_LastTick - s_Hot->second < m_Config.hotClaimGrace)
        return true;

    // The host kept it (or took it): ours only while it is still alert in our game, never made a
    // puppet in the middle of a fight or an arrest.
    const auto& s_Npcs = Npcs();
    const auto s_Npc = std::find_if(s_Npcs.begin(), s_Npcs.end(), [&](const NpcState& n) { return n.id == p_Id; });
    return s_Npc != s_Npcs.end() && s_Npc->tension >= m_Config.ownerBusyTension;
}

void Session::ReconcilePuppets() {
    for (const auto& s_Npc : Npcs()) {
        const bool s_Want = s_Npc.Alive() && !KnockedOut(s_Npc) && OwnerOf(s_Npc.id) != MyOwner() && !HoldsHere(s_Npc.id) &&
            Streaming(s_Npc.id) && !Unfollowing(s_Npc.id);
        const bool s_Is = m_Puppeted.count(s_Npc.id) != 0;

        if (s_Want == s_Is)
            continue;

        if (s_Want) {
            m_Puppeted.insert(s_Npc.id);
            ++m_LogCount.puppetsOn;
        }
        else {
            // Why, for the log: the partner's stream for it stopped (all else still wanted it).
            const bool s_Let = s_Npc.Alive() && !KnockedOut(s_Npc) && OwnerOf(s_Npc.id) != MyOwner() && !HoldsHere(s_Npc.id);
            const bool s_Stale = s_Let && !Unfollowing(s_Npc.id);
            m_LogCount.staleReleased += s_Stale ? 1 : 0;
            ++m_LogCount.puppetsOff;
            Log(LogLevel::Debug, "npc", "%s runs its own AI again: %s", Who(s_Npc.id).c_str(),
                s_Stale ? "no positions from the partner for 5 s" : s_Let ? "it doesn't stay where it is put" : !s_Npc.Alive() ? "dead" :
                KnockedOut(s_Npc) ? "knocked out" : HoldsHere(s_Npc.id) ? "our 47 is on it" : "ours to run now");
            m_Puppeted.erase(s_Npc.id);
            m_World.ClearNpcPose(s_Npc.id);
            m_Puppets.erase(s_Npc.id);

            if (m_BodyAway.erase(s_Npc.id))
                Log(LogLevel::Debug, "npc", "%s: its body was still off where it was put; its own AI takes it on from there", Who(s_Npc.id).c_str());
        }

        if (s_Want) {
            Log(LogLevel::Debug, "npc", "%s is a puppet of the partner's game now", Who(s_Npc.id).c_str());
            m_PuppetedAt[s_Npc.id] = m_TickNow;

            if (auto& s_Puppet = PuppetOf(s_Npc.id); true) {
                s_Puppet.from = s_Npc.xf;
                s_Puppet.fromAt = m_TickNow;
            }
        }

        m_World.SetNpcPuppet(s_Npc.id, s_Want);
    }
}

void Session::ReleasePuppets() {
    for (const uint64_t s_Id : m_Puppeted) {
        m_World.ClearNpcPose(s_Id);
        m_World.SetNpcPuppet(s_Id, false);
    }

    m_Puppeted.clear();
    m_Puppets.clear();
    m_UnfollowingUntil.clear();
    m_UnfollowCount.clear();
    m_BodyAway.clear();
    m_TargetDiffers.clear();
    m_ClientSightKeep.clear();
    m_PuppetedAt.clear();
    m_NpcOwner.clear();
    m_OwnerChangedAt.clear();
    m_NextOwnerRefresh = 0.0;
    m_ClientChasedUntil.clear();
    m_ClientSeenUntil.clear();
    m_LastPeerAlerts.clear();
    m_CarriedAlerts.clear();
    m_SeesUsUntil.clear();
    m_SawUsLast.clear();
    m_SeesUsHow.clear();
    m_ClientSeenHow.clear();
    m_FightKeep.clear();
    m_ClientClaimAt.clear();
    m_ClaimedUntil.clear();
    m_ClaimYieldedUntil.clear();
    m_CalmClaimSince.clear();
    m_HotClaimSince.clear();
    m_ClaimToldUntil.clear();
    m_Errands.clear();
    m_ClientErrandUntil.clear();
    m_HitUntil.clear();
    m_ContactId = 0;
    m_ContactUntil = -1.0;
    m_NpcSent.clear();
    m_PoseSent.clear();
    m_HaveRemoteAvatar = false;
    m_World.WatchNpcPoses({});
}

bool PlayerNoticeable(const MsgPlayerState& p_State) {
    if ((p_State.flags & PlayerFlag_Trespassing) || p_State.threat != Threat_Calm)
        return true;

    // A firearm in hand (its kind: the item's main animation set, see JoinHeld): 2 pistol,
    // 3 revolver, 4 SMG, 5 sniper, 6 assault rifle, 7 shotgun.
    const size_t s_Bar = p_State.heldItem.find('|');

    if (s_Bar == std::string::npos)
        return false;

    const int s_Kind = std::atoi(p_State.heldItem.c_str() + s_Bar + 1);
    return s_Kind >= 2 && s_Kind <= 7;
}

namespace {
Vec3 RotateBy(const Quat& p_Q, const Vec3& p_V) {
    const Vec3 s_U { p_Q.x, p_Q.y, p_Q.z };
    const Vec3 s_C1 { s_U.y * p_V.z - s_U.z * p_V.y, s_U.z * p_V.x - s_U.x * p_V.z, s_U.x * p_V.y - s_U.y * p_V.x };
    const Vec3 s_T = s_C1 * 2.f;
    const Vec3 s_C2 { s_U.y * s_T.z - s_U.z * s_T.y, s_U.z * s_T.x - s_U.x * s_T.z, s_U.x * s_T.y - s_U.y * s_T.x };
    return p_V + s_T * p_Q.w + s_C2;
}
}

uint8_t Session::SeesOurs(uint64_t p_Id, double p_Now) const {
    const auto s_Until = m_SeesUsUntil.find(p_Id);

    if (s_Until == m_SeesUsUntil.end() || s_Until->second <= p_Now)
        return Sight_None;

    // Out of its sight a moment, it isn't noticing us any more (it may still be looking for us).
    const auto s_How = m_SeesUsHow.find(p_Id);
    return s_How == m_SeesUsHow.end() || p_Now - s_How->second.at > m_Config.sightLevelDrop ? uint8_t(Sight_Sees) : std::max<uint8_t>(s_How->second.level, Sight_Sees);
}

uint8_t Session::SeesClients(uint64_t p_Id, double p_Now) const {
    const auto s_Until = m_ClientSeenUntil.find(p_Id);

    if (s_Until == m_ClientSeenUntil.end() || s_Until->second <= p_Now)
        return Sight_None;

    const auto s_How = m_ClientSeenHow.find(p_Id);
    return s_How == m_ClientSeenHow.end() ? uint8_t(Sight_Sees) : std::max<uint8_t>(s_How->second, Sight_Sees);
}

// An NPC that sees our 47 now, and how much it minds: held a while, and told to the host.
void Session::SawUs(const NpcState& p_Npc, float p_Dist, uint8_t p_Level, double p_Now, bool p_ByGame) {
    double& s_Until = m_SeesUsUntil[p_Npc.id];
    Seen& s_How = m_SeesUsHow[p_Npc.id];
    const bool s_New = s_Until <= p_Now;
    const uint8_t s_Was = s_New ? uint8_t(Sight_None) : s_How.level;

    // More at once; less only once it has been less for a moment.
    if (p_Level >= s_Was || p_Now - s_How.at > m_Config.sightLevelDrop)
        s_How.level = p_Level;

    if (p_Level >= s_How.level)
        s_How.at = p_Now;

    const bool s_Changed = s_How.level != s_Was;
    const bool s_Theirs = OwnerOf(p_Npc.id) != MyOwner();

    // Client: the host hears of it when it starts or changes, and again before what it knows runs out.
    if (m_Role == SessionRole::Client && m_Conn && (s_New || s_Changed || s_Until < p_Now + m_Config.sightHold * 0.5)) {
        MsgNpcClaim s_Claim { m_Epoch, p_Npc.id, static_cast<uint16_t>(m_Config.sightHold * 10.0) };
        s_Claim.bySight = true;
        s_Claim.sight = s_How.level;
        m_Conn->SendReliable(MsgType::NpcClaim, Encode(s_Claim));
        s_Until = p_Now + m_Config.sightHold;
    }
    else if (m_Role == SessionRole::Host) {
        s_Until = p_Now + m_Config.sightHold;

        if (s_Theirs && s_How.level > s_Was)
            m_NextOwnerCheck = std::min(m_NextOwnerCheck, p_Now);
    }

    if (s_Theirs && s_How.level > s_Was) {
        m_LogCount.noticeClaims += p_ByGame && s_How.level >= Sight_Notices ? 1 : 0;
        Log(LogLevel::Debug, "npc", "%s %s our 47 (%.1f m%s): ours to run", Who(p_Npc.id).c_str(),
            s_How.level >= Sight_Full ? "has noticed" : s_How.level == Sight_Notices ? "is noticing" : "can see", p_Dist, p_ByGame ? ", by the game's own eyes" : "");
    }
}

void Session::UpdateSight(double p_Now) {
    if (p_Now < m_NextSightCheck - (m_NpcCacheValid ? c_ListAhead : 0.0))
        return;

    const bool s_Native = m_Config.sightNative;
    m_NextSightCheck = p_Now + (s_Native && m_EyesWork ? m_Config.sightIntervalNative : m_Config.sightInterval);
    Transform s_Local;

    if (m_Config.sightRange <= 0.f || !m_World.GetLocalAvatar(s_Local))
        return;

    // Tuned: a calm player is taken over close up only; one an NPC would react to, at once.
    const bool s_Noticeable = m_Config.sightTuned && PlayerNoticeable(m_LocalState);
    const float s_Range = m_Config.sightTuned && !s_Noticeable ? std::min(m_Config.sightRangeCalm, m_Config.sightRange) : m_Config.sightRange;

    // Alive, awake NPCs within reach and facing our 47 (or right beside it), nearest first.
    const float s_ConeCos = std::cos(m_Config.sightCone * 3.14159265f / 180.f);
    std::vector<std::pair<float, const NpcState*>> s_Candidates;
    std::unordered_set<uint64_t> s_SawUs;
    bool s_CanTell = false, s_GameSaw = false;

    for (const auto& s_Npc : Npcs()) {
        if (!s_Npc.Alive() || KnockedOut(s_Npc))
            continue;

        // A puppet whose body is off walking out old orders (see letGoDrifters): it is seen, and
        // would see, where it is drawn, not where its body is; and handed to us it would walk on
        // from its body, out of nowhere. Not until its body stands where it is put again.
        if (m_BodyAway.count(s_Npc.id))
            continue;

        const Vec3 s_To = s_Local.pos - s_Npc.xf.pos;
        const float s_Dist = Length(s_To);

        // What the game itself says (see sightNative).
        if (s_Native && s_Npc.noticed != kNoticedUnknown) {
            s_CanTell = true;
            s_GameSaw = s_GameSaw || s_Npc.seesUs;

            if (s_Npc.seesUs) {
                // (One that sees a player trespassing or with a weapon out may yet do something about it, though the
                // game doesn't count it as noticing: from further off than one that sees a calm one.)
                const uint8_t s_Level = s_Npc.noticed >= 99 ? Sight_Full
                    : s_Npc.noticed >= 2 ? Sight_Notices
                    : s_Dist <= (s_Noticeable ? s_Range : std::min(m_Config.sightCalmNative, m_Config.sightRangeCalm)) ? Sight_Sees : Sight_None;

                if (s_Level != Sight_None) {
                    s_SawUs.insert(s_Npc.id);

                    if (s_Level >= Sight_Notices || s_Noticeable || m_SawUsLast.count(s_Npc.id))
                        SawUs(s_Npc, s_Dist, s_Level, p_Now, true);

                    continue;
                }
            }

            if (m_EyesWork)
                continue;
        }

        if (s_Dist > s_Range)
            continue;

        if (s_Dist > m_Config.sightNear) {
            // Characters face their local -Y.
            const Vec3 s_Facing = RotateBy(Normalize(s_Npc.xf.rot), Vec3 { 0.f, -1.f, 0.f });

            if (Dot(s_Facing, s_To) < s_ConeCos * s_Dist)
                continue;
        }

        s_Candidates.emplace_back(s_Dist, &s_Npc);
    }

    std::sort(s_Candidates.begin(), s_Candidates.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    if (s_Candidates.size() > m_Config.sightRaysPerCheck)
        s_Candidates.resize(m_Config.sightRaysPerCheck);

    bool s_GuessSaw = false;

    for (const auto& [s_Dist, s_Npc] : s_Candidates) {
        // From its eyes to our 47's chest (z is up in the game).
        const Vec3 s_Eyes = s_Npc->xf.pos + Vec3 { 0.f, 0.f, 1.6f };
        const Vec3 s_Chest = s_Local.pos + Vec3 { 0.f, 0.f, 1.2f };

        if (s_Dist > m_Config.sightNear && !m_World.LineOfSight(s_Eyes, s_Chest))
            continue;

        // (Right behind one it may well not see us: that says nothing of the game's eyes.)
        s_GuessSaw = s_GuessSaw || s_Dist > m_Config.sightNear;
        s_SawUs.insert(s_Npc->id);

        // Two checks running: a glance through a doorway as it walks by isn't enough (one, for a
        // player it would react to: theirs before its suspicion builds).
        if (m_SawUsLast.count(s_Npc->id) || s_Noticeable)
            SawUs(*s_Npc, s_Dist, s_Noticeable ? Sight_Notices : Sight_Sees, p_Now, false);
    }

    if (s_CanTell && !m_EyesWork) {
        if (s_GameSaw) {
            m_EyesWork = true;
            m_EyesOff = false;
            Log(LogLevel::Info, "npc", "who notices our 47 is known from the game's own eyes from here on");
        }
        else if (s_GuessSaw && !m_EyesOff && ++m_EyesMissed >= m_Config.sightNativeTrial) {
            m_EyesOff = true;
            Log(LogLevel::Warn, "npc", "the game's own eyes saw nothing though NPCs stood facing our 47 (%d checks): going by distance and angle until they do", m_EyesMissed);
        }
    }

    // Client: one that isn't noticing us any more, for what the host still thinks.
    if (m_Role == SessionRole::Client && m_Conn)
        for (auto& [s_Id, s_How] : m_SeesUsHow)
            if (const auto s_Until = m_SeesUsUntil.find(s_Id); s_How.level >= Sight_Notices && p_Now - s_How.at > m_Config.sightLevelDrop &&
                s_Until != m_SeesUsUntil.end() && s_Until->second > p_Now) {
                s_How.level = Sight_Sees;
                MsgNpcClaim s_Claim { m_Epoch, s_Id, static_cast<uint16_t>(std::max(5.0, (s_Until->second - p_Now) * 10.0)) };
                s_Claim.bySight = true;
                m_Conn->SendReliable(MsgType::NpcClaim, Encode(s_Claim));
            }

    m_SawUsLast = std::move(s_SawUs);
    std::erase_if(m_SeesUsUntil, [&](const auto& p_Seen) { return p_Seen.second < p_Now - 5.0; });
    std::erase_if(m_ClientSeenUntil, [&](const auto& p_Seen) { return p_Seen.second < p_Now - 5.0; });
    std::erase_if(m_SeesUsHow, [&](const auto& p_Seen) { return !m_SeesUsUntil.count(p_Seen.first); });
    std::erase_if(m_ClientSeenHow, [&](const auto& p_Seen) { return !m_ClientSeenUntil.count(p_Seen.first); });
    std::erase_if(m_ClientSightKeep, [&](const auto& p_Keep) { return p_Keep.second < p_Now; });
}

void Session::UpdateSharedNpcs(double p_Now) {
    if (!IsSynced())
        return;

    UpdateSight(p_Now);

    if (m_ReconcileDue) {
        m_ReconcileDue = false;
        ReconcilePuppets();
    }

    // Host: who runs what. An NPC goes to the client once the client is clearly nearer (some
    // slack, so NPCs don't flip back and forth) and comes back once it is only a little nearer, so
    // players standing together leave everything with the host. An alert NPC stays with the game
    // it is alert in (its search or fight goes on there), and a body with the game it fell in.
    if (p_Now >= m_NextOwnerCheck) {
        m_NextOwnerCheck = p_Now + m_Config.ownerCheckInterval;
        Transform s_Local;

        if (m_Role == SessionRole::Host && m_HaveRemoteAvatar && m_World.GetLocalAvatar(s_Local)) {
            const auto& s_Npcs = Npcs();
            std::vector<NpcOwnership> s_Changes;

            // The fights and arrests going on, and in which game (the client's as it last told us).
            std::vector<std::pair<Vec3, uint8_t>> s_Fights;

            if (m_Config.fightJoinRange > 0.f)
                for (const auto& s_Npc : s_Npcs) {
                    if (!s_Npc.Alive() || KnockedOut(s_Npc))
                        continue;

                    if (OwnerOf(s_Npc.id) == NpcOwner_Host) {
                        if (s_Npc.tension >= c_FightTension)
                            s_Fights.emplace_back(s_Npc.xf.pos, uint8_t(NpcOwner_Host));
                    }
                    else if (std::any_of(m_LastPeerAlerts.begin(), m_LastPeerAlerts.end(), [&](const NpcAlert& a) { return a.id == s_Npc.id && a.tension >= c_FightTension; }))
                        s_Fights.emplace_back(s_Npc.xf.pos, uint8_t(NpcOwner_Client));
                }

            // One the client's game has a claim on that is no longer dealing with their 47 (no word of it for a
            // while, not alert there, doesn't see them), and has noticed ours all the way: ours (sync fix 27; a claim
            // lasts up to 40 s, and it stood in front of our 47 for the rest of that, the client long gone).
            const auto DoneThere = [&](uint64_t p_Id) {
                const auto s_Said = m_ClientClaimAt.find(p_Id);
                return m_EyesWork && p_Id != m_VictimId && SeesOurs(p_Id, p_Now) >= Sight_Full && SeesClients(p_Id, p_Now) == Sight_None &&
                    (s_Said == m_ClientClaimAt.end() || p_Now - s_Said->second > m_Config.claimQuiet) &&
                    std::none_of(m_LastPeerAlerts.begin(), m_LastPeerAlerts.end(), [&](const NpcAlert& a) { return a.id == p_Id && a.tension >= c_ChasingTension; });
            };

            // The game with a fight within its reach; the one that runs it, if both have one.
            const auto FightBeside = [&](const NpcState& p_Npc) -> uint8_t {
                bool s_In[2] = { false, false };

                for (const auto& [s_At, s_Whose] : s_Fights)
                    if (Distance(s_At, p_Npc.xf.pos) <= m_Config.fightJoinRange)
                        s_In[s_Whose == NpcOwner_Client ? 1 : 0] = true;

                return s_In[0] && s_In[1] ? OwnerOf(p_Npc.id) : s_In[0] ? uint8_t(NpcOwner_Host) : s_In[1] ? uint8_t(NpcOwner_Client) : NpcOwner_Nobody;
            };

            for (const auto& s_Npc : s_Npcs) {
                if (!s_Npc.Alive() || KnockedOut(s_Npc))
                    continue;

                // Busy in our game (it spotted our 47, it is in a fight, it is looking into something)
                // while the client's game has a reason for it too (it can see the client's 47 and
                // would react to them, or it is after them in their game): it deals with one of the
                // two, the one it is actually facing. It goes to the client if it can't see our 47,
                // or the client is clearly nearer (0.15.0 sync fix 12.6: our claims always won, so a
                // guard fighting the host never saw the client beside it, gun out and trespassing,
                // for 2 minutes; the client was spotted only once the host was dead).
                const bool s_HostTouch = s_Npc.id == m_ContactId && m_LastTick < m_ContactUntil;

                if (!s_HostTouch && Claimed(s_Npc.id)) {
                    const auto s_ChaseIt = m_ClientChasedUntil.find(s_Npc.id);
                    const bool s_ClientChases = s_ChaseIt != m_ClientChasedUntil.end() && s_ChaseIt->second > p_Now;
                    const uint8_t s_ClientHow = SeesClients(s_Npc.id, p_Now);
                    const bool s_ClientSees = s_ClientHow >= Sight_Notices;

                    const float s_ToHost = Distance(s_Local.pos, s_Npc.xf.pos);
                    const float s_ToClient = Distance(m_RemoteAvatarLast.pos, s_Npc.xf.pos);
                    const uint8_t s_Owner = OwnerOf(s_Npc.id);

                    // On an errand here (sick, lured): it goes on here, unless the client is on it, or it
                    // could notice the client up close.
                    const bool s_OurErrand = s_Owner == NpcOwner_Host && !s_ClientChases && OnErrand(s_Npc.id, p_Now) &&
                        (m_Errands[s_Npc.id].sick || (s_ToClient > m_Config.errandNotice && s_ClientHow < Sight_Full));
                    // And one on an errand in the client's game goes on there the same way.
                    const auto s_TheirIt = m_ClientErrandUntil.find(s_Npc.id);

                    if (s_Owner == NpcOwner_Client && s_ClientChases && !m_HitUntil.count(s_Npc.id) && s_TheirIt != m_ClientErrandUntil.end() && s_TheirIt->second > p_Now &&
                        !(PlayerNoticeable(m_LocalState) && s_ToHost <= m_Config.errandNotice) && !(m_EyesWork && SeesOurs(s_Npc.id, p_Now) >= Sight_Full))
                        continue;

                    if ((s_ClientChases || s_ClientSees) && !s_OurErrand) {
                        const uint8_t s_HostHow = SeesOurs(s_Npc.id, p_Now);
                        const bool s_HostSees = s_HostHow != Sight_None;
                        const auto s_HoldIt = m_OwnerChangedAt.find(s_Npc.id);
                        const bool s_Holding = s_HoldIt != m_OwnerChangedAt.end() && p_Now - s_HoldIt->second < m_Config.ownerHoldTime;
                        uint8_t s_Want = s_Owner;

                        // (One that only sees ours while it has noticed theirs: theirs.)
                        if (!s_HostSees || (s_ClientHow >= Sight_Full && s_HostHow <= Sight_Sees))
                            s_Want = NpcOwner_Client;
                        else if (!s_Holding && s_Owner == NpcOwner_Host && s_ToClient + m_Config.sightSwitchMargin < s_ToHost)
                            s_Want = NpcOwner_Client;
                        else if (!s_Holding && s_Owner == NpcOwner_Client && s_ToHost + m_Config.sightSwitchMargin < s_ToClient)
                            s_Want = NpcOwner_Host;

                        if (s_Want == NpcOwner_Client) {
                            // Ours no more: our claim goes, and our game's next reasons for it (a
                            // puppet here still raises events) don't take it back for a while.
                            m_ClaimedUntil.erase(s_Npc.id);
                            m_ClaimYieldedUntil[s_Npc.id] = p_Now + m_Config.ownerHoldTime;
                        }

                        if (s_Want != s_Owner) {
                            s_Changes.push_back({ s_Npc.id, s_Want });
                            ++m_LogCount.sharedClaims;
                            Log(LogLevel::Debug, "npc", "%016llx busy in both games: %s (%.1f m from ours, %.1f m from theirs%s)",
                                static_cast<unsigned long long>(s_Npc.id), s_Want == NpcOwner_Client ? "the client's game runs it" : "ours runs it",
                                s_ToHost, s_ToClient, s_HostSees ? "" : ", it can't see ours");
                        }

                        continue;
                    }
                }

                // Our own 47 is on it: ours.
                if (InContact(s_Npc.id)) {
                    if (OwnerOf(s_Npc.id) != NpcOwner_Host)
                        s_Changes.push_back({ s_Npc.id, NpcOwner_Host });

                    continue;
                }

                // After the client's 47 in the client's game (arresting them, say): the client's
                // game runs it, wherever the players stand. Run here it was a puppet there, frozen
                // halfway through the arrest, and the client's game crashed (seen with both
                // players standing together, when everything else stays with the host).
                if (const auto s_It = m_ClientChasedUntil.find(s_Npc.id); s_It != m_ClientChasedUntil.end() && s_It->second > p_Now && !DoneThere(s_Npc.id)) {
                    if (OwnerOf(s_Npc.id) != NpcOwner_Client)
                        s_Changes.push_back({ s_Npc.id, NpcOwner_Client });

                    continue;
                }

                const float s_ToHost = Distance(s_Local.pos, s_Npc.xf.pos);
                const float s_ToClient = Distance(m_RemoteAvatarLast.pos, s_Npc.xf.pos);
                const uint8_t s_Owner = OwnerOf(s_Npc.id);
                const auto s_HoldIt = m_OwnerChangedAt.find(s_Npc.id);
                const bool s_Holding = s_HoldIt != m_OwnerChangedAt.end() && p_Now - s_HoldIt->second < m_Config.ownerHoldTime;

                // Who it can see (see sightRange), before anything by distance: the game it can
                // see the 47 of runs it, so that 47 can be spotted. Both: the one it minds more
                // (noticed, noticing, only seen); minding both the same, the nearer, the one who
                // has it keeping it unless the other is sightSwitchMargin nearer (and not while it
                // has only just changed hands).
                const uint8_t s_ClientHow = SeesClients(s_Npc.id, p_Now);
                const uint8_t s_HostHow = SeesOurs(s_Npc.id, p_Now);

                // A fight beside it comes before its only seeing someone (see fightJoinRange).
                if (std::max(s_ClientHow, s_HostHow) <= Sight_Sees && s_Npc.tension < c_ChasingTension) {
                    const uint8_t s_In = FightBeside(s_Npc);

                    if (s_In != NpcOwner_Nobody && !OnErrand(s_Npc.id, p_Now)) {
                        m_FightKeep[s_Npc.id] = p_Now + m_Config.fightStay;

                        if (s_In != s_Owner && (s_HoldIt == m_OwnerChangedAt.end() || p_Now - s_HoldIt->second >= m_Config.fightJoinHold)) {
                            s_Changes.push_back({ s_Npc.id, s_In });
                            ++m_LogCount.fightJoins;
                            Log(LogLevel::Debug, "npc", "%s is beside a fight in %s game: it takes part there", Who(s_Npc.id).c_str(), s_In == NpcOwner_Client ? "the client's" : "our");
                        }

                        continue;
                    }

                    // The fight has moved on or is over: where it was a while.
                    if (const auto s_Keep = m_FightKeep.find(s_Npc.id); s_Keep != m_FightKeep.end()) {
                        if (s_Keep->second > p_Now)
                            continue;

                        m_FightKeep.erase(s_Keep);
                    }
                }

                if (s_ClientHow != Sight_None || s_HostHow != Sight_None) {
                    uint8_t s_Want = s_ClientHow > s_HostHow ? NpcOwner_Client : NpcOwner_Host;
                    // (Changed hands a moment ago: not back for a little more or less. For one it has noticed all the way over
                    // one it only sees, it is.)
                    if (s_Want != s_Owner && s_HoldIt != m_OwnerChangedAt.end() && p_Now - s_HoldIt->second < m_Config.fightJoinHold && std::min(s_ClientHow, s_HostHow) != Sight_None &&
                        !(std::max(s_ClientHow, s_HostHow) >= Sight_Full && std::min(s_ClientHow, s_HostHow) <= Sight_Sees))
                        continue;

                    if (s_ClientHow == s_HostHow) {
                        s_Want = s_Owner;

                        if (!s_Holding && s_Owner == NpcOwner_Host && s_ToClient + m_Config.sightSwitchMargin < s_ToHost)
                            s_Want = NpcOwner_Client;
                        else if (!s_Holding && s_Owner == NpcOwner_Client && s_ToHost + m_Config.sightSwitchMargin < s_ToClient)
                            s_Want = NpcOwner_Host;
                    }

                    if (s_Want != s_Owner) {
                        s_Changes.push_back({ s_Npc.id, s_Want });
                        ++m_LogCount.sightClaims;
                    }

                    continue;
                }

                if (s_Npc.tension >= m_Config.ownerBusyTension)
                    continue;

                // Changed hands a moment ago: it stays put a while (see ownerHoldTime).
                if (s_Holding)
                    continue;

                // The client's game took it over for seeing the client's 47 a moment ago: it stays
                // there while the client is still around (see sightStick), not back and forth with
                // every glance away.
                if (const auto s_Keep = m_ClientSightKeep.find(s_Npc.id);
                    s_Owner == NpcOwner_Client && s_Keep != m_ClientSightKeep.end() && s_Keep->second > p_Now && s_ToClient <= m_Config.ownerReleaseRange)
                    continue;

                // The host leads (see ownerHostKeepRange): the client only runs what is near its own
                // 47 and away from the host's, and nearer the client by a margin.
                const bool s_HostKeeps = s_ToHost <= m_Config.ownerHostKeepRange;
                // Right by the client's 47 and clearly nearer it than the host's: the client's,
                // wherever the host is (see ownerNearClaimRange), so it can see the client's 47.
                const bool s_ClientNear = s_ToClient <= m_Config.ownerNearClaimRange && s_ToClient + m_Config.ownerHysteresis < s_ToHost;
                const bool s_ClientStillNear = s_ToClient <= m_Config.ownerNearKeepRange && s_ToClient + 0.5f * m_Config.ownerHysteresis < s_ToHost;

                if (s_Owner == NpcOwner_Host &&
                    (s_ClientNear || (!s_HostKeeps && s_ToClient <= m_Config.ownerClaimRange && s_ToClient + m_Config.ownerHysteresis < s_ToHost)))
                    s_Changes.push_back({ s_Npc.id, NpcOwner_Client });
                else if (s_Owner == NpcOwner_Client &&
                         (s_ToClient > m_Config.ownerReleaseRange || (s_ToHost <= m_Config.ownerHostTakeRange && !s_ClientStillNear)))
                    s_Changes.push_back({ s_Npc.id, NpcOwner_Host });
            }

            {
                float s_Nearest = 1e9f;
                size_t s_Alert = 0;
                Vec3 s_Spot {};
                float s_SpotFrom = 1e9f;
                for (const auto& s_Npc : s_Npcs) {
                    s_Nearest = std::min(s_Nearest, Distance(m_RemoteAvatarLast.pos, s_Npc.xf.pos));
                    s_Alert += s_Npc.tension >= 4 ? 1 : 0;

                    // A calm NPC some way from our player, past ownerHostKeepRange (where a partner
                    // standing there would take it and those around it over): for the in-game test.
                    const float s_Want = m_Config.ownerHostKeepRange + 15.f;

                    if (const float s_D = Distance(s_Local.pos, s_Npc.xf.pos); s_Npc.Alive() && s_Npc.tension < 4 && s_D > m_Config.ownerHostKeepRange + 5.f &&
                        std::abs(s_D - s_Want) < std::abs(s_SpotFrom - s_Want)) {
                        s_Spot = s_Npc.xf.pos;
                        s_SpotFrom = s_D;
                    }
                }
                char s_Text[220];
                std::snprintf(s_Text, sizeof(s_Text), "%zu npcs, %zu alert, nearest to partner %.1f m, partner at %.1f %.1f %.1f, %zu changes, spot %.1f %.1f %.1f",
                    s_Npcs.size(), s_Alert, s_Nearest, m_RemoteAvatarLast.pos.x, m_RemoteAvatarLast.pos.y, m_RemoteAvatarLast.pos.z,
                    s_Changes.size(), s_Spot.x, s_Spot.y, s_Spot.z);
                m_OwnerCheck = s_Text;
            }

            for (size_t i = 0; i < s_Changes.size(); i += kMaxOwnershipsPerMsg) {
                MsgNpcOwners s_Msg;
                s_Msg.epoch = m_Epoch;
                s_Msg.owners.assign(s_Changes.begin() + i, s_Changes.begin() + std::min(s_Changes.size(), i + kMaxOwnershipsPerMsg));
                m_Conn->SendReliable(MsgType::NpcOwners, Encode(s_Msg));
            }

            SetOwners(s_Changes);

            // The whole list now and then: the client keeps only what differs from its own.
            if (p_Now >= m_NextOwnerRefresh) {
                m_NextOwnerRefresh = p_Now + m_Config.ownerRefreshInterval;
                std::vector<NpcOwnership> s_All;
                s_All.reserve(s_Npcs.size());

                for (const auto& s_Npc : s_Npcs)
                    s_All.push_back({ s_Npc.id, OwnerOf(s_Npc.id) });

                for (size_t i = 0; i < s_All.size(); i += kMaxOwnershipsPerMsg) {
                    MsgNpcOwners s_Msg;
                    s_Msg.epoch = m_Epoch;
                    s_Msg.owners.assign(s_All.begin() + i, s_All.begin() + std::min(s_All.size(), i + kMaxOwnershipsPerMsg));
                    m_Conn->SendReliable(MsgType::NpcOwners, Encode(s_Msg));
                }
            }
        }
        else
            ReconcilePuppets(); // NPCs that appeared or died since
    }

    SendNpcSnapshot(p_Now);
    SendNpcPoses(p_Now);
    UpdatePuppets(p_Now);
}

// The NPCs we run, to the partner: those that moved, and every one now and then. Those far
// from the partner (who only sees them from afar) a quarter as often.
void Session::SendNpcSnapshot(double p_Now) {
    // (Due in a moment, and the NPCs were just listed for something else: now, and not listed again for it.)
    if (p_Now < m_NextNpcSend - (m_NpcCacheValid ? c_ListAhead : 0.0))
        return;

    m_NextNpcSend = std::max(m_NextNpcSend + m_Config.npcInterval * RateScale(), p_Now);

    MsgNpcSnapshot s_Snapshot;
    s_Snapshot.epoch = m_Epoch;
    s_Snapshot.tick = ++m_NpcTick;
    s_Snapshot.stamp = Stamp(p_Now);

    const auto s_SendChunk = [&] {
        if (!s_Snapshot.npcs.empty()) {
            // Noted, so that one lost on its way goes again (see TakeFates): an NPC that stopped there
            // is not heard of for two seconds otherwise.
            auto& s_Note = m_SnapshotNotes[++m_SnapshotCount % m_SnapshotNotes.size()];
            s_Note.count = m_SnapshotCount;
            s_Note.ids.clear();

            for (const auto& s_Npc : s_Snapshot.npcs) {
                s_Note.ids.push_back(s_Npc.id);
                m_NpcSent[s_Npc.id].in = m_SnapshotCount;
            }

            m_Conn->SendUnreliable(MsgType::NpcSnapshot, Encode(s_Snapshot), { Tag_Snapshot, m_SnapshotCount });
            ++m_LogCount.snapshotsOut;
            m_LogCount.npcsOut += static_cast<uint32_t>(s_Snapshot.npcs.size());
        }

        s_Snapshot.npcs.clear();
    };

    for (const auto& s_Npc : Npcs()) {
        if (!s_Npc.Alive() || KnockedOut(s_Npc) || OwnerOf(s_Npc.id) != MyOwner())
            continue;

        auto s_Sent = m_NpcSent.find(s_Npc.id);
        const bool s_RefreshDue = s_Sent == m_NpcSent.end() || p_Now - s_Sent->second.time >= c_NpcRefreshInterval;

        if (!s_RefreshDue && Distance(s_Sent->second.xf.pos, s_Npc.xf.pos) < m_Config.npcMoveThreshold &&
            AngleBetween(s_Sent->second.xf.rot, s_Npc.xf.rot) < c_NpcTurnThreshold)
            continue;

        if (!s_RefreshDue && m_HaveRemoteAvatar && Distance(m_RemoteAvatarLast.pos, s_Npc.xf.pos) > m_Config.npcFarRange &&
            (m_NpcTick + static_cast<uint32_t>(s_Npc.id)) % 4 != 0)
            continue;

        m_NpcSent[s_Npc.id] = { s_Npc.xf, p_Now };
        s_Snapshot.npcs.push_back(s_Npc);

        if (s_Snapshot.npcs.size() == kMaxNpcsPerSnapshot)
            s_SendChunk();
    }

    s_SendChunk();
}

// Skeleton poses of the NPCs we run that are near the partner, so they animate there too.
// Without one a puppet walks on its own legs (the orders it had when it became a puppet):
// standing still while placed along a path it slid, walking while held in place it walked on
// the spot ("moonwalking"). So every NPC near the partner gets them: the nearest at the full
// rate, those further a half or a third of it, and only the bones that changed (a whole pose
// every couple of seconds). One a little past the edge stays in a while, so an NPC there
// doesn't flick between its pose and its own legs.
void Session::SendNpcPoses(double p_Now) {
    if (!m_HaveRemoteAvatar)
        return;

    const double s_Round = m_Config.npcPoseInterval * RateScale();

    // Who they are.
    if (p_Now >= m_NextNpcPoseSend - (m_NpcCacheValid ? c_ListAhead : 0.0)) {
        // (Who is near changes slowly: never more than a dozen times a second.)
        m_NextNpcPoseSend = std::max(m_NextNpcPoseSend + std::max(s_Round, 1.0 / 12.0), p_Now);
        std::vector<std::pair<float, uint64_t>> s_Near;
        std::unordered_map<uint64_t, double> s_Before;

        for (const auto& s_Turn : m_PoseTurns)
            s_Before[s_Turn.id] = s_Turn.nextAt;

        for (const auto& s_Npc : Npcs()) {
            if (!s_Npc.Alive() || KnockedOut(s_Npc) || OwnerOf(s_Npc.id) != MyOwner())
                continue;

            const bool s_Had = s_Before.count(s_Npc.id) != 0;
            const float s_D = Distance(m_RemoteAvatarLast.pos, s_Npc.xf.pos);

            if (s_D < m_Config.npcPoseRange + (s_Had ? 5.f : 0.f))
                s_Near.emplace_back(s_Had ? std::max(0.f, s_D - 3.f) : s_D, s_Npc.id);
        }

        std::sort(s_Near.begin(), s_Near.end());
        const size_t s_Max = m_Congested ? std::max<size_t>(4, m_Config.npcPoseMax / 3) : m_Config.npcPoseMax;

        if (s_Near.size() > s_Max)
            s_Near.resize(s_Max);

        m_PoseIds.clear();
        m_PoseTurns.clear();

        for (size_t i = 0; i < s_Near.size(); ++i) {
            const auto [s_D, s_Id] = s_Near[i];
            double s_Every = s_Round * (s_D < m_Config.npcPoseNear && i < m_Config.npcPoseFullRate ? 1 : s_D < m_Config.npcPoseMid ? 2 : 3);

            if (m_Congested)
                s_Every *= 2;

            // Each in its own moment of the round.
            const auto s_Old = s_Before.find(s_Id);
            const double s_Place = static_cast<double>((s_Id * 0x9E3779B97F4A7C15ull) >> 40) / static_cast<double>(1u << 24);
            m_PoseTurns.push_back({ s_Id, s_Every, s_Old != s_Before.end() ? std::min(s_Old->second, p_Now + s_Every) : p_Now + s_Place * std::min(s_Every, 0.05) });
            m_PoseIds.push_back(s_Id);
        }

        m_World.WatchNpcPoses(m_PoseIds);
    }

    // Only so many whole ones: all at once they overflowed what goes out in a frame, and the same NPCs lost
    // theirs every time.
    const double s_Whole = m_Congested ? 2.0 : m_Config.npcPoseFullBudget;
    m_FullPoses = std::min(s_Whole, m_FullPoses + std::clamp(p_Now - m_FullPosesAt, 0.0, 1.0) * s_Whole / s_Round);
    m_FullPosesAt = p_Now;
    m_NpcPoseSend.epoch = m_Epoch;
    m_NpcPoseSend.stamp = Stamp(p_Now);

    for (auto& s_Turn : m_PoseTurns) {
        if (p_Now < s_Turn.nextAt)
            continue;

        // (From when it was due: counted from this frame, every turn came a frame late.)
        s_Turn.nextAt = std::max(s_Turn.nextAt + s_Turn.every, p_Now + s_Turn.every * 0.25);
        const uint64_t s_Id = s_Turn.id;

        if (!m_World.GetNpcPose(s_Id, m_NpcPoseRead) || m_NpcPoseRead.rotations.empty() ||
            m_NpcPoseRead.rotations.size() > kMaxPoseBones)
            continue;

        auto& s_Last = m_PoseSent[s_Id];
        const size_t s_Count = m_NpcPoseRead.rotations.size();
        // A whole pose when the partner may not have one (new, silent a while), else now and
        // then. One that needs its first waits its turn; one due a refresh sends its changes meanwhile.
        const bool s_Needs = s_Last.pose.rotations.size() != s_Count || p_Now - s_Last.time > c_PoseHold * 0.5;
        const bool s_Full = (s_Needs || p_Now - s_Last.fullAt >= m_Config.npcPoseFullEvery) && m_FullPoses >= 1.0;

        if (s_Needs && !s_Full) {
            s_Turn.nextAt = p_Now; // the next frame, if there is room by then
            continue;
        }

        m_NpcPoseSend.id = s_Id;
        m_NpcPoseSend.full = s_Full;
        m_NpcPoseSend.boneCount = static_cast<uint16_t>(s_Count);
        m_NpcPoseSend.rootPos = m_NpcPoseRead.rootPos;
        m_NpcPoseSend.pelvisPos = m_NpcPoseRead.pelvisPos;
        m_NpcPoseSend.rotations.clear();
        m_NpcPoseSend.changed.assign(s_Full ? 0 : (s_Count + 7) / 8, 0);

        // What the partner will have of it (s_Last.pose), so what isn't sent is measured against that.
        s_Last.pose.rotations.resize(s_Count);

        if (s_Full) {
            for (size_t b = 0; b < s_Count; ++b)
                m_NpcPoseSend.rotations.push_back(s_Last.pose.rotations[b] = UnpackQuat(PackQuat(m_NpcPoseRead.rotations[b])));
        }
        else if (ChangedBones(m_NpcPoseRead.rotations.data(), s_Last.pose.rotations.data(), s_Count, c_NpcPoseSame, m_NpcPoseSend.changed.data())) {
            for (size_t b = 0; b < s_Count; ++b)
                if (m_NpcPoseSend.changed[b / 8] & (1u << (b % 8)))
                    m_NpcPoseSend.rotations.push_back(s_Last.pose.rotations[b] = UnpackQuat(PackQuat(m_NpcPoseRead.rotations[b])));
        }

        // Standing still: not again for a while (it holds its last pose there meanwhile).
        if (!s_Full && m_NpcPoseSend.rotations.empty() && Distance(s_Last.pose.rootPos, m_NpcPoseRead.rootPos) < 0.01f &&
            Distance(s_Last.pose.pelvisPos, m_NpcPoseRead.pelvisPos) < 0.01f && p_Now - s_Last.time < c_PoseHold * 0.3)
            continue;

        s_Last.pose.rootPos = m_NpcPoseRead.rootPos;
        s_Last.pose.pelvisPos = m_NpcPoseRead.pelvisPos;
        s_Last.time = p_Now;

        if (s_Full) {
            s_Last.fullAt = p_Now;
            m_FullPoses -= 1.0;
        }

        auto& s_Note = m_PoseNotes[++m_PoseCount % m_PoseNotes.size()];
        s_Note.count = m_PoseCount;
        s_Note.id = s_Id;
        s_Note.full = s_Full;
        std::copy(m_NpcPoseSend.changed.begin(), m_NpcPoseSend.changed.end(), s_Note.changed.begin());

        m_Conn->SendUnreliable(MsgType::NpcPose, Encode(m_NpcPoseSend), { Tag_NpcPose, m_PoseCount });
        ++m_LogCount.posesOut;
        m_LogCount.posesFullOut += s_Full ? 1 : 0;
        m_LogCount.poseBonesOut += static_cast<uint32_t>(m_NpcPoseSend.rotations.size());
    }
}

// Our own skeleton, on one the partner has.
void Session::SendOwnPose(double p_Now, uint32_t p_Stamp) {
    if (!m_World.GetLocalPose(m_OwnPoseRead))
        return;

    const size_t s_Count = m_OwnPoseRead.rotations.size();

    if (s_Count > kMaxPoseBones)
        return;

    const uint64_t s_Number = ++m_OwnPoseCount;
    const KnownPose* s_Base = nullptr;

    if (m_OwnPoseArrived && s_Number - m_OwnPoseArrived < c_KnownPoses * 3 / 4) {
        const auto& s_Known = m_OwnPoses[m_OwnPoseArrived % c_KnownPoses];

        if (s_Known.count == m_OwnPoseArrived && s_Known.pose.rotations.size() == s_Count)
            s_Base = &s_Known;
    }

    // (Whole now and then all the same: whatever may have gone wrong is over within two seconds.)
    m_OwnPoseSend.full = !s_Base || p_Now - m_OwnPoseFullAt >= c_OwnPoseFullEvery;

    if (m_OwnPoseSend.full)
        m_OwnPoseFullAt = p_Now;

    m_OwnPoseSend.epoch = m_Epoch;
    m_OwnPoseSend.stamp = p_Stamp;
    m_OwnPoseSend.number = static_cast<uint8_t>(s_Number);
    m_OwnPoseSend.base = s_Base ? static_cast<uint8_t>(m_OwnPoseArrived) : 0;
    Pose& s_Out = m_OwnPoseSend.pose;
    s_Out.rootPos = m_OwnPoseRead.rootPos;
    s_Out.pelvisPos = m_OwnPoseRead.pelvisPos;
    m_OwnPoseSend.changed.assign(m_OwnPoseSend.full ? 0 : (s_Count + 7) / 8, 0);

    if (m_OwnPoseSend.full)
        s_Out.rotations = m_OwnPoseRead.rotations;
    else {
        s_Out.rotations = s_Base->pose.rotations;
        ChangedBones(m_OwnPoseRead.rotations.data(), s_Base->pose.rotations.data(), s_Count, c_OwnPoseSame, m_OwnPoseSend.changed.data());
    }

    for (size_t b = 0; b < s_Count; ++b)
        if (m_OwnPoseSend.full || (m_OwnPoseSend.changed[b / 8] & (1u << (b % 8))))
            s_Out.rotations[b] = UnpackQuat(PackQuat(m_OwnPoseRead.rotations[b]));

    auto& s_Mine = m_OwnPoses[s_Number % c_KnownPoses];
    s_Mine.count = s_Number;
    s_Mine.pose = s_Out;
    m_Conn->SendUnreliable(MsgType::PoseDelta, Encode(m_OwnPoseSend), { Tag_OwnPose, s_Number });
}

void Session::TakeFates() {
    if (!m_Conn)
        return;

    for (const MsgTag& s_Tag : m_Conn->TakeArrived())
        if (s_Tag.kind == Tag_OwnPose)
            m_OwnPoseArrived = std::max(m_OwnPoseArrived, s_Tag.value);

    for (const MsgTag& s_Tag : m_Conn->TakeLost()) {
        if (s_Tag.kind == Tag_NpcPose) {
            const auto& s_Note = m_PoseNotes[s_Tag.value % m_PoseNotes.size()];
            const auto s_Sent = m_PoseSent.find(s_Note.id);

            if (s_Note.count != s_Tag.value || s_Sent == m_PoseSent.end())
                continue;

            ++m_LogCount.posesLost;

            // The bones it carried are not as we thought there: with the next one again.
            if (s_Note.full)
                s_Sent->second.time = -100.0;
            else
                for (size_t b = 0; b < s_Sent->second.pose.rotations.size(); ++b)
                    if (s_Note.changed[b / 8] & (1u << (b % 8)))
                        s_Sent->second.pose.rotations[b] = { 0.f, 0.f, 0.f, 0.f };
        }
        else if (s_Tag.kind == Tag_Snapshot) {
            const auto& s_Note = m_SnapshotNotes[s_Tag.value % m_SnapshotNotes.size()];

            if (s_Note.count != s_Tag.value)
                continue;

            // Those not told of again since.
            for (const uint64_t s_Id : s_Note.ids)
                if (const auto s_Sent = m_NpcSent.find(s_Id); s_Sent != m_NpcSent.end() && s_Sent->second.in == s_Tag.value)
                    s_Sent->second.time = -100.0;
        }
    }
}

void Session::PlayPair(SnapshotBuffer& p_Xf, PoseBuffer& p_Pose) {
    if (!m_Config.adaptiveDelay)
        return;

    const double s_Delay = std::max(p_Xf.Wanted(m_Config.interpolationMin, m_Config.interpolationMax),
        p_Pose.Empty() ? 0.0 : p_Pose.Wanted(m_Config.interpolationMin, m_Config.interpolationMax));
    p_Xf.Retarget(s_Delay);
    p_Pose.Retarget(s_Delay);
}

// Every frame: the partner's NPCs where and how they are there (a moment ago, played back smoothly).
void Session::UpdatePuppets(double p_Now) {
    Transform s_Local;
    const bool s_HaveLocal = m_World.GetLocalAvatar(s_Local);
    ++m_PuppetFrame;

    // (Every half second or so, logging or not: it also finds puppets that won't stay put.)
    if (m_PuppetFrame % 30 == 0)
        MeasurePuppetDrift();

    for (auto& [s_Id, s_Puppet] : m_Puppets) {
        // The partner's takedown victim is placed by that stream (see UpdateAvatar).
        if (s_Id == m_VictimId || !m_Puppeted.count(s_Id))
            continue;

        PlayPair(s_Puppet.xf, s_Puppet.pose);
        Transform s_Xf;

        if (!s_Puppet.xf.Sample(p_Now, s_Xf))
            continue;

        // Every frame within sight: a puppet's legs keep its last orders, so left alone for a frame
        // it walked off its path and was put back the next (placed every other frame, far ones
        // shook). Only those far beyond sight every other frame.
        // Just handed over: there over a moment (see handOverBlend).
        if (s_Puppet.fromAt >= 0.0) {
            const double s_K = m_Config.handOverBlend > 0.0 ? (p_Now - s_Puppet.fromAt) / m_Config.handOverBlend : 1.0;

            if (s_K >= 1.0 || Distance(s_Puppet.from.pos, s_Xf.pos) > m_Config.handOverBlendMax)
                s_Puppet.fromAt = -1.0;
            else {
                const float k = static_cast<float>(std::max(0.0, s_K));
                s_Xf = Lerp(s_Puppet.from, s_Xf, k * k * (3.f - 2.f * k));
            }
        }

        const bool s_Near = !s_HaveLocal || Distance(s_Local.pos, s_Xf.pos) < m_Config.puppetNearRange;

        if (s_Near || (m_PuppetFrame + static_cast<uint32_t>(s_Id)) % 2 == 0) {
            m_World.SetNpcTransform(s_Id, s_Xf);
            s_Puppet.placed = s_Xf;
            s_Puppet.hasPlaced = true;
        }

        if (p_Now - s_Puppet.lastPose < c_PoseHold && s_Puppet.pose.Sample(p_Now, m_NpcPoseScratch)) {
            m_World.ShowNpcPose(s_Id, m_NpcPoseScratch);
            s_Puppet.posed = true;
        }
        else if (s_Puppet.posed) {
            m_World.ClearNpcPose(s_Id);
            s_Puppet.posed = false;
        }
    }
}

// Every 10 s while together (5 s after it starts): where our game has each NPC it lists, so the
// partner's game can measure how far apart the two are (see FinishNpcCheck).
void Session::SendNpcCheck(double p_Now) {
    // The partner's last check, a part of it lost: done with what came (their positions are a
    // second old by now; any later and walking NPCs would look out of place).
    if (m_CheckIn.open && p_Now - m_CheckIn.startedAt > 1.0)
        FinishNpcCheck(p_Now);

    if (!IsSynced()) {
        m_NextNpcCheck = p_Now + 5.0;
        m_CheckOut.clear();
        return;
    }

    // Its parts one a frame: together with everything else they were more than goes out at once.
    if (!m_CheckOut.empty()) {
        m_Conn->SendUnreliable(MsgType::NpcCheck, std::move(m_CheckOut.front()));
        m_CheckOut.pop_front();
    }

    if (p_Now < m_NextNpcCheck)
        return;

    m_NextNpcCheck = p_Now + 10.0;
    const auto& s_Npcs = Npcs();
    MsgNpcCheck s_Msg;
    s_Msg.epoch = m_Epoch;
    s_Msg.round = ++m_NpcCheckRound;
    s_Msg.total = static_cast<uint16_t>(std::min<size_t>(s_Npcs.size(), 65535));
    s_Msg.parts = static_cast<uint8_t>(std::min<size_t>((s_Npcs.size() + kMaxNpcChecksPerMsg - 1) / kMaxNpcChecksPerMsg, 255));

    if (s_Msg.parts == 0)
        s_Msg.parts = 1;

    for (size_t i = 0; i < s_Msg.parts; ++i) {
        s_Msg.part = static_cast<uint8_t>(i);
        s_Msg.npcs.clear();

        for (size_t j = i * kMaxNpcChecksPerMsg; j < std::min(s_Npcs.size(), (i + 1) * kMaxNpcChecksPerMsg); ++j) {
            const auto& s_Npc = s_Npcs[j];
            NpcCheckEntry s_Entry;
            s_Entry.id = s_Npc.id;
            s_Entry.pos = DrawnAt(s_Npc);
            s_Entry.flags = static_cast<uint8_t>((s_Npc.Alive() ? NpcCheck_Alive : 0) | (KnockedOut(s_Npc) ? NpcCheck_Pacified : 0) |
                (OwnerOf(s_Npc.id) == MyOwner() ? NpcCheck_SenderRuns : 0) | (m_Puppeted.count(s_Npc.id) ? NpcCheck_Puppet : 0) |
                (m_BodyAway.count(s_Npc.id) ? NpcCheck_BodyAway : 0) | (m_World.IsTarget(s_Npc.id) ? NpcCheck_Target : 0));
            s_Msg.npcs.push_back(s_Entry);
        }

        m_CheckOut.push_back(Encode(s_Msg));
    }
}

void Session::OnNpcCheck(const MsgNpcCheck& p_Msg, double p_Now) {
    // A new round: the last one is done with whatever of it arrived.
    if (m_CheckIn.open && p_Msg.round != m_CheckIn.round)
        FinishNpcCheck(p_Now);

    if (!m_CheckIn.open) {
        if (p_Msg.round == m_CheckDone)
            return; // a part of a check already done (it came late)

        m_CheckIn = {};
        m_CheckIn.open = true;
        m_CheckIn.round = p_Msg.round;
        m_CheckIn.parts = p_Msg.parts;
        m_CheckIn.startedAt = p_Now;
    }

    ++m_CheckIn.got;
    m_CheckIn.npcs.insert(m_CheckIn.npcs.end(), p_Msg.npcs.begin(), p_Msg.npcs.end());

    if (m_CheckIn.got >= m_CheckIn.parts)
        FinishNpcCheck(p_Now);
}

// The partner's positions against ours. Played-back puppets lag their owner by the playback delay
// and the trip, so a walking NPC is a few tenths of a metre apart even when all is well: 1 m is
// "the same place". Over 5 m is out of sync, and the worst are logged with what each game does
// with them, which says why.
void Session::FinishNpcCheck(double p_Now) {
    if (!m_CheckIn.open)
        return;

    m_CheckIn.open = false;
    m_CheckDone = m_CheckIn.round;
    NpcSyncReport r;
    r.at = p_Now;
    r.complete = m_CheckIn.got >= m_CheckIn.parts;

    std::unordered_map<uint64_t, const NpcState*> s_Ours;

    for (const auto& s_Npc : Npcs())
        s_Ours[s_Npc.id] = &s_Npc;

    struct Off {
        float distance;
        uint64_t id;
        std::string why;
    };
    std::vector<Off> s_Worst;
    std::unordered_set<uint64_t> s_Seen;
    const std::unordered_map<uint64_t, int> s_PrevDownSeen = std::move(m_CheckDownSeen);
    std::unordered_map<uint64_t, int> s_DownSeen;

    for (const auto& s_Theirs : m_CheckIn.npcs) {
        s_Seen.insert(s_Theirs.id);
        const auto s_It = s_Ours.find(s_Theirs.id);

        if (s_It == s_Ours.end()) {
            ++r.onlyTheirs;
            continue;
        }

        const NpcState& s_Mine = *s_It->second;
        const bool s_TheirsUp = (s_Theirs.flags & NpcCheck_Alive) && !(s_Theirs.flags & NpcCheck_Pacified);
        const bool s_MineUp = s_Mine.Alive() && !KnockedOut(s_Mine);

        // Dead or knocked out in the game that runs it (or already told us so), and not as far down
        // here: a death or knock-out that didn't take here, or never came. Put down again after two
        // checks running (see checkKillRounds). Dead there and knocked out here counts too: a body
        // knocked out here that is dead there (they killed it) is no help to anyone.
        {
            const bool s_TheirsDead = !(s_Theirs.flags & NpcCheck_Alive);
            const bool s_TheirsKo = !s_TheirsDead && (s_Theirs.flags & NpcCheck_Pacified);
            const bool s_NeedKill = s_TheirsDead && s_Mine.Alive();
            const bool s_NeedKo = s_TheirsKo && s_MineUp;
            const bool s_TheyRun = (s_Theirs.flags & NpcCheck_SenderRuns) && OwnerOf(s_Theirs.id) != MyOwner();
            const bool s_Told = s_NeedKill ? (m_KillApplied.count(s_Theirs.id) || m_HostDead.count(s_Theirs.id)) :
                s_NeedKo && m_KnownDown.count(s_Theirs.id) != 0;

            if ((s_NeedKill || s_NeedKo) && (s_TheyRun || s_Told)) {
                const int s_Checks = (s_PrevDownSeen.count(s_Theirs.id) ? s_PrevDownSeen.at(s_Theirs.id) : 0) + 1;
                s_DownSeen[s_Theirs.id] = s_Checks;

                if (s_Checks >= 2) {
                    s_DownSeen[s_Theirs.id] = 0;
                    PutDownForCheck(s_Theirs.id, s_NeedKo, p_Now);
                }
            }
        }

        if (s_TheirsUp != s_MineUp) {
            ++r.lifeDiffers;
            continue;
        }

        ++r.compared;
        const float s_D = Distance(DrawnAt(s_Mine), s_Theirs.pos);

        if (s_D < 1.f) {
            ++r.same;
            continue;
        }

        if (s_D <= 5.f)
            ++r.fewMetres;
        else
            ++r.outOfPlace;

        // Why: who runs it, and what the other game does with it.
        std::string s_Why;

        if (!s_TheirsUp)
            s_Why = "a body";
        else if (s_Theirs.flags & NpcCheck_SenderRuns)
            s_Why = std::string("partner runs it; here ") +
                (m_BodyAway.count(s_Theirs.id) ? "a puppet, its body off its placings (drawn where put)" : m_Puppeted.count(s_Theirs.id) ? "a puppet" : Unfollowing(s_Theirs.id) ? "let go: it didn't stay where it was put, our AI runs it a while" :
                Streaming(s_Theirs.id) ? "positions arriving, not a puppet yet" :
                                                    InContact(s_Theirs.id) ? "our 47 is on it" : "no positions, our AI runs it");
        else
            s_Why = std::string("we run it; there ") + ((s_Theirs.flags & NpcCheck_BodyAway) ? "a puppet, its body off its placings (drawn where put)" :
                (s_Theirs.flags & NpcCheck_Puppet) ? "a puppet" : "not a puppet, their AI runs it");

        s_Worst.push_back({ s_D, s_Theirs.id, s_Why });
    }

    m_CheckDownSeen = std::move(s_DownSeen);

    for (const auto& [s_Id, s_Npc] : s_Ours)
        r.onlyOurs += s_Seen.count(s_Id) ? 0 : 1;

    std::sort(s_Worst.begin(), s_Worst.end(), [](const Off& a, const Off& b) { return a.distance > b.distance; });

    for (size_t i = 0; i < std::min<size_t>(s_Worst.size(), 6); ++i) {
        char s_Line[48];
        std::snprintf(s_Line, sizeof(s_Line), " %.1f m (", s_Worst[i].distance);
        r.worst += (i ? "; " : "") + Who(s_Worst[i].id) + s_Line + s_Worst[i].why + ")";
    }

    // The mission's targets, each told every check: where it is in both games, and what each game
    // does with it. ("Player 2 didn't see Tamara Vidal" couldn't be told from the logs: no NPC had a
    // name in them. 0.15.0 sync fix 12.12.) And which NPCs are in one game only.
    bool s_TargetOff = false;
    {
        std::unordered_map<uint64_t, const NpcCheckEntry*> s_Theirs;
        std::vector<uint64_t> s_Ids;

        for (const auto& s_Entry : m_CheckIn.npcs) {
            s_Theirs[s_Entry.id] = &s_Entry;

            if (m_World.IsTarget(s_Entry.id) || (s_Entry.flags & NpcCheck_Target))
                s_Ids.push_back(s_Entry.id);
        }

        for (const auto& [s_Id, s_Npc] : s_Ours)
            if (!s_Theirs.count(s_Id) && m_World.IsTarget(s_Id))
                s_Ids.push_back(s_Id);

        std::sort(s_Ids.begin(), s_Ids.end());

        for (const uint64_t s_Id : s_Ids) {
            const auto s_Mine = s_Ours.find(s_Id);
            const auto s_There = s_Theirs.find(s_Id);
            const bool s_Here = s_Mine != s_Ours.end(), s_ThereToo = s_There != s_Theirs.end();
            const bool s_Runs = OwnerOf(s_Id) == MyOwner();
            const char* s_Role = !s_Here ? "" : s_Runs ? "we run it" : m_BodyAway.count(s_Id) ? "here a puppet, its body off its placings (drawn where put)" :
                m_Puppeted.count(s_Id) ? "here a puppet" :
                Unfollowing(s_Id) ? "here let go: it didn't stay where it was put, our AI runs it a while" :
                HoldsHere(s_Id) ? "here our 47 is on it" : "here our AI runs it";
            std::string s_Where;

            if (!s_ThereToo) {
                s_Where = "only in our game (not in the mission in the partner's)";
                s_TargetOff = true;
            } else if (!s_Here) {
                s_Where = "only in the partner's game (not in the mission here)";
                s_TargetOff = true;
            } else {
                const bool s_TheirsUp = (s_There->second->flags & NpcCheck_Alive) && !(s_There->second->flags & NpcCheck_Pacified);
                const bool s_MineUp = s_Mine->second->Alive() && !KnockedOut(*s_Mine->second);
                const float s_D = Distance(DrawnAt(*s_Mine->second), s_There->second->pos);
                char s_Buf[64];

                if (s_TheirsUp != s_MineUp)
                    std::snprintf(s_Buf, sizeof(s_Buf), "%s here, %s there", s_MineUp ? "up" : "down", s_TheirsUp ? "up" : "down");
                else
                    std::snprintf(s_Buf, sizeof(s_Buf), s_D < 1.f ? "in the same place" : "%.1f m apart", s_D);

                s_Where = s_Buf;
                s_TargetOff = s_TargetOff || s_TheirsUp != s_MineUp || s_D > 5.f;
            }

            // A target in one game only: some missions choose theirs while they run (Patient Zero's
            // infected, Freelancer's suspects), each game on its own.
            if (s_Here && s_ThereToo && s_Mine->second->Alive() && m_World.IsTarget(s_Id) != ((s_There->second->flags & NpcCheck_Target) != 0)) {
                s_Where += m_World.IsTarget(s_Id) ? ", a target only in our game" : ", a target only in the partner's game";
                s_TargetOff = true;

                if (!m_World.IsTarget(s_Id) && ++m_TargetDiffers[s_Id] == 3) {
                    const std::string s_Name = m_World.NpcName(s_Id);
                    m_World.Notify((s_Name.empty() ? std::string("Someone") : s_Name) + " is a target in your partner's game but not in yours: this mission chose different targets.");
                }
            }
            else
                m_TargetDiffers.erase(s_Id);

            r.targets += (r.targets.empty() ? "" : "; ") + Who(s_Id) + ": " + s_Where + (*s_Role ? std::string(", ") + s_Role : "");
        }

        // Up to 4 of each that are in one game only, named.
        std::string s_One;
        size_t s_Told = 0;

        for (const auto& s_Entry : m_CheckIn.npcs)
            if (!s_Ours.count(s_Entry.id) && s_Told++ < 4)
                s_One += (s_One.empty() ? "" : ", ") + Who(s_Entry.id) + " only in the partner's game";

        s_Told = 0;

        for (const auto& [s_Id, s_Npc] : s_Ours)
            if (!s_Theirs.count(s_Id) && s_Told++ < 4)
                s_One += (s_One.empty() ? "" : ", ") + Who(s_Id) + " only in ours";

        r.oneGameOnly = s_One;
    }

    m_LastCheck = r;
    const LogLevel s_Level = r.outOfPlace > 0 ? LogLevel::Info : LogLevel::Debug;
    Log(s_Level, "check",
        "sync check: %zu NPCs in both games: %zu in the same place, %zu 1-5 m apart, %zu over 5 m; %zu only in the partner's game, "
        "%zu only in ours, %zu alive in one and down in the other%s%s%s",
        r.compared, r.same, r.fewMetres, r.outOfPlace, r.onlyTheirs, r.onlyOurs, r.lifeDiffers, r.complete ? "" : " (part of the check was lost)",
        r.worst.empty() ? "" : ". Worst: ", r.worst.c_str());

    if (!r.oneGameOnly.empty())
        Log(s_Level, "check", "in one game only: %s", r.oneGameOnly.c_str());

    if (!r.targets.empty())
        Log(s_TargetOff ? LogLevel::Info : LogLevel::Debug, "check", "targets: %s", r.targets.c_str());

    // The whole list, for chasing one NPC (trace only: a few hundred lines).
    if (m_World.LogEnabled(LogLevel::Trace))
        for (const auto& s_Off : s_Worst)
            Log(LogLevel::Trace, "check", "%016llx %.2f m apart (%s)", static_cast<unsigned long long>(s_Off.id), s_Off.distance, s_Off.why.c_str());
}

// How far each puppet got from where we last put it, in this tick's NPC list (taken before this
// frame's placing). The game keeps a puppet's legs going on its last orders: this says how much.
void Session::MeasurePuppetDrift() {
    for (const auto& s_Npc : Npcs()) {
        const auto s_It = m_Puppets.find(s_Npc.id);

        if (s_It == m_Puppets.end() || !s_It->second.hasPlaced || !m_Puppeted.count(s_Npc.id))
            continue;

        const float s_Drift = Distance(s_Npc.xf.pos, s_It->second.placed.pos);

        // Just handed over: its first placings haven't taken yet (see unfollowGrace).
        if (const auto s_At = m_PuppetedAt.find(s_Npc.id); s_At != m_PuppetedAt.end() && m_TickNow - s_At->second < m_Config.unfollowGrace) {
            s_It->second.offPlace = 0;
            continue;
        }

        m_LogCount.driftSum += s_Drift;
        ++m_LogCount.driftCount;
        m_LogCount.driftMax = std::max(m_LogCount.driftMax, s_Drift);

        // Far from where it was put, check after check (seen in game: one went 30 m off while
        // placed every frame, then came back): the game moves it itself. Its own AI runs a while.
        s_It->second.offPlace = s_Drift > m_Config.unfollowDrift ? s_It->second.offPlace + 1 : 0;

        // Kept a puppet (see letGoDrifters): told once when its body goes off, and when it is back.
        if (!m_Config.letGoDrifters) {
            if (const auto s_Away = m_BodyAway.find(s_Npc.id); s_Away != m_BodyAway.end()) {
                s_Away->second.drift = s_Drift;
                s_Away->second.backChecks = s_Drift < 1.f ? s_Away->second.backChecks + 1 : 0;

                if (s_Away->second.backChecks >= 3) {
                    Log(LogLevel::Info, "npc", "%s: its body stands where it is put again (it was off for %.0f s)", Who(s_Npc.id).c_str(),
                        m_TickNow - s_Away->second.since);
                    m_BodyAway.erase(s_Away);
                }
            }
            else if (s_It->second.offPlace >= 3) {
                m_BodyAway[s_Npc.id] = { m_TickNow, s_Drift, 0 };
                ++m_LogCount.bodiesAway;
                Log(LogLevel::Info, "npc",
                    "%s: its body doesn't follow its placings (%.1f m off, walking out the orders it had): kept a puppet, drawn where the partner has it",
                    Who(s_Npc.id).c_str(), s_Drift);
            }

            if (s_It->second.offPlace >= 3)
                s_It->second.offPlace = 0;

            continue;
        }

        if (s_It->second.offPlace >= 3) {
            const int s_Times = m_UnfollowCount[s_Npc.id]++;
            const double s_For = std::min(m_Config.unfollowTimeMax, m_Config.unfollowTime * static_cast<double>(1u << std::min(s_Times, 8)));
            m_UnfollowingUntil[s_Npc.id] = m_TickNow + s_For;
            s_It->second.offPlace = 0;
            ++m_LogCount.unfollowing;
            Log(LogLevel::Info, "npc", "%s doesn't stay where it is put (%.1f m off): its own AI runs it here for %.0f s",
                Who(s_Npc.id).c_str(), s_Drift, s_For);
        }
    }
}

Session::Puppet& Session::PuppetOf(uint64_t p_Id) {
    const auto [s_It, s_New] = m_Puppets.try_emplace(p_Id);

    if (s_New) {
        s_It->second.xf.Expect(m_RemoteAvatar.Lateness(), m_Config.npcInterval);
        s_It->second.pose.Expect(m_RemoteAvatar.Lateness(), m_Config.npcPoseInterval);
    }

    return s_It->second;
}

Vec3 Session::DrawnAt(const NpcState& p_Npc) const {
    if (m_BodyAway.count(p_Npc.id))
        if (const auto s_It = m_Puppets.find(p_Npc.id); s_It != m_Puppets.end() && s_It->second.hasPlaced)
            return s_It->second.placed.pos;

    return p_Npc.xf.pos;
}

bool Session::Unfollowing(uint64_t p_Id) const {
    const auto s_It = m_UnfollowingUntil.find(p_Id);
    return s_It != m_UnfollowingUntil.end() && m_TickNow < s_It->second;
}

std::string Session::LinkSummary() const {
    if (!m_Conn)
        return {};

    const ConnectionStats s_Stats = m_Conn->Stats();
    char s_Text[256];
    std::snprintf(s_Text, sizeof(s_Text), " (rtt %.0f ms, loss %.1f%%, jitter %.0f ms, %llu packets out, %llu in, %llu resent, %zu waiting for an ack%s)",
        s_Stats.rttMs, s_Stats.lossPercent, s_Stats.jitterMs, static_cast<unsigned long long>(s_Stats.packetsSent),
        static_cast<unsigned long long>(s_Stats.packetsReceived), static_cast<unsigned long long>(s_Stats.resends), s_Stats.reliablePending,
        m_ConnectedAt >= 0.0 ? (", connected " + std::to_string(static_cast<int>(m_TickNow - m_ConnectedAt)) + " s").c_str() : "");
    return s_Text;
}

// Every 10 s while connected: the link, and how NPC sharing is doing. The first thing to read in
// a bug report about lag, NPCs out of place or sliding.
void Session::LogStats(double p_Now) {
    if (p_Now < m_NextStatsLog || !m_Conn)
        return;

    const double s_Span = m_LastStatsAt >= 0.0 ? std::max(0.5, p_Now - m_LastStatsAt) : 10.0;
    m_NextStatsLog = p_Now + 10.0;
    m_LastStatsAt = p_Now;
    const ConnectionStats s_Stats = m_Conn->Stats();
    const double s_InKbps = s_Stats.bytesReceived >= m_StatsBytesIn ? (s_Stats.bytesReceived - m_StatsBytesIn) * 8.0 / 1000.0 / s_Span : 0.0;
    const double s_OutKbps = s_Stats.bytesSent >= m_StatsBytesOut ? (s_Stats.bytesSent - m_StatsBytesOut) * 8.0 / 1000.0 / s_Span : 0.0;
    m_StatsBytesIn = s_Stats.bytesReceived;
    m_StatsBytesOut = s_Stats.bytesSent;
    const LogCounters c = m_LogCount;
    m_LogCount = {};

    if (!m_World.LogEnabled(LogLevel::Info))
        return;

    size_t s_Listed = 0, s_Ours = 0, s_Waiting = 0;

    if (IsSynced()) {
        for (const auto& s_Npc : Npcs()) {
            ++s_Listed;

            if (!s_Npc.Alive() || KnockedOut(s_Npc))
                continue;

            if (OwnerOf(s_Npc.id) == MyOwner())
                ++s_Ours;
            else if (!Streaming(s_Npc.id))
                ++s_Waiting;
        }
    }

    double s_DelaySum = 0.0;
    size_t s_DelayCount = 0;
    size_t s_Posed = 0;

    for (const auto& [s_Id, s_Puppet] : m_Puppets)
        if (m_Puppeted.count(s_Id)) {
            s_DelaySum += s_Puppet.xf.Delay();
            ++s_DelayCount;
            s_Posed += s_Puppet.posed ? 1 : 0;
        }

    // The line itself, without either game's frames in it (LiveSocket), and what the mod makes of it.
    LineState s_Line;
    const bool s_Known = m_Socket && m_Socket->Line(s_Line);
    char s_LineText[160] = "the line not measured";

    if (s_Known)
        std::snprintf(s_LineText, sizeof(s_LineText), "line %.1f ms there and back (best %.1f, varies by %.1f), loss %.1f%%, the partner's PC last answered %.1f s ago", s_Line.rttMs,
            s_Line.bestMs, s_Line.jitterMs, s_Line.lossPercent, s_Line.heardAt >= 0.0 ? p_Now - s_Line.heardAt : -1.0);

    Log(LogLevel::Info, "stats", "%s | detail %d of 3%s | %llu packets lost on the way, %llu messages sent twice to be safe, %u poses lost and sent again", s_LineText, m_Quality,
        m_Config.quality == 4 ? " (automatic)" : m_Config.quality < 0 ? " (as set)" : "", static_cast<unsigned long long>(s_Stats.packetsLost), static_cast<unsigned long long>(s_Stats.spares), c.posesLost);

    Log(LogLevel::Info, "stats",
        "%s | link rtt %.0f ms (best %.0f), ping %.0f ms, loss %.1f%%, jitter %.0f ms, out %.0f kbps, in %.0f kbps, %zu unacked, %llu held a frame, %llu dropped, %llu came late%s"
        " | npcs %zu listed, %zu ours, %zu puppets, %zu theirs without data"
        " | sent %.1f snapshots/s (%.0f npcs/s), %.1f poses/s (%.1f whole, %.0f bones each), %zu posed"
        " | got %.1f snapshots/s (%.0f npcs/s), %.1f poses/s, %u waiting for a whole one, %zu puppets posed"
        " | %u changed hands, puppets +%u -%u (%u for no data, %u didn't stay put, %u hit by our 47), %u by who they see, %u busy in both games,"
        " %zu kept with the client after it saw them | %u bodies off their placings (%zu now), puppet drift avg %.2f m, max %.2f m"
        " | playback delay npcs %.0f ms, partner %.0f ms | %u noticed our 47 (%s), %u drawn into a fight",
        IsSynced() ? "together" : "connected, not together", s_Stats.rttMs, m_MinRtt < 1e8 ? m_MinRtt : 0.0, s_Stats.pingMs, s_Stats.lossPercent,
        s_Stats.jitterMs, s_OutKbps, s_InKbps, s_Stats.reliablePending, static_cast<unsigned long long>(s_Stats.unreliableDeferred),
        static_cast<unsigned long long>(s_Stats.unreliableDropped), static_cast<unsigned long long>(s_Stats.unreliableLate),
        m_Congested ? ", struggling" : "",
        s_Listed, s_Ours, m_Puppeted.size(), s_Waiting,
        c.snapshotsOut / s_Span, c.npcsOut / s_Span, c.posesOut / s_Span, c.posesFullOut / s_Span,
        c.posesOut ? static_cast<double>(c.poseBonesOut) / c.posesOut : 0.0, m_PoseIds.size(),
        c.snapshotsIn / s_Span, c.npcsIn / s_Span, c.posesIn / s_Span, c.posesWaiting, s_Posed,
        c.ownerChanges, c.puppetsOn, c.puppetsOff, c.staleReleased, c.unfollowing, c.claims, c.sightClaims, c.sharedClaims,
        m_Role == SessionRole::Host ? m_ClientSightKeep.size() : size_t(0), c.bodiesAway, m_BodyAway.size(), c.driftCount ? c.driftSum / c.driftCount : 0.0, c.driftMax,
        s_DelayCount ? s_DelaySum / s_DelayCount * 1000.0 : 0.0, m_RemoteAvatar.Delay() * 1000.0,
        c.noticeClaims, m_EyesWork ? "by the game's own eyes" : m_EyesOff ? "the game's own eyes don't work here" : "its own eyes not seen to work yet", c.fightJoins);
}

} // namespace coop
