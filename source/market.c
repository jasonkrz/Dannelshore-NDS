#include "quest.h"
#include "market.h"
#include "shop.h"
#include "armory.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "inventory.h"
#include "player.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

Market gMarket;

#define VALUE_PCT      300        // market value ~ 3x what a merchant pays (MapleStory FM feel)
#define DRIFT_KNOT     (6 * 3600)
#define BASE_SALE_SECS (8 * 60)   // one common unit at market value
#define SCROLL_VALUE_PCT 35       // a successful scroll's worth, % of the piece's value...
#define SCROLL_VALUE_LV  40       // ... counted up to (its level + 15) x this (what a green of that level goes for)
#define MARKET_DISC_MAX 40        // shop_discount counts this far on players' offers

void Market_Reset(void)
{
    memset(&gMarket, 0, sizeof gMarket);
    for (int i = 0; i < MARKET_LISTINGS; i++)
        gMarket.list[i].item = ITEM_EMPTY;
    gMarket.slots = MARKET_BASE_SLOTS;
}

u32 Market_Now(void) { return (u32)time(NULL); }

static u32 Mix(u32 x)
{
    x ^= x >> 16; x *= 0x7FEB352D;
    x ^= x >> 15; x *= 0x846CA68B;
    x ^= x >> 16;
    return x;
}

// what
// players trade: gear, scrolls, bag coupons, starred (crafted / cooked) goods and rare-or-better materials. Common
// drops, potions and quest items go to the merchants.
bool Market_Tradable(u16 item)
{
    if (item >= ITEM_COUNT || !gItems[item].price || gItems[item].type == ITYPE_CASH || gItems[item].starter || gItems[item].marketBan ||
        gItems[item].use->useBag == INV_LIFE + 1)        // (the Life bags: Grist and crafting, never meso)
        return false;                               // (starter kit: free gear, nobody buys it; marketBan:
                                                    //  unique rewards, tools/market_ban.py)
    const ItemData *it = &gItems[item];
    return it->type == ITYPE_EQUIP || it->use->scroll || (it->use->useBag && it->use->useBag != INV_LIFE + 1 && !it->use->bagUnique) || it->stars || it->rarity >= RARITY_RARE;
}

// 60..160 (%) for knot k of an item
static u32 Knot(u16 item, u32 k) { return 60 + Mix(gItemHash[item] ^ (k * 0x9E3779B1u)) % 101; }

// Merchant prices follow one rule now (tools/price_audit.py, docs/SHOPS.md "Prices": level x rarity x slot; the
// placeholder-1 guess that stood here is gone), and players pay a bigger multiple of them for rarer gear: the market
// is where a blue and up is worth something.
static const u16 kGearPct[5] = { 300, 300, 350, 420, 550 };       // white, green, blue, purple, orange (ui_armory.c kMarket too)

static u32 ValuePct(const ItemData *it)
{
    return it->type == ITYPE_EQUIP ? kGearPct[it->rarity < 5 ? it->rarity : 4] : VALUE_PCT;
}

u32 Market_Value(u16 item, u32 now)
{
    if (!Market_Tradable(item))
        return 0;
    u32 k = now / DRIFT_KNOT, f = now % DRIFT_KNOT;
    u32 a = Knot(item, k), b = Knot(item, k + 1);
    u32 pct = (a * (DRIFT_KNOT - f) + b * f) / DRIFT_KNOT;
    u32 v = (u32)((u64)gItems[item].price * ValuePct(&gItems[item]) * pct / 10000);
    return v ? v : 1;
}

u32 Market_ValueOf(u16 item, const ItemEnh *e, u32 now)
{
    // crafted bonuses multiply the piece's worth; a scroll that took adds 35 % of it, but no more than it would to a
    // green of that level (else a 400 meso scroll on a legendary made 150K)
    u32 base = Market_Value(item, now);
    u32 v = (u32)((u64)base * Enh_ValuePct(e) / 100);
    if (base && e && e->ok) {
        u32 cap = (gItems[item].reqLevel + 15u) * SCROLL_VALUE_LV;
        v += (u32)(e->ok + Enh_Secs(e)) * ((base < cap ? base : cap) * SCROLL_VALUE_PCT / 100);   // (a secondary stat: twice)
    }
    return v ? v : 1;
}

