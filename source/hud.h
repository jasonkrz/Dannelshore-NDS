// Top-screen HUD on BG0: status bar (LV, HP/MP/EXP bars, skill slots),
// minimap (top-left, rendered from collision at level load) with sprite dots.
#pragma once
#include <nds.h>

void Hud_Init(void);         // after Level_Load
void Hud_Update(void);       // once per frame, right after vblank
void Hud_OnMapChange(void);  // re-render the minimap
