// Mystery Boxes (the launch event; content/prize_machines.json "mystery_box"). A box drops from the
// world table on any kill (drops.json world). Using one takes it and gives: one of the box's own cosmetics
// (MBOX_EXCLUSIVE_PCT of the time), else one roll of the world drop table, weighted by each entry's chance (the box
// itself left out). The reveal card (gPageMysteryBox) opens on the next frame: the box shakes, pops, the prize grows in.
#pragma once
#include <nds.h>

// use.open "reliquary" (ItemData.use->useOpen OPEN_RELIQUARY): the Endless Barrow's equipment box, bought from
// Hu the Grave-Trader for Barrow Talismans (tools/endless_shop_2026_12_10.py). One gear piece of the barrow's loot band
// (dungeons.json loot_level), a boss drop's rarity spread (Drops_PickGear) and bonus lines (Enh_DropRoll boost 1, no
// depth or Hard boost), on the same reveal card. It stays shut while the bag has no room for gear.
#define OPEN_MYSTERY   1
#define OPEN_RELIQUARY 2
// Locked Coffers (tools/lockpicking_2026_12_16.py): any monster drops one now and then (drops.c COFFER_PPM),
// its tier by the monster's level. Using one: a lockpick and the coffer's Lockpicking level -> the Pins minigame
// (mg_lock.c); else a skeleton key that fits opens it outright; else "Needs Lockpicking N" / "Needs a lockpick". A pick of 40+ opens it: the coffer is
// spent, its prize shows on this reveal card; a failed pick leaves it in the bag.
#define OPEN_COFFER1   3            // Wooden: Lockpicking 1 (monsters under Lv 40)
#define OPEN_COFFER2   4            // Ironbound: 15 (Lv 40-79)
#define OPEN_COFFER3   5            // Gilded: 30 (Lv 80+)
int Coffer_Tier(u16 item);          // 1..3, 0 = not a coffer
int Coffer_Level(u16 item);         // the Lockpicking level it opens at (0 = not a coffer)
u16 Coffer_OfTier(int tier);        // the coffer item of a tier (ITEM_NONE if none)
bool Coffer_Open(u16 item);         // the pick worked: the coffer is spent, its prize given and revealed next
u16 Coffer_KeyFor(u16 coffer);      // the lowest skeleton key in the bag that opens it (ITEM_NONE: none)
bool Coffer_KeyOpen(u16 coffer);    // ... used up to open it outright (no game, no EXP): true = opened

bool MysteryBox_Use(u16 item);      // Player_UseItem for an items.json use.open item: true = opened
void MysteryBox_Update(void);       // every frame (main.c): opens the pending reveal card