u32 Market_SecsPerUnit(u16 item, u32 unitPrice, u32 value)
{
    static const u16 kRarity[5] = { 100, 150, 250, 400, 600 };       // % slower for rarer things
    const ItemData *it = &gItems[item];
    u32 base = BASE_SALE_SECS * kRarity[it->rarity < 5 ? it->rarity : 4] / 100;
    if (it->maxStack > 1)
        base /= 3;                                  // materials / potions move fast
    u32 q = value ? unitPrice * 100 / value : 100;  // asking price, % of value
    if (q < 30) q = 30;
    if (q > 300) q = 300;
    u32 pm = q * q / 100 * q / 100 * 10;            // (q/100)^3 per mille: 50% -> 125, 150% -> 3375
    if (pm < 100) pm = 100;
    u32 s = (u32)((u64)base * pm / 1000);
    return s < 20 ? 20 : s;
}

int Market_FreeSlot(void)
{
    for (int i = 0; i < gMarket.slots; i++)
        if (gMarket.list[i].item == ITEM_EMPTY)
            return i;
    return -1;
}

int Market_Used(void)
{
    int n = 0;
    for (int i = 0; i < gMarket.slots; i++)
        n += gMarket.list[i].item != ITEM_EMPTY;
    return n;
}

bool Market_CanExpand(void) { return gMarket.slots + MARKET_SLOT_STEP <= MARKET_LISTINGS; }

bool Market_Expand(void)
{
    if (!Market_CanExpand() || gPlayer.grist < MARKET_SLOT_GRIST)
        return false;
    gPlayer.grist -= MARKET_SLOT_GRIST;
    gMarket.slots += MARKET_SLOT_STEP;
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}

int Market_List(u16 item, u16 count, u32 unitPrice, const ItemEnh *enh)
{
    int i = Market_FreeSlot();
    if (i < 0 || !count)
        return -1;
    u32 now = Market_Now();
    gMarket.list[i] = (MarketListing){ item, count, 0, now,
                                       Market_SecsPerUnit(item, unitPrice, Market_ValueOf(item, enh, now)), unitPrice, {0} };
    if (enh)
        gMarket.list[i].enh = *enh;
    Daily_On(DAILY_MARKET);
    Save_RequestSoon();
    return i;
}

u16 Market_Left(int slot)
{
    const MarketListing *l = &gMarket.list[slot];
    return l->item == ITEM_EMPTY ? 0 : l->count - l->sold;
}

bool Market_Cancel(int slot)
{
    MarketListing *l = &gMarket.list[slot];
    if (l->item == ITEM_EMPTY)
        return false;
    u16 left = Market_Left(slot);
    if (left) {
        // all-or-nothing
        if (Inv_TabOf(l->item) == ITYPE_EQUIP) {
            if (Inv_AddEquip(l->item, &l->enh) < 0)
                return false;
        } else {
            if (Inv_Room(l->item) < left)
                return false;
            Inv_Add(l->item, left);
        }
    }
    l->item = ITEM_EMPTY;
    Save_RequestSoon();
    return true;
}

u32 Market_SecsToNext(int slot)
{
    const MarketListing *l = &gMarket.list[slot];
    if (l->item == ITEM_EMPTY || !Market_Left(slot))
        return 0;
    u32 due = l->listedAt + (u32)(l->sold + 1) * l->secsPerUnit, now = Market_Now();
    return due > now ? due - now : 0;
}

