#include "drops.h"
#include "gearpower.h"
#include "heat.h"
#include "collect.h"
#include "companion.h"
#include "lootfilter.h"
#include "dungeon.h"
#include "level.h"
#include "wardrobe.h"
#include "worlddrop.h"
#include "quest.h"
#include "mail.h"
#include "mysterybox.h"

// any monster drops a Locked Coffer about 1 in 400 kills (per million; the drop
// rate, manual play and AFK scale it like a rare drop). docs/DROPS.md "Locked Coffers".
#define COFFER_PPM 2500

#include <stdio.h>

#include "fixed.h"
#include "inventory.h"
#include "player.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

int Drops_ListIndex(MobId species, u16 item)
{
    const MobDrops *d = &gMobDrops[species];
    for (int i = 0; i < d->listCount; i++)
        if (gMobDropList[d->listFirst + i] == item)
            return i;
    return -1;
}

void Bestiary_MarkSeen(MobId species)
{
    if (species < MOB_SPECIES_COUNT)
        gPlayer.mobSeen[species >> 3] |= BIT(species & 7);
}

bool Bestiary_Seen(MobId species)
{
    return (gPlayer.mobSeen[species >> 3] & BIT(species & 7)) || gPlayer.mobKills[species];
}

void Bestiary_MarkKnown(MobId species)
{
    if (species < MOB_SPECIES_COUNT)
        gPlayer.mobKnown[species >> 3] |= BIT(species & 7);
}

bool Bestiary_Secret(MobId species)
{
    for (int i = 0; i < QUEST_SECRET_COUNT; i++)
        if (gQuestSecrets[i].mob == species)
            return !Bestiary_Seen(species);
    return false;
}

const char *Bestiary_Name(MobId species)
{
    return species >= MOB_SPECIES_COUNT || Bestiary_Secret(species) ? "???" : gMobNames[species];
}

bool Bestiary_Known(MobId species)
{
    return species < MOB_SPECIES_COUNT && !Bestiary_Secret(species) && ((gPlayer.mobKnown[species >> 3] & BIT(species & 7)) || Bestiary_Seen(species));
}

static DropTally *sTally;            // quiet mode (offline kills): count instead of toasting
static u16 sChancePct = 100;

void Drops_SetTally(DropTally *t) { sTally = t; }

// Bad-luck protection (docs/DROPS.md): every kill whose legendary / epic / rare tier roll
// fails raises that tier's chance by DROP_PITY_STEP % (up to DROP_PITY_MAX %); a hit resets
// it. Online kills only (offline loot neither builds nor spends it). Saved.
u16 gDropPity[DROP_PITY_TIERS];

static u8 sPlay = PLAY_ATTENDED;      // who made the kill being rolled (drops.h)

void Drops_SetPlay(u8 play) { sPlay = play; }

u16 Drops_PlayPct(u8 play, bool rare)
{
    u32 v;
    switch (play) {
    case PLAY_MANUAL:     v = rare ? DROP_MANUAL_RARE_PCT : 100; break;
    case PLAY_UNATTENDED: v = DROP_UNATTENDED_ITEM_PCT; break;
    case PLAY_OFFLINE:    v = DROP_OFFLINE_ITEM_PCT; break;
    default:              v = 100; break;
    }
    if (rare)                                       // heat.h: +HEAT_LOOT_PER % a heat point
        v = v * (u32)Heat_LootPct() / 100;
    return (u16)(v > 0xFFFF ? 0xFFFF : v);
}

// rare: the world table, the legendary / epic / rare tiers and gear (the manual bonus applies to those)
// x * m / 100 as u64 maths gives it, in 32 bits when the product fits (perf: three 64-bit divides a roll,
// 154 world-table rolls a kill, were ~2 ms of every kill; a constant 32-bit divide is a multiply)
static inline u64 MulDiv100(u64 x, u32 m)
{
    if (!(x >> 32)) {
        u64 p = (u64)(u32)x * m;
        return p >> 32 ? p / 100 : (u32)p / 100u;
    }
    return x * m / 100;
}

static bool Roll(u32 ppm, bool rare)
{
    u64 scaled = MulDiv100(MulDiv100(MulDiv100(ppm, (u32)(100 + gPlayer.stats.v[STAT_DROP_RATE])), sChancePct),
                           Drops_PlayPct(sPlay, rare));
    return Rng_Range(1000000) < scaled;
}

// (perf, wave 4F) the world table's 154 rolls each did Roll's three 64-bit scalings (~0.8 ms a kill, ~5 ms
// for a map-wide ultimate). Their thresholds are worked out once for this drop rate / chance / play mode and kept;
// each roll is then the same Rng_Range(1000000) against the same number (clamped at 1000000: "always").
static u32 sWorldThr[WORLD_DROP_COUNT];
static u32 sThrRate = 0xFFFFFFFF, sThrPct, sThrPlay;
static bool WorldRoll(int i)
{
    u32 rate = (u32)(100 + gPlayer.stats.v[STAT_DROP_RATE]), play = Drops_PlayPct(sPlay, true);
    if (rate != sThrRate || sChancePct != sThrPct || play != sThrPlay) {
        sThrRate = rate, sThrPct = sChancePct, sThrPlay = play;
        for (int k = 0; k < WORLD_DROP_COUNT; k++) {
            u64 v = MulDiv100(MulDiv100(MulDiv100(gWorldDrops[k].chancePpm, rate), sChancePct), play);
            sWorldThr[k] = v > 1000000 ? 1000000 : (u32)v;
        }
    }
    return Rng_Range(1000000) < sWorldThr[i];
}

