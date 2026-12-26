// 0.15.0 sync fix 17: the dice of a mission's script, the same in both games.
#include "TestFramework.h"
#include "coop/SharedDice.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

using namespace coop;

TEST(Dice17_SameSeedSameRolls) {
    int s_Low = 0;

    for (uint32_t n = 0; n < 20000; ++n) {
        CHECK(DiceRoll(7, 99, n) == DiceRoll(7, 99, n));
        s_Low += DiceUnit(DiceRoll(7, 99, n)) < 0.25 ? 1 : 0;
    }

    CHECK_MSG(s_Low > 4700 && s_Low < 5300, "%d of 20000 in the lowest quarter", s_Low);
    CHECK(DiceRoll(7, 99, 1) != DiceRoll(8, 99, 1));
    CHECK(DiceRoll(7, 99, 1) != DiceRoll(7, 98, 1));
}

// The game's shuffle written down a second time straight from its machine code.
static uint32_t FromTheCode(uint8_t* rdx, uint8_t r9b, uint32_t r11d) {
    uint32_t eax = 0, r10d = r9b;
    if (r9b) { uint8_t* r8 = rdx; do { uint32_t ecx = eax + 1; eax++; *r8 = static_cast<uint8_t>(ecx); r8++; } while (static_cast<int32_t>(eax) < static_cast<int32_t>(r10d)); }
    if (r10d > 1) {
        uint8_t* r9 = rdx + r10d;
        do {
            const uint8_t r8b = r9[-1];
            --r9;
            uint32_t ecx = r11d * 0x10dcd;
            ecx++;
            r11d = ecx * 0x10dcd;
            ecx >>= 16;
            r11d++;
            eax = r11d & 0xffff0000;
            eax |= ecx;
            const uint32_t edx = eax % r10d;
            r10d--;
            *r9 = rdx[edx];
            rdx[edx] = r8b;
        } while (static_cast<int32_t>(r10d) > 1);
    }
    return r11d;
}

TEST(Dice17_WaysAreShuffledAsTheGameDoes) {
    for (uint32_t s = 0; s < 5000; ++s)
        for (uint32_t n = 1; n <= 16; ++n) {
            uint8_t a[16] {}, b[16] {};
            const uint32_t x = ShuffleWays(a, n, s * 2654435761u), y = FromTheCode(b, static_cast<uint8_t>(n), s * 2654435761u);
            CHECK(x == y && std::memcmp(a, b, 16) == 0);
            std::sort(a, a + n);

            for (uint32_t i = 0; i < n; ++i)
                CHECK(a[i] == i + 1); // every way once
        }
}

namespace {
// The game's random timer, as its code goes: signals by its chance, then rolls its next length from
// the two values it finds AFTER signalling.
struct Timer {
    double min, max, chance;
    float setMin, setMax, setChance;
    double due = -1.0;
    TimerPlan plan;
    bool ours;
    std::vector<double> heard;

    Timer(double a, double b, double p, bool p_Ours, uint32_t p_Seed, uint64_t p_Key) :
        min(a), max(b), chance(p), setMin(static_cast<float>(a)), setMax(static_cast<float>(b)), setChance(static_cast<float>(p)), ours(p_Ours) {
        plan.seed = p_Seed; plan.key = p_Key; plan.shortest = a; plan.longest = b; plan.chance = p;
    }

    void Set(const TimerPlan::Values& v) { setMin = setMax = v.length; setChance = v.chance; }

    void Tick(double p_Clock, std::mt19937& p_Rng, bool p_Poll) {
        std::uniform_real_distribution<float> s_Roll(0.f, 0.99999f);

        if (ours && p_Poll)
            if (TimerPlan::Values v; plan.Between(p_Clock, v))
                Set(v);

        if (due < 0.0)
            due = p_Clock + setMin + (setMax - setMin) * s_Roll(p_Rng);

        if (p_Clock < due)
            return;

        if (s_Roll(p_Rng) < setChance) {
            heard.push_back(p_Clock);

            if (ours)
                Set(plan.WentOff(p_Clock));
        }

        due = p_Clock + setMin + (setMax - setMin) * s_Roll(p_Rng);
    }
};

// The share of game A's signals after p_From that game B has within p_Near s.
double Matched(const std::vector<double>& a, const std::vector<double>& b, double p_From, double p_Near) {
    int s_All = 0, s_Same = 0;

    for (const double t : a) {
        if (t < p_From)
            continue;

        ++s_All;
        s_Same += std::any_of(b.begin(), b.end(), [&](double u) { return std::fabs(u - t) < p_Near; }) ? 1 : 0;
    }

    return s_All ? static_cast<double>(s_Same) / s_All : 1.0;
}
}

