// Festivals: the shared spine and the task kinds (festival.h).
#include "festival.h"
#include <stdio.h>
#include <string.h>

#include "areatitle.h"
#include "calendar.h"
#include "event.h"
#include "eventgame.h"
#include "feel.h"
#include "fx.h"
#include "npc.h"
#include "onramp.h"
#include "mob.h"
#include "achieve.h"
#include "fixed.h"
#include "gfx.h"
#include "inventory.h"
#include "level.h"
#include "mail.h"
#include "testmode.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "sfx.h"
#include "shop.h"
#include "text.h"
#include "ui_common.h"
#include "world.h"
#include "gen/assets.h"
#include "gen/tables.h"

FestivalSave gFest;
FestLifeSave gFestLife;                 // lifetime counts for the festival feats (save v72)

#define HERE_MAX 2                      // festival monsters loaded on one map (sprite slots are few)

static s16 sCur = -2;                   // Festival_Current cache (-2: look again)
static u32 sCurAt;                      // ... as of this second
static MobId sHere[HERE_MAX];           // this map's festival monsters
static u8 sHereN;
static MobId sBossSpecies = MOB_NONE;
static s8 sBossSlot = -1;
static u16 sBossTicks;
static bool sBossHere;                  // today's boss zone is this map
static u32 sRushArmed;                  // armed until (DS-clock seconds; 0 = not)
static u32 sRushFrames;                 // frames left in the Gauntlet running here (0 = none)
static u16 sRushStartIn;                // frames until it starts here
static u16 sRushScore;
static MobId sCostume = MOB_NONE;      // a costume worn (runtime: a reload takes it off)
static u32 sCostumeUntil;
static u32 sRelayUntil;                 // the flame you are carrying burns out at (DS-clock seconds; 0 = none)
static u8 sRelayChain;
static s16 sRelayLast = -1;             // the placement it was last lit at
static u32 sTokenItem = 0xFFFFFFFF;     // resolved hashes (per festival, on change)
static s16 sTokenFest = -1;