static void TallyAdd(u16 item, bool lost)
{
    DropTally *t = sTally;
    if (lost) {
        t->lost++;
        return;
    }
    for (int i = 0; i < t->count; i++)
        if (t->item[i] == item) {
            t->n[i]++;
            return;
        }
    if (t->count < DROP_TALLY_MAX) {
        t->item[t->count] = item;
        t->n[t->count++] = 1;
    } else {
        t->other++;
    }
}

// how good dropped gear's bonus lines roll (enhance.h Enh_DropRoll): 0 field, 1 a boss or a dungeon
// floor, +1 on Hard, +1 from endless depth 15 and again at 30; a world boss 2. Set around each gear roll.
static u8 sBoost;
static u8 DropBoost(bool boss)
{
    int b = boss || Dungeon_Depth() ? 1 : 0;
    if (Dungeon_Hard())
        b++;
    if (Heat_Now() >= HEAT_BOOST_AT)                // high heat: one band better
        b++;
    b += Dungeon_Depth() / 15;
    return (u8)(b > 3 ? 3 : b);
}

static void Give(MobId species, u16 item)
{
    char msg[96];
    if (!LootFilter_Keeps(item)) {             // the Bag's loot filter throws it away: never reaches the bag
        if (gLootFilter.count < 255)
            gLootFilter.count++;
        return;
    }
    if (sTally) {
        TallyAdd(item, Inv_Add(item, 1) != 0);    // offline: no bestiary "found" marks
        return;
    }
    if (!Inv_HasRoomFor(item)) {               // no room
        snprintf(msg, sizeof msg, "Bag full: %s lost", gItems[item].name);
        Ui_Toast(msg, TC_RED);
        return;
    }
    Daily_OnDrop();
    WorldDrop_ItemBoost(item, sBoost);        // pops out of the monster, flies to you: into the bag when it lands
    int k = Drops_ListIndex(species, item);    // when it arrives (the "+ item" toast came first)
    if (k >= 0)
        gPlayer.mobDropsFound[species] |= BIT(k);
    Save_RequestSoon();
}

// ------------------------------------------------------------------ gear (rewritten)
// Monsters drop gear in their level range (content/gear); bosses and dungeons also the corrupted / iconic sets.
// Before, 2.5 % of
// kills dropped a piece, 60 % of the better roll from the zone's own list (as few as one to three pieces), and two in
// three rolls looked only at the hero's class: in three hours on one field half the drops were pieces it had just given.
// Now (docs/DROPS.md "Equipment", tools/loot_sim.py):
//   - a piece about every 5-6 minutes of steady hunting, evenly spaced (Steady: the chance grows with the kills since the
//     last one), blues and up about as often as they were: the cut is whites and greens;
//   - from everything of the zone's band (a little wider for blues and up), the zone's own pieces FEATURED_X as likely,
//     never one of the last RECENT pieces, and of TRIES picks the one wanted most (Found): a set piece nobody on the
//     account has yet, then anything not found yet, then what was found least (collect.h, wardrobe.h);
//   - MINE_PCT of them from the hero's class's pieces, and the next one after MINE_AFTER in a row it can't wear;
//   - epic and legendary pieces of the fields' sets come from every field of their level (SetPiece) until found, then
//     from their own zone at the rate they always had. A boss, a chest and a monster's own table give what isn't found.
#ifndef GEAR_RATE_PCT
#define GEAR_RATE_PCT 100             // test builds may raise it
#endif
#define GEAR_PPM      15000           // a boss's gear roll (x5); a zone's set pieces (the old field roll's own)
#define GEAR_BAND     6               // gear at most this far under the monster's level, up to 1 over
#define BOSS_SET_PCT  20              // (45; 1.0.25: 20)
#define BOSS_GEAR_X   3               // a boss's gear roll (5 until 1.0.25)
#define OWN_EQUIP_PCT 60              // a monster's own table came up with an equip: this often it's there
// a dungeon's floors and boss; its chest:
// lootroom.c
#define DUN_GEAR_PCT  50              // the floors' gear, of a field's
#define DUN_BOSS_SET  5
#define DUN_BOSS_X    1
#define DUN_OWN_PCT   12
static bool InDungeon(void) { return Dungeon_Depth() != 0; }
#define MINE_PCT      25
#define MINE_AFTER    3
#define FEATURED_X    4
#define RECENT        24
#define TRIES         8
#define SET_PPM       500             // a missing epic / legendary set piece of the fields' level (its zones': 30-1,200, two 4,000 +)
#define WIDE_LO       2               // blues and up: this far under / over the band
#define WIDE_HI       3
#define STEADY_A      400             // the chance: rate x (A + B x the drops owed since the last one) per mille; 400 + 835
#define STEADY_B      835             // averages the rate itself (no run of kills past ~3x the usual)

static bool BossOnly(u16 item)        // corrupted + iconic sets: bosses and dungeons only
{
    u8 s = gItems[item].set;
    return s < SET_COUNT && (gSets[s].kind == 1 || gSets[s].kind == 2);
}

