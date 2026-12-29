// construct.h: what the Tinkerer places: turrets, field machines, the Mender Drone and the two golems. Each has its
// own drawn frames (set up, idle, walk, act, destroyed) in constructs.bin (tools/construct_art.py), one palette for the
// family, and where the map has none left the effects' own. Only the hero's own are in memory.
#pragma once
#include "data_types.h"

typedef enum { CST_NONE, CST_GUN, CST_ARC, CST_SHOCK, CST_DRONE, CST_COIL, CST_ANCHOR, CST_MORTAR, CST_OIL, CST_NAPALM,
               CST_CLOCKWORK, CST_FLESH, CST_COUNT } ConstructId;      // construct_art.py ORDER
typedef enum { CM_SETUP, CM_IDLE, CM_WALK, CM_ACT, CM_DEAD, CM_COUNT } ConstructMode;

void Construct_Map(bool monsters);          // the map being loaded has any
void Construct_Sync(bool now);              // the hero's own in, the rest out (skills changed, a new map)
u8   Construct_GivePal(void);               // the pool of palettes is empty: the family's (then drawn in the effects'), 0xFF = none
bool Construct_GiveRoom(void);              // those not standing go: something else needs the memory; false = none
bool Construct_Ready(u8 id);                // drawn as itself; else the caller draws what it did before
bool Construct_Want(u8 id);                 // Ready, or loaded now
void Construct_DrawAt(int oamId, u8 id, ConstructMode mode, int step, s32 x, s32 feet, bool faceLeft, bool show);
int  Construct_Frames(u8 id, ConstructMode mode);
int  Construct_Top(u8 id);                  // px from the feet to the top of its standing picture
u8   Construct_Swing(u8 id);                // a golem's blow, ticks
bool Construct_Picture(u8 id, u8 *px32, u16 *col);      // its standing frame, 32x32, a byte a pixel (the Workshop)
