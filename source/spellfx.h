// A boss's spells, drawn as what they are.
// The five bosses of the council of Ankh each bring a sheet of
// their own 64x64 cells and colours (tools/council_spell_fx_2026_12_23.py -> fx/spell/<n>.bin, n = SPELL_*). A spell is up to
// SPELL_PIECES cells in the world, each with its own place, start, speed, fall and landing: icicles that drop and shatter, a
// breath that sweeps out from the staff, brambles that grow. In front of the fight; the damage is bossfight.c's and mob.c's.
#pragma once
#include <nds.h>
#include "data_types.h"

#define SPELL_PIECES 11
#define SPELL_LEAD   26                         // frames before a blow lands that its spell starts (what falls has to get there)

void SpellFx_Boss(int mob);                     // bossfight.c, once a frame: the boss fought (gMobs index, -1 none): its sheet in / out
int  SpellFx_Of(MobId species);                 // the council's: 0 golem, 1 champion, 2 druid, 3 wizard, 4 Archdruid; -1 no
bool SpellFx_On(void);                          // a sheet is up: its casts can be drawn
// a mechanic (MECH_*) about to land over world x0..x1 on floor y; surge = its SURGE_* or -1.
// False = it has no picture of its own (the stock effect plays)
bool SpellFx_Cast(u8 mech, s8 surge, s32 x0, s32 x1, s32 y);
void SpellFx_During(u8 mech, s8 surge, u16 left, u16 len);      // every frame of the cast before that
void SpellFx_Blow(s32 x, s32 y, s32 reach, int dir);            // its plain slam lands
void SpellFx_Poof(s32 x, s32 y);                // the hero changes shape
void SpellFx_Plant(u16 ticks);                  // the boss is a potted plant this long
bool SpellFx_Hides(int mob);                    // ... and isn't drawn meanwhile
void SpellFx_Update(void);
void SpellFx_Draw(void);
void SpellFx_Clear(void);                       // a map change
