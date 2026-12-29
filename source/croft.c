#include "quest.h"
#include "croft.h"
#include <string.h>
#include <time.h>

#include "companion.h"
#include "drops.h"
#include "mail.h"

#include "fixed.h"
#include "inventory.h"
#include "level.h"
#include "life.h"
#include "player.h"
#include "skill.h"
#include "gen/assets.h"
#include "gen/tables.h"

CroftSave gCroft;
CroftMoreSave gCroftMore;

static int FindHash(const u32 *table, int n, u32 h)
{
    if (!h)
        return -1;
    for (int i = 0; i < n; i++)
        if (table[i] == h)
            return i;
    return -1;
}

void Croft_Reset(void) { memset(&gCroft, 0, sizeof gCroft); memset(&gCroftMore, 0, sizeof gCroftMore); }
bool Croft_Owned(void) { return gCroft.owned != 0; }

static u16 ZoneOf(u32 levelId) { return levelId < LEVEL_COUNT ? gLevels[levelId].zone : 0; }
bool Croft_IsGroundsLevel(u32 levelId) { return ZoneOf(levelId) == CROFT_GROUNDS_ZONE; }
bool Croft_IsGrounds(void) { return gLevel.info && gLevel.info->zone == CROFT_GROUNDS_ZONE; }
bool Croft_IsHome(void) { return gLevel.info && gLevel.info->zone == CROFT_HOME_ZONE; }
bool Croft_CanEnter(u32 levelId) { return !Croft_IsGroundsLevel(levelId) || Croft_Owned(); }

static u8 *TierP(u8 kind) { return kind < 4 ? &gCroft.tier[kind] : &gCroftMore.tier[kind - 4]; }
int Croft_Tier(u8 kind) { return kind < CROFT_KIND_COUNT ? *TierP(kind) : 0; }
int Croft_MaxTier(u8 kind) { return kind < CROFT_KIND_COUNT ? gCroftTierCount[kind] : 0; }

const CroftTier *Croft_Next(u8 kind)
{
    if (kind >= CROFT_KIND_COUNT || *TierP(kind) >= gCroftTierCount[kind])
        return NULL;
    return &gCroftTiers[gCroftTierFirst[kind] + *TierP(kind)];
}

bool Croft_CanAfford(u8 kind)
{
    const CroftTier *t = Croft_Next(kind);
    if (!t || !Croft_Owned() || gPlayer.meso < t->meso)
        return false;
    for (int i = 0; i < 3; i++)
        if (t->item[i]) {
            int it = FindHash(gItemHash, ITEM_COUNT, t->item[i]);
            if (it < 0 || Inv_Count((u16)it) < t->count[i])
                return false;
        }
    return true;
}

bool Croft_Build(u8 kind)
{
    if (!Croft_CanAfford(kind))
        return false;
    const CroftTier *t = Croft_Next(kind);
    for (int i = 0; i < 3; i++)
        if (t->item[i])
            Inv_Take((u16)FindHash(gItemHash, ITEM_COUNT, t->item[i]), t->count[i]);
    gPlayer.meso -= t->meso;
    u8 *tp = TierP(kind);
    if (kind == CROFT_LIVESTOCK && *tp < 4)
        gCroftMore.stockAt[*tp] = (u32)time(NULL);   // the new animals start producing now
    (*tp)++;
    return true;
}

bool Croft_BuyDeed(void)
{
    if (Croft_Owned() || gPlayer.level < CROFT_DEED_LEVEL || gPlayer.meso < CROFT_DEED_MESO)
        return false;
    gPlayer.meso -= CROFT_DEED_MESO;
    gCroft.owned = 1;
    return true;
}

// Becoming a Homesteader (Tam, any class at 30+: the switch shouldn't waste the years before it):
// the deed (paid back if you'd bought it), the first tier of storage, beds and harvest, and every life skill raised
// to a quarter of your level (up to 25). Gear stays wearable (player.c Player_CanEquip).
void Croft_OnClass(u8 classId)
{
    if (classId != CLASS_HOMESTEADER)
        return;
    if (gCroft.owned)
        gPlayer.meso += CROFT_DEED_MESO;
    gCroft.owned = 1;
    for (u8 k = CROFT_STORAGE; k <= CROFT_NODES; k++)
        if (gCroft.tier[k] < 1 && Croft_MaxTier(k) >= 1)
            gCroft.tier[k] = 1;
    u8 lv = (u8)(gPlayer.level / 4 > 25 ? 25 : gPlayer.level / 4);
    for (int i = 0; i < LIFE_COUNT; i++)
        if (gLife.level[i] < lv) {
            gLife.level[i] = lv;
            gLife.exp[i] = 0;
        }
}

