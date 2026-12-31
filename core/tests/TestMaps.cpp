// Every map of the game (MapData.h: every scene, brick set and number of starting places in the
// missions' own data), and simulated sessions on each from every pair of starting places.
//
// What the simulation is: the mod's real session code, both games' worlds simulated, NPCs walking
// about, both players moving through the map from their starting places, with fights, sightings,
// kills, late arrivals and dropouts. What it isn't: the game. The real NPC counts are known from
// logs for Paris, Bangkok, Mendoza, Dartmoor and Hawke's Bay; the others are estimates.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>

#include "FakeWorld.h"
#include "MapData.h"
#include "SimNetwork.h"
#include "TestFramework.h"
#include "coop/ObjectiveItems.h"
#include "coop/Session.h"

using namespace coop;

namespace {
const Endpoint c_Host { 0x0A000001, kDefaultPort };
const Endpoint c_Client { 0x0A000002, 50000 };

std::vector<std::string> Split(const std::string& p_Text, char p_At) {
    std::vector<std::string> s_Out;
    size_t s_From = 0;

    while (s_From <= p_Text.size()) {
        const size_t s_To = std::min(p_Text.find(p_At, s_From), p_Text.size());
        s_Out.push_back(p_Text.substr(s_From, s_To - s_From));
        s_From = s_To + 1;
    }

    return s_Out;
}

std::vector<SceneDesc> Variants(const MapScene& p_Map) {
    std::vector<SceneDesc> s_Out;

    for (const auto& s_Set : Split(p_Map.variants, '|')) {
        SceneDesc s_Scene { p_Map.scene, {}, "test" };

        for (const auto& s_Brick : Split(s_Set, ';'))
            if (!s_Brick.empty())
                s_Scene.bricks.push_back(s_Brick);

        s_Out.push_back(s_Scene);
    }

    return s_Out;
}

struct Shape {
    const char* folder;
    int npcs;     // in the mission
    float size;   // metres across
    bool empty;   // starts with nobody in it (they come in later)
};

// Location folder, NPCs, size. (l): the count is from the game's logs; the rest estimated.
constexpr Shape c_Shapes[] = {
    { "paris", 300, 260.f, false } /* l */, { "bangkok", 294, 200.f, false } /* l */, { "elegant", 305, 320.f, false } /* l */,
    { "ancestral", 111, 260.f, false } /* l */, { "sheep", 35, 120.f, true } /* l */, { "coastaltown", 260, 380.f, false },
    { "marrakesh", 330, 260.f, false }, { "colorado", 170, 280.f, false }, { "hokkaido", 150, 200.f, false },
    { "miami", 320, 360.f, false }, { "colombia", 300, 500.f, false }, { "mumbai", 380, 420.f, false },
    { "skunk", 160, 260.f, false }, { "theark", 250, 240.f, false }, { "greedy", 170, 120.f, false },
    { "opulent", 220, 320.f, false }, { "golden", 200, 140.f, false }, { "edgy", 220, 280.f, false },
    { "wet", 260, 260.f, false }, { "trapped", 60, 400.f, false }, { "rocky", 190, 420.f, false },
    { "thefacility", 60, 90.f, false }, { "snug", 12, 60.f, false }, { "hawk", 90, 200.f, false },
    { "salty", 90, 260.f, false }, { "caged", 110, 220.f, false },
};

Shape ShapeOf(const MapScene& p_Map) {
    const std::string s_Folder = SceneDesc { p_Map.scene, {}, "" }.Location();

    for (const auto& s_Shape : c_Shapes)
        if (s_Folder.rfind(s_Shape.folder, 0) == 0)
            return s_Shape;

    return { "?", 0, 0.f, false };
}

struct Outcome {
    int bothRun = 0;      // NPCs both games ran at once for more than 15 s
    int neitherRuns = 0;  // NPCs neither game ran for more than 3 s
    int apart = 0;        // NPCs more than 5 m apart for more than 8 s (not one still on its legs)
    int lifeApart = 0;    // at the end: dead or down in one game only
    int placeApart = 0;   // at the end: more than 2.5 m apart
    int handOvers = 0;
    int errands = 0, errandsCut = 0; // guards sick or lured somewhere; of those, taken off it halfway though no one was after them
    // Guards who have noticed one player all the way (and not the other): how often, in how many of them no game that
    // could act on it ran the guard within half a second, and how long they stood there not reacting, in all.
    int noticed = 0, deaf = 0;
    double deafTime = 0.0;
    double besideTime = 0.0, besideWrong = 0.0; // NPC-seconds within 15 m of a fight; of those, run by the game it isn't in
    double nearTime = 0.0, nearTheirs = 0.0; // NPC-seconds within 4 m of one player only; of those, run by the other's game
    double seconds = 0.0;
    size_t npcs = 0;
    std::string why;
    bool Bad() const { return bothRun || neitherRuns || apart || lifeApart || placeApart || !why.empty(); }
};

Outcome Play(const MapScene& p_Map, const SceneDesc& p_Scene, int p_HostStart, int p_ClientStart, uint32_t p_Seed, double p_Length) {
    Outcome r;
    const Shape s_Shape = ShapeOf(p_Map);
    std::mt19937 s_Rng(p_Seed);
    const auto s_Rand = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(s_Rng); };

    // The crowd over the map: closer together on a small, crowded one.
    FakeWorld::columns = std::max(1.f, std::ceil(std::sqrt(static_cast<float>(s_Shape.npcs))));
    FakeWorld::spacing = s_Shape.size / FakeWorld::columns;

