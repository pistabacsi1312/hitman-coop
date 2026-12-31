#pragma once

// Where the mod's own time goes, part by part (sync fix 29). Every 10 s the log says what its parts took of a frame on
// average, and whenever one frame of the mod's is a long one, which part made it so: "the mod took 61 ms in one frame"
// with no word of what was a riddle in every log before.
//
// On the game's main thread only.

#include <string>

namespace FrameParts {

constexpr int c_Most = 32;

// A part being done, until it goes out of scope. p_Name: a literal. A part within a part counts as its own.
class Part {
public:
    explicit Part(const char* p_Name);
    ~Part();
    Part(const Part&) = delete;
    Part& operator=(const Part&) = delete;

private:
    int m_Slot;
    int m_Outer;
    long long m_From;
};

// The frame is over: p_Ms of the mod's. What to log about it, if it was a long one (at most every two seconds).
std::string EndFrame(double p_Now, double p_Ms);
// The parts' averages since the last call, the biggest first ("session 0.41, items 0.12, ...").
std::string TakeAverages();

} // namespace FrameParts
