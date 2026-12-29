#include "asset.h"
#include <stdlib.h>
#include "inventory.h"
#include <string.h>

#include "junk.h"
#include "storage.h"

static ItemStack sTabs[ITYPE_COUNT][INV_CAP], sLife[INV_LIFE_CAP];
Inventory gInv = { .slot = { sTabs[0], sTabs[1], sTabs[2], sTabs[3], sLife } };
_Static_assert(ITYPE_COUNT == 4 && INV_LIFE == 4, "the tabs' arrays above");
const char *const gInvTabName[INV_TABS] = { "Equip", "Etc", "Use", "Cash", "Life" };
// each tab's glyph (gen_art.py FONT_EXTRA 0x90-0x94), drawn before its name
const char *const gInvTabGlyph[INV_TABS] = { [ITYPE_EQUIP] = "\x90", [ITYPE_USE] = "\x91", [INV_LIFE] = "\x92",
                                             [ITYPE_ETC] = "\x93", [ITYPE_CASH] = "\x94" };
u32 gInvStamp;                               // u32 (was u16): quest.c memoises on it, so it must never wrap
u32 gBagsSewn[2];
u8 gBagSrc[ITYPE_COUNT][INV_EXPANSIONS];

// ------------------------------------------------------------------ life items (the reagent bag)

static u8 sCat[(ITEM_COUNT + 1) / 2];        // LifeCat per item, a nibble each
static bool sCatBuilt;

static void SetCatOf(u16 item, u8 cat, bool use)   // the first group that names it wins
{
    if (item >= ITEM_COUNT || (gItems[item].type != ITYPE_ETC && !(use && gItems[item].type == ITYPE_USE)))
        return;
    int sh = (item & 1) * 4;
    if (!((sCat[item >> 1] >> sh) & 15))
        sCat[item >> 1] |= (u8)(cat << sh);
}
static void SetCat(u16 item, u8 cat) { SetCatOf(item, cat, false); }

static void BuildCats(void)
{
    sCatBuilt = true;
    for (int i = 0; i < GATHER_COUNT; i++) {
        u8 k = gGather[i].skill;
        SetCatOf(gGather[i].item, k == LIFE_MINING ? LCAT_ORE : k == LIFE_LOGGING ? LCAT_WOOD :
                                k == LIFE_FISHING ? LCAT_FISH : LCAT_HERB, true);    // a herb you can eat too
    }
    for (int i = 0; i < CROP_COUNT; i++) {
        SetCatOf(gCrops[i].crop, LCAT_FARM, true);  // a
                                                    // crop you can eat (carrot, strawberry) lives with the crops too
        SetCat(gCrops[i].seed, LCAT_FARM);
    }
    for (int i = 0; i < TRAP_COUNT; i++) {
        for (int k = 0; k < gTraps[i].lootCount; k++)
            SetCat(gTrapItems[gTraps[i].lootFirst + k].item, LCAT_TRAP);
        SetCat(gTraps[i].trophy, LCAT_TRAP);
        for (int k = 0; k < gTraps[i].baitCount; k++)
            SetCat(gTrapItems[gTraps[i].baitFirst + k].item, LCAT_TRAP);
    }
    for (int i = 0; i < RECIPE_COUNT; i++) {
        SetCat(gRecipes[i].out, LCAT_MADE);
        SetCat(gRecipes[i].fail, LCAT_MADE);
    }
    for (int i = 0; i < RECIPE_COUNT; i++)
        for (int k = 0; k < gRecipes[i].inCount; k++)
            SetCat(gRecipeIn[gRecipes[i].inFirst + k].item, LCAT_DROP);
}

u8 Inv_LifeCat(u16 item)
{
    if (item >= ITEM_COUNT)
        return LCAT_NONE;
    if (!sCatBuilt)
        BuildCats();
    return (sCat[item >> 1] >> ((item & 1) * 4)) & 15;
}

