#include "storage.h"
#include <string.h>

#include "croft.h"
#include "inventory.h"
#include "loadout.h"
#include "level.h"
#include "lootfilter.h"
#include "npc.h"
#include "player.h"
#include "save.h"

Storage gStorage = { .slot = { [0 ... STORAGE_MAX - 1] = { ITEM_EMPTY, 0 } }, .cap = STORAGE_BASE };
u32 gStorageStamp;

static bool sSackOff;   // scrolls taken out of the case or the vault go to the bag, not a scroll satchel

// meso for each expansion (12 -> 18 -> ... -> 48): cheap at first, a real goal at the end
static const u32 kExpandCost[(STORAGE_BANK_MAX - STORAGE_BASE) / STORAGE_STEP] = {
    5000, 15000, 40000, 90000, 180000, 300000,
};

void Storage_Reset(void)
{
    memset(&gStorage, 0, sizeof gStorage);
    for (int i = 0; i < STORAGE_MAX; i++)
        gStorage.slot[i].item = ITEM_EMPTY;
    gStorage.cap = STORAGE_BASE;
    for (int i = 0; i < SCROLL_KINDS; i++)
        gScrollCase[i] = (ItemStack){ ITEM_EMPTY, 0 };
    gStorageStamp++;
}

int Storage_BankCap(void)
{
    int c = gStorage.cap < STORAGE_BASE ? STORAGE_BASE : gStorage.cap;
    return c > STORAGE_BANK_MAX ? STORAGE_BANK_MAX : c;
}

int Storage_Cap(void)
{
    int cb = Croft_StorageBonus(), c = Storage_BankCap() + (cb > gStorage.croftBonus ? cb : gStorage.croftBonus);
    return c > STORAGE_MAX ? STORAGE_MAX : c;
}

int Storage_Used(void)
{
    int n = 0;
    for (int i = 0; i < Storage_Cap(); i++)
        n += gStorage.slot[i].item != ITEM_EMPTY;
    return n;
}

u32 Storage_ExpandCost(void)
{
    int k = (Storage_BankCap() - STORAGE_BASE) / STORAGE_STEP;
    return Storage_BankCap() >= STORAGE_BANK_MAX ? 0 : kExpandCost[k];
}

bool Storage_Expand(void)
{
    u32 cost = Storage_ExpandCost();
    if (!cost || gPlayer.meso < cost)
        return false;
    if (!Save_MoveBegin())
        return false;
    gPlayer.meso -= cost;
    gStorage.cap = (u8)(Storage_BankCap() + STORAGE_STEP);
    gStorageStamp++;
    return Save_MoveEnd(true, true);
}

static int FirstFree(void)
{
    for (int i = 0; i < Storage_Cap(); i++)
        if (gStorage.slot[i].item == ITEM_EMPTY)
            return i;
    return -1;
}

static u16 Deposit(u8 tab, u8 idx, u16 n)
{
    if (tab >= INV_TABS || idx >= gInv.capacity[tab])
        return 0;
    ItemStack s = gInv.slot[tab][idx];
    if (s.item == ITEM_EMPTY || !s.count || !n)
        return 0;
    if (s.count > n)
        s.count = n;
    if (tab == ITYPE_EQUIP) {                           // gear: one piece, its upgrades along
        int f = FirstFree();
        if (f < 0)
            return 0;
        gStorage.slot[f] = s;
        gStorage.enh[f] = gInv.enh[idx];
        Inv_RemoveAt(tab, idx, s.count);
        gStorageStamp++;
        return s.count;
    }
    u16 moved = (u16)(s.count - Storage_Put(s.item, s.count, NULL));
    if (moved)
        Inv_RemoveAt(tab, idx, moved);
    return moved;
}

u16 Storage_Deposit(u8 tab, u8 idx, u16 n)
{
    if (!Save_MoveBegin())
        return 0;
    u16 moved = Deposit(tab, idx, n);
    return Save_MoveEnd(moved, true) ? moved : 0;
}

