#pragma once
// What a level itself announces ("Two_Clues_Found", "DiskPieceFound", "IntelGatheredEvent"): the missions'
// objectives and challenges wait for these. Each game's level announces only what it counted itself, so
// one that reached the partner's game alone is announced here too, by the level's own sender of it
// (0.15.0 sync fix 23). The rules only, no game in here, so they are tested.
//
// The names were gone through for every mission, escalation, elusive target and challenge of the game
// (1,135 names): only those that say something was found, gathered or worked out.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "coop/SharedFinds.h"

namespace coop {

// True: a find or a step forward, good for both. False for whatever is about one player, an NPC, a clock,
// a way out or something gone wrong: those are each game's own, and synced (or not) for their own reasons.
inline bool IsLevelStep(std::string_view p_Name);
inline bool IsLevelSecret(std::string_view p_Name);

inline bool IsLevelNews(std::string_view p_Name) {
    if (p_Name.size() < 4 || p_Name.size() > 64 || IsGamesOwnEvent(p_Name))
        return false;

    for (const char c : p_Name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
            return false;

    if (IsLevelStep(p_Name) || IsLevelSecret(p_Name))
        return true;

    // Counts told with their own number (the sender here would tell ours), and one that means a failure.
    if (p_Name == "ArtefactPiecesFound" || p_Name == "DiamondsSecured" || p_Name == "Baiju_CompetitorIdentified")
        return false;

    const std::string s_Low = LowerId(std::string(p_Name));
    const auto s_Has = [&](std::string_view p_Part) { return s_Low.find(p_Part) != std::string::npos; };

    for (const std::string_view s_Not : { "fail", "lost", "lose", "escap", "timer", "dead", "died", "death", "kill", "target", "spotted",
             "notice", "witness", "exit", "left", "leav", "dump", "outof", "body", "bodies", "trespass", "vitality", "infect", "poison",
             "disguise", "outfit", "suit", "deactivate", "guard", "wrong", "gone", "npc", "actor", "fox", "indentif", "stash", "safehouse",
             "never", "nobody", "not", "blown", "reset", "remove", "contestant", "competitor", "awake", "hidden", "debug" })
        if (s_Has(s_Not))
            return false;

    for (const std::string_view s_Yes : { "clue", "intel", "evidence", "found", "piece", "token", "treasure", "artefact", "artifact", "acquired",
             "secured", "retrieved", "gathered", "collect", "hacked", "uncovered", "revealed", "identify", "identified", "solved", "qrcode",
             "gotkey", "bunkerunlocked", "dugup", "decrypted", "downloaded" })
        if (s_Has(s_Yes))
            return true;

    return false;
}

// Finds and secrets whose names don't show it: read out of the levels themselves (sync fix 25; 676 names).
inline bool IsLevelSecret(std::string_view p_Name) {
    static constexpr std::string_view c_Secrets[] = {
        "47AllowedUpstairsIT", "47OpenedAccount", "ARCHIVIST_TERMINAL_CORRECT", "C_ArkCrates_Opened", "C_ArkItem_Stolen", "C_GalleryItem_Stolen",
        "C_ListItem_Got", "FindAllMaelstromsTapesEvent", "FindFanManualEvent", "FindMissingManuscriptEvent", "FrontDoorBrokenOpen", "GetCeruleanClothEvent",
        "HACK_SERVER_EVENT", "HATCH_OPEN_EVENT", "HatchetUnearth_Event", "HouseKeyEvent", "InspectComputer", "LetterInterceptor_Event", "LjudmilaUsbGiven", "Masterdetective_Event",
        "OBTAINSCRAPSWORD", "OpenAlexaSafe", "OpenBarberShopEvent", "PickUpEvent", "PresentOpened", "ReadDawoodsLaptopEvent", "ReadVanyasDiaryEvent",
        "SecretTunnel_Event", "ShotgunPickUp", "TysonUsbGiven", "UNLOCK_KEYPAD", "VaultButtonCrowbared",
    };

    return std::find(std::begin(c_Secrets), std::end(c_Secrets), p_Name) != std::end(c_Secrets);
}

// Steps of a mission whose names don't show it.
inline bool IsLevelStep(std::string_view p_Name) {
    static constexpr std::string_view c_Steps[] = {
        "ActivateBunkerObjectives", "ActivateConstantObjective", "ClientMet", "CompleteDataObjectiveSecond", "CompleteObjective",
        "DataGot", "Diana_Find_Completed", "EarpieceObjectiveComplete", "EnableArtefactObjectives", "EnableObjective",
        "EnableOptionalObjective", "Event_DugUp", "HouseEnteredEvent", "McGuffinDestroyedEvent", "McGuffinGotEvent",
        "ObjectiveOliviaFinishPt1", "ObjectiveOliviaFinishPt2", "PodcastDone", "Server_Completed", "ShowDataObjectiveSecond",
        "ShowNeutralizeObjective", "ShowPiratesObjectives", "StartMainObjective_OtherSL", "StartMainObjectives",
        "StartOliviaObjective", "VettingSuccessful", "VirusDestroyed",
    };

    return std::find(std::begin(c_Steps), std::end(c_Steps), p_Name) != std::end(c_Steps);
}

// "One_Clue_Found", "Two_Clues_Found" and "Three_Clues_Found" count the same thing: as one.
inline std::string NewsFamily(std::string_view p_Name) {
    std::string s_Low = LowerId(std::string(p_Name));

    for (const std::string_view s_Number : { "one_", "two_", "three_", "four_", "five_", "six_" }) {
        if (s_Low.starts_with(s_Number)) {
            s_Low.erase(0, s_Number.size());
            std::erase(s_Low, 's');
            return "#" + s_Low;
        }
    }

    return s_Low;
}

// How often each was announced here, against the partner's count.
class LevelNews {
public:
    struct Due {
        std::string name;
        bool giveUp = false; // the last try did nothing: said once, then let be
    };

    // Our own level announced it. True: the partner is told (Text()).
    bool OnOwn(const std::string& p_Name) {
        if (!IsLevelNews(p_Name))
            return false;

        Seen& s_Seen = m_Seen[NewsFamily(p_Name)];

        if (s_Seen.count >= c_Most)
            return false;

        ++s_Seen.count;
        s_Seen.name = p_Name;
        return true;
    }

    // "<how many>  <name>"
    std::string Text(const std::string& p_Name) const {
        const auto s_It = m_Seen.find(NewsFamily(p_Name));
        return std::to_string(s_It == m_Seen.end() ? 0 : s_It->second.count) + " " + p_Name;
    }

    // Everything announced here so far, for a partner who comes back.
    std::vector<std::string> All() const {
        std::vector<std::string> s_Out;

        for (const auto& [s_Family, s_Seen] : m_Seen)
            s_Out.push_back(std::to_string(s_Seen.count) + " " + s_Seen.name);

        return s_Out;
    }

    // The partner's word. False: not one this game would do anything with.
    bool OnPeer(const std::string& p_Text, double p_Now) {
        const size_t s_Space = p_Text.find(' ');

        if (s_Space == 0 || s_Space > 2 || s_Space == std::string::npos)
            return false;

        int s_Count = 0;

        for (size_t i = 0; i < s_Space; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(p_Text[i])))
                return false;

            s_Count = s_Count * 10 + (p_Text[i] - '0');
        }

        const std::string s_Name = p_Text.substr(s_Space + 1);

        if (s_Count < 1 || s_Count > c_Most || !IsLevelNews(s_Name))
            return false;

        const std::string s_Family = NewsFamily(s_Name);
        const auto s_Seen = m_Seen.find(s_Family);

        if (s_Seen != m_Seen.end() && s_Seen->second.count >= s_Count)
            return true;

        // Ours is given time to count it by itself: a find given to our 47, a switch shared.
        Wanted& s_Wanted = m_Wanted[s_Family];

        if (s_Count > s_Wanted.count) {
            s_Wanted.name = s_Name;
            s_Wanted.count = s_Count;
            s_Wanted.at = p_Now + (IsLevelStep(s_Name) ? c_WaitStep : c_Wait);
            s_Wanted.tries = 0;
        }

        return true;
    }

