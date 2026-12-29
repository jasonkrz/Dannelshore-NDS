// Gear powers, Ember Dust and the smith's work on them: see gearpower.h and docs/GEAR_POWERS.md.
#include "gearpower.h"
#include <string.h>

#include "bossfight.h"
#include "feel.h"
#include "dmgnum.h"
#include "fixed.h"
#include "fx.h"
#include "gearlevel.h"
#include "heirloom.h"
#include "inventory.h"
#include "life.h"
#include "loadout.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "skill.h"
#include "storage.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

_Static_assert(GEAR_POWER_COUNT <= sizeof gStorage.powers * 8, "Storage.powers has a bit for each");
_Static_assert(SLAY_GROUPS <= 32, "ItemData.bane has 5 bits");

s16 gPw[PWX_COUNT], gPw2[PWX_COUNT];
static u8 sWorn[PW_WORN];               // the powers at work, index + 1
static u32 sWorking;                    // the slots they are on
static u8 sBane[SLAY_GROUPS];           // + % per slayer group
static bool sAnyBane, sHitPow;          // anything for Pw_HitPct to add up
static StatMod sMod[PW_WORN];           // the ones that are a plain stat
static u8 sMods;
static u8 sElem[PW_WORN], sElemPart[PW_WORN], sElems;   // the elements part of a blow becomes, and how much
static s16 sElemPct;                    // + % damage they bring

int Pw_Teaches(u16 item)
{
    for (int p = 0; p < GEAR_POWER_COUNT; p++)
        if (gGearPowers[p].item == item)
            return p;
    return -1;
}

bool Pw_Known(int p) { return p >= 0 && p < GEAR_POWER_COUNT && (gStorage.powers[p >> 5] >> (p & 31) & 1); }

int Pw_KnownCount(void)
{
    int n = 0;
    for (int p = 0; p < GEAR_POWER_COUNT; p++)
        n += Pw_Known(p);
    return n;
}

static bool Carries(int slot)           // a worn piece with a power this game knows
{
    u16 it = gPlayer.equip[slot];
    return it != ITEM_NONE && gPlayer.equipEnh[slot].pw && gPlayer.equipEnh[slot].pw <= GEAR_POWER_COUNT && Player_ItemRepOk(it);
}

int Pw_WornPieces(void)
{
    int n = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        n += Carries(s);
    return n;
}

bool Pw_Working(int slot) { return slot >= 0 && slot < SLOT_COUNT && (sWorking >> slot & 1); }

// ------------------------------------------------------------------ what is worn

void Pw_Refresh(void)
{
    memset(gPw, 0, sizeof gPw);
    memset(gPw2, 0, sizeof gPw2);
    memset(sWorn, 0, sizeof sWorn);
    memset(sBane, 0, sizeof sBane);
    sWorking = 0;
    sAnyBane = false;
    sMods = 0;
    int n = 0;
    for (int s = 0; s < SLOT_COUNT; s++) {
        u16 it = gPlayer.equip[s];
        if (it == ITEM_NONE || !Player_ItemRepOk(it))
            continue;
        u8 g = gItems[it].bane;
        if (g && g < SLAY_GROUPS) {
            sBane[g] = (u8)(sBane[g] + PW_BANE_PCT > PW_BANE_MAX ? PW_BANE_MAX : sBane[g] + PW_BANE_PCT);
            sAnyBane = true;
        }
        if (n >= PW_WORN || !Carries(s))
            continue;
        u8 p = gPlayer.equipEnh[s].pw;
        bool twice = false;
        for (int k = 0; k < n; k++)
            twice |= sWorn[k] == p;
        if (twice)
            continue;
        sWorn[n++] = p;
        sWorking |= 1u << s;
        const GearPower *d = &gGearPowers[p - 1];
        if (d->fx == PWX_STAT)
            sMod[sMods++] = (StatMod){ .stat = d->stat, .value = d->v };
        else
            gPw[d->fx] = d->v, gPw2[d->fx] = d->v2;
    }
    static const u8 kFx[5][2] = { { PWX_HOLY, ELEM_HOLY }, { PWX_COLD, ELEM_COLD }, { PWX_LIGHTNING, ELEM_LIGHTNING }, { PWX_FIRE, ELEM_FIRE },
                                  { PWX_NECROTIC, ELEM_NECROTIC } };
    sElems = sElemPct = 0;
    for (int k = 0; k < 5; k++)                     // (elements)
        if (gPw[kFx[k][0]] && sElems < PW_WORN) {
            sElem[sElems] = kFx[k][1];
            sElemPart[sElems++] = (u8)gPw2[kFx[k][0]];
            sElemPct += gPw[kFx[k][0]];
        }
    sHitPow = gPw[PWX_FINISH] || gPw[PWX_FIRST] || gPw[PWX_CORNERED] || gPw[PWX_FLIERS] || gPw[PWX_STREAK] || gPw[PWX_BEHIND] ||
              gPw[PWX_VS_BURN] || gPw[PWX_VS_CHILL] || gPw[PWX_RIPOSTE];
}

