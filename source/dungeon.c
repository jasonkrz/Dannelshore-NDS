#include "death.h"
#include "folk.h"
#include "dungeon.h"
#include <stdlib.h>
#include "log.h"
#include "heirloom.h"
#include "heat.h"
#include <string.h>
#include "minigame.h"
#include "collect.h"
#include "lootroom.h"
#include "drops.h"
#include "player.h"
#include <stdio.h>
#include <time.h>

#include "achieve.h"
#include "calendar.h"
#include "fixed.h"
#include "inventory.h"
#include "quest.h"
#include "level.h"
#include "mail.h"
#include "mob.h"
#include "rep.h"
#include "save.h"
#include "testmode.h"
#include "vault.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

static s8 sIn = -1;                     // dungeon you're in (-1 none)
static u16 sDepth;                      // floors entered on this run (endless keeps counting)
static u8 sFloor;
static u32 sWeek[DUNGEON_COUNT > 0 ? DUNGEON_COUNT : 1];   // calendar week of the last weekly clear
static u32 sBest[DUNGEON_COUNT > 0 ? DUNGEON_COUNT : 1];   // best endless depth
// difficulty (v62)
static s8 sHardFor = -1;                // the dungeon whose run is on Hard (-1: Normal)
static u32 sClearN, sClearH;            // cleared on Normal / Hard, a bit per dungeon
static u16 sHardBest[DUNGEON_COUNT > 0 ? DUNGEON_COUNT : 1];   // best Hard clear, seconds
static u32 sRunStart, sRunEnd;          // the Hard run's clock (time()); sRunEnd != 0: the boss fell
static bool sRunOn;
static u16 sRunCleared;                 // floors cleared this run, bit floor - 1 (Dungeon_FloorCleared)
static u8 sRunBoss;                     // ... bosses met on the boss floor this run, bit per BossDef

static void RunReset(void) { sRunCleared = 0; sRunBoss = 0; }

// ------------------------------------------------------------------ the endless dungeon's weekly lives (v80)
static u8 sLivesUsed;                   // revives spent ...
static u32 sLivesWeek;                  // ... in this calendar week (Cal_Week); another week: a full pool

static void LivesWeek(void)
{
    u32 w = Cal_Week((u32)time(NULL));
    if (sLivesWeek != w) {
        sLivesWeek = w;
        sLivesUsed = 0;
    }
}

int Dungeon_LivesLeft(void)
{
    LivesWeek();
    return sLivesUsed >= ENDLESS_LIVES_PER_WEEK ? 0 : ENDLESS_LIVES_PER_WEEK - sLivesUsed;
}

void Dungeon_LivesGet(u8 *used, u32 *week) { *used = sLivesUsed; *week = sLivesWeek; }
void Dungeon_LivesSet(u8 used, u32 week) { sLivesUsed = used; sLivesWeek = week; }

bool Dungeon_InEndless(void)
{
    const LevelInfo *li = gLevel.info;
    return li && li->dungeon < DUNGEON_COUNT && gDungeons[li->dungeon].endless;
}