    auto s_Net = SimNetwork::Create(p_Seed);
    FakeWorld s_Worlds[2] = { FakeWorld("host"), FakeWorld("client") };
    SessionConfig s_Config;
    // Every third session over a poor internet link, the rest on one PC: the detail as the mod sets it for each.
    const bool s_Poor = p_Seed % 3 == 2;
    s_Config.quality = s_Poor ? 4 : 3;

    if (std::getenv("MAPS_OLDEYES"))
        s_Config.fightJoinRange = 0.f;

    // Tried out: MAPS_TUNE="near nearkeep claim release hosttake hold stick"
    if (const char* s_Tune = std::getenv("MAPS_TUNE")) {
        double v[7] {};
        if (std::sscanf(s_Tune, "%lf %lf %lf %lf %lf %lf %lf", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6) == 7) {
            s_Config.ownerNearClaimRange = static_cast<float>(v[0]);
            s_Config.ownerNearKeepRange = static_cast<float>(v[1]);
            s_Config.ownerClaimRange = static_cast<float>(v[2]);
            s_Config.ownerReleaseRange = static_cast<float>(v[3]);
            s_Config.ownerHostTakeRange = static_cast<float>(v[4]);
            s_Config.ownerHoldTime = v[5];
            s_Config.sightStick = v[6];
        }
    }
    Session s_Host(s_Worlds[0], s_Config), s_Client(s_Worlds[1], s_Config);
    s_Net->config = s_Poor ? SimNetwork::LinkConfig { 0.03, 0.14, 0.03, 0.01, false } : SimNetwork::LinkConfig { 0.0, 0.004, 0.0, 0.0, false };

    const bool s_OldEyes = std::getenv("MAPS_OLDEYES") != nullptr; // by distance and angle, no joining of fights: how it was

    for (auto& w : s_Worlds) {
        w.logLevel = std::getenv("MAPS_TRACE") ? LogLevel::Debug : LogLevel::Error;
        w.LoadScene(p_Scene, s_Shape.npcs, 0.f);
        w.faceWalk = true;
        w.walls = true;
        w.legsOneIn = 12;
        w.eyes = !s_OldEyes;
    }

    MsgPlayerState s_States[2];
    std::map<uint64_t, double> s_DeafSince[2];
    // Guards fighting one player for 10 to 25 s: who, until when.
    std::map<uint64_t, std::pair<int, double>> s_FightsOn;
    std::mt19937 s_FightRng(p_Seed ^ 0xF167);
    double s_NextFight = 20.0;

    // Some come into the mission later, in each game at its own moment.
    std::map<uint64_t, std::pair<NpcState, std::array<double, 2>>> s_Late;

    for (int i = 0; i < s_Shape.npcs; ++i) {
        if (!s_Shape.empty && i % 12 != 5)
            continue;

        const uint64_t s_Id = 0x1000 + i;
        const double s_At = s_Rand(5.f, 60.f);
        s_Late[s_Id] = { s_Worlds[0].npcs[s_Id], { s_At + s_Rand(0.f, 6.f), s_At + s_Rand(0.f, 6.f) } };
        s_Worlds[0].npcs.erase(s_Id);
        s_Worlds[1].npcs.erase(s_Id);
    }

    for (int i = 0; i < 2; ++i)
        s_Worlds[i].targets = { 0x1001, 0x1000 + static_cast<uint64_t>(s_Shape.npcs / 2) };

    // The starting places, round the map's edge, one in three inside.
    const auto s_Start = [&](int p_Index) {
        const float s_Angle = 6.2831853f * static_cast<float>(p_Index) / static_cast<float>(p_Map.starts);
        const float s_R = s_Shape.size * (p_Index % 3 == 2 ? 0.2f : 0.5f);
        return Vec3 { s_Shape.size * 0.5f + s_R * std::cos(s_Angle), 0.f, s_Shape.size * 0.5f + s_R * std::sin(s_Angle) };
    };
    s_Worlds[0].player.pos = s_Start(p_HostStart);
    s_Worlds[1].player.pos = s_Start(p_ClientStart) + Vec3 { 1.f, 0.f, 0.f };

    s_Host.OnLocalSceneLoaded();
    s_Client.OnLocalSceneLoaded();
    s_Host.Host(s_Net->Open(c_Host));
    s_Client.Join(s_Net->Open(c_Client), c_Host, 0.0);
    Session* s_Sessions[2] = { &s_Host, &s_Client };

    double t = 0.0;
    constexpr double dt = 1.0 / 30.0;
    // The network threads (LiveSocket.h): they tell when each packet came and what the line is like.
    s_Net->arrivals = true;
    s_Net->line = [&](const Endpoint&, LineState& p_Out) {
        p_Out = s_Poor ? LineState { 170.0, 90.0, 40.0, 6.0, t, 0.0 } : LineState { 2.0, 0.5, 1.0, 0.0, t, 0.0 };
        return true;
    };
    Vec3 s_Goal[2] = { s_Worlds[0].player.pos, s_Worlds[1].player.pos };
    float s_Speed[2] = { 1.5f, 1.5f };
    std::map<uint64_t, double> s_BothSince, s_NeitherSince, s_ApartSince;
    std::set<uint64_t> s_Both, s_Neither, s_Apart, s_HostHad;
    double s_NextEvent = 15.0, s_NextSample = 10.0;
    // Guards sick or lured somewhere in one game, for 5 to 35 s (sync fix 26). Dice of its own: the rest plays as before.
    struct OnErrand {
        int who = 0;
        bool sick = false, cut = false;
        double until = 0.0;
    };
    std::map<uint64_t, OnErrand> s_Errands;
    std::mt19937 s_ErrandRng(p_Seed ^ 0xE44A);
    double s_NextErrand = 12.0, s_NextErrandLook = 0.0;
    const bool s_NoErrands = std::getenv("MAPS_NOERRANDS") != nullptr; // told of none: how it was
    int s_Kills = 0;
    double s_BlackoutUntil = -1.0;
    const double s_Quiet = p_Length - 75.0; // nothing new from here on: everything must come together