int Croft_StorageBonus(void) { return Croft_Owned() ? gCroft.tier[CROFT_STORAGE] * CROFT_STORAGE_STEP : 0; }
int Croft_Beds(void) { return Croft_Owned() ? 1 + gCroft.tier[CROFT_BEDS] : 0; }
int Croft_MobSlots(void) { return Croft_Owned() ? 1 + gCroft.tier[CROFT_GROUNDS] : 0; }

bool Croft_NodeOpen(u8 lifeNode)
{
    if (!Croft_Owned())
        return false;
    for (int i = 0; i < CROFT_NODE_KINDS && i <= gCroft.tier[CROFT_NODES]; i++)
        if (gCroftNodeOrder[i] == lifeNode)
            return true;
    return false;
}

bool Croft_SpotOpen(u8 lifeNode, int nthOfType)
{
    if (lifeNode == NODE_FARM)
        return Croft_Owned() && nthOfType < Croft_Beds();
    return Croft_NodeOpen(lifeNode);
}

bool Croft_Eligible(MobId sp)
{
    return sp < MOB_SPECIES_COUNT && !gMobStats[sp].boss && gMobCroftFits[sp] &&      // fits the grounds' VRAM
           gPlayer.mobKills[sp] >= CROFT_ELIGIBLE_KILLS;
}

u32 Croft_SwapCost(void) { return CROFT_SWAP_BASE + CROFT_SWAP_PER_LV * gPlayer.level; }

int Croft_MobAt(int slot)
{
    if (slot < 0 || slot >= CROFT_MOBS || slot >= Croft_MobSlots())
        return -1;
    return FindHash(gMobHash, MOB_SPECIES_COUNT, gCroft.mob[slot]);
}

bool Croft_SetMob(int slot, MobId sp)
{
    if (slot < 0 || slot >= Croft_MobSlots() || !Croft_Eligible(sp) || gPlayer.meso < Croft_SwapCost())
        return false;
    for (int i = 0; i < CROFT_MOBS; i++)
        if (i != slot && Croft_MobAt(i) == (int)sp)
            return false;                           // already living there
    gPlayer.meso -= Croft_SwapCost();
    gCroft.mob[slot] = gMobHash[sp];
    return true;
}

int Croft_GroundsSpecies(MobSpawn *spawns, int spawnCount, MobId out[CROFT_MOBS])
{
    int n = 0;
    for (int s = 0; s < CROFT_MOBS; s++) {
        int sp = Croft_MobAt(s);
        if (sp >= 0)
            out[n++] = (MobId)sp;
    }
    if (!n)
        return 0;
    for (int i = 0; i < spawnCount; i++)            // the spawn points take them in turn
        spawns[i].species = out[i % n];
    return n;
}

u8 Croft_GroundsLevel(void)
{
    s32 lv = (s32)gPlayer.level - (s32)Rng_Range(CROFT_LEVELS_BELOW + 1);
    return (u8)(lv < 1 ? 1 : lv > 200 ? 200 : lv);
}

static bool Homesteader(void) { return gPlayer.classId == CLASS_HOMESTEADER; }
int Croft_ExpPct(void)
{
    return Croft_IsGrounds() && Homesteader() ? CROFT_HS_EXP_PCT + Croft_Comfort() * CROFT_HS_EXP_PER_COMFORT : 0;
}

// ------------------------------------------------------------------ lures (the grounds)

static u32 Now(void) { return (u32)time(NULL); }

int Croft_LureLeft(void)
{
    u32 now = Now();
    if (gCroftMore.lure >= CROFT_LURES)
        return 0;
    u32 max = gCroftLures[gCroftMore.lure].minutes * 60u;
    if (gCroftMore.lureEnd > now + max)             // the clock went back: no longer than one lure
        gCroftMore.lureEnd = now + max;
    return gCroftMore.lureEnd > now ? (int)(gCroftMore.lureEnd - now) : 0;
}

static int LureAmount(u8 kind)
{
    if (!Croft_IsGrounds() || !Croft_LureLeft() || gCroftLures[gCroftMore.lure].kind != kind)
        return 0;
    return gCroftLures[gCroftMore.lure].amount;
}