int Inv_LifeCmp(u16 a, u16 b)
{
    int d = (int)Inv_LifeCat(a) - Inv_LifeCat(b);
    return d ? d : (int)a - (int)b;
}

void Inv_SortLife(void)
{
    ItemStack *s = gInv.slot[INV_LIFE];
    int n = 0;
    for (int i = 0; i < INV_LIFE_CAP; i++)                        // the filled slots first, in order
        if (s[i].item != ITEM_EMPTY && s[i].count) {
            ItemStack t = s[i];
            s[i] = (ItemStack){ ITEM_EMPTY, 0 };
            int at = n++;
            while (at > 0 && Inv_LifeCmp(s[at - 1].item, t.item) > 0) {
                s[at] = s[at - 1];
                at--;
            }
            s[at] = t;
        }
    int w = 0;                                                    // stacks of a kind are neighbours now: merge them
    for (int i = 1; i < n; i++) {
        if (s[w].item == s[i].item && s[w].count < INV_LIFE_STACK) {
            u16 room = (u16)(INV_LIFE_STACK - s[w].count), take = s[i].count < room ? s[i].count : room;
            s[w].count += take;
            s[i].count -= take;
        }
        if (s[i].count) {
            w++;
            if (w != i)
                s[w] = s[i];
        }
        if (w != i)
            s[i] = (ItemStack){ ITEM_EMPTY, 0 };
    }
    gInvStamp++;
}

// ------------------------------------------------------------------ sorting

static int UseRank(const ItemData *d)
{
    bool hp = d->use->useHp || d->use->useHpPct, mp = d->use->useMp || d->use->useMpPct;
    return d->use->scroll ? 8 : d->use->useRecipe != 0xFFFF ? 9 : d->use->useBag ? 10 : d->use->useOpen ? 11 : d->use->useWarp ? 6 : d->use->useNet ? 7 :
           d->use->useAmmo ? 5 : d->use->buffSec ? 4 : hp && mp ? 2 : hp ? 0 : mp ? 1 : d->use->useCures ? 3 : 12;
}

int Inv_SortCmp(u16 a, u16 b)
{
    u8 tab = Inv_TabOf(a);
    int d = Inv_TabPos(tab) - Inv_TabPos(Inv_TabOf(b));
    if (d || a == b)
        return d;
    const ItemData *x = &gItems[a], *y = &gItems[b];
    switch (tab) {
    case INV_LIFE:
        return Inv_LifeCmp(a, b);
    case ITYPE_USE: {
        int r = UseRank(x);
        d = r - UseRank(y);
        if (!d && r == 8)
            return Scroll_Cmp(a, b);
        if (!d)                                     // what it restores: whole percentages after plain amounts
            d = (x->use->useHpPct + x->use->useMpPct) - (y->use->useHpPct + y->use->useMpPct);
        if (!d)
            d = (x->use->useHp + x->use->useMp) - (y->use->useHp + y->use->useMp);
        break;
    }
    case ITYPE_ETC:
        d = (int)Junk_Needed(b) - (int)Junk_Needed(a);
        if (!d)
            d = (int)y->rarity - (int)x->rarity;
        if (!d)
            d = (int)y->price - (int)x->price;
        break;
    default:                                        // Equip, Cash
        d = (Life_ToolSkill(a) >= 0) - (Life_ToolSkill(b) >= 0);   // life skill tools after the gear
        if (!d && Life_ToolSkill(a) >= 0)
            d = Life_ToolSkill(a) - Life_ToolSkill(b);
        if (!d)
            d = (int)x->slot - (int)y->slot;
        if (!d)
            d = (int)y->reqLevel - (int)x->reqLevel;
        if (!d)
            d = (int)y->rarity - (int)x->rarity;
        break;
    }
    return d ? d : (int)a - (int)b;
}

