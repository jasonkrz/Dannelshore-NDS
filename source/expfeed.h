// EXP on the top screen:
// - the EXP bar carries its numbers in the small font: "12,345 / 67,890  18.2%";
// - "+X EXP" lines in the bottom-right corner above the HUD bar, for kills and quest rewards; the same within a moment
//   adds up, a line lives ~3 s, newest at the bottom.
// Drawn into the HUD BG (palette bank 3) like the loot feed (lootfeed.c), tiles EXPFEED_TILE0.. (after the shared
// set, before the loot feed's): no OAM.
#pragma once
#include <nds.h>

void ExpFeed_Init(void);
void ExpFeed_Gain(u32 exp);
void ExpFeed_Update(void);                             // once a frame (hud.c)
// the EXP bar (map row x0, y, tiles) with its numbers, in the HP bar's box
void ExpFeed_ExpBar(int x0, int y, int tiles, u32 exp, u32 next);
// the HP bar ("1,234 / 5,678") or the MP bar (the current value), fill and numbers, in HUD tiles tile0..; alarm = the low-HP
// pulse's bright half
#define STATBAR_TILE_HP 752                            // (7 tiles; the quest feed ends at 751)
#define STATBAR_TILE_MP (STATBAR_TILE_HP + 8)          // (3 tiles; the loot feed starts at 900)
void ExpFeed_StatBar(int x0, int y, int tiles, int tile0, s32 value, s32 max, bool mp, bool alarm);
