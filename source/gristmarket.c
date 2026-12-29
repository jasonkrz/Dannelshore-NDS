#include "gristmarket.h"
#include <string.h>
#include <time.h>

#include "inventory.h"
#include "market.h"
#include "mount.h"
#include "player.h"
#include "save.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

static int FindItem(u32 h)
{
    static u32 sKey[32];                            // (perf) the last answers: the stalls ask every redraw
    static s16 sVal[32];
    u32 slot = (h ^ h >> 13) & 31;
    if (sKey[slot] == h && h)
        return sVal[slot];
    sKey[slot] = h;
    sVal[slot] = -1;
    for (int i = 0; i < ITEM_COUNT; i++)
        if (gItemHash[i] == h)
            return sVal[slot] = (s16)i;
    return -1;
}

static int FindMount(u32 h)
{
    for (int m = 0; m < MOUNT_COUNT; m++)
        if (gMounts[m].hash == h)
            return m;
    return -1;
}

static int Today(void)                              // month * 100 + day, by the DS clock
{
    time_t t = time(NULL);
    struct tm *tm = gmtime(&t);
    return tm ? (tm->tm_mon + 1) * 100 + tm->tm_mday : 101;
}

static const GmSeasonDef *Season(const GmStallDef *s)
{
    int d = Today();
    for (int i = 0; i < s->seasonCount; i++) {
        const GmSeasonDef *se = &gGmSeasons[s->seasonFirst + i];
        bool in = se->from <= se->to ? (d >= se->from && d <= se->to) : (d >= se->from || d <= se->to);
        if (in)
            return se;
    }
    return s->seasonCount ? &gGmSeasons[s->seasonFirst] : NULL;
}

const char *GM_StallName(int stall) { return gGmStalls[stall].name; }

const GmSeasonDef *GM_Season(int stall)
{
    const GmStallDef *s = &gGmStalls[stall];
    return s->seasonCount ? Season(s) : NULL;
}

static u32 Mix(u32 x)
{
    x ^= x >> 16; x *= 0x7FEB352D; x ^= x >> 15; x *= 0x846CA68B; x ^= x >> 16;
    return x;
}

void GM_Offers(int stall, GmOffer out[GM_SPOTS])
{
    for (int k = 0; k < GM_SPOTS; k++)
        out[k] = (GmOffer){ ITEM_EMPTY, -1, 0 };
    if (stall < 0 || stall >= GM_STALLS)
        return;
    const GmStallDef *s = &gGmStalls[stall];
    int first = s->first, n = s->count;
    const GmSeasonDef *se = s->seasonCount ? Season(s) : NULL;
    if (se) {
        first = se->first;
        n = se->count;
    }
    u8 pick[64];
    if (n > 64)
        n = 64;
    for (int i = 0; i < n; i++)
        pick[i] = (u8)i;
    u32 seed = Mix(Market_Now() / MARKET_RESTOCK_SECS * 0x9E3779B1u ^ (u32)(stall + 1) * 0x85EBCA6Bu);
    for (int k = 0; k < GM_SPOTS && k < n; k++) {      // the first GM_SPOTS of a seeded shuffle
        seed = Mix(seed + (u32)k);
        int j = k + (int)(seed % (u32)(n - k));
        u8 t = pick[k]; pick[k] = pick[j]; pick[j] = t;
        const GmOfferDef *d = &gGmOffers[first + pick[k]];
        int item = FindItem(d->icon);
        if (item < 0)
            continue;
        out[k] = (GmOffer){ (u16)item, (s8)(d->mount ? FindMount(d->key) : -1), d->grist };
    }
}

bool GM_Owned(const GmOffer *o)
{
    if (o->item == ITEM_EMPTY)
        return false;
    if (o->mount >= 0)
        return Mount_Owned(o->mount);
    if (Inv_Count(o->item))
        return true;
    for (int s = 0; s < SLOT_COUNT; s++)
        if (gPlayer.cosmetic[s] == o->item || gPlayer.equip[s] == o->item)
            return true;
    return false;
}

bool GM_Buy(const GmOffer *o)
{
    if (o->item == ITEM_EMPTY || GM_Owned(o) || gPlayer.grist < o->grist)
        return false;
    if (o->mount >= 0) {
        gPlayer.grist -= o->grist;                    // never discounted
        Mount_Grant(o->mount);
    } else {
        if (Inv_Add(o->item, 1))
            return false;                              // no room in the bag
        gPlayer.grist -= o->grist;
    }
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}