void Inv_Sort(u8 tab)
{
    if (tab == INV_LIFE) {
        Inv_SortLife();
        return;
    }
    if (tab >= ITYPE_COUNT)
        return;
    ItemStack *s = gInv.slot[tab];
    int cap = gInv.capacity[tab];
    if (tab != ITYPE_EQUIP)                         // split stacks merged
        for (int i = 0; i < cap; i++) {
            if (s[i].item == ITEM_EMPTY)
                continue;
            u16 max = Inv_MaxStack(s[i].item);
            for (int j = i + 1; j < cap && s[i].count < max; j++) {
                if (s[j].item != s[i].item)
                    continue;
                u16 room = (u16)(max - s[i].count), take = s[j].count < room ? s[j].count : room;
                s[i].count += take;
                s[j].count -= take;
                if (!s[j].count)
                    s[j] = (ItemStack){ ITEM_EMPTY, 0 };
            }
        }
    static ItemEnh e;
    for (int i = 1; i < cap; i++) {                 // stable insertion sort; the free slots end up last
        ItemStack t = s[i];
        if (t.item == ITEM_EMPTY)
            continue;
        if (tab == ITYPE_EQUIP)
            e = gInv.enh[i];
        int j = i;
        while (j > 0 && (s[j - 1].item == ITEM_EMPTY || Inv_SortCmp(s[j - 1].item, t.item) > 0)) {
            s[j] = s[j - 1];
            if (tab == ITYPE_EQUIP)
                gInv.enh[j] = gInv.enh[j - 1];
            j--;
        }
        s[j] = t;
        if (tab == ITYPE_EQUIP) {
            gInv.enh[j] = e;
            if (s[i].item == ITEM_EMPTY)
                memset(&gInv.enh[i], 0, sizeof gInv.enh[i]);
        }
    }
    gInvStamp++;
}

// the whole bag kept aside and put back (demo.c: Brann's class demonstrations use ammo and potions)
static struct {                                 // (only while it's kept)
    u8 tabs[sizeof sTabs], life[sizeof sLife], cap[sizeof gInv.capacity], enh[sizeof gInv.enh];
} *sKept;
bool Inv_Keep(void)                             // false: no room, nothing kept
{
    if (!sKept && !(sKept = Asset_Alloc(sizeof *sKept)))
        return false;
    memcpy(sKept->tabs, sTabs, sizeof sTabs);
    memcpy(sKept->life, sLife, sizeof sLife);
    memcpy(sKept->cap, gInv.capacity, sizeof sKept->cap);
    memcpy(sKept->enh, gInv.enh, sizeof sKept->enh);
    return true;
}
void Inv_PutBack(void)
{
    if (!sKept)
        return;
    memcpy(sTabs, sKept->tabs, sizeof sTabs);
    memcpy(sLife, sKept->life, sizeof sLife);
    memcpy(gInv.capacity, sKept->cap, sizeof sKept->cap);
    memcpy(gInv.enh, sKept->enh, sizeof sKept->enh);
    free(sKept);
    sKept = NULL;
    gInvStamp++;
}

// ------------------------------------------------------------------ the tabs

void Inv_Clear(void)
{
    gInvStamp++;
    for (int t = 0; t < INV_TABS; t++) {
        gInv.capacity[t] = t == INV_LIFE ? INV_LIFE_BASE : INV_BASE;
        for (int i = 0; i < (t == INV_LIFE ? INV_LIFE_CAP : INV_CAP); i++)
            gInv.slot[t][i] = (ItemStack){ ITEM_EMPTY, 0 };
    }
    memset(gInv.enh, 0, sizeof gInv.enh);
    gBagsSewn[0] = gBagsSewn[1] = 0;
    memset(gBagSrc, 0, sizeof gBagSrc);
}

bool Inv_Expand(u8 tab)
{
    if (tab >= INV_TABS || gInv.capacity[tab] + Inv_StepOf(tab) > Inv_CapOf(tab))
        return false;
    gInv.capacity[tab] += Inv_StepOf(tab);
    gInvStamp++;
    return true;
}

