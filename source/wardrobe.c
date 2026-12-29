// The Wardrobe: see wardrobe.h.
#include "wardrobe.h"
#include <stdlib.h>
#include <string.h>

#include "croft.h"
#include "drops.h"
#include "inventory.h"
#include "level.h"
#include "loadout.h"
#include "lootfilter.h"
#include "player.h"
#include "save.h"
#include "storage.h"
#include "gen/assets.h"
#include "gen/tables.h"
#include "gen/wardrobe_gen.h"

_Static_assert(sizeof(WardrobeRow) == 42 && sizeof(WardrobeLite) == 12 && sizeof(WardrobeSave) == 3072, "WardrobeSave layout changed (vault v3)");

static u8 sKept[WARDROBE_BYTES];        // bit per collect_ids number
// The upgrades of the kept copies that have any, as they are saved (vault v10).
// (with 64 of them kept: most drops carry bonus lines) a copy with bonus lines only takes 12 bytes, a scrolled one
// 42; both lists grow as they fill (malloc).
typedef struct { void *row; u16 n, cap, size; } RowList;         // rows start with their u16 id (+ 1)
static RowList sLite = { .size = sizeof(WardrobeLite) }, sFull = { .size = sizeof(WardrobeRow) };
static u32 sCounts[(ITEM_COUNT + 31) / 32];     // Wardrobe_Counted, by item
static bool sCountsBuilt;
static u16 sTotal, sN;                  // counted pieces; those kept

// ------------------------------------------------------------------ what is kept

static bool Bit(int id) { return id >= 0 && (sKept[id >> 3] >> (id & 7)) & 1; }

static bool IsKept(int id) { return id < COLLECT_IDS && Bit(id); }
void Wardrobe_Each(void (*got)(u16 item)) { Collect_Each(IsKept, got); }
bool Wardrobe_Has(u16 item) { return Wardrobe_Storable(item) && Bit(Collect_Id(item)); }

static void *RowOf(const RowList *l, int id)
{
    for (int i = 0; i < l->n; i++) {
        u8 *r = (u8 *)l->row + i * l->size;
        if (*(u16 *)r == id + 1)
            return r;
    }
    return NULL;
}

static void *NewRow(RowList *l)                          // NULL: no memory
{
    if (l->n == l->cap) {
        if (l->cap >= COLLECT_IDS)
            return NULL;
        int cap = l->cap + (l == &sLite ? 64 : 16);
        void *p = realloc(l->row, cap * l->size);
        if (!p)
            return NULL;
        l->row = p;
        l->cap = (u16)cap;
    }
    void *r = (u8 *)l->row + l->n++ * l->size;
    memset(r, 0, l->size);
    return r;
}

static void DropFrom(RowList *l, int id)
{
    u8 *r = RowOf(l, id), *end = (u8 *)l->row + --l->n * l->size;
    if (r != end)
        memcpy(r, end, l->size);
}

static void DropUp(int id)
{
    if (RowOf(&sLite, id))
        DropFrom(&sLite, id);
    else if (RowOf(&sFull, id))
        DropFrom(&sFull, id);
}

static bool GetUp(int id, ItemEnh *e)                    // false: kept plain
{
    static const ItemEnhSave kNone;
    const WardrobeLite *a = RowOf(&sLite, id);
    const WardrobeRow *b = a ? NULL : RowOf(&sFull, id);
    memset(e, 0, sizeof *e);
    if (!a && !b)
        return false;
    Enh_FromSave(e, a ? &kNone : &b->enh, a ? &a->craft : &b->craft, a ? a->tier : b->tier);
    e->rf = a ? a->rf : b->rf;
    return true;
}

static bool PutUp(int id, const ItemEnh *enh)            // a kept copy's upgrades
{
    if (Enh_Empty(enh))
        return true;
    bool lite = !enh->used && !enh->ok && !enh->up && !enh->pw;
    for (int k = 0; k < ENH_STATS; k++)
        lite = lite && !enh->v[k];
    ItemEnhSave es;
    if (lite) {
        WardrobeLite *a = NewRow(&sLite);
        if (!a)
            return false;
        *a = (WardrobeLite){ .id = (u16)(id + 1), .tier = enh->tier, .rf = enh->rf };
        Enh_ToSave(enh, &es, &a->craft);
        return true;
    }
    WardrobeRow *b = NewRow(&sFull);
    if (!b)
        return false;
    b->id = (u16)(id + 1);
    b->tier = enh->tier;
    b->rf = enh->rf;
    Enh_ToSave(enh, &b->enh, &b->craft);
    return true;
}

