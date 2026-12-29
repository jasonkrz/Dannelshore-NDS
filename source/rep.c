#include "rep.h"
#include <stdio.h>

#include "folk.h"
#include "level.h"
#include "mail.h"
#include "onramp.h"
#include "player.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

static s32 sPts[REP_TOWN_COUNT > 0 ? REP_TOWN_COUNT : 1];   // signed: below 0 is bad standing
static u32 sEpoch = 1;

// the tiers cost more: a zone's quests and errands carry a hero to Honored, Revered and Exalted take
// dungeon farming and the board's daily / weekly work (was 200 / 800 / 2500 / 6000)
static const u32 kAt[REP_TIER_COUNT] = { 0, 500, 1800, 5000, 12000 };
static const char *const kName[REP_TIER_COUNT] = { "Stranger", "Friendly", "Honored", "Revered", "Exalted" };
static const u8 kDisc[REP_TIER_COUNT] = { 0, 5, 10, 15, 20 };

int Rep_Here(void)
{
    if (!gLevel.info || gLevel.info->rep >= REP_TOWN_COUNT)
        return -1;
    return gLevel.info->rep;
}

s32 Rep_Points(int t) { return t >= 0 && t < REP_TOWN_COUNT ? sPts[t] : 0; }
u32 Rep_Epoch(void) { return sEpoch; }
u32 Rep_TierAt(u8 tier) { return kAt[tier < REP_TIER_COUNT ? tier : REP_TIER_COUNT - 1]; }
const char *Rep_TierName(u8 tier) { return kName[tier < REP_TIER_COUNT ? tier : 0]; }

u8 Rep_Tier(int t)
{
    s32 p = Rep_Points(t);
    u8 tier = 0;
    while (tier + 1 < REP_TIER_COUNT && p >= (s32)kAt[tier + 1])
        tier++;
    return tier;
}

u8 Rep_Discount(int t) { return t < 0 ? 0 : kDisc[Rep_Tier(t)]; }

static const char *const kBad[REP_BAD_COUNT] = { "", "Disliked", "Hostile", "Hated" };
static const u8 kMarkup[REP_BAD_COUNT] = { 0, 10, 25, 0 };   // Hated: no trade (npc.c)

u8 Rep_Bad(int t)
{
    s32 p = Rep_Points(t);
    return p <= REP_HATED_AT ? REP_BAD_HATED : p <= REP_HOSTILE_AT ? REP_BAD_HOSTILE :
           p <= REP_DISLIKED_AT ? REP_BAD_DISLIKED : REP_BAD_NONE;
}
bool Rep_Hostile(int t) { return t >= 0 && Rep_Bad(t) >= REP_BAD_HOSTILE; }
const char *Rep_BadName(u8 bad) { return bad < REP_BAD_COUNT ? kBad[bad] : ""; }
const char *Rep_StandingName(int t) { u8 b = Rep_Bad(t); return b ? kBad[b] : kName[Rep_Tier(t)]; }
u8 Rep_Markup(int t) { return t < 0 ? 0 : kMarkup[Rep_Bad(t)]; }

bool Rep_Meets(int t, u8 req)
{
    if (t < 0 || t >= REP_TOWN_COUNT)
        return false;
    if (req >= REP_TIER_COUNT)                          // a bad standing, at least this bad
        return Rep_Bad(t) >= req - REP_TIER_COUNT;
    return Rep_Bad(t) == REP_BAD_NONE && Rep_Tier(t) >= req;
}
const char *Rep_ReqName(u8 req) { return req >= REP_TIER_COUNT ? Rep_BadName(req - REP_TIER_COUNT) : Rep_TierName(req); }

bool Rep_TownLevel(int l)
{
    if (l < 0 || l >= LEVEL_COUNT || gLevels[l].rep >= REP_TOWN_COUNT)
        return false;
    const LevelInfo *li = &gLevels[l];
    return gRepTowns[li->rep].level == l || li->kind == ZKIND_DISTRICT || (li->kind == ZKIND_INTERIOR && li->town);
}