static bool GearOk(u16 item)
{
    const ItemData *it = &gItems[item];
    return it->type == ITYPE_EQUIP && !it->starter && it->stars == 0 && !it->dungeonOnly;
}

// The chance of a piece, per million kills, by the monster's level (straight lines between), and the RARITY of it
// (the rarity is rolled first): whites and greens early, more blues and the
// odd purple with the levels (per mille: white, green, blue, purple, orange). A boss or a chest rolls a better spread.
static const struct { u8 lv; u16 ppm; u16 w[5]; } kField[] = {
    {  0, 6000, { 468, 475,  54,   3,  0 } },       // ppm x0.6: equipment was
    { 20, 6600, { 400, 474, 115,  10,  1 } },       //  dropping too quickly
    { 45, 6300, { 250, 450, 260,  36,  4 } },
    { 80, 4300, { 180, 330, 410,  70, 10 } },
    { 120, 3700, { 180, 330, 410,  70, 10 } },
};
static const u16 kRarityBoss[5] = { 150, 440, 320, 80, 10 };

static u32 FieldRow(int level, int col)     // col -1: the ppm, else a rarity's weight
{
    int i = 0;
    while (i + 2 < (int)(sizeof kField / sizeof *kField) && level > kField[i + 1].lv)
        i++;
    s32 a = col < 0 ? kField[i].ppm : kField[i].w[col], b = col < 0 ? kField[i + 1].ppm : kField[i + 1].w[col];
    s32 lo = kField[i].lv, hi = kField[i + 1].lv;
    s32 l = level < lo ? lo : level > hi ? hi : level;
    return (u32)(a + (b - a) * (l - lo) / (hi - lo));
}

bool Drops_Rolls(u16 item) { return GearOk(item); }

static u16 sRecent[RECENT];           // the last pieces dropped, + 1 (0 = none)
static u8 sRecentAt, sDry;            // pieces in a row the hero's class can't wear
static u32 sOwed;                     // drops owed since the last one, per million

static bool Recent(u16 item)
{
    for (int i = 0; i < RECENT; i++)
        if (sRecent[i] == item + 1)
            return true;
    return false;
}

static void Dropped(u16 item)
{
    sRecent[sRecentAt] = item + 1;
    sRecentAt = (sRecentAt + 1) % RECENT;
}

static bool Mine(u16 item) { return (Player_ItemClassMask(item) >> gPlayer.classId) & 1; }

// per-zone loot (drops.json "zones"): the zone this kill happened in, or NULL
static const ZoneLoot *HereLoot(void)
{
    if (!gLevel.info)
        return NULL;
    const ZoneLoot *z = &gZoneLoot[gLevel.info - gLevels];
    return z->gearHi || z->extraCount ? z : NULL;
}

static bool Featured(const ZoneLoot *z, u16 item)
{
    for (int i = 0; z && i < z->gearCount; i++)
        if (gZoneGear[z->gearFirst + i] == item)
            return true;
    return false;
}

static bool SetEpic(u16 item) { return gItems[item].set < SET_COUNT && gItems[item].rarity >= RARITY_EPIC; }

// What a pick looks at: z = the zone whose own pieces count (NULL: none), mine = only the hero's class's
// (the weekly chest's choices) slots: a bit per EquipSlot the piece may fill, 0 = any; fav: slots weighted
// FAV_X times as heavily
typedef struct { int lo, hi; const ZoneLoot *z; bool mine; u32 slots, fav; } Pool;
#define FAV_X 15                        // (about half a weekly chest, where the band has that many)
#define CHEST_REACH 8

static u32 Weight(u16 i, const Pool *p, int rar)
{
    if (gItems[i].rarity != rar || !GearOk(i) || (p->mine && !Mine(i)) || BossOnly(i))
        return 0;
    if (p->slots && !((p->slots >> gItems[i].slot) & 1))
        return 0;
    u32 favX = (p->fav >> gItems[i].slot) & 1 ? FAV_X : 1;
    int lo = p->lo - (rar >= RARITY_RARE ? WIDE_LO : 0);
    int hi = p->hi + (rar >= RARITY_RARE ? WIDE_HI : 0);
    bool in = gItems[i].reqLevel >= lo && gItems[i].reqLevel <= hi, feat = p->z && Featured(p->z, i);
    if ((!in && !feat) || (feat && SetEpic(i)))     // (a zone's set pieces: SetPiece)
        return 0;
    return (feat ? FEATURED_X : 1) * favX;
}

// How little it is wanted: 0 a set piece the account hasn't found (this hero's log, the Wardrobe), 1 any other piece not
// found, then by the drops of it (what the loot filter throws away: as good as plenty)
static int Found(u16 item)
{
    if (!LootFilter_Keeps(item))
        return 2 + COLLECT_DROPS_MAX;
    if (!Collect_Has(item) && !Wardrobe_Has(item))
        return gItems[item].set < SET_COUNT ? 0 : 1;
    return 2 + Collect_Drops(item);
}

bool Drops_Missing(u16 item) { return item < ITEM_COUNT && gItems[item].type == ITYPE_EQUIP && Found(item) <= 1; }

// ------------------------------------------------------------------ (R3) bad-luck protection (drops.h)
PitySave gPity;
static bool sOwnGot;                  // this kill's own table gave a piece the account was missing
static bool PityOn(void) { return !sTally && sPlay != PLAY_UNATTENDED && sPlay != PLAY_OFFLINE; }
static const u8 kPityW[5] = { 8, 8, 4, 2, 1 };