MarketSales Market_Advance(bool toast)
{
    MarketSales out = { 0, 0, ITEM_EMPTY };
    u32 now = Market_Now();
    for (int i = 0; i < MARKET_LISTINGS; i++) {
        MarketListing *l = &gMarket.list[i];
        if (l->item != ITEM_EMPTY && l->listedAt > now)
            l->listedAt = now;                   // the clock went back: the listing counts from now
        if (l->item == ITEM_EMPTY || l->sold >= l->count || now <= l->listedAt || !l->secsPerUnit)
            continue;
        u32 total = (now - l->listedAt) / l->secsPerUnit;
        if (total > l->count)
            total = l->count;
        if (total <= l->sold)
            continue;
        u32 n = total - l->sold;
        u32 meso = (u32)((u64)n * l->unitPrice * (100 - MARKET_TAX_PCT) / 100);
        l->sold = (u16)total;
        gPlayer.meso += meso;
        gMarket.earned += meso;
        out.units += n;
        out.meso += meso;
        out.item = l->item;
        if (l->sold >= l->count)
            l->item = ITEM_EMPTY;                   // sold out: the slot frees itself
    }
    if (out.units) {
        if (toast) {
            char b[48], m[16];
            Ui_FormatShort(m, sizeof m, out.meso);
            snprintf(b, sizeof b, "Market: sold %u %s (+\x80%s)", out.units, gItems[out.item].name, m);
            Ui_Toast(b, TC_GOLD);
            Ui_HeaderDirty();
        }
        Save_RequestSoon();
    }
    return out;
}

// ------------------------------------------------------------------ other players' shops

static u32 sRng;
static u32 Next(void) { sRng ^= sRng << 13; sRng ^= sRng >> 17; sRng ^= sRng << 5; return sRng; }
static u32 NextRange(u32 n) { return (u32)(((u64)Next() * n) >> 32); }

u32 Market_RestockIn(void)
{
    u32 now = Market_Now();
    return MARKET_RESTOCK_SECS - now % MARKET_RESTOCK_SECS;
}

void Market_SellerName(int k, char *out, int n)
{
    // syllables + sometimes a number, like real player names
    static const char *const kA[] = { "Ka", "Mo", "Lu", "Ri", "Ze", "Tav", "Bel", "Nor", "Ash", "Fen",
                                      "Gri", "Pip", "Sol", "Vex", "Wyn", "Dro", "Ila", "Quin" };
    static const char *const kB[] = { "ra", "ko", "li", "zen", "wick", "bell", "dor", "mi", "rin", "th",
                                      "ny", "lo", "va", "gus", "per", "sha" };
    static const char *const kC[] = { "", "", "", "x", "o", "a", "ie", "s" };
    u32 h = Mix((Market_Now() / MARKET_RESTOCK_SECS) * 0x632BE5ABu + (u32)k * 0x85EBCA6Bu + 7);
    char num[8] = "";
    if (h & 0x10000)
        snprintf(num, sizeof num, "%lu", (unsigned long)((h >> 24) % 100));
    snprintf(out, n, "%s%s%s%s", kA[h % 18], kB[(h >> 5) % 16], kC[(h >> 9) % 8], num);
}

