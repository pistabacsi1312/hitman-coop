#pragma once

namespace coop {

// Split-screen (two copies of the game on one PC): which copy may move and confine the mouse
// pointer. HITMAN pulls the pointer to the middle of its window and keeps it inside (ClipCursor,
// SetCursorPos) whenever it thinks it has the focus, and Nucleus Co-op makes every copy think so
// (so a controller player's copy keeps running): two copies pulled the one pointer towards their
// own windows and it stuck on the line between them.
//
// The rule: only the copy whose window Windows really has in front (the one the player clicked or
// Alt+Tabbed to) touches the pointer. A copy that loses the front lets go of a confinement it made,
// once, so the pointer can reach the other window.
class PointerGate {
public:
    // The game wants to confine (or free) or move the pointer: pass it on?
    bool Allow(bool p_InFront) const { return p_InFront; }

    // After a passed ClipCursor: whether the game now confines the pointer (false: freed it).
    void Clipped(bool p_Confined) { m_Holding = p_Confined; }

    // Every frame: true once when the copy has lost the front while still confining the pointer
    // (the caller then frees it).
    bool LetGo(bool p_InFront) {
        if (p_InFront || !m_Holding)
            return false;

        m_Holding = false;
        return true;
    }

    bool Holding() const { return m_Holding; }

private:
    bool m_Holding = false;
};

} // namespace coop