void Inv_LifeFit(u8 saved)
{
    int cap = saved >= INV_LIFE_BASE && saved <= INV_LIFE_CAP ? saved : INV_LIFE_BASE;
    for (int i = INV_LIFE_CAP - 1; i >= cap; i--)
        if (gInv.slot[INV_LIFE][i].item != ITEM_EMPTY) {
            cap = INV_LIFE_BASE + (i + 1 - INV_LIFE_BASE + INV_LIFE_STEP - 1) / INV_LIFE_STEP * INV_LIFE_STEP;
            break;
        }
    gInv.capacity[INV_LIFE] = (u8)cap;
    gInvStamp++;
}

bool Inv_ExpandFrom(u8 tab, u8 unique)
{
    if (tab == INV_LIFE)
        return Inv_Expand(tab);
    if (tab >= ITYPE_COUNT)
        return false;
    int k = (gInv.capacity[tab] - INV_BASE) / INV_STEP;
    if (!Inv_Expand(tab))
        return false;
    if (k >= 0 && k < INV_EXPANSIONS)
        gBagSrc[tab][k] = unique;
    return true;
}

u8 Inv_SlotLeather(u8 tab, int slot)
{
    if (tab >= ITYPE_COUNT || slot < INV_BASE || slot >= gInv.capacity[tab])
        return 0;
    return gBagSrc[tab][(slot - INV_BASE) / INV_STEP];
}

int Inv_FirstFree(u8 tab)
{
    for (int i = 0; i < gInv.capacity[tab]; i++)
        if (gInv.slot[tab][i].item == ITEM_EMPTY)
            return i;
    return -1;
}

u8 Inv_Used(u8 tab)
{
    u8 n = 0;
    for (int i = 0; i < gInv.capacity[tab]; i++)
        n += gInv.slot[tab][i].item != ITEM_EMPTY;
    return n;
}

u16 Inv_Add(u16 item, u16 count)
{
    gInvStamp++;
    if (Scroll_Is(item))                                          // a scroll satchel in the bag: the case first
        count = (u16)(count - ScrollSack_Put(item, count));
    if (!count)
        return 0;
    u8 tab = Inv_TabOf(item);
    u16 max = Inv_MaxStack(item);
    for (int i = 0; i < gInv.capacity[tab] && count; i++) {      // top up existing stacks
        ItemStack *s = &gInv.slot[tab][i];
        if (s->item == item && s->count < max) {
            u16 take = (u16)((max - s->count) < count ? (max - s->count) : count);
            s->count += take;
            count -= take;
        }
    }
    while (count) {                                               // then new stacks
        int f = Inv_FirstFree(tab);
        if (f < 0)
            break;
        u16 take = count < max ? count : max;
        gInv.slot[tab][f] = (ItemStack){ item, take };
        if (tab == ITYPE_EQUIP)
            memset(&gInv.enh[f], 0, sizeof gInv.enh[f]);   // fresh item: no upgrades
        count -= take;
    }
    return count;
}

bool Inv_HasRoomFor(u16 item)
{
    if (ScrollSack_Room(item))                                    // a scroll satchel takes it
        return true;
    u8 tab = Inv_TabOf(item);
    if (Inv_FirstFree(tab) >= 0)
        return true;
    for (int i = 0; i < gInv.capacity[tab]; i++)
        if (gInv.slot[tab][i].item == item && gInv.slot[tab][i].count < Inv_MaxStack(item))
            return true;
    return false;
}

u32 Inv_Room(u16 item)
{
    u8 tab = Inv_TabOf(item);
    u32 max = Inv_MaxStack(item), n = ScrollSack_Room(item);     // and what a scroll satchel takes
    for (int i = 0; i < gInv.capacity[tab]; i++) {
        const ItemStack *s = &gInv.slot[tab][i];
        if (s->item == ITEM_EMPTY)
            n += max;
        else if (s->item == item && s->count < max && (tab != ITYPE_EQUIP || Enh_Empty(&gInv.enh[i])))
            n += max - s->count;
    }
    return n;
}