bool Storage_Has(u16 item)
{
    for (int i = 0; i < Storage_Cap(); i++)
        if (gStorage.slot[i].item == item)
            return true;
    return false;
}

u32 Storage_Count(u16 item)
{
    u32 n = 0;
    for (int i = 0; i < Storage_Cap(); i++)
        n += gStorage.slot[i].item == item ? gStorage.slot[i].count : 0;
    return n;
}

bool Storage_Here(void)
{
    if (!gLevel.info || (Croft_IsHome() && !Croft_Owned()))
        return false;
    for (int i = 0; i < Npc_Count(); i++) {
        const NpcPlace *p = Npc_ShownPlace(i);
        if (p && gNpcs[p->npc].opens == NPC_OPENS_STORAGE)
            return true;
    }
    return false;
}

u32 Storage_CountKin(u16 item)
{
    u32 n = Storage_Count(item);
    if (item < ITEM_COUNT && gItems[item].starFirst != ITEM_NONE)
        for (u16 k = 0; k < 3; k++)
            n += Storage_Count((u16)(gItems[item].starFirst + k));
    return n;
}

bool Storage_TakeKin(u16 item, u16 count)
{
    if (!count || Storage_CountKin(item) < count)
        return false;
    for (int k = -1; k < 3 && count; k++) {         // plain, then 1, 2, 3 stars (as Inv_TakeKin)
        u16 it = k < 0 ? item : (u16)(gItems[item].starFirst + k);
        for (int i = 0; i < Storage_Cap() && count; i++) {
            ItemStack *s = &gStorage.slot[i];
            if (s->item != it || !s->count)
                continue;
            u16 n = s->count < count ? s->count : count;
            s->count -= n;
            count -= n;
            if (!s->count) {
                *s = (ItemStack){ ITEM_EMPTY, 0 };
                memset(&gStorage.enh[i], 0, sizeof gStorage.enh[i]);
            }
        }
    }
    gStorageStamp++;
    Save_VaultChanged(false);
    return true;
}

static int DepositTab(u8 tab, bool same)
{
    int stacks = 0;
    for (int i = 0; i < gInv.capacity[tab]; i++) {
        u16 it = gInv.slot[tab][i].item;
        if (it == ITEM_EMPTY || SellMark_Is(it) || (same && (tab == ITYPE_EQUIP || !Storage_Has(it))) ||
            Enh_Fav(Inv_Enh(tab, (u8)i)) ||         // a favourite stays in the bag
            Loadout_Holds(it, Inv_Enh(tab, (u8)i)) >= 0)   //  and what a loadout needs
            continue;
        stacks += Deposit(tab, (u8)i, gInv.slot[tab][i].count) != 0;
    }
    return stacks;
}

int Storage_DepositAll(u8 tab, bool same)           // INV_TABS: every tab
{
    if (!Save_MoveBegin())
        return 0;
    int stacks = 0;
    for (int p = 0; p < INV_TABS; p++)
        if (tab == INV_TABS || tab == Inv_TabAt(p))
            stacks += DepositTab(Inv_TabAt(p), same);
    return Save_MoveEnd(stacks, true) ? stacks : 0;     // one write for the lot
}

void Storage_Move(u8 from, u8 to)
{
    if (from == to || from >= Storage_Cap() || to >= Storage_Cap() || gStorage.slot[from].item == ITEM_EMPTY)
        return;
    ItemStack *a = &gStorage.slot[from], *b = &gStorage.slot[to];
    if (a->item == b->item && Inv_TabOf(a->item) != ITYPE_EQUIP) {   // the same thing: one stack
        u16 max = Inv_MaxStack(a->item), room = b->count < max ? (u16)(max - b->count) : 0;
        u16 take = a->count < room ? a->count : room;
        b->count += take;
        a->count -= take;
        if (!a->count)
            *a = (ItemStack){ ITEM_EMPTY, 0 };
    } else {
        ItemStack t = *a;
        ItemEnh e = gStorage.enh[from];
        *a = *b;
        gStorage.enh[from] = gStorage.enh[to];
        *b = t;
        gStorage.enh[to] = e;
    }
    gStorageStamp++;
    Save_VaultChanged(true);
}

