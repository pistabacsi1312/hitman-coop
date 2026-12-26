// 0.15.0 sync fix 16: the two missions' clocks, with what really pulls them apart.
#include "TestFramework.h"
#include "coop/ClockSync.h"

#include <cstdlib>
#include <functional>
#include <random>
#include <vector>

using namespace coop;

namespace {
// A game: its mission clock runs with its frames, at its speed, and a long frame counts for 0.1 s at
// most (freezes lose time in the real one too).
struct Game {
    double real = 0.0;    // its own real clock (another PC's: any offset)
    double mission = 0.0;
    double fps = 60.0;
    float speed = 1.f;    // the game's own speed value
    float slow = 1.f;     // its slow motion
    double pausedUntil = -1.0, slowUntil = -1.0, frozenUntil = -1.0, next = 0.0;
    ClockSync sync;
    GameSpeed set;
    double fastest = 1.0, slowest = 1.0;
    double lastMission = 0.0;
};

struct Mail { double due; ClockNews news; int to; };

struct Pair {
    Game g[2];
    std::vector<Mail> mail;
    std::mt19937 rng;
    double t = 0.0, lag = 0.003, jitter = 0.002;
    bool on = true;
    double worst = 0.0;
    std::function<void(Pair&)> step;

    explicit Pair(uint32_t p_Seed) : rng(p_Seed) { g[1].real = 5000.0; g[1].fps = 72.0; }

    double Rnd(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); }

    void Frame(int i, double dt) {
        Game& a = g[i];
        a.real += dt;
        const bool s_Paused = t < a.pausedUntil;
        const bool s_Slow = t < a.slowUntil;

        // The game's slow motion takes the speed value over, and gives 1 back.
        if (s_Slow)
            a.speed = a.slow;
        else if (a.speed < 0.89f)
            a.speed = 1.f;

        const double s_Before = a.mission;
        a.mission += s_Paused ? 0.0 : std::min(dt, 0.1) * a.speed;
        CHECK(a.mission >= s_Before); // never back

        for (size_t m = 0; m < mail.size();) {
            if (mail[m].to == i && mail[m].due <= t) {
                a.sync.Peer(mail[m].news, a.real, lag * 2.0);
                mail.erase(mail.begin() + static_cast<long>(m));
            }
            else
                ++m;
        }

        if (!on)
            return;

        const double s_Runs = s_Paused ? 0.0 : a.speed;

        if (a.sync.SendDue(a.real)) {
            ClockNews s_News, s_Read;
            s_News = { a.mission, a.real, s_Runs };
            CHECK(DecodeClock(EncodeClock(s_News), s_Read));
            mail.push_back({ t + lag + Rnd(0.0, jitter), s_Read, 1 - i });
        }

        const double s_Want = a.sync.Speed(a.mission, a.real, !s_Paused && !s_Slow);
        a.fastest = std::max(a.fastest, s_Want);
        a.slowest = std::min(a.slowest, s_Want);

        if (float s_Set; a.set.Set(s_Want, a.speed, s_Set))
            a.speed = s_Set;
    }

    void Run(double p_Seconds) {
        const double s_End = t + p_Seconds;

        while (t < s_End) {
            const int i = g[0].next <= g[1].next ? 0 : 1;
            Game& a = g[i];
            t = a.next;
            double s_Dt = 1.0 / a.fps * Rnd(0.8, 1.2);

            if (a.frozenUntil > t) {
                s_Dt = a.frozenUntil - t;
                a.frozenUntil = -1.0;
            }

            a.next = t + s_Dt;
            // (The frame as it ends: its time has passed.)
            const double s_T = t;
            t = a.next;
            Frame(i, s_Dt);
            t = s_T;

            if (step)
                step(*this);
        }
    }

    double Apart() const {
        // Both at the same moment: the one whose last frame is older, brought up to it.
        const double s_D = g[1].next - g[0].next;
        return std::fabs((g[1].mission - g[1].speed * s_D) - g[0].mission);
    }
};
}

