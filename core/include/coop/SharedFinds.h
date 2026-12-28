#pragma once
// What one player finds, breaks or finishes off, for the other too (0.15.0 sync fix 22): clues and keys
// picked up, security cameras and their recorder, a knocked out NPC killed. The rules only, no game in
// here, so they are tested.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "coop/ObjectiveItems.h"

namespace coop {

inline std::string LowerId(std::string p_Id) {
    for (char& c : p_Id)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    return p_Id;
}

// "1066917f-2e04-4c54-b8cb-55cb1dcc2f26": what came over the network is looked at before the game gets it.
inline bool IsRepositoryId(std::string_view p_Id) {
    if (p_Id.size() != 36)
        return false;

    for (size_t i = 0; i < p_Id.size(); ++i) {
        const bool s_Dash = i == 8 || i == 13 || i == 18 || i == 23;

        if (s_Dash ? p_Id[i] != '-' : !std::isxdigit(static_cast<unsigned char>(p_Id[i])))
            return false;
    }

    return true;
}

// Tools each player takes one of for themselves: the digging is shared, and a shovel taken by one was
// gone for the other (Whittleton Creek).
inline bool OneForEach(const std::string& p_RepositoryId) {
    return LowerId(p_RepositoryId) == "1066917f-2e04-4c54-b8cb-55cb1dcc2f26"; // Shovel
}

// The events the game itself sends in any mission. Any other is the level's own: a clue counted, a
// story moved on ("One_Clue_Found", "EarpieceObjectiveComplete").
inline bool IsGamesOwnEvent(std::string_view p_Name) {
    static constexpr std::string_view c_Names[] = {
        "AccidentBodyFound", "Agility_Start", "AmbientChanged", "AreaDiscovered", "BodyBagged", "BodyFound", "BodyHidden",
        "BrokenDisguiseCleared", "ChallengeCompleted", "ContractEnd", "ContractFailed", "ContractStart", "CrowdNPC_Died",
        "Dart_Hit", "DeadBodySeen", "Disguise", "DisguiseBlown", "Door_Unlocked", "Drain_Pipe_Climbed", "ExitDisabled",
        "ExitInventory", "FirstMissedShot", "FirstNonHeadshot", "HeroSpawn_Location", "Hero_Health", "HoldingIllegalWeapon",
        "IntroCutEnd", "Investigate_Curious", "ItemDestroyed", "ItemDropped", "ItemPickedUp", "ItemRemovedFromInventory",
        "ItemThrown", "Kill", "Level_Setup_Events", "MurderedBodySeen", "NPC_Distracted", "ObjectiveCompleted",
        "OpportunityEvents", "Pacify", "SecuritySystemRecorder", "ShotsFired", "ShotsHit", "Spotted", "StartingSuit",
        "Trespassing", "Witnesses", "setpieces",
    };

    if (std::find(std::begin(c_Names), std::end(c_Names), p_Name) != std::end(c_Names))
        return true;

    for (const std::string_view s_Start : { "Coop_", "ChallengePack_", "Evergreen_", "Noticed", "Unnoticed" })
        if (p_Name.substr(0, s_Start.size()) == s_Start)
            return true;

    return false;
}

// Which of the things our 47 picks up mean something to the level: it says so at the very same moment
// (the events carry the same time). A soda can means nothing, a cigar box out of a grave is a clue.
class FindWatch {
public:
    void OnEvent(const std::string& p_Name, const std::string& p_RepositoryId, double p_Stamp, double p_Now) {
        if (!(p_Stamp > 0.0))
            return;

        if (p_Name == "ItemPickedUp") {
            if (p_RepositoryId.empty())
                return;

            const std::string s_Id = LowerId(p_RepositoryId);
            m_LastPicked[s_Id] = p_Now;
            Forget(p_Now);
            m_Picks.push_back({ s_Id, p_Stamp, p_Now, Same(p_Stamp, m_LevelStamp) });
            return;
        }

        if (IsGamesOwnEvent(p_Name))
            return;

        m_LevelStamp = p_Stamp;

        for (auto& s_Pick : m_Picks)
            if (Same(s_Pick.stamp, p_Stamp))
                s_Pick.matters = true;
    }