// A thousand timers in two games that load and run differently, for 20 minutes.
TEST(Dice17_RandomTimersGoOffTogether) {
    const int s_Timers = std::getenv("DICE_RUNS") ? std::atoi(std::getenv("DICE_RUNS")) : 1000;
    double s_Same[2] {}, s_Rate[2] {};
    int s_Worst = 0;

    for (int s_On = 0; s_On < 2; ++s_On) {
        std::mt19937 s_Pick(5);

        for (int i = 0; i < s_Timers; ++i) {
            std::uniform_real_distribution<double> u(0.0, 1.0);
            const double s_Min = 1.0 + 40.0 * u(s_Pick) * u(s_Pick), s_Max = s_Min * (1.0 + 2.0 * u(s_Pick)) + 0.2;
            const double s_Chance = i % 3 ? 1.0 : 0.2 + 0.7 * u(s_Pick);
            Timer s_T[2] = { { s_Min, s_Max, s_Chance, s_On != 0, 4242, static_cast<uint64_t>(i) * 7919 + 1 },
                { s_Min, s_Max, s_Chance, s_On != 0, 4242, static_cast<uint64_t>(i) * 7919 + 1 } };

            for (int g = 0; g < 2; ++g) {
                std::mt19937 r(static_cast<uint32_t>(i * 2 + g + 100));
                const double s_Fps = g ? 144.0 : 40.0 + 40.0 * u(s_Pick);
                double s_Poll = 0.0;

                for (double t = g ? 0.7 : 0.0; t < 1200.0;) {
                    t += (1.0 + 0.4 * (u(r) - 0.5)) / s_Fps + (u(r) < 0.00005 ? 0.17 : 0.0); // a freeze now and then
                    const bool s_Now = t >= s_Poll;

                    if (s_Now)
                        s_Poll = t + 0.1;

                    s_T[g].Tick(t + (g ? 0.03 : 0.0), r, s_Now); // the clocks 0.03 s apart
                }

                s_Rate[s_On] += static_cast<double>(s_T[g].heard.size()) * (s_Min + s_Max) * 0.5 / 1200.0 / s_Chance / (2.0 * s_Timers);
            }

            const double s_M = Matched(s_T[0].heard, s_T[1].heard, 300.0, 0.3);
            s_Same[s_On] += s_M / s_Timers;
            s_Worst += s_On && s_M < 0.9 ? 1 : 0;
        }
    }

    printf("    signals at the same moment in both games: %.1f%% before, %.1f%% now; as many of them as the level wants: %.2f before, %.2f now; %d of %d timers under 90%%\n",
        s_Same[0] * 100.0, s_Same[1] * 100.0, s_Rate[0], s_Rate[1], s_Worst, s_Timers);
    CHECK_MSG(s_Same[1] > 0.97, "only %.1f%% together", s_Same[1] * 100.0);
    CHECK(s_Rate[1] > 0.9 && s_Rate[1] < 1.1);
}

TEST(Dice17_LengthsStayWithinTheLevels) {
    TimerPlan p;
    p.seed = 3;
    p.key = 8;
    p.shortest = 20.0;
    p.longest = 50.0;
    double t = 7.0;

    for (int i = 0; i < 2000; ++i) {
        const auto v = p.WentOff(t);
        CHECK_MSG(v.length >= 9.99f && v.length <= 60.01f, "%.2f s", v.length);
        CHECK(v.chance >= 1.f);
        t += v.length + 0.01;
    }

    // A restart: the clock set back.
    TimerPlan::Values v;
    CHECK(!p.Between(1.0, v));
    v = p.WentOff(3.0);
    CHECK(v.length <= 60.01f);

    CHECK(!TimerPlan::Worth(0.1, 0.4, 1.0));
    CHECK(!TimerPlan::Worth(5.0, 5.0, 1.0));
    CHECK(TimerPlan::Worth(5.0, 5.0, 0.5));
    CHECK(TimerPlan::Worth(5.0, 9.0, 1.0));
    CHECK(!TimerPlan::Worth(5.0, 3.0, 1.0));
    CHECK(!TimerPlan::Worth(std::nan(""), 3.0, 1.0));
}