void Market_Offers(MarketOffer out[MARKET_OFFERS])
{
    static const u8 kWeight[5] = { 50, 25, 10, 3, 1 };
    u32 now = Market_Now(), block = now / MARKET_RESTOCK_SECS;
    if (gMarket.offerBlock != block) {
        gMarket.offerBlock = block;
        gMarket.offerBought = 0;
    }
    // (perf) the same inputs give the same stock: kept, as the Market's page redrew it every tap (39 ms).
    // The key is everything the roll below reads (the block, level, discount, class, learned skills, what was bought).
    static MarketOffer sMemo[MARKET_OFFERS];
    static u32 sMemoKey[6];
    s32 disc = clamp_s32(gPlayer.stats.v[STAT_SHOP_DISCOUNT], 0, MARKET_DISC_MAX);
    u32 sk = 0x811C9DC5u;
    for (int i = 0; i < MAX_CLASS_SKILLS; i++)
        sk = (sk ^ gPlayer.skillLv[i]) * 16777619u;
    u32 key[6] = { block + 1, gPlayer.level, (u32)disc, gPlayer.classId, gMarket.offerBought, sk };
    if (!memcmp(key, sMemoKey, sizeof key)) {
        memcpy(out, sMemo, sizeof sMemo);
        return;
    }
    // stock is the same for everyone in that block: seeded by the block only
    u32 total = 0;
    int lv = gPlayer.level;
    for (u16 i = 0; i < ITEM_COUNT; i++)
        if (Market_Tradable(i) && !gItems[i].starter && !gItems[i].stars && !gItems[i].dungeonOnly &&
            gItems[i].reqLevel <= lv + 10)
            total += kWeight[gItems[i].rarity < 5 ? gItems[i].rarity : 4];
    sRng = Mix(block * 0x2545F491u + 0x5EED) | 1;
    for (int k = 0; k < MARKET_OFFERS; k++) {
        out[k] = (MarketOffer){ ITEM_EMPTY, 0, 0, true, {0} };
        if (!total)
            continue;
        u32 r = Next() % total;
        for (u16 i = 0; i < ITEM_COUNT; i++) {
            if (!Market_Tradable(i) || gItems[i].starter || gItems[i].stars || gItems[i].dungeonOnly ||
                gItems[i].reqLevel > lv + 10)
                continue;
            u32 w = kWeight[gItems[i].rarity < 5 ? gItems[i].rarity : 4];
            if (r < w) {
                u16 n = gItems[i].maxStack > 1 ? (u16)(5 + Next() % 16) : 1;
                if (n > gItems[i].maxStack) n = gItems[i].maxStack;
                ItemEnh e = {0};
                if (gItems[i].type == ITYPE_EQUIP) {    // some players sell crafted or scrolled gear
                    u32 roll = Next() % 100;
#ifdef DEBUG_CRAFT
                    roll %= 36;                         // test build: every gear offer is upgraded
#endif
                    // most gear on offer has special stats: crafted rolls or scrolled
                    // or found gear with its dropped bonus lines (Enh_DropRoll), some of it scrolled too
                    if (roll < 35)
                        Enh_CraftRoll(i, 70 + (int)NextRange(31), (int)NextRange(16), &e, NextRange);
                    else {
                        Enh_DropRoll(i, 0, &e, NextRange);
                        if (roll >= 70 && roll < 90 && gItems[i].upgrades)
                            Enh_SimulateScrolls(i, 1 + (int)NextRange(gItems[i].upgrades), &e, NextRange);
                    }
                }
                u32 unit = Market_ValueOf(i, &e, block * MARKET_RESTOCK_SECS) * (90 + Next() % 41) / 100;
                if (gItems[i].type == ITYPE_EQUIP) {
                    // gear on offer costs about what the Royal Armory asks (ui_armory.c: price x27,
                    // at least ARMORY_MESO_LV x level / 2): x5.5 white / green .. x4 orange on the player-sale value
                    // (which the Market pays for what you sell: unchanged), and never under 70 % of the Armory's floor
                    static const u16 kOfferPct[5] = { 550, 550, 500, 450, 400 };
                    unit = (u32)((u64)unit * kOfferPct[gItems[i].rarity < 5 ? gItems[i].rarity : 4] / 100);
                    u32 floor = (u32)ARMORY_MESO_LV * (gItems[i].reqLevel < 3 ? 3 : gItems[i].reqLevel) / 2 * 70 / 100;
                    if (unit < floor)
                        unit = floor + (u32)(Next() % (floor / 5 + 1));
                } else if (gItems[i].use->scroll) {
                    // x4 on the player-sale value: a 60 % scroll for a Lv 50 piece ~ a plain piece of gear's price
                    unit *= 4;
                }
                u32 shop = Shop_GoodsPrice(i);          // what the town shops sell too: 85-100 % of their price
                if (shop && unit < shop)
                    unit = shop * (85 + Next() % 16) / 100;
                unit = unit * (u32)(100 - disc) / 100;
                u32 least = gItems[i].price + gItems[i].price / 10 + 1;   // never below what a merchant gives for it
                if (unit < least)
                    unit = least;
                u32 lot = unit * n;
                out[k] = (MarketOffer){ i, n, lot ? lot : 1, (gMarket.offerBought >> k) & 1, e };
                break;
            }
            r -= w;
        }
    }
    memcpy(sMemo, out, sizeof sMemo);
    memcpy(sMemoKey, key, sizeof key);
}