// The real session's own two looks at the map (4.7 s and 3.6 s).
TEST(Clock16_TwoLooksAtTheMap) {
    for (const bool s_On : { false, true }) {
        Pair p(1);
        p.on = s_On;
        p.Run(150.0);
        p.g[0].pausedUntil = p.t + 4.7;
        p.Run(46.0);
        p.g[0].pausedUntil = p.t + 3.6;
        p.Run(100.0);
        const double s_Apart = p.Apart();
        printf("    %s: %.2f s apart 100 s after\n", s_On ? "kept in step" : "as before", s_Apart);

        if (s_On)
            CHECK_MSG(s_Apart < 0.2, "%.2f s apart", s_Apart);
        else
            CHECK(s_Apart > 8.0);

        CHECK(p.g[0].fastest <= 1.08 + 1e-9 && p.g[1].slowest >= 0.96 - 1e-9);
    }
}

// A thousand sessions: other frame rates, links, pauses, freezes, slow motion and starting offsets.
TEST(Clock16_ThousandSessions) {
    const int s_Runs = std::getenv("CLOCK_RUNS") ? std::atoi(std::getenv("CLOCK_RUNS")) : 1000;
    double s_Worst = 0.0, s_Sum = 0.0, s_Before = 0.0;
    int s_Bad = 0;

    for (int r = 0; r < s_Runs; ++r) {
        double s_End[2];

        for (int s_On = 0; s_On < 2; ++s_On) {
            Pair p(static_cast<uint32_t>(1000 + r));
            p.on = s_On != 0;
            p.g[0].fps = p.Rnd(25.0, 144.0);
            p.g[1].fps = p.Rnd(25.0, 144.0);
            p.lag = p.Rnd(0.001, r % 3 ? 0.01 : 0.12);
            p.jitter = p.Rnd(0.0, r % 3 ? 0.01 : 0.08);
            p.g[1].mission = p.Rnd(-2.0, 2.0) + 2.0;
            p.g[0].mission = 2.0;
            double s_Lost = 0.0;

            for (int e = 0; e < 6; ++e) {
                p.Run(p.Rnd(2.0, 40.0));
                Game& a = p.g[p.Rnd(0.0, 1.0) < 0.5 ? 0 : 1];
                const double s_What = p.Rnd(0.0, 1.0);

                if (s_What < 0.4 && s_Lost < 20.0) {
                    const double s_For = p.Rnd(0.5, 9.0);
                    a.pausedUntil = p.t + s_For;
                    s_Lost += s_For;
                }
                else if (s_What < 0.7)
                    a.frozenUntil = p.t + p.Rnd(0.15, 1.6);
                else {
                    a.slow = static_cast<float>(p.Rnd(0.1, 0.7));
                    a.slowUntil = p.t + p.Rnd(0.5, 5.0);
                }
            }

            p.Run(300.0);
            s_End[s_On] = p.Apart();

            if (s_On) {
                // And both run at their normal speed again.
                CHECK(std::fabs(p.g[0].speed - 1.f) < 0.011f && std::fabs(p.g[1].speed - 1.f) < 0.011f);
            }
        }

        s_Before += s_End[0];
        s_Sum += s_End[1];
        s_Worst = std::max(s_Worst, s_End[1]);
        s_Bad += s_End[1] > 0.25 ? 1 : 0;
    }

    printf("    %d sessions: %.2f s apart on average before, %.3f now (the worst %.3f)\n", s_Runs, s_Before / s_Runs, s_Sum / s_Runs, s_Worst);
    CHECK_MSG(s_Bad == 0, "%d sessions still apart, the worst %.2f s", s_Bad, s_Worst);
}

// A two-minute countdown both start at the same moment, with one of them on the map halfway: it ends
// together. (Before: as far apart as the look at the map was long.)
TEST(Clock16_CountdownEndsTogether) {
    for (const bool s_On : { false, true }) {
        Pair p(7);
        p.on = s_On;
        p.Run(20.0);
        const double s_From[2] = { p.g[0].mission, p.g[1].mission };
        double s_Ended[2] = { -1.0, -1.0 };
        p.step = [&](Pair& q) {
            for (int i = 0; i < 2; ++i)
                if (s_Ended[i] < 0.0 && q.g[i].mission - s_From[i] >= 120.0)
                    s_Ended[i] = q.t;
        };
        p.Run(30.0);
        p.g[1].pausedUntil = p.t + 5.0;
        p.Run(110.0);
        const double s_Gap = std::fabs(s_Ended[0] - s_Ended[1]);
        printf("    %s: the countdowns end %.2f s apart\n", s_On ? "kept in step" : "as before", s_Gap);
        CHECK(s_Ended[0] > 0.0 && s_Ended[1] > 0.0);
        CHECK(s_On ? s_Gap < 0.25 : s_Gap > 4.0);
    }
}

