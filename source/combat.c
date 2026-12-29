#include "combat.h"
#include "fixed.h"
#include "player.h"
#include "talent.h"
#include "gen/tables.h"

// was 99,999: a maxed hero ran
// into it in the last fights. Now only a guard for the s32 values; dmgnum.c writes 100,000 and up as 123K / 1.23M.
#define DMG_CAP 99999999

void Stats_Add(StatBlock *s, const StatMod *mods, u8 count)
{
    for (u8 i = 0; i < count; i++)
        s->v[mods[i].stat] += mods[i].value;
}

// M = (MasteryLevel/10 + 0.1) * 0.7  ->  per-mille: 70 * (level + 1)
static s32 MasteryPm(s32 level)
{
    return 70 * (clamp_s32(level, 0, 10) + 1);
}

static s64 ApplyPct(s64 v, s32 pct) { return v * (100 + pct) / 100; }

static s32 Secondary(const StatBlock *s, const WeaponTypeData *w)
{
    s32 q = 0;
    for (int i = 0; i < 4; i++)
        if (w->secondaryMask & BIT(i))
            q += s->v[STAT_STR + i];
    return q;
}

static u16 ActionMult(const WeaponTypeData *w, u8 action)
{
    if (action >= ACTION_COUNT || w->multX100[action] == 0)
        action = w->action;
    return w->multX100[action];
}

// Physical raw damage in whole points.
//   term(per-mille) = B + (Qroll*W + Secondary)/StatDiv + AP/APDiv
//   raw = S * WATK * term
// Qroll is drawn uniformly in [P*M, P] and B in [0.8, 1.0], independently.
static s32 PhysicalRaw(const StatBlock *s, const WeaponTypeData *w, const AttackSpec *atk, bool rollMin, bool rollMax)
{
    s32 P = s->v[w->primary];
    s32 Q = Secondary(s, w);
    s32 Wx = ActionMult(w, atk->action);
    s32 Mpm = MasteryPm(s->v[STAT_MASTERY]);
    s32 lo = P * Mpm;                         // primary * 1000 at mastery floor
    s32 qPm = rollMin ? lo : rollMax ? P * 1000 : lo + (s32)Rng_Range((u32)(P * 1000 - lo + 1));
    s32 bPm = rollMin ? 800 : rollMax ? 1000 : 800 + (s32)Rng_Range(201);
    s64 termPm = bPm + ((s64)qPm * Wx / 100 + (s64)Q * 1000) / 100 + (s64)s->v[STAT_ATTACK_POWER] * 1000 / 50;
    return (s32)((s64)atk->skillPct * (s->v[STAT_WATK] + atk->ammoAtt) * termPm / (100 * 1000));
}

// Magic: MagicTotal = INT/2 + MATK; MIN/MAX = S*MT*(1 + INT*{M,1}/125), uniform roll.
static s32 MagicRaw(const StatBlock *s, const AttackSpec *atk, bool rollMin, bool rollMax)
{
    s32 in = s->v[STAT_INT];
    s32 mt = in / 2 + s->v[STAT_MATK];
    s32 Mpm = MasteryPm(s->v[STAT_MASTERY]);
    s64 mn = (s64)atk->skillPct * mt * (125000 + (s64)in * Mpm) / (100 * 125000);
    s64 mx = (s64)atk->skillPct * mt * (125 + in) / (100 * 125);
    if (rollMin) return (s32)mn;
    if (rollMax || mx <= mn) return (s32)mx;
    return (s32)(mn + Rng_Range((u32)(mx - mn + 1)));
}

// A weapon family the hero's subclass brings off-class (Blademaster's greatsword on a samurai) reads the
// class's own stats (its AP stats: LUK and DEX for the samurai), not the family's (STR for swords).
static const WeaponTypeData *WeaponFor(u8 weaponType, WeaponTypeData *tmp)
{
    const WeaponTypeData *w = &gWeaponTypes[weaponType];
    u8 cls = gPlayer.classId;
    if ((w->classMask & BIT(cls)) || !Talent_SpecGrants(weaponType))
        return w;
    *tmp = *w;
    tmp->primary = gClasses[cls].apStat[0];
    tmp->secondaryMask = (u8)BIT(gClasses[cls].apStat[1] - STAT_STR);
    return tmp;
}

