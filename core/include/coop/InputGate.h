#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

namespace coop {

// Split-screen (two copies of the game on one PC): which copy reads the keyboard and mouse.
//
// Nucleus Co-op makes every copy think its window has the focus (so the controller player's copy
// keeps running in the background), and HITMAN then reads the keyboard and mouse through
// DirectInput even from behind: player 1's keys moved player 2's 47 too, and the mouse turned
// both cameras (0.15.0 sync fix 12.8, Dartmoor). The rule:
//  - the copy whose window Windows really has in front gets them;
//  - the other copy of the game in front: this one gets nothing;
//  - neither (the desktop, Nucleus, another program in front, as while Nucleus' input lock is on):
//    the keyboard player's copy gets them, as it did.
enum class Front : uint8_t { Ours, OtherGame, Neither };

inline bool KeysAllowed(Front p_Front, bool p_KeyboardPlayer) {
    return p_Front == Front::Ours || (p_Front == Front::Neither && p_KeyboardPlayer);
}

// One buffered DirectInput event: the key's scan code (keyboard) or the axis/button offset (mouse),
// and its value (keys and buttons: 0x80 set while down).
struct InputEvent {
    uint32_t ofs = 0;
    uint32_t data = 0;
    int source = -1; // the index it had in what the game read (-1: one added here)
};

// One DirectInput device's buffered events, kept or not. While shut out, presses and mouse
// movement are dropped and releases go through, so nothing sticks held down; a key or button
// still down from before is let go of once (a release is added). Let in again, all goes through.
class InputGateFilter {
public:
    static constexpr uint32_t c_MouseButton0 = 12; // DIMOFS_BUTTON0: below it, the mouse's axes

    // p_Events: what the game read, in order (source set to each one's index). Returns what the
    // game gets: no more than p_Room events; any releases that didn't fit come next time.
    std::vector<InputEvent> Filter(const std::vector<InputEvent>& p_Events, bool p_Allowed, bool p_Mouse, size_t p_Room) {
        std::vector<InputEvent> s_Out;

        if (p_Allowed) {
            m_Released.clear();

            for (const InputEvent& s_Event : p_Events) {
                Track(s_Event, p_Mouse);
                s_Out.push_back(s_Event);
            }

            return s_Out;
        }

        // Shut out: the game still has as down what we let through before; it gets their release.
        for (const uint32_t s_Ofs : m_Down) {
            if (!m_Released.count(s_Ofs))
                m_Pending.push_back(s_Ofs);

            m_Released.insert(s_Ofs);
        }

        m_Down.clear();

        for (const InputEvent& s_Event : p_Events) {
            const bool s_Axis = p_Mouse && s_Event.ofs < c_MouseButton0;
            const bool s_Press = (s_Event.data & 0x80) != 0;

            if (s_Axis || s_Press)
                continue;

            // Its real release: no need to add one.
            for (auto s_It = m_Pending.begin(); s_It != m_Pending.end(); ++s_It) {
                if (*s_It == s_Event.ofs) {
                    m_Pending.erase(s_It);
                    break;
                }
            }

            if (s_Out.size() < p_Room)
                s_Out.push_back(s_Event);
        }

        while (!m_Pending.empty() && s_Out.size() < p_Room) {
            s_Out.push_back({ m_Pending.front(), 0, -1 });
            m_Pending.erase(m_Pending.begin());
        }

        return s_Out;
    }

    size_t HeldDown() const { return m_Down.size(); }

private:
    void Track(const InputEvent& p_Event, bool p_Mouse) {
        if (p_Mouse && p_Event.ofs < c_MouseButton0)
            return;

        if (p_Event.data & 0x80)
            m_Down.insert(p_Event.ofs);
        else
            m_Down.erase(p_Event.ofs);
    }

    std::set<uint32_t> m_Down;       // let through as pressed, not yet released
    std::set<uint32_t> m_Released;   // released for the game while shut out
    std::vector<uint32_t> m_Pending; // releases still to hand over
};

} // namespace coop
