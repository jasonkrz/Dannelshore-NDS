// Dungeons (content/dungeons.json): floors are levels after the zones (LevelInfo.dungeon / dungeonFloor).
// Tracks where you are (depth: endless dungeons keep counting through their loop), adds the endless
// level bonus to mob levels, and pays boss loot: the first boss kill each calendar week always drops
// one of the dungeon's rare items, later kills 15%. Best endless depth + weekly clears are saved (v21).
#pragma once
#include <nds.h>
#include "data_types.h"

#define DUNGEON_SAVE_MAX 8          // the v21 block
// (bughunt) 13 dungeons outgrew the v21 block's 8: the last five forgot their weekly clear (and best
// depth) at every load, so their guaranteed weekly rare came back after each reload. v43 adds 16 more rows.
#define DUNGEON_SAVE_MORE 16        // the v43 block (save.h dungeonsMore)
#define DUNGEON_SAVE_ALL (DUNGEON_SAVE_MAX + DUNGEON_SAVE_MORE)
typedef struct { u32 hash; u32 week; u32 best; } DungeonSave;

void Dungeon_OnMapChange(const LevelInfo *from, const LevelInfo *to);
u16 Dungeon_LevelBonus(void);       // extra mob levels (endless, past the first loop)
void Dungeon_OnBossKill(void);
u16 Dungeon_Depth(void);            // 0 = not in a dungeon
u32 Dungeon_Best(int d);            // best endless depth
bool Dungeon_WeeklyDone(int d);     // this calendar week's guaranteed rare already taken

void Dungeon_Capture(DungeonSave out[DUNGEON_SAVE_ALL]);       // both save blocks, rows by hash
void Dungeon_Apply(const DungeonSave in[DUNGEON_SAVE_ALL]);

// ------------------------------------------------------------------ difficulty (v62)
// Walking through a dungeon's entrance (not an endless one) opens the entry window (ui_dungeon.c); Hard unlocks
// once this hero has cleared the dungeon on Normal. A Hard run: monsters DUNGEON_HARD_LV levels over Normal (or the
// hero's level, when higher), DUNGEON_HARD_HP_PCT HP and DUNGEON_HARD_DMG_PCT damage, the boss enrages under
// DUNGEON_ENRAGE_PCT % HP, standing x DUNGEON_HARD_REP_PCT %, a par time on the HUD (hardtimer.c): beating it upgrades
// the treasure chest (lootroom.c). The week's first-clear standing (REP_WEEKLY) is per dungeon, either difficulty.
#define DUNGEON_HARD_LV       5
#define DUNGEON_HARD_HP_PCT   160
#define DUNGEON_HARD_DMG_PCT  130
#define DUNGEON_HARD_REP_PCT  150
#define DUNGEON_ENRAGE_PCT    30      // the boss's enrage: under this share of its HP
#define DUNGEON_ENRAGE_DMG_PCT 125    // ... then it hits this much harder
#define DUNGEON_PAR_FLOOR_S   150     // the par time: this per floor ...
#define DUNGEON_PAR_BOSS_S    120     // ... and this for the boss
enum { DCHEST_NORMAL, DCHEST_HARD, DCHEST_PAR };   // the treasure chest's tier (LootRoom_OnBossKill)

bool Dungeon_HasHard(int d);        // a dungeon with a treasure room (not the endless one)
void Dungeon_SetHard(int d, bool hard);   // the entry window's choice, before walking in
bool Dungeon_Hard(void);            // standing in a Hard run (a floor or its treasure room)
u8 Dungeon_HardLevel(u32 normalLv); // a Hard monster's level
int Dungeon_HardBonus(int d);       // levels a Hard run's gear band rises
void Dungeon_Levels(int d, bool hard, u8 *lo, u8 *hi);   // the monsters' level range (the window's "Lv")
bool Dungeon_ClearedNormal(int d);  // (test mode hard_open=1: every dungeon)
bool Dungeon_ClearedHard(int d);
u32 Dungeon_HardBest(int d);        // best Hard clear, seconds (0 = none)
u32 Dungeon_Par(int d);             // seconds
bool Dungeon_Timer(u32 *secs, u32 *par, bool *done);   // a Hard run here: its clock (done: the boss fell)
void Dungeon_TestTick(void);        // test mode entry=1 / vault=2 (testmode.h): once a frame
// ------------------------------------------------------------------ the run.
// From walking in to leaving or the boss falling: the floors
// cleared (a bit each) and the bosses already met on the boss floor (a bit each). A fall inside revives the hero at
// floor 1's start (an endless dungeon: the start of the floor they fell on); cleared floors stay empty and a boss met
// before comes straight back, at full HP. Not saved: a reload inside a dungeon starts a fresh run on that floor.
void Dungeon_FloorCleared(void);    // this floor's monsters are all down (mob.c)
bool Dungeon_FloorWasCleared(void); // ... earlier this run: it stays empty
void Dungeon_BossCame(int i);       // this floor's boss i appeared (mob.c)
bool Dungeon_BossWasUp(int i);      // ... earlier this run: it comes back without its kills
int Dungeon_ReviveLevel(void);      // where a fall in here revives the hero (-1: not in a dungeon run, or no lives left)
int Dungeon_OnDeath(void);          // a fall: Dungeon_ReviveLevel, spending one of the endless dungeon's weekly lives
// an
// endless dungeon revives the hero on the floor they fell on ENDLESS_LIVES_PER_WEEK times a calendar week (Cal_Week, the
// weekly chest's and the reset price's clock); after that a fall there ends the run in town. Saved (v80).
#define ENDLESS_LIVES_PER_WEEK 3
int Dungeon_LivesLeft(void);        // this week's endless revives left
bool Dungeon_InEndless(void);       // standing in an endless dungeon
void Dungeon_LivesGet(u8 *used, u32 *week);
void Dungeon_LivesSet(u8 used, u32 week);

void Dungeon_CaptureMore(u32 *normal, u32 *hard, u16 best[DUNGEON_SAVE_ALL]);   // bits / times by save row
void Dungeon_ApplyMore(const DungeonSave rows[DUNGEON_SAVE_ALL], u32 normal, u32 hard, const u16 best[DUNGEON_SAVE_ALL]);
