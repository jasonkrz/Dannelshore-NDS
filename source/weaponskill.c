// Weapon Skills: see weaponskill.h.
#include "weaponskill.h"

#include <stdio.h>
#include <string.h>

#include "level.h"
#include "player.h"
#include "skill.h"
#include "talent.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

_Static_assert(WEAPON_TYPE_COUNT <= WSKILL_MAX, "more weapon types than the save holds (save.h weaponSkill)");

static u16 sRank[WSKILL_MAX];           // 0 = never used: counts as rank 1
static u16 sHits;                       // towards the next point of the type in hand (not saved)
static u8 sHitType;

u16 WeaponSkill_Cap(void) { return (u16)(gPlayer.level * WSKILL_PER_LEVEL); }

u16 WeaponSkill_Rank(int type)
{
    u16 r = type >= 0 && type < WEAPON_TYPE_COUNT ? sRank[type] : 0, cap = WeaponSkill_Cap();
    return r < 1 ? 1 : r > cap ? cap : r;
}

s32 WeaponSkill_Acc(int type) { return WeaponSkill_Rank(type) / WSKILL_PER_ACC; }

static bool Wields(int t)                       // (player.c Player_CanEquip, by type)
{
    const ClassData *c = &gClasses[gPlayer.classId];
    if (t == Player_WeaponType() || t == c->unarmed || Talent_SpecGrants((u8)t))
        return true;
    if (gPlayer.classId == CLASS_HOMESTEADER || (c->noWeapons && Skill_Unlocked(UNLOCK_WEAPONS)))
        return t != WEAPON_HOOVES;
    return !c->noWeapons && (gWeaponTypes[t].classMask & BIT(gPlayer.classId)) != 0;
}

int WeaponSkill_List(u8 types[WSKILL_MAX])
{
    int n = 0, hand = Player_WeaponType(), bare = gClasses[gPlayer.classId].unarmed;
    types[n++] = (u8)hand;
    for (int t = 0; t < WEAPON_TYPE_COUNT; t++)
        if (t != hand && t != bare && Wields(t))
            types[n++] = (u8)t;
    if (bare != hand)
        types[n++] = (u8)bare;                  // bare hands last
    return n;
}

void WeaponSkill_OnHit(int mobLevel)
{
    int t = Player_WeaponType();
    u16 r = WeaponSkill_Rank(t), cap = WeaponSkill_Cap();
    if (r >= cap || mobLevel < gPlayer.level - WSKILL_NEAR)
        return;
    if (sHitType != t) {
        sHitType = (u8)t;
        sHits = 0;
    }
    sHits += r * 2 < cap ? 5 : r * 5 < cap * 4 ? 2 : 1;     // far below the cap: faster
    u16 need = 4 + r / 25;                      // hits a point
    if (sHits < need)
        return;
    sHits -= need;
    sRank[t] = ++r;
    if (r % WSKILL_PER_ACC == 0)
        Player_RecalcStats();
    if (r % 10 == 0) {
        char b[48];
        snprintf(b, sizeof b, "%s skill %u", gWeaponTypes[t].name, r);
        Ui_Toast(b, TC_WHITE);
    }
}

void WeaponSkill_Reset(void)
{
    memset(sRank, 0, sizeof sRank);
    sHits = 0;
}

void WeaponSkill_FillOld(void)
{
    WeaponSkill_Reset();
    for (int t = 0; t < WEAPON_TYPE_COUNT; t++)
        if (Wields(t))
            sRank[t] = WeaponSkill_Cap() * WSKILL_OLD_PCT / 100;
}

void WeaponSkill_Capture(u16 out[WSKILL_MAX]) { memcpy(out, sRank, sizeof sRank); }

void WeaponSkill_Apply(const u16 in[WSKILL_MAX])
{
    memcpy(sRank, in, sizeof sRank);
    sHits = 0;
}