void Dungeon_OnMapChange(const LevelInfo *from, const LevelInfo *to)
{
    if (!to || to->dungeon == 0xFF || to->dungeon >= DUNGEON_COUNT) {
        sIn = -1;
        sDepth = 0;
        sHardFor = -1;                                      // out of the dungeon: the next run asks again
        sRunOn = false;
        RunReset();
        return;
    }
    const DungeonDef *d = &gDungeons[to->dungeon];
    if (!from || from->dungeon != to->dungeon) {            // walked in from the entrance
        sIn = (s8)to->dungeon;
        sDepth = to->dungeonFloor;
        if (sHardFor != sIn || !from)                       // (a load inside a dungeon: Normal)
            sHardFor = -1;
        sRunOn = sHardFor >= 0;                             // the Hard run's clock starts at the door
        sRunStart = (u32)time(NULL);
        sRunEnd = 0;
        RunReset();                                         // a new run: every floor full again
    } else if (to->dungeonFloor == from->dungeonFloor + 1 ||
               (d->endless && to->dungeonFloor == 1 && from->dungeonFloor == d->floors &&
                from != to)) {
        sDepth++;                                           // deeper
        Daily_On(DAILY_FLOOR);
    } else if (!d->endless && to->dungeonFloor < from->dungeonFloor) {
        sDepth = to->dungeonFloor;                          // a revive at floor 1
    }
    sFloor = to->dungeonFloor;
    Quest_OnDungeon(sIn, sFloor);                   // quest dungeon goals
    char b[48];
    if (d->endless) {
        snprintf(b, sizeof b, "%s: depth %u, lives %d/%d", d->name, sDepth, Dungeon_LivesLeft(), ENDLESS_LIVES_PER_WEEK);
        if (sDepth > sBest[sIn]) {
            sBest[sIn] = sDepth;
            Save_RequestSoon();
        }
    } else {
        snprintf(b, sizeof b, "%s%s: floor %u/%u", d->name, Dungeon_Hard() ? " (Hard)" : "", sFloor, d->floors);
    }
    Ui_Toast(b, TC_GOLD);
}

u16 Dungeon_LevelBonus(void)
{
    if (sIn < 0 || !gDungeons[sIn].endless || sDepth <= sFloor)
        return 0;
    return (u16)((sDepth - sFloor) * gDungeons[sIn].levelStep);
}

u16 Dungeon_Depth(void) { return sIn < 0 ? 0 : sDepth; }
u32 Dungeon_Best(int d) { return d >= 0 && d < DUNGEON_COUNT ? sBest[d] : 0; }
bool Dungeon_WeeklyDone(int d) { return d >= 0 && d < DUNGEON_COUNT && sWeek[d] == Cal_Week((u32)time(NULL)); }

void Dungeon_OnBossKill(void)
{
    if (sIn < 0)
        return;
    RunReset();                                             // the run is won: nothing left to keep
    Feat_Add(FEAT_DUNGEONS, 1);                             // Feats: dungeon bosses beaten
    const DungeonDef *d = &gDungeons[sIn];
    u32 week = Cal_Week((u32)time(NULL));
    bool weekly = sWeek[sIn] != week;
    if (weekly)                                  // the week's first clear: the town's standing (once a
        Rep_Add(gLevel.info ? gLevel.info->rep : -1, REP_WEEKLY);   // week per dungeon, whatever the difficulty)
    // difficulty: the clear is marked, a Hard run's clock stops (its best time kept), the weekly chest counts it
    bool hard = Dungeon_Hard() && sRunOn && !sRunEnd;
    u8 tier = DCHEST_NORMAL;
    if (Dungeon_HasHard(sIn)) {
        sClearN |= 1u << sIn;
        if (hard) {
            sRunEnd = (u32)time(NULL);
            u32 secs = sRunEnd > sRunStart ? sRunEnd - sRunStart : 1;
            if (secs > 0xFFFF)
                secs = 0xFFFF;
            sClearH |= 1u << sIn;
            Feat_Add(FEAT_HARD, 1);                         // the titles' lifetime count (titles.h)
            Heat_OnHardClear(sIn);                          // heat.h: the best heat it was cleared at
            tier = secs <= Dungeon_Par(sIn) ? DCHEST_PAR : DCHEST_HARD;
            bool best = !sHardBest[sIn] || secs < sHardBest[sIn];
            if (best)
                sHardBest[sIn] = (u16)secs;
            char t[48];
            snprintf(t, sizeof t, "Hard clear %lu:%02lu%s%s", (unsigned long)(secs / 60), (unsigned long)(secs % 60),
                     tier == DCHEST_PAR ? " (under par)" : "", best ? ", best" : "");
            Ui_ToastFor(t, tier == DCHEST_PAR ? TC_EPIC : TC_GOLD, 240);
        }
        Vault_OnDungeonClear(hard);
    }
    if (LootRoom_OnBossKill(sIn, weekly, tier)) {           // the treasure room's chest holds the loot
        if (weekly)
            sWeek[sIn] = week;
        Save_RequestSoon();
        return;
    }
    if (!d->rareCount || !(weekly || Rng_Range(100) < 15))
        return;
    u16 item = gDungeonRare[d->rareFirst + Rng_Range(d->rareCount)];
    if (Rng_Range(100) < 40) {                               // or a corrupted / iconic set piece
        u16 set = Drops_BossSetPiece(gPlayer.level);
        if (set != ITEM_NONE)
            item = set;
    }
    char b[56];
    Collect_Drop(item);                                      // the Collection log counts it (collect.h)
    ItemEnh e;                                               // its bonus lines: a dungeon's, + Hard
    memset(&e, 0, sizeof e);
    Enh_DropRoll(item, 1 + Dungeon_Hard() + (weekly ? 1 : 0), &e, Rng_Range);
    if (Inv_AddEquip(item, &e) < 0) {
        Mail_Overflow(item, 1, MSRC_DUNGEON);                // the Maple Post keeps it
        snprintf(b, sizeof b, "Bag full! %s mailed to you", gItems[item].name);
    } else
        snprintf(b, sizeof b, weekly ? "Weekly clear! %s" : "Dungeon loot: %s", gItems[item].name);
    Ui_Toast(b, weekly ? TC_EPIC : TC_RARE);
    if (weekly)
        sWeek[sIn] = week;
    Save_RequestSoon();
}

