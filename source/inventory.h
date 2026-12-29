// Bag: four tabs (= ItemType): EQUIP, ETC, MINI, CASH. Stacks up to the item's maxStack.
// Capacity:
// INV_BASE a tab to start, INV_STEP more per Bag Expansion coupon (items.json use.bag: once per major town, act
// finales, big feats, harder quests, the Grist shop, Tailoring), up to INV_CAP, MapleStory's classic 96.
// The reagent bag: a fifth tab, INV_LIFE, for the Etc items the life
// skills turn up or use (ore, timber, herbs, fish, seeds and crops, trap loot, what recipes make and what they take).
// Which ones: worked out from the packed life tables (Inv_LifeCat), so new content is in it by itself. An item keeps
// its ItemType (gItems[].type: its card, the Market's sorting); where it lives is Inv_TabOf. A stack holds up to
// INV_LIFE_STACK.
// the tab starts at INV_LIFE_BASE slots and grows by INV_LIFE_STEP a bag (the Reagent Pouch for Grist, eight
// sewn ones: tools/life_bags_2026_11_29.py) to INV_LIFE_CAP, a slot for every kind.
#pragma once
#include <nds.h>
#include "enhance.h"
#include "gen/assets.h"

// the pockets' tab order on
// every page: Equip, Use, Life, Etc, Cash (the save keeps enum ItemType's order)
// then Life, the reagent bag
#define INV_LIFE ITYPE_COUNT                // the reagent bag's tab
#define INV_TABS (ITYPE_COUNT + 1)
static inline u8 Inv_TabAt(int pos)
{
    static const u8 k[INV_TABS] = { ITYPE_EQUIP, ITYPE_USE, INV_LIFE, ITYPE_ETC, ITYPE_CASH };
    return k[pos];
}
static inline int Inv_TabPos(u8 tab)
{
    for (int i = 0; i < INV_TABS; i++)
        if (Inv_TabAt(i) == tab)
            return i;
    return 0;
}
extern const char *const gInvTabGlyph[INV_TABS];   // its glyph
extern const char *const gInvTabName[INV_TABS];   // by tab (not position): "Equip", "Etc", "Use", "Cash", "Life"

#define INV_CAP  96                         // the most slots of Equip / Use / Etc / Cash
#define INV_LIFE_CAP   240                  // the reagent bag: every kind has a slot (235 kinds)
#define INV_LIFE_BASE  48
#define INV_LIFE_STEP  12
#define INV_LIFE_STACK 9999
#define INV_SLOTS_ALL  (ITYPE_COUNT * INV_CAP + INV_LIFE_CAP)   // every slot of every tab
#define INV_BASE 24
#define INV_STEP 4
#define ITEM_EMPTY 0xFFFF

typedef struct {
    ItemStack *const slot[INV_TABS];        // [tab][0 .. capacity); item = ITEM_EMPTY when free (const: an Inventory
                                            // can't be copied to roll back; ask Inv_Room first)
    u8 capacity[INV_TABS];                  // (INV_LIFE: INV_LIFE_BASE .. INV_LIFE_CAP)
    ItemEnh enh[INV_CAP];                   // scroll upgrades of each Equip-tab item (moves with it)
} Inventory;

extern Inventory gInv;
extern u32 gInvStamp;     // bumps on every change (pages redraw when it moves; quest.c caches NPC marks on it)

void Inv_Clear(void);                    // empty, every tab back to INV_BASE
static inline int Inv_StepOf(u8 tab) { return tab == INV_LIFE ? INV_LIFE_STEP : INV_STEP; }
static inline int Inv_CapOf(u8 tab) { return tab == INV_LIFE ? INV_LIFE_CAP : INV_CAP; }
bool Inv_Expand(u8 tab);                 // + Inv_StepOf slots (false = already Inv_CapOf)
void Inv_LifeFit(u8 saved);              // at load: the Life tab's saved size (0 = older save: the base), never less
                                         // than what is in it
