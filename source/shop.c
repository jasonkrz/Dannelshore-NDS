#include "shop.h"
#include "heirloom.h"
#include "companion.h"
#include "world.h"
#include <string.h>
#include <time.h>

#include "armory.h"
#include "catchup.h"
#include "fixed.h"
#include "inventory.h"
#include "level.h"
#include "player.h"
#include "recall.h"
#include "rep.h"
#include "quest.h"
#include "save.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

static s16 sShopLevel[SHOP_COUNT];      // level index of each shop (-1 = zone gone)
static s16 sShopRoom[SHOP_COUNT];       // level index of its keeper's room (-1 = none)
static u16 sItem[SHOP_LINE_COUNT];      // item index of each line
static u16 sStock[SHOP_LINE_COUNT];
static u32 sAt[SHOP_LINE_COUNT];        // restock clock: when the next unit started counting
static u16 sToken[SHOP_COUNT];          // festival shops: the token they take (ITEM_NONE: meso / Grist)
static bool sInit;

static u32 Now(void) { return (u32)time(NULL); }

// a line's shelf holds 55-100% of its
// cap, a different amount every day (a hash of the line's item and the day, so it is the same all day and across a
// reload). Cap 1 (one-of-a-kind) doesn't change.
static u16 LineCap(int l)
{
    u32 cap = gShopLines[l].cap;
    if (cap <= 1)
        return (u16)cap;
    u32 h = gShopLines[l].item ^ ((Now() / 86400u) * 0x9E3779B1u);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    u32 c = (cap * (55u + h % 46u) + 50u) / 100u;
    return (u16)(c < 1 ? 1 : c);
}

// a deep shelf (ammunition: 2,000) refills in about 120 restocks, any other a unit at a time
static u32 StockStep(int l) { return gShopLines[l].cap > 255 ? gShopLines[l].cap / 120u : 1; }

static int FindHash(const u32 *table, int n, u32 h)
{
    for (int i = 0; i < n; i++)
        if (table[i] == h)
            return i;
    return -1;
}

void Shop_Init(void)
{
    u32 now = Now();
    for (int s = 0; s < SHOP_COUNT; s++)
        sShopLevel[s] = (s16)FindHash(gLevelHash, LEVEL_COUNT, gShops[s].map);
    for (int s = 0; s < SHOP_COUNT; s++)
        sShopRoom[s] = gShops[s].room ? (s16)FindHash(gLevelHash, LEVEL_COUNT, gShops[s].room) : -1;
    for (int s = 0; s < SHOP_COUNT; s++) {
        int t = gShops[s].currency ? FindHash(gItemHash, ITEM_COUNT, gShops[s].currency) : -1;
        sToken[s] = t >= 0 ? (u16)t : ITEM_NONE;
    }
    for (int l = 0; l < SHOP_LINE_COUNT; l++) {
        int it = FindHash(gItemHash, ITEM_COUNT, gShopLines[l].item);
        sItem[l] = it >= 0 ? (u16)it : ITEM_EMPTY;
        sStock[l] = LineCap(l);                  // new game / new line: fully stocked
        sAt[l] = now;
    }
    sInit = true;
}

int Shop_ForLevel(int level)
{
    int first = -1;
    for (int s = 0; s < SHOP_COUNT; s++)
        if (sShopLevel[s] == level || sShopRoom[s] == level) {
            if (gShops[s].general)
                return s;
            if (first < 0 && !gShops[s].grist && !gShops[s].currency)  // the Bag's merchant: no Grist / festival shop
                first = s;
        }
    // none on this street: the town's, in another of its districts (Peridot's grocer moved to its Market)
    int town = World_MapLevel(level);
    for (int s = 0; first < 0 && town >= 0 && s < SHOP_COUNT; s++)
        if (gShops[s].general && sShopLevel[s] >= 0 && World_MapLevel(sShopLevel[s]) == town)
            return s;
    return first;
}

int Shop_ForNpc(int npc, int level)
{
    for (int s = 0; s < SHOP_COUNT; s++)
        if ((sShopLevel[s] == level || sShopRoom[s] == level || !gShops[s].map) && gShops[s].npc == npc)
            return s;
    return -1;
}