    // What our level is to announce now. Each at most every c_Again seconds, a few times.
    std::vector<Due> Take(double p_Now) {
        std::vector<Due> s_Out;

        for (auto s_It = m_Wanted.begin(); s_It != m_Wanted.end();) {
            Wanted& s_Wanted = s_It->second;
            const auto s_Seen = m_Seen.find(s_It->first);
            const int s_Here = s_Seen == m_Seen.end() ? 0 : s_Seen->second.count;

            if (s_Here >= s_Wanted.count) {
                s_It = m_Wanted.erase(s_It);
                continue;
            }

            if (p_Now < s_Wanted.at) {
                ++s_It;
                continue;
            }

            // One counted since the last try: the tries start over for the next.
            if (s_Here != s_Wanted.hereAtTry)
                s_Wanted.tries = 0;

            if (s_Wanted.tries >= c_Tries) {
                s_Out.push_back({ s_Wanted.name, true });
                s_It = m_Wanted.erase(s_It);
                continue;
            }

            ++s_Wanted.tries;
            s_Wanted.hereAtTry = s_Here;
            s_Wanted.at = p_Now + c_Again;
            s_Out.push_back({ s_Wanted.name, false });
            ++s_It;
        }

        return s_Out;
    }

    void Clear() {
        m_Seen.clear();
        m_Wanted.clear();
    }

    static constexpr double c_Wait = 4.0;
    static constexpr double c_WaitStep = 12.0; // each game takes these itself, one a little later at times
    static constexpr double c_Again = 1.5;
    static constexpr int c_Tries = 2;
    static constexpr int c_Most = 60;

private:
    struct Seen {
        std::string name;
        int count = 0;
    };

    struct Wanted {
        std::string name;
        int count = 0;
        int tries = 0;
        int hereAtTry = -1;
        double at = 0.0;
    };

    std::unordered_map<std::string, Seen> m_Seen;
    std::unordered_map<std::string, Wanted> m_Wanted;
};

} // namespace coop