u16 Storage_DepositAt(u8 tab, u8 idx, u8 to)
{
    if (tab >= INV_TABS || idx >= gInv.capacity[tab] || to >= Storage_Cap())
        return 0;
    ItemStack s = gInv.slot[tab][idx];
    if (s.item == ITEM_EMPTY || gStorage.slot[to].item != ITEM_EMPTY)
        return Storage_Deposit(tab, idx, s.count);  // (tops up its stacks first, else the first free slot)
    if (!Save_MoveBegin())
        return 0;
    gStorage.slot[to] = s;
    if (tab == ITYPE_EQUIP)
        gStorage.enh[to] = gInv.enh[idx];
    else
        memset(&gStorage.enh[to], 0, sizeof gStorage.enh[to]);
    Inv_RemoveAt(tab, idx, s.count);
    gStorageStamp++;
    return Save_MoveEnd(true, true) ? s.count : 0;
}

void Storage_Sort(void)
{
    static ItemEnh e;
    for (int i = 0; i < STORAGE_MAX; i++) {         // split stacks merged
        ItemStack *d = &gStorage.slot[i];
        if (d->item == ITEM_EMPTY || Inv_TabOf(d->item) == ITYPE_EQUIP)
            continue;
        u16 max = Inv_MaxStack(d->item);
        for (int j = i + 1; j < STORAGE_MAX && d->count < max; j++) {
            ItemStack *s = &gStorage.slot[j];
            if (s->item != d->item)
                continue;
            u16 room = (u16)(max - d->count), take = s->count < room ? s->count : room;
            d->count += take;
            s->count -= take;
            if (!s->count)
                *s = (ItemStack){ ITEM_EMPTY, 0 };
        }
    }
    for (int i = 1; i < STORAGE_MAX; i++) {         // insertion sort, the gear's upgrades along; empty slots last
        ItemStack t = gStorage.slot[i];
        if (t.item == ITEM_EMPTY)
            continue;
        e = gStorage.enh[i];
        int j = i;
        while (j > 0 && (gStorage.slot[j - 1].item == ITEM_EMPTY || Inv_SortCmp(gStorage.slot[j - 1].item, t.item) > 0)) {
            gStorage.slot[j] = gStorage.slot[j - 1];
            gStorage.enh[j] = gStorage.enh[j - 1];
            j--;
        }
        gStorage.slot[j] = t;
        gStorage.enh[j] = e;
        if (j != i && gStorage.slot[i].item == ITEM_EMPTY)
            memset(&gStorage.enh[i], 0, sizeof gStorage.enh[i]);
    }
    gStorageStamp++;
    Save_VaultChanged(true);
}

u16 Storage_Withdraw(u8 idx, u16 n)
{
    if (idx >= Storage_Cap())
        return 0;
    ItemStack *s = &gStorage.slot[idx];
    if (s->item == ITEM_EMPTY || !s->count || !n)
        return 0;
    if (n > s->count)
        n = s->count;
    if (!Save_MoveBegin())
        return 0;
    u16 moved;
    if (Inv_TabOf(s->item) == ITYPE_EQUIP) {
        moved = Inv_AddEquip(s->item, &gStorage.enh[idx]) >= 0;
    } else {
        sSackOff = true;                                // (out of the vault: into the bag, not the case)
        moved = (u16)(n - Inv_Add(s->item, n));         // Inv_Add returns what didn't fit
        sSackOff = false;
    }
    if (!moved) {
        Save_MoveEnd(false, false);
        return 0;
    }
    s->count -= moved;
    if (!s->count) {
        *s = (ItemStack){ ITEM_EMPTY, 0 };
        memset(&gStorage.enh[idx], 0, sizeof gStorage.enh[idx]);
    }
    gStorageStamp++;
    return Save_MoveEnd(true, false) ? moved : 0;
}

