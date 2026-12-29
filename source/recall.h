// Past battles:
// recall.c. A story boss this hero has beaten (maps.json bosses, spawn "quest", its quest done) can be
// fought again, each once a day, from the Memory Keeper's page or Leira's.
#pragma once
#include "data_types.h"
#include "mob.h"

typedef struct { u8 boss; u16 level, quest; MobId species; } RecallDef;   // gLevels index, its bosses[] slot
#define RECALL_MAX 16

int Recall_List(RecallDef out[RECALL_MAX]);     // the ones this hero has beaten, by level
bool Recall_Today(const RecallDef *r);          // beaten again today already
int Recall_Level(const RecallDef *r);           // the level it would come at: the hero's, never under its own
void Recall_Go(const RecallDef *r);             // to its ground, where it rises
bool Recall_Holds(int quest);                   // this visit is a past battle's: the other quests' bosses wait
bool Recall_Wants(int quest, MobId species);    // recalled, here, and not beaten yet (quest.c Quest_WantsBoss)
void Recall_OnMapChange(void);                  // (mob.c Boss_OnMapChange) gone elsewhere: called off
void Recall_OnKill(MobId species);              // (mob.c Kill)
void Recall_Update(void);                       // (mob.c Boss_Update) every frame: the fight's clock
void Recall_OnHit(const Mob *m);                // (mob.c Mobs_ApplyHit) the first blow on it starts the clock
// (v94) the quickest past battle against each boss, from the first blow to its fall, kept in the save
typedef struct { u16 key, ds; } RecallBest;     // key: the low half of the boss's gMobHash (0 = empty); ds: tenths of a second
u16 Recall_Best(const RecallDef *r);            // tenths of a second, 0 = none yet
// (Barrow Talismans for past battles) the day's win over a boss pays RECALL_TAL of them, and
// RECALL_TAL_BEST more when it beats the best time kept for that boss
#define RECALL_TAL      5
#define RECALL_TAL_BEST 3
bool Recall_Sells(u16 item);                    // Hu's shelf: a piece of a boss this hero has beaten, not found yet (shop.c)
void Recall_Capture(u32 *day, u32 *mask, RecallBest best[RECALL_MAX]);
void Recall_Apply(u32 day, u32 mask, const RecallBest *best);      // best NULL = none (an older save, a new hero)