const ItemEnh *Wardrobe_Enh(u16 item)                    // (good until the next call but one)
{
    static ItemEnh b[2];
    static u8 k;
    k ^= 1;
    int id = Collect_Id(item);
    return Bit(id) && GetUp(id, &b[k]) ? &b[k] : NULL;
}

void Wardrobe_Reset(void)
{
    memset(sKept, 0, sizeof sKept);
    sLite.n = sFull.n = 0;
    sN = 0;
}

void Wardrobe_Capture(WardrobeSave *out, WardrobeMore *more)   // (out->up stays zero since v10: Wardrobe_Rows)
{
    memcpy(out->kept, sKept, sizeof out->kept);
    memcpy(more->kept, sKept + WARDROBE_SAVE_LO, sizeof more->kept);
}

const void *Wardrobe_Rows(bool lite, u16 *n)
{
    const RowList *l = lite ? &sLite : &sFull;
    *n = l->n;
    return l->row;
}

void *Wardrobe_RowsFor(bool lite, u16 n)
{
    RowList *l = lite ? &sLite : &sFull;
    l->n = 0;
    if (n > l->cap) {
        void *p = realloc(l->row, n * l->size);
        if (!p)
            return NULL;
        l->row = p;
        l->cap = n;
    }
    l->n = n;
    return l->row;
}

void Wardrobe_Apply(const WardrobeSave *in, const WardrobeMore *more)
{
    memcpy(sKept, in->kept, sizeof in->kept);
    memcpy(sKept + WARDROBE_SAVE_LO, more->kept, sizeof more->kept);   // (vault v9; older files: zero)
    sLite.n = sFull.n = 0;
    for (int i = 0; i < WARDROBE_UPGRADED; i++)          // a file before v10
        if (in->up[i].id) {
            ItemEnh e;
            Enh_FromSave(&e, &in->up[i].enh, &in->up[i].craft, in->up[i].tier);
            e.rf = in->up[i].rf;
            PutUp(in->up[i].id - 1, &e);
        }
}

bool Wardrobe_Here(void) { return (gLevel.info && gLevel.info->town) || Croft_IsHome(); }

static void Keep(int id, u16 item, bool on)
{
    if (on)
        sKept[id >> 3] |= (u8)(1 << (id & 7));
    else
        sKept[id >> 3] &= (u8)~(1 << (id & 7));
    if (Wardrobe_Counted(item))
        sN = (u16)(sN + (on ? 1 : -1));
}

// ------------------------------------------------------------------ in and out

int Wardrobe_InBag(u16 item) { return Wardrobe_Storable(item) ? (int)Inv_Count(item) : 0; }
bool Wardrobe_InVault(u16 item) { return Wardrobe_Storable(item) && Storage_Has(item); }

// a bag slot's piece is plain (no upgrades): only the Equip tab's pieces have any (the tools' tabs)
static bool BagPlain(u8 tab, int i) { return tab != ITYPE_EQUIP || Enh_Empty(&gInv.enh[i]); }
// a favourite piece (ItemEnh.fav) is the hero's to move: never picked or swept in here
//  nor one a loadout needs
static bool BagFav(u8 tab, int i)
{
    return tab == ITYPE_EQUIP && (gInv.enh[i].fav || Loadout_Holds(gInv.slot[tab][i].item, &gInv.enh[i]) >= 0);
}

// Where one is, a plain one first: *vault, the slot; -1 none. a cash piece is in the Cash tab; a
// tool in its own tab
static int FindOne(u16 item, bool *vault)
{
    u8 tab = Inv_TabOf(item);
    for (int plain = 1; plain >= 0; plain--) {
        for (int i = 0; i < gInv.capacity[tab]; i++)
            if (gInv.slot[tab][i].item == item && BagPlain(tab, i) == plain && !BagFav(tab, i)) {
                *vault = false;
                return i;
            }
        for (int i = 0; i < Storage_Cap(); i++)
            if (gStorage.slot[i].item == item && Enh_Empty(&gStorage.enh[i]) == plain && !gStorage.enh[i].fav) {
                *vault = true;
                return i;
            }
    }
    return -1;
}

