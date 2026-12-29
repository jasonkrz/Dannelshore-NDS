// Heat.
// A pact the hero sets on the Hard dungeon window: each
// modifier has ranks, each rank costs heat; the run's total heat raises the rare / epic / legendary drop chances
// (HEAT_LOOT_PER %, drops.c Drops_PlayPct) and, from HEAT_BOOST_AT, the gear bonus-line rolls. Only a Hard run feels it.
// The modifiers are WoW Mythic+ affixes (and two Hades pact terms) the engine already had the parts for:
//   Fortified / Tyrannical  trash / bosses: more HP and damage (mob.c Mob_StatsAt, TouchOf)
//   Raging      trash under 30 % HP hits harder          Bolstering  a death heals the monsters near it, +damage stacks
//   Bursting    a death leaves a short fuse, then a blast  Volcanic    vents open under the hero on a timer
//   Quaking     the floor quakes on a timer: be in the air  Grievous    healing (potions, skills) is weaker
//   Deadline    the par time is shorter
// (the heat follow-ups; art from the catalog, make_fx.py heat2_fx) five more WoW affixes:
//   Spiteful    a death leaves a shade (Jr. Wraith, violet) that drifts after the hero for 8 s; its touch hits
//   Sanguine    a death leaves a blood pool for 10 s; monsters standing in it heal
//   Storming    whirlwinds (the catalog's Tornado) sweep along the hero's floor and knock them back
//   Entangling  thorny vines (Thorny Vine) sprout at the hero's feet; still there when they shut: rooted 2 s
//   Hasty       monsters (not the boss) move and attack 25 % faster
// They are RAM-only like the rest (a map change clears them) and drawn with the spare effect ids (fx.c Fx_Draw).
// The pact and the best heat each dungeon was cleared at are saved (v85).
#pragma once
#include <nds.h>

enum { HEAT_FORTIFIED, HEAT_TYRANNICAL, HEAT_RAGING, HEAT_BOLSTERING, HEAT_BURSTING, HEAT_VOLCANIC, HEAT_QUAKING,
       HEAT_GRIEVOUS, HEAT_DEADLINE, HEAT_SPITEFUL, HEAT_SANGUINE, HEAT_STORMING, HEAT_ENTANGLING, HEAT_HASTY,
       HEAT_COUNT };
#define HEAT_SAVE      16           // save v85: ranks kept (room for more modifiers)
#define HEAT_SAVE_DUNS 32           // ... and a best heat per dungeon
_Static_assert(HEAT_COUNT <= HEAT_SAVE, "heat modifiers outgrow the save's ranks");
#define HEAT_LOOT_PER  5            // % rare / epic / legendary chance per heat point
#define HEAT_BOOST_AT  10           // this much heat and up: dropped gear's bonus lines roll one band better

typedef struct { const char *name, *desc; u8 ranks, heat; } HeatDef;
extern const HeatDef gHeat[HEAT_COUNT];

int Heat_Pick(int k);               // the pact's rank (set on the dungeon window, whatever the run)
void Heat_SetPick(int k, int rank);
int Heat_PactTotal(void);           // the pact's heat
int Heat_Max(void);
int Heat_Rank(int k);               // the rank in force: the pact in a Hard run, else 0
int Heat_Now(void);                 // the heat in force
int Heat_LootPct(void);             // 100 + HEAT_LOOT_PER x heat in force
u8 Heat_Best(int d);                // the most heat a dungeon was cleared at on Hard (0 = none)
void Heat_OnHardClear(int d);       // the boss fell in a Hard run: keep its best

s32 Heat_MobHpPct(bool boss);       // % of a monster's HP (Fortified / Tyrannical)
s32 Heat_MobDmg(const void *mob, s32 d);    // a monster's blow after the heat (Mob *)
s32 Heat_Heal(s32 hp);              // a heal after Grievous
u32 Heat_Par(u32 par);              // the par after Deadline
void Heat_OnMobDeath(const void *mob);      // Bolstering, Bursting, Spiteful, Sanguine (Mob *)
s32 Heat_MobSpeed(const void *mob, s32 v);  // a monster's move speed after Hasty (Mob *)
bool Heat_HastyTick(const void *mob);       // true = take one more frame off its attack cooldown (Hasty)
bool Heat_Rooted(void);                     // Entangling's vines hold the hero (player.c: no walking or jumping)
int Heat_DrawFx(int oamId, int last);       // shades, whirlwinds, vines, pools with the spare effect ids (fx.c)
void Heat_Tick(void);               // once a frame: the timers and the blasts
void Heat_Clear(void);              // a map change: no blast carries over

void Heat_Capture(u8 rank[HEAT_SAVE], u8 best[HEAT_SAVE_DUNS]);
void Heat_Apply(const u8 rank[HEAT_SAVE], const u8 best[HEAT_SAVE_DUNS]);