int Croft_RespawnPct(void)
{
    return (Croft_IsGrounds() && Homesteader() ? CROFT_HS_RESPAWN_PCT : 0) + LureAmount(LURE_RESPAWN);
}
int Croft_DropPct(void) { return LureAmount(LURE_DROPS); }
int Croft_ShinyMult(void) { int m = LureAmount(LURE_SHINY); return m > 1 ? m : 1; }
u32 Croft_LureCost(int lure) { return lure >= 0 && lure < CROFT_LURES ? gCroftLures[lure].mesoPerLevel * gPlayer.level : 0; }

bool Croft_BuyLure(int lure)
{
    if (lure < 0 || lure >= CROFT_LURES || !Croft_Owned() || Croft_LureLeft() || gPlayer.meso < Croft_LureCost(lure))
        return false;
    gPlayer.meso -= Croft_LureCost(lure);
    gCroftMore.lure = (u8)lure;
    gCroftMore.lureEnd = Now() + gCroftLures[lure].minutes * 60u;
    return true;
}

// ------------------------------------------------------------------ home: stations, comfort, rested EXP

bool Croft_StationBuilt(u8 station)
{
    if (!Croft_Owned())
        return false;
    for (int i = 0; i < CROFT_STATION_KINDS && i < Croft_Tier(CROFT_STATIONS); i++)
        if (gCroftStationOrder[i] == station)
            return true;
    return false;
}

int Croft_DecorAt(int slot)
{
    if (slot < 0 || slot >= CROFT_DECOR_SLOTS)
        return -1;
    return FindHash(gItemHash, ITEM_COUNT, gCroftMore.decor[slot]);
}

int Croft_Comfort(void)
{
    int c = 0;
    for (int i = 0; i < CROFT_DECOR_SLOTS; i++) {
        int it = Croft_DecorAt(i);
        if (it >= 0)
            c += gItems[it].type == ITYPE_CASH ? gCroftComfort[5] : gCroftComfort[gItems[it].rarity < 5 ? gItems[it].rarity : 4];
    }
    return c;
}

u32 Croft_RestCap(void) { return (u32)((u64)Player_ExpToNext(gPlayer.level) * CROFT_RESTED_CAP_PCT / 100); }

// (EXP "closer to WoW and Diablo style") logged off in a town rests too, as at a WoW inn: 1 % of a
// level an hour (the Croft: 4 % plus its comfort), into the same pool and cap
#define TOWN_RESTED_PCT_H 1

bool Croft_RestsInTown(void) { return !(Croft_Owned() && Croft_IsHome()) && gLevel.info && gLevel.info->town; }

u32 Croft_Rest(u32 secs)
{
    bool home = Croft_Owned() && Croft_IsHome();
    if (!home && !Croft_RestsInTown())
        return 0;
    u64 perHour = home ? (u64)Player_ExpToNext(gPlayer.level) * CROFT_RESTED_PCT_H / 100 *
                         (100 + Croft_Comfort() * CROFT_RESTED_PER_COMFORT) / 100
                       : (u64)Player_ExpToNext(gPlayer.level) * TOWN_RESTED_PCT_H / 100;
    u64 add = perHour * secs / 3600 * (100 + Companion_RestedPct()) / 100, cap = Croft_RestCap();   // + a pet's Rested EXP
    u64 now = gCroftMore.rested;
    if (now + add > cap)
        add = cap > now ? cap - now : 0;
    gCroftMore.rested = (u32)(now + add);
    return (u32)add;
}

u32 Croft_RestedBonus(u32 exp)
{
    u32 b = exp < gCroftMore.rested ? exp : gCroftMore.rested;
    gCroftMore.rested -= b;
    return b;
}

// ------------------------------------------------------------------ livestock

int Croft_StockReady(int a)
{
    if (a < 0 || a >= CROFT_STOCK_KINDS || a >= Croft_Tier(CROFT_LIVESTOCK) || !Croft_Owned())
        return 0;
    u32 now = Now(), at = gCroftMore.stockAt[a];
    if (at > now)                                   // the clock went back: from now, not "never"
        gCroftMore.stockAt[a] = at = now;
    if (!at)
        return 0;
    u32 n = (u32)((u64)(now - at) * gCroftStock[a].perDay / 86400u), cap = CROFT_STOCK_MAX_DAYS * gCroftStock[a].perDay;
    return (int)(n > cap ? cap : n);
}