bool Rep_HostileLevel(int l) { return Rep_TownLevel(l) && Rep_Hostile(gLevels[l].rep); }

// the toast for a move between standings: "Encampment: Hated" (worse: red), "Oakhaven: Friendly!" (better)
static void Moved(int t, u8 tierWas, u8 badWas)
{
    u8 tier = Rep_Tier(t), bad = Rep_Bad(t);
    if (tier == tierWas && bad == badWas)
        return;
    sEpoch++;
    Player_RecalcStats();                               // gear that needs a standing (items.json req_rep) on / off
    char b[48];
    bool worse = bad > badWas || tier < tierWas;
    snprintf(b, sizeof b, worse ? "%s: %s" : "%s: %s!", gRepTowns[t].name, Rep_StandingName(t));
    if (bad != badWas || Onramp_Told(ONRAMP_REP))       // a new hero: summed up at Lv 6, bad standing never waits
        Ui_Toast(b, worse ? TC_RED : TC_EPIC);
    if (!bad && tier > tierWas)
        Folk_News(CHAT_REP, tier, t);
    if (!bad && tier > tierWas)
        Mail_OnRepTier(t, tier);                        // the town writes (no gift)
    Save_RequestSoon();
}

void Rep_Add(int t, u32 pts)
{
    if (t < 0 || t >= REP_TOWN_COUNT || !pts)
        return;
    u8 tw = Rep_Tier(t), bw = Rep_Bad(t);
    s64 v = (s64)sPts[t] + pts;
    sPts[t] = v > REP_CEIL ? REP_CEIL : (s32)v;
    Moved(t, tw, bw);
}

void Rep_Lose(int t, u32 pts)
{
    if (t < 0 || t >= REP_TOWN_COUNT || !pts)
        return;
    u8 tw = Rep_Tier(t), bw = Rep_Bad(t);
    if (pts == REP_LOSS_TO_STRANGER) {                  // an atonement: back to Stranger, never down
        if (sPts[t] < 0)
            sPts[t] = 0;
        if (Rep_Tier(t) != tw || Rep_Bad(t) != bw)
            Moved(t, tw, bw);
        return;
    }
    if (pts == REP_LOSS_TO_HATED)                       // a betrayal: Hated, whatever you had
        sPts[t] = REP_FLOOR;
    else if (pts == REP_LOSS_TO_HOSTILE) {              // Hostile, whatever you had (never back up from Hated)
        if (sPts[t] > REP_HOSTILE_AT)
            sPts[t] = REP_HOSTILE_AT;
    }
    else {
        s64 v = (s64)sPts[t] - pts;
        sPts[t] = v < REP_FLOOR ? REP_FLOOR : (s32)v;
    }
    if (Rep_Tier(t) != tw || Rep_Bad(t) != bw) {
        Moved(t, tw, bw);
        return;
    }
    char b[64], m[16];
    Ui_FormatThousands(m, sizeof m, pts);               // the result: "Valkyrie Encampment -2,500"
    snprintf(b, sizeof b, "%s -%s", gRepTowns[t].name, m);
    if (Onramp_Told(ONRAMP_REP))
        Ui_Toast(b, TC_RED);
    Save_RequestSoon();
}

void Rep_Capture(RepSave out[REP_SAVE_MAX])
{
    for (int i = 0; i < REP_SAVE_MAX; i++)
        out[i] = i < REP_TOWN_COUNT ? (RepSave){ gRepTowns[i].hash, (u32)sPts[i] } : (RepSave){ 0, 0 };
}

void Rep_Apply(const RepSave in[REP_SAVE_MAX])
{
    Folk_News(NEWS_NONE, 0, -1);                        // (a hero is loaded)
    for (int t = 0; t < REP_TOWN_COUNT; t++) {
        sPts[t] = 0;
        for (int i = 0; i < REP_SAVE_MAX; i++)
            if (in[i].hash && in[i].hash == gRepTowns[t].hash)
                sPts[t] = (s32)in[i].pts < REP_FLOOR ? REP_FLOOR : (s32)in[i].pts;
    }
    sEpoch++;
}