// ------------------------------------------------------------------ at work

static u16 sWindT, sRiposteT, sStreakT, sQuiet;     // frames
static u16 sSecondT, sDefyT;                        // until they work again
static u8 sStreak;
static s32 sWard;                                   // Ward of Dawn: HP it still takes

void Pw_Clear(void)
{
    sWindT = sRiposteT = sStreakT = sQuiet = sSecondT = sDefyT = 0;
    sStreak = 0;
    sWard = 0;
}

void Pw_AddMods(StatBlock *s)
{
    for (int i = 0; i < sMods; i++)
        s->v[sMod[i].stat] += sMod[i].value;
    if (sWindT)
        s->v[STAT_SPEED] += gPw[PWX_WIND];
}

void Pw_Update(void)
{
    if (sWindT && --sWindT == 0)
        Player_RecalcStats();
    if (sRiposteT) sRiposteT--;
    if (sStreakT && --sStreakT == 0) sStreak = 0;
    if (sSecondT) sSecondT--;
    if (sDefyT) sDefyT--;
    if (!gPw[PWX_WARD]) {
        sWard = 0;
        sQuiet = 0;
    } else if (!sWard && gPlayer.hp > 0 && ++sQuiet >= gPw2[PWX_WARD] * 60) {
        sQuiet = 0;
        sWard = Player_MaxHp() * gPw[PWX_WARD] / 100;
        Fx_Spawn(FX_SHIELD, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 14, false);
    }
}

bool Pw_Chance(int fx) { return gPw[fx] && (s32)Rng_Range(100) < gPw[fx]; }

int Pw_BanePct(MobId sp)
{
    int pct = sAnyBane ? sBane[gMobSlay[sp][0]] + sBane[gMobSlay[sp][1]] : 0;       // (group 0 is always 0)
    return pct > PW_BANE_MAX ? PW_BANE_MAX : pct;
}

s32 Pw_HitPct(const Mob *m, s32 maxHp, s8 dir)
{
    s32 pct = Pw_BanePct(m->species) + sElemPct;
    if (!sHitPow)
        return pct;
    if (m->hp >= maxHp)
        pct += gPw[PWX_FIRST];
    if (gPw[PWX_FINISH] && (s64)m->hp * 100 < (s64)maxHp * gPw2[PWX_FINISH])
        pct += gPw[PWX_FINISH];
    if (gPw[PWX_CORNERED] && (s64)gPlayer.hp * 100 < (s64)Player_MaxHp() * gPw2[PWX_CORNERED])
        pct += gPw[PWX_CORNERED];
    if (gPw[PWX_FLIERS] && Mob_IsFlier(m))
        pct += gPw[PWX_FLIERS];
    if (m->dir == dir)                              // it looks the way the blow travels: from behind
        pct += gPw[PWX_BEHIND];
    if (m->burn)
        pct += gPw[PWX_VS_BURN];
    if (m->chill)
        pct += gPw[PWX_VS_CHILL];
    if (sStreakT)
        pct += gPw[PWX_STREAK] * sStreak;
    if (sRiposteT)
        pct += gPw[PWX_RIPOSTE];
    return pct;
}

// part of the blow is another element: each part is worth what its own element is
s32 Pw_ElemPm(MobId sp, bool boss, u8 element)
{
    s32 pm = Combat_ElemPm(sp, boss, element);
    if (!sElems)
        return pm;
    s32 left = 100, sum = 0;
    for (int k = 0; k < sElems; k++) {
        s32 part = sElemPart[k] < left ? sElemPart[k] : left;
        sum += part * Combat_ElemPm(sp, boss, sElem[k]);
        left -= part;
    }
    return (sum + left * pm) / 100;
}

u16 Pw_DotTicks(u16 ticks) { return (u16)(ticks + gPw[PWX_DOT_TIME] * 60); }