// the same, remembering the one-of-a-kind bag that gave them (its use.unique; 0 = a coupon): the Bag
// page dyes those slots' wells in its leather (ui_bag.c)
#define INV_EXPANSIONS ((INV_CAP - INV_BASE) / INV_STEP)
extern u8 gBagSrc[ITYPE_COUNT][INV_EXPANSIONS];
bool Inv_ExpandFrom(u8 tab, u8 unique);
u8 Inv_SlotLeather(u8 tab, int slot);    // the bag (use.unique) that gave this slot, 0 = the base / a coupon
// One-of-a-kind bags (boss leathers): bit u-1 set once that bag was sewn into the bag (save v51)
extern u32 gBagsSewn[2];
static inline bool Inv_BagSewn(u8 u) { return u && (gBagsSewn[(u - 1) >> 5] >> ((u - 1) & 31)) & 1; }
static inline void Inv_MarkBagSewn(u8 u) { if (u) gBagsSewn[(u - 1) >> 5] |= 1u << ((u - 1) & 31); }
// What a life item is (the reagent bag's groups); LCAT_NONE = not one
enum LifeCat { LCAT_NONE, LCAT_ORE, LCAT_WOOD, LCAT_HERB, LCAT_FISH, LCAT_FARM, LCAT_TRAP, LCAT_MADE, LCAT_DROP, LCAT_COUNT };
u8 Inv_LifeCat(u16 item);
int Life_ToolSkill(u16 item);                       // life.h (life skill tools are equipment: the Equip tab)
static inline u8 Inv_TabOf(u16 item)
{
    return Inv_LifeCat(item) ? INV_LIFE : item >= ITEM_COUNT ? ITYPE_ETC : Life_ToolSkill(item) >= 0 ? ITYPE_EQUIP : gItems[item].type;
}
static inline u16 Inv_MaxStack(u16 item)
{
    return Inv_LifeCat(item) ? INV_LIFE_STACK : gItems[item].maxStack ? gItems[item].maxStack : 1;
}
void Inv_SortLife(void);                 // the reagent bag: one stack a kind, by group (at load: it moves slots)
// a tab's stacks merged, in order, no gaps; gear keeps
// its upgrades. Equip / Cash: slot, the level from the top, rarity. Use: HP, MP, both, cures, buff food, ammunition,
// returns, nets, scrolls, recipe books, bag expansions, boxes. Etc: what a quest or a recipe wants, then by worth.
void Inv_Sort(u8 tab);
int Inv_SortCmp(u16 a, u16 b);           // that order across tabs too (the Bag's tab order first): the vault, the chest
int Inv_LifeCmp(u16 a, u16 b);           // its order: group, then the items' own
// Adds as much as fits (fills stacks, then free slots). Returns leftover count.
u16 Inv_Add(u16 item, u16 count);
bool Inv_Keep(void);        // the whole bag kept aside (demo.c) ...
void Inv_PutBack(void);     // ... and put back as it was
bool Inv_HasRoomFor(u16 item);
u32 Inv_Room(u16 item);                  // how many of it still fit (Inv_Add of that many leaves nothing over)
void Inv_RemoveAt(u8 tab, u8 idx, u16 count);
// Move/merge/swap within a tab (drag between cells).
void Inv_Move(u8 tab, u8 from, u8 to);
u8 Inv_Used(u8 tab);
int Inv_FirstFree(u8 tab);
u32 Inv_Count(u16 item);                 // total across stacks
bool Inv_Take(u16 item, u16 count);
// The plain item plus its quality-star variants (quests, recipe inputs). Take uses plain first.
u32 Inv_CountKin(u16 item);
bool Inv_TakeKin(u16 item, u16 count);      // all-or-nothing (skill ammo)
// An equip that carries scroll upgrades (unequipped gear). Returns the bag index, -1 = no room.
int Inv_AddEquip(u16 item, const ItemEnh *enh);
// (audit 16) asked about before it's sold or thrown away: Rare or better, or scrolled / crafted
static inline bool Inv_Precious(u16 item, const ItemEnh *e) { return gItems[item].rarity >= RARITY_RARE || (e && !Enh_Empty(e)); }
static inline ItemEnh *Inv_Enh(u8 tab, u8 idx) { return tab == ITYPE_EQUIP ? &gInv.enh[idx] : NULL; }
