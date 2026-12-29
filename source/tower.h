// The Unsteady Tower: tower.c. The chase is
// on while act2_valderoth is taken and its boss still stands. A floor's way up opens once its monsters are down and Valderoth has
// got away up it (scenes tower_1..3 set the flags tower_1..3); before and after the chase every way is open.
#pragma once
#include "data_types.h"

void Tower_OnMapChange(void);        // before the map's people and monsters load: the chase's flags follow the quest
void Tower_Tick(void);               // every frame: the door, each floor cleared, the top
bool Tower_Top(void);               // the top, his quest on and he not beaten
bool Tower_Talked(void);            // ... and he has said his piece (scene tower_top): the boss may come
s32 Tower_Swell(const char *file, u8 frame);      // npc.c: how big the change draws him, 256 = his own size
// floor 3: the watchmen stand in ice (npcs.json tower_ice1..3) till Valderoth has gone past them (scene tower_wake)
void Tower_Ice(const NpcPlace *p, u8 frame);      // npc.c: its picture now; the monster takes over as the block comes apart
bool Tower_Thawed(int species);      // mob.c: a scene hides the monsters; not these, out of the ice in it
void Tower_Spawned(void);            // mob.c: this map's monsters are out
// a chased floor's monsters, for an ordinary hero of its level: HP for ~30 s a floor, blows that are felt
#define TOWER_HP_PCT    400
#define TOWER_TOUCH_PCT 300
bool Tower_Staging(void);           // one of the tower's scenes plays: no swirls or names over its doors
bool Tower_Held(void);               // on a chase floor whose way up is still shut: its monsters don't come back
bool Tower_Open(const Portal *p);    // its flag is set, or it is a tower stair and nobody is being chased
void Tower_Draw(void);               // after Mobs_Draw: the snow over the top (218)