// a field piece of [lo, hi] the account is missing (the rarer less likely, the hero's class's twice), or ITEM_NONE
static u16 MissingInScan(int lo, int hi)
{
    u32 total = 0, r = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < ITEM_COUNT; i++) {
            const ItemData *it = &gItems[i];
            if (it->reqLevel < lo || it->reqLevel > hi || !GearOk((u16)i) || BossOnly((u16)i) || Found((u16)i) > 1)
                continue;
            u32 w = kPityW[it->rarity < 5 ? it->rarity : 4] * (Mine((u16)i) ? 2 : 1);
            if (!pass)
                total += w;
            else if (r < w)
                return (u16)i;
            else
                r -= w;
        }
        if (!total)
            return ITEM_NONE;
        r = Rng_Range(total);
    }
    return ITEM_NONE;
}

// (perf) the scan asks Found of hundreds of items, and each one the 128-slot cache doesn't hold opens
// collect.bin and reads it through (1-5 ms): the whole table for the scan's length instead (Collect_Table; short of
// memory it stays the slow way)
static u16 MissingIn(int lo, int hi)
{
    bool tbl = Collect_Table(true);
    u16 r = MissingInScan(lo, hi);
    if (tbl)
        Collect_Table(false);
    return r;
}

// the recent list ends with the power, and a band
// can hold one legendary the class wears. A legendary the account has already gives way to one it is missing, up to
// FRESH_DOWN levels under the band; the hero's class's three times as likely. None missing: it stays.
#define FRESH_DOWN 10
u16 Drops_Fresh(u16 item, int lo, int hi)
{
    if (item >= ITEM_COUNT || gItems[item].rarity != RARITY_LEGENDARY || Drops_Missing(item))
        return item;
    bool tbl = Collect_Table(true);
    u32 n = 0;
    for (int i = 0; i < ITEM_COUNT; i++) {
        const ItemData *it = &gItems[i];
        if (it->rarity != RARITY_LEGENDARY || it->reqLevel < lo - FRESH_DOWN || it->reqLevel > hi + WIDE_HI || !GearOk((u16)i) ||
            BossOnly((u16)i) || it->set < SET_COUNT || Found((u16)i) > 1)
            continue;
        u32 w = Mine((u16)i) ? 3 : 1;
        n += w;
        if (Rng_Range(n) < w)
            item = (u16)i;
    }
    if (tbl)
        Collect_Table(false);
    return item;
}

static u16 FieldPity(u16 it, int lo, int hi)
{
    if (!PityOn())
        return it;
    if (Found(it) <= 1) {
        gPity.field = 0;
        return it;
    }
    u8 n = gPity.field < 255 ? (u8)(gPity.field + 1) : 255;
    gPity.field = n;
    if (n < FIELD_PITY_SURE && Rng_Range(100) >= (u32)n * FIELD_PITY_STEP)
        return it;
    u16 m = MissingIn(lo - WIDE_LO, hi + WIDE_HI);
    if (m == ITEM_NONE)
        return it;
    gPity.field = 0;
    return m;
}

// A piece of this rarity: TRIES weighted picks, the one found least often. again: the recent ones count too
static u16 PickOfRarity(const Pool *p, int rar, bool again)
{
    u32 total = 0;
    for (int i = 0; i < ITEM_COUNT; i++)
        if (gItems[i].rarity == rar && (again || !Recent((u16)i)))
            total += Weight((u16)i, p, rar);
    if (!total)
        return ITEM_NONE;
    u32 r[TRIES], at = 0;
    u16 got[TRIES];
    for (int k = 0; k < TRIES; k++) {
        r[k] = Rng_Range(total);
        got[k] = ITEM_NONE;
    }
    for (int i = 0; i < ITEM_COUNT && at < total; i++) {
        if (gItems[i].rarity != rar || (!again && Recent((u16)i)))
            continue;
        u32 w = Weight((u16)i, p, rar);
        for (int k = 0; k < TRIES; k++)
            if (w && r[k] >= at && r[k] < at + w)
                got[k] = (u16)i;
        at += w;
    }
    u16 best = got[0];
    int least = best != ITEM_NONE ? Found(best) : 0;
    for (int k = 1; k < TRIES && least; k++) {      // (never found: no need to look further)
        int f = got[k] != ITEM_NONE && got[k] != best ? Found(got[k]) : least;
        if (f < least) {
            best = got[k];
            least = f;
        }
    }
    return best;
}

static const u16 *sSpread;            // the rarity weights of this roll
static u16 PickGearIn(const Pool *p)
{
    int roll = (int)Rng_Range(1000), rar = 0;
    while (rar < 4 && roll >= sSpread[rar]) {
        roll -= sSpread[rar];
        rar++;
    }
    for (int again = 0; again < 2; again++) {         // (a recent piece only when there's nothing else)
        for (int r = rar; r >= 0; r--) {              // that rarity, else the next one down...
            u16 it = PickOfRarity(p, r, again);
            if (it != ITEM_NONE)
                return it;
        }
        for (int r = rar + 1; r < RARITY_EPIC || (again && r < 5); r++) {    // ...else up (not into the purples for that)
            u16 it = PickOfRarity(p, r, again);
            if (it != ITEM_NONE)
                return it;
        }
    }
    return ITEM_NONE;
}

