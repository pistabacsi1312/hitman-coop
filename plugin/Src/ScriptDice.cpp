#include "ScriptDice.h"

#include "Log.h"
#include "CrashGuards.h"

#include <Windows.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Globals.h"

#include <Glacier/ZGameTime.h>

#include "coop/SharedDice.h"

namespace {
    // What a random timer signals as it goes off (3.290.1: the number at +0x1d4b5a0).
    constexpr uint32_t c_TimerPin = 0x76B10AEE;

    // "One of these ways": +0x30 how many, +0x35 their order (16 bytes), +0x45 which is next, +0x48 its
    // dice, +0x4C they are set up; +0x18 a seed of the level's own (-1: none), +0x28 something to ask for one.
    constexpr const char* c_WaysStep = "0F B6 43 45 8B 4B 30 0F B6 7C 18 35 FE C0 0F B6 C0 88 43 45 3B C1 7C ?? 80 7B 34 00";
    constexpr const char* c_WaysSeed = "89 43 48 E8 ?? ?? ?? ?? C6 43 4C 01";
    constexpr const char* c_WaysShuffle = "44 8B 59 48 48 8B DA 45 0F B6 D1";
    // A selector: +0x40 its dice, +0x20 something to ask for a seed.
    constexpr const char* c_Selector = "41 69 4F 40 CD 0D 01 00 FF C1 69 C1 CD 0D 01 00 C1 E9 10 FF C0 41 89 47 40";
    // A line with versions: +0xC4 its dice, +0xC8 the number they began from.
    constexpr const char* c_SpeechStart = "89 83 C8 00 00 00 89 83 C4 00 00 00";
    constexpr const char* c_SpeechPick = "69 8B C4 00 00 00 CD 0D 01 00";
    // A random timer going off: rolls its next length from the two values as they are then.
    constexpr const char* c_Timer = "F3 0F 10 43 28 F3 0F 5C 43 24 41 69 C8 CD 0D 01 00";

    struct Held {
        ScriptDice::Thing thing;
        const void* vtable = nullptr;
        coop::TimerPlan plan;
        float shortest = 0.f, longest = 0.f, chance = 0.f; // the level's own
        bool usable = false;
        bool touched = false;
        uint8_t next = 0xFF;                               // ways: which was next, as last logged
        uint8_t logged = 0;
    };

    std::mutex g_Mutex;
    std::vector<Held> g_Things;
    std::unordered_map<const void*, size_t> g_Timers; // by object
    std::atomic<bool> g_AnyTimers = false;
    std::atomic<double> g_Start = 0.0;
    std::atomic<bool> g_ClockKnown = false;
    uint32_t g_Seed = 0;
    int64_t g_Minute = -1;
    double g_NextPoll = 0.0;
    bool g_Ready = false;
    uint32_t g_WentOff = 0, g_Lost = 0;
    size_t g_Counts[ScriptDice::KindCount] {};

    double MissionNow() {
        return Globals::GameTimeManager ? Globals::GameTimeManager->m_tGameTime.ToSeconds() - g_Start.load() : 0.0;
    }

