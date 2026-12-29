// Armorer: a town NPC selling class-set gear. Six pieces around your level (four your
// class can wear), a fresh rotation every 4 real hours, different in every town. Bought pieces leave this rotation
// (until the next one).
//
// The stock is a shop now: the
// Armorer opens the vendor grid (ui_shop.c, shop.c's SHOP_ARMORER), and a piece costs about an hour of hunting at
// its level (Armory_Price: a Lv 5 coat about 8,000, Lv 10 pants 12,000) instead of 4x its sell price (a Lv 10 coat was 640).
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "armory.h"
#include "inventory.h"
#include "level.h"
#include "player.h"
#include "save.h"
#include "shop.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

static u16 sStock[ARMORY_STOCK];
static u8 sBought;                     // bit per stock line, this rotation
static u32 sRot = 0xFFFFFFFF, sRotZone;

// What a piece costs: ARMORY_MESO_LV x its level (40 minutes of kill meso there: 4.5 x level a kill, ~400 an hour),
// weighted by slot (a weapon two hours, small pieces less; shoes and gloves 80 -> 105: at the best
// discount an early pair sold for more on the market) and rarity, less shop_discount.
// ARMORY_X times its merchant price, which follows its strength: about the
// same as the level line it replaces for a typical piece of any level and rarity.
// 27 -> 34 with the shops' x4 -> x5
#define ARMORY_X 34
u32 Armory_Price(u16 it)
{
    u32 p = (u32)gItems[it].price * ARMORY_X;
    u32 least = ARMORY_MESO_LV * (gItems[it].reqLevel < 3 ? 3 : gItems[it].reqLevel) / 2;    // (recipe pieces are cheap, some 0)
    p = (p < least ? least : p) / 50 * 50;                  // round to 50
    s32 disc = gPlayer.stats.v[STAT_SHOP_DISCOUNT];
    p -= p * (u32)(disc < 0 ? 0 : disc > 50 ? 50 : disc) / 100;
    return p ? p : 50;
}

static bool Mine(u16 it) { return (Player_ItemClassMask(it) >> gPlayer.classId) & 1; }

static bool InPool(u16 it, int lo, int hi)
{
    const ItemData *d = &gItems[it];
    return d->type == ITYPE_EQUIP && d->set < SET_COUNT && gSets[d->set].kind == 0 && d->reqLevel >= lo &&
           d->reqLevel <= hi;
}

void Armory_Restock(void)
{
    u32 rot = (u32)time(NULL) / ARMORY_ROT_SECS, zone = gLevel.info ? gLevel.info->zone : 0;
    if (rot == sRot && zone == sRotZone)
        return;
    sRot = rot;
    sRotZone = zone;
    sBought = 0;
    u32 seed = rot * 2654435761u ^ zone * 40503u ^ gPlayer.classId * 977u;
    int lo = gPlayer.level - 10, hi = gPlayer.level + 5;
    for (int n = 0; n < ARMORY_STOCK; n++) {
        sStock[n] = ITEM_NONE;
        for (int widen = 0; widen < 4 && sStock[n] == ITEM_NONE; widen++) {
            int a = lo - widen * 10, b = hi + widen * 10, count = 0;
            bool mine = n < 4;                              // four for your class, two for anyone
            for (int i = 0; i < ITEM_COUNT; i++)
                if (InPool(i, a, b) && (!mine || Mine(i)))
                    count++;
            if (!count)
                continue;
            for (int tries = 0; tries < 8 && sStock[n] == ITEM_NONE; tries++) {
                seed = seed * 1664525u + 1013904223u;
                int pick = (int)((seed >> 8) % (u32)count);
                for (int i = 0; i < ITEM_COUNT; i++)
                    if (InPool(i, a, b) && (!mine || Mine(i)) && pick-- == 0) {
                        bool dup = false;
                        for (int k = 0; k < n; k++)
                            dup |= sStock[k] == i;
                        if (!dup)
                            sStock[n] = (u16)i;
                        break;
                    }
            }
        }
    }
}

int Armory_Lines(void)
{
    Armory_Restock();
    int n = 0;
    while (n < ARMORY_STOCK && sStock[n] != ITEM_NONE)
        n++;
    return n;
}

u16 Armory_Item(int line) { return line >= 0 && line < ARMORY_STOCK && sStock[line] != ITEM_NONE ? sStock[line] : ITEM_EMPTY; }
bool Armory_Sold(int line) { return line >= 0 && line < ARMORY_STOCK && ((sBought >> line) & 1); }
u32 Armory_SecsLeft(void) { return ARMORY_ROT_SECS - (u32)time(NULL) % ARMORY_ROT_SECS; }

bool Armory_Buy(int line)
{
    u16 it = Armory_Item(line);
    if (it == ITEM_EMPTY || Armory_Sold(line))
        return false;
    u32 price = Armory_Price(it);
    if (gPlayer.meso < price || !Inv_HasRoomFor(it))
        return false;
    gPlayer.meso -= price;
    Inv_AddEquip(it, NULL);
    sBought |= (u8)(1 << line);
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}

// The Armorer's page: the shop page showing the Armorer's stock (its own page so the guide's Armorer tip and the
// NPC code keep their place).
static void Open(void)
{
    Shop_SetOpen(SHOP_ARMORER);
    gPageShop.open();
}
static void Update(const UiTouch *t) { gPageShop.update(t); }
static void Close(void) { gPageShop.close(); }
static bool Back(void) { return gPageShop.back && gPageShop.back(); }

const UiPageDef gPageArmory = { Open, Update, Close, Back, false, true };
