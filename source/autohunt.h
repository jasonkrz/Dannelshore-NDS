// Idle auto-hunt: synthesizes PlayerInput so the player runs the exact same
// movement/combat code as manual play. Any manual input overrides it for
// that frame, so the player can steer without toggling it off.
//
// v2: picks the cheapest mob to reach anywhere on the map and
// walks there over the platform / rope graph (nav.c): jumps, drops, ropes.
#pragma once
#include "drops.h"
#include "player.h"

typedef struct {
    bool enabled;
    s8 patrolDir;
    u16 patrolTimer;
    u8 attackCooldown;
    // session stats (reset when switched on): bottom-screen status chip
    u32 sessionFrames, sessionKills, sessionExp, sessionMeso;
    // kill rate on the current map (offline progress): counted while enabled
    u32 mapFrames, mapKills;
    // last good measurement (saved): kills per hour on level rateLevel (-1 = none)
    u32 rate;
    s32 rateLevel;
    u32 idleFrames;             // frames since the player last touched a button or the screen
} AutoHunt;

extern AutoHunt gAutoHunt;
// Settings: whether auto-hunt may drink HP potions / food and MP potions by itself. Bits set =
// off (zero = both on, also for saves from before the setting). Manual L / hotkey use is never affected.
#define AUTOUSE_NO_HP 1
#define AUTOUSE_NO_MP 2
#define AUTOUSE_NO_CURE 4                          // nor cure items for the hero's ailments (ailment.h)
extern u8 gAutoUse;

// Who is playing (docs/DROPS.md "Manual-play incentive"): item drops pay more for
// manual kills and less while auto-hunt runs unattended (PLAY_* in drops.h). Numbers: content/drops.json "play".
#ifndef AUTOHUNT_AFK_FRAMES                        // test builds may shorten it (-DAUTOHUNT_AFK_FRAMES=600)
#define AUTOHUNT_AFK_FRAMES (DROP_ATTENDED_MINUTES * 3600u)
#endif

void AutoHunt_Toggle(void);
void AutoHunt_TogglePlayer(void);   // SELECT / the Auto button: won't switch on where nothing spawns (toast)
void AutoHunt_GetInput(PlayerInput *out);
void AutoHunt_Tick(void);                         // once per frame
// main.c, every frame: did auto-hunt drive the hero this frame (no manual keys)? Only those frames and the
// kills auto-hunt made count toward the kills/hour sample offline progress uses.
void AutoHunt_SetDriving(bool driving);
bool AutoHunt_Driving(void);                      // auto-hunt chose this frame's input
void AutoHunt_NoteInput(bool any);                // every frame: any button / touch held -> attended again
bool AutoHunt_Unattended(void);                   // on, and no input for AUTOHUNT_AFK_FRAMES
bool AutoHunt_JustWoke(void);                     // this frame's input ended an unattended stretch
u8 AutoHunt_KillMode(void);                       // PLAY_* for a kill made now
void AutoHunt_OnKill(u32 exp, u32 meso, bool manual);
void AutoHunt_OnMapChange(void);                  // after Level_Load: rebuild nav, reset the map sample
u32 AutoHunt_ExpPerHour(void);
void AutoHunt_DebugText(char *buf, int n);        // the debug page: what auto-hunt is doing (target, floors, edge)
// Kills/hour to use for offline progress on `level` (fresh sample, else the saved one), 0 = unknown.
u32 AutoHunt_RateFor(s32 level);