const char *Shop_Name(int shop) { return shop == SHOP_ARMORER ? "the Armorer" : gShops[shop].name; }
int Shop_ById(u32 id)
{
    for (int s = 0; s < SHOP_COUNT; s++)
        if (gShops[s].id == id)
            return s;
    return -1;
}
u16 Shop_Token(int shop) { return shop >= 0 && shop != SHOP_ARMORER && shop < SHOP_COUNT ? sToken[shop] : ITEM_NONE; }
// Lines a hero is under the level for (items.json shop_level: the bigger potions) aren't on the shelf at all;
// `line` counts the shown ones.
static bool Shown(int l) { return gShopLines[l].lvl <= gPlayer.level; }
static bool ShownIn(int shop, int l)                // + a rotating cart's line of the day
{
    u8 r = gShops[shop].rotate;
    if ((gShopLines[l].rep & SHOP_REP_ACCOUNT) && !Catchup_AccountExalted(Shop_Town(shop)))
        return false;                               // the catch-up journals: the account's Exalted first
    if ((gShopLines[l].rep & SHOP_REP_WEEK) &&
        ((u32)time(NULL) / (86400u * 7) + (u32)(l - gShops[shop].first)) % SHOP_WEEK_SHARE)
        return false;                               // not this week's sheet
    if ((gShopLines[l].rep & SHOP_REP_PIECE) && !Recall_Sells(sItem[l]))
        return false;                               // its boss not beaten, or the piece found already
    return Shown(l) && (!r || ((u32)time(NULL) / 86400u + (u32)(l - gShops[shop].first)) % r == 0);
}
int Shop_Lines(int shop)
{
    if (shop == SHOP_ARMORER)
        return Armory_Lines();
    int n = 0;
    for (int l = gShops[shop].first; l < gShops[shop].first + gShops[shop].count; l++)
        n += ShownIn(shop, l);
    return n;
}
static int Line(int shop, int line)
{
    int l = gShops[shop].first, end = l + gShops[shop].count;
    for (; l < end; l++)
        if (ShownIn(shop, l) && line-- == 0)
            return l;
    return gShops[shop].first;                      // (out of range: callers check Shop_Lines first)
}
u16 Shop_Item(int shop, int line) { return shop == SHOP_ARMORER ? Armory_Item(line) : sItem[Line(shop, line)]; }
u16 Shop_Cap(int shop, int line) { return shop == SHOP_ARMORER ? 1 : LineCap(Line(shop, line)); }

static void Refill(int l)
{
    u32 now = Now(), period = gShopLines[l].restockMin * 60u;
    u16 cap = LineCap(l);
    if (!period) {                               // restock 0: always in stock (one-of-a-kind lines)
        sStock[l] = cap;
        sAt[l] = now;
        return;
    }
    if (sStock[l] >= cap) {
        sStock[l] = cap;                         // (a new day's smaller shelf: the rest went to other buyers)
        sAt[l] = now;                            // full: the clock waits
        return;
    }
    if (now <= sAt[l]) {
        sAt[l] = now;                            // the clock went back: count from now
        return;
    }
    u32 n = (now - sAt[l]) / period;
    if (!n)
        return;
    if (n >= cap || sStock[l] + n * StockStep(l) >= cap) {
        sStock[l] = cap;
        sAt[l] = now;
    } else {
        sStock[l] = (u16)(sStock[l] + n * StockStep(l));
        sAt[l] += n * period;
    }
}

u32 Shop_Step(int shop, int line) { return shop == SHOP_ARMORER ? 1 : StockStep(Line(shop, line)); }

u16 Shop_Stock(int shop, int line)
{
    if (shop == SHOP_ARMORER)
        return Armory_Sold(line) ? 0 : 1;
    int l = Line(shop, line);
    Refill(l);
    return sStock[l];
}

u32 Shop_SecsToNext(int shop, int line)
{
    if (shop == SHOP_ARMORER)
        return Armory_Sold(line) ? Armory_SecsLeft() : 0;   // (a sold piece: until the next rotation)
    int l = Line(shop, line);
    Refill(l);
    if (sStock[l] >= LineCap(l))
        return 0;
    u32 due = sAt[l] + gShopLines[l].restockMin * 60u, now = Now();
    return due > now ? due - now : 0;
}

