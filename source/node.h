// Gathering spots on the map: ore veins, fishing spots, creature
// trails, ... Stand on one to fish / mine / trap there. Nothing stops mobs from
// hitting you while you play: clear the area first, or find a safe dedicated zone.
// They move every day:
// tools/pack_assets.py gives each zone a few candidate spots per type
// and daily weights by area (coasts fish, deserts / quarries ore, woods trails / timber,
// farmland herbs); each DS day picks which candidates are out. Farm plots never move.
#pragma once
#include <nds.h>

#define OAM_NODE_FIRST 42       // nodes 1-2 (between the damage numbers and the buff bar)
#define OAM_NODE_MORE  59       // nodes 3-4 (the end of the effects range)
#define NODE_SLOTS     4        // nodes drawn at once: the ones on screen, nearest the player first

void Node_FreePals(void);           // its sprite palettes back (before the next map loads)
void Node_OnMapChange(void);    // after Npc_LoadMap: node art (once) + its palette for this map
void Node_Draw(void);           // the spots on screen (up to NODE_SLOTS), nearest the player first
bool Node_OamBusy(int oam);    // a spot has this sprite now (else a construct may: skill.c)
int Node_Near(void);            // gNodeSpots index the player stands at (an out one), -1 none
u8 Node_Types(void);            // LifeNode bits out on this map today
void Node_Refresh(void);        // re-roll today's spots (the Croft built a bed / harvest kind)
bool Node_Out(int i);           // map-local candidate i is out today
// a gather at the nearest spot of that type succeeded: ore / timber / herb spots hold 7-12 and then are
// spent for 20 minutes. True = that one just ran out.
bool Node_Gathered(u8 type);
int Node_NearOfType(u8 type);   // same, only spots of that LifeNode type
bool Node_Chased(void);         // a mob is chasing the player right now
int Node_Skill(u8 type);
bool Node_SingSpot(s32 *x, s32 *y);   // (fork CD) Deepsinger Pick: the nearest other vein to show on the minimap        // LifeSkill that uses this node type, -1 none
