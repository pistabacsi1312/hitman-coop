#pragma once

// The pieces of the game's own code the mod looks for, in one place: looked up all together on a thread of the mod's
// own as the game starts (CrashGuards::LookAhead), so that none is searched for in the middle of a mission. Each such
// search goes through 100 MB of code: the first gun a partner put away, the first thing they found, stopped the game
// for 20 to 90 ms (split-screen logs of 29 December; sync fix 29).
namespace Patterns {

// ZWorldInventory's destroy (game 3.300.1; see DestroyWorldItem).
inline constexpr const char* ItemDestroy = "48 8B C4 41 54 48 83 EC ?? 48 89 58 18";
// An item's descriptor's repository id and its instance's (see ItemRepository).
inline constexpr const char* ItemIdFirst = "48 8B 81 68 FD FF FF 48 8B 48 20 48 8B 01 48 89 02 48 8B C2 C3";
inline constexpr const char* ItemIdSecond = "48 8B 81 68 FD FF FF 48 8B 48 28 48 8B 01 48 89 02 48 8B C2 C3";
// Where a door keeps whether it stands open (see LevelWalk::DoorCode).
inline constexpr const char* DoorOpenFlag = "48 83 EC 38 48 8B 81 38 02 00 00 F6 40 08 04 75 ?? 0F 57 C0 C7 81 44 03 00 00 02 00 00 00";
// Where a security camera keeps that it is destroyed.
inline constexpr const char* CameraState = "66 C7 83 00 01 00 00 00 00 C6 83 05 01 00 00 01 E8";
// What an item tells the level as 47 picks it up (see SignalPickedUp).
inline constexpr const char* PickedUp = "48 89 5C 24 08 57 48 83 EC 30 48 8B B9 58 03 00 00 48 8B D9 48 85 FF 0F 84 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? "
    "48 8B CF E8 ?? ?? ?? ?? 48 85 C0 0F 84 ?? ?? ?? ?? 8B 15 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8D 8B 88 04 00 00";
// Our 47 being hit (HeroHits.h).
inline constexpr const char* HeroHit = "48 89 5C 24 08 57 48 83 EC 30 48 8D 79 D8 48 8B DA 48 8B 89";

// Where the game's own pause is asked for, and its restart (GamePause.h).
inline constexpr const char* PauseRequest = "48 8D 54 24 20 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 83 F8 FF 75 ?? 48 8D 54 24 20 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? C6 05 ?? ?? ?? ?? 01";
inline constexpr const char* RestartRegistration = "48 8D 05 ?? ?? ?? ?? C7 05 ?? ?? ?? ?? 3E AE 2B 50";

inline constexpr const char* All[] = { ItemDestroy, ItemIdFirst, ItemIdSecond, DoorOpenFlag, CameraState, PickedUp, HeroHit, PauseRequest, RestartRegistration };

} // namespace Patterns
