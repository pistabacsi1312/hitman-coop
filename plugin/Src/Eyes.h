#pragma once

#include <cstdint>
#include <string>

// What the game's own eyes make of 47, NPC by NPC. (0.15.0 sync fix 27)
//
// Two services of the game do this for every active NPC, several times a second, whoever runs its AI: one casts
// its field of view against what stands in the way and notes "has 47 in sight"; the other adds up how far it has
// noticed 47 (the arrow round the crosshair) from what 47 is doing, the distance, the disguise and the
// difficulty. The step the mod leaves out for a puppet (CrashGuards) comes after both: a puppet notices, it just
// does nothing about it. So this game knows which of the partner's NPCs would react to our 47.
namespace Eyes {

struct Look {
    bool known = false;
    bool sees = false;      // 47 is in its sight now
    float noticed = 0.f;    // 0 to 1 (all the way: it reacts)
};

// Whether the places it reads were found in this build of the game (looked for once, from its own code).
bool Known();
std::string Report();
// p_Knowledge: ZActor::m_pKnowledge.
Look At(const void* p_Knowledge);

} // namespace Eyes
