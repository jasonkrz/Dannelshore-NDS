// Heirloom gear (for the last Legacy leftover: "bought with Grist, shared by every hero, stats
// grow with the wearer's level, +EXP"). content/heirlooms.json + content/gear/heirlooms.json
// (tools/heirlooms_2026_12_17.py), packed by tools/pack_tables.py into gHeirlooms.
//
//  - Sold in Bouffon's Curios (Oakhaven's Grist shop). The first buy pays Grist and the account owns the piece from then
//    on (a bit in the vault's Legacy record, legacy.h LegacySave.heirlooms): every hero takes a copy from the same shelf
//    for nothing, one at a time (not while one is in the bag or worn).
//  - Accessory slots with no look (shoulder, belt, pendant, ring), so drops keep the slots that show.
//  - Stats: the gear file holds them at HEIRLOOM_SCALE_LV; worn, each is value x level / HEIRLOOM_SCALE_LV, rounded, at
//    least 1 (Player_RecalcStats, and Enh_ItemStats / Enh_ItemStat for the tooltips). About 4/5 of a Rare of the
//    same slot at every level.
//  - EXP: each piece's own % (not in its stats), the pieces worn adding up to HEIRLOOM_EXP_CAP.
#pragma once
#include <nds.h>
#include "combat.h"

#define HEIRLOOM_SCALE_LV 120       // = PLAYER_LEVEL_CAP: the stats in the gear file are this level's
#define HEIRLOOM_EXP_CAP  30        // % EXP from all heirlooms worn together

typedef struct { u16 item; u8 exp; } HeirloomDef;   // gen/tables.c gHeirlooms[HEIRLOOM_COUNT]

int Heirloom_Of(u16 item);                      // gHeirlooms index, -1 = not an heirloom
s32 Heirloom_Value(u16 item, u8 stat, s32 v);   // a stat of this item as the hero wears it (heirlooms: scaled)
int Heirloom_Lv(void);                          // the level the stats are shown at (the hero's, to the scale's top)
bool Heirloom_Owned(int h);                     // the account has it
void Heirloom_Own(int h);                       // the first buy: the account's from now on (the vault)
bool Heirloom_Carried(u16 item);                // this hero has one in the bag or worn
int Heirloom_StarterCopies(void);              // a new hero: a copy of each one owned (bag, else mail)
void Heirloom_AddMods(StatBlock *s);            // the EXP of the heirlooms worn (Player_RecalcStats)
