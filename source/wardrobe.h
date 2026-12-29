// The Wardrobe.
// The Collection log (collect.h) is the record of what a hero ever found; the Wardrobe holds
// the pieces themselves, one of each, with their upgrades. It is the account's: it lives in the vault file (save.c, vault
// v3), so every hero and class fills and uses the same one.
//
// Looks: a worn look is a piece of gear in gPlayer.cosmetic[] (a cash cosmetic is worn from the bag; a look stays in the
// Wardrobe), so it changes what shows and nothing else. Any hero may wear any look: a set's once the set is complete
// (a piece kept for every slot it covers), a piece of no set as soon as it is kept. A weapon's look shows on a weapon of
// its own type, a shield's over a shield.
//
// Rewards: the share of the set pieces that can be had that is kept (Wardrobe_Counted), in tiers (content/wardrobe.json).
#pragma once
#include <nds.h>
#include "collect.h"
#include "combat.h"
#include "enhance.h"

#define WARDROBE_BYTES   (COLLECT_IDS / 8)
#define WARDROBE_SAVE_LO 384            // the v3 block's kept bits (numbers 0-3071); vault v9's keptMore holds the rest
#define WARDROBE_UPGRADED 64            // the v3 block's rows: a vault before v10 kept at most this many upgraded pieces

// vault v3: 3,072 bytes
typedef struct { u16 id; u8 tier, rf; ItemEnhSave enh; CraftSave craft; } WardrobeRow;   // 42 B; id = collect_ids number + 1, 0 = free; tier: its lines' tiers (older: 0 = T1); rf: its reforge count (enhance.h ItemEnh.rf; older: 0)
typedef struct { u8 kept[WARDROBE_SAVE_LO]; WardrobeRow up[WARDROBE_UPGRADED]; } WardrobeSave;
typedef struct { u8 kept[WARDROBE_BYTES - WARDROBE_SAVE_LO]; } WardrobeMore;   // (vault v9) numbers 3072-4095
typedef struct { u16 id; u8 tier, rf; CraftSave craft; } WardrobeLite;         // (vault v10) a piece with bonus lines only
// vault v10: the rows follow the file's fixed part, the lite ones first (save.c). RowsFor: room for n (NULL: no memory)
const void *Wardrobe_Rows(bool lite, u16 *n);
void *Wardrobe_RowsFor(bool lite, u16 n);
void Wardrobe_Reset(void);
void Wardrobe_Capture(WardrobeSave *out, WardrobeMore *more);
void Wardrobe_Apply(const WardrobeSave *in, const WardrobeMore *more);
void Wardrobe_Ready(void);              // after a hero and the vault are loaded: counts, looks no longer kept, stats

bool Wardrobe_Has(u16 item);
void Wardrobe_Each(void (*got)(u16 item));     // every kept piece
const ItemEnh *Wardrobe_Enh(u16 item);  // a kept piece's upgrades (NULL = plain)
bool Wardrobe_Here(void);               // pieces go in and out in towns and at the Croft (as at the keepers)
enum { WARD_OK, WARD_HAVE, WARD_FULL, WARD_AWAY, WARD_BAG, WARD_FAV };
int Wardrobe_Store(u16 item);           // one, from the bag (a plain one first), else the vault; never a favourite
                                        // (ItemEnh.fav): WARD_FAV when only favourites are there
int Wardrobe_Take(u16 item);            // back to the bag, upgrades and all
// a better copy of a kept piece in the bag (more stats, more / higher bonus lines): its bag slot, -1 none;
// Wardrobe_Upgrade swaps them (the kept one comes out into that slot): WARD_OK / WARD_HAVE (none) / WARD_AWAY / WARD_FULL
int Wardrobe_UpgradeSlot(u16 item);
int Wardrobe_Upgrade(u16 item);
int Wardrobe_InBag(u16 item);           // how many the bag holds
bool Wardrobe_InVault(u16 item);
// Every missing piece in the bag
// (the better and the upgraded ones too, they come back out as they went in) and every plain one in the vault that doesn't
// beat what this hero wears: how many; store = put them in. better (or NULL): how many of them this hero could wear and
// beat what they wear, or are upgraded.
int Wardrobe_All(bool store, int *better);

bool Wardrobe_Counted(u16 item);        // counts for the %: a set piece that something gives
int Wardrobe_Kept(void);                // counted pieces kept
int Wardrobe_Total(void);
int Wardrobe_Pct(void);                 // 0..100, rounded down
void Wardrobe_AddMods(StatBlock *s);    // player.c: the tiers reached

bool Wardrobe_SetDone(u8 set);
bool Wardrobe_CanLook(u16 item);
bool Wardrobe_Wearing(u16 item);        // its look is on
bool Wardrobe_WearingSet(u8 set);
int Wardrobe_WearSet(u8 set);           // the whole look (the other looks come off): WARD_OK / WARD_BAG
int Wardrobe_WearPiece(u16 item);
void Wardrobe_LookOff(u8 slot);
void Wardrobe_LooksOff(void);           // every look (cash cosmetics stay)
u8 Wardrobe_LookSet(void);              // the set whose whole look is on, 0xFF none (its aura and outfit show)
// What the Wardrobe can hold: any equipment, set or not, and cash cosmetics with a look of their own
// and the life skill tools
int Life_ToolSkill(u16 item);
static inline bool Wardrobe_Storable(u16 item)
{
    return item < ITEM_COUNT && (gItems[item].type == ITYPE_EQUIP ||
                                 (gItems[item].type == ITYPE_CASH && gItems[item].layerFile != NULL) ||
                                 Life_ToolSkill(item) >= 0);
}
// A look (gear in a cosmetic slot), not a cash cosmetic worn from the bag: a cash piece the Wardrobe keeps is a look
// too; one still in the bag is not
static inline bool Wardrobe_IsLook(u16 item)
{
    return item < ITEM_COUNT && (gItems[item].type == ITYPE_EQUIP ||
                                 (gItems[item].type == ITYPE_CASH && Wardrobe_Has(item)));
}
