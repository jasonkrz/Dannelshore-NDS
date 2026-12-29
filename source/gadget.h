// Map gadgets (maps.json "gadgets", after MapleStory DS's GimmickFactory and its ~200 GM
// classes). Five kinds, placed per map:
//  - platform: a one-way plank that ping-pongs between (x, y) and "to", carrying whoever stands on it.
//  - conveyor: a belt along the floor that pushes anything standing on it ("speed", sign = direction).
//  - switch:   a lever; Up next to it sets a story flag ("sets"), once.
//  - door:     solid until its story flag ("opens_on") is set: by a switch, a quest, later a cutscene.
//  - chest:    Up next to it opens it once per save: an item and / or meso.
// Switch, door and chest flags are ordinary story flags (saved by name), so quests and cutscenes can
// read and set them. Platforms are floors in the shared physics (Body_Step), for mobs too.
#pragma once
#include <nds.h>
#include "physics.h"

void Gadget_FreePal(void);          // its sprite palette back (before the next map loads)
void Gadget_OnMapChange(void);      // right after Level_Load: doors set their collision
void Gadget_Update(void);           // before Player_Update: move platforms, carry riders, conveyors
// Up pressed near a switch or chest: act on it. True = used (don't also grab a rope / take a portal).
bool Gadget_Interact(u16 keysDown);
int Gadget_Count(void);                 // gadgets on this map
void Gadget_Draw(void);

// Physics hooks (physics.c): the top of a platform under [left, right] crossed between the old and the
// new feet line (one-way, from above). skipTop = a platform being dropped through.
bool Gadget_FloorBetween(s32 left, s32 right, s32 oldFeet, s32 newFeet, s32 skipTop, s32 *top);
s32 Gadget_PlatformUnder(s32 left, s32 right, s32 feet);   // its top if standing on one, else -1
