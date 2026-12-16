#pragma once

#include <cstdint>
#include <string>

namespace coop {

// Starts the co-op session by itself, for two copies of the game on one PC (split-screen with
// Nucleus Co-op): the first copy hosts, the second joins it at 127.0.0.1, and nobody has to reach
// the co-op window with a mouse. Off unless HitmanCoop.ini says so ([splitscreen] mode).
//
// Pure logic, so the tests can drive it: the mod calls Update every frame with what its session
// is doing, and does what it answers.
enum class AutoMode { Off, Host, Join };

enum class AutoAction { None, Host, Join };

// What the mod's session is doing, as AutoSession needs to know it.
enum class AutoSeen {
    NoSession,  // none (never started, left, or hosting failed to open its port)
    Busy,       // connecting, or hosting and waiting for the partner
    Connected,  // playing together
    Failed,     // ended: lost, refused or no answer
};

struct AutoSessionTuning {
    double startDelay = 2.0;     // after the game is up, before the first try
    double hostRetry = 5.0;      // hosting couldn't open its port (the other copy still closing?)
    double joinRetryFirst = 2.0; // joining: the first wait after a failed try...
    double joinRetryMax = 10.0;  // ...doubling up to this
};

AutoMode ParseAutoMode(const std::string& p_Text);
const char* AutoModeName(AutoMode p_Mode);

class AutoSession {
public:
    explicit AutoSession(AutoMode p_Mode = AutoMode::Off, AutoSessionTuning p_Tuning = {}) : m_Mode(p_Mode), m_Tuning(p_Tuning) {}

    // p_Ready: the game is up (frames running, the engine initialised). p_ReconnectPending: the
    // mod's own reconnect has a try lined up (left to it, so the two never join at once).
    AutoAction Update(double p_Now, bool p_Ready, AutoSeen p_Seen, bool p_ReconnectPending = false);

    // The player hosted, joined or left by hand: from then on it's theirs, nothing automatic.
    void UserTookOver() { m_UserTookOver = true; }

    AutoMode Mode() const { return m_Mode; }
    bool Active() const { return m_Mode != AutoMode::Off && !m_UserTookOver; }
    int Tries() const { return m_Tries; }
    double NextTryAt() const { return m_NextAt; }

private:
    AutoMode m_Mode;
    AutoSessionTuning m_Tuning;
    bool m_UserTookOver = false;
    double m_ReadySince = -1.0;
    double m_NextAt = -1.0;  // the next try, once there's nothing running
    double m_JoinWait = 0.0; // the wait after the next failed join
    int m_Tries = 0;
};

} // namespace coop
