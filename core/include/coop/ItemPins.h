#pragma once
// What an item does, for both players (0.15.0 sync fix 26): it hits the floor, breaks, goes off, plays a sound.
// Heard in the game of the player who used it, done by the same item in the other. (What goes off how:
// ItemTriggers.h.) The rules only, no game in here, so they are tested.

#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "coop/ItemTriggers.h"

namespace coop {

inline constexpr uint32_t PinId(const char* p_Name) {
    uint32_t s_Crc = 0xFFFFFFFF;

    for (; *p_Name; ++p_Name) {
        s_Crc ^= static_cast<uint8_t>(*p_Name);

        for (int i = 0; i < 8; ++i)
            s_Crc = (s_Crc >> 1) ^ (0xEDB88320u & (0u - (s_Crc & 1u)));
    }

    return ~s_Crc;
}

// The item itself says so, every item with the same words. Thrown against something, hard or softly: its sound,
// and it breaks or goes off if it is one that does.
inline constexpr bool IsImpactPin(uint32_t p_Pin) { return p_Pin == PinId("ThrowImpact") || p_Pin == PinId("DeadlyThrowImpact"); }
// Swung at someone, in the hand.
inline constexpr bool IsBlowPin(uint32_t p_Pin) { return p_Pin == PinId("ImpactBack") || p_Pin == PinId("ImpactFrontSide"); }

// Put into a case (a rifle into a briefcase), or taken out again: out of sight in both games meanwhile. Without
// this it was "let go of" here, and lay in the open in the other game.
inline constexpr uint32_t c_IntoCasePin = PinId("OnPutInContainer");
inline constexpr uint32_t c_OutOfCasePin = PinId("OnRemovedFromContainer");
inline constexpr bool IsCasePin(uint32_t p_Pin) { return p_Pin == c_IntoCasePin || p_Pin == c_OutOfCasePin; }

// Whether this part of an item is one that says so, or one that is told to.
inline bool IsItemPart(uint64_t p_Key) {
    static const std::unordered_set<uint64_t> s_Parts = [] {
        std::unordered_set<uint64_t> s_Out;

        for (const ItemTrigger& s_Row : c_ItemTriggers) {
            s_Out.insert(s_Row.watch);
            s_Out.insert(s_Row.act);
        }

        return s_Out;
    }();
    return s_Parts.contains(p_Key);
}

// Things hacked with the camera (a window's shutters, a gate, a fuse box): one part of all of them, on every map,
// says "done" on this pin and does it all again when it is told "In". By its id in the level files.
inline constexpr uint64_t c_HackDone = 0x2C761CCE6714B2EDull;
inline constexpr uint32_t c_HackDonePin = PinId("Out06");

inline constexpr uint64_t c_BlowKey = 2; // (a word's part, in ItemWords only)

namespace ItemPinTuning {
constexpr double again = 0.25;    // the same words of the same item within this: one and the same
constexpr double wentOff = 3.0;   // it goes off once
constexpr double waitForIt = 2.0; // the partner's item isn't here yet: kept this long
constexpr double gone = 4.0;      // one that went off here is left alone this long (its smoke, its sound)
constexpr float spill = 4.f;      // m from our 47: what it spilled
constexpr double had = 15.0;      // s: an item our 47 had this lately hits the floor by our 47's doing
}

struct ItemWord {
    uint64_t item = 0; // the id both games know it by
    uint64_t part = 0; // c_ItemKey: the item itself; else the part (ItemTrigger::watch)
    uint32_t pin = 0;
};

inline std::string JoinItemWord(const ItemWord& p_Word) {
    char s_Text[80];
    std::snprintf(s_Text, sizeof(s_Text), "%llu %llx %x", static_cast<unsigned long long>(p_Word.item), static_cast<unsigned long long>(p_Word.part), p_Word.pin);
    return s_Text;
}

// False: not one of those that are shared (nothing from the network makes any other part of an item do anything).
inline bool SplitItemWord(const std::string& p_Text, ItemWord& p_Out) {
    unsigned long long s_Item = 0, s_Part = 0;
    unsigned s_Pin = 0;

    if (p_Text.size() > 80 || std::sscanf(p_Text.c_str(), "%llu %llx %x", &s_Item, &s_Part, &s_Pin) != 3 || !s_Item)
        return false;

    if (s_Part == c_ItemKey ? !IsImpactPin(s_Pin) : !FindItemTrigger(s_Part, s_Pin))
        return false;

    p_Out = { s_Item, s_Part, s_Pin };
    return true;
}

// Once, whoever's game it happens in first: told by us, done for the partner, or happened in both by itself.
class ItemWords {
public:
    // True: news.
    bool Fresh(const ItemWord& p_Word, double p_Now) {
        const double s_For = p_Word.part == c_ItemKey || p_Word.part == c_BlowKey ? ItemPinTuning::again : ItemPinTuning::wentOff;
        double& s_At = m_At.try_emplace((p_Word.item * 0x9E3779B97F4A7C15ull) ^ p_Word.part ^ (static_cast<uint64_t>(p_Word.pin) << 17), -100.0).first->second;

        if (p_Now - s_At < s_For)
            return false;

        s_At = p_Now;

        if (m_At.size() > 512)
            std::erase_if(m_At, [&](const auto& p_Old) { return p_Now - p_Old.second > 10.0; });

        return true;
    }

    void Clear() { m_At.clear(); }

private:
    std::unordered_map<uint64_t, double> m_At;
};

} // namespace coop
