// World bosses: the clock, the banners, the one on this map. Design notes in worldboss.h.
#include "worldboss.h"
#include "vault.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "areatitle.h"
#include "autohunt.h"
#include "bossfight.h"
#include "drops.h"
#include "feel.h"
#include "fixed.h"
#include "level.h"
#include "mob.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "scene.h"
#include "testmode.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

_Static_assert(WORLD_BOSS_COUNT <= WB_SAVE_BITS, "more world bosses than the save's killed-today bits");
#define WORDS (WB_SAVE_BITS / 32)
#define BIT_ON(a, i) (((a)[(i) >> 5] >> ((i) & 31)) & 1u)
#define BIT_SET(a, i) ((a)[(i) >> 5] |= 1u << ((i) & 31))

static u32 sDay;                        // the day sKilled is for (time / 86400)
static u32 sKilled[WORDS];              // this hero's kills that day (saved)
static u32 sLive[WORDS];                // up now (and not killed)
static u32 sAnnounced[WORDS], sAnnDay;  // banners shown this session (that day)
static u32 sQueue[WORDS];               // banners waiting for the top screen
static s16 sLevelOf[WORLD_BOSS_COUNT];  // gLevels index of each boss's zone (-2 = not looked up yet, -1 = none)
static bool sLevelsDone;
static s16 sHere = -1;                  // the roster index of this map's boss, -1 none
static s8 sSlot = -1;                   // its gMobs index once risen
static u16 sTicks;                      // frames on this map
static bool sEntryDue;                  // its name across the top screen (after the announcement)
static u16 sTick;
static char sDebug[48];

static void Levels(void)
{
    if (sLevelsDone)
        return;
    sLevelsDone = true;
    for (int i = 0; i < WORLD_BOSS_COUNT; i++) {
        sLevelOf[i] = -1;
        for (int l = 0; l < LEVEL_COUNT; l++)
            if (gLevels[l].zone == gWorldBosses[i].zone && gLevels[l].dungeon == 0xFF && !gLevels[l].town &&
                gLevels[l].kind == ZKIND_FIELD) {
                sLevelOf[i] = (s16)l;
                break;
            }
    }
}