static u32 Hash32(u32 x)
{
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static int FindHash(const u32 *table, int n, u32 h)
{
    for (int i = 0; h && i < n; i++)
        if (table[i] == h)
            return i;
    return -1;
}

static u16 ItemOf(u32 h) { int i = FindHash(gItemHash, ITEM_COUNT, h); return i < 0 ? ITEM_NONE : (u16)i; }
static MobId MobOf(u32 h) { int i = FindHash(gMobHash, MOB_SPECIES_COUNT, h); return i < 0 ? MOB_NONE : (MobId)i; }
static u32 Today(void) { return Event_Now() / 86400u; }

static void Give(u16 item, u16 n)
{
    if (item != ITEM_NONE && n)
        Mail_Overflow(item, Inv_Add(item, n), MSRC_PRIZE);    // no room: kept at the mailbox
}

// ------------------------------------------------------------------ which festival

// the running festival's own-mechanic count (FestSig): add, or keep the best
static void Life(u8 sig, u32 v, bool best)
{
    int f = Festival_Current();
    if (f < 0 || f >= FEST_LIFE || gFestivals[f].sig != sig)
        return;
    u32 n = best ? (v > gFestLife.sig[f] ? v : gFestLife.sig[f]) : gFestLife.sig[f] + v;
    gFestLife.sig[f] = (u16)(n > 0xFFFF ? 0xFFFF : n);
}

int Festival_Current(void)
{
    u32 now = Event_Now();
    if (sCur != -2 && sCurAt == now)
        return sCur;
    sCurAt = now;
    sCur = -1;
    if (!strcmp(gTest.season, "none"))                          // (test mode: no festival, whatever the date)
        return sCur;
    for (int f = 0; f < FESTIVAL_COUNT && sCur < 0; f++)       // test mode's season= first (the calendar's too)
        if (gTest.season[0] && gEvents[gFestivals[f].event].key && !strcmp(gEvents[gFestivals[f].event].key, gTest.season))
            sCur = (s16)f;
    for (int f = 0; f < FESTIVAL_COUNT && sCur < 0; f++)
        if (Event_Active(gFestivals[f].event))
            sCur = (s16)f;
    return sCur;
}

const FestivalDef *Festival_Def(void) { int f = Festival_Current(); return f < 0 ? NULL : &gFestivals[f]; }

u16 Festival_Token(void)
{
    int f = Festival_Current();
    if (f < 0)
        return ITEM_NONE;
    if (sTokenFest != f) {
        sTokenFest = (s16)f;
        sTokenItem = ItemOf(gFestivals[f].token);
    }
    return (u16)sTokenItem;
}

int Festival_Next(u32 *secs)
{
    u32 now = Event_Now(), best = 0xFFFFFFFF;
    int pick = -1;
    for (int f = 0; f < FESTIVAL_COUNT; f++) {
        u32 s, e;
        if (!Event_Window(gFestivals[f].event, now, &s, &e))
            continue;
        // the window that started last; the next one starts a year on (a dated event: ~365 days)
        u32 next = s > now ? s : s + 365u * 86400u;
        if (next < now)
            next += 365u * 86400u;
        if (next - now < best) {
            best = next - now;
            pick = f;
        }
    }
    if (secs)
        *secs = pick >= 0 ? best : 0;
    return pick;
}

u32 Festival_SecsLeft(void)
{
    const FestivalDef *d = Festival_Def();
    u32 s, e, now = Event_Now();
    return d && Event_Window(d->event, now, &s, &e) && now < e ? e - now : 0;
}

// The save's counters belong to the window running now (a new one: fresh) and today (a new day: fresh dailies)
static void Roll(void)
{
    int f = Festival_Current();
    if (f < 0)
        return;
    u32 s, e;
    if (!Event_Window(gFestivals[f].event, Event_Now(), &s, &e))
        s = 1;                                      // (test mode's forced season: one window for good)
    if (gFest.window != s || gFest.fest != f + 1) {
        memset(&gFest, 0, sizeof gFest);
        gFest.window = s;
        gFest.fest = (u8)(f + 1);
        gFest.day = Today();
        Save_RequestSoon();
    }
    const FestivalDef *fd = &gFestivals[f];
    if (fd->dayOne[0] && !gFest.dayOneSent) {     // the Anniversary's day-one gift
        u16 items[2], counts[2];
        int n = 0;
        for (int k = 0; k < 2; k++)
            if (ItemOf(fd->dayOne[k]) != ITEM_NONE) {
                items[n] = ItemOf(fd->dayOne[k]);
                counts[n++] = fd->dayOneN[k];
            }
        if (Mail_Send(MAIL_CARD, (u16)(f << 8), items, counts, n, 0)) {
            gFest.dayOneSent = 1;
            Save_RequestSoon();
        }
    }
    if (gFest.day != Today()) {
        gFest.day = Today();
        gFest.tasksDone = 0;
        gFest.dayFlags = 0;
        gFest.relayBest = 0;
        gFest.kills = 0;
        gFest.rushBest = 0;
        gFest.rushPaid = 0;
        gFest.objBits = 0;
        gFest.handin = 0;
        gFest.sideKills = 0;
        gFest.gameBest = 0;
        gFest.crowBest = 0;
        gFest.cropFed = 0;
        gFest.pranks = 0;
        Save_RequestSoon();
    }
}

// ------------------------------------------------------------------ the community meter

u32 Festival_Meter(int *tier)
{
    const FestivalDef *d = Festival_Def();
    if (tier)
        *tier = 0;
    if (!d || !d->meterName)
        return 0;
    Roll();
    u32 now = Event_Now(), hours = gFest.window && now > gFest.window ? (now - gFest.window) / 3600u : 0, n = 0;
    for (u32 day = 0; day * 24 < hours; day++) {     // each day its swing (75-125 %), less at night
        u32 h = hours - day * 24 > 24 ? 24 : hours - day * 24;
        u32 mood = 75 + Hash32(gFest.window ^ (day * 2654435761u)) % 51;
        n += d->meterPerHour * h * mood / 100;
    }
    n += gFest.contrib * (d->meterMult ? d->meterMult : 1);
    if (tier)
        for (int k = 0; k < d->tierCount; k++)
            if (n >= d->tiers[k].at)
                *tier = k + 1;
    return n;
}

static void Contribute(u8 how, u32 n)
{
    const FestivalDef *d = Festival_Def();
    if (d && d->meterName && d->meterHow == how)
        gFest.contrib += n;
}

void Festival_AddMods(StatBlock *s)
{
    const FestivalDef *d = Festival_Def();
    int tier;
    if (!d || !d->meterName)
        return;
    Festival_Meter(&tier);
    for (int k = 0; k < tier; k++)
        Stats_Add(s, d->tiers[k].mods, d->tiers[k].modCount);
}

static void MeterGifts(void)
{
    const FestivalDef *d = Festival_Def();
    int tier;
    if (!d || !d->meterName)
        return;
    Festival_Meter(&tier);
    for (int k = 0; k < tier; k++) {
        if (gFest.tiersGifted & (1u << k))
            continue;
        gFest.tiersGifted |= (u8)(1u << k);
        u16 it = ItemOf(d->tiers[k].gift), n = d->tiers[k].giftN;
        Mail_Send(MAIL_FESTIVAL, (u16)((Festival_Current() << 4) | k), it != ITEM_NONE ? &it : NULL,
                  it != ITEM_NONE ? &n : NULL, it != ITEM_NONE ? 1 : 0, 0);
        if (!Onramp_Told(ONRAMP_FESTIVAL)) {                            // a new hero: the gifts wait in the
            Player_RecalcStats();                                       // post without a word over the first quest (as the
            Save_RequestSoon();                                         // daily's toast); told at Lv 7 (onramp.c)
            continue;
        }
        char b[56];
        snprintf(b, sizeof b, "%s: tier %d! %s", d->meterName, k + 1, d->tiers[k].perk ? d->tiers[k].perk : "");
        Ui_Toast(b, TC_GOLD);
        Player_RecalcStats();
        Save_RequestSoon();
    }
}

// ------------------------------------------------------------------ the clock

static int sLastTier = -1;

void Festival_Tick(void)
{
    int f = Festival_Current();
    if (f < 0) {
        sRushArmed = 0;
        sRelayUntil = 0;
        return;
    }
    Roll();
    MeterGifts();
    int tier;                                       // the perks change as tiers pass (the town's share alone)
    Festival_Meter(&tier);
    if (tier != sLastTier) {
        sLastTier = tier;
        Player_RecalcStats();
    }
    u32 now = Event_Now();
    if (sRushArmed && now >= sRushArmed && !sRushFrames && !sRushStartIn) {
        sRushArmed = 0;
        Ui_Toast("The Gauntlet pass lapsed", TC_MUTED);
    }
    if (sRelayUntil) {
        u32 left = sRelayUntil > now ? sRelayUntil - now : 0;
        if (!left) {
            char b[40];
            snprintf(b, sizeof b, "The flame went out (%u lit)", sRelayChain);
            Ui_Toast(b, TC_MUTED);
            sRelayUntil = 0;
            sRelayChain = 0;
            sRelayLast = -1;
        } else if (left == 30 || left == 10 || left == 5) {
            char b[40];
            snprintf(b, sizeof b, "Flame: %lus left", (unsigned long)left);
            Ui_Toast(b, left <= 10 ? TC_RED : TC_GOLD);
        }
    }
}

// ------------------------------------------------------------------ festival monsters

static bool FieldHere(void)
{
    const LevelInfo *li = gLevel.info;
    return li && !li->town && !li->safe && li->dungeon == 0xFF && li->kind == ZKIND_FIELD;
}

// Which festival monsters a map may get: Pie vs Cake the joined side's (both sides' while you haven't joined), in an
// order picked by the zone so each field has its own regulars; Festival_OnMapChange keeps the first HERE_MAX that fit
// (it used to take the first two and drop them when too big, so small-monster fields got none)
#define PICK_MAX 16
static u8 PickHere(const FestivalDef *d, MobId *out)
{
    int from = 0, to = d->mobCount;
    if (d->sideSplit && PieCake_Joined()) {
        if (gEventGame.pcSide == PC_PIE)
            to = d->sideSplit;
        else
            from = d->sideSplit;
    }
    int span = to - from;
    if (span <= 0)
        return 0;
    u32 h = Hash32(gLevel.info->zone * 7919u + gFest.window);
    u8 n = 0;
    for (int k = 0; k < span && n < PICK_MAX; k++) {
        MobId s = MobOf(d->mobs[from + (h + (u32)k) % (u32)span]);
        bool dup = false;
        for (u8 j = 0; j < n; j++)
            dup |= out[j] == s;
        if (s != MOB_NONE && !dup)
            out[n++] = s;
    }
    return n;
}

void Festival_Respawn(Mob *m)
{
    if (!sHereN || !FieldHere())
        return;
    const FestivalDef *d = Festival_Def();
    if (!d)
        return;
    bool rush = sRushFrames > 0;
    if (!rush && !gTest.festMobs && Rng_Range(100) >= d->mobPct)
        return;
    MobId s = sHere[Rng_Range(sHereN)];
    if (!Gfx_Mob(s))
        return;
    m->festHome = (MobId)(m->species + 1);
    m->species = s;
}

static bool IsFestMob(const FestivalDef *d, MobId s, int *side)
{
    for (int k = 0; k < d->mobCount; k++)
        if (MobOf(d->mobs[k]) == s) {
            if (side)
                *side = !d->sideSplit ? PC_NONE : k < d->sideSplit ? PC_PIE : PC_CAKE;
            return true;
        }
    return false;
}

// ------------------------------------------------------------------ the boss of the day

u16 Festival_BossZone(void)
{
    const FestivalDef *d = Festival_Def();
    if (!d || !d->boss || !d->bossZoneCount)
        return 0;
    // today's pick among the zones whose band is near your level (WoW's holiday bosses come to you), else the nearest
    static u16 sDay, sZone;
    static s16 sFest = -1;
    static u8 sLv;
    if (sDay == Today() && sFest == Festival_Current() && sLv == gPlayer.level)
        return sZone;
    u16 near[32];
    int n = 0, best = -1, bestGap = 999;
    for (int k = 0; k < d->bossZoneCount; k++) {
        const LevelInfo *li = NULL;
        for (int i = 0; i < LEVEL_COUNT && !li; i++)
            if (gLevels[i].zone == d->bossZones[k] && gLevels[i].wx >= 0)
                li = &gLevels[i];
        if (!li)
            continue;
        int lo = li->mobLvMin, hi = li->mobLvMax, lv = gPlayer.level;
        int gap = lv < lo ? lo - lv : lv > hi ? lv - hi : 0;
        if (gap <= 8 && n < 32)
            near[n++] = d->bossZones[k];
        if (gap < bestGap) {
            bestGap = gap;
            best = k;
        }
    }
    sDay = (u16)Today();
    sFest = (s16)Festival_Current();
    sLv = (u8)gPlayer.level;
    sZone = n ? near[Hash32(Today() * 2654435761u ^ d->boss) % (u32)n] : best >= 0 ? d->bossZones[best] : 0;
    return sZone;
}

// The festival whose boss is up today: the running one, or (a throwback festival) the day's pick of the year's
// festival bosses, its own first
static const FestivalDef *TodaysBoss(void)
{
    const FestivalDef *d = Festival_Def();
    if (!d || !d->boss || !d->throwback)
        return d;
    const FestivalDef *list[FESTIVAL_COUNT + 1];
    int n = 0;
    list[n++] = d;
    for (int i = 0; i < FESTIVAL_COUNT; i++)
        if (&gFestivals[i] != d && gFestivals[i].boss)
            list[n++] = &gFestivals[i];
    return list[Today() % (u32)n];
}

const char *Festival_BossName(void)
{
    const FestivalDef *b = TodaysBoss();
    return b && b->boss ? b->bossName : NULL;
}

// The sprite cell a loaded species streams through (bytes a frame); the map's own biggest bounds what a festival
// monster may use here (pack_assets sized the map's sprite VRAM for that: a bigger one could run it out)
static u32 Cell(MobId s) { const MobGfx *g = Gfx_Mob(s); return g ? g->hdr.frameBytes : 0xFFFFFFFF; }

static u32 Biggest(void)
{
    u32 b = 0;
    for (u32 i = 0; gLevel.hdr && i < gLevel.hdr->speciesCount && i < 8; i++) {
        u32 c = Cell(gLevel.hdr->species[i]);
        if (c != 0xFFFFFFFF && c > b)
            b = c;
    }
    return b;
}

void Festival_OnMapChange(void)
{
    if (Festival_Costume() != MOB_NONE && !Gfx_AddMob(sCostume))
        sCostume = MOB_NONE;                        // no sprite room on this map: it comes off
    sHereN = 0;
    sBossSlot = -1;
    sBossTicks = 0;
    sBossHere = false;
    if (sRushFrames) {                              // walked out of a running Gauntlet: it ends with the score so far
        sRushFrames = 1;
    }
    const FestivalDef *d = Festival_Def();
    if (!d || !FieldHere())
        return;
    Roll();
    MobId want[PICK_MAX];
    u8 n = PickHere(d, want);
    u32 cell = Biggest();
    for (u8 i = 0; i < n && sHereN < HERE_MAX; i++)
        if (Gfx_AddMob(want[i])) {
            if (Cell(want[i]) <= cell)
                sHere[sHereN++] = want[i];
            else
                Gfx_DropMob(want[i]);               // bigger than this map's sprite budget allows: the next one
        }
    if (sRushArmed && !sHereN)                      // armed, but no carnival monster fits this field
        Ui_Toast("No Gauntlet in this field", TC_MUTED);
    sBossSpecies = d->boss ? MobOf(TodaysBoss()->boss) : MOB_NONE;
    // (the boss's zones are checked at pack time: pack_assets counts its sprite in their budget)
    sBossHere = sBossSpecies != MOB_NONE && Festival_BossZone() == gLevel.info->zone && !(gFest.dayFlags & FDAY_BOSS);
    if (sRushArmed && sHereN) {                     // the Gauntlet starts here, after the area title
        sRushArmed = 0;
        sRushStartIn = 150;
    }
}

static void RushEnd(void)
{
    const FestivalDef *d = Festival_Def();
    sRushFrames = 0;
    if (!d)
        return;
    int tier = Festival_RushTierOf(sRushScore);
    if (sRushScore > gFest.rushBest)
        gFest.rushBest = sRushScore;
    Life(FSIG_RUSH, sRushScore, true);
    u16 pay = 0;
    for (int k = 0; k < tier; k++)
        if (!(gFest.rushPaid & (1u << k))) {
            gFest.rushPaid |= (u8)(1u << k);
            pay += d->rushPay[k];
        }
    u16 tok = Festival_Token();
    if (pay && tok != ITEM_NONE) {
        Give(tok, pay);
        gFest.earned += pay;
        Contribute(FMETER_TOKENS, pay);
    }
    char b[56];
    if (tier)
        snprintf(b, sizeof b, "Gauntlet: %u down, tier %d%s", sRushScore, tier, pay ? "!" : " (paid today)");
    else
        snprintf(b, sizeof b, "Gauntlet: %u down", sRushScore);
    AreaTitle_Warn(b, "Time!");
    if (pay) {
        snprintf(b, sizeof b, "+%u %s", pay, gItems[tok].name);
        Ui_Toast(b, TC_GOLD);
    }
    Save_RequestSoon();
}

void Festival_Update(void)
{
    if (sRushStartIn && --sRushStartIn == 0) {
        sRushFrames = RUSH_SECS * 60;
        sRushScore = 0;
        for (u32 i = 0; i < gMobCount; i++) {       // the field clears; the carnival pours in
            Mob *m = &gMobs[i];
            if (!m->boss && !m->lured && !m->add && !m->world && !m->festBoss && !m->festHome && m->state < MS_DIE)
                Mobs_Dismiss((int)i);
        }
        AreaTitle_Warn("The Gauntlet!", "Uriyarus' Carnival");
        Feel_Shake(4, 30);
    }
    if (sRushFrames) {
        for (u32 i = 0; i < gMobCount; i++) {       // they come back fast
            Mob *m = &gMobs[i];
            if (m->state == MS_DEAD && !m->boss && !m->lured && !m->add && !m->festBoss && m->timer > 40)
                m->timer = 40;
        }
        if (sRushFrames % 600 == 0 && sRushFrames != RUSH_SECS * 60) {
            char b[48];
            snprintf(b, sizeof b, "Gauntlet: %lus \x81 %u down", (unsigned long)(sRushFrames / 60), sRushScore);
            Ui_Toast(b, TC_GOLD);
        }
        if (--sRushFrames == 0)
            RushEnd();
    }
    if (sBossHere) {
        Mob *m = sBossSlot >= 0 && (u32)sBossSlot < gMobCount && gMobs[sBossSlot].festBoss ? &gMobs[sBossSlot] : NULL;
        if (!m && sBossSlot >= 0)
            sBossSlot = -1;
        if (sBossSlot < 0 && !(gFest.dayFlags & FDAY_BOSS) && ++sBossTicks >= 180) {
            const LevelInfo *li = gLevel.info;
            u8 lv = (u8)((li->mobLvMax ? li->mobLvMax : gMobStats[sBossSpecies].level) + 2);
            if (Mobs_LoadArt(sBossSpecies))
                sBossSlot = (s8)Mobs_SpawnFestBoss(sBossSpecies, lv);
            if (sBossSlot >= 0) {
                AreaTitle_Warn(Festival_BossName(), "Festival Boss");
                Feel_Shake(6, 40);
            } else {
                sBossTicks = 0;                     // no slot now: try again in a while
            }
        } else if (m && m->state < MS_DIE) {
            s32 dx = abs_s32(FX_INT(m->body.x) - FX_INT(gPlayer.body.x));
            s32 dy = abs_s32(FX_INT(m->body.y) - FX_INT(gPlayer.body.y));
            if (dx < 180 && dy < 100 && m->aggro < 60)
                m->aggro = 60;
        }
    }
}

// ------------------------------------------------------------------ kills

void Festival_OnKill(const Mob *m)
{
    const FestivalDef *d = Festival_Def();
    if (!d)
        return;
    Roll();
    if (m->festBoss) {
        int f = Festival_Current();
        if (f >= 0 && f < FEST_LIFE && !(gFest.dayFlags & FDAY_BOSS) && gFestLife.boss[f] < 255)
            gFestLife.boss[f]++;
        gFest.dayFlags |= FDAY_BOSS;
        sBossHere = false;
        Contribute(FMETER_KILLS, 25);
        char b[48];
        snprintf(b, sizeof b, "%s is beaten!", Festival_BossName());
        Ui_Toast(b, TC_GOLD);
        Save_RequestSoon();
        return;
    }
    int side = PC_NONE;
    if (!m->festHome || !IsFestMob(d, m->species, &side))
        return;
    if (gFest.kills < 0xFFFF)
        gFest.kills++;
    Contribute(FMETER_KILLS, 1);
    if (side != PC_NONE && PieCake_Joined() && side == gEventGame.pcSide) {
        if (gFest.sideKills < 0xFFFF)
            gFest.sideKills++;
        Life(FSIG_SIDE, 1, false);
        PieCake_AddKill();
    }
    if (sRushFrames)
        sRushScore++;
}

void Festival_GameReading(int game, int reading)
{
    (void)game;
    if (!Festival_Def())
        return;
    Roll();
    u8 r = (u8)(reading < 0 ? 0 : reading / 4 > 255 ? 255 : reading / 4);
    if (r > gFest.gameBest)
        gFest.gameBest = r;
}

// ------------------------------------------------------------------ festival objects

// An object's own bit: its rank among the placements of the same object for the same event (a hash collided: two
// doors could share a bit, and a collect task fell short)
static int ObjRank(int place)
{
    int r = 0;
    for (int p = 0; p < place; p++)
        r += gNpcPlaces[p].npc == gNpcPlaces[place].npc && gNpcPlaces[p].event == gNpcPlaces[place].event;
    return r;
}

void Festival_TouchObject(int npc, int place)
{
    (void)npc;
    const FestivalDef *d = Festival_Def();
    if (!d || d->objMode == FOBJ_NONE) {
        Ui_Toast("Nothing stirs here today.", TC_MUTED);
        return;
    }
    Roll();
    int rank = ObjRank(place);
    u32 bit = 1u << (rank & 31);
    bool fresh = !(gFest.objBits & bit);
    u16 tok = Festival_Token();
    char b[56];
    const char *verb = d->objVerb ? d->objVerb : "Found";
    switch (d->objMode) {
    case FOBJ_RELAY: {                              // carry the flame on before it burns out
        u32 now = Event_Now();
        if (sRelayUntil && now < sRelayUntil && sRelayLast == place) {
            Ui_Toast("Already lit", TC_MUTED);
            return;
        }
        sRelayChain = sRelayUntil && now < sRelayUntil ? (u8)(sRelayChain + 1) : 1;
        sRelayUntil = now + d->relaySecs;
        sRelayLast = (s16)place;
        if (sRelayChain > gFest.relayBest)
            gFest.relayBest = sRelayChain;
        Life(FSIG_RELAY, sRelayChain, true);
        if (d->fires && rank < 16)                  // Midsummer's bonfire map
            gFest.fires |= (u16)(1u << rank);
        snprintf(b, sizeof b, "%s! Chain %u, %us to the next", verb, sRelayChain, d->relaySecs);
        Ui_Toast(b, TC_GOLD);
        break;
    }
    case FOBJ_OFFER: {                              // spends one of its cost item
        u16 cost = ItemOf(d->objCost);
        if (!fresh) {
            Ui_Toast("Your lamp already burns here today.", TC_MUTED);
            return;
        }
        if (cost != ITEM_NONE && !Inv_Take(cost, 1)) {
            snprintf(b, sizeof b, "Needs a %s", cost != ITEM_NONE ? gItems[cost].name : "gift");
            Ui_Toast(b, TC_RED);
            return;
        }
        snprintf(b, sizeof b, "%s (%d today)", verb, __builtin_popcount(gFest.objBits | bit));
        Ui_Toast(b, TC_GOLD);
        u16 lb = (u16)(1u << (rank & 15));                            // a new shrine this window: a letter
        int got = __builtin_popcount(gFest.letters);
        if (!(gFest.letters & lb) && got < d->letterCount &&
            Mail_Send(MAIL_VEIL, (u16)((Festival_Current() << 8) | got), NULL, NULL, 0, 0)) {
            gFest.letters |= lb;
            Life(FSIG_LETTERS, 1, false);
            Ui_Toast("A letter waits in your mail", TC_GOLD);
        }
        break;
    }
    case FOBJ_TRICK: {                              // a treat, or a trick
        if (!fresh) {
            Ui_Toast("Nobody answers twice.", TC_MUTED);
            return;
        }
        u32 roll = Festival_Costume() != MOB_NONE ? 100 : Rng_Range(100);   // in costume: always a treat, doubled
        if (roll < 25 && tok != ITEM_NONE && Inv_Count(tok)) {
            Inv_Take(tok, 1);
            Ui_Toast("Trick! The Pumpkin Gang snatched a sweet", TC_RED);
        } else if (roll < 35) {
            Ui_Toast("Trick! Egged from the window", TC_RED);
            Feel_Shake(3, 12);
        } else {
            bool dressed = roll == 100;
            snprintf(b, sizeof b, dressed ? "What a costume! Double treat (%d doors)" : "Treat! (%d doors today)",
                     __builtin_popcount(gFest.objBits | bit));
            Ui_Toast(b, TC_GOLD);
            if (tok != ITEM_NONE && d->objPay)
                Give(tok, (u16)(d->objPay * (dressed ? 2 : 1)));
        }
        gFest.objBits |= bit;
        Contribute(FMETER_OBJECTS, 1);
        Life(FSIG_OBJECTS, 1, false);
        Save_RequestSoon();
        return;
    }
    default:                                        // COLLECT
        if (!fresh) {
            Ui_Toast("Already found today.", TC_MUTED);
            return;
        }
        snprintf(b, sizeof b, "%s! (%d today)", verb, __builtin_popcount(gFest.objBits | bit));
        Ui_Toast(b, TC_GOLD);
        break;
    }
    if (fresh) {
        gFest.objBits |= bit;
        Contribute(FMETER_OBJECTS, 1);
        if (d->objMode == FOBJ_COLLECT)
            Life(FSIG_OBJECTS, 1, false);
        if (tok != ITEM_NONE && d->objPay)
            Give(tok, d->objPay);
    }
    Sfx_Play(SND_MESO);
    Save_RequestSoon();
}

int Festival_RelayNow(int *secsLeft)
{
    u32 now = Event_Now();
    bool on = sRelayUntil && now < sRelayUntil;
    if (secsLeft)
        *secsLeft = on ? (int)(sRelayUntil - now) : 0;
    return on ? sRelayChain : 0;
}

// ------------------------------------------------------------------ costumes

bool Festival_PutOnCostume(MobId species, u16 secs)
{
    if (species >= MOB_SPECIES_COUNT || !Mobs_LoadArt(species)) {
        Ui_Toast("No room to change here", TC_MUTED);
        return false;
    }
    sCostume = species;
    sCostumeUntil = Event_Now() + (secs ? secs : 300);
    char b[48];
    snprintf(b, sizeof b, "You're a %s!", gMobNames[species]);
    Ui_Toast(b, TC_GOLD);
    return true;
}

MobId Festival_Costume(void)
{
    if (sCostume != MOB_NONE && Event_Now() >= sCostumeUntil) {
        sCostume = MOB_NONE;
        Ui_Toast("The costume comes off", TC_MUTED);
    }
    return sCostume;
}

// ------------------------------------------------------------------ the scarecrow contest

const char *const gCrowStyle[CROW_STYLES] = { "Spooky", "Sturdy", "Pretty", "Silly" };

bool Festival_HasCrow(void)
{
    const FestivalDef *d = Festival_Def();
    for (int k = 0; d && k < d->taskCount; k++)
        if (d->tasks[k].kind == FTASK_CROW)
            return true;
    return false;
}

bool Festival_CrowPiece(u16 item)
{
    if (item >= ITEM_COUNT)
        return false;
    const ItemData *it = &gItems[item];
    return it->type == ITYPE_ETC && it->price > 0 && !it->marketBan;   // a monster's drop (not a quest piece)
}

int Festival_CrowStyleOf(u16 item)
{
    static const char *const kWords[CROW_STYLES][8] = {
        { "Bone", "Skull", "Fang", "Ghost", "Shadow", "Dark", "Cursed", "Eye" },
        { "Shell", "Hide", "Leather", "Stone", "Wood", "Bark", "Scale", "Ore" },
        { "Flower", "Petal", "Feather", "Silk", "Ribbon", "Pearl", "Gem", "Wing" },
        { "Tail", "Nose", "Mushroom", "Slime", "Jelly", "Bubble", "Hat", "Sock" },
    };
    const char *n = gItems[item].name;
    for (int s = 0; s < CROW_STYLES; s++)
        for (int w = 0; w < 8; w++)
            if (strstr(n, kWords[s][w]))
                return s;
    return (int)(Hash32(item * 40503u) % CROW_STYLES);
}

int Festival_CrowTaste(void) { return (int)(Hash32(Today() * 2246822519u) % CROW_STYLES); }

// each piece 6 + 3 a rarity step, +8 in the judge's taste; three or more of one style +10 (a look, not a heap)
int Festival_CrowScore(const u16 *items, int n)
{
    int score = 0, taste = Festival_CrowTaste(), per[CROW_STYLES] = { 0 };
    for (int i = 0; i < n && i < CROW_PIECES; i++) {
        int s = Festival_CrowStyleOf(items[i]);
        per[s]++;
        score += 6 + 3 * gItems[items[i]].rarity + (s == taste ? 8 : 0);
    }
    for (int s = 0; s < CROW_STYLES; s++)
        if (per[s] >= 3)
            score += 10;
    return score > 100 ? 100 : score;
}

int Festival_CrowEnter(const u16 *items, int n)
{
    if (!Festival_HasCrow() || n <= 0)
        return -1;
    Roll();
    for (int i = 0; i < n; i++)
        if (!Festival_CrowPiece(items[i]) || !Inv_Count(items[i]))
            return -1;
    int score = Festival_CrowScore(items, n);
    for (int i = 0; i < n; i++)
        Inv_Take(items[i], 1);
    if (score > gFest.crowBest)
        gFest.crowBest = (u8)score;
    Life(FSIG_CROW, (u32)score, true);
    Save_RequestSoon();
    return score;
}

// ------------------------------------------------------------------ songs for the fair (FTASK_SONG)

void Festival_OnSong(int score)
{
    const FestivalDef *d = Festival_Def();
    if (!d || score < 60)
        return;
    for (int k = 0; k < d->taskCount; k++)
        if (d->tasks[k].kind == FTASK_SONG) {
            Roll();
            int n = (gFest.dayFlags & FDAY_SONGS_MASK) >> FDAY_SONGS_SHIFT;
            if (n < 7)
                gFest.dayFlags = (u8)((gFest.dayFlags & ~FDAY_SONGS_MASK) | ((n + 1) << FDAY_SONGS_SHIFT));
            Save_RequestSoon();
            return;
        }
}

// ------------------------------------------------------------------ the prize crop

bool Festival_HasCrop(void)
{
    const FestivalDef *d = Festival_Def();
    for (int k = 0; d && k < d->taskCount; k++)
        if (d->tasks[k].kind == FTASK_CROP)
            return true;
    return false;
}

const char *Festival_CropName(void)
{
    static const char *const kCrop[3] = { "Fair Marrow", "Sun Melon", "Giant Pumpkin" };
    return kCrop[Hash32(gFest.window ^ 0x5EEDu) % 3];
}

bool Festival_CropWater(void)
{
    if (!Festival_HasCrop())
        return false;
    Roll();
    if (gFest.dayFlags & FDAY_WATER)
        return false;
    gFest.dayFlags |= FDAY_WATER;
    if (gFest.cropDays < 255)
        gFest.cropDays++;
    gFest.cropQual = (u8)(gFest.cropQual + 6 > 100 ? 100 : gFest.cropQual + 6);
    Save_RequestSoon();
    return true;
}

int Festival_CropFeed(u16 item)
{
    if (!Festival_HasCrop() || gFest.cropShown || !Festival_CrowPiece(item) || !Inv_Count(item))
        return 0;
    Roll();
    if (gFest.cropFed >= CROP_FEED)
        return 0;
    int q = 2 + 2 * gItems[item].rarity;
    Inv_Take(item, 1);
    gFest.cropFed++;
    gFest.cropQual = (u8)(gFest.cropQual + q > 100 ? 100 : gFest.cropQual + q);
    Save_RequestSoon();
    return q;
}

// the village's three best: the winner 55-84 (the year's), then 5-14 apart
int Festival_CropShow(int *rival)
{
    if (!Festival_HasCrop() || gFest.cropShown || gFest.cropDays < CROP_DAYS)
        return 0;
    u32 h = Hash32(gFest.window * 2654435761u ^ 0xC40Fu);
    int v1 = 55 + (int)(h % 30), v2 = v1 - 5 - (int)((h >> 8) % 10), v3 = v2 - 5 - (int)((h >> 16) % 10);
    if (rival)
        *rival = v1;
    int q = gFest.cropQual;
    gFest.cropShown = (u8)(q > v1 ? 1 : q > v2 ? 2 : q > v3 ? 3 : 4);
    Life(FSIG_CROP, 5u - gFest.cropShown, true);         // 1st = 4 .. no place = 1
    static const u16 kPay[4] = { 40, 25, 15, 5 };
    u16 tok = Festival_Token();
    if (tok != ITEM_NONE)
        Give(tok, kPay[gFest.cropShown - 1]);
    Save_RequestSoon();
    return gFest.cropShown;
}

// ------------------------------------------------------------------ tasks

u16 Festival_TaskWant(int k)
{
    const FestivalDef *d = Festival_Def();
    if (!d || k >= d->taskCount || d->tasks[k].kind != FTASK_HANDIN || !d->tasks[k].pickCount)
        return ITEM_NONE;
    const FestTask *t = &d->tasks[k];
    return ItemOf(t->pick[Hash32(Today() * 40503u + (u32)k) % t->pickCount]);
}

int Festival_TaskProgress(int k, int *goal)
{
    const FestivalDef *d = Festival_Def();
    if (goal)
        *goal = 0;
    if (!d || k >= d->taskCount)
        return 0;
    Roll();
    const FestTask *t = &d->tasks[k];
    if (goal)
        *goal = t->n;
    switch (t->kind) {
    case FTASK_KILLS:   return gFest.kills;
    case FTASK_SIDE:    return gFest.sideKills;
    case FTASK_BOSS:    if (goal) *goal = 1; return gFest.dayFlags & FDAY_BOSS ? 1 : 0;
    case FTASK_OBJECTS: return d->objMode == FOBJ_RELAY ? gFest.relayBest : __builtin_popcount(gFest.objBits);
    case FTASK_HANDIN: {
        u16 it = Festival_TaskWant(k);
        u32 n = it != ITEM_NONE ? Inv_Count(it) : 0;
        return (int)(n > t->n ? t->n : n);
    }
    case FTASK_RUSH:    return Festival_RushTierOf(gFest.rushBest);
    case FTASK_GAME:    return gFest.gameBest * 4;
    case FTASK_CROW:    return gFest.crowBest;
    case FTASK_CROP:    if (goal) *goal = 1; return gFest.dayFlags & FDAY_WATER ? 1 : 0;
    case FTASK_SONG:    return (gFest.dayFlags & FDAY_SONGS_MASK) >> FDAY_SONGS_SHIFT;
    case FTASK_PRANK:   return __builtin_popcount(gFest.pranks & 7);
    case FTASK_TIDE: {                                  // past the first SIDE task's count
        int base = 0;
        for (int j = 0; j < d->taskCount; j++)
            if (d->tasks[j].kind == FTASK_SIDE) {
                base = d->tasks[j].n;
                break;
            }
        return gFest.sideKills > base ? gFest.sideKills - base : 0;
    }
    }
    return 0;
}

bool Festival_TideBehind(void)
{
    if (!PieCake_Joined())
        return false;
    u32 pie, cake;
    PieCake_Tallies(&pie, &cake);
    return gEventGame.pcSide == PC_PIE ? pie < cake : cake < pie;
}

bool Festival_TaskDone(int k) { Roll(); return (gFest.tasksDone >> k) & 1; }

bool Festival_TaskReady(int k)
{
    int goal, n = Festival_TaskProgress(k, &goal);
    const FestivalDef *d = Festival_Def();
    if (d && k < d->taskCount && d->tasks[k].kind == FTASK_TIDE && !Festival_TideBehind())
        return false;                                   // your side leads: the tide needs no turning
    return d && !Festival_TaskDone(k) && goal && n >= goal;
}

// ------------------------------------------------------------------ the stamp card, the bonfire map

int Festival_CardToday(void)
{
    u32 d = Today() - gFest.window / 86400u;
    return (int)(d % 31u);                              // (a forced test season's window starts at 1)
}

int Festival_CardStamps(void)
{
    const FestivalDef *d = Festival_Def();
    if (!d || !d->cardN)
        return 0;
    Roll();
    int n = __builtin_popcount(gFest.stamps);
    return n > d->cardN ? d->cardN : n;
}

bool Festival_CardStamped(int day) { return day >= 0 && day < 31 && (gFest.stamps & (1u << day)); }

int Festival_Fires(FestFire *out, int max)
{
    const FestivalDef *d = Festival_Def();
    if (!d || !d->fires)
        return 0;
    Roll();
    int n = 0, obj = -1;
    for (int l = 0; l < LEVEL_COUNT && n < max; l++)
        for (int p = gLevels[l].npcFirst; p < gLevels[l].npcFirst + gLevels[l].npcCount && n < max; p++) {
            const NpcPlace *pl = &gNpcPlaces[p];
            if (!pl->event || pl->event == NPC_EVENT_OFFSEASON || pl->event - 1 != d->event ||
                gNpcs[pl->npc].opens != NPC_OPENS_FESTOBJ)
                continue;
            if (obj < 0)
                obj = pl->npc;
            if (pl->npc != obj)
                continue;
            int r = ObjRank(p);
            out[n].level = (u16)l;
            out[n].lit = r < 16 && (gFest.fires & (1u << r));
            n++;
        }
    return n;
}

int Festival_FiresLit(u8 regionId, int *total)
{
    FestFire f[16];
    int n = Festival_Fires(f, 16), lit = 0, all = 0;
    for (int i = 0; i < n; i++)
        if (!regionId || gLevels[f[i].level].regionId == regionId) {
            all++;
            lit += f[i].lit;
        }
    if (total)
        *total = all;
    return lit;
}

int Festival_Claim(int k)
{
    const FestivalDef *d = Festival_Def();
    if (!d || !Festival_TaskReady(k))
        return 0;
    const FestTask *t = &d->tasks[k];
    if (t->kind == FTASK_HANDIN) {
        u16 it = Festival_TaskWant(k);
        if (it == ITEM_NONE || !Inv_Take(it, t->n))
            return 0;
        gFest.handin = (u8)(gFest.handin + (t->n > 255 ? 255 : t->n));
        Contribute(FMETER_HANDIN, t->n);
    }
    gFest.tasksDone |= (u8)(1u << k);
    if (d->cardN) {                                     // the stamp card: today's stamp
        gFest.stamps |= 1u << Festival_CardToday();
        int n = Festival_CardStamps();
        for (int j = 0; j < 2; j++)
            if (d->cardAt[j] && n >= d->cardAt[j] && !(gFest.cardPaid & (1u << j))) {
                u16 it = ItemOf(d->cardItem[j]), c = d->cardItemN[j];
                if (Mail_Send(MAIL_CARD, (u16)((Festival_Current() << 8) | (j + 1)), &it, &c, it != ITEM_NONE, 0)) {
                    gFest.cardPaid |= (u8)(1u << j);
                    Ui_Toast("A letter waits in your mail", TC_GOLD);
                }
            }
    }
    int fi = Festival_Current();
    if (fi >= 0 && fi < FEST_LIFE && gFestLife.tasks[fi] < 0xFFFF)
        gFestLife.tasks[fi]++;
    u16 tok = Festival_Token();
    if (tok != ITEM_NONE)
        Give(tok, t->pay);
    gFest.earned += t->pay;
    Contribute(FMETER_TOKENS, t->pay);
    Sfx_Play(SND_MESO);
    Save_RequestSoon();
    return t->pay;
}

// ------------------------------------------------------------------ the capsule

int Festival_Pull(u16 *item, u16 *n, bool *top)
{
    const FestivalDef *d = Festival_Def();
    *item = ITEM_NONE;
    *n = 0;
    *top = false;
    u16 tok = Festival_Token();
    if (!d || !d->capCount || tok == ITEM_NONE || Inv_Count(tok) < d->capCost)
        return 0;
    Roll();
    u32 s0, e0;                                     // this run's festival year (a winter one opens in December)
    int year = Event_Window(d->event, Event_Now(), &s0, &e0);
    #define IN_YEAR(k) (!d->cap[k].year || d->cap[k].year == year)
    bool anyTop = false;
    for (int k = 0; k < d->capCount; k++)
        anyTop |= d->cap[k].top && IN_YEAR(k);
    bool pity = anyTop && d->capPity && gFest.capPity + 1 >= d->capPity;
    u32 sum = 0;
    for (int k = 0; k < d->capCount; k++)
        if (IN_YEAR(k) && (!pity || d->cap[k].top))
            sum += d->cap[k].w;
    if (!sum)
        return 0;
    u32 r = Rng_Range(sum);
    int pick = 0;
    for (int k = 0; k < d->capCount; k++) {
        if (!IN_YEAR(k) || (pity && !d->cap[k].top))
            continue;
        if (r < d->cap[k].w) {
            pick = k;
            break;
        }
        r -= d->cap[k].w;
    }
    #undef IN_YEAR
    Inv_Take(tok, d->capCost);
    *item = ItemOf(d->cap[pick].item);
    *n = d->cap[pick].n;
    *top = d->cap[pick].top;
    gFest.capPity = *top ? 0 : (u16)(gFest.capPity + 1);
    gFest.pulls++;
    bool owned = false;
    if (*item != ITEM_NONE && Quest_IsMountDeed(*item, &owned)) {
        if (owned)                                  // a mount you have: its worth in tokens back
            Give(tok, d->capCost * 3);
        else
            Quest_GrantMountDeed(*item);
    } else
        Give(*item, *n);
    Save_RequestSoon();
    return 1;
}

// ------------------------------------------------------------------ Frostfall's gifts (plan 3.2)

int Festival_GiftCount(void) { const FestivalDef *d = Festival_Def(); return d ? d->giftCount : 0; }

bool Festival_GiftSent(int k) { Roll(); return k >= 0 && k < FEST_GIFTS && (gFest.gifts >> k) & 1; }

bool Festival_GiftThen(const FestGift *g) { return g->thenName && Quest_Flag(g->thenFlag); }

int Festival_SendGift(int k)
{
    const FestivalDef *d = Festival_Def();
    if (!d || k < 0 || k >= d->giftCount || k >= FEST_GIFTS)
        return 0;
    Roll();
    if ((gFest.gifts >> k) & 1)
        return -1;
    const FestGift *g = &d->gifts[k];
    u16 tok = Festival_Token(), want = ItemOf(g->want), keep = ItemOf(g->keep);
    if (tok == ITEM_NONE || want == ITEM_NONE || Inv_Count(tok) < GIFT_RIBBONS || !Inv_Count(want))
        return 0;
    u16 items[1] = { keep }, counts[1] = { g->keepN };
    if (!Mail_Send(MAIL_GIFT, (u16)((Festival_Current() << 8) | k | (Festival_GiftThen(g) ? FEST_GIFT_THEN : 0)), items, counts, keep != ITEM_NONE ? 1 : 0, 0))
        return 0;                                       // (the mailbox is full: nothing is taken)
    Inv_Take(tok, GIFT_RIBBONS);
    Inv_Take(want, 1);
    gFest.gifts |= (u16)(1u << k);
    gFestLife.giftsEver |= (u16)(1u << k);
    Contribute(FMETER_HANDIN, 1);
    Sfx_Play(SND_MESO);
    Save_RequestSoon();
    return 1;
}

// ------------------------------------------------------------------ between festivals (gFestOff)

u16 Festival_MarkItem(void) { return ItemOf(gFestOff.token); }

bool Festival_OffStall(void) { return gFestOff.shop && Shop_ById(gFestOff.shop) >= 0; }

int Festival_Exchange(int *tokensUsed)
{
    u16 mark = Festival_MarkItem();
    int made = 0, used = 0;
    if (tokensUsed)
        *tokensUsed = 0;
    if (mark == ITEM_NONE || !gFestOff.rate || Festival_Current() >= 0)
        return 0;
    for (int f = 0; f < FESTIVAL_COUNT; f++) {
        u16 tok = ItemOf(gFestivals[f].token);
        bool again = false;                             // (two festivals may share a token)
        for (int g = 0; g < f; g++)
            again |= gFestivals[g].token == gFestivals[f].token;
        if (tok == ITEM_NONE || tok == mark || again)
            continue;
        u32 n = Inv_Count(tok) / gFestOff.rate;
        if (n > 999)
            n = 999;
        if (!n || !Inv_Take(tok, (u16)(n * gFestOff.rate)))
            continue;
        made += (int)n;
        used += (int)(n * gFestOff.rate);
    }
    if (made) {
        Give(mark, (u16)made);
        Save_RequestSoon();
    }
    if (tokensUsed)
        *tokensUsed = used;
    return made;
}

int Festival_OffPull(u16 *item, u16 *n, bool *top)
{
    *item = ITEM_NONE;
    *n = 0;
    *top = false;
    u16 mark = Festival_MarkItem();
    if (Festival_Current() >= 0 || !gFestOff.capCount || mark == ITEM_NONE || Inv_Count(mark) < gFestOff.capCost)
        return 0;
    bool pity = gFestOff.capPity && gFestLife.offPity + 1 >= gFestOff.capPity;
    u32 sum = 0;
    for (int k = 0; k < gFestOff.capCount; k++)
        if (!pity || gFestOff.cap[k].top)
            sum += gFestOff.cap[k].w;
    if (!sum)
        return 0;
    u32 r = Rng_Range(sum);
    int pick = 0;
    for (int k = 0; k < gFestOff.capCount; k++) {
        if (pity && !gFestOff.cap[k].top)
            continue;
        if (r < gFestOff.cap[k].w) {
            pick = k;
            break;
        }
        r -= gFestOff.cap[k].w;
    }
    Inv_Take(mark, gFestOff.capCost);
    *item = ItemOf(gFestOff.cap[pick].item);
    *n = gFestOff.cap[pick].n;
    *top = gFestOff.cap[pick].top;
    gFestLife.offPity = *top ? 0 : (u16)(gFestLife.offPity + 1);
    bool owned = false;
    if (*item != ITEM_NONE && Quest_IsMountDeed(*item, &owned)) {
        if (owned)                                      // a mount you have: its worth in Marks back
            Give(mark, gFestOff.capCost * 3);
        else
            Quest_GrantMountDeed(*item);
    } else
        Give(*item, *n);
    Save_RequestSoon();
    return 1;
}

// ------------------------------------------------------------------ the Gauntlet

int Festival_RushTierOf(int score)
{
    const FestivalDef *d = Festival_Def();
    int t = 0;
    for (int k = 0; d && k < FEST_RUSH_TIERS; k++)
        if (d->rushTier[k] && score >= d->rushTier[k])
            t = k + 1;
    return t;
}

bool Festival_ArmRush(void)
{
    const FestivalDef *d = Festival_Def();
    if (!d || !d->rushTier[0] || sRushFrames || sRushStartIn)
        return false;
    sRushArmed = Event_Now() + RUSH_ARM_SECS;
    return true;
}

bool Festival_RushArmed(void) { return sRushArmed && Event_Now() < sRushArmed; }

bool Festival_RushOn(int *secsLeft, int *score)
{
    if (secsLeft)
        *secsLeft = (int)(sRushFrames / 60);
    if (score)
        *score = sRushScore;
    return sRushFrames > 0 || sRushStartIn > 0;
}

const char *Festival_DebugText(void)
{
    static char b[64];
    const FestivalDef *d = Festival_Def();
    if (!d)
        return "fest: none";
    snprintf(b, sizeof b, "fest %s k%u here%u boss%u rush%lu", gEvents[d->event].key, gFest.kills, sHereN,
             Festival_BossZone(), (unsigned long)(sRushFrames / 60));
    return b;
}

// ------------------------------------------------------------------ Mischief Night's eggs
// A Rotten Egg thrown at the townsperson in reach: a splat and their line (npcs.json "egged", else
// a stock one). The grey-ribbon cast ("no_egg") says not now, and the egg stays. Three eggs in one town inside a
// minute: the watch walks you out by the road. The Mischief List: three of the NPCs with a "prank" name, new each day.

static const char *const kEggStock[] = {
    "Oi! I only just had this washed.",
    "Was that an egg? That was an egg.",
    "Every Mischief Night somebody gets me, and it's always the clean shirt.",
    "Right. I know your face now.",
    "Lovely. Smells like the Boneyard.",
    "You've a good arm, I'll give you that.",
    "I'm telling the Reeve. Any Reeve.",
    "That's coming out of your sweets.",
};
#define EGG_STOCK ((int)(sizeof kEggStock / sizeof kEggStock[0]))
#define EGG_WATCH_SECS 60
#define EGG_WATCH_N    3
#define EGG_STUN_TICKS 180             // 3 s: an egg in a Pumpkin Gang face

static bool sEscort;
static u16 sEscortTo, sEscortFrom;

static bool PranksOn(const FestivalDef *d)
{
    for (int k = 0; d && k < d->taskCount; k++)
        if (d->tasks[k].kind == FTASK_PRANK)
            return true;
    return false;
}

int Festival_PrankNpc(int k)                // today's k-th (0..2) on the Mischief List (festival.h)
{
    static u16 pool[NPC_COUNT];
    int n = 0;
    for (int i = 0; i < NPC_COUNT; i++)
        if (gNpcs[i].prank)
            pool[n++] = (u16)i;
    if (k < 0 || k > 2 || n < 3)
        return -1;
    u32 h = Hash32(Today() * 2654435761u + 0x6E66u);
    int a = (int)(h % (u32)n), b = (a + 1 + (int)((h >> 8) % (u32)(n - 1))) % n;
    if (k == 0)
        return pool[a];
    if (k == 1)
        return pool[b];
    switch ((h >> 24) % 3u) {               // the third: the board, the bell, or a third face
    case 0: return PRANK_BOARD;
    case 1: return PRANK_BELL;
    }
    int r = (int)((h >> 16) % (u32)(n - 2));
    for (int i = 0; i < n; i++)
        if (i != a && i != b && r-- == 0)
            return pool[i];
    return -1;
}

void Festival_PrankText(char *out, int n)   // "Egg Marlow, Shawn, Marta" / "Egg Marlow, Shawn; Pantheon bell"
{
    int len = snprintf(out, (size_t)n, "Egg");
    for (int k = 0; k < 3 && len < n; k++) {
        int i = Festival_PrankNpc(k);
        if (i >= 0)
            len += snprintf(out + len, (size_t)(n - len), "%s %s", k ? "," : "", gNpcs[i].prank);
        else if (i == PRANK_BOARD)
            len += snprintf(out + len, (size_t)(n - len), "; swap notices");
        else if (i == PRANK_BELL)
            len += snprintf(out + len, (size_t)(n - len), "; Pantheon bell");
    }
}

static void PrankDone(int what)             // a gNpcs index or PRANK_*: its bit on today's List
{
    Roll();
    for (int k = 0; k < 3; k++)
        if (Festival_PrankNpc(k) == what)
            gFest.pranks |= (u8)(1u << k);
}

bool Festival_BoardSwapOn(void) { return PranksOn(Festival_Def()); }

void Festival_SwapNotices(void)
{
    PrankDone(PRANK_BOARD);
    Sfx_Play(SND_PICKUP);
    Ui_Toast("Notices swapped", TC_GOLD);
    Save_RequestSoon();
}

void Festival_RingBell(void)
{
    s32 x = FX_INT(gPlayer.body.x), y = FX_INT(gPlayer.body.y);
    Sfx_Play(SND_QUEST_ACCEPT);
    Feel_Shake(2, 20);
    Fx_Spawn(FX_STARS, x, y - 60, false);
    if (!PranksOn(Festival_Def())) {
        Ui_Toast("Bong", TC_MUTED);
        return;
    }
    if (!Cal_Night(Event_Now())) {
        Ui_Toast("Bong. Nobody's abed to wake yet", TC_MUTED);
        return;
    }
    PrankDone(PRANK_BELL);
    Ui_Toast("BONG. Every shutter in Peridot flies open", TC_GOLD);
    Save_RequestSoon();
}

static bool RoadOut(u16 town)               // the town's first road to somewhere that isn't a town (not a door)
{
    const LevelInfo *li = &gLevels[town];
    for (int i = 0; i < li->portalCount; i++) {
        const Portal *p = &gPortals[li->portalFirst + i];
        if (p->door || p->dest >= LEVEL_COUNT || gLevels[p->dest].town)
            continue;
        sEscort = true;
        sEscortTo = p->dest;
        sEscortFrom = town;                 // you come up that road's gate, as if you'd walked it
        return true;
    }
    return false;
}

static void CallTheWatch(void)              // walked out of town by a road; from a room, by its street's road
{
    if (!gLevel.info)
        return;
    u16 here = (u16)(gLevel.info - gLevels);
    if (RoadOut(here))
        return;
    for (int i = 0; i < gLevel.info->portalCount; i++) {     // a room: its way out is to the street
        u16 d = gPortals[gLevel.info->portalFirst + i].dest;
        if (d < LEVEL_COUNT && gLevels[d].town && RoadOut(d))
            return;
    }
}

int Festival_TakeEscort(int *from)          // (main.c, with the portals) the watch's walk, once the talk is over
{
    if (!sEscort || Npc_Talking())
        return -1;
    sEscort = false;
    *from = sEscortFrom;
    Ui_ToastFor("The watch walks you out of town", TC_GOLD, 180);
    return sEscortTo;
}

bool Festival_ThrowEgg(void)
{
    const FestivalDef *d = Festival_Def();
    if (!PranksOn(d)) {
        Ui_Toast("Mischief Night is over", TC_MUTED);
        return false;
    }
    Roll();
    if (gLevel.info && !gLevel.info->town) {    // out on the maps: at the Pumpkin Gang (a stun, not a hit)
        bool weak;
        int i = Mobs_NetTarget(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - gPlayer.body.h / 2, &weak);
        Mob *m = i >= 0 ? &gMobs[i] : NULL;
        if (!m || m->boss || !m->festHome || !IsFestMob(d, m->species, NULL)) {
            Ui_Toast("No Pumpkin Gang in reach", TC_MUTED);
            return false;
        }
        m->stun = EGG_STUN_TICKS;
        s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y) - m->body.h / 2;
        Fx_Spawn(FX_SPLASH, x, y, false);
        Fx_Spawn(FX_STARS, x, y - m->body.h / 2, false);
        Sfx_Play(SND_SWING_THROW);
        return true;
    }
    const NpcData *n = Npc_NearData();
    if (!gLevel.info || !n || !n->tag || n->vision) {
        Ui_Toast("Nobody in reach", TC_MUTED);
        return false;
    }
    if (n->noEgg) {                          // the grey-ribbon cast: not now (the egg stays)
        Npc_SayOnce(n->noEgg);
        return false;
    }
    int idx = (int)(n - gNpcs);
    s32 x, y;
    Npc_Pos(Npc_Near(), &x, &y);
    Fx_Spawn(FX_SPLASH, x, y - 26, false);
    Fx_Spawn(FX_HIT, x, y - 22, true);
    Sfx_Play(SND_SWING_THROW);
    if (gFest.eggLast != idx + 1) {          // the Hooligan feat counts a new face
        Feat_Add(FEAT_EGGED, 1);
        gFest.eggLast = (u8)(idx + 1);
    }
    for (int k = 0; k < 3; k++)
        if (Festival_PrankNpc(k) == idx)
            gFest.pranks |= (u8)(1u << k);
    u32 now = Event_Now();
    u8 town = (u8)((gLevel.info - gLevels) & 0xFF);
    gFest.eggStreak = gFest.eggTown == town && now - gFest.eggAt <= EGG_WATCH_SECS ? gFest.eggStreak + 1 : 1;
    gFest.eggTown = town;
    gFest.eggAt = now;
    if (gFest.eggStreak >= EGG_WATCH_N) {
        gFest.eggStreak = 0;
        CallTheWatch();
    }
    Npc_SayOnce(n->egged ? n->egged : kEggStock[Hash32((u32)idx * 31u + 7u) % EGG_STOCK]);
    Save_RequestSoon();
    return true;
}