u32 Shop_Discount(void)
{
    return (u32)clamp_s32(gPlayer.stats.v[STAT_SHOP_DISCOUNT] + Rep_Discount(Rep_Here()), 0, 75);
}

int Shop_Town(int shop)
{
    if (shop == SHOP_ARMORER)
        return Rep_Here();
    int lv = sShopLevel[shop];
    return lv >= 0 && gLevels[lv].rep < REP_TOWN_COUNT ? gLevels[lv].rep : -1;
}

u8 Shop_RepNeed(int shop, int line) { return shop == SHOP_ARMORER ? 0 : gShopLines[Line(shop, line)].rep & ~(SHOP_REP_ACCOUNT | SHOP_REP_WEEK | SHOP_REP_PIECE); }
bool Shop_Locked(int shop, int line) { return Shop_RepNeed(shop, line) > Rep_Tier(Shop_Town(shop)); }

static u32 AfterDiscount(u32 p)
{
    p = p * (100 - Shop_Discount()) / 100;
    if (gLevel.info && Rep_TownLevel(gLevel.info - gLevels))   // Disliked / Hostile: the town's own
        p = p * (100 + Rep_Markup(Rep_Here())) / 100;           // shops charge you more (a field trader doesn't)
    return p ? p : 1;
}

u32 Shop_GoodsPrice(u16 item)
{
    for (int s = 0; s < SHOP_COUNT; s++)
        if (!gShops[s].grist && sToken[s] == ITEM_NONE)
            for (int l = gShops[s].first; l < gShops[s].first + gShops[s].count; l++)
                if (sItem[l] == item)
                    return gShopLines[l].grist;
    return 0;
}

u32 Shop_UnitPrice(u16 item)
{
    u32 own = Shop_GoodsPrice(item);
    return AfterDiscount(own ? own : (u32)gItems[item].price * SHOP_PRICE_MULT);
}

bool Shop_IsGrist(int shop) { return shop != SHOP_ARMORER && gShops[shop].grist; }

u32 Shop_Price(int shop, int line)
{
    if (shop == SHOP_ARMORER) {
        u16 it = Armory_Item(line);
        return it == ITEM_EMPTY ? 0 : Armory_Price(it);
    }
    if (gShops[shop].grist && Heirloom_Owned(Heirloom_Of(sItem[Line(shop, line)])))
        return 0;                                // an heirloom the account owns: every hero's copy is free
    if (gShops[shop].grist || sToken[shop] != ITEM_NONE)
        return gShopLines[Line(shop, line)].grist;
    u16 item = sItem[Line(shop, line)];
    return item == ITEM_EMPTY ? 0 : Shop_UnitPrice(item);
}

u32 Shop_Purse(int shop)
{
    if (Shop_Token(shop) != ITEM_NONE)
        return Inv_Count(Shop_Token(shop));
    return Shop_IsGrist(shop) ? gPlayer.grist : gPlayer.meso;
}

bool Shop_Buy(int shop, int line, u16 n)
{
    if (shop == SHOP_ARMORER)
        return n == 1 && Armory_Buy(line);
    int l = Line(shop, line);
    u16 item = sItem[l];
    Refill(l);
    if (item == ITEM_EMPTY || !n || n > sStock[l] || Shop_Locked(shop, line))
        return false;
    u32 cost = Shop_Price(shop, line) * n;
    if (Shop_Purse(shop) < cost)
        return false;
    bool owned = false, deed = Quest_IsMountDeed(item, &owned);
    if (deed && (owned || n != 1))               // a mount's deed: once, and it never takes a bag slot
        return false;
    int pet = Companion_ByEgg(item);             // a pet's egg: one of each.
                                                 // it goes in the bag and hatches in a nest
    if (pet >= 0 && (Companion_Owned(pet) || n != 1 || Inv_Count(item) || Nest_Holds(item)))
        return false;
    int heir = Heirloom_Of(item);                // an heirloom: one at a time per hero
    if (heir >= 0 && (n != 1 || Heirloom_Carried(item)))
        return false;
    if (!deed && Inv_Room(item) < n)             // all or nothing
        return false;
    if (sToken[shop] != ITEM_NONE) {             // a festival shop: its tokens first (all or nothing)
        for (u32 left = cost; left; ) {
            u16 k = left > 60000 ? 60000 : (u16)left;
            if (!Inv_Take(sToken[shop], k))
                return false;
            left -= k;
        }
        cost = 0;
    }
    if (deed)
        Quest_GrantMountDeed(item);
    else
        Inv_Add(item, n);
    if (heir >= 0)
        Heirloom_Own(heir);                      // (the account's from now on: the vault)
    if (sStock[l] >= LineCap(l))
        sAt[l] = Now();                          // restock clock starts with the first sale
    sStock[l] -= n;
    if (gShops[shop].grist)
        gPlayer.grist -= cost;
    else if (sToken[shop] == ITEM_NONE)
        gPlayer.meso -= cost;
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}