// Someone who joined minutes later isn't chased, nor one who stopped answering.
TEST(Clock16_LeftAloneWhenItCantWork) {
    Pair p(3);
    p.g[1].mission = 240.0;
    p.Run(60.0);
    CHECK(p.g[0].fastest == 1.0 && p.g[1].slowest == 1.0);
    CHECK(p.g[0].sync.TooFarApart());

    ClockSync s;
    s.Peer({ 100.0, 50.0, 1.0 }, 10.0, 0.0);
    CHECK(s.Speed(95.0, 10.1, true) > 1.01);
    CHECK(s.Speed(95.0, 14.0, true) == 1.0);          // no news for 3 s
    s.Peer({ 104.0, 54.0, 0.0 }, 14.0, 0.0);
    CHECK(s.Speed(99.0, 14.1, true) == 1.0);          // they are on the map
    s.Peer({ 104.0, 55.0, 1.0 }, 15.0, 0.0);
    CHECK(s.Speed(99.0, 15.1, false) == 1.0);         // we are
}

TEST(Clock16_SlowMotionIsTheGames) {
    GameSpeed g;
    float o = 0.f;
    CHECK(g.Set(1.08, 1.f, o) && std::fabs(o - 1.08f) < 1e-6f);
    CHECK(!g.Set(1.08, 0.3f, o));                     // slow motion: not touched
    CHECK(!g.Set(1.0, 0.f, o));                       // stopped
    CHECK(g.Set(1.0, 1.08f, o) && o == 1.f);          // ours, brought back by the game: put right
    CHECK(!g.Set(1.0, 1.f, o));
    CHECK(!g.Set(1.0, std::nanf(""), o));
}

TEST(Clock16_MissionTimeFromEvents) {
    MissionClock c;
    CHECK(!c.Known());
    c.Event(0.0, 1000.0);
    CHECK(c.Known() && std::fabs(c.At(1010.0) - 10.0) < 1e-9);
    c.Event(5.0, 1012.0);                             // one odd event: not believed
    CHECK(std::fabs(c.At(1012.0) - 12.0) < 1e-9);
    c.Event(13.0, 1013.0);
    CHECK(std::fabs(c.At(1013.0) - 13.0) < 1e-9);
    c.Event(0.0, 1020.0);                             // a restart: two that agree
    c.Event(0.5, 1020.5);
    CHECK(std::fabs(c.At(1021.0) - 1.0) < 1e-9);
}

TEST(Clock16_NonsenseIsRefused) {
    ClockNews n;
    CHECK(!DecodeClock("", n));
    CHECK(!DecodeClock("1 2", n));
    CHECK(!DecodeClock("nan 1 1", n));
    CHECK(!DecodeClock("1 inf 1", n));
    CHECK(!DecodeClock("1 1 -3", n));
    CHECK(!DecodeClock("1e99 1 1", n));
    CHECK(DecodeClock("12.5 3 1", n) && n.mission == 12.5);
}

// 0.15.0 sync fix 19: a menu opened as the mission begins.
TEST(Start19_MenuAtTheStartIsWaitedFor) {
    CHECK(WaitAtStart(true, 0.1, 2.0, 0.0));     // the real session: theirs stood at 0.1 s
    CHECK(WaitAtStart(true, 0.1, 34.9, 300.0));  // and still, 5 minutes on
    CHECK(!WaitAtStart(false, 0.1, 2.0, 0.0));   // closed: go
    CHECK(!WaitAtStart(true, 60.0, 61.0, 0.0));  // in the middle of the mission: as the setting says
    CHECK(!WaitAtStart(true, 0.1, 400.0, 0.0));  // they came in much later
    CHECK(!WaitAtStart(true, 0.1, 2.0, 1000.0)); // gone for a quarter of an hour
}
