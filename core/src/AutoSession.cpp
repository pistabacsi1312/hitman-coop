#include "coop/AutoSession.h"

#include <algorithm>
#include <cctype>

namespace coop {

AutoMode ParseAutoMode(const std::string& p_Text) {
    std::string s_Lower;

    for (const char c : p_Text)
        if (!std::isspace(static_cast<unsigned char>(c)))
            s_Lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (s_Lower == "host")
        return AutoMode::Host;

    if (s_Lower == "join" || s_Lower == "client")
        return AutoMode::Join;

    return AutoMode::Off;
}

const char* AutoModeName(AutoMode p_Mode) {
    switch (p_Mode) {
        case AutoMode::Host: return "host";
        case AutoMode::Join: return "join";
        default: return "off";
    }
}

AutoAction AutoSession::Update(double p_Now, bool p_Ready, AutoSeen p_Seen, bool p_ReconnectPending) {
    if (!Active())
        return AutoAction::None;

    if (!p_Ready)
        return AutoAction::None;

    if (m_ReadySince < 0.0)
        m_ReadySince = p_Now;

    if (p_Now - m_ReadySince < m_Tuning.startDelay)
        return AutoAction::None;

    if (p_Seen == AutoSeen::Connected) {
        // Together: a later drop starts its waits from the shortest again.
        m_JoinWait = m_Tuning.joinRetryFirst;
        m_NextAt = -1.0;
        return AutoAction::None;
    }

    if (p_Seen == AutoSeen::Busy) {
        m_NextAt = -1.0;
        return AutoAction::None;
    }

    // Nothing running, or it ended. The mod's own reconnect (a dropped game we were playing) goes
    // first; only once it has given up (or never started) do we try.
    if (p_ReconnectPending) {
        m_NextAt = -1.0;
        return AutoAction::None;
    }

    if (m_NextAt < 0.0) {
        if (m_Tries == 0) {
            m_NextAt = p_Now;
            m_JoinWait = m_Tuning.joinRetryFirst;
        }
        else if (m_Mode == AutoMode::Host) {
            m_NextAt = p_Now + m_Tuning.hostRetry;
        }
        else {
            // A try that got as far as connecting and then failed, or never got a session at all:
            // wait, longer each time (the host copy may still be loading), up to the cap.
            if (m_JoinWait <= 0.0)
                m_JoinWait = m_Tuning.joinRetryFirst;

            m_NextAt = p_Now + m_JoinWait;
            m_JoinWait = std::min(m_JoinWait * 2.0, m_Tuning.joinRetryMax);
        }
    }

    if (p_Now < m_NextAt)
        return AutoAction::None;

    m_NextAt = -1.0;
    ++m_Tries;
    return m_Mode == AutoMode::Host ? AutoAction::Host : AutoAction::Join;
}

} // namespace coop
