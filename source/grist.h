// Grist upgrades (premium shop): permanent ranks bought with Grist
// at full price (shop_discount never applies to Grist). Sold by Bouffon in Oakhaven's carnival
// (ui_shop.c), shown as skills in the
// web's centre once bought (WEB_GRIST, talent.c), listed on the Grist page (ui_grist.c, look only).
// First set: the "offline skills" for idle progress.
#pragma once
#include <nds.h>

enum GristUpgradeId {
    GU_OFFLINE_SHARE,       // +5% of the measured kill rate while away (5% -> 25%)
    GU_OFFLINE_CAP,         // +6 h counted away (12 h -> 24 h)
    GU_OFFLINE_SHINY,       // shinies can turn up while away
    GU_MOUNTED_COMBAT,      // attack from the saddle (otherwise attacking puts you on foot, mount.c)
    GU_SCRYING_ORB,         // every farm plot in the world tended from anywhere (ui_farm.c)
    GU_COUNT
};
#define GU_SAVE_SLOTS 8

typedef struct {
    const char *name, *desc;
    u8 maxRank;
    u16 cost[4];            // Grist for rank 1, 2, ...
    u16 icon;               // UiIcon (content/ui_icons.json grist)
} GristUpgrade;

extern const GristUpgrade gGristUpgrades[GU_COUNT];
extern u8 gGristRank[GU_SAVE_SLOTS];

u16 Grist_NextCost(int u);              // 0 = maxed
bool Grist_Buy(int u);                  // false = maxed / not enough Grist
void Grist_EffectText(int u, int rank, char *out, int n);   // what that rank gives, e.g. "15% while away"