int Croft_StockCollect(void)
{
    int total = 0;
    u32 now = Now();
    for (int a = 0; a < CROFT_STOCK_KINDS; a++) {
        int n = Croft_StockReady(a);
        if (!n)
            continue;
        int it = FindHash(gItemHash, ITEM_COUNT, gCroftStock[a].item);
        if (it < 0)
            continue;
        u16 left = Inv_Add((u16)it, (u16)n);
        Mail_Overflow((u16)it, left, MSRC_TRAP);
        u32 used = (u32)((u64)n * 86400u / gCroftStock[a].perDay);
        u32 at = gCroftMore.stockAt[a] + used;
        gCroftMore.stockAt[a] = (n >= CROFT_STOCK_MAX_DAYS * gCroftStock[a].perDay || at > now) ? now : at;
        total += n;
    }
    if (total) {
        Life_AddExp(LIFE_FARMING, (u32)total * CROFT_STOCK_FARM_EXP);
        Daily_On(DAILY_CROFT);
    }
    return total;
}

// ------------------------------------------------------------------ paddock errands

int Croft_ErrandSlots(void) { return Croft_Owned() ? Croft_Tier(CROFT_PADDOCK) : 0; }
bool Croft_CanForage(int trap) { return trap >= 0 && trap < TRAP_COUNT && gLife.trapCatches[trap] > 0; }

bool Croft_SendErrand(int slot, int trap, int hours)
{
    if (slot < 0 || slot >= Croft_ErrandSlots() || gCroftMore.errand[slot].trap || !Croft_CanForage(trap))
        return false;
    for (int i = 0; i < CROFT_ERRANDS; i++)
        if (gCroftMore.errand[i].trap == trap + 1)
            return false;                           // that one's already out
    gCroftMore.errand[slot] = (CroftErrand){ (u8)(trap + 1), (u8)hours, { 0, 0 }, Now() };
    return true;
}

u32 Croft_ErrandLeft(int slot)
{
    if (slot < 0 || slot >= CROFT_ERRANDS || !gCroftMore.errand[slot].trap)
        return 0;
    CroftErrand *e = &gCroftMore.errand[slot];
    u32 now = Now();
    if (e->start > now)                             // the clock went back: out from now
        e->start = now;
    u32 end = e->start + e->hours * 3600u;
    return end > now ? end - now : 0;
}

int Croft_ErrandCollect(int slot)
{
    if (slot < 0 || slot >= CROFT_ERRANDS || !gCroftMore.errand[slot].trap || Croft_ErrandLeft(slot))
        return 0;
    CroftErrand e = gCroftMore.errand[slot];
    memset(&gCroftMore.errand[slot], 0, sizeof e);
    const TrapDef *d = &gTraps[e.trap - 1];
    int n = 0;
    // its trap loot once an hour, or (the big creatures' loot is worth hours) once per its trap cooldown:
    // hours x 60 / cooldown sets, the fraction as a chance
    u32 per = d->cooldownMin > 60 ? d->cooldownMin : 60, mins = e.hours * 60u;
    u32 sets = mins / per + (Rng_Range(per) < mins % per);
    for (u32 h = 0; h < sets; h++) {
        for (int i = 0; i < d->lootCount; i++) {
            const ItemStack *st = &gTrapItems[d->lootFirst + i];
            u16 left = Inv_Add(st->item, st->count);
            Mail_Overflow(st->item, left, MSRC_TRAP);
            n += st->count;
        }
        n += Life_TrapTrophy((u8)(e.trap - 1));
    }
    static DropTally t;
    memset(&t, 0, sizeof t);
    Drops_SetTally(&t);
    Drops_SetPlay(PLAY_OFFLINE);
    for (int r = 0; r < e.hours * CROFT_ERRAND_ROLLS; r++)   // + what one of its kind would drop
        Drops_OnKill(d->species, 100);
    Drops_SetTally(NULL);
    Drops_SetPlay(PLAY_ATTENDED);
    for (int i = 0; i < t.count; i++)
        n += t.n[i];
    return n + t.other;
}

// ------------------------------------------------------------------ decor

bool Croft_DecorOk(u16 item)
{
    const ItemData *it = &gItems[item];
    return it->type == ITYPE_CASH || (it->type == ITYPE_EQUIP && it->rarity >= 2);
}

bool Croft_Place(int slot, u16 item)
{
    if (slot < 0 || slot >= CROFT_DECOR_SLOTS || gCroftMore.decor[slot] || !Croft_DecorOk(item) || !Inv_Take(item, 1))
        return false;
    gCroftMore.decor[slot] = gItemHash[item];
    return true;
}

bool Croft_Unplace(int slot)
{
    int it = Croft_DecorAt(slot);
    if (it < 0 || !Inv_HasRoomFor((u16)it))
        return false;
    Inv_Add((u16)it, 1);
    gCroftMore.decor[slot] = 0;
    return true;
}