// ------------------------------------------------------------------ the run

static bool RunFloor(void)                  // standing on a numbered floor of a dungeon that isn't endless
{
    const LevelInfo *li = gLevel.info;
    return sIn >= 0 && li && li->dungeon == (u8)sIn && li->dungeonFloor && li->dungeonFloor <= 16 &&
           !gDungeons[sIn].endless;
}

void Dungeon_FloorCleared(void)
{
    if (RunFloor())
        sRunCleared |= (u16)(1u << (gLevel.info->dungeonFloor - 1));
}

bool Dungeon_FloorWasCleared(void) { return RunFloor() && ((sRunCleared >> (gLevel.info->dungeonFloor - 1)) & 1); }

void Dungeon_BossCame(int i)
{
    if (RunFloor() && i >= 0 && i < 8)
        sRunBoss |= (u8)(1u << i);
}

bool Dungeon_BossWasUp(int i) { return RunFloor() && i >= 0 && i < 8 && ((sRunBoss >> i) & 1); }

int Dungeon_ReviveLevel(void)
{
    const LevelInfo *li = gLevel.info;
    if (sIn < 0 || !li || li->dungeon != (u8)sIn)
        return -1;
    if (gDungeons[sIn].endless)                             // the loop has no way back up: this floor's start, while
        return Dungeon_LivesLeft() > 0 ? (int)(li - gLevels) : -1;   // the week's lives last (then: a town)
    return (int)gDungeons[sIn].firstLevel;                  // floor 1's start, inside the dungeon
}

int Dungeon_OnDeath(void)
{
    int lv = Dungeon_ReviveLevel();
    if (lv >= 0 && gDungeons[sIn].endless) {                // spent at the fall (and saved with it): a reload after
        sLivesUsed++;                                       // the fall can't take it back
        Save_Write();                                       // (at once: a quit right after can't keep the life)
    }
    return lv;
}

// ------------------------------------------------------------------ difficulty

bool Dungeon_HasHard(int d) { return d >= 0 && d < DUNGEON_COUNT && !gDungeons[d].endless && gDungeons[d].lootLevel != 0xFFFF; }

void Dungeon_SetHard(int d, bool hard) { sHardFor = (s8)(hard && Dungeon_HasHard(d) ? d : -1); }

bool Dungeon_Hard(void) { return sHardFor >= 0 && gLevel.info && gLevel.info->dungeon == (u8)sHardFor; }

