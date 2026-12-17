#pragma once

#include <string>

// Split-screen only (HitmanCoop.ini [splitscreen] mode set by the Nucleus Co-op handler): this copy
// of the game moves and confines the mouse pointer only while its window is the one Windows has in
// front (the one the player clicked or Alt+Tabbed to). See coop/PointerGate.h for why.
//
// The game's own calls to ClipCursor and SetCursorPos (its imports from user32) go through a check
// first.
//
// The keyboard and mouse too (0.15.0 sync fix 12.8): Nucleus makes every copy think it has the
// focus, and HITMAN then reads them through DirectInput even from behind (player 1's keys moved
// player 2's 47, Dartmoor). DirectInput's GetDeviceData and GetDeviceState for the keyboard and
// mouse, and the game's GetAsyncKeyState and GetKeyboardState, go through coop/InputGate.h's rule:
// the copy in front gets them; with neither copy in front (Nucleus' input lock), the keyboard
// player's copy does. Controllers (XInput) are untouched.
namespace SplitScreenInput {

// Puts the checks in. p_KeyboardPlayer: this copy is the keyboard and mouse player's ([splitscreen]
// keyboard, set by the handler). Returns a line for the log.
std::string Install(bool p_KeyboardPlayer);

// Every frame: lets go of the pointer if this copy lost the front while confining it. Now and then
// returns a line for the log (empty otherwise).
std::string Update(double p_Now);

bool Installed();

} // namespace SplitScreenInput