static int StoreAt(u16 item, int i, bool vault)
{
    int id = Collect_Id(item);
    u8 tab = Inv_TabOf(item);
    static const ItemEnh kPlain;
    if (!PutUp(id, vault ? &gStorage.enh[i] : tab == ITYPE_EQUIP ? &gInv.enh[i] : &kPlain))
        return WARD_FULL;
    if (vault) {
        gStorage.slot[i] = (ItemStack){ ITEM_EMPTY, 0 };
        memset(&gStorage.enh[i], 0, sizeof gStorage.enh[i]);
        gStorageStamp++;
    } else {
        Collect_Got(item);
        Inv_RemoveAt(tab, (u8)i, 1);
    }
    Keep(id, item, true);
    return WARD_OK;
}

static void Changed(bool in)
{
    Player_RecalcStats();
    Save_VaultChanged(in);
}

int Wardrobe_Store(u16 item)
{
    if (!Wardrobe_Storable(item) || Collect_Id(item) < 0)
        return WARD_BAG;
    if (Wardrobe_Has(item))
        return WARD_HAVE;
    if (!Wardrobe_Here())
        return WARD_AWAY;
    bool vault;
    int i = FindOne(item, &vault), r = i >= 0 ? StoreAt(item, i, vault) : Inv_Count(item) || Storage_Has(item) ? WARD_FAV : WARD_BAG;
    if (r == WARD_OK)
        Changed(true);
    return r;
}

static void DropLooks(void);

int Wardrobe_Take(u16 item)
{
    int id = Collect_Id(item);
    if (!Wardrobe_Has(item))
        return WARD_HAVE;
    if (!Wardrobe_Here())
        return WARD_AWAY;
    ItemEnh e;
    if (Inv_AddEquip(item, GetUp(id, &e) ? &e : NULL) < 0)   // a cash piece goes back to the Cash tab (inventory.c)
        return WARD_BAG;
    DropUp(id);
    Keep(id, item, false);
    DropLooks();
    Changed(false);
    return WARD_OK;
}

// ----
// a better copy in the bag trades places with the kept one. The two are the same item: only their upgrades
// (ItemEnh) change places, the bag's slot keeps the item and takes the kept one's upgrades.

// How good a copy's upgrades are: its stats added up, then its bonus lines, then their tiers
static s32 Worth(u16 item, const ItemEnh *e)
{
    static const ItemEnh kPlain;
    if (!e)
        e = &kPlain;
    u8 st[ENH_MAX_LINES], up[ENH_MAX_LINES];
    s32 v[ENH_MAX_LINES], sum = 0;
    int n = Enh_ItemStats(item, e, st, v, up, ENH_MAX_LINES);
    for (int i = 0; i < n; i++)
        sum += v[i];
    int lines = Enh_Bonuses(e), tiers = 0;
    for (int k = 0; k < lines; k++)
        tiers += Enh_Tier(e, k);
    return sum * 64 + lines * 12 + tiers;
}

int Wardrobe_UpgradeSlot(u16 item)
{
    if (!Wardrobe_Has(item) || Inv_TabOf(item) != ITYPE_EQUIP)   // (only equipment carries upgrades)
        return -1;
    s32 best = Worth(item, Wardrobe_Enh(item));
    int at = -1;
    for (int i = 0; i < gInv.capacity[ITYPE_EQUIP]; i++)
        if (gInv.slot[ITYPE_EQUIP][i].item == item && !BagFav(ITYPE_EQUIP, i)) {   // (a favourite stays as it is)
            s32 w = Worth(item, &gInv.enh[i]);
            if (w > best) {
                best = w;
                at = i;
            }
        }
    return at;
}

int Wardrobe_Upgrade(u16 item)
{
    int i = Wardrobe_UpgradeSlot(item);
    if (i < 0)
        return WARD_HAVE;
    if (!Wardrobe_Here())
        return WARD_AWAY;
    int id = Collect_Id(item);
    ItemEnh kept;
    GetUp(id, &kept);
    DropUp(id);
    if (!PutUp(id, &gInv.enh[i])) {
        PutUp(id, &kept);                           // (its own row is free again)
        return WARD_FULL;
    }
    gInv.enh[i] = kept;
    Changed(true);
    Save_RequestSoon();                             // (the bag changed too: the hero's save)
    return WARD_OK;
}

static bool Beats(u16 item) { return gItems[item].type == ITYPE_EQUIP && ((Player_ItemClassMask(item) >> gPlayer.classId) & 1) && LootFilter_Better(item); }

