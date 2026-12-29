// Loot feed: a few
// right-aligned lines in the top screen's top-right corner, under the buff icons and the boss bar. A kill's meso
// and items are written when they reach the hero (worlddrop.c), not when the monster dies; Grist and meso from
// quests and Feats when they're paid. Lines merge (the same thing within a moment adds up), live ~3 s, newest at
// the bottom. Drawn into the HUD BG (palette bank 3), tiles LOOTFEED_TILE0.. after the shared set: no OAM.
#pragma once
#include <nds.h>

void LootFeed_Init(void);
void LootFeed_Clear(void);                 // map change
void LootFeed_Meso(u32 amount);
void LootFeed_Grist(u32 amount);
void LootFeed_Item(u16 item, u16 count);
void LootFeed_Gear(u16 item, int arrows, int lv);   // stronger than what is worn: 1-2 green arrows, "+14" (0: none)
void LootFeed_Update(void);                // once a frame (hud.c)
// The screen area its lines cover (left x, bottom y), false while it's empty: damage numbers keep below it.
bool LootFeed_Box(s32 *left, s32 *bottom);
