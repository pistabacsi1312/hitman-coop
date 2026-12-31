#pragma once

#include <string>

// How much memory this game and the PC have left, in a line for the log.
namespace MemoryNote {
std::string Read();

// GB left on this PC: free right now, and what Windows can still promise the programs (with the page file). Under a
// gigabyte or so it begins to swap what the games use to the disk.
struct Left {
    double free = 0.0, promised = 0.0;
};
Left Now();
}
