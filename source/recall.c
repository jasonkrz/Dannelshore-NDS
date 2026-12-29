// Past battles: see recall.h. The fight is the quest's own (same ground, spells, gods and loot): while one is recalled,
// Quest_WantsBoss says its quest wants it, and everything that follows is the story boss code (mob.c Boss_Update).
#include "recall.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "drops.h"
#include "fx.h"
#include "game.h"
#include "gfx.h"
#include "level.h"
#include "log.h"
#include "mob.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "testmode.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

static RecallDef sNow = { 0, 0, QUEST_NONE, MOB_NONE };     // the one called back (quest QUEST_NONE: none)
static RecallBest sBest[RECALL_MAX];
static RecallDef sHeld = { .quest = QUEST_NONE };         // the visit of a past battle, won or not: other story bosses wait
static u32 sClock;                                          // frames since the first blow of the one under way (0: none yet)
static u32 sDay, sMask;                                     // today's, a bit per place in the full list

static u32 Today(void) { return (u32)time(NULL) / 86400; }

// every story boss of the game in level order; n = its place (the save's bit)
static bool NthScan(int n, RecallDef *r)
{
    for (int l = 0; l < LEVEL_COUNT; l++)
        for (int i = 0; i < BOSS_MAX; i++) {
            const BossDef *d = &gLevels[l].bosses[i];
            if (d->species == MOB_NONE || d->spawn != BOSS_QUEST || d->quest >= QUEST_COUNT || n--)
                continue;
            *r = (RecallDef){ (u8)i, (u16)l, d->quest, d->species };
            return true;
        }
    return false;
}

static bool Nth(int n, RecallDef *r)
{
    static RecallDef all[32];                               // (the maps never change: scanned once)
    static s8 count = -1;
    if (count < 0)
        for (count = 0; count < 32 && NthScan(count, &all[count]); count++) {}
    if (n >= count)
        return false;
    *r = all[n];
    return true;
}

static u16 KeyOf(MobId s) { u16 k = (u16)gMobHash[s]; return k ? k : 1; }

static RecallBest *BestOf(MobId s, bool add)
{
    for (int i = 0; i < RECALL_MAX; i++)
        if (sBest[i].key == KeyOf(s))
            return &sBest[i];
    for (int i = 0; add && i < RECALL_MAX; i++)
        if (!sBest[i].key) {
            sBest[i].key = KeyOf(s);
            return &sBest[i];
        }
    return NULL;
}

u16 Recall_Best(const RecallDef *r)
{
    const RecallBest *b = BestOf(r->species, false);
    return b ? b->ds : 0;
}

void Recall_Update(void)
{
    if (sNow.quest != QUEST_NONE && sClock)
        sClock++;
}

void Recall_OnHit(const Mob *m)
{
    if (sNow.quest != QUEST_NONE && !sClock && m->boss && !m->world && !m->festBoss)
        sClock = 1;
}

static int BitOf(const RecallDef *r)
{
    RecallDef k;
    for (int n = 0; n < 32 && Nth(n, &k); n++)
        if (k.level == r->level && k.boss == r->boss)
            return n;
    return 31;
}

int Recall_List(RecallDef out[RECALL_MAX])
{
    int n = 0;
    RecallDef k;
    for (int i = 0; n < RECALL_MAX && Nth(i, &k); i++) {
        if (gQuest.state[k.quest] != QS_DONE)
            continue;
        int at = n++;
        for (; at > 0 && gLevels[out[at - 1].level].bosses[out[at - 1].boss].level > gLevels[k.level].bosses[k.boss].level; at--)
            out[at] = out[at - 1];
        out[at] = k;
    }
    return n;
}

bool Recall_Sells(u16 item)
{
    RecallDef k;
    for (int n = 0; Nth(n, &k); n++) {
        if (gQuest.state[k.quest] != QS_DONE)
            continue;
        const DropTier *t = &gMobDrops[k.species].tier[0];
        for (int i = 0; i < t->count; i++)
            if (gDropEntries[t->first + i].item == item)
                return Drops_Missing(item);
    }
    return false;
}

bool Recall_Today(const RecallDef *r) { return sDay == Today() && (sMask >> BitOf(r) & 1); }

int Recall_Level(const RecallDef *r)
{
    int own = gLevels[r->level].bosses[r->boss].level;
    return gPlayer.level > own ? gPlayer.level : own;
}

void Recall_Go(const RecallDef *r)
{
    sNow = sHeld = *r;
    sClock = 0;
    Fx_Spawn(FX_SPARKLE, FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - gPlayer.body.h * 2 / 3, false);
    gMapCause = "recall";
    Game_ChangeMap(r->level);
}

bool Recall_Wants(int quest, MobId species)
{
    return sNow.quest != QUEST_NONE && quest == sNow.quest && species == sNow.species && gLevel.info &&
           gLevel.info - gLevels == sNow.level;
}

// King August called back came with the Abomination, whose quest was taken and lies on the same map. Held
// for the whole visit: nothing rises on a hero who has just won and picks up the drops.
bool Recall_Holds(int quest)
{
    return sHeld.quest != QUEST_NONE && quest != sHeld.quest && gLevel.info && gLevel.info - gLevels == sHeld.level;
}

void Recall_OnMapChange(void)
{
    if (sNow.quest != QUEST_NONE && (!gLevel.info || gLevel.info - gLevels != sNow.level))
        sNow.quest = QUEST_NONE;
    if (sNow.quest == QUEST_NONE)
        sHeld.quest = QUEST_NONE;                       // (a load of any map after the win, or away from the battle)
}

void Recall_OnKill(MobId species)
{
    if (sNow.quest == QUEST_NONE)
        return;
    MobId s = sNow.species;                             // (King August, the Abomination: beaten as their last face)
    for (int k = 0; k < 4 && s != species; k++) {
        const BossFightDef *bf = Mob_BossFight(s);
        if (!bf || bf->becomes == MOB_NONE)
            return;
        s = bf->becomes;
    }
    if (s != species)
        return;
    if (sDay != Today()) {
        sDay = Today();
        sMask = 0;
    }
    bool first = !(sMask >> BitOf(&sNow) & 1);
    sMask |= 1u << BitOf(&sNow);
    u32 ds = sClock / 6;                                // (60 frames a second)
    ds = ds < 1 ? 1 : ds > 0xFFFF ? 0xFFFF : ds;
    RecallBest *b = BestOf(sNow.species, true);
    bool record = b && b->ds && ds < b->ds;             // (a first time is kept, but beats nothing)
    if (b && (!b->ds || record))
        b->ds = (u16)ds;
    if (first)
        Drops_Talismans(RECALL_TAL + (record ? RECALL_TAL_BEST : 0), record ? "New best time! " : "");
    sClock = 0;
    sNow.quest = QUEST_NONE;
    if (gTest.on)
        Log("test: past battle won, mask %lx, %lu ds", (unsigned long)sMask, (unsigned long)ds);
    Save_RequestSoon();
}

void Recall_Capture(u32 *day, u32 *mask, RecallBest best[RECALL_MAX])
{
    *day = sDay;
    *mask = sMask;
    memcpy(best, sBest, sizeof sBest);
}

void Recall_Apply(u32 day, u32 mask, const RecallBest *best)
{
    sDay = day;
    sMask = mask;
    sNow.quest = sHeld.quest = QUEST_NONE;
    sClock = 0;
    if (best)
        memcpy(sBest, best, sizeof sBest);
    else
        memset(sBest, 0, sizeof sBest);
}