u16 Storage_Put(u16 item, u16 count, const ItemEnh *enh)
{
    if (item >= ITEM_COUNT || !count)
        return 0;
    bool gear = gItems[item].type == ITYPE_EQUIP;
    u16 max = gear ? 1 : Inv_MaxStack(item), left = count;
    for (int i = 0; i < Storage_Cap() && left && !gear; i++) {
        ItemStack *d = &gStorage.slot[i];
        if (d->item == item && d->count < max) {
            u16 take = (u16)(max - d->count < left ? max - d->count : left);
            d->count += take;
            left -= take;
        }
    }
    while (left) {
        int f = FirstFree();
        if (f < 0)
            break;
        u16 take = left < max ? left : max;
        gStorage.slot[f] = (ItemStack){ item, take };
        if (gear && enh)
            gStorage.enh[f] = *enh;
        else
            memset(&gStorage.enh[f], 0, sizeof gStorage.enh[f]);
        left -= take;
    }
    if (left != count)
        gStorageStamp++;
    return left;
}

// ------------------------------------------------------------------ the scroll case

ItemStack gScrollCase[SCROLL_KINDS] = { [0 ... SCROLL_KINDS - 1] = { ITEM_EMPTY, 0 } };

int Scroll_Cmp(u16 a, u16 b)
{
    const ScrollDef *x = gItems[a].use->scroll, *y = gItems[b].use->scroll;
    if (x && y) {
        int d = (int)x->slot - y->slot;
        if (!d)
            d = (int)x->weaponType - y->weaponType;
        if (!d && x->modCount && y->modCount)
            d = (int)x->mods[0].stat - y->mods[0].stat;
        if (!d)
            d = (int)y->success - x->success;
        if (d)
            return d;
    }
    return (int)a - b;
}

// the case's rows and the satchels' rows share these: sorted (Scroll_Cmp), no gaps
static int RowsKinds(const ItemStack *rows, int max)
{
    int n = 0;
    while (n < max && rows[n].item != ITEM_EMPTY)
        n++;
    return n;
}

static int RowsFind(const ItemStack *rows, int max, u16 item)
{
    for (int i = 0; i < max && rows[i].item != ITEM_EMPTY; i++)
        if (rows[i].item == item)
            return i;
    return -1;
}

static u16 RowsPut(ItemStack *rows, int max, u16 item, u16 n)       // how many went in (a kind holds up to 9,999)
{
    if (!Scroll_Is(item) || !n)
        return 0;
    int i = RowsFind(rows, max, item);
    if (i < 0) {
        int k = RowsKinds(rows, max);
        if (k >= max)
            return 0;
        for (i = k; i > 0 && Scroll_Cmp(rows[i - 1].item, item) > 0; i--)
            rows[i] = rows[i - 1];
        rows[i] = (ItemStack){ item, 0 };
    }
    u16 room = (u16)(9999 - rows[i].count);
    if (n > room)
        n = room;
    rows[i].count += n;
    gStorageStamp++;
    return n;
}

static void RowsDrop(ItemStack *rows, int max, int i, u16 n)        // row i loses n (an empty row closes up)
{
    rows[i].count -= n;
    if (!rows[i].count) {
        int k = RowsKinds(rows, max);
        memmove(&rows[i], &rows[i + 1], sizeof rows[0] * (size_t)(k - i - 1));
        rows[k - 1] = (ItemStack){ ITEM_EMPTY, 0 };
    }
    gStorageStamp++;
}

int ScrollCase_Kinds(void) { return RowsKinds(gScrollCase, SCROLL_KINDS); }
static int CaseRow(u16 item) { return RowsFind(gScrollCase, SCROLL_KINDS, item); }

u32 ScrollCase_Count(u16 item)
{
    int i = CaseRow(item);
    return i < 0 ? 0 : gScrollCase[i].count;
}

