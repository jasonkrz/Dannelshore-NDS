// The Bag's loot filter and "mark to sell".
//
// The filter: every box ticked keeps that kind of loot (all ticked by default: nothing is thrown away until a box is
// unticked). A drop the filter doesn't keep never reaches the bag (drops.c Give; offline loot too). Quest items are
// always kept. Marks: a set of items (by key) marked to sell; the Bag shows a coin on them, tooltips say so, and the
// shop's Sell page puts them first and can sell them all at once.
#pragma once
#include <nds.h>

#define LOOT_RANGE_ALL 0            // gear of any level
// range k (1..3): gear at most 10 / 20 / 30 levels under you (gear above your level is always kept)
#define LOOT_RANGES 4
#define SELL_MARKS 128

typedef struct {
    u8 rarityOff;                   // bit per Rarity: unticked = thrown away
    u8 typeOff;                     // bit per bag tab (Equip / Etc / Use / Cash / Life: inventory.h Inv_TabOf)
    u16 weaponOff;                  // bit per WeaponType: weapons of that type
    u16 classOff;                   // bit per ClassId: gear only that class wears (unticked = thrown away)
    u8 myClassOnly;                 // 1: gear your class can't wear is thrown away
    u8 range;                       // LOOT_RANGE_ALL or 1..3
    u8 upgradesOnly;                // 1: gear that isn't better than what you wear in its slot is thrown away
    u8 count;                       // (this run) how many drops were thrown away, for the page
    u8 _pad[22];
} LootFilter;                       // 32 B, saved (v57)
_Static_assert(sizeof(LootFilter) == 32, "LootFilter is 32 bytes in the save");

extern LootFilter gLootFilter;

bool LootFilter_Keeps(u16 item);    // false: the filter throws this drop away
bool LootFilter_Any(void);          // any box unticked
void LootFilter_Reset(void);        // all ticked
const char *LootFilter_RangeName(u8 r);
bool LootFilter_Better(u16 item);    // gear that beats what you wear in its slot (rings: the weaker one; none worn: true)

bool SellMark_Is(u16 item);
void SellMark_Toggle(u16 item);
int SellMark_Count(void);
void SellMark_Capture(u32 out[SELL_MARKS]);   // item key hashes, 0 = none
void SellMark_Apply(const u32 in[SELL_MARKS]);

// Favourites.
// A star on one gear piece
// (enhance.h ItemEnh.fav: it follows that piece into the bag, worn, the vault, loadouts). A favourite is never taken by a
// bulk action: Store all (storage.c), the Wardrobe's Store all / Upgrade, Sell marked / Sell junk (the shop, the Bag's
// sack), the quest toll's pick. Sold, discarded or listed one at a time: refused ("Favourite: not sold"). Marks and stars
// exclude each other: a star clears the item's sell mark; marking an item to sell clears the stars on its copies in the bag.
#include "enhance.h"
bool Fav_Toggle(ItemEnh *e, u16 item);  // the new state
void Fav_ClearKey(u16 item);            // every copy of it in the bag's Equip tab: no longer a favourite