    const auto s_Pick = [&](int p_Who, float p_Reach) -> uint64_t {
        std::vector<uint64_t> s_Near;

        for (const auto& [s_Id, s_Npc] : s_Worlds[p_Who].npcs)
            if (s_Npc.Alive() && !(s_Npc.flags & NpcFlag_Pacified) && Distance(s_Npc.xf.pos, s_Worlds[p_Who].player.pos) < p_Reach)
                s_Near.push_back(s_Id);

        return s_Near.empty() ? 0 : s_Near[s_Rng() % s_Near.size()];
    };

    while (t < p_Length) {
        t += dt;
        s_Net->SetTime(t);

        for (int i = 0; i < 2; ++i) {
            for (auto s_It = s_Late.begin(); s_It != s_Late.end(); ++s_It)
                if (s_It->second.second[i] <= t) {
                    s_Worlds[i].npcs.emplace(s_It->first, s_It->second.first);
                    s_It->second.second[i] = 1e18;
                }

            s_Worlds[i].StepNpcs(static_cast<float>(dt));

            // The player walks (or runs) from place to place; now and then to the partner, or stands.
            auto& s_Player = s_Worlds[i].player.pos;
            const Vec3 s_To = s_Goal[i] - s_Player;

            if (const float s_D = Length(s_To); s_D > 0.5f)
                s_Player = s_Player + s_To * (std::min(s_D, s_Speed[i] * static_cast<float>(dt)) / s_D);
            else if (s_Rng() % 150 == 0) {
                const int s_What = s_Rng() % 5;
                s_Goal[i] = s_What == 0 ? s_Worlds[1 - i].player.pos + Vec3 { 1.5f, 0.f, 1.f }
                                        : Vec3 { s_Rand(0.f, s_Shape.size), 0.f, s_Rand(0.f, s_Shape.size) };
                s_Speed[i] = s_Rng() % 3 ? 1.6f : 4.f;
            }
        }

        if (t > s_NextEvent && t < s_Quiet && s_Host.Synced() && s_Client.Synced()) {
            s_NextEvent = t + s_Rand(2.f, 9.f);
            const int w = s_Rng() % 2;

            switch (s_Rng() % 9) {
                case 0: // a kill (one in three held by a scripted act a while in the other game)
                case 1:
                    if (const uint64_t s_Id = s_Pick(w, 25.f); s_Id && s_Kills < s_Shape.npcs / 8) {
                        ++s_Kills;
                        if (s_Rng() % 3 == 0)
                            s_Worlds[1 - w].killFails[s_Id] = s_Rng() % 5;
                        s_Worlds[w].npcs[s_Id].flags &= ~NpcFlag_Alive;
                        if (std::getenv("MAPS_TRACE"))
                            s_Worlds[w].Log(LogLevel::Info, "SIM", "t=" + std::to_string(t) + " KILL " + std::to_string(s_Id) + " fails there " + std::to_string(s_Worlds[1 - w].killFails[s_Id]));
                    }
                    break;
                case 2: // a knock-out
                    if (const uint64_t s_Id = s_Pick(w, 6.f))
                    {
                        s_Worlds[w].npcs[s_Id].flags |= NpcFlag_Pacified;
                        if (std::getenv("MAPS_TRACE"))
                            s_Worlds[w].Log(LogLevel::Info, "SIM", "t=" + std::to_string(t) + " KO " + std::to_string(s_Id));
                    }
                    break;
                case 3: // calm business in one game: sick, curious
                    if (const uint64_t s_Id = s_Pick(w, 40.f))
                        s_Sessions[w]->ClaimNpc(s_Id, t, 40.0, s_Rng() % 2 ? "is in our game's Actorsick" : "is in our game's Investigate_Curious");
                    break;
                case 4: // spotted, a chase
                    if (const uint64_t s_Id = s_Pick(w, 25.f))
                        s_Sessions[w]->ClaimNpc(s_Id, t, 40.0, "is in our game's Spotted");
                    break;
                case 5: // someone opens fire: trespassing and in combat a while
                case 6: {
                    MsgPlayerState s_State;
                    if (s_Rng() % 2)
                        s_State.threat = Threat_Combat;
                    else if (s_FightRng() % 2)
                        s_State.flags = PlayerFlag_Trespassing;
                    s_Sessions[w]->SetLocalPlayerState(s_State);
                    s_States[w] = s_State;
                    break;
                }
                case 7: // both run to each other
                    s_Goal[0] = s_Goal[1] = s_Worlds[w].player.pos;
                    break;
                case 8: // the client's game drops out of the mission's sync a moment
                    if (s_Rng() % 3 == 0) {
                        s_Worlds[1].inScene = false;
                        s_BlackoutUntil = t + 0.4;
                        if (std::getenv("MAPS_TRACE"))
                            for (auto& x : s_Worlds) x.Log(LogLevel::Info, "SIM", "t=" + std::to_string(t) + " BLACKOUT");
                    }
                    break;
            }
        }

        if (t > s_NextErrand && t < s_Quiet && s_Host.Synced() && s_Client.Synced()) {
            s_NextErrand = t + 3.0 + s_ErrandRng() % 5;
            const int w = s_ErrandRng() % 2;
            std::vector<uint64_t> s_Near;

            // One this game runs itself, up to 30 m off.
            for (const auto& [s_Id, s_Npc] : s_Worlds[w].npcs)
                if (s_Npc.Alive() && !(s_Npc.flags & NpcFlag_Pacified) && !s_Worlds[w].puppets.count(s_Id) && s_Worlds[1 - w].puppets.count(s_Id) && !s_Errands.count(s_Id) &&
                    Distance(s_Npc.xf.pos, s_Worlds[w].player.pos) < 30.f)
                    s_Near.push_back(s_Id);

            if (!s_Near.empty()) {
                const uint64_t s_Id = s_Near[s_ErrandRng() % s_Near.size()];
                s_Errands[s_Id] = { w, s_ErrandRng() % 2 == 0, false, t + 5.0 + s_ErrandRng() % 31 };
                ++r.errands;
            }
        }

        if (t >= s_NextErrandLook) {
            s_NextErrandLook = t + 0.5;

            for (auto s_It = s_Errands.begin(); s_It != s_Errands.end();) {
                const auto s_Npc = s_Worlds[s_It->second.who].npcs.find(s_It->first);

                if (t > s_It->second.until || s_Npc == s_Worlds[s_It->second.who].npcs.end() || !s_Npc->second.Alive() || (s_Npc->second.flags & NpcFlag_Pacified)) {
                    r.errandsCut += s_It->second.cut ? 1 : 0;
                    s_It = s_Errands.erase(s_It);
                    continue;
                }

                // (The game only says so of one its own AI runs.)
                if (s_Worlds[s_It->second.who].puppets.count(s_It->first))
                    s_It->second.cut = true;
                else if (!s_NoErrands)
                    s_Sessions[s_It->second.who]->NpcErrand(s_It->first, s_It->second.sick, t);

                ++s_It;
            }
        }

        // Fights: one a game runs itself, near its player.
        if (t > s_NextFight && t < s_Quiet && s_Host.Synced() && s_Client.Synced()) {
            s_NextFight = t + 15.0 + s_FightRng() % 15;
            const int w = s_FightRng() % 2;

            for (const auto& [s_Id, s_Npc] : s_Worlds[w].npcs)
                if (s_Npc.Alive() && !(s_Npc.flags & NpcFlag_Pacified) && !s_Worlds[w].puppets.count(s_Id) && s_Worlds[1 - w].puppets.count(s_Id) && !s_FightsOn.count(s_Id) &&
                    Distance(s_Npc.xf.pos, s_Worlds[w].player.pos) < 15.f) {
                    s_FightsOn[s_Id] = { w, t + 10.0 + s_FightRng() % 16 };
                    break;
                }
        }

        for (auto s_It = s_FightsOn.begin(); s_It != s_FightsOn.end();) {
            FakeWorld& s_In = s_Worlds[s_It->second.first];
            NpcState& s_Npc = s_In.npcs[s_It->first];
            const bool s_Over = t > s_It->second.second || !s_Npc.Alive() || (s_Npc.flags & NpcFlag_Pacified) || s_In.puppets.count(s_It->first);
            s_Npc.tension = s_Over ? 1 : 8;
            s_It = s_Over ? s_FightsOn.erase(s_It) : std::next(s_It);
        }

        for (int w = 0; w < 2; ++w) {
            s_Worlds[w].alerts.clear();

            for (const auto& [s_Id, s_Fight] : s_FightsOn)
                if (s_Fight.first == w)
                    s_Worlds[w].alerts.push_back({ s_Id, 8 });

            s_Worlds[w].StepEyes(static_cast<float>(dt), s_States[w]);
        }

        for (int w = 0; w < 2 && s_Host.Synced() && s_Client.Synced(); ++w)
            for (const auto& [s_Id, s_How] : s_Worlds[w].noticed) {
                const auto s_Other = s_Worlds[1 - w].noticed.find(s_Id);

                // (One that has noticed both can only see to one of them.)
                if (s_How.first < 1.f || s_FightsOn.count(s_Id) || (s_Other != s_Worlds[1 - w].noticed.end() && s_Other->second.first > 0.f) || !s_Worlds[1 - w].npcs.count(s_Id)) {
                    s_DeafSince[w].erase(s_Id);
                    continue;
                }

                auto [s_It, s_New] = s_DeafSince[w].emplace(s_Id, t);
                r.noticed += s_New ? 1 : 0;

                if (s_It->second < 0.0 || !s_Worlds[w].puppets.count(s_Id)) {
                    if (s_It->second > 0.0)
                        s_It->second = 1e9; // ours to run: it can act
                    continue;
                }

                r.deafTime += dt;

                if (t - s_It->second > 0.5) {
                    ++r.deaf;

                    if (std::getenv("MAPS_TRACE"))
                        std::fprintf(stderr, "DEAF t=%.1f %llx noticed %s, legs %zu %zu, %.1f m and %.1f m\n", t, static_cast<unsigned long long>(s_Id), w ? "client" : "host",
                            s_Worlds[0].legsUntil.count(s_Id), s_Worlds[1].legsUntil.count(s_Id), Distance(s_Worlds[w].npcs[s_Id].xf.pos, s_Worlds[w].player.pos),
                            Distance(s_Worlds[w].npcs[s_Id].xf.pos, s_Worlds[1 - w].player.pos));

                    s_It->second = -1.0;
                }
            }

        if (s_BlackoutUntil > 0.0 && t > s_BlackoutUntil) {
            s_Worlds[1].inScene = true;
            s_BlackoutUntil = -1.0;
        }

        s_Host.Tick(t, static_cast<float>(dt));
        s_Client.Tick(t, static_cast<float>(dt));

        if (t < s_NextSample)
            continue;

        s_NextSample = t + 0.5;

        if (!s_Host.Synced() || !s_Client.Synced()) {
            s_BothSince.clear();
            s_NeitherSince.clear();
            s_ApartSince.clear();
            continue;
        }

        for (const auto& [s_Id, s_Npc] : s_Worlds[0].npcs) {
            const auto s_It = s_Worlds[1].npcs.find(s_Id);

            if (s_It == s_Worlds[1].npcs.end())
                continue;

            const auto s_Up = [](const NpcState& n) { return n.Alive() && !(n.flags & NpcFlag_Pacified); };
            const bool s_HostP = s_Worlds[0].puppets.count(s_Id) != 0, s_ClientP = s_Worlds[1].puppets.count(s_Id) != 0;
            const bool s_BothUp = s_Up(s_Npc) && s_Up(s_It->second);

            if (s_BothUp && s_HostP != (s_HostHad.count(s_Id) != 0)) {
                ++r.handOvers;
                if (s_HostP) s_HostHad.insert(s_Id); else s_HostHad.erase(s_Id);
            }

            const auto s_Track = [&](bool p_Now, std::map<uint64_t, double>& p_Since, std::set<uint64_t>& p_Out, double p_Limit) {
                if (!p_Now)
                    p_Since.erase(s_Id);
                else if (t - p_Since.emplace(s_Id, t).first->second > p_Limit && p_Out.insert(s_Id).second && std::getenv("MAPS_TRACE"))
                    std::fprintf(stderr, "t=%.1f %s %llx\n", t, &p_Out == &s_Both ? "BOTH RUN" : &p_Out == &s_Neither ? "NEITHER RUNS" : "APART", (unsigned long long)s_Id);
            };
            for (int i = 0; s_BothUp && i < 2; ++i) {
                if (Distance(s_Npc.xf.pos, s_Worlds[i].player.pos) < 4.f && Distance(s_Npc.xf.pos, s_Worlds[1 - i].player.pos) > 15.f) {
                    r.nearTime += 0.5;
                    r.nearTheirs += (i ? s_ClientP : s_HostP) ? 0.5 : 0.0;
                }
            }

            // Beside a fight in one game only.
            if (s_BothUp && s_HostP != s_ClientP && !s_FightsOn.count(s_Id)) {
                bool s_In[2] = { false, false };

                for (const auto& [s_Fighter, s_Fight] : s_FightsOn)
                    if (t > s_Fight.second - 7.0 && Distance(s_Worlds[s_Fight.first].npcs[s_Fighter].xf.pos, s_Npc.xf.pos) < 15.f) // (well under way)
                        s_In[s_Fight.first] = true;

                if (s_In[0] != s_In[1]) {
                    r.besideTime += 0.5;
                    r.besideWrong += (s_In[0] ? s_HostP : s_ClientP) ? 0.5 : 0.0;
                }
            }

            const bool s_Legs = s_Worlds[0].legsUntil.count(s_Id) || s_Worlds[1].legsUntil.count(s_Id);
            s_Track(s_BothUp && !s_HostP && !s_ClientP, s_BothSince, s_Both, 15.0);
            s_Track(s_BothUp && s_HostP && s_ClientP, s_NeitherSince, s_Neither, 3.0);
            s_Track(s_BothUp && !s_Legs && s_HostP != s_ClientP && Distance(s_Npc.xf.pos, s_It->second.xf.pos) > 5.f, s_ApartSince, s_Apart, 8.0);
        }
    }