// From the vault: a piece this hero could wear that beats what they wear isn't swept in, nor an upgraded one
static bool Wanted(u16 item, const ItemEnh *enh)
{
    if (!Wardrobe_Storable(item) || Collect_Id(item) < 0 || Wardrobe_Has(item) || !Enh_Empty(enh) || Enh_Fav(enh))
        return false;
    return !Beats(item);
}

int Wardrobe_All(bool store, int *better)
{
    int n = 0, fine = 0;
    if (better)
        *better = 0;
    if (store && !Wardrobe_Here())
        return 0;
    bool in = false;
    static const u8 kTabs[4] = { ITYPE_EQUIP, ITYPE_CASH, ITYPE_USE, INV_LIFE };   // the cash pieces too;
    for (int t = 0; t < 4; t++) {                                                     // the tools
        u8 tab = kTabs[t];
        for (int plain = 1; plain >= 0; plain--)        // the bag: a plain copy before an upgraded one
            for (int i = 0; i < gInv.capacity[tab]; i++) {
                u16 it = gInv.slot[tab][i].item;
                if (it == ITEM_EMPTY || BagPlain(tab, i) != plain || BagFav(tab, i) || !Wardrobe_Storable(it) ||
                    Collect_Id(it) < 0 || Wardrobe_Has(it))
                    continue;
                bool dup = false;                       // (counting: a second copy isn't a second piece)
                for (int k = 0; !store && k < gInv.capacity[tab] && !dup; k++)
                    dup = k != i && gInv.slot[tab][k].item == it && !BagFav(tab, k) &&
                          (BagPlain(tab, k) == plain ? k < i : !plain);
                if (dup || (store && StoreAt(it, i, false) != WARD_OK))
                    continue;
                n++;
                fine += !plain || Beats(it);
                in = true;
            }
    }
    for (int i = 0; i < Storage_Cap(); i++) {
        u16 it = gStorage.slot[i].item;
        if (it == ITEM_EMPTY || !Wanted(it, &gStorage.enh[i]))
            continue;
        bool dup = false;
        for (int k = 0; !store && k < i && !dup; k++)
            dup = gStorage.slot[k].item == it && Enh_Empty(&gStorage.enh[k]) && !gStorage.enh[k].fav;
        for (int k = 0; !store && k < gInv.capacity[ITYPE_EQUIP] && !dup; k++)
            dup = gInv.slot[ITYPE_EQUIP][k].item == it && !BagFav(ITYPE_EQUIP, k);
        if (dup || (store && StoreAt(it, i, true) != WARD_OK))
            continue;
        n++;
        in = true;
    }
    if (store && in)
        Changed(true);                                  // one write for the lot
    if (better)
        *better = fine;
    return n;
}

// ------------------------------------------------------------------ the count

static void Mark(u16 item)
{
    if (Wardrobe_Storable(item))
        sCounts[item >> 5] |= 1u << (item & 31);
}

static void MarkHash(u32 h)
{
    for (int i = 0; h && i < ITEM_COUNT; i++)
        if (gItemHash[i] == h) {
            Mark((u16)i);
            return;
        }
}