// how hard a plain blow of this hero lands on a boss with 41 DEF, crits averaged in: one number for the gear and
// stats on it (boon.c: the last two bosses' HP follows it)
s32 Combat_Might(const StatBlock *s, u8 weaponType, bool magic)
{
    s32 lo, hi;
    if (magic)
        Combat_MagicRange(s, &lo, &hi);
    else
        Combat_DamageRange(s, weaponType, &lo, &hi);
    s64 d = (s64)lo + hi;                               // (twice the middle: 100 at the end keeps the small ones apart)
    d = ApplyPct(ApplyPct(d, s->v[STAT_DMG_PCT]), s->v[STAT_BOSS_PCT]);
    d = d * 100 / (41 * (100 - clamp_s32(s->v[STAT_DEF_IGNORE_PCT], 0, 100)) / 100 + 100);
    d = d * (10000 + clamp_s32(s->v[STAT_CRIT_RATE], 0, 100) * s->v[STAT_CRIT_DMG]) / 10000;
    d = ApplyPct(d, s->v[STAT_FINAL_PCT]);
    return d < 1 ? 1 : d > 999999999 ? 999999999 : (s32)d;
}

void Combat_DamageRange(const StatBlock *s, u8 weaponType, s32 *minOut, s32 *maxOut)
{
    AttackSpec basic = { .skillPct = 100, .action = 0xFF, .hits = 1 };
    WeaponTypeData tmp;
    const WeaponTypeData *w = WeaponFor(weaponType, &tmp);
    *minOut = PhysicalRaw(s, w, &basic, true, false);
    *maxOut = PhysicalRaw(s, w, &basic, false, true);
}

void Combat_MagicRange(const StatBlock *s, s32 *minOut, s32 *maxOut)   // (beta B27) a caster's Hero page
{
    AttackSpec basic = { .skillPct = 100, .action = 0xFF, .hits = 1, .magic = true };
    *minOut = MagicRaw(s, &basic, true, false);
    *maxOut = MagicRaw(s, &basic, false, true);
}

// The hero's hit chance.
// A monster asks for the class's need at its level (classes.json acc_need, straight lines between every 10 levels);
// one above the hero for the need at the HERO's level and HIT_GAP_PCT % more a level, a boss for HIT_BOSS_GAP levels at most.
// Each % short of it loses HIT_SHORT_X10 / 10 %, down to HIT_MIN_PCT. The needs are set so that normal gear and a full weapon
// skill (weaponskill.h) without an ACC piece miss 10-15 % at Lv 20-60 and 5-8 % at Lv 100-120, and one ACC piece of the
// level covers it. docs/COMBAT.md; mirrored in tools/balance_sim.py hit_chance.
#define HIT_GAP_PCT   3
#define HIT_SHORT_X10 15
#define HIT_MIN_PCT   35
#define HIT_BOSS_GAP  5
s32 Combat_AccNeed(s32 level)
{
    const u16 *k = gClasses[gPlayer.classId].accNeed;
    level = clamp_s32(level, 0, 130);
    s32 i = level / 10 < 11 ? level / 10 : 11;
    return k[i] + (k[i + 1] - k[i]) * (level - 10 * i) / 10;
}

s32 Combat_HitPct(s32 acc, s32 playerLevel, s32 mobLevel, bool boss)
{
    s32 gap = mobLevel - playerLevel;
    if (boss && gap > HIT_BOSS_GAP)
        gap = HIT_BOSS_GAP;
    s32 need = gap > 0 ? Combat_AccNeed(playerLevel) * (100 + HIT_GAP_PCT * gap) / 100 : Combat_AccNeed(mobLevel);
    if (acc >= need)
        return 100;
    s32 pct = 100 - (need - acc) * 10 * HIT_SHORT_X10 / need;
    return pct < HIT_MIN_PCT ? HIT_MIN_PCT : pct;
}

