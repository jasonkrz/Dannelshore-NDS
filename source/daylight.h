// Day and night: the world's BG palettes graded by the DS clock (daylight.c).
#pragma once
#include <nds.h>

void Daylight_OnMapLoad(void);   // Level_Load: keep the map's palettes, grade them for now
void Daylight_Update(void);      // every frame: regrade when the minute moves on (cheap check once a second)
// (the Abomination: bossfight.c Dread) the world goes dark round the fight: level 0..256, red 0..8 added.
// The sprites keep their colours. Nothing in rooms and caves (they aren't graded). A map load clears it.
void Daylight_SetGloom(u16 level, u8 red);
void Daylight_VBlank(void);      // in VBlank: write a staged grade (no tear mid-scanout)
extern u16 gDayLamps;                      // BG banks (bits) whose colours 1-4 the night leaves alone on this map
