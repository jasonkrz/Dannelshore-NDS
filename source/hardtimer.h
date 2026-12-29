// The Hard dungeon run's clock on the top screen (hardtimer.c / dungeon.h Dungeon_Timer).
#pragma once
#include <nds.h>

void HardTimer_Init(void);      // with the other HUD feeds (hud.c)
void HardTimer_Update(void);    // once a frame (hud.c)