// only lines that restock are ever saved part-empty (restock 0: always full, never an entry).
// Since every capped line restocks (pack_tables restock_minutes) there are more restocking lines than
// save entries; only lines bought from in the last few hours are part-empty, and one past the last entry just comes
// back full.
#define SAVE_SHOP_ALL (SAVE_SHOP_LINES + SAVE_SHOP_LINES_MORE + SAVE_SHOP_LINES_MORE2)

void Shop_Capture(ShopStockSave *out, ShopStockSave *more, ShopStockSave *more2)
{
    memset(out, 0, sizeof(ShopStockSave) * SAVE_SHOP_LINES);
    memset(more, 0, sizeof(ShopStockSave) * SAVE_SHOP_LINES_MORE);
    memset(more2, 0, sizeof(ShopStockSave) * SAVE_SHOP_LINES_MORE2);
    int k = 0;
    for (int s = 0; s < SHOP_COUNT; s++)
        for (int i = 0; i < gShops[s].count; i++) {
            int l = gShops[s].first + i;
            Refill(l);
            if (sStock[l] >= LineCap(l))
                continue;                        // full lines need no entry
            if (k >= SAVE_SHOP_ALL)
                return;                          // (no room: the rest come back full)
            ShopStockSave e = { gShops[s].id, gShopLines[l].item, (u8)sStock[l], (u8)(sStock[l] >> 8), {0}, sAt[l] };
            if (k < SAVE_SHOP_LINES)
                out[k] = e;
            else if (k < SAVE_SHOP_LINES + SAVE_SHOP_LINES_MORE)
                more[k - SAVE_SHOP_LINES] = e;
            else
                more2[k - SAVE_SHOP_LINES - SAVE_SHOP_LINES_MORE] = e;
            k++;
        }
}

static void ApplyOne(const ShopStockSave *e)
{
    if (!e->shop)
        return;                                  // (older saves keyed lines by zone: those just start full)
    for (int s = 0; s < SHOP_COUNT; s++) {
        if (gShops[s].id != e->shop)
            continue;
        for (int i = 0; i < gShops[s].count; i++) {
            int l = gShops[s].first + i;
            if (gShopLines[l].item == e->item) {
                u16 had = (u16)(e->stock | e->stockHi << 8);
                sStock[l] = had < LineCap(l) ? had : LineCap(l);
                sAt[l] = e->at;
            }
        }
    }
}

void Shop_Apply(const ShopStockSave *in, const ShopStockSave *more, const ShopStockSave *more2)
{
    if (!sInit)
        Shop_Init();
    u32 now = Now();
    for (int l = 0; l < SHOP_LINE_COUNT; l++) {  // anything not in the save is full
        sStock[l] = LineCap(l);
        sAt[l] = now;
    }
    for (int k = 0; k < SAVE_SHOP_LINES; k++)
        ApplyOne(&in[k]);
    for (int k = 0; k < SAVE_SHOP_LINES_MORE; k++)
        ApplyOne(&more[k]);                      // v49 (older saves: zero)
    for (int k = 0; k < SAVE_SHOP_LINES_MORE2; k++)
        ApplyOne(&more2[k]);                     // v63 (older saves: zero)
}
