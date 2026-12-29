// Quick gather.
// At an ore vein, timber, herb patch or fishing spot: the header's Quick
// chip, Up, or the Life page's Quick. A few seconds of standing still (moving, a hit or a mob on your heels stops it),
// then one item and under a third of the minigame's EXP: no Perfect extra, no seeds, no minigame bonus, no standing.
// It uses the spot up like a full gather. A growing plot or a creature's trail is done at once (Life page).
#pragma once
#include <nds.h>

bool Quick_Is(u8 skill);            // a skill with a quick gather (mining, logging, herbs, fishing)
int Quick_SkillHere(void);          // the one for the spot the player stands at, -1 none
bool Quick_Start(u8 skill);         // false = refused
int Quick_SpeedPct(u8 skill);       // its speed, %: 100 at Lv 1 of the skill, +2 a level (200 at Lv 50)
bool Quick_Active(void);
int Quick_Pct(void);                // 0..100
void Quick_Update(void);            // once a frame
void Quick_Water(int spot, int plot);   // a growing plot: the least a watering gives
void Quick_Trap(u8 trap);           // bait and cooldown as usual; half the loot, no trophy, not counted as a catch


#define FARM_HOLD_FRAMES 30         // holding Up at a plot this long replants after the press's harvest
// the Life page's Auto: a recipe
// whose output was made once (Life_RecipeMade) is made one batch at a time while you stand still, until the bag
// can't pay. Each batch: the recipe's least yield, no stars or bonus rolls, QUICK_EXP_PCT of its EXP.
bool Quick_CraftStart(u16 recipe);  // false = refused
void Quick_CraftStop(void);
int Quick_CraftRecipe(void);        // the recipe being made, -1 none
bool Quick_FarmHarvest(int spot);   // every ripe plot in the bed at once; false = nothing ripe
void Quick_FarmReplant(int spot);   // the highest-level seed in the bag into every empty plot
// the same work by zone number, from anywhere (ui_farm.c)
typedef struct { u16 plots, kept, item, n, seeds; u32 exp; bool mixed; } FarmHaul;     // kept: ripe, but no room in the bag
int Quick_FarmTake(u16 zone, int spot, int plot, bool afar, FarmHaul *h);   // plot -1: the whole bed; plots taken
void Quick_FarmGain(const FarmHaul *h, int beds);
void Quick_FarmPlanted(int beds);
void Quick_WaterAt(u16 zone, int spot, int plot);