// Nothing in the band (past the top of the gear: Lv 120+, the endless dungeon's deep loops): reach down to the best that
// exists rather than drop nothing. mine: the hero's class's pieces first.
static u16 PickGear(Pool p, bool mine)
{
    for (int pass = mine ? 0 : 1; pass < 2; pass++) {
        Pool q = p;
        q.mine = pass == 0;
        for (int k = 0; k < 8; k++, q.lo -= 15) {
            q.lo = q.lo < 0 ? 0 : q.lo;
            u16 it = PickGearIn(&q);
            if (it != ITEM_NONE)
                return it;
            if (!q.lo)
                break;
        }
    }
    return ITEM_NONE;
}

static void Give(MobId species, u16 item);

// The corrupted / iconic boss sets: per-piece weights, as before (their pieces are mostly epic by design); one the account
// is missing first, else not a recent one
static u16 PickBossSetScan(int lo, int hi, bool mine)
{
    static const u8 kW[5] = { 6, 3, 1, 1, 1 };
    for (int again = 0; again < 3; again++) {
        u32 total = 0, r = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < ITEM_COUNT; i++) {
                if (!GearOk((u16)i) || !BossOnly((u16)i) || gItems[i].reqLevel < lo || gItems[i].reqLevel > hi ||
                    (mine && !Mine((u16)i)) || (!again && Found((u16)i) > 1) || (again == 1 && Recent((u16)i)))
                    continue;
                u32 w = kW[gItems[i].rarity < 5 ? gItems[i].rarity : 4];
                if (!pass)
                    total += w;
                else if (r < w)
                    return (u16)i;
                else
                    r -= w;
            }
            if (!total)
                break;
            r = Rng_Range(total);
        }
    }
    return ITEM_NONE;
}

// (perf) the scan asks Found of hundreds of items, and each one the 128-slot cache doesn't hold opens
// collect.bin and reads it through (1-5 ms): the whole table for the scan's length instead (Collect_Table; short of
// memory it stays the slow way)
static u16 PickBossSet(int lo, int hi, bool mine)
{
    bool tbl = Collect_Table(true);
    u16 r = PickBossSetScan(lo, hi, mine);
    if (tbl)
        Collect_Table(false);
    return r;
}

// Set pieces of the fields' lists (epic and up). Their own zone's rate is what it always was (WoW-style
// drops: the list weighed white / green 24, blue 16, purple 2, orange 1, on 60 % of a 1.5 % roll). (a
// piece the account is missing comes from any field of its level, SET_PPM: most of them had one zone, at 0.1-0.8 an hour,
// so a set took up to 180 h there.)
#define ZONE_FEATURED_PCT 60
static const u8 kFeaturedW[5] = { 24, 24, 16, 2, 1 };

static u32 FeaturedW(u16 it) { return kFeaturedW[gItems[it].rarity < 5 ? gItems[it].rarity : 4]; }

static u32 ZoneSetPpm(const ZoneLoot *z)      // how often this zone's own set pieces come (per million kills)
{
    u32 total = 0, sets = 0;
    for (int i = 0; z && i < z->gearCount; i++) {
        u16 it = gZoneGear[z->gearFirst + i];
        total += FeaturedW(it);
        sets += SetEpic(it) ? FeaturedW(it) : 0;
    }
    return total ? (u32)((u64)GEAR_PPM * ZONE_FEATURED_PCT / 100 * sets / total) * 40 / 100 : 0;     // (1.0.25: x0.4)
}

// A field set piece of [lo, hi] the account is missing, the hero's class's twice as likely
static u16 MissingSetPieceScan(int lo, int hi)
{
    u32 total = 0, r = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < sizeof gZoneGear / sizeof *gZoneGear; i++) {
            u16 it = gZoneGear[i];
            if (!SetEpic(it) || gItems[it].reqLevel < lo || gItems[it].reqLevel > hi || Recent(it) || Found(it) > 1)
                continue;
            u32 w = FeaturedW(it) * (Mine(it) ? 2 : 1);
            if (!pass)
                total += w;
            else if (r < w)
                return it;
            else
                r -= w;
        }
        if (!total)
            return ITEM_NONE;
        r = Rng_Range(total);
    }
    return ITEM_NONE;
}

// (perf) the scan asks Found of hundreds of items, and each one the 128-slot cache doesn't hold opens
// collect.bin and reads it through (1-5 ms): the whole table for the scan's length instead (Collect_Table; short of
// memory it stays the slow way)
static u16 MissingSetPiece(int lo, int hi)
{
    bool tbl = Collect_Table(true);
    u16 r = MissingSetPieceScan(lo, hi);
    if (tbl)
        Collect_Table(false);
    return r;
}

u16 Drops_MissingSetPiece(int lo, int hi) { return MissingSetPiece(lo, hi); }

static u16 ZoneSetPiece(const ZoneLoot *z)    // one of this zone's own, 2 in 3 the hero's class's, not a recent one
{
    bool only = Rng_Range(3) < 2;
    for (int again = 0; again < 3; again++) {
        u32 total = 0, r = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < z->gearCount; i++) {
                u16 it = gZoneGear[z->gearFirst + i];
                if (!SetEpic(it) || (!again && only && !Mine(it)) || (again < 2 && Recent(it)))
                    continue;
                if (!pass)
                    total += FeaturedW(it);
                else if (r < FeaturedW(it))
                    return it;
                else
                    r -= FeaturedW(it);
            }
            if (!total)
                break;
            r = Rng_Range(total);
        }
    }
    return ITEM_NONE;
}

