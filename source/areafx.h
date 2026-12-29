// Area effects.
// A skill that hits an area shows that area: one effect (tools/make_area_fx_2026_12_08.py
// -> fx/area/<n>.bin) drawn across the real hit width, as a row of up to five 64x64 sprites:
//   tiled  a left edge, middles that repeat and a right edge, overlapping to fit the width at 1x (no affine);
//          narrower than one tile, the effect's own small version squeezed through AREA_AFFINE
//   whole  four tiles of one 256 px picture squeezed (x only) to the width through AREA_AFFINE
// The sprites are the top five of the effect pool (OAM_AREA_FIRST..OAM_FX_LAST): while one plays the small effects
// and status icons have the rest. Frames are loaded on the cast and kept until another effect is wanted (Fx_Clear
// frees them); if sprite VRAM is full the effect is skipped. fx.c runs it (Fx_Update / Fx_Draw / Fx_Clear).
#pragma once
#include <nds.h>
#include "gfx.h"

#define AREA_TILES 5
#define OAM_AREA_FIRST (OAM_FX_LAST - AREA_TILES + 1)
#define AREA_AFFINE 23                      // matrix id (mobs 0-17, player 20, mount 21, enchfx 22, dmgnum 24-29)

// kind = AreaFxId. World x0..x1 is the area; feetY the ground line it stands on; flip mirrors it (a forward effect
// cast facing left); plays = how many times it runs (Sunfall's two hits); screen = it stays put on the screen (map
// skills) instead of in the world
void AreaFx_Play(u8 kind, s32 x0, s32 x1, s32 feetY, bool flip, u8 plays, bool screen);
// a cast that will play `kind` in some frames has begun: read it in meanwhile (AreaFx_Play as before)
void AreaFx_Ready(u8 kind);
// (boss mechanics) a boss's ground warning / blow over world x0..x1 for `ticks` frames (looped): while it
// plays the skills' own area effects are skipped. False = not shown (VRAM full, no file). Unlock ends it early.
bool AreaFx_PlayLocked(u8 kind, s32 x0, s32 x1, s32 feetY, bool flip, u16 ticks);
void AreaFx_Unlock(void);
// the ground a boss is about to crush, plain dark red, on the floor itself: y[i] = the ground at x0 + i * AREA_MARK_STEP
#define AREA_MARK_STEP 4
bool AreaFx_Mark(const s16 *y, int n, s32 x0, u16 ticks);
void AreaFx_MarkLanded(void);           // the blow is down: the mark goes 6 frames later
bool AreaFx_Active(void);
void AreaFx_Update(void);
void AreaFx_Draw(void);
void AreaFx_Clear(void);
bool AreaFx_GiveVram(bool mark);        // sprite VRAM is full: the effect goes (mark: a boss's warning too)
