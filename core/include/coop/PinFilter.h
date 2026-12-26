#pragma once

// The script sync's filter: which of the level's interaction pins that fire in our game were our
// player's doing (told to the partner) and which are the script's own (it pulses some all the
// time, and in the partner's game too). Engine-free, no locking (the plugin holds its lock).

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace coop {

struct PinFire {
    uint64_t key = 0; // the interaction, as both games name it
    uint32_t pin = 0;
    int kind = 0;     // the value's type (the plugin's WorldScript::ValueKind)
    uint32_t bits = 0;
    uint64_t at = 0;  // when it was set off, ms (set by PinFilter::Fired)
};

enum class PinVerdict : uint8_t {
    Candidate,     // told if it stays single (see PinFilter::Due)
    NotSharedKind, // doors, pick-ups...: synced their own way
    SharingOff,
    ValueCantSend,
    Repeats,       // the script's own state
    NoPlace,       // no place to tell whose it is
    NotAtIt,       // our 47 isn't at it
    JustDone,      // just told or just applied
};

namespace PinTuning {
constexpr uint64_t repeatWithinMs = 1500; // fired again this soon: the script's own
constexpr uint64_t quietResetMs = 20000;  // quiet this long: not taken for the script's own any more
constexpr uint64_t singleForMs = 1600;    // a candidate is told once it stayed single this long (past repeatWithinMs:
                                          // told at 0.8 s, a pin the script pulses every second had its first pulse told)
constexpr uint64_t toldQuietMs = 400;     // just told: not again this soon (a hold fires it again)
constexpr uint64_t appliedQuietMs = 3000; // just applied for the partner: not told back
constexpr float reach = 4.f;              // our 47 within this of its place: its doing
constexpr float cameraReach = 40.f;       // a camera target (scanned from afar): within this
constexpr size_t maxPending = 64;
}

class PinFilter {
public:
    // A pin fired in our game. p_Distance: our 47 from its place, below 0 if it has none.
    // p_Note: whether it is worth a line in the flight recorder (a repeating pin: its first three).
    // p_Reach: how close our 47 must be for it to be our doing (further for what the camera scans).
    PinVerdict Fired(const PinFire& p_Fire, uint64_t p_NowMs, bool p_SharedKind, bool p_SharingOn, bool p_ValueOk, float p_Distance, bool& p_Note,
        float p_Reach = PinTuning::reach);
    // Candidates that stayed single, to tell now.
    void Due(uint64_t p_NowMs, std::vector<PinFire>& p_Out);
    // Applied for the partner: not told back when it fires here.
    void Applied(uint64_t p_Key, uint32_t p_Pin, uint64_t p_NowMs);
    void Clear();

    uint32_t Repeating() const { return m_Repeating; }
    size_t Pending() const { return m_Pending.size(); }

private:
    struct Seen {
        uint64_t last = 0;
        uint32_t count = 0;
        bool repeating = false;
    };
    struct Candidate {
        PinFire fire;
        uint64_t due = 0;
    };

    static uint64_t KeyOf(uint64_t p_Key, uint32_t p_Pin) { return p_Key * 0x9E3779B97F4A7C15ull ^ p_Pin; }

    std::unordered_map<uint64_t, Seen> m_Seen;
    std::unordered_map<uint64_t, uint64_t> m_QuietUntil;
    std::vector<Candidate> m_Pending;
    uint32_t m_Repeating = 0;
};

// ---- The partner's interactions, before they are done here ---------------------------------------
// Replayed here, some of them make OUR 47 do it: Player 2 sat down on a bench in Mendoza (to blend
// in), the bench was set off here too, and Player 1's 47 was taken from the stairs to sit on it
// (0.15.0 sync fix 12.11). A posture (sitting down, standing up) sets off its Started and Completed
// at the same instant; a switch, a valve, a lever take 0.4-1.5 s between them (every one in the
// logs). So the partner's pins are held a moment, by interaction: one whose Started and Completed
// came together is dropped whole. One that moved our 47 anyway is blocked for the mission.
struct HeldPin {
    uint64_t key = 0;
    uint32_t pin = 0;
    int kind = 0;
    uint32_t bits = 0;
    double at = 0.0;     // when it came here
    double fired = -1.0; // when it was set off in the partner's game, their seconds (below 0: not known)
};

struct PostureTuning {
    static constexpr double hold = 0.2;      // s a partner's pin waits before it is done here
    static constexpr double together = 0.1;  // s: Started and Completed this close: a posture
    static constexpr uint32_t started = 0x7b2baf46;   // CRC32 "Started"
    static constexpr uint32_t completed = 0xb809decd; // CRC32 "Completed"
};

class PostureFilter {
public:
    // A pin the partner's 47 set off (false: dropped at once, its interaction is blocked).
    bool Add(const HeldPin& p_Pin);
    // The pins held long enough, in the order they came; p_Dropped: interactions dropped whole
    // as postures (once each).
    void Due(double p_Now, std::vector<HeldPin>& p_Out, std::vector<uint64_t>& p_Dropped);
    // It moved our 47 when done here: never again this mission.
    void Block(uint64_t p_Key) { m_Blocked[p_Key] = true; }
    bool Blocked(uint64_t p_Key) const { return m_Blocked.count(p_Key) != 0; }
    void Clear() { m_Groups.clear(); m_Blocked.clear(); }
    size_t Held() const;

private:
    struct Group {
        double first = 0.0;
        double startedAt = -1.0, completedAt = -1.0;
        std::vector<HeldPin> pins;
    };

    std::vector<std::pair<uint64_t, Group>> m_Groups; // in the order they began
    std::unordered_map<uint64_t, bool> m_Blocked;
};

} // namespace coop