static u16 SetPiece(const ZoneLoot *z, int lo, int hi)
{
    u32 own = ZoneSetPpm(z), ppm = own > SET_PPM ? own : SET_PPM;
    if (!Roll(InDungeon() ? ppm * DUN_GEAR_PCT / 100 : ppm, true))
        return ITEM_NONE;
    u16 it = MissingSetPiece(lo - WIDE_LO, hi + WIDE_HI);
    return it != ITEM_NONE ? it : Rng_Range(ppm) < own ? ZoneSetPiece(z) : ITEM_NONE;
}

// Steady: a roll that grows with the kills since the last piece
static bool Steady(u32 ppm)
{
    u32 scaled = (u32)((u64)ppm * (u32)(100 + gPlayer.stats.v[STAT_DROP_RATE]) / 100 * sChancePct / 100 *
                       Drops_PlayPct(sPlay, true) / 100);
    sOwed += scaled;
    if (Rng_Range(1000000) >= (u64)scaled * (STEADY_A + (u64)STEADY_B * sOwed / 1000000) / 1000)
        return false;
    sOwed = 0;
    return true;
}

void Drops_GearRoll(MobId species, int level, bool boss)
{
    // no gear from offline progress
    if (sPlay == PLAY_OFFLINE)
        return;
    sBoost = DropBoost(boss);
    const ZoneLoot *z = HereLoot();
    if (boss && Rng_Range(100 * 100) < (u32)(InDungeon() ? DUN_BOSS_SET : BOSS_SET_PCT) * Drops_PlayPct(sPlay, true)) {   // a corrupted / iconic piece
        u16 it = Drops_BossSetPiece(level);
        if (it != ITEM_NONE)
            Give(species, it);
    }
    Pool p = { level - GEAR_BAND, level + 1, z, false };
    if (z && z->gearHi) {                           // the zone's target band (or, scaling, the player's level)
        p.lo = z->gearLo, p.hi = z->gearHi;
        if (p.lo <= 1)
            p.lo = 0;                               // (the Lv 0 pieces come with the first ones)
        if (z->flags & ZLOOT_SCALE) {
            p.lo = gPlayer.level - GEAR_BAND, p.hi = gPlayer.level + 2;
            p.z = NULL;
        }
    }
    if (boss) {
        if (Roll(GEAR_PPM * (InDungeon() ? DUN_BOSS_X : BOSS_GEAR_X), true)) {
            sSpread = kRarityBoss;
            u16 it = PickGear(p, Rng_Range(3) < 2);
            if (it != ITEM_NONE) {
                it = Drops_Fresh(it, p.lo, p.hi);
                Dropped(it);
                Give(species, it);
            }
        }
        sBoost = 0;
        return;
    }
    u16 sp = z && !(z->flags & ZLOOT_SCALE) ? SetPiece(z, p.lo, p.hi) : ITEM_NONE;
    if (sp != ITEM_NONE) {
        Dropped(sp);
        Give(species, sp);
    }
    if (!Steady(FieldRow(level, -1) * GEAR_RATE_PCT / 100 * (InDungeon() ? DUN_GEAR_PCT : 100) / 100))
        return;
    u16 w[5];
    for (int r = 0; r < 5; r++)
        w[r] = (u16)FieldRow(level, r);
    sSpread = w;
    u16 it = PickGear(p, sDry >= MINE_AFTER || Rng_Range(100) < MINE_PCT);
    sSpread = kRarityBoss;
    if (it == ITEM_NONE)
        return;
    it = Drops_Fresh(FieldPity(it, p.lo, p.hi), p.lo, p.hi);    // (R3)
    Dropped(it);
    sDry = Mine(it) ? 0 : sDry < 255 ? sDry + 1 : 255;
    Give(species, it);
    sBoost = 0;
}

// a world boss (worldboss.c): one piece of its zone's gear for sure, at a boss's rarity spread, and its
// own zone-exclusive piece (content/gear/world_bosses.json) when `exclusive` rolled. Right after Drops_GearRoll.
void Drops_WorldBoss(MobId species, int level, u16 exclusive)
{
    const ZoneLoot *z = HereLoot();
    sBoost = 2;
    Pool p = { level - GEAR_BAND, level + 1, z, false };
    if (z && z->gearHi && !(z->flags & ZLOOT_SCALE)) {
        p.lo = z->gearLo <= 1 ? 0 : z->gearLo;
        p.hi = z->gearHi;
    }
    sSpread = kRarityBoss;
    u16 it = PickGear(p, Rng_Range(3) < 2);
    if (it != ITEM_NONE) {
        Dropped(it);
        Give(species, it);
    }
    if (exclusive != ITEM_NONE && exclusive < ITEM_COUNT)
        Give(species, exclusive);
    sBoost = 0;
}