static u16 CasePut(u16 item, u16 n) { return RowsPut(gScrollCase, SCROLL_KINDS, item, n); }

bool ScrollCase_Put(u16 item, u16 n) { return CasePut(item, n) == n; }

// ---- the scroll satchels (tools/scroll_satchel_2026_12_17.py): one in the bag catches the scrolls the hero
// gains (Inv_Add), up to its amount. into their own rows, gScrollSack, not the case.

ItemStack gScrollSack[SCROLL_SACK_KINDS] = { [0 ... SCROLL_SACK_KINDS - 1] = { ITEM_EMPTY, 0 } };

void ScrollSack_Reset(void)
{
    for (int i = 0; i < SCROLL_SACK_KINDS; i++)
        gScrollSack[i] = (ItemStack){ ITEM_EMPTY, 0 };
    gStorageStamp++;
}

void ScrollSack_Load(u16 item, u16 n) { RowsPut(gScrollSack, SCROLL_SACK_KINDS, item, n); }

u32 ScrollSack_Cap(void)
{
    // every satchel in the bag adds its own amount
    return Inv_Count(ITEM_SCROLLMASTERS_SATCHEL) * SCROLL_SACK_MASTER + Inv_Count(ITEM_GILDED_SCROLL_SATCHEL) * SCROLL_SACK_GILDED +
           Inv_Count(ITEM_SCROLL_SATCHEL) * SCROLL_SACK_PLAIN;
}

u32 ScrollCase_Total(void)
{
    u32 n = 0;
    for (int i = 0; i < SCROLL_KINDS && gScrollCase[i].item != ITEM_EMPTY; i++)
        n += gScrollCase[i].count;
    return n;
}

u32 ScrollSack_Total(void)
{
    u32 n = 0;
    for (int i = 0; i < SCROLL_SACK_KINDS && gScrollSack[i].item != ITEM_EMPTY; i++)
        n += gScrollSack[i].count;
    return n;
}

int ScrollSack_Kinds(void) { return RowsKinds(gScrollSack, SCROLL_SACK_KINDS); }

u32 ScrollSack_Count(u16 item)
{
    int i = RowsFind(gScrollSack, SCROLL_SACK_KINDS, item);
    return i < 0 ? 0 : gScrollSack[i].count;
}

u32 ScrollSack_Room(u16 item)
{
    if (sSackOff || !Scroll_Is(item))
        return 0;
    u32 cap = ScrollSack_Cap(), have = cap ? ScrollSack_Total() : 0;
    if (have >= cap)
        return 0;
    int i = RowsFind(gScrollSack, SCROLL_SACK_KINDS, item);
    if (i < 0 && ScrollSack_Kinds() >= SCROLL_SACK_KINDS)
        return 0;
    u32 row = 9999u - (i < 0 ? 0u : gScrollSack[i].count);
    return cap - have < row ? cap - have : row;
}

u16 ScrollSack_Put(u16 item, u16 n)
{
    u32 room = ScrollSack_Room(item);
    return room ? RowsPut(gScrollSack, SCROLL_SACK_KINDS, item, (u16)(n < room ? n : room)) : 0;
}

u16 ScrollSack_Store(u16 item, u16 n)
{
    u32 bag = Scroll_Is(item) ? Inv_Count(item) : 0;
    if (n > bag)
        n = (u16)bag;
    n = ScrollSack_Put(item, n);
    if (n)
        Inv_Take(item, n);
    return n;
}

u32 ScrollSack_StoreAll(void)
{
    u32 all = 0;
    for (int i = 0; i < gInv.capacity[ITYPE_USE]; i++) {
        ItemStack s = gInv.slot[ITYPE_USE][i];
        if (s.item != ITEM_EMPTY && Scroll_Is(s.item))
            all += ScrollSack_Store(s.item, 9999);
    }
    return all;
}