    // True (once): this one, picked up a moment ago, is a find.
    bool TakeFind(const std::string& p_RepositoryId, double p_Now) {
        const std::string s_Id = LowerId(p_RepositoryId);

        for (auto s_It = m_Picks.begin(); s_It != m_Picks.end(); ++s_It) {
            if (s_It->id == s_Id && s_It->matters && p_Now - s_It->at < c_Recent) {
                m_Picks.erase(s_It);
                return true;
            }
        }

        return false;
    }

    bool PickedSince(const std::string& p_RepositoryId, double p_Since) const {
        const auto s_It = m_LastPicked.find(LowerId(p_RepositoryId));
        return s_It != m_LastPicked.end() && s_It->second >= p_Since;
    }

    void Clear() {
        m_Picks.clear();
        m_LastPicked.clear();
        m_LevelStamp = -1.0;
    }

    static constexpr double c_Recent = 3.0;

private:
    struct Pick {
        std::string id;
        double stamp = 0.0;
        double at = 0.0;
        bool matters = false;
    };

    static bool Same(double p_A, double p_B) { return std::fabs(p_A - p_B) < 0.002; }

    void Forget(double p_Now) {
        std::erase_if(m_Picks, [&](const Pick& p_Pick) { return p_Now - p_Pick.at > c_Recent; });
    }

    std::vector<Pick> m_Picks;
    std::unordered_map<std::string, double> m_LastPicked;
    double m_LevelStamp = -1.0;
};

// The partner's find, given to our 47 here: what becomes of the one lying in our level.
enum class FindEnd { Wait, Hide, Leave };

// An objective that waits for the game's own "picked up" (IsObjectiveItem) didn't get it: the thing stays,
// to be taken by hand. Hidden, that objective could never be finished.
inline FindEnd AfterGiving(bool p_ObjectiveWaits, bool p_GameSawIt, double p_Since) {
    if (p_GameSawIt)
        return FindEnd::Hide;

    if (p_Since < 2.0)
        return FindEnd::Wait;

    return p_ObjectiveWaits ? FindEnd::Leave : FindEnd::Hide;
}

// "<key> <repository id>"
inline bool SplitFind(const std::string& p_Text, uint64_t& p_Key, std::string& p_RepositoryId) {
    const size_t s_Space = p_Text.find(' ');

    if (s_Space == std::string::npos || s_Space == 0 || s_Space > 20)
        return false;

    p_Key = 0;

    for (size_t i = 0; i < s_Space; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(p_Text[i])))
            return false;

        p_Key = p_Key * 10 + static_cast<uint64_t>(p_Text[i] - '0');
    }

    p_RepositoryId = p_Text.substr(s_Space + 1);
    return p_Key != 0 && IsRepositoryId(p_RepositoryId);
}

// ---- A security camera, or the recorder of them --------------------------------------------------
struct DeviceState {
    bool known = false;
    bool destroyed = false;
    bool evidence = false; // recorder: it has our 47 on tape
};

enum class DeviceNews { None, Destroyed, Erased };

inline DeviceNews WatchDevice(DeviceState& p_State, bool p_Destroyed, bool p_Evidence) {
    const bool s_Broke = p_State.known && !p_State.destroyed && p_Destroyed;
    const bool s_Erased = p_State.known && !p_Destroyed && p_State.evidence && !p_Evidence;
    p_State = { true, p_Destroyed, p_Evidence };
    return s_Broke ? DeviceNews::Destroyed : s_Erased ? DeviceNews::Erased : DeviceNews::None;
}

// The partner's word about one. True: to be done here. Noted as done, so it isn't told back.
inline bool PeerDevice(DeviceState& p_State, DeviceNews p_News) {
    if (!p_State.known || p_State.destroyed)
        return false;

    if (p_News == DeviceNews::Destroyed) {
        p_State.destroyed = true;
        p_State.evidence = false;
        return true;
    }

    if (p_News == DeviceNews::Erased && p_State.evidence) {
        p_State.evidence = false;
        return true;
    }

    return false;
}

// ---- Knocked out on the partner's screen, killed since -------------------------------------------
// Such an NPC was told as "knocked out" for good, whatever became of it: a neck snapped afterwards never
// reached the partner, and the partner's never took here.
struct HeldDownState {
    bool seenOut = false; // the game itself has had it as knocked out
};

inline bool KilledWhileOut(HeldDownState& p_State, bool p_GameSaysOut, bool p_GameSaysDown) {
    if (p_GameSaysOut) {
        p_State.seenOut = true;
        return false;
    }

    return p_State.seenOut && p_GameSaysDown;
}

} // namespace coop
