// Death: at 0 HP a tombstone drops onto the player (MapleStory
// style), you lose EXP (pre-Big Bang rule: 10% of this level's EXP requirement;
// Beginners lose none; EXP never drops below 0 / never de-levels), and a "You died"
// card on the bottom screen sends you to the nearest town you've already visited. A fall inside a
// dungeon sends you to its start instead (dungeon.h, the run: cleared floors stay empty, the boss waits).
#pragma once
#include <nds.h>

void Death_Start(void);         // HP reached 0
bool Death_Active(void);        // the player is dead (no input, no damage)
void Death_Update(void);        // per frame: the falling tombstone; opens the card when it lands
void Death_Draw(void);          // after Player_Draw: the tombstone replaces the player sprite
void Death_Revive(void);        // back to the nearest visited town (a dungeon: its start) with half HP
int Death_NearestTown(u32 from, bool visitedOnly);   // level index of the nearest town by road (return scrolls too)
