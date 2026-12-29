// God's Favor: see favor.h.
#include "favor.h"
#include <stdio.h>
#include <string.h>

#include "quest.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"

_Static_assert(GOD_COUNT <= GOD_SAVE_MAX, "raise GOD_SAVE_MAX (and SAVE_VERSION)");

static u8 sEarned[GOD_COUNT], sTier[GOD_COUNT];

void Favor_Reset(void)
{
    memset(sEarned, 0, sizeof sEarned);
    memset(sTier, 0, sizeof sTier);
}

void Favor_Add(u8 god, u8 n)
{
    if (god >= GOD_COUNT || !n)
        return;
    sEarned[god] = (u8)(sEarned[god] + n > 255 ? 255 : sEarned[god] + n);
    if (Favor_GodShown(god)) {                      // (before the Pantheon, favor gathers unannounced)
        char b[48];
        snprintf(b, sizeof b, "+%u favor: %s", n, gGods[god].name);
        Ui_Toast(b, TC_GOLD);
    }
    Save_RequestSoon();
}

u8 Favor_Earned(u8 god) { return god < GOD_COUNT ? sEarned[god] : 0; }
u8 Favor_Tier(u8 god) { return god < GOD_COUNT ? sTier[god] : 0; }

u8 Favor_Free(u8 god)
{
    if (god >= GOD_COUNT)
        return 0;
    int spent = 0;
    for (u8 t = 0; t < sTier[god]; t++)
        spent += gGods[god].tier[t].cost;
    return (u8)(sEarned[god] > spent ? sEarned[god] - spent : 0);
}

bool Favor_Revealed(void) { return Quest_Flag(GOD_REVEAL_FLAG); }

bool Favor_GodShown(u8 god)
{
    return god < GOD_COUNT && Favor_Revealed() && (!gGods[god].secret || sEarned[god] || sTier[god]);
}

bool Favor_TierShown(u8 god, u8 t) { return Favor_GodShown(god) && t <= sTier[god]; }

// the second blessing waits for the end of Act 1, the third for Act 2
static bool ActDone(u8 t) { return t == 0 || Quest_Flag(t == 1 ? GOD_ACT_FLAG_1 : GOD_ACT_FLAG_2); }

void Favor_Settle(void)
{
    bool moved = false;
    for (u8 g = 0; g < GOD_COUNT; g++)
        while (sTier[g]) {
            int spent = 0;
            for (u8 t = 0; t < sTier[g]; t++)
                spent += gGods[g].tier[t].cost;
            if (spent <= sEarned[g] && ActDone(sTier[g] - 1))
                break;
            sTier[g]--;
            moved = true;
        }
    if (moved)
        Player_RecalcStats();
}

const char *Favor_Why(u8 god, u8 t, char *buf, int n)
{
    if (god >= GOD_COUNT || t >= GOD_TIERS)
        return "-";
    if (t < sTier[god])
        return "Learned";
    if (t > sTier[god])
        return "Learn the one above";
    if (!ActDone(t)) {
        snprintf(buf, n, "After Act %u", t);
        return buf;
    }
    u8 cost = gGods[god].tier[t].cost;
    if (Favor_Free(god) < cost) {
        snprintf(buf, n, "Favor %u/%u", Favor_Free(god), cost);
        return buf;
    }
    return NULL;
}

bool Favor_Learn(u8 god)
{
    char b[24];
    if (!Favor_GodShown(god) || sTier[god] >= GOD_TIERS || Favor_Why(god, sTier[god], b, sizeof b))
        return false;
    const BlessingDef *t = &gGods[god].tier[sTier[god]];
    sTier[god]++;
    char m[56];
    snprintf(m, sizeof m, "%s's blessing: %s", gGods[god].name, t->name);
    Ui_Toast(m, TC_GOLD);
    Player_RecalcStats();
    Save_RequestSoon();
    return true;
}

void Favor_AddMods(StatBlock *s)
{
    for (u8 g = 0; g < GOD_COUNT; g++)
        for (u8 t = 0; t < sTier[g]; t++) {
            const BlessingDef *b = &gGods[g].tier[t];
            for (u8 m = 0; m < b->modCount; m++)
                s->v[b->mods[m].stat] += b->mods[m].value;
            for (u8 m = 0; m < b->badCount; m++)
                s->v[b->bad[m].stat] += b->bad[m].value;
        }
}

u16 Favor_DrainPerMille(void)
{
    u16 d = 0;
    for (u8 g = 0; g < GOD_COUNT; g++)
        for (u8 t = 0; t < sTier[g]; t++)
            d += gGods[g].tier[t].drain;
    return d;
}

void Favor_Capture(GodSave out[GOD_SAVE_MAX])
{
    memset(out, 0, sizeof(GodSave) * GOD_SAVE_MAX);
    for (u8 g = 0; g < GOD_COUNT; g++)
        out[g] = (GodSave){ gGods[g].hash, sEarned[g], sTier[g], { 0, 0 } };
}

void Favor_Apply(const GodSave in[GOD_SAVE_MAX])
{
    Favor_Reset();
    for (int i = 0; i < GOD_SAVE_MAX; i++)
        for (u8 g = 0; g < GOD_COUNT && in[i].hash; g++)
            if (gGods[g].hash == in[i].hash) {
                sEarned[g] = in[i].earned;
                sTier[g] = in[i].tier > GOD_TIERS ? GOD_TIERS : in[i].tier;
            }
}
