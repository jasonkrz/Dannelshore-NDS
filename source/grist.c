#include "grist.h"
#include <stdio.h>

#include "offline.h"
#include "player.h"
#include "save.h"
#include "ui_common.h"
#include "gen/assets.h"

const GristUpgrade gGristUpgrades[GU_COUNT] = {
    [GU_OFFLINE_SHARE] = { "Night Watch", "Auto-hunt keeps more of its pace while you're away.",
                           4, { 20, 40, 70, 100 }, UI_ICON_GRIST_NIGHT_WATCH },
    [GU_OFFLINE_CAP]   = { "Long Vigil", "More of your time away counts.",
                           2, { 30, 60 }, UI_ICON_GRIST_LONG_VIGIL },
    [GU_OFFLINE_SHINY] = { "Glimmer Lure", "Shinies can turn up while you're away.",
                           1, { 80 }, UI_ICON_GRIST_GLIMMER_LURE },
    [GU_MOUNTED_COMBAT] = { "Mounted Combat", "Fight from the saddle: attacks and skills no longer put you on foot.",
                           1, { 120 }, UI_ICON_GRIST_MOUNTED_COMBAT },
    [GU_SCRYING_ORB]   = { "Scrying Orb", "Every bed you ever dug, afloat in glass. Reach in: harvest, plant and water from anywhere.",
                           1, { 120 }, UI_ICON_GRIST_SCRYING_ORB },
};

u8 gGristRank[GU_SAVE_SLOTS];

u16 Grist_NextCost(int u)
{
    const GristUpgrade *g = &gGristUpgrades[u];
    return gGristRank[u] >= g->maxRank ? 0 : g->cost[gGristRank[u]];
}

bool Grist_Buy(int u)
{
    u16 c = Grist_NextCost(u);
    if (!c || gPlayer.grist < c)
        return false;
    gPlayer.grist -= c;                      // full price: no shop_discount on Grist
    gGristRank[u]++;
    Ui_HeaderDirty();
    Save_RequestSoon();
    return true;
}

void Grist_EffectText(int u, int rank, char *out, int n)
{
    switch (u) {
    case GU_OFFLINE_SHARE:
        snprintf(out, n, "%d%% pace away", OFFLINE_PCT + OFFLINE_PCT_STEP * rank);
        break;
    case GU_OFFLINE_CAP:
        snprintf(out, n, "%dh max away", (OFFLINE_CAP_SECS + OFFLINE_CAP_STEP * rank) / 3600);
        break;
    case GU_MOUNTED_COMBAT:
        snprintf(out, n, rank ? "Fight mounted" : "On foot to fight");
        break;
    case GU_SCRYING_ORB:
        snprintf(out, n, rank ? "Tend from afar" : "Tend on foot");
        break;
    default:
        snprintf(out, n, rank ? "Shinies away" : "No shinies");
        break;
    }
}