    if (std::getenv("MAPS_TRACE"))
        for (const auto& w : s_Worlds)
            for (const auto& l : w.logLines)
                std::fprintf(stderr, "%c %s\n", w.name[0], l.c_str());

    r.bothRun = static_cast<int>(s_Both.size());
    r.neitherRuns = static_cast<int>(s_Neither.size());
    r.apart = static_cast<int>(s_Apart.size());
    r.seconds = p_Length;
    r.npcs = s_Worlds[0].npcs.size();

    if (!s_Host.Synced() || !s_Client.Synced())
        r.why = "not together at the end";

    if (s_Worlds[0].npcs.size() != s_Worlds[1].npcs.size() || s_Worlds[0].npcs.size() != static_cast<size_t>(s_Shape.npcs))
        r.why += " not the same NPCs";

    for (const auto& [s_Id, s_Npc] : s_Worlds[0].npcs) {
        const NpcState& s_Theirs = s_Worlds[1].npcs[s_Id];
        const bool s_Down = !s_Npc.Alive() || (s_Npc.flags & NpcFlag_Pacified), s_TheirsDown = !s_Theirs.Alive() || (s_Theirs.flags & NpcFlag_Pacified);
        const bool s_LifeApart = s_Npc.Alive() != s_Theirs.Alive() || s_Down != s_TheirsDown;
        r.lifeApart += s_LifeApart ? 1 : 0;

        if (s_LifeApart && std::getenv("MAPS_TRACE"))
            std::fprintf(stderr, "LIFE %llx host alive %d flags %d, client alive %d flags %d\n", static_cast<unsigned long long>(s_Id), s_Npc.Alive(), s_Npc.flags,
                s_Theirs.Alive(), s_Theirs.flags);

        if (!s_Down && !s_TheirsDown && Distance(s_Npc.xf.pos, s_Theirs.xf.pos) > 2.5f)
            ++r.placeApart;
    }