#define DOT_PCT   15        // Viper's Kiss, Ember Touch: % of the hit a second
#define BLEED_PCT 10        // Ragged Edge
static void Dot(s32 *per, u16 *left, s32 dealt, int pct, int secs, s32 pm)     // pm: weak to its element, or not
{
    s32 d = (s32)((s64)dealt * pm / 1000) * pct / 100 * (100 + gPlayer.stats.v[STAT_DOT_PCT]) / 100;
    u16 t = Pw_DotTicks((u16)(secs * 60 * pm / 1000));
    if (d < 1)
        d = 1;
    if (d > *per || !*left)                         // (the stronger one stays, as a skill's)
        *per = d;
    if (t > *left)
        *left = t;
}

static s32 ElemPm(const Mob *m, u8 e) { return Combat_ElemPm(m->species, m->boss || m->world || m->festBoss, e); }

void Pw_OnHit(Mob *m, s32 dealt, bool crit)
{
    if (Pw_Chance(PWX_POISON))
        Dot(&m->poisonDmg, &m->poison, dealt, DOT_PCT, gPw2[PWX_POISON], ElemPm(m, ELEM_POISON));
    if (Pw_Chance(PWX_BURN))
        Dot(&m->burnDmg, &m->burn, dealt, DOT_PCT, gPw2[PWX_BURN], ElemPm(m, ELEM_FIRE));
    if (Pw_Chance(PWX_SHOCK)) {
        u16 t = (u16)(gPw2[PWX_SHOCK] * 60 * ElemPm(m, ELEM_LIGHTNING) / 1000);
        m->shock = t > m->shock ? t : m->shock;
    }
    if (!crit)
        return;
    if (gPw[PWX_CRIT_CHILL]) {
        u16 t = (u16)(gPw[PWX_CRIT_CHILL] * 60 * ElemPm(m, ELEM_COLD) / 1000);
        m->chill = t > m->chill ? t : m->chill;
    }
    if (gPw[PWX_CRIT_BLEED])
        Dot(&m->bleedDmg, &m->bleed, dealt, BLEED_PCT, gPw[PWX_CRIT_BLEED], ElemPm(m, ELEM_BLEED));
}

void Pw_OnKill(void)
{
    if (gPlayer.hp <= 0)
        return;
    if (gPw[PWX_KILL_HP]) {
        s32 max = Player_MaxHp(), hp = gPlayer.hp + max * gPw[PWX_KILL_HP] / 100;
        gPlayer.hp = hp > max ? max : hp;
    }
    if (gPw[PWX_KILL_MP]) {
        s32 max = Player_MaxMp(), mp = gPlayer.mp + max * gPw[PWX_KILL_MP] / 100;
        gPlayer.mp = mp > max ? max : mp;
    }
    if (gPw[PWX_STREAK]) {
        if (sStreak < gPw2[PWX_STREAK])
            sStreak++;
        sStreakT = 600;
    }
    if (gPw[PWX_ECHO])
        for (int i = 0; i < MAX_CLASS_SKILLS; i++) {
            u32 cut = gPw[PWX_ECHO] * 60u;
            gPlayer.skillCd[i] = gPlayer.skillCd[i] > cut ? gPlayer.skillCd[i] - cut : 0;
        }
    if (gPw[PWX_WIND]) {
        bool was = sWindT != 0;
        sWindT = (u16)(gPw2[PWX_WIND] * 60);
        if (!was)
            Player_RecalcStats();
    }
}

void Pw_OnDodge(void)
{
    if (gPw[PWX_RIPOSTE])
        sRiposteT = (u16)(gPw2[PWX_RIPOSTE] * 60);
}

bool Pw_Evades(void) { return Pw_Chance(PWX_EVADE); }

s32 Pw_Blow(s32 dmg)
{
    sQuiet = 0;
    dmg = Pw_Less(PWX_SKIN, dmg);
    if (sWard && dmg > 0) {
        s32 a = dmg < sWard ? dmg : sWard;
        sWard -= a;
        dmg -= a;
    }
    return dmg;
}

// (as Skill_CheatDeath: with a boss engaged one save a fight, whatever gives it)
bool Pw_Defies(void)
{
    if (!gPw[PWX_DEFY] || sDefyT || BossFight_SaveSpent())
        return false;
    gPlayer.hp = Player_MaxHp() / 5 > 0 ? Player_MaxHp() / 5 : 1;
    sDefyT = (u16)(gPw[PWX_DEFY] * 3600);
    BossFight_SaveUsed("Defy Death");
    Fx_Spawn(FX_AURA_GOLD, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 4, false);
    Ui_ToastNow("Defied death", TC_GOLD);
    return true;
}