// (Lv 70 set pieces at Lv 93-97 "Depends if the stats on the 70 pieces are like secondary stats
// like meso or item drops, if not they should probably have higher level tier drops") a corrupted / iconic piece
// within 15 levels, 2 in 3 your class's; none that close (the sets stop at 70 until the Lv 110 iconics): a piece of
// the hero's own band at the treasure rooms' rarity spread. Only past the top of all gear does it reach down.
u16 Drops_BossSetPiece(int level)
{
    int lo = level - 15 < 0 ? 0 : level - 15;
    u16 it = Rng_Range(3) < 2 ? PickBossSet(lo, level + 5, true) : ITEM_NONE;
    if (it == ITEM_NONE)
        it = PickBossSet(lo, level + 5, false);
    if (it != ITEM_NONE)
        Dropped(it);
    return it != ITEM_NONE ? it : Drops_PickGear(level - GEAR_BAND, level + 1);
}
u16 Drops_PickGear(int lo, int hi)                  // treasure rooms: the better rarity spread
{
    sSpread = kRarityBoss;
    u16 it = PickGear((Pool){ lo < 0 ? 0 : lo, hi, NULL, false }, Rng_Range(3) < 2);
    if (it != ITEM_NONE)
        Dropped(it);
    return it;
}

// a Hard dungeon chest / the weekly chest: the treasure-room spread with the rarities under `floor` folded into
// the floor (it still steps down when the band has nothing of that rarity)
u16 Drops_PickGearFloor(int lo, int hi, u8 floor) { return Drops_PickGearFloorIn(lo, hi, floor, 0, 0); }

u16 Drops_PickGearFloorIn(int lo, int hi, u8 floor, u32 slots, u32 fav)
{
    static u16 w[5];
    int moved = 0;
    for (int r = 0; r < 5; r++) {
        w[r] = r < floor ? 0 : kRarityBoss[r];
        if (r < floor)
            moved += kRarityBoss[r];
    }
    if (floor < 5)
        w[floor] = (u16)(w[floor] + moved);
    sSpread = w;
    u16 it = ITEM_NONE;
    if (slots) {
        // the weekly chest.
        // pieces the hero can wear, at the floor where it can be had: in the band,
        // then reaching up to CHEST_REACH levels further down; only then one under the floor (still wearable); a piece
        // of another class only when the hero's class has nothing of the kinds ticked at all
        for (int reach = 0; reach <= CHEST_REACH && (it == ITEM_NONE || gItems[it].rarity < floor); reach += CHEST_REACH) {
            Pool q = { lo - reach < 0 ? 0 : lo - reach, hi, NULL, true, slots, fav };
            u16 a = PickGearIn(&q);
            if (a != ITEM_NONE && (it == ITEM_NONE || gItems[a].rarity > gItems[it].rarity))
                it = a;
        }
        if (it == ITEM_NONE) {
            Pool q = { lo < 0 ? 0 : lo, hi, NULL, false, slots, fav };
            it = PickGearIn(&q);
        }
    }
    if (it == ITEM_NONE)                            // nothing of those kinds in the band: any piece (reaching down)
        it = PickGear((Pool){ lo < 0 ? 0 : lo, hi, NULL, false, 0, 0 }, Rng_Range(3) < 2);
    sSpread = kRarityBoss;
    if (it != ITEM_NONE && !slots)                  // (the weekly chest keeps to the kinds ticked)
        it = Drops_Fresh(it, lo, hi);
    if (it != ITEM_NONE)
        Dropped(it);
    return it;
}

void Drops_Extra(MobId species, u16 item) { Give(species, item); }

void Drops_OnKill(MobId species, u16 chancePct)
{
    sChancePct = chancePct;
    sOwnGot = false;
    Bestiary_MarkSeen(species);
    for (int i = 0; i < WORLD_DROP_COUNT; i++)          // 1. world table, independent rolls
        if (WorldRoll(i))
            Give(species, gWorldDrops[i].item);
    const ZoneLoot *z = HereLoot();                     // 1b. this zone's extras (potions, scrolls, local materials)
    for (int i = 0; z && i < z->extraCount; i++)
        if (Roll(gZoneExtras[z->extraFirst + i].chancePpm, true))
            Give(species, gZoneExtras[z->extraFirst + i].item);
    if (Roll((u32)Pw_Plus(PWX_COFFER, COFFER_PPM), true)) {                       // 1c. a Locked Coffer, its tier by the monster's
        int lv = gMobStats[species].level;              //     level (mysterybox.h; opened with Lockpicking)
        u16 cf = Coffer_OfTier(lv >= 80 ? 3 : lv >= 40 ? 2 : 1);
        if (cf != ITEM_NONE)
            Give(species, cf);
    }
    const MobDrops *d = &gMobDrops[species];
    for (int t = 0; t < 5; t++) {                       // 2. tier cascade: first success wins
        const DropTier *tier = &d->tier[t];
        if (!tier->count)
            continue;
        u16 egg = gDropEntries[tier->first].item;       // a pet's egg (a tier of its
        if (gItems[egg].type == ITYPE_USE && Companion_ByEgg(egg) >= 0) {   // own): its own roll, no bad-luck
            if (Companion_EggWanted(egg) && Roll(tier->chancePpm, true))    // counter, and the cascade goes on.
                Give(species, egg);                     // Only while the pet isn't yours (nor its egg in the bag).
            continue;
        }
        // bad-luck protection: online kills by you or attended auto-hunt (unattended / offline: neither builds
        // nor spends it)
        bool pity = t < DROP_PITY_TIERS && !sTally && sPlay != PLAY_UNATTENDED && sPlay != PLAY_OFFLINE;
        u32 ppm = pity ? tier->chancePpm * (100u + gDropPity[t]) / 100 : tier->chancePpm;
        if (!Roll(ppm, t < DROP_PITY_TIERS)) {
            if (pity && gDropPity[t] < DROP_PITY_MAX)
                gDropPity[t] = gDropPity[t] + DROP_PITY_STEP > DROP_PITY_MAX ? DROP_PITY_MAX : gDropPity[t] + DROP_PITY_STEP;
            continue;
        }
        if (pity)
            gDropPity[t] = 0;
        u32 total = 0;
        for (int i = 0; i < tier->count; i++)
            total += gDropEntries[tier->first + i].weight;
        u32 r = Rng_Range(total);
        for (int i = 0; i < tier->count; i++) {
            const DropEntry *e = &gDropEntries[tier->first + i];
            if (r < e->weight) {
                u16 it = e->item;
                if (gItems[it].type == ITYPE_EQUIP && !Drops_Missing(it)) {     // an equip of the tier the
                    u32 n = 0;                                                  // account is missing comes first
                    for (int j = 0; j < tier->count; j++) {
                        u16 o = gDropEntries[tier->first + j].item;
                        if (Drops_Missing(o) && Rng_Range(++n) == 0)
                            it = o;
                    }
                }
                if (gItems[it].type != ITYPE_EQUIP || Rng_Range(100) < (InDungeon() ? DUN_OWN_PCT : OWN_EQUIP_PCT)) {
                    if (gItems[it].type == ITYPE_EQUIP && Drops_Missing(it))
                        sOwnGot = true;
                    Give(species, it);
                }
                break;
            }
            r -= e->weight;
        }
        break;
    }
    for (int i = 0; i < d->alwaysCount; i++)            // 3. always drops (offline: only chancePct % of the time)
        if (chancePct >= 100 || (u16)Rng_Range(100) < chancePct)
            Give(species, gDropAlways[d->alwaysFirst + i]);
}