    FakeWorld::columns = 5.f;
    FakeWorld::spacing = 40.f;
    return r;
}
}

// Every scene: at a location the mod knows by name, told from every other scene, and every brick
// set it comes with sent and read back whole, matched with itself (in any order), and not with
// another set of the scene's.
TEST(Maps_EveryMissionIsRecognised) {
    std::set<std::string> s_Unnamed, s_NoShape;
    size_t s_VariantsSeen = 0;

    for (size_t i = 0; i < c_MapCount; ++i) {
        const auto s_Variants = Variants(c_Maps[i]);
        const std::string s_Folder = s_Variants[0].Location();

        if (s_Folder.empty() || LocationDisplayName(s_Folder) == s_Folder)
            s_Unnamed.insert(c_Maps[i].scene);

        if (!ShapeOf(c_Maps[i]).npcs)
            s_NoShape.insert(s_Folder);

        for (size_t v = 0; v < s_Variants.size(); ++v) {
            ++s_VariantsSeen;
            MsgSceneInfo s_Info;
            s_Info.scene = s_Variants[v];
            const auto s_Bytes = Encode(s_Info);
            CHECK_MSG(s_Bytes.size() <= kMaxMessageSize, "%s: %zu bytes", c_Maps[i].scene, s_Bytes.size());
            MsgSceneInfo s_Back;
            CHECK_MSG(Decode(s_Bytes, s_Back) && s_Back.scene.SameAs(s_Variants[v]), "%s variant %zu lost on the way", c_Maps[i].scene, v);
            SceneDesc s_Turned = s_Variants[v];
            std::reverse(s_Turned.bricks.begin(), s_Turned.bricks.end());
            CHECK(s_Turned.SameAs(s_Variants[v]));

            for (size_t u = v + 1; u < s_Variants.size(); ++u)
                CHECK_MSG(!s_Variants[u].SameAs(s_Variants[v]), "%s: variants %zu and %zu taken for one", c_Maps[i].scene, v, u);
        }

        for (size_t k = i + 1; k < c_MapCount; ++k)
            CHECK_MSG(!Variants(c_Maps[k])[0].SameAs(s_Variants[0]), "%s taken for %s", c_Maps[k].scene, c_Maps[i].scene);
    }

    for (const auto& s_Scene : s_Unnamed)
        CHECK_MSG(false, "no name for %s", s_Scene.c_str());

    CHECK(s_NoShape.empty());
    CHECK(c_MapCount >= 148 && s_VariantsSeen >= 330);
}