static u32 Mix(u32 x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

// the minute of the day it rises: a window, then a minute in it, from the date and the zone (stable across reloads)
static u32 RiseMinute(u32 day, u16 zone)
{
    u32 h = Mix(day * 0x9E3779B1u ^ (u32)zone * 0x85EBCA6Bu ^ 0x5B0551u);
    u32 win = 1440 / WB_WINDOWS;
    return (h % WB_WINDOWS) * win + (h >> 8) % (win - WB_UP_MIN);
}

static int CurLevel(void) { return gLevel.info ? (int)(gLevel.info - gLevels) : -1; }

static bool Near(int i)                 // worth a banner to this hero: its zone's band is near their level, or here
{
    int l = sLevelOf[i];
    if (l < 0)
        return false;
    if (l == CurLevel())
        return true;
    int lv = gPlayer.level;
    return gLevels[l].mobLvMin <= lv + WB_NEAR_LEVELS && gLevels[l].mobLvMax + WB_NEAR_LEVELS >= lv;
}

static void Refresh(void)
{
    Levels();
    u32 now = (u32)time(NULL), day = now / 86400u, minute = now % 86400u / 60u;
    if (day != sDay) {                  // a new day: today's kills start over
        sDay = day;
        memset(sKilled, 0, sizeof sKilled);
    }
    if (day != sAnnDay) {
        sAnnDay = day;
        memset(sAnnounced, 0, sizeof sAnnounced);
    }
    memset(sLive, 0, sizeof sLive);
    bool clock = day >= 1000;           // (quest.c Daily_Check: no clock set, no world bosses)
    for (int i = 0; i < WORLD_BOSS_COUNT; i++) {
        if (sLevelOf[i] < 0 || BIT_ON(sKilled, i))
            continue;
        bool up = false;
        if (clock) {
            u32 r = RiseMinute(day, gWorldBosses[i].zone);
            up = minute >= r && minute < r + WB_UP_MIN;
        }
        if (gTest.worldBoss && i == sHere)  // test runs: this map's boss, now
            up = true;
        if (!up)
            continue;
        BIT_SET(sLive, i);
        if (!BIT_ON(sAnnounced, i) && gPlayer.level >= WB_QUIET_LV) {    // (a new hero hears of them at WB_QUIET_LV)
            BIT_SET(sAnnounced, i);
            if (Near(i))
                BIT_SET(sQueue, i);
        }
    }
    if (sHere >= 0) {
        u32 r = RiseMinute(day, gWorldBosses[sHere].zone);
        snprintf(sDebug, sizeof sDebug, "%.14s %s at %02lu:%02lu slot %d", gWorldBosses[sHere].name,
                 BIT_ON(sLive, sHere) ? "UP" : BIT_ON(sKilled, sHere) ? "killed" : "-", (unsigned long)(r / 60),
                 (unsigned long)(r % 60), sSlot);
    } else {
        snprintf(sDebug, sizeof sDebug, "none here, day %lu", (unsigned long)day);
    }
}

const char *WorldBoss_DebugText(void) { return sDebug; }

static bool Free(void) { return !AreaTitle_Active() && !Scene_Active(); }

static void Announce(void)              // one banner at a time, as the top screen frees up
{
    if (!Free() || BossFight_Current() >= 0)        // not over a boss fight: it waits
        return;
    for (int i = 0; i < WORLD_BOSS_COUNT; i++) {
        if (!BIT_ON(sQueue, i))
            continue;
        sQueue[i >> 5] &= ~(1u << (i & 31));
        if (!BIT_ON(sLive, i))
            continue;                   // gone meanwhile
        char line[40], sub[48], toast[96];
        const char *zone = gLevels[sLevelOf[i]].name;
        snprintf(line, sizeof line, "World Boss: %s", gWorldBosses[i].name);
        snprintf(sub, sizeof sub, "has spawned in %s", zone);
        snprintf(toast, sizeof toast, "World Boss: %s has spawned in %s", gWorldBosses[i].name, zone);
        AreaTitle_Warn(line, sub);
        Ui_ToastFor(toast, TC_RED, 60 * 5);
        Feel_Shake(3, 24);
        if (Quest_Flag(QFLAG_TUTORIAL_DONE) && !Quest_Flag(QFLAG_BRIEF_WORLD_BOSS))
            Scene_Queue(SCENE_BRIEF_WORLD_BOSS);    // the first banner: Sir Emberfoot explains (once)
        return;
    }
}

void WorldBoss_OnMapChange(void)
{
    Levels();
    int cur = CurLevel();
    sHere = -1;
    sSlot = -1;
    sTicks = 0;
    sEntryDue = false;
    for (int i = 0; i < WORLD_BOSS_COUNT && cur >= 0; i++)
        if (sLevelOf[i] == cur)
            sHere = (s16)i;
    Refresh();
}

void WorldBoss_Update(void)
{
    if ((sTick++ % 60) == 0)
        Refresh();
    if (sTicks < 0xFFFF)
        sTicks++;
    if (sHere >= 0) {
        bool live = BIT_ON(sLive, sHere);
        Mob *m = sSlot >= 0 && (u32)sSlot < gMobCount && gMobs[sSlot].world == sHere + 1 ? &gMobs[sSlot] : NULL;
        if (!m)
            sSlot = -1;
        if (live && sSlot < 0 && sTicks >= 150) {       // up: it rises 2.5 s in (after the area title)
            const WorldBossDef *d = &gWorldBosses[sHere];
            sSlot = (s8)Mobs_SpawnWorldBoss(d->species, d->level, (u8)sHere);
            if (sSlot >= 0) {
                if (gPlayer.level >= WB_QUIET_LV) {
                    sEntryDue = true;
                    Feel_Shake(6, 40);
                }
            } else {
                sTicks = 0;                             // no slot now: try again in a while
            }
        } else if (m && m->state < MS_DIE) {
            s32 dx = abs_s32(FX_INT(m->body.x) - FX_INT(gPlayer.body.x));
            s32 dy = abs_s32(FX_INT(m->body.y) - FX_INT(gPlayer.body.y));
            if (AutoHunt_Driving())
                m->aggro = 0;                           // it pays an auto-hunting hero no mind
            else if (dx < 180 && dy < 100 && m->aggro < 60)
                m->aggro = 60;                          // comes at a hero who comes near
            bool engaged = m->hp < Mob_MaxHp(m);
            if (!live && !engaged) {                    // its time is up and nobody is fighting it: it leaves
                char b[48];
                snprintf(b, sizeof b, "%s left %s", gWorldBosses[sHere].name, gLevel.info->name);
                if (gPlayer.level >= WB_QUIET_LV)
                    Ui_Toast(b, TC_MUTED);
                Mobs_Dismiss(sSlot);
                sSlot = -1;
                sEntryDue = false;
            }
        }
        if (sEntryDue && Free() && !BIT_ON(sQueue, sHere)) {   // its name across the top screen, after the news
            sEntryDue = false;
            AreaTitle_Warn(gWorldBosses[sHere].name, "World Boss");
        }
    }
    Announce();
}

void WorldBoss_OnKill(int wb)
{
    if (wb < 0 || wb >= WORLD_BOSS_COUNT)
        return;
    const WorldBossDef *d = &gWorldBosses[wb];
    BIT_SET(sKilled, wb);
    sLive[wb >> 5] &= ~(1u << (wb & 31));
    sEntryDue = false;
    Drops_WorldBoss(d->species, d->level, Rng_Range(100) < WB_ITEM_PCT ? d->item : ITEM_NONE);
    Vault_OnWorldBoss();                                // the weekly chest's track
    Feat_Add(FEAT_WORLDBOSS, 1);                        // the titles' lifetime count (titles.h)
    Save_RequestSoon();                                 // (mob.c Kill says "NAME defeated!")
}

int WorldBoss_LiveAt(int level)
{
    if (level < 0)
        return -1;
    Levels();
    for (int i = 0; i < WORLD_BOSS_COUNT; i++)
        if (sLevelOf[i] == level && BIT_ON(sLive, i))
            return i;
    return -1;
}

const char *WorldBoss_Name(int wb) { return wb >= 0 && wb < WORLD_BOSS_COUNT ? gWorldBosses[wb].name : ""; }

void WorldBoss_Capture(u32 *day, u32 killed[WB_SAVE_BITS / 32])
{
    *day = sDay;
    memcpy(killed, sKilled, sizeof sKilled);
}

void WorldBoss_Apply(u32 day, const u32 killed[WB_SAVE_BITS / 32])
{
    sDay = day;
    memcpy(sKilled, killed, sizeof sKilled);
    memset(sAnnounced, 0, sizeof sAnnounced);
    memset(sQueue, 0, sizeof sQueue);
    sTick = 0;                                          // looked at again on the next frame
}
