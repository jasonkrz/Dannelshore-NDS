// Frame profiler (test builds only):
//   ./build.sh NAME=oak_story_prof EXTRA_CFLAGS=-DDEBUG_PROF
// The main loop marks the end of each of its sections (PROF_MARK); the time since the previous mark goes to that
// section. Hardware timers 0 + 1 run cascaded at the bus clock (33.514 MHz, 30 ns), so even a short section reads
// true. Every PROF_WINDOW frames the averages and worst frames are published: the debug page (hold SELECT) shows
// the table, and a toast sums it up every few seconds (CPU % of a frame, late frames, the heaviest section).
// Off (no DEBUG_PROF), every macro is empty: no code, no data, no timer.
#pragma once
#include <nds.h>

enum {
    PROF_VBLANK,        // vblank commits: OAM, sprite streaming DMA, player frame, top HUD, sub UI, scroll, HBlank fx
    PROF_INPUT,         // keys, auto-hunt input, hot items, auto potions
    PROF_NPC,           // NPCs, daylight, visions, chests / levers, portals, cutscenes
    PROF_TICK,          // auto-hunt tick, autosave, once-a-second checks (story, market, mail, quests, feats)
    PROF_PLAYER,        // platforms, the hero, death
    PROF_MOBS,          // monsters (AI, collision, touch damage), bosses
    PROF_PETS,          // pet, townsfolk
    PROF_SKILL,         // cooldowns, regen, projectiles, summons
    PROF_FX,            // effects, enchant fx, damage numbers, mob HP bars
    PROF_UI,            // bottom screen page + header
    PROF_CAMERA,        // camera + map streaming
    PROF_DRAW_HERO,     // hero, death
    PROF_DRAW_MOBS,     // monsters
    PROF_DRAW_ACTORS,   // pet, mount, NPCs (+ quest marks), townsfolk
    PROF_DRAW_WORLD,    // portals, gadgets, chests, nodes, skills, effects, loot, title, numbers, bars, buffs
    PROF_FROZEN,        // a whole hitstop frame (the world holds still)
    PROF_SECTIONS
};

// Map changes (engine lane): Game_ChangeMap / Level_Load mark the end of each step; the last one toasts
// the total and the steps ("Load 41 ms: file 30, ..."), and the debug page keeps the last load's numbers.
enum { PLOAD_START, PLOAD_FILE, PLOAD_BACKDROP, PLOAD_TERRAIN, PLOAD_SPRITES, PLOAD_NAV, PLOAD_NPC, PLOAD_MOBS,
       PLOAD_REST, PLOAD_STEPS };

#ifdef DEBUG_PROF
#define PROF_WINDOW 120                 // frames per published sample (2 s)
void Prof_Frame(void);                  // right after the vblank wait: closes the last frame, starts this one
void Prof_Mark(int section);            // the time since the last mark goes to `section`
void Prof_DrawPage(int y);              // the table, on the debug page (ui_debug.c)
void Prof_Load(int step);               // map change steps (PLOAD_*)
u32 Prof_Now(void);                     // bus ticks (0 before the first frame)
extern u32 gProfAsset[3];               // Asset_Load during the last map change: open, read, unpack (ticks)
#define PROF_FRAME()  Prof_Frame()
#define PROF_MARK(s)  Prof_Mark(s)
#define PROF_LOAD(s)  Prof_Load(s)
#else
#define PROF_FRAME()  ((void)0)
#define PROF_MARK(s)  ((void)0)
#define PROF_LOAD(s)  ((void)0)
#endif