s32 Combat_HitZone(int level)
{
    return Combat_HitPct(gPlayer.stats.v[STAT_ACC], gPlayer.level, gLevels[level].mobLvMax, false);
}

static s32 LevelScalePm(s32 mobLevel, s32 playerLevel)
{
    s32 gap = mobLevel - playerLevel;
    if (gap <= 0) return 1000;
    if (gap < 10) return 1000000 / (1000 + gap * gap * 5);
    return 1000000 / (1000 + gap * 50);
}


u8 gNecroPierce;
s32 Combat_ElemPm(MobId species, bool boss, u8 element)
{
    if (!element || species >= MOB_SPECIES_COUNT)
        return 1000;
    const u8 *e = gMobElem[species];
    s32 by = boss ? ELEM_PM_BOSS : ELEM_PM;
    if (e[0] & ELEM_BIT(element))
        return 1000 + by;
    if (!(e[1] & ELEM_BIT(element)))
        return 1000;
    return 1000 - (element == ELEM_NECROTIC ? by * (100 - gNecroPierce) / 100 : by);
}

u8 Combat_StatusElem(u8 status)
{
    static const u8 kOf[] = { [STATUS_BURN] = ELEM_FIRE, [STATUS_CHILL] = ELEM_COLD, [STATUS_SHOCK] = ELEM_LIGHTNING, [STATUS_POISON] = ELEM_POISON,
                              [STATUS_SPORE] = ELEM_NECROTIC, [STATUS_BLEED] = ELEM_BLEED, [STATUS_SLOW] = ELEM_NONE };
    return status < sizeof kOf ? kOf[status] : ELEM_NONE;
}

HitResult Combat_PlayerHitsMob(const StatBlock *s, u16 playerLevel, u8 weaponType,
                               const AttackSpec *atk, const MobStats *mob, s32 elemPm)
{
    HitResult r = {0};
    if ((s32)Rng_Range(100) >= Combat_HitPct(s->v[STAT_ACC], playerLevel, mob->level, mob->boss)) {
        r.miss = true;
        return r;
    }
    WeaponTypeData tmp;
    s64 d = atk->magic ? MagicRaw(s, atk, false, false)
                       : PhysicalRaw(s, WeaponFor(weaponType, &tmp), atk, false, false);

    // Modern layers (gear / sub-class bonuses); all 0 by default.
    d = ApplyPct(d, s->v[STAT_DMG_PCT]);
    d = ApplyPct(d, mob->boss ? s->v[STAT_BOSS_PCT] : s->v[STAT_NORMAL_PCT]);

    // 1. Defense: raw * 100 / (effDEF + 100)
    s32 def = atk->magic ? mob->mdef : mob->wdef;
    def = def * (100 - clamp_s32(s->v[STAT_DEF_IGNORE_PCT], 0, 100)) / 100;
    d = d * 100 / (def + 100);
    // 2. Element: the caller looks it up once a target (Combat_ElemPm)
    if (elemPm != 1000)
        d = d * elemPm / 1000;
    // 3. Higher-level target
    d = d * LevelScalePm(mob->level, playerLevel) / 1000;
    // 4. Critical
    if ((s32)Rng_Range(100) < clamp_s32(s->v[STAT_CRIT_RATE] + atk->critBonus, 0, 100)) {
        r.crit = true;
        d = ApplyPct(d, s->v[STAT_CRIT_DMG]);
    }
    d = ApplyPct(d, s->v[STAT_FINAL_PCT]);
    // 6. Final clamp
    r.damage = (s32)(d < 1 ? 1 : d > DMG_CAP ? DMG_CAP : d);
    return r;
}