// Every set piece something gives: tools/wardrobe_audit.py is the second opinion
static void BuildCounts(void)
{
    sCountsBuilt = true;
    int top = 0;                                        // the highest band the gear rolls reach (drops.c)
    for (int m = 0; m < MOB_SPECIES_COUNT; m++) {
        if (gMobHome[m] != 0xFF && gMobStats[m].level + 1 > top)
            top = gMobStats[m].level + 1;
        for (int k = 0; k < gMobDrops[m].listCount; k++)
            Mark(gMobDropList[gMobDrops[m].listFirst + k]);
    }
    for (int l = 0; l < LEVEL_COUNT; l++) {
        if (gZoneLoot[l].gearHi > top)
            top = gZoneLoot[l].gearHi;
        for (int k = 0; k < gZoneLoot[l].gearCount; k++)
            Mark(gZoneGear[gZoneLoot[l].gearFirst + k]);
        for (int k = 0; k < gZoneLoot[l].extraCount; k++)
            Mark(gZoneExtras[gZoneLoot[l].extraFirst + k].item);
    }
    for (int d = 0; d < DUNGEON_COUNT; d++) {
        if (gDungeons[d].lootLevel != 0xFFFF && gDungeons[d].lootHi > top)
            top = gDungeons[d].lootHi;
        for (int k = 0; k < gDungeons[d].exCount; k++)
            if (gDungeonExclusive[gDungeons[d].exFirst + k].count)
                Mark(gDungeonExclusive[gDungeons[d].exFirst + k].item);
        for (int k = 0; k < gDungeons[d].rareCount; k++)
            Mark(gDungeonRare[gDungeons[d].rareFirst + k]);
    }
    for (int i = 0; i < WORLD_DROP_COUNT; i++)
        Mark(gWorldDrops[i].item);
    for (int q = 0; q < QUEST_COUNT; q++) {
        for (int k = 0; k < gQuests[q].rewCount; k++)
            Mark(gQuestRewards[gQuests[q].rewFirst + k].item);
        for (int k = 0; k < gQuests[q].pickCount; k++)
            Mark(gQuestRewards[gQuests[q].pickFirst + k].item);
    }
    for (int r = 0; r < RECIPE_COUNT; r++)
        Mark(gRecipes[r].out);
    for (int c = 0; c < CLASS_COUNT; c++)
        for (int k = 0; k < gClasses[c].kitCount; k++)
            Mark(gClasses[c].kit[k].item);
    for (int a = 0; a < ACH_COUNT; a++)
        if (gAchs[a].item != ITEM_NONE)
            Mark(gAchs[a].item);
    for (int k = 0; k < SHOP_LINE_COUNT; k++)
        MarkHash(gShopLines[k].item);
    sTotal = 0;
    for (int i = 0; i < ITEM_COUNT; i++) {
        const ItemData *d = &gItems[i];
        bool had = (sCounts[i >> 5] >> (i & 31)) & 1;
        // every piece counts,
        // set or not, and the cash cosmetics with a look; the field's and the bosses' gear rolls fill the rest
        if (d->type == ITYPE_EQUIP && !had)
            had = d->starter == 1 || (Drops_Rolls((u16)i) && d->reqLevel <= top);
        had = had && Wardrobe_Storable((u16)i) && Collect_Id((u16)i) >= 0;
        if (had) {
            sCounts[i >> 5] |= 1u << (i & 31);
            sTotal++;
        } else {
            sCounts[i >> 5] &= ~(1u << (i & 31));
        }
    }
}

bool Wardrobe_Counted(u16 item)
{
    if (!sCountsBuilt) {
        bool up = Collect_Table(true);
        BuildCounts();
        if (up)
            Collect_Table(false);
    }
    return item < ITEM_COUNT && (sCounts[item >> 5] >> (item & 31)) & 1;
}

int Wardrobe_Kept(void) { return sN; }
int Wardrobe_Total(void) { return sTotal; }
int Wardrobe_Pct(void) { return sTotal ? sN * 100 / sTotal : 0; }

void Wardrobe_AddMods(StatBlock *s)
{
    for (int t = 0; t < WARDROBE_TIERS; t++)
        if (sTotal && sN * 100 >= gWardrobeTiers[t].pct * sTotal)
            Stats_Add(s, gWardrobeTiers[t].mods, gWardrobeTiers[t].modCount);
}

// ------------------------------------------------------------------ looks

// The slots a set's counted (else all its) pieces cover, and those it has a kept piece for
static void SetSlots(u8 set, u32 *all, u32 *kept)
{
    *all = *kept = 0;
    for (int i = 0; i < ITEM_COUNT; i++)
        if (gItems[i].set == set && gItems[i].type == ITYPE_EQUIP && Wardrobe_Counted((u16)i)) {
            u32 b = BIT(gItems[i].slot == SLOT_RING2 ? SLOT_RING1 : gItems[i].slot);
            *all |= b;
            if (Wardrobe_Has((u16)i))
                *kept |= b;
        }
}

bool Wardrobe_SetDone(u8 set)
{
    u32 all, kept;
    if (set >= SET_COUNT)
        return false;
    SetSlots(set, &all, &kept);
    return all && all == kept;
}

bool Wardrobe_CanLook(u16 item)
{
    if (!Wardrobe_Has(item) || !gSlotInfo[gItems[item].slot].visual || !gItems[item].layerFile)
        return false;
    return gItems[item].set >= SET_COUNT || Wardrobe_SetDone(gItems[item].set);
}

static u8 LookSlot(u16 item) { return gItems[item].slot == SLOT_RING2 ? SLOT_RING1 : gItems[item].slot; }

bool Wardrobe_Wearing(u16 item) { return Wardrobe_IsLook(item) && gPlayer.cosmetic[LookSlot(item)] == item; }

static int LooksOf(u8 set)
{
    int n = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        n += Wardrobe_IsLook(gPlayer.cosmetic[s]) && gItems[gPlayer.cosmetic[s]].set == set;
    return n;
}