void Inv_RemoveAt(u8 tab, u8 idx, u16 count)
{
    gInvStamp++;
    ItemStack *s = &gInv.slot[tab][idx];
    if (s->item == ITEM_EMPTY)
        return;
    if (count >= s->count) {
        *s = (ItemStack){ ITEM_EMPTY, 0 };
        if (tab == ITYPE_EQUIP)
            memset(&gInv.enh[idx], 0, sizeof gInv.enh[idx]);
    } else
        s->count -= count;
}

void Inv_Move(u8 tab, u8 from, u8 to)
{
    gInvStamp++;
    if (from == to)
        return;
    ItemStack *a = &gInv.slot[tab][from], *b = &gInv.slot[tab][to];
    if (a->item != ITEM_EMPTY && a->item == b->item) {           // merge same item
        u16 max = Inv_MaxStack(a->item);
        u16 room = b->count < max ? (u16)(max - b->count) : 0;
        u16 take = a->count < room ? a->count : room;
        b->count += take;
        a->count -= take;
        if (!a->count)
            *a = (ItemStack){ ITEM_EMPTY, 0 };
        return;
    }
    ItemStack t = *a;
    *a = *b;
    *b = t;
    if (tab == ITYPE_EQUIP) {                                    // upgrades travel with the item
        ItemEnh e = gInv.enh[from];
        gInv.enh[from] = gInv.enh[to];
        gInv.enh[to] = e;
    }
}

int Inv_AddEquip(u16 item, const ItemEnh *enh)
{
    if (Inv_TabOf(item) != ITYPE_EQUIP)
        return Inv_Add(item, 1) ? -1 : 0;
    int f = Inv_FirstFree(ITYPE_EQUIP);
    if (f < 0)
        return -1;
    gInvStamp++;
    gInv.slot[ITYPE_EQUIP][f] = (ItemStack){ item, 1 };
    if (enh)
        gInv.enh[f] = *enh;
    else
        memset(&gInv.enh[f], 0, sizeof gInv.enh[f]);
    return f;
}

u32 Inv_Count(u16 item)
{
    u8 tab = Inv_TabOf(item);
    u32 n = 0;
    for (int i = 0; i < gInv.capacity[tab]; i++)
        if (gInv.slot[tab][i].item == item)
            n += gInv.slot[tab][i].count;
    return n;
}

u32 Inv_CountKin(u16 item)
{
    u32 n = Inv_Count(item);
    if (item < ITEM_COUNT && gItems[item].starFirst != ITEM_NONE)
        for (u16 k = 0; k < 3; k++)
            n += Inv_Count(gItems[item].starFirst + k);
    return n;
}

bool Inv_TakeKin(u16 item, u16 count)
{
    if (Inv_CountKin(item) < count)
        return false;
    for (int k = -1; k < 3 && count; k++) {         // plain, then 1, 2, 3 stars
        u16 it = k < 0 ? item : (u16)(gItems[item].starFirst + k);
        u32 have = Inv_Count(it);
        u16 n = have < count ? (u16)have : count;
        if (n) {
            Inv_Take(it, n);
            count -= n;
        }
    }
    return true;
}

bool Inv_Take(u16 item, u16 count)
{
    gInvStamp++;
    if (Inv_Count(item) < count)
        return false;
    u8 tab = Inv_TabOf(item);
    for (int i = gInv.capacity[tab] - 1; i >= 0 && count; i--) {   // drain the last stacks first
        ItemStack *s = &gInv.slot[tab][i];
        if (s->item != item)
            continue;
        u16 take = s->count < count ? s->count : count;
        Inv_RemoveAt(tab, (u8)i, take);
        count -= take;
    }
    return true;
}
