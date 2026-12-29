// The Collection log: see collect.h.
#include "collect.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "inventory.h"
#include "life.h"
#include "patch.h"
#include "player.h"
#include "storage.h"
#include "wardrobe.h"
#include "gen/assets.h"

u8 gCollect[COLLECT_BYTES];

// An item's number is looked up in nitrofs/collect.bin, not held (7.5 KB): a small cache for the bag's comings and
// goings, and a whole table while the Log tab or a load needs every item's (Collect_Table).
#define CACHE 128
static struct { u16 item, id; } sCache[CACHE];      // id + 1, 0 = not looked up
static u16 *sId;                        // the table: an item's number, 0xFFFF none (NULL: not up)
static u16 sBagSeen[4][INV_CAP];        // what each Equip / Cash slot held when last looked at (+ 1)
static u16 sWornSeen[2][SLOT_COUNT];
static u32 sSeen;                       // the bag as last looked at (gInvStamp)

typedef struct { u32 hash; u16 id; } HashId;

static int CmpHash(const void *a, const void *b)
{
    u32 x = ((const HashId *)a)->hash, y = ((const HashId *)b)->hash;
    return x < y ? -1 : x > y;
}

// collect.bin: "COL1", u16 count, then each number's item hash. Unreadable: nothing is logged, and what the save holds
// stays as it is.
static FILE *OpenIds(int *n)
{
    struct { char magic[4]; u16 n, p; } h;
    FILE *f = fopen(Patch_Path("collect.bin"), "rb");
    if (f && fread(&h, 1, sizeof h, f) == sizeof h && !memcmp(h.magic, "COL1", 4) && h.n && h.n <= COLLECT_IDS) {
        *n = h.n;
        return f;
    }
    if (f)
        fclose(f);
    return NULL;
}

static bool Kind(u16 item)
{
    return item < ITEM_COUNT && (gItems[item].type == ITYPE_EQUIP || gItems[item].type == ITYPE_CASH ||
                                 Life_ToolSkill(item) >= 0);   // and the life skill tools
}

bool Collect_Kind(u16 item) { return Kind(item); }

bool Collect_Table(bool on)
{
    static u8 users;
    if (!on) {
        if (users && --users == 0) {
            free(sId);
            sId = NULL;
        }
        return true;
    }
    if (sId) {
        users++;
        return true;
    }
    int n = 0;
    FILE *f = OpenIds(&n);
    u16 *id = malloc(ITEM_COUNT * sizeof *id);
    HashId *t = malloc(n * sizeof *t);
    bool ok = f && id && t;
    for (int i = 0; ok && i < n; i++) {
        u32 hash;
        ok = fread(&hash, 1, 4, f) == 4;
        t[i] = (HashId){ hash, (u16)i };
    }
    if (ok) {
        qsort(t, n, sizeof *t, CmpHash);
        for (int i = 0; i < ITEM_COUNT; i++) {
            HashId k = { gItemHash[i], 0 }, *r = Kind((u16)i) ? bsearch(&k, t, n, sizeof *t, CmpHash) : NULL;
            id[i] = r ? r->id : 0xFFFF;
        }
        sId = id;
        users = 1;
    } else {
        free(id);
    }
    free(t);
    if (f)
        fclose(f);
    return ok;
}

void Collect_Each(bool (*want)(int id), void (*got)(u16 item))
{
    int n = 0;
    u32 buf[128];
    FILE *f = OpenIds(&n);
    for (int at = 0, k; f && at < n && (k = (int)fread(buf, 4, n - at < 128 ? n - at : 128, f)) > 0; at += k)
        for (int j = 0; j < k; j++)
            for (int i = 0; want(at + j) && i < ITEM_COUNT; i++)
                if (gItemHash[i] == buf[j] && Kind((u16)i)) {
                    got((u16)i);
                    break;
                }
    if (f)
        fclose(f);
}

