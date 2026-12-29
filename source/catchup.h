// Catch-up journals.
//
// The account remembers every town any of its heroes has brought to Exalted (the vault file, vault v4: save.c). From
// then on that town's general store (shops.json lines marked "account", shop.c) sells to every hero:
//  - its Field Journal (use): EXP, once a real day per hero (any town's journal; save v63 journalDay). Hero level at or
//    under the town's top level: CATCHUP_JOURNAL_PCT % of the hero's own level's EXP. Up to CATCHUP_REDUCED_LV over:
//    CATCHUP_REDUCED_PCT % of a level at the town's top level. Further over, or at the level cap: no EXP, not spent.
//  - its Medallion (a medal): modest stats, and EXP +CATCHUP_TRINKET_EXP % while the hero is at or under the town's top
//    level.
// content/catchup.json (tools/catchup_2026_12_04.py, packed by tools/pack_tables.py into gCatchups).
#pragma once
#include <nds.h>
#include "combat.h"

typedef struct { u8 town; u16 journal, trinket; u8 lo, hi; } CatchupDef;   // town = gRepTowns index; lo..hi its levels

#define CATCHUP_JOURNAL_PCT 35
#define CATCHUP_REDUCED_PCT 15
#define CATCHUP_REDUCED_LV  5
#define CATCHUP_TRINKET_EXP 5
#define CATCHUP_VAULT_TOWNS 32      // vault v4: town hashes (= REP_SAVE_MAX)

bool Catchup_AccountExalted(int town);  // gRepTowns index: some hero of the account has it at Exalted
void Catchup_Tick(void);                // once a second: this hero's Exalted towns go into the account's record

int Catchup_Journal(u16 item);          // gCatchups index of a Field Journal, -1 = not one
bool Catchup_Use(u16 item);             // player.c Player_UseItem (true = read)
void Catchup_UseText(u16 item, char *out, int n);
void Catchup_AddMods(StatBlock *s);     // player.c: a Medallion's EXP while at or under its town's levels
int Catchup_TrinketHi(u16 item);        // a Medallion: its town's top level (the EXP bonus's), -1 = not one

// vault v4 (save.c VaultFile): the towns at Exalted, by town hash
void Catchup_VaultCapture(u32 out[CATCHUP_VAULT_TOWNS]);
void Catchup_VaultApply(const u32 in[CATCHUP_VAULT_TOWNS]);
// save v63: the day (time / 86400) this hero last read a journal
u32 Catchup_Day(void);
void Catchup_SetDay(u32 day);