// Monster touch damage.
//   Up to Lv 15 the old curve: touch * 100 / (WDEF + 100), soft, for new players.
//   From Lv 30 a gear check: the hero's WDEF against K, the WDEF a hero of the monster's level wears
//   (MOB_DEF_REF): touch * 3K / (2 WDEF + K) -> x1 at K, x1.5 at half of it, x3 naked, x0.6 at double.
//   Lv 15-30 blends the two. mob.c ScaleTo sets touch so a hit at K costs ~7 % of that level's MaxHP.
//   Past Lv 60 both climb faster than the field greens do:
//   ~10 % a touch by Lv 100 at K, and K outgrows the greens.
//   Then the level gap (same blend): +10 % per level the monster is above the hero (up to +150 %), -3 % per level
//   below (down to -40 %): walking into the next zone early, in the last zone's gear, hurts.
s32 Combat_MobTouch(const MobStats *mob, const StatBlock *s, u16 playerLevel, u8 armorRefPct)
{
    s32 L = mob->level, w = s->v[STAT_WDEF] > 0 ? s->v[STAT_WDEF] : 0;
    s32 K = MOB_DEF_REF(L) * (armorRefPct ? armorRefPct : 100) / 100;
    if (K < 1)
        K = 1;
    s32 oldPm = 100000 / (w + 100);
    // (K / WDEF)^2, x0.35 .. x2 (was x3): your class's greens ~1.1-1.4x, blues ~0.85x,
    // purples ~0.75x, legendaries less (was 3K / (2 WDEF + K): gear barely mattered); from Lv 20
    s32 chkPm = w > 0 ? (s32)clamp_s32((s32)((s64)K * K * 1000 / ((s64)w * w)), 350, 2000) : 2000;
    s32 bPm = clamp_s32((L - 10) * 1000 / 10, 0, 1000);
    s32 mulPm = (s32)(((s64)oldPm * (1000 - bPm) + (s64)chkPm * bPm) / 1000);
    s32 gap = L - (s32)playerLevel;
    s32 gapPct = gap > 0 ? (gap * 10 < 150 ? gap * 10 : 150) : (gap * 3 > -40 ? gap * 3 : -40);
    gapPct = gapPct * bPm / 1000;
    s64 d = (s64)mob->touchDmg * mulPm * (100 + gapPct) / 100000;
    return d < 1 ? 1 : d > DMG_CAP ? DMG_CAP : (s32)d;
}

// Avoid (MapleStory's avoidability; low armour, high
// avoidance). The hero's EVA against the monster's ACC: 50 x EVA / (EVA + ACC) %, at most AVOID_MAX_PCT. Agile
// classes live on it: a Samurai ~24 %, a Hunter / Tinkerer ~17-19 %, a Barbarian ~5 %. Bosses aim better (ACC + L).
bool Combat_MobMisses(const MobStats *mob, const StatBlock *s)
{
    s32 eva = s->v[STAT_EVA] > 0 ? s->v[STAT_EVA] : 0, acc = mob->acc > 1 ? mob->acc : 1;
    s32 pct = 50 * eva / (eva + acc);
    if (pct > AVOID_MAX_PCT)
        pct = AVOID_MAX_PCT;
    return (s32)Rng_Range(100) < pct;
}

void Combat_AddDerived(StatBlock *s, u8 accKind, u16 level)
{
    s32 dex = s->v[STAT_DEX], luk = s->v[STAT_LUK], in = s->v[STAT_INT], str = s->v[STAT_STR];
    // Common = 1.2*DEX + 2*Level + 0.6*LUK   (x10 to stay integer)
    s32 common10 = 12 * dex + 20 * level + 6 * luk;
    s32 acc;
    switch (accKind) {
    case ACC_WARRIOR:   acc = common10 / 25 + 10; break;               // /2.5
    case ACC_BOWMAN:    acc = common10 / 48 + 20; break;               // /4.8
    case ACC_THIEF:     acc = common10 / 40 + 15; break;               // /4
    case ACC_MAGICIAN:  acc = (12 * in + 20 * level + 6 * luk) / 51 + 20; break;  // /5.1
    default:            acc = common10 / 25 + 5; break;                // beginner
    }
    s->v[STAT_ACC] += acc;
    s->v[STAT_EVA] += luk / 3 + dex / 6 + 5;
    s->v[STAT_WDEF] += str / 4;
    s->v[STAT_MDEF] += in / 4;
}