int Collect_Id(u16 item)
{
    if (!Kind(item))
        return -1;
    if (sId)
        return sId[item] < COLLECT_IDS ? sId[item] : -1;
    typeof(sCache[0]) *c = &sCache[item % CACHE];
    if (c->id && c->item == item)
        return c->id == 0xFFFF ? -1 : c->id - 1;
    int n = 0, found = -1, at = 0;
    u32 buf[128];
    FILE *f = OpenIds(&n);
    while (f && at < n && found < 0) {
        int got = (int)fread(buf, 4, n - at < 128 ? n - at : 128, f);
        if (got <= 0)
            break;
        for (int i = 0; i < got && found < 0; i++)
            if (buf[i] == gItemHash[item])
                found = at + i;
        at += got;
    }
    if (f)
        fclose(f);
    c->item = item;
    c->id = found < 0 ? 0xFFFF : (u16)(found + 1);
    return found;
}

static u8 Get(int id) { return (gCollect[id >> 1] >> ((id & 1) * 4)) & 15; }

static void Set(int id, u8 v)
{
    u8 *b = &gCollect[id >> 1], sh = (u8)((id & 1) * 4);
    *b = (u8)((*b & ~(15 << sh)) | v << sh);
}

bool Collect_Logged(u16 item) { return Collect_Id(item) >= 0; }

bool Collect_Has(u16 item)
{
    int id = Collect_Id(item);
    return id >= 0 && Get(id);
}

int Collect_Drops(u16 item)
{
    int id = Collect_Id(item), v = id >= 0 ? Get(id) : 0;
    return v > 1 ? v - 1 : 0;
}

void Collect_Got(u16 item)
{
    int id = Collect_Id(item);
    if (id >= 0 && !Get(id))
        Set(id, 1);
}

void Collect_Drop(u16 item)
{
    int id = Collect_Id(item);
    if (id < 0)
        return;
    u8 v = Get(id);
    if (v < 1 + COLLECT_DROPS_MAX)
        Set(id, v ? (u8)(v + 1) : 2);
}

static void Look(u16 item, u16 *seen)               // a slot: logged when what it holds changed
{
    u16 now = item < ITEM_COUNT ? (u16)(item + 1) : 0;
    if (now != *seen) {
        *seen = now;
        Collect_Got(item);
    }
}

static void Bag(void)
{
    static const u8 kTab[4] = { ITYPE_EQUIP, ITYPE_CASH, ITYPE_USE, INV_LIFE };   // (+ the tools' pages)
    sSeen = gInvStamp;
    for (int t = 0; t < 4; t++)
        for (int i = 0; i < INV_CAP && i < gInv.capacity[kTab[t]]; i++)
            Look(gInv.slot[kTab[t]][i].item, &sBagSeen[t][i]);
    for (int s = 0; s < SLOT_COUNT; s++) {
        Look(gPlayer.equip[s], &sWornSeen[0][s]);
        Look(Wardrobe_IsLook(gPlayer.cosmetic[s]) ? ITEM_NONE : gPlayer.cosmetic[s], &sWornSeen[1][s]);   // (a look isn't held)
    }
}

void Collect_Tick(void)
{
    if (sSeen != gInvStamp)
        Bag();
}

void Collect_Forget(void)
{
    memset(sBagSeen, 0, sizeof sBagSeen);
    memset(sWornSeen, 0, sizeof sWornSeen);
    sSeen = gInvStamp - 1;
}

void Collect_Sync(void)
{
    bool table = Collect_Table(true);
    Collect_Forget();
    Bag();
    for (int i = 0; i < STORAGE_MAX; i++)           // the account vault
        if (gStorage.slot[i].item != ITEM_EMPTY)
            Collect_Got(gStorage.slot[i].item);
    for (int m = 0; m < MOB_SPECIES_COUNT; m++)     // the bestiary's found drops
        for (int k = 0; k < gMobDrops[m].listCount && k < 32; k++)
            if ((gPlayer.mobDropsFound[m] >> k) & 1) {
                u16 item = gMobDropList[gMobDrops[m].listFirst + k];
                if (Collect_Logged(item) && !Collect_Drops(item))
                    Collect_Drop(item);
            }
    if (table)
        Collect_Table(false);
}
