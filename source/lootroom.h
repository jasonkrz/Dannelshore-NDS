// Dungeon treasure rooms:
// beating a (non-endless) dungeon's last boss fills the chest and, a moment later, moves you to the dungeon's
// treasure room (level 9D0, tools/dungeons.py). Up / A at the Goo Ruins chest plays its opening, the loot pops out
// and the chest page (ui_chest.c) lists it: take a piece, or take all when the bag has room for all of it.
#pragma once
#include <nds.h>

#define LOOT_MAX 8
typedef struct { u16 item, count; bool taken; } LootSlot;

// fills the chest; false = this dungeon has no treasure room. tier: DCHEST_* (dungeon.h): Hard = gear at the Hard
// band, one piece for sure, green or better; under par = one more piece, blue or better
bool LootRoom_OnBossKill(int dungeon, bool weekly, u8 tier);
void LootRoom_OnMapChange(void);    // after Level_Load: the chest's sprite in the treasure room
bool LootRoom_Tick(u16 down);       // every frame: the move to the room, Up / A at the chest (true = key used)
void LootRoom_Draw(void);
bool LootRoom_Here(void);           // standing in the treasure room

// the chest page
u8 LootRoom_Count(void);
const LootSlot *LootRoom_Slot(u8 i);
const char *LootRoom_Name(void);    // the dungeon's name
bool LootRoom_Take(u8 i);           // false (and a toast) if the bag has no room
int LootRoom_TakeAll(void);         // items taken; 0 (and a toast) when the bag can't hold all of them
u8 LootRoom_Left(void);             // not yet taken
bool LootRoom_Exclusive(u16 item);  // one of this dungeon's chest exclusives (the page marks them)
