#pragma once
// What a code, a terminal or a console changed in the level, for both players (0.15.0 sync fix 25). These don't
// work like a lever: the player looks at them close up and types or picks, and nothing of that is an
// interaction the other game could do again. What comes of it is one yes or no of the level's ("Unlocked"),
// and that is what is shared: seen to turn on in one game, turned on in the other.
//
// Every such thing of every map was gone through in the level files (the keypads are one and the same thing on
// all maps). Left out: poker, interviews, posing for a photo and the like, which are one player's own.

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>

namespace coop {

struct LevelStateRow {
    uint64_t watch;   // the yes or no, by its id in the level files
    uint64_t act;     // what is told in the other game...
    const char* pin;  // ...and how
    const char* name;
};

// (In the order of the first number.)
inline constexpr LevelStateRow c_LevelStates[] = {
    { 0x076034F5C4729F3Bull, 0xB2A7DB4496EA0E48ull, "Signal", "Mendoza: the laser security switched off" },
    { 0x1144F83E82EFF87Cull, 0x83552C1FD225BC9Aull, "In", "a thing scanned with the camera" },
    { 0x15D58B4DBA5A4E02ull, 0x15D58B4DBA5A4E02ull, "SetTrue", "Haven Island: the tape looked at" },
    { 0x39AA65BA8E8C7F3Eull, 0xED1DC07B95E6D6BBull, "SetTrue", "Dubai: emergency funds paid out" },
    { 0x42484447AB581E4Full, 0x42484447AB581E4Full, "SetTrue", "Whittleton Creek: the microfilm studied" },
    { 0x484883484F055D43ull, 0x484883484F055D43ull, "SetTrue", "Chongqing: the button engineer fired" },
    { 0x49A671F5190EB576ull, 0x86B2261BDA8F6633ull, "SetTrue", "Dubai: security cameras switched off" },
    { 0x70CC069F5A50278Eull, 0x70CC069F5A50278Eull, "SetTrue", "Chongqing: the test subject dismissed" },
    { 0x71251D9A653147C2ull, 0x549E3825117B126Aull, "SetTrue", "New York: the stock market crashed" },
    { 0x76B349D61DC7516Full, 0x297642B82E5064A6ull, "SetTrue", "Dubai: the secret meeting rearranged" },
    { 0x826BAC7703F09133ull, 0x826BAC7703F09133ull, "SetTrue", "Hawke's Bay: the servers destroyed" },
    { 0x88C69CBEA014E159ull, 0x0E05670EB7D4A359ull, "SetTrue", "Dubai: the floor plan called up" },
    { 0xA5E8DD484AB1D32Bull, 0xA5E8DD484AB1D32Bull, "SetTrue", "a keypad: the right code" },
    { 0xBD688CD43C794247ull, 0xBD688CD43C794247ull, "SetTrue", "Chongqing: the guard fired" },
    { 0xE970EF13BAB5687Aull, 0x134AB936014B1A8Full, "SetTrue", "Dubai: the elevator doors opened" },
    { 0xF902D03DE03F622Full, 0xF902D03DE03F622Full, "SetTrue", "Chongqing: the safety engineer fired" },
};

inline const LevelStateRow* FindLevelState(uint64_t p_Watch) {
    const auto* s_It = std::lower_bound(std::begin(c_LevelStates), std::end(c_LevelStates), p_Watch,
        [](const LevelStateRow& p_Row, uint64_t p_Id) { return p_Row.watch < p_Id; });
    return s_It != std::end(c_LevelStates) && s_It->watch == p_Watch ? s_It : nullptr;
}

// One that is told, and isn't the yes or no itself.
inline bool ActsForLevelState(uint64_t p_Id) {
    return std::any_of(std::begin(c_LevelStates), std::end(c_LevelStates), [&](const LevelStateRow& p_Row) { return p_Row.act == p_Id && p_Row.act != p_Row.watch; });
}

// One of them, as it is in our game.
struct LevelStateSeen {
    bool known = false;
    bool on = false;
    bool told = false;   // by us: told again to a partner who comes back
    bool byPeer = false; // turned on here for the partner: not told back
};

// True (once): it has just turned on here, and not for the partner.
inline bool WatchLevelState(LevelStateSeen& p_State, bool p_On) {
    const bool s_Turned = p_State.known && !p_State.on && p_On;
    p_State.known = true;
    p_State.on = p_On;

    if (!s_Turned || p_State.byPeer)
        return false;

    return p_State.told = true;
}

// The partner's turned on. True: ours is to be turned on too.
inline bool PeerLevelState(LevelStateSeen& p_State) {
    if (!p_State.known || p_State.on || p_State.byPeer)
        return false;

    return p_State.byPeer = true;
}

} // namespace coop
