// Achievements ("Feats", Journal page) + titles (content/achievements.json via
// tools/pack_tables.py). Each counts something the game already tracks (level,
// kills, bestiary, shinies, life skills, quests, zones, Free Market earnings...) or
// one of the lifetime counters below. Reaching the target marks it done for good
// (checked once a second, with a toast); the reward (Grist, meso, a title) is
// claimed on the Feats tab. One title is worn at a time and its stats count while
// it's worn (Player_RecalcStats).
#pragma once
#include <nds.h>
#include "combat.h"

// order = tools/pack_tables.py ACH_TRACKS
enum AchTrack {
    ACHT_LEVEL, ACHT_KILLS, ACHT_SPECIES, ACHT_SHINY, ACHT_OFFLINE, ACHT_LIFE_LEVEL, ACHT_LIFE_TOTAL,
    ACHT_CRAFTED, ACHT_MASTERWORK, ACHT_SCROLL_OK, ACHT_SCROLL_FAIL, ACHT_MARKET, ACHT_QUESTS,
    ACHT_ZONES, ACHT_GATHERED, ACHT_TRAPPED, ACHT_MESO, ACHT_DEPTH, ACHT_DUNGEONS,
    ACHT_SLAY, ACHT_SEASONAL, ACHT_WORK_ORDERS, ACHT_WORLDBOSS, ACHT_HARD,
    ACHT_EGGED,                                                                // Mischief Night
    // (plan 2.7) a festival's daily tasks / bosses of the day / own mechanic (gFestLife, AchDef.fest);
    // META: the feats of its group done; YEAR: the META feats done
    ACHT_FEST_TASKS, ACHT_FEST_BOSS, ACHT_FEST_SIG, ACHT_FEST_META, ACHT_FEST_YEAR,
    ACHT_FEST_GIFTS,                                                           // Frostfall's townsfolk sent a gift (ever)
    ACHT_PC_PIE, ACHT_PC_CAKE,                                                 // Pie vs Cake won on that side (ever)
    ACHT_FIRES_HEART, ACHT_FIRES_BAD,                                          // Midsummer bonfires lit this window: Heartland / Badlands
    // (tools/repeatable_feats_2026_12_09.py) daily / weekly board notices handed in; and how many of a set
    // (gAchSets: a far board's bounties, a dungeon weekly) have been handed in at least once
    ACHT_DAILY, ACHT_WEEKLY, ACHT_BOARD_SET, ACHT_WEEKLY_SET,
    ACHT_PET_WINS, ACHT_PET_TAMERS, ACHT_PET_MAX,                // pet battles (petbattle.h)
    ACHT_COUNT
};
// the Feats filter; = pack_tables ACH_CATS
enum AchCat { ACAT_COMBAT, ACAT_SLAYER, ACAT_LIFE, ACAT_SEASONAL, ACAT_RARE, ACAT_OTHER, ACAT_COUNT };

// lifetime counters kept only for achievements (saved)
// FEAT_WORLDBOSS / FEAT_HARD took the two spare counters (titles.h): world bosses slain, Hard clears
// FEAT_SEASONAL (festival notices handed in) / FEAT_WORK (work orders) start the v67 block
enum { FEAT_CRAFTED, FEAT_MASTERWORK, FEAT_SCROLL_OK, FEAT_SCROLL_FAIL, FEAT_GATHERED, FEAT_DUNGEONS, FEAT_WORLDBOSS, FEAT_HARD,
       FEAT_SEASONAL, FEAT_WORK, FEAT_EGGED,                          // EGGED: townsfolk egged
       // daily / weekly notices handed in; SET_*: bit i = gAchSets entry group i handed in once (saved
       // in the v67 block's spare slots: no save change)
       FEAT_DAILY, FEAT_WEEKLY, FEAT_SET_BOARDS, FEAT_SET_WEEKLIES, FEAT_COUNTERS = 16 };
#define FEAT_COUNTERS_V19 8             // the first block (save v19); the rest are v67
extern u32 gFeatCount[FEAT_COUNTERS];
bool Demo_Active(void);                 // a class demonstration counts toward no feat (demo.h)
static inline void Feat_Add(int c, u32 n) { if (!Demo_Active()) gFeatCount[c] += n; }
static inline void Feat_Max(int c, u32 v) { if (!Demo_Active() && v > gFeatCount[c]) gFeatCount[c] = v; }

typedef struct {
    u32 hash;
    const char *name, *desc;
    u8 track;
    u32 n;                  // target
    u16 grist;
    u32 meso;
    const char *title;      // NULL = no title
    const StatMod *mods;    // title stats while worn
    u8 modCount;
    u16 item;               // an item given on claiming it (a Bag Expansion coupon), ITEM_NONE = none
    u8 cat;                 // AchCat
    u8 slay;                // slayer feats: the monster group counted (gMobSlay, gSlayPlural), 0 = none ...
    u8 slayDmg, slayMeso;   // ... and once done, % more damage / meso against that group for good
    u16 badge;              // its guild-emblem badge, a UI icon (tools/guild_badges.py)
    u8 fest;                // the festival counted (gFestivals index + 1), 0 = none
    u8 group;               // ... and the meta it belongs to (ACHT_FEST_META counts its group's feats), 0 = none
} AchDef;

// a quest that marks a set feat's bit when handed in (tools/pack_tables.py, achievements.json "sets")
typedef struct { u16 quest; u8 counter; u8 bit; } AchSetQuest;

void Ach_Reset(void);
void Ach_QuestDone(int q);          // a quest was handed in: the notice counters and set bits
u32 Ach_Progress(int a);            // current count toward gAchs[a].n
bool Ach_Done(int a);
bool Ach_Claimed(int a);
int Ach_DoneCount(void);
int Ach_Unclaimed(void);            // done, reward not taken
bool Ach_Claim(int a);              // pays the reward (false: not done / already)
int Ach_Title(void);                // achievement whose title is worn, -1 = none
bool Ach_SetTitle(int a);           // -1 = take it off; needs a claimed title
void Ach_AddMods(StatBlock *s);     // worn title's stats
void Ach_Tick(void);
int Ach_Order(int row);             // Feats list: achievement shown at row (newest unlock first, then the rest)
// Slayer feats done:
// % more damage (mob.c, a hit) and meso (Mob_Reward) against this species
s32 Ach_SlayDmgPct(u16 species);
s32 Ach_SlayMesoPct(u16 species);

// save v19 (64 slots, 8 counters) + v67 (64 more slots, 8 more counters)
typedef struct { u32 hash; u8 claimed, _p; u16 seq; } AchSave;    // 8 B; seq = unlock order (0 = before v27.1)
#define ACH_SAVE_SLOTS 128
#define ACH_SAVE_V19 64
void Ach_Capture(u32 count[FEAT_COUNTERS], AchSave s[ACH_SAVE_SLOTS], u32 *title);
void Ach_Apply(const u32 count[FEAT_COUNTERS], const AchSave s[ACH_SAVE_SLOTS], u32 title);
