#pragma once

#include <cstdint>
#include <string>

// The dice of a mission's script, the same in both games (0.15.0 sync fix 17; the rules and their
// tests are in core, see coop/SharedDice.h).
//
// Nothing of the game's code is changed. Only values are set: a random timer's own shortest, longest
// and chance (its properties), and the one number the other three keep their dice in. Those numbers
// aren't properties, so they are only touched while the game's code is found to be, byte for byte,
// the code they were read from (3.290.1), and the thing's known properties lie where they should.
namespace ScriptDice {

enum Kind : uint8_t { None = 0, Timer, Ways, Selector, Speech, KindCount };

struct Thing {
    Kind kind = None;
    uint64_t key = 0;           // its place in the scene: the same in both games
    void* object = nullptr;     // ZEntityRef::m_pObj
    uint8_t* base = nullptr;    // the class's own start
    // A timer's properties.
    float* shortest = nullptr;
    float* longest = nullptr;
    float* chance = nullptr;
    char name[40] {};
};

// The game's code is what the raw numbers were read from (looked for once).
bool CodeKnown(Kind p_Kind);

// The level's, found by the walk through the scene; Ready once all are in.
void Clear();
void Add(const Thing& p_Thing);
void Ready();
bool IsReady();

// The seed both games agreed on: applied at once (0: none, the game's own dice again).
void SetSeed(uint32_t p_Seed);
uint32_t Seed();
// Every frame, with the game clock's value at the mission's start.
void Update(double p_MissionStart, bool p_Known, double p_Now);
// From the output pin hook, on whatever thread signals it.
void OnOutputPin(void* p_Object, uint32_t p_Pin);

std::string Describe();

}
