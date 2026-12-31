#pragma once

#include <string>

// Waiting to the tenth of a millisecond, for the even frame rate (coop/FramePace.h, sync fix 29).
namespace FrameWait {

// Until the clock p_Now() shows p_At, at most 50 ms. Returns how long it waited, s.
double Until(double p_At, double (*p_Now)());
// Windows' clock ticks finer, and neither window's game is put on the slow lane for not being in front. For a PC that
// runs both games. Returns what was done, for the log.
std::string PrepareProcess();

} // namespace FrameWait