    // Reading or writing a level's thing that may have been taken out meanwhile: no crash for it.
    bool Copy(void* p_To, const void* p_From, size_t p_Size) {
        __try {
            std::memcpy(p_To, p_From, p_Size);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // Still the thing it was found as.
    bool Alive(const Held& p_Held) {
        const void* s_VTable = nullptr;
        return p_Held.thing.base && Copy(&s_VTable, p_Held.thing.base, sizeof(s_VTable)) && s_VTable == p_Held.vtable;
    }

    void SetTimer(Held& p_Held, const coop::TimerPlan::Values& p_Values) {
        if (!Alive(p_Held)) {
            p_Held.usable = false;
            ++g_Lost;
            return;
        }

        Copy(p_Held.thing.shortest, &p_Values.length, sizeof(float));
        Copy(p_Held.thing.longest, &p_Values.length, sizeof(float));
        Copy(p_Held.thing.chance, &p_Values.chance, sizeof(float));
        p_Held.touched = true;
    }

    void GiveBack(Held& p_Held) {
        if (p_Held.thing.kind == ScriptDice::Timer && p_Held.touched && Alive(p_Held)) {
            Copy(p_Held.thing.shortest, &p_Held.shortest, sizeof(float));
            Copy(p_Held.thing.longest, &p_Held.longest, sizeof(float));
            Copy(p_Held.thing.chance, &p_Held.chance, sizeof(float));
        }

        p_Held.touched = false;
    }

    // Its dice from the agreed seed. p_N: how many-th time.
    void Load(Held& p_Held, uint32_t p_N) {
        if (!Alive(p_Held)) {
            p_Held.usable = false;
            ++g_Lost;
            return;
        }

        const uint32_t s_Dice = coop::DiceRoll(g_Seed, p_Held.thing.key, p_N) | 1u; // never 0: "none yet" to a line
        uint8_t* const b = p_Held.thing.base;

        if (p_Held.thing.kind == ScriptDice::Selector)
            Copy(b + 0x40, &s_Dice, sizeof(s_Dice));
        else if (p_Held.thing.kind == ScriptDice::Speech) {
            Copy(b + 0xC8, &s_Dice, sizeof(s_Dice));
            Copy(b + 0xC4, &s_Dice, sizeof(s_Dice));
        }
        else if (p_Held.thing.kind == ScriptDice::Ways && p_N == 0) {
            int32_t s_Count = 0;

            if (!Copy(&s_Count, b + 0x30, sizeof(s_Count)) || s_Count < 2 || s_Count > 16)
                return;

            // The order they are taken in, and the dice for the orders after it. Which is next stays.
            uint8_t s_Order[16] {};
            const uint32_t s_After = coop::ShuffleWays(s_Order, static_cast<uint32_t>(s_Count), s_Dice);
            Copy(b + 0x35, s_Order, static_cast<size_t>(s_Count));
            Copy(b + 0x48, &s_After, sizeof(s_After));
        }

        p_Held.touched = true;
    }
}

bool ScriptDice::CodeKnown(Kind p_Kind) {
    static const auto c_Once = [](const char* p_Pattern) { return CrashGuards::FindAll(p_Pattern).size() == 1; };
    static const bool s_Known[KindCount] = { false, c_Once(c_Timer), c_Once(c_WaysStep) && c_Once(c_WaysSeed) && c_Once(c_WaysShuffle), c_Once(c_Selector),
        c_Once(c_SpeechStart) && c_Once(c_SpeechPick) };
    return p_Kind < KindCount && s_Known[p_Kind];
}

void ScriptDice::Clear() {
    std::lock_guard s_Lock(g_Mutex);
    g_AnyTimers = false;
    g_Things.clear();
    g_Timers.clear();
    g_Seed = 0;
    g_Minute = -1;
    g_Ready = false;
    g_ClockKnown = false;
    g_WentOff = g_Lost = 0;
    std::memset(g_Counts, 0, sizeof(g_Counts));
}

void ScriptDice::Add(const Thing& p_Thing) {
    if (!p_Thing.key || !p_Thing.base || !p_Thing.object || !CodeKnown(p_Thing.kind))
        return;

    std::lock_guard s_Lock(g_Mutex);

    if (g_Things.size() >= 65536)
        return;

    Held s_Held;
    s_Held.thing = p_Thing;

    if (!Copy(&s_Held.vtable, p_Thing.base, sizeof(s_Held.vtable)) || !s_Held.vtable)
        return;

    if (p_Thing.kind == Timer) {
        if (!Copy(&s_Held.shortest, p_Thing.shortest, sizeof(float)) || !Copy(&s_Held.longest, p_Thing.longest, sizeof(float)) ||
            !Copy(&s_Held.chance, p_Thing.chance, sizeof(float)) || !coop::TimerPlan::Worth(s_Held.shortest, s_Held.longest, s_Held.chance))
            return;
    }
    else if (p_Thing.kind == Ways) {
        int32_t s_Seed = 0, s_Count = 0;
        void* s_Asks = nullptr;
        uint8_t s_Next = 0;

        // One the level gave a seed is the same in both games already.
        if (!Copy(&s_Seed, p_Thing.base + 0x18, 4) || s_Seed != -1 || !Copy(&s_Asks, p_Thing.base + 0x28, 8) || s_Asks || !Copy(&s_Count, p_Thing.base + 0x30, 4) ||
            s_Count < 2 || s_Count > 16 || !Copy(&s_Next, p_Thing.base + 0x45, 1) || s_Next >= s_Count)
            return;
    }
    else if (p_Thing.kind == Selector) {
        void* s_Asks = nullptr;

        if (!Copy(&s_Asks, p_Thing.base + 0x20, 8) || s_Asks)
            return;
    }

    s_Held.usable = true;
    g_Things.push_back(s_Held);
}

void ScriptDice::Ready() {
    std::lock_guard s_Lock(g_Mutex);
    // Two at one place in the scene (a template met twice): told apart in neither game, so neither.
    std::unordered_map<uint64_t, int> s_Uses;

    for (const auto& s_Held : g_Things)
        ++s_Uses[s_Held.thing.key];

    std::erase_if(g_Things, [&](const Held& p_Held) { return s_Uses[p_Held.thing.key] > 1; });

    for (size_t i = 0; i < g_Things.size(); ++i) {
        ++g_Counts[g_Things[i].thing.kind];

        if (g_Things[i].thing.kind == Timer)
            g_Timers[g_Things[i].thing.object] = i;
    }

    g_Ready = true;
}

bool ScriptDice::IsReady() {
    std::lock_guard s_Lock(g_Mutex);
    return g_Ready;
}

uint32_t ScriptDice::Seed() {
    std::lock_guard s_Lock(g_Mutex);
    return g_Seed;
}

void ScriptDice::SetSeed(uint32_t p_Seed) {
    std::lock_guard s_Lock(g_Mutex);

    if (p_Seed == g_Seed)
        return;

    g_AnyTimers = false;

    for (auto& s_Held : g_Things)
        if (s_Held.usable)
            GiveBack(s_Held);

    g_Seed = p_Seed;
    g_Minute = -1;

    if (!p_Seed)
        return;

    for (auto& s_Held : g_Things) {
        if (!s_Held.usable)
            continue;

        if (s_Held.thing.kind == Timer) {
            s_Held.plan = {};
            s_Held.plan.seed = p_Seed;
            s_Held.plan.key = s_Held.thing.key;
            s_Held.plan.shortest = s_Held.shortest;
            s_Held.plan.longest = s_Held.longest;
            s_Held.plan.chance = s_Held.chance;
        }
        else
            Load(s_Held, 0);
    }

    g_AnyTimers = !g_Timers.empty();
}

void ScriptDice::Update(double p_MissionStart, bool p_Known, double p_Now) {
    g_Start = p_MissionStart;
    g_ClockKnown = p_Known;

    if (!p_Known || p_Now < g_NextPoll && g_NextPoll - p_Now < 1.0)
        return;

    g_NextPoll = p_Now + 0.1;
    std::lock_guard s_Lock(g_Mutex);

    if (!g_Seed || !g_Ready)
        return;

    const double s_Mission = MissionNow();

    for (const auto& [s_Object, s_Index] : g_Timers) {
        Held& s_Held = g_Things[s_Index];

        if (coop::TimerPlan::Values s_Values; s_Held.usable && s_Held.plan.Between(s_Mission, s_Values))
            SetTimer(s_Held, s_Values);
    }

    // The choosing ones get new numbers at each full minute of the mission: one that was asked once
    // more in one of the games agrees with the other again from there.
    const int64_t s_Minute = static_cast<int64_t>(s_Mission / 60.0);

    if (s_Minute != g_Minute && s_Mission >= 0.0) {
        const bool s_First = g_Minute < 0;
        g_Minute = s_Minute;

        if (!s_First)
            for (auto& s_Held : g_Things)
                if (s_Held.usable && (s_Held.thing.kind == Selector || s_Held.thing.kind == Speech))
                    Load(s_Held, static_cast<uint32_t>(s_Minute) + 1);
    }

    // Which way each switch goes, in the log of both games: they should read the same.
    for (auto& s_Held : g_Things) {
        if (s_Held.thing.kind != Ways || !s_Held.usable)
            continue;

        uint8_t s_Raw[0x11] {}; // the order, and which is next

        if (!Alive(s_Held) || !Copy(s_Raw, s_Held.thing.base + 0x35, sizeof(s_Raw)))
            continue;

        if (s_Held.next != 0xFF && s_Raw[0x10] != s_Held.next && s_Held.next < 16 && s_Held.logged < 6 && ++s_Held.logged)
            // (The first few of each: some turn all the time, 22,000 lines in six minutes of Berlin.)
            CoopLog::Fmt(coop::LogLevel::Debug, "dice", "%016llx (%s) took way %u at %.1f s", static_cast<unsigned long long>(s_Held.thing.key),
                s_Held.thing.name, s_Raw[s_Held.next], s_Mission);

        s_Held.next = s_Raw[0x10];
    }
}

void ScriptDice::OnOutputPin(void* p_Object, uint32_t p_Pin) {
    if (p_Pin != c_TimerPin || !g_AnyTimers.load(std::memory_order_relaxed) || !g_ClockKnown.load(std::memory_order_relaxed))
        return;

    std::lock_guard s_Lock(g_Mutex);
    const auto s_It = g_Timers.find(p_Object);

    if (s_It == g_Timers.end() || !g_Seed)
        return;

    if (Held& s_Held = g_Things[s_It->second]; s_Held.usable) {
        SetTimer(s_Held, s_Held.plan.WentOff(MissionNow()));
        ++g_WentOff;
    }
}

std::string ScriptDice::Describe() {
    std::lock_guard s_Lock(g_Mutex);
    char s_Text[240];
    std::snprintf(s_Text, sizeof(s_Text), "%zu random timers, %zu switches between ways, %zu selectors, %zu lines with versions%s; %u timers went off, %u things gone",
        g_Counts[Timer], g_Counts[Ways], g_Counts[Selector], g_Counts[Speech], g_Seed ? ", rolled the same in both games" : " (the game's own dice)",
        g_WentOff, g_Lost);
    return s_Text;
}