TEST(Maps_ObjectiveItemsStayForBoth) {
    CHECK(IsObjectiveItem("8521184b-4899-4e63-b9d0-e0bf830706a3")); // Sapienza, The Author
    CHECK(IsObjectiveItem("74A4F6EE-B465-437C-BEF9-3A67C9932853")); // Marrakesh, A House Built on Sand; any case
    CHECK(!IsObjectiveItem("fd56a934-f402-4b02-bdf7-9bf3d6ed9a2b")); // an outfit
    CHECK(!IsObjectiveItem(""));
    CHECK(std::is_sorted(std::begin(c_ObjectiveItems), std::end(c_ObjectiveItems)));
}

// MAPS_FULL=1: every scene from every pair of starting places (hours of play, minutes to run);
// MAPS_PART=k/n runs a part. Otherwise one session on each story location, to keep the suite quick.
TEST(Maps_EveryStartingPairStaysInSync) {
    const bool s_Full = std::getenv("MAPS_FULL") != nullptr;
    unsigned s_Part = 0, s_Parts = 1;

    if (const char* s_Text = std::getenv("MAPS_PART"))
        std::sscanf(s_Text, "%u/%u", &s_Part, &s_Parts);

    const char* s_Only = std::getenv("MAPS_ONLY");
    const double s_Length = std::getenv("MAPS_SECONDS") ? std::atof(std::getenv("MAPS_SECONDS")) : s_Full ? 240.0 : 130.0;
    std::set<std::string> s_Seen;
    unsigned s_Count = 0, s_Bad = 0;
    double s_Played = 0.0, s_NpcMinutes = 0.0;
    int s_HandOvers = 0;
    double s_Near = 0.0, s_NearTheirs = 0.0;
    int s_Errands = 0, s_Cut = 0;
    int s_Noticed = 0, s_Deaf = 0;
    double s_DeafTime = 0.0, s_Beside = 0.0, s_BesideWrong = 0.0;
    std::map<std::string, std::array<double, 8>> s_ByPlace;

    for (size_t i = 0; i < c_MapCount; ++i) {
        const auto s_Variants = Variants(c_Maps[i]);
        const std::string s_Folder = s_Variants[0].Location();

        if (s_Only && !std::strstr(c_Maps[i].scene, s_Only))
            continue;

        if (!s_Full && !s_Only && (!c_Maps[i].story || !s_Seen.insert(s_Folder).second))
            continue;

        for (int a = 0; a < c_Maps[i].starts; ++a)
            for (int b = 0; b < c_Maps[i].starts; ++b) {
                if (!s_Full && (a != 0 || b != c_Maps[i].starts / 2))
                    continue;

                const unsigned n = s_Count++;

                // MAPS_STARTS=a/b: only that pair (to look into one session).
                if (int s_A = 0, s_B = 0; std::getenv("MAPS_STARTS") && std::sscanf(std::getenv("MAPS_STARTS"), "%d/%d", &s_A, &s_B) == 2 && (a != s_A || b != s_B))
                    continue;

                if (n % s_Parts != s_Part)
                    continue;

                const uint32_t s_Seed = std::getenv("MAPS_SEED") ? static_cast<uint32_t>(std::atoi(std::getenv("MAPS_SEED")))
                    : (std::getenv("MAPS_SEEDBASE") ? static_cast<uint32_t>(std::atoi(std::getenv("MAPS_SEEDBASE"))) : 7000) + n;
                const Outcome r = Play(c_Maps[i], s_Variants[(a + b) % s_Variants.size()], a, b, s_Seed, s_Length);
                s_Played += r.seconds;
                s_NpcMinutes += r.npcs * r.seconds / 60.0;
                s_HandOvers += r.handOvers;
                s_Near += r.nearTime;
                s_NearTheirs += r.nearTheirs;
                s_Errands += r.errands;
                s_Cut += r.errandsCut;
                s_Noticed += r.noticed;
                s_Deaf += r.deaf;
                s_DeafTime += r.deafTime;
                s_Beside += r.besideTime;
                s_BesideWrong += r.besideWrong;
                auto& s_Row = s_ByPlace[LocationDisplayName(s_Folder)];
                s_Row[0] += 1; s_Row[1] += r.bothRun; s_Row[2] += r.neitherRuns; s_Row[3] += r.apart; s_Row[4] += r.lifeApart;
                s_Row[5] += r.placeApart; s_Row[6] += r.handOvers; s_Row[7] += r.Bad();

                if (s_Full && s_Count % 50 == 0)
                    std::fflush(stdout);

                if (r.Bad()) {
                    ++s_Bad;

                    if (s_Bad <= 25)
                        std::printf("    %s starts %d/%d seed %u: both run %d, neither %d, apart %d, life differs %d, end places differ %d %s\n", c_Maps[i].scene, a, b,
                            s_Seed, r.bothRun, r.neitherRuns, r.apart, r.lifeApart, r.placeApart, r.why.c_str());
                }
            }
    }

    if (s_Full || s_Only)
        for (const auto& [s_Name, s_Row] : s_ByPlace)
            std::printf("    MAP %-22s sessions %4.0f bad %3.0f | both-run %3.0f neither %3.0f apart %4.0f life %2.0f end-places %3.0f | hand-overs %.0f\n", s_Name.c_str(),
                s_Row[0], s_Row[7], s_Row[1], s_Row[2], s_Row[3], s_Row[4], s_Row[5], s_Row[6]);

    std::printf("    %.1f hours played, %.2f hand-overs per 100 NPC-minutes; an NPC right by one player was run by the other's game %.1f%% of the time\n", s_Played / 3600.0,
        s_NpcMinutes > 0 ? s_HandOvers * 100.0 / s_NpcMinutes : 0.0, s_Near > 0 ? s_NearTheirs * 100.0 / s_Near : 0.0);
    std::printf("    %d guards sick or lured somewhere, %d of them (%.1f%%) taken off it halfway\n", s_Errands, s_Cut, s_Errands ? 100.0 * s_Cut / s_Errands : 0.0);
    std::printf("    a guard had noticed one of the players all the way %d times; %d of them (%.1f%%) he couldn't act on it for over half a second (%.0f s in all)\n",
        s_Noticed, s_Deaf, s_Noticed ? 100.0 * s_Deaf / s_Noticed : 0.0, s_DeafTime);
    std::printf("    someone beside a fight was run by the game it wasn't in %.1f%% of the time (%.0f of %.0f s)\n", s_Beside > 0 ? 100.0 * s_BesideWrong / s_Beside : 0.0, s_BesideWrong, s_Beside);
    CHECK_MSG(s_Bad == 0, "%u sessions ended or ran out of step", s_Bad);
}