// (R3) a boss's own pieces: a missing one comes BOSS_PITY_STEP % likelier each kill, for sure at the
// BOSS_PITY_SURE-th. A slot per boss (the most recent BOSS_PITY_SLOTS bosses hunted).
void Drops_Talismans(u32 n, const char *why)
{
    u16 left = Inv_Add(ITEM_BARROW_TALISMAN, (u16)n);
    if (left)
        Mail_Overflow(ITEM_BARROW_TALISMAN, left, MSRC_DUNGEON);   // the Maple Post keeps what didn't fit
    Collect_Drop(ITEM_BARROW_TALISMAN);
    char b[48];
    snprintf(b, sizeof b, "%sBarrow Talisman x%lu", why, (unsigned long)n);
    Ui_Toast(b, TC_EPIC);
    Save_RequestSoon();
}

void Drops_Endless(MobId species, bool boss)
{
    const LevelInfo *li = gLevel.info;
    if (sTally || sPlay == PLAY_OFFLINE || !li || li->dungeon >= DUNGEON_COUNT || !gDungeons[li->dungeon].endless)
        return;
    u32 depth = Dungeon_Depth() ? Dungeon_Depth() : 1;
    if (boss) {
        u32 n = ENDLESS_TAL_BOSS + depth / ENDLESS_TAL_BOSS_DEPTH;
        if (n > ENDLESS_TAL_BOSS_MAX)
            n = ENDLESS_TAL_BOSS_MAX;
        Drops_Talismans(n, "");
        return;
    }
    if (Rng_Range(1000) >= ENDLESS_TAL_PM)
        return;
    u32 n = 1 + (depth - 1) / ENDLESS_TAL_DEPTH;
    for (u32 i = 0; i < n && i < ENDLESS_TAL_MAX; i++)
        Give(species, ITEM_BARROW_TALISMAN);          // each flies out of the monster into the bag
}

void Drops_BossPity(MobId species)
{
    if (!PityOn() || species >= MOB_SPECIES_COUNT)
        return;
    const MobDrops *d = &gMobDrops[species];
    u16 pick = ITEM_NONE;
    u32 n = 0;
    for (int t = 0; t < 5; t++)
        for (int i = 0; i < d->tier[t].count; i++) {
            u16 it = gDropEntries[d->tier[t].first + i].item;
            if (gItems[it].type == ITYPE_EQUIP && Drops_Missing(it) && LootFilter_Keeps(it) && Rng_Range(++n) == 0)
                pick = it;
        }
    int s = -1, low = -1;
    for (int i = 0; i < BOSS_PITY_SLOTS; i++) {
        BossPity *b = &gPity.boss[i];
        if (b->kills && b->species == species) {
            s = i;
            break;
        }
        if (low < 0 || b->kills < gPity.boss[low].kills)
            low = i;
    }
    if (!n || sOwnGot) {                            // nothing missing, or this kill gave one: start over
        if (s >= 0)
            gPity.boss[s].kills = 0;
        return;
    }
    if (s < 0) {
        s = low;
        gPity.boss[s].species = species;
        gPity.boss[s].kills = 0;
    }
    BossPity *b = &gPity.boss[s];
    if (b->kills < 255)
        b->kills++;
    if (b->kills < BOSS_PITY_SURE && Rng_Range(100) >= (u32)b->kills * BOSS_PITY_STEP)
        return;
    b->kills = 0;
    Give(species, pick);
}