u8 Dungeon_HardLevel(u32 normalLv)
{
    u32 lv = normalLv + DUNGEON_HARD_LV;
    if (gPlayer.level > lv)
        lv = gPlayer.level;                     // an over-levelled hero: the monsters come up to meet them
    return (u8)(lv > 200 ? 200 : lv);
}

void Dungeon_Levels(int d, bool hard, u8 *lo, u8 *hi)
{
    *lo = 255;
    *hi = 0;
    if (d < 0 || d >= DUNGEON_COUNT)
        return;
    for (int f = 0; f < gDungeons[d].floors; f++) {
        const LevelInfo *li = &gLevels[gDungeons[d].firstLevel + f];
        if (li->mobLvMin && li->mobLvMin < *lo) *lo = li->mobLvMin;
        if (li->mobLvMax > *hi) *hi = li->mobLvMax;
    }
    if (*lo > *hi)
        *lo = *hi;
    if (hard) {
        *lo = Dungeon_HardLevel(*lo);
        *hi = Dungeon_HardLevel(*hi);
    }
}

int Dungeon_HardBonus(int d)
{
    u8 lo, hi;
    Dungeon_Levels(d, false, &lo, &hi);
    int up = (int)gPlayer.level - (int)hi;
    return up > DUNGEON_HARD_LV ? up : DUNGEON_HARD_LV;
}

bool Dungeon_ClearedNormal(int d) { return d >= 0 && d < DUNGEON_COUNT && (gTest.hardOpen || ((sClearN >> d) & 1)); }
bool Dungeon_ClearedHard(int d) { return d >= 0 && d < DUNGEON_COUNT && ((sClearH >> d) & 1); }
u32 Dungeon_HardBest(int d) { return d >= 0 && d < DUNGEON_COUNT ? sHardBest[d] : 0; }
u32 Dungeon_Par(int d) { return d >= 0 && d < DUNGEON_COUNT ? Heat_Par(DUNGEON_PAR_FLOOR_S * gDungeons[d].floors + DUNGEON_PAR_BOSS_S) : 0; }   // (heat.h: Deadline)

bool Dungeon_Timer(u32 *secs, u32 *par, bool *done)
{
    if (!sRunOn || !Dungeon_Hard() || sIn < 0)
        return false;
    u32 now = sRunEnd ? sRunEnd : (u32)time(NULL);
    *secs = now > sRunStart ? now - sRunStart : 0;
    *par = Dungeon_Par(sIn);
    *done = sRunEnd != 0;
    return true;
}

