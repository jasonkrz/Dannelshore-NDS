// World bosses.
// Roster: content/world_bosses.json (tools/world_bosses_2026_12_04.py),
// packed by tools/pack_tables.py into gWorldBosses.
//
// Timing (WoW rares): each boss comes once per real day. The day is split into WB_WINDOWS windows; a hash of the date
// and the zone picks one window and a minute in it, so the time is the same on every reload. From that minute it is up
// for WB_UP_MIN minutes or until this hero kills it (saved: wbDay / wbKilled). No clock set (day < 1000): none.
// Up, it is announced wherever the hero is (the boss signs' red banner, plus a toast) when its zone is near the hero's
// level (or the hero stands there), and the world map / minimap show a red skull on it. On its map it rises 2.5 s in,
// a 1.75x giant of one of the zone's own monsters that walks the floors back and forth (mob.c), fought as a boss.
// Auto-hunt never picks it and its hits don't land on it; offline / lid-shut hunting never meets it.
#pragma once
#include <nds.h>
#include "data_types.h"

typedef struct {
    u16 zone;                   // LevelInfo.zone (maps.json key)
    MobId species;              // one of the zone's own monsters, drawn huge
    u8 level;                   // fought at this level (the zone's top + 2)
    u16 item;                   // its zone-exclusive piece (content/gear/world_bosses.json)
    const char *name;
    // its mechanics (data_types.h MECH_*, bossfight.c; world_bosses.json "mechanics", tools/
    // boss_mechanics_2026_12_09.py): the casts it takes turns at, its traces' sigil, its enrage timer (s, 0 = none)
    u8 mech[BOSS_MECHS];
    u8 sigil, phaseMech, enrage10;      // enrage10: 10 s steps
    u8 theme;                           // (set 3) BTHEME_*: its ground blows' names and impacts
} WorldBossDef;

#define WB_SAVE_BITS   128      // save.h wbKilled: one bit per roster index
#define WB_WINDOWS     4        // the day's windows (6 h each)
#define WB_UP_MIN      20       // minutes it stays up
#define WB_HP_MULT     3        // x a boss's HP at its level
#define WB_EXP_MULT    3        // x a boss's EXP and meso
#define WB_DRAW_SCALE  448      // 1.75x (256 = 1x): sprite and body
#define WB_ITEM_PCT    25       // its exclusive piece (plus one guaranteed piece of the zone's gear)
#define WB_QUIET_LV    12       // below this hero level: no banner or briefing, and no fight page until the hero hits it
#define WB_NEAR_LEVELS 12       // announced when its zone's band is this close to the hero's level

void WorldBoss_OnMapChange(void);   // (mob.c Boss_OnMapChange)
void WorldBoss_Update(void);        // once per frame (mob.c Boss_Update)
void WorldBoss_OnKill(int wb);      // its kill (mob.c Kill): today's bit, the exclusive roll
int WorldBoss_LiveAt(int level);    // the roster index up on this level (gLevels index), -1 none
const char *WorldBoss_Name(int wb);
const char *WorldBoss_DebugText(void);
void WorldBoss_Capture(u32 *day, u32 killed[WB_SAVE_BITS / 32]);
void WorldBoss_Apply(u32 day, const u32 killed[WB_SAVE_BITS / 32]);