u16 ScrollSack_Take(u16 item, u16 n)
{
    int i = RowsFind(gScrollSack, SCROLL_SACK_KINDS, item);
    if (i < 0)
        return 0;
    if (n > gScrollSack[i].count)
        n = gScrollSack[i].count;
    sSackOff = true;                                // (out of the satchel: into the bag, not back in)
    n = (u16)(n - Inv_Add(item, n));
    sSackOff = false;
    if (n)
        RowsDrop(gScrollSack, SCROLL_SACK_KINDS, i, n);
    return n;
}

static u16 SackToCase(u16 item, u16 n)              // up to n of one kind, satchels -> case
{
    int i = RowsFind(gScrollSack, SCROLL_SACK_KINDS, item);
    if (i < 0 || !n)
        return 0;
    if (n > gScrollSack[i].count)
        n = gScrollSack[i].count;
    n = CasePut(item, n);
    if (n)
        RowsDrop(gScrollSack, SCROLL_SACK_KINDS, i, n);
    return n;
}

u32 ScrollSack_ToCase(void)
{
    if (!Save_MoveBegin())
        return 0;
    u32 all = 0;
    for (int i = ScrollSack_Kinds() - 1; i >= 0; i--)   // (from the end: a row that empties closes up behind us)
        all += SackToCase(gScrollSack[i].item, gScrollSack[i].count);
    return Save_MoveEnd(all, true) ? all : 0;
}

static u16 StoreScroll(u16 item, u16 n)
{
    u32 bag = Scroll_Is(item) ? Inv_Count(item) : 0, have = bag;
    if (Scroll_Is(item))
        have += Storage_Count(item);
    u16 want = n;
    if (n > have)
        n = (u16)have;
    n = CasePut(item, n);
    u16 left = n < bag ? n : (u16)bag;              // the bag's first
    if (left)
        Inv_Take(item, left);
    left = (u16)(n - left);
    for (int i = 0; i < Storage_Cap() && left; i++) {   // then the vault's
        ItemStack *s = &gStorage.slot[i];
        if (s->item != item)
            continue;
        u16 take = s->count < left ? s->count : left;
        s->count -= take;
        left -= take;
        if (!s->count)
            *s = (ItemStack){ ITEM_EMPTY, 0 };
    }
    if (n < want)                                   // then the satchels'
        n = (u16)(n + SackToCase(item, (u16)(want - n)));
    return n;
}

u16 ScrollCase_Store(u16 item, u16 n)
{
    if (!Save_MoveBegin())
        return 0;
    n = StoreScroll(item, n);
    return Save_MoveEnd(n, true) ? n : 0;
}

u32 ScrollCase_StoreAll(void)
{
    if (!Save_MoveBegin())
        return 0;
    u32 all = 0;
    for (int i = 0; i < gInv.capacity[ITYPE_USE]; i++) {
        ItemStack s = gInv.slot[ITYPE_USE][i];
        if (s.item != ITEM_EMPTY && Scroll_Is(s.item))
            all += StoreScroll(s.item, 9999);           // (every stack of it)
    }
    for (int i = 0; i < Storage_Cap(); i++)
        if (gStorage.slot[i].item != ITEM_EMPTY && Scroll_Is(gStorage.slot[i].item))
            all += StoreScroll(gStorage.slot[i].item, 9999);
    for (int i = ScrollSack_Kinds() - 1; i >= 0; i--)   // and the satchels'
        all += SackToCase(gScrollSack[i].item, gScrollSack[i].count);
    return Save_MoveEnd(all, true) ? all : 0;
}

u16 ScrollCase_Take(u16 item, u16 n)
{
    int i = CaseRow(item);
    if (i < 0)
        return 0;
    if (n > gScrollCase[i].count)
        n = gScrollCase[i].count;
    if (!Save_MoveBegin())
        return 0;
    sSackOff = true;                                // (out of the case: into the bag, not back in)
    n = (u16)(n - Inv_Add(item, n));
    sSackOff = false;
    if (n)
        RowsDrop(gScrollCase, SCROLL_KINDS, i, n);
    return Save_MoveEnd(n, false) ? n : 0;
}