// test mode (testmode.h entry=1 / vault=2): the entry window / the weekly chest opens once, a few seconds in (melonDS
// runs where only taps reach the game)
void Dungeon_TestTick(void)
{
    if (gTest.lure) {                                // test mode lure=1
        static u32 tick;
        static u8 trap;
        if (++tick % 180 == 0) {
            bool ok = Mobs_SpawnLured(gTraps[trap].species, trap);
            Log("test: lure %s: %s", gMobNames[gTraps[trap].species], ok ? "here" : "NO ROOM");
            trap = (u8)((trap + 1) % TRAP_COUNT);
        }
    }
    static u16 sWait;
    if (gTest.on && gLevel.info) {
        void Quest_TestLog(void);
        Quest_TestLog();
        static bool down;
        if (Death_Active() && !down)
            Log("test: the hero falls");
        down = Death_Active();
    }
    if (!gTest.on || sWait > 300 || !gLevel.info)
        return;
    const LevelInfo *li = gLevel.info;
    if (sWait == 0 && gTest.hardHere && li->dungeon < DUNGEON_COUNT && Dungeon_HasHard(li->dungeon) && sHardFor < 0) {
        sIn = (s8)li->dungeon;                      // the hero loaded onto the floor: a Hard run from here
        sFloor = li->dungeonFloor;
        sDepth = li->dungeonFloor;
        sHardFor = sIn;
        sRunOn = true;
        sRunStart = (u32)time(NULL);
        sRunEnd = 0;
    }
    if (sWait == 0 && gTest.endlessLives)                // endless_lives=<n>: n left this week (99: none)
        sLivesWeek = Cal_Week((u32)time(NULL)), sLivesUsed = (u8)(gTest.endlessLives >= 99 ? ENDLESS_LIVES_PER_WEEK :
                                                               ENDLESS_LIVES_PER_WEEK - (gTest.endlessLives > ENDLESS_LIVES_PER_WEEK ? ENDLESS_LIVES_PER_WEEK : gTest.endlessLives));
    if (sWait == 0 && gTest.runCleared && RunFloor())    // run_cleared=<bits>
        sRunCleared |= gTest.runCleared;
    if (sWait == 0 && gTest.spawnX > 0 && gTest.spawnX < gLevel.pixelW) {    // spawn_x=<px>
        gPlayer.body.x = FX_FROM(gTest.spawnX);
        // and its feet on the floor there nearest the map's spawn height: a street's hills put the old
        // height inside the ground (the hero stood stuck in Peridot's cobbles)
        s32 x = gTest.spawnX, y0 = gTest.spawnY ? gTest.spawnY : FX_INT(gPlayer.body.y), best = -1;
        for (s32 y = 1; y < gLevel.pixelH; y++)
            if (Level_IsFloor(Level_CollAt(x, y)) && !Level_IsFloor(Level_CollAt(x, y - 1)) &&
                (best < 0 || (y > y0 ? y - y0 : y0 - y) < (best > y0 ? best - y0 : y0 - best)))
                best = y;
        if (best > 0) {
            gPlayer.body.y = FX_FROM(best);
            gPlayer.body.vy = 0;
        }
    }
    if (++sWait < 300)
        return;
    sWait = 301;
    if (gTest.news && Rep_Here() >= 0) {
        Folk_News(CHAT_CLASS, gPlayer.classId, -1);
        Rep_Add(Rep_Here(), Rep_TierAt((u8)(Rep_Tier(Rep_Here()) + 1)));
        Log("test: a new class, and standing %d here", Rep_Tier(Rep_Here()));
    }
    if (gTest.heirlooms) {                           // heirlooms=1: the account owns them all, and this
        for (int h = 0; h < HEIRLOOM_COUNT; h++)     // hero takes a new hero's copies (Heirloom_StarterCopies)
            Heirloom_Own(h);
        Log("test: heirlooms owned, %d copies", Heirloom_StarterCopies());
    }
    if (gTest.give[0]) {                             // give=<item key>:<n>: through Inv_Add (as a pickup)
        char key[48];
        int n = 1;
        snprintf(key, sizeof key, "%s", gTest.give);
        char *c = strchr(key, ':');
        if (c) {
            *c = 0;
            n = atoi(c + 1);
        }
        u32 h = 2166136261u;
        for (const char *q = key; *q; q++)
            h = (h ^ (u8)*q) * 16777619u;
        for (int i = 0; i < ITEM_COUNT; i++)
            if (gItemHash[i] == h) {
                u16 left = Inv_Add((u16)i, (u16)(n < 1 ? 1 : n > 999 ? 999 : n));
                Log("test: give %s x%d (%u left over)", key, n, (unsigned)left);
                break;
            }
    }
    if (gTest.elements) {                            // test mode elements=1
        void Elem_Test(void);
        Elem_Test();
    }
    if (gTest.powers) {                              // test mode powers=<n>
        void Pw_TestStart(int n);
        Pw_TestStart(gTest.powers);
        if (gTest.powers <= 2)
            Ui_PushPage(&gPageGearPower);
        else if (gTest.powers == 4)
            Ui_PushPage(&gPageArmory);
        return;
    }
    if (gTest.life) {                                // test mode life=1: the Professions page
        extern const UiPageDef gPageLife;
        Ui_PushPage(&gPageLife);
        return;
    }
    if (gTest.page) {                                // test mode page=<n>
        extern const UiPageDef gPagePetCare;
        void Pb_BeginTamer(int t);
        void Pb_BeginWild(int w);
        int p = gTest.page;
        if (p >= 100)
            {
            int d = p - 100 < DUNGEON_COUNT ? p - 100 : 0;
            UiDungeon_Ask(d, gDungeons[d].firstLevel);
        }
        else if (p >= 60)
            Pb_BeginWild(p - 60);
        else if (p >= 10)
            Pb_BeginTamer(p - 10);
        else
            Ui_PushPage(p == 1 ? &gPageEvolve : &gPagePetCare);
        return;
    }
    if (gTest.shop) {                                // test mode shop=1
        Ui_PushPage(&gPageShop);
        return;
    }
    if (gTest.film[0]) {                             // test mode film=<name>
        void Film_Request(const char *name);
        Film_Request(gTest.film);
        return;
    }
    if (gTest.scenePlus1) {                          // test mode scene=<n>
        void Scene_Queue(int scene);
        Scene_Queue(gTest.scenePlus1 - 1);
        return;
    }
    if (gTest.croft) {                               // test mode croft=1: the Pets tab
        void UiCroft_TestPets(void);
        UiCroft_TestPets();
        return;
    }
    if (gTest.scrolls) {                             // test mode scrolls=1
        extern const UiPageDef gPageScrollCase;
        Ui_PushPage(&gPageScrollCase);
        return;
    }
    if (gTest.mg[0]) {                               // test mode mg=<name>
        Mg_TestOpen(gTest.mg);
        return;
    }
    if (gTest.vault == 2) {
        UiVault_Open(true);
        return;
    }
    for (int d = 0; gTest.entry && d < DUNGEON_COUNT; d++)
        if (gDungeons[d].entrance == (u16)(gLevel.info - gLevels) && Dungeon_HasHard(d)) {
            UiDungeon_Ask(d, gDungeons[d].firstLevel);
            return;
        }
}

