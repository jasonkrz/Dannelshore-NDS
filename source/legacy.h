// Legacy: the account's feats.
// Kept in the account vault
// (save.c, vault v7), not a hero's save: any hero can earn one, every hero has it. Each gives a perk for every hero
// (EXP / drop / meso %, Legacy_AddMods), some a title any hero can show (titles.c's third group of rows). Checked once
// a second (Legacy_Tick) with a toast. A feat marked secret shows "???" until it's done (a lore spoiler).
//
// Hardcore (hardcore.h): a living Hardcore hero has +HC_EXP_PCT % EXP and +HC_DROP_PCT % drop rate, and five Legacy
// feats are only for Hardcore heroes (their titles are the rarest).
#pragma once
#include <nds.h>
#include "combat.h"

#define HC_EXP_PCT  10
#define HC_DROP_PCT 10

enum LegacyPerk { LP_NONE, LP_EXP, LP_DROP, LP_MESO };

typedef struct {
    const char *name, *desc;
    const char *title;              // NULL = no title
    u8 perk, pct;                   // LegacyPerk and its size (every hero)
    bool hardcore;                  // a Hardcore feat (tagged in the list)
    bool secret;                    // "???" until done
} LegacyDef;

#define LEGACY_COUNT 22             // (+ the two heat feats; `done` has room for 32)
#define LEGACY_AT    20             // timestamps kept (the vault's layout): later feats keep none
extern const LegacyDef gLegacy[LEGACY_COUNT];

typedef struct {
    u32 done;                       // bit per gLegacy entry
    u16 classes30;                  // bit per class with a hero at Lv 30+
    u16 specClasses;                // bit per class with a hero who picked a subclass
    u32 specs;                      // bit per gSpecs index picked by some hero
    u32 at[LEGACY_AT];              // time() each was done (0 = not); the first LEGACY_AT feats only
    u16 chains;                     // bit per class whose class quests some hero finished
    u16 _p;
    u32 heirlooms;                  // bit per gHeirlooms entry the account owns (heirloom.h); was reserved
    u32 _r[2];
} LegacySave;                       // 108 B (vault v7)

void Legacy_Tick(void);             // once a second (and at a Hardcore fall): newly earned -> toast + vault
bool Legacy_Done(int i);
int Legacy_DoneCount(void);
void Legacy_AddMods(StatBlock *s);  // every hero's perks + a living Hardcore hero's bonus (Player_RecalcStats)
int Legacy_PerkTotal(u8 perk);      // the account's % of that perk
const char *Legacy_Name(int i);     // "???" for an undone secret
const char *Legacy_Desc(int i);
u32 Legacy_Heirlooms(void);         // the heirlooms the account owns (heirloom.c)
void Legacy_OwnHeirloom(int h);
void Legacy_Capture(LegacySave *s);
void Legacy_Apply(const LegacySave *s);