bool Wardrobe_WearingSet(u8 set)
{
    return set < SET_COUNT && gSets[set].slots && LooksOf(set) >= gSets[set].slots;
}

u8 Wardrobe_LookSet(void)
{
    for (int s = 0; s < SLOT_COUNT; s++)
        if (Wardrobe_IsLook(gPlayer.cosmetic[s]) && Wardrobe_WearingSet(gItems[gPlayer.cosmetic[s]].set))
            return gItems[gPlayer.cosmetic[s]].set;
    return 0xFF;
}

static u32 Off(u32 slots)                // looks taken off in those slots: which changed
{
    u32 done = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        if ((slots & BIT(s)) && Wardrobe_IsLook(gPlayer.cosmetic[s])) {
            gPlayer.cosmetic[s] = ITEM_NONE;
            done |= BIT(s);
        }
    return done;
}

static void Show(u32 slots)             // redraw the hero where looks changed, all at once
{
    if (!slots)
        return;
    Player_RefreshLooks(slots);
    Save_RequestSoon();
}

void Wardrobe_LookOff(u8 slot) { Show(Off(BIT(slot))); }
void Wardrobe_LooksOff(void) { Show(Off(0xFFFFFFFF)); }

// Cash cosmetics in the way go back to the bag first: all or nothing
static bool Clear(u32 slots)
{
    int need = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        need += (slots & BIT(s)) && gPlayer.cosmetic[s] != ITEM_NONE && !Wardrobe_IsLook(gPlayer.cosmetic[s]);
    if (gInv.capacity[ITYPE_CASH] - Inv_Used(ITYPE_CASH) < need)
        return false;
    for (int s = 0; s < SLOT_COUNT; s++)
        if ((slots & BIT(s)) && gPlayer.cosmetic[s] != ITEM_NONE) {
            if (!Wardrobe_IsLook(gPlayer.cosmetic[s]))
                Inv_Add(gPlayer.cosmetic[s], 1);
            gPlayer.cosmetic[s] = ITEM_NONE;
        }
    return true;
}

int Wardrobe_WearSet(u8 set)
{
    if (!Wardrobe_SetDone(set))
        return WARD_AWAY;
    u16 best[SLOT_COUNT];
    u32 slots = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        best[s] = ITEM_NONE;
    for (int i = 0; i < ITEM_COUNT; i++)
        if (gItems[i].set == set && Wardrobe_Has((u16)i)) {     // several for a slot: one worn now, else the highest
            u8 s = LookSlot((u16)i);
            if (best[s] == ITEM_NONE || gPlayer.cosmetic[s] == i ||
                (gPlayer.cosmetic[s] != best[s] && gItems[i].reqLevel > gItems[best[s]].reqLevel))
                best[s] = (u16)i;
            slots |= BIT(s);
        }
    if (!Clear(slots))
        return WARD_BAG;
    u32 changed = slots | Off(0xFFFFFFFF);
    for (int s = 0; s < SLOT_COUNT; s++)
        if (best[s] != ITEM_NONE)
            gPlayer.cosmetic[s] = best[s];
    Show(changed);
    return WARD_OK;
}

int Wardrobe_WearPiece(u16 item)
{
    if (!Wardrobe_CanLook(item))
        return WARD_AWAY;
    u8 s = LookSlot(item);
    if (!Clear(BIT(s)))
        return WARD_BAG;
    gPlayer.cosmetic[s] = item;
    Show(BIT(s));
    return WARD_OK;
}

static bool LookOk(u16 item)            // may stay on: kept, and its set still complete
{
    return Wardrobe_Has(item) && (gItems[item].set >= SET_COUNT || Wardrobe_SetDone(gItems[item].set));
}

static void DropLooks(void)             // a piece was taken out: its look, and its set's if that isn't complete now
{
    u32 bad = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        if (Wardrobe_IsLook(gPlayer.cosmetic[s]) && !LookOk(gPlayer.cosmetic[s]))
            bad |= BIT(s);
    Show(Off(bad));
}

void Wardrobe_Ready(void)
{
    bool up = Collect_Table(true);
    Wardrobe_Counted(0);                // (builds the list)
    sN = 0;
    for (int i = 0; i < ITEM_COUNT; i++)
        sN = (u16)(sN + (Wardrobe_Counted((u16)i) && Wardrobe_Has((u16)i)));
    DropLooks();                        // another hero took a piece out since
    if (up)
        Collect_Table(false);
    Player_RecalcStats();
}