// ---- How an NPC run by the other game moves here, frame by frame -------------------------------------
namespace {
struct Motion {
    double lag = 0.0;       // how far behind the other game it is shown, seconds (average)
    float worstJump = 0.f;  // furthest it moved in one frame beyond what it walks, metres
    double uneven = 0.0;    // share of frames it stood still or moved at over twice its speed
};

// The host's NPC walks by the client; the host at 140 fps, the client at 75 (as in split-screen
// logs). p_Hitch: a freeze this long every 20 s in both games. p_Range: how far the client's 47 is.
Motion WatchWalker(const SessionConfig& p_Config, double p_Hitch, float p_Range, double p_Length = 60.0, bool p_Crowd = false) {
    auto s_Net = SimNetwork::Create(5);
    s_Net->config = { 0.0, 0.001, 0.0, 0.0, false };
    FakeWorld w[2] = { FakeWorld("host"), FakeWorld("client") };
    const SceneDesc s_Scene { "assembly:/_pro/scenes/missions/bangkok/_scene_tiger.entity", { "x" }, "t" };
    FakeWorld::spacing = p_Crowd ? 7.f : 12.f;
    FakeWorld::columns = p_Crowd ? 17.f : 8.f;

    for (auto& x : w) {
        x.logLevel = LogLevel::Error;
        x.LoadScene(s_Scene, p_Crowd ? 300 : 64, 0.f);
        x.blind = true;
        Pose p;
        p.rotations.assign(60, Quat {});
        for (const auto& [s_Id, s_Npc] : x.npcs)
            x.npcPoses[s_Id] = p;
    }

    Session h(w[0], p_Config), c(w[1], p_Config);
    w[0].player.pos = FakeWorld::Center(0x1000) + Vec3 { 0.f, 0.f, -200.f };
    w[1].player.pos = FakeWorld::Center(0x1000 + 27) + Vec3 { p_Range, 0.f, 0.f };
    // Nothing handed over: the host runs them all.
    h.Config().ownerClaimRange = c.Config().ownerClaimRange = 0.f;
    h.Config().ownerNearClaimRange = c.Config().ownerNearClaimRange = 0.f;
    h.OnLocalSceneLoaded();
    c.OnLocalSceneLoaded();
    h.Host(s_Net->Open(c_Host));
    c.Join(s_Net->Open(c_Client), c_Host, 0.0);

    const uint64_t s_Watch = 0x1000 + 27;
    Motion m;
    double s_Next[2] = { 0.0, 0.0 }, s_Last[2] = { 0.0, 0.0 };
    std::vector<std::pair<double, Vec3>> s_Truth;
    Vec3 s_Prev {};
    bool s_HavePrev = false;
    size_t s_Frames = 0, s_Uneven = 0;
    double s_LagSum = 0.0;

    while (s_Last[0] < p_Length) {
        const int i = s_Next[0] <= s_Next[1] ? 0 : 1;
        const double t = s_Next[i], dt = t - s_Last[i];
        s_Last[i] = t;
        s_Net->SetTime(t);
        w[i].StepNpcs(static_cast<float>(dt));

        // (Their animation: something in it changes every frame, as a walk's does.)
        if (i == 0)
            for (auto& [s_Id, s_Pose] : w[0].npcPoses)
                for (int b = 3; b < (p_Crowd ? 48 : 4); ++b)
                    s_Pose.rotations[b] = Normalize({ static_cast<float>(std::sin(t * 6.0 + b)) * 0.3f, 0.f, 0.f, 1.f });

        (i ? c : h).Tick(t, static_cast<float>(dt));

        if (i == 0)
            s_Truth.emplace_back(t, w[0].npcs[s_Watch].xf.pos);
        else if (t > 15.0 && w[1].puppets.count(s_Watch)) {
            const Vec3 s_Now = w[1].npcs[s_Watch].xf.pos;

            if (s_HavePrev && dt < 0.03) {
                const float s_Moved = Distance(s_Now, s_Prev), s_Walk = 1.2f * static_cast<float>(dt);
                m.worstJump = std::max(m.worstJump, s_Moved - s_Walk);
                s_Uneven += s_Moved < 0.25f * s_Walk || s_Moved > 2.f * s_Walk ? 1 : 0;
                ++s_Frames;
                // The moment the host's stood nearest to there.
                double s_Best = 1e9, s_At = t;
                for (size_t k = s_Truth.size(); k-- > 0 && t - s_Truth[k].first < 1.0;)
                    if (const double d = Distance(s_Truth[k].second, s_Now); d < s_Best) { s_Best = d; s_At = s_Truth[k].first; }
                s_LagSum += t - s_At;
            }

            s_Prev = s_Now;
            s_HavePrev = true;
        }

        const double s_Frame = i ? 1.0 / 75.0 : 1.0 / 140.0;
        const bool s_Hitches = p_Hitch > 0.0 && std::fmod(t, 20.0) + s_Frame >= 20.0;
        s_Next[i] = t + (s_Hitches ? p_Hitch : s_Frame);
    }

    if (p_Crowd) {
        const auto s_Stats = h.Status().stats;
        std::printf("    crowd: %.0f kbps out, %llu deferred, %llu dropped of %llu packets, %zu puppets posed\n", s_Stats.bytesSent * 8.0 / 1000.0 / p_Length,
            static_cast<unsigned long long>(s_Stats.unreliableDeferred), static_cast<unsigned long long>(s_Stats.unreliableDropped),
            static_cast<unsigned long long>(s_Stats.packetsSent), w[1].shownNpcPoses.size());
    }

    m.lag = s_Frames ? s_LagSum / s_Frames : 9.0;
    m.uneven = s_Frames ? static_cast<double>(s_Uneven) / s_Frames : 1.0;
    FakeWorld::columns = 5.f;
    FakeWorld::spacing = 40.f;
    return m;
}

// As the plugin sets it for split-screen (HitmanCoop.cpp, c_Quality).
SessionConfig SplitScreenConfig(bool p_Before = false) {
    SessionConfig c;
    c.npcPoseMax = 96;
    c.npcPoseRange = 90.f;
    c.npcInterval = 1.0 / 20.0;
    c.npcPoseInterval = 1.0 / 15.0;

    if (!p_Before) {
        c.npcInterval = 1.0 / 30.0;
        c.npcPoseInterval = 1.0 / 20.0;
        c.npcPoseFullRate = 96;
        c.npcPoseNear = c.npcPoseMid = 95.f;
        c.npcPoseFullBudget = 12;
        c.npcFarRange = 95.f;
        c.npcMoveThreshold = 0.02f;
        c.interpolationMin = 0.06;
        c.avatarInterval = 1.0 / 60.0;
    }

    return c;
}
}