_Static_assert(DUNGEON_SAVE_ALL <= 32, "the clear bits are a u32 by save row");

void Dungeon_CaptureMore(u32 *normal, u32 *hard, u16 best[DUNGEON_SAVE_ALL])
{
    *normal = sClearN;                          // rows are written in dungeon order (Dungeon_Capture)
    *hard = sClearH;
    for (int i = 0; i < DUNGEON_SAVE_ALL; i++)
        best[i] = i < DUNGEON_COUNT ? sHardBest[i] : 0;
}

void Dungeon_ApplyMore(const DungeonSave rows[DUNGEON_SAVE_ALL], u32 normal, u32 hard, const u16 best[DUNGEON_SAVE_ALL])
{
    sClearN = sClearH = 0;
    for (int d = 0; d < DUNGEON_COUNT; d++) {
        sHardBest[d] = 0;
        for (int i = 0; i < DUNGEON_SAVE_ALL; i++)
            if (rows[i].hash && rows[i].hash == gDungeons[d].hash) {   // by hash: a dungeon added later keeps its row
                sClearN |= ((normal >> i) & 1u) << d;
                sClearH |= ((hard >> i) & 1u) << d;
                sHardBest[d] = best[i];
            }
    }
}

_Static_assert(DUNGEON_COUNT <= DUNGEON_SAVE_ALL, "raise DUNGEON_SAVE_MORE (and SAVE_VERSION)");

void Dungeon_Capture(DungeonSave out[DUNGEON_SAVE_ALL])
{
    for (int i = 0; i < DUNGEON_SAVE_ALL; i++)
        out[i] = i < DUNGEON_COUNT ? (DungeonSave){ gDungeons[i].hash, sWeek[i], sBest[i] } : (DungeonSave){ 0, 0, 0 };
}

void Dungeon_Apply(const DungeonSave in[DUNGEON_SAVE_ALL])
{
    for (int d = 0; d < DUNGEON_COUNT; d++) {
        sWeek[d] = sBest[d] = 0;
        for (int i = 0; i < DUNGEON_SAVE_ALL; i++)
            if (in[i].hash && in[i].hash == gDungeons[d].hash) {
                sWeek[d] = in[i].week;
                sBest[d] = in[i].best;
            }
    }
}
