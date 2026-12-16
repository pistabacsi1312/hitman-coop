#pragma once

#include <string>

// Split-screen only (HitmanCoop.ini [splitscreen] mode set by the Nucleus Co-op handler): this copy
// of the game moves and confines the mouse pointer only while its window is the one Windows has in
// front (the one the player clicked or Alt+Tabbed to). See coop/PointerGate.h for why.
//
// The game's own calls to ClipCursor and SetCursorPos (its imports from user32) go through a check
// first. Nothing else changes: the keyboard and mouse themselves already reach only the window in
// front (HITMAN reads them through DirectInput, foreground only).
namespace SplitScreenInput {

// Puts the check in. Returns a line for the log.
std::string Install();

// Every frame: lets go of the pointer if this copy lost the front while confining it. Now and then
// returns a line for the log (empty otherwise).
std::string Update(double p_Now);

bool Installed();

} // namespace SplitScreenInput
