// Hardware screen effects on the top screen.
//  - Per-scanline warping: an HBlank interrupt rewrites the world layers' horizontal scroll on
//    every line from a sine table, so the picture bends without touching any tiles:
//      * Ripple: a shockwave that rolls down the screen and dies out (boss slams, big landings).
//      * Dream:  a slow, gentle sway of every world layer (Leira's visions).
//      * Haze:   a faint shimmer on the far backdrop only (hot and desert zones).
//    The IRQ is only enabled while something is warping.
//  - Mosaic: the world layers resolve from big blocks back to full detail (map arrival).
// The HUD layer (BG0) is never warped.
#pragma once
#include <nds.h>

void Hfx_Init(void);
// Base scroll of a world BG this frame (Camera_Apply). bg = BG_TERRAIN / BG_HILLS / BG_SKY.
void Hfx_SetBase(int bg, s32 x);
void Hfx_Ripple(u8 amplitude, u8 frames);
void Hfx_Dream(bool on);
void Hfx_Haze(bool on);
void Hfx_MosaicIn(void);
void Hfx_Vblank(void);                  // right after bgUpdate(): line 0 + next frame's wave
