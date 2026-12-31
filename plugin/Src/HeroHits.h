#pragma once

// What our own 47 is hit by, asked before the game deals with it: a bullet or a bomb that is only here because
// the partner's 47 fired it (or set it off) doesn't hurt ours. (0.15.0 sync fix 26. The SDK has a hook for the
// NPCs' side of this, ZActor_YouGotHit; 47's own is patched in its class's table, as PoseHook does.)
namespace HeroHits {

// p_Spares: true: that hit does nothing. Called on any thread. Does nothing if it is in place already or the
// game's code isn't the one it was read from.
void Install(void* p_Hero, bool (*p_Spares)(void* p_Context, const void* p_HitInfo), void* p_Context);
void Uninstall();
bool Installed();

} // namespace HeroHits
