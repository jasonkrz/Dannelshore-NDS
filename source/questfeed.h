// Quest progress on the top screen
// (then "move the progress notification to the center"): a goal that moved ("Red Crocky 4/15",
// green once met) shows centred above the hero for ~2.5 s, the newest two at once; the same goal again updates its
// line. Drawn into the HUD BG like the loot and EXP feeds (palette bank 3, tiles QUESTFEED_TILE0..): no OAM.
#pragma once
#include <nds.h>

void QuestFeed_Init(void);
void QuestFeed_Push(u16 key, const char *text, bool met);     // key = the goal (quest * 4 + goal)
void QuestFeed_Update(void);                                  // once a frame (hud.c)