void Pw_AfterBlow(void)
{
    s32 max = Player_MaxHp();
    if (!gPw[PWX_SECOND_WIND] || sSecondT || gPlayer.hp <= 0 || (s64)gPlayer.hp * 100 >= (s64)max * gPw2[PWX_SECOND_WIND])
        return;
    s32 up = max * gPw[PWX_SECOND_WIND] / 100;
    gPlayer.hp += up;
    sSecondT = 3600;
    DmgNum_Spawn(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - gPlayer.body.h - 20, up, DMG_HEAL);
    Fx_Spawn(FX_SPARKLE, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 20, false);
}

int Pw_Knob(int skill, int knob)
{
    switch (knob) {
    case LTK_BAR:   return skill == LIFE_FISHING ? gPw[PWX_REEL] : 0;
    case LTK_GLINT: return skill == LIFE_MINING ? gPw[PWX_GLINT] : 0;
    case LTK_CUT:   return skill == LIFE_LOGGING ? gPw[PWX_CUT] : 0;
    case LTK_ZONE:  return skill == LIFE_HERBS || skill == LIFE_FARMING ? gPw[PWX_ZONE] : 0;
    }
    return 0;
}

// ------------------------------------------------------------------ the smith

const char *Pw_WhyNotBreak(int idx)
{
    u16 item = gInv.slot[ITYPE_EQUIP][idx].item;
    const ItemEnh *e = &gInv.enh[idx];
    if (item >= ITEM_COUNT || gItems[item].type != ITYPE_EQUIP)
        return "Not gear";
    if (Heirloom_Of(item) >= 0)
        return "An heirloom";
    if (Life_ToolSkill(item) >= 0)
        return "A tool";
    if (Enh_Fav(e))
        return "A favourite";
    if (Loadout_Holds(item, e) >= 0)
        return "A loadout uses it";
    return NULL;
}

bool Pw_BreakAsk(int idx) { return Inv_Precious(gInv.slot[ITYPE_EQUIP][idx].item, &gInv.enh[idx]); }

int Pw_Dust(u16 item)
{
    const ItemData *it = &gItems[item];
    return Pw_Plus(PWX_DUST, 2 + it->reqLevel / 10 + 3 * it->rarity);
}

static void DustAdd(int n)
{
    gStorage.dust = gStorage.dust + n > 999999 ? 999999 : gStorage.dust + n;
    gStorageStamp++;
}

bool Pw_Break(int idx, bool *learned)
{
    u16 item = gInv.slot[ITYPE_EQUIP][idx].item;
    *learned = false;
    if (Pw_WhyNotBreak(idx) || !Save_MoveBegin())
        return false;
    int p = Pw_Teaches(item);
    bool fresh = p >= 0 && !Pw_Known(p);
    DustAdd(Pw_Dust(item));
    if (fresh)
        gStorage.powers[p >> 5] |= 1u << (p & 31);
    Inv_RemoveAt(ITYPE_EQUIP, (u8)idx, 1);
    if (!Save_MoveEnd(true, true))                  // (the vault first: dust and power are the account's)
        return false;
    *learned = fresh;
    return true;
}

int Pw_SetCost(u16 item) { return 10 + gItems[item].reqLevel / 5; }

// the piece changes and dust is paid: both on the card, or neither
static bool Work(u16 item, ItemEnh *e, u8 pw, u8 up, int cost)
{
    if ((u32)cost > gStorage.dust || !Save_MoveBegin())
        return false;
    const u16 old = Loadout_Print(item, e);
    e->pw = pw;
    e->up = up;
    DustAdd(-cost);
    const u16 now = Loadout_Print(item, e);
    Loadout_Repoint(item, old, now);
    gInvStamp++;
    Player_RecalcStats();
    bool ok = Save_MoveEnd(true, false);
    if (!ok)
        Loadout_Repoint(item, now, old);            // (Save_MoveEnd put the piece back; the loadouts follow)
    Player_RecalcStats();
    return ok;
}

bool Pw_Set(u16 item, ItemEnh *e, int p)
{
    if (p >= 0 && (!Pw_Known(p) || Pw_Of(e) == p))
        return false;
    return Work(item, e, (u8)(p + 1), e->up, p >= 0 ? Pw_SetCost(item) : 0);
}

int Pw_RaiseCost(u16 item, const ItemEnh *e)
{
    int to = Gear_RaiseTo(item, e);
    return to ? (to - Gear_RaisedLv(item, e) + 1) / 2 + 5 * gItems[item].rarity : 0;
}

bool Pw_Raise(u16 item, ItemEnh *e)
{
    int to = Gear_RaiseTo(item, e);
    return to && Work(item, e, e->pw, (u8)to, Pw_RaiseCost(item, e));
}