bool Market_Buy(int k)
{
    MarketOffer o[MARKET_OFFERS];
    Market_Offers(o);
    if (k < 0 || k >= MARKET_OFFERS || o[k].item == ITEM_EMPTY || o[k].bought || gPlayer.meso < o[k].price)
        return false;
    if (Inv_TabOf(o[k].item) == ITYPE_EQUIP) {
        if (Inv_AddEquip(o[k].item, &o[k].enh) < 0)
            return false;
    } else {
        if (Inv_Room(o[k].item) < o[k].count)
            return false;
        Inv_Add(o[k].item, o[k].count);
    }
    gPlayer.meso -= o[k].price;
    gMarket.offerBought |= BIT(k);
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}

// ------------------------------------------------------------------ save

void Market_Capture(MarketSave *s, MarketListingSave ext[MARKET_SAVE_EXT],
                    ItemEnhSave enh[MARKET_LISTINGS], CraftSave craft[MARKET_LISTINGS], u8 tier[MARKET_LISTINGS])
{
    memset(s, 0, sizeof *s);
    memset(tier, 0, MARKET_LISTINGS);
    memset(enh, 0, sizeof(ItemEnhSave) * MARKET_LISTINGS);
    memset(craft, 0, sizeof(CraftSave) * MARKET_LISTINGS);
    memset(ext, 0, sizeof(MarketListingSave) * MARKET_SAVE_EXT);
    for (int i = 0; i < MARKET_LISTINGS; i++) {
        const MarketListing *l = &gMarket.list[i];
        if (l->item == ITEM_EMPTY)
            continue;
        MarketListingSave *d = i < MARKET_SAVE_BASE ? &s->list[i] : &ext[i - MARKET_SAVE_BASE];
        *d = (MarketListingSave){ gItemHash[l->item], l->count, l->sold, l->listedAt, l->secsPerUnit, l->unitPrice };
        Enh_ToSave(&l->enh, &enh[i], &craft[i]);
        tier[i] = l->enh.tier;
    }
    s->offerBlock = gMarket.offerBlock;
    s->offerBought = gMarket.offerBought;
    s->earned = gMarket.earned;
    s->extraSlots = gMarket.slots - MARKET_BASE_SLOTS;
}

void Market_Apply(const MarketSave *s, const MarketListingSave ext[MARKET_SAVE_EXT],
                  const ItemEnhSave enh[MARKET_LISTINGS], const CraftSave craft[MARKET_LISTINGS], const u8 tier[MARKET_LISTINGS])
{
    Market_Reset();
    gMarket.slots = MARKET_BASE_SLOTS + s->extraSlots;
    if (gMarket.slots > MARKET_LISTINGS)
        gMarket.slots = MARKET_LISTINGS;
    for (int i = 0; i < MARKET_LISTINGS; i++) {
        const MarketListingSave *l = i < MARKET_SAVE_BASE ? &s->list[i] : &ext[i - MARKET_SAVE_BASE];
        if (!l->item)
            continue;
        int it = -1;
        for (u16 k = 0; k < ITEM_COUNT; k++)
            if (gItemHash[k] == l->item) { it = k; break; }
        if (it < 0)
            continue;                                // item removed from the game
        gMarket.list[i] = (MarketListing){ (u16)it, l->count, l->sold, l->listedAt, l->secsPerUnit, l->unitPrice, {0} };
        Enh_FromSave(&gMarket.list[i].enh, &enh[i], &craft[i], tier[i]);
    }
    gMarket.offerBlock = s->offerBlock;
    gMarket.offerBought = s->offerBought;
    gMarket.earned = s->earned;
}
