// Storage:
// a vault kept by the storage keepers (MapleStory's Mr. Lee & co.) in the big towns'
// banks. One vault per hero, saved with them (save v39); every keeper opens the same vault. Gear keeps its scroll
// upgrades and crafted bonuses in there. Starts at STORAGE_BASE slots; a keeper sells STORAGE_STEP more at a time
// (meso, rising) up to STORAGE_MAX. Later (homestead builder): a storage chest you place opens it too.
// Account-wide: every hero on this
// ROM's saves opens the same vault (MapleStory's storage is per account too), at every keeper and the Croft Chest.
// It lives in its own file, <rom>.vault (save.c); the slots bought and the best Croft storage tier any hero has
// reached count for all of them. A hero save from before keeps its own vault rows: they move into the shared one
// at its next load (what doesn't fit goes to the mail).
// Amounts (Storage_DepositN / WithdrawN), one sort (Storage_Sort). The scroll case:
// the Scrollkeeper beside the storage keepers holds your enhancement scrolls (gItems[].use->scroll), a count per
// kind, no slots: account-wide, in the same <rom>.vault (its version 2).
#pragma once
#include <nds.h>
#include "enhance.h"
#include "gen/assets.h"

#define STORAGE_BANK_MAX 48      // what the keepers sell up to (and the v39 save rows)
#define STORAGE_MAX  96          // + the Croft's storage tiers (croft.c; save v45 rows 48..95)
#define STORAGE_BASE 12
#define STORAGE_STEP 6

typedef struct {
    ItemStack slot[STORAGE_MAX];        // item = ITEM_EMPTY when free
    ItemEnh enh[STORAGE_MAX];           // a gear piece's upgrades (move with it)
    u8 cap;                             // slots bought so far (0 in older saves = STORAGE_BASE)
    u8 croftBonus;                      // the most Croft storage slots any hero has had (the vault file)
    u32 dust;                           // (vault v12) Ember Dust, and the gear powers known: a bit each
    u32 powers[4];                      // (gearpower.h; the account's, as everything here)
} Storage;

extern Storage gStorage;
extern u32 gStorageStamp;               // bumps on every change

void Storage_Reset(void);               // a new hero: empty, base size
int  Storage_Cap(void);                 // the bank's slots + the Croft's
int  Storage_BankCap(void);             // slots bought from the keepers
int  Storage_Used(void);
u32  Storage_ExpandCost(void);          // meso for the next STORAGE_STEP slots (0 = full size)
bool Storage_Expand(void);              // pays it: false = maxed or not enough meso
// Up to n of a stack (stackables merge into stacks already there). Returns how many moved (0 = no room).
u16  Storage_Deposit(u8 tab, u8 idx, u16 n);     // bag tab / slot -> the vault
u16  Storage_Withdraw(u8 idx, u16 n);            // vault slot -> the bag
bool Storage_Has(u16 item);             // some of it is in the vault
u32  Storage_Count(u16 item);
bool Storage_Here(void);                // a keeper or the Croft Chest stands on this map: crafting may
                                        // draw materials from the vault here (the Croft's only once the deed is yours)
u32  Storage_CountKin(u16 item);        // plain + its quality-star variants, as Inv_CountKin
bool Storage_TakeKin(u16 item, u16 count);   // out of the vault, plain first; false = not that many (nothing taken)
// Every stack of a bag tab (or of what the vault holds already: same) -> the vault; things marked to sell stay, and
// favourite gear (ItemEnh.fav). Returns the stacks that went, whole or in part.
int  Storage_DepositAll(u8 tab, bool same);
void Storage_Sort(void);                // stacks merged, in Inv_SortCmp's order, the free slots last
void Storage_Move(u8 from, u8 to);      // within the vault: merge / swap (as Inv_Move)
u16  Storage_DepositAt(u8 tab, u8 idx, u8 to);   // a whole stack into that vault slot when it's free or the same item,
                                                 // else wherever it fits: how many moved
u16  Storage_Put(u16 item, u16 count, const ItemEnh *enh);   // straight into the vault: how many didn't fit

#define SCROLL_KINDS 128                // the case's rows (57 scrolls; the vault file keeps them all)
extern ItemStack gScrollCase[SCROLL_KINDS];     // sorted (slot, weapon type, stat, chance), no gaps; ITEM_EMPTY ends it
static inline bool Scroll_Is(u16 item) { return item < ITEM_COUNT && gItems[item].use->scroll; }
int  ScrollCase_Kinds(void);
u32  ScrollCase_Count(u16 item);
u16  ScrollCase_Store(u16 item, u16 n);         // bag, then vault -> case: how many went
u16  ScrollCase_Take(u16 item, u16 n);          // case -> bag: how many fitted
u32  ScrollCase_StoreAll(void);                 // every scroll in the bag and the vault
bool ScrollCase_Put(u16 item, u16 n);           // straight into it (save.c): false = no row left
int  Scroll_Cmp(u16 a, u16 b);                  // the case's order
// scroll satchels: one in the bag catches the scrolls the hero gains, up to its amount.
// the satchels hold their own
// scrolls (gScrollSack, saved with the hero, v89), not the Scrollkeeper's case (the account vault's). At the
// Scrollkeeper, Store / Store all empty them into the case.
#define SCROLL_SACK_PLAIN   40
#define SCROLL_SACK_GILDED  100
#define SCROLL_SACK_MASTER  200
#define SCROLL_SACK_KINDS   64           // the satchels' rows (57 scrolls); save.h SaveData.sack
extern ItemStack gScrollSack[SCROLL_SACK_KINDS];   // the case's order, no gaps; ITEM_EMPTY ends it
u32  ScrollSack_Cap(void);                      // every satchel in the bag's amounts, added up (0 = none)
u32  ScrollCase_Total(void);                    // scrolls in the case, every kind
u32  ScrollSack_Total(void);                    // scrolls in the satchels, every kind
int  ScrollSack_Kinds(void);
u32  ScrollSack_Count(u16 item);
u32  ScrollSack_Room(u16 item);                 // how many of this scroll the satchels would take now
u16  ScrollSack_Put(u16 item, u16 n);           // straight in (a gain: Inv_Add): how many went
u16  ScrollSack_Store(u16 item, u16 n);         // bag -> satchels: how many went
u32  ScrollSack_StoreAll(void);                 // every scroll in the bag that fits
u16  ScrollSack_Take(u16 item, u16 n);          // satchels -> bag: how many fitted
u32  ScrollSack_ToCase(void);                   // satchels -> the Scrollkeeper's case: how many went
void ScrollSack_Reset(void);                    // a new hero / an older save: empty
void ScrollSack_Load(u16 item, u16 n);          // save.c: straight in, no cap