TEST(Motion15_WalkingNpcIsSmoothAndClose) {
    for (const float s_Range : { 9.f, 25.f, 45.f })
        for (const double s_Hitch : { 0.0, 0.17 }) {
            const Motion b = WatchWalker(SplitScreenConfig(true), s_Hitch, s_Range), m = WatchWalker(SplitScreenConfig(), s_Hitch, s_Range);
            std::printf("    %2.0f m away, %s: %.0f ms behind (was %.0f), worst jump %.3f m (was %.3f), uneven frames %.2f%% (was %.2f%%)\n", s_Range,
                s_Hitch > 0 ? "a 170 ms freeze every 20 s" : "no freezes", m.lag * 1000.0, b.lag * 1000.0, m.worstJump, b.worstJump, m.uneven * 100.0, b.uneven * 100.0);
            CHECK_MSG(m.lag < (s_Hitch > 0 ? 0.17 : 0.11), "%.0f ms behind", m.lag * 1000.0);
            CHECK_MSG(m.uneven < 0.005 && m.worstJump < 0.25f, "uneven %.2f%%, worst jump %.3f m", m.uneven * 100.0, m.worstJump);
        }
}

// As on a crowded map: 300 NPCs, 96 of them near and walking, 45 bones moving in each.
TEST(Motion15_CrowdStaysSmooth) {
    const Motion m = WatchWalker(SplitScreenConfig(), 0.0, 25.f, 40.0, true);
    CHECK_MSG(m.lag < 0.13, "%.0f ms behind", m.lag * 1000.0);
    CHECK_MSG(m.uneven < 0.01 && m.worstJump < 0.1f, "uneven %.2f%%, worst jump %.3f m", m.uneven * 100.0, m.worstJump);
}
