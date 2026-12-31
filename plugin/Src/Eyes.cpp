#include "Eyes.h"
#include "CrashGuards.h"

#include <Windows.h>

#include <cstdio>
#include <cstring>

namespace {
bool Copy(const void* p_From, void* p_To, size_t p_Size) {
    __try {
        std::memcpy(p_To, p_From, p_Size);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename T>
bool Get(uintptr_t p_At, T& p_Out) {
    return Copy(reinterpret_cast<const void*>(p_At), &p_Out, sizeof(T));
}

uintptr_t Only(const char* p_Pattern) {
    const auto s_Found = CrashGuards::FindAll(p_Pattern);
    return s_Found.size() == 1 ? s_Found[0] : 0;
}

// What a "mov reg, [rip + x]" whose x is at p_At reads.
uintptr_t Global(uintptr_t p_At) {
    int32_t s_Off = 0;
    return Get(p_At, s_Off) ? p_At + 4 + s_Off : 0;
}

constexpr uint32_t c_InSight = 66;   // EAIEventType::AIET_InSight
constexpr uint32_t c_MostKnown = 16; // what an NPC can hold of one person at once

// All from one function of the game, the one that decides what an NPC does with what it saw of 47: what it knows
// of 47 (a short list of places in a table of all such facts, each with an end), and how far it has noticed them.
struct Places {
    int32_t person = 0;     // in ZKnowledge: what it knows of 47
    int32_t noticed = 0;    // in ZKnowledge: how far it has noticed 47
    int32_t count = 0;      // in that: how many facts
    int32_t list = 0;       // ... and which
    uintptr_t facts = 0;    // the table of facts (12 bytes each: kind, start, end)
    uintptr_t clock = 0;    // the game's time
    bool known = false;

    Places() {
        uint8_t s_Byte = 0;

        if (const uintptr_t s_At = Only("4C 8B 78 ?? 4C 89 7C 24 ?? 4D 85 FF 0F 84 ?? ?? ?? ?? 8B 88 ?? ?? 00 00"); s_At && Get(s_At + 3, s_Byte))
            person = s_Byte;

        int32_t s_Tension = 0;

        if (const uintptr_t s_At = Only("41 8B B6 ?? ?? 00 00 48 8D 94 24 ?? ?? 00 00 F3 41 0F 10 76 ?? 49 8B CD");
            s_At && Get(s_At + 20, s_Byte) && Get(s_At + 3, s_Tension))
            noticed = s_Byte;

        if (const uintptr_t s_At = Only("41 8B 77 ?? 33 D2 4C 8B 1D ?? ?? ?? ?? 48 BB FF FF FF FF FF FF FF 7F 4C 8B 35 ?? ?? ?? ?? 85 F6 74"); s_At && Get(s_At + 3, s_Byte)) {
            count = s_Byte;
            clock = Global(s_At + 9);
            facts = Global(s_At + 26);
        }

        if (const uintptr_t s_At = Only("41 0F B7 4C 57 ?? 4C 8D 04 49 43 8B 04 86 0F BA F0 1F 83 F8 42 74"); s_At && Get(s_At + 5, s_Byte))
            list = s_Byte;

        known = person > 0 && noticed > 0 && s_Tension > noticed && facts && clock && list > 0 && count == list + static_cast<int32_t>(c_MostKnown * 2);
    }
};

const Places& Where() {
    static const Places s_Places;
    return s_Places;
}
}

bool Eyes::Known() {
    return Where().known;
}

std::string Eyes::Report() {
    const Places& w = Where();
    char s_Text[200];
    std::snprintf(s_Text, sizeof(s_Text), "%s (47 +%x, noticed +%x, facts +%x of +%x, table %s, time %s)",
        w.known ? "the game's own eyes can be read" : "the game's own eyes aren't where they were: who sees whom goes by distance and angle",
        w.person, w.noticed, w.list, w.count, w.facts ? "found" : "not found", w.clock ? "found" : "not found");
    return s_Text;
}

Eyes::Look Eyes::At(const void* p_Knowledge) {
    const Places& w = Where();
    Look s_Look;

    if (!w.known || !p_Knowledge)
        return s_Look;

    const uintptr_t s_Knowledge = reinterpret_cast<uintptr_t>(p_Knowledge);
    float s_Noticed = -1.f;

    // (Not a number between 0 and 1: not what it was taken for.)
    if (!Get(s_Knowledge + w.noticed, s_Noticed) || !(s_Noticed >= 0.f && s_Noticed <= 1.001f))
        return s_Look;

    s_Look.known = true;
    s_Look.noticed = s_Noticed;
    uintptr_t s_Person = 0, s_Facts = 0;
    uint32_t s_Count = 0;
    uint16_t s_List[c_MostKnown] {};
    int64_t s_Now = 0;

    // Knows nothing of 47 yet: has never seen them.
    if (!Get(s_Knowledge + w.person, s_Person) || !s_Person || !Get(s_Person + w.count, s_Count) || !s_Count || s_Count > c_MostKnown ||
        !Get(s_Person + w.list, s_List) || !Get(w.facts, s_Facts) || !s_Facts || !Get(w.clock, s_Now))
        return s_Look;

    for (uint32_t i = 0; i < s_Count; ++i) {
        uint32_t s_Fact[3] {}; // the kind (its top bit is a mark), since when, until when (-1: until it is taken off)

        if (!Get(s_Facts + s_List[i] * sizeof(s_Fact), s_Fact) || (s_Fact[0] & 0x7FFFFFFFu) != c_InSight)
            continue;

        s_Look.sees = s_Fact[2] == 0xFFFFFFFFu || (static_cast<int64_t>(s_Fact[2]) << 12) > s_Now;
        break;
    }

    return s_Look;
}
