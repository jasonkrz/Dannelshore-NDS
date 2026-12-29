#include "enhance.h"
#include "loadout.h"
#include "heirloom.h"
#include "gearlevel.h"
#include <stdio.h>
#include <string.h>

#include "combat.h"
#include "fixed.h"
#include "player.h"
#include "skill.h"
#include "text.h"

const u8 kEnhStat[ENH_STATS] = {
    STAT_STR, STAT_DEX, STAT_INT, STAT_LUK, STAT_MAX_HP, STAT_MAX_MP, STAT_WATK, STAT_MATK,
    STAT_WDEF, STAT_MDEF, STAT_ACC, STAT_EVA, STAT_SPEED, STAT_JUMP,
};

static int EnhIndex(int stat)
{
    for (int i = 0; i < ENH_STATS; i++)
        if (kEnhStat[i] == stat)
            return i;
    return -1;
}

void Enh_ToSave(const ItemEnh *e, ItemEnhSave *s, CraftSave *c)
{
    s->used = (u8)((e->used & 15) | (e->up & 15) << 4);
    s->ok = (u8)((e->ok & 15) | (e->up >> 4) << 4 | (e->pw ? 0x80 : 0));
    memcpy(s->v, e->v, sizeof s->v);
    for (int k = 0; e->pw && k < 2; k++)
        s->v[k] = (s16)((clamp_s32(e->v[k], -2048, 2047) & 0xFFF) | (e->pw >> (4 * k) & 15) << 12);
    memcpy(c->bs, e->bs, sizeof c->bs);
    memcpy(c->bv, e->bv, sizeof c->bv);
}

void Enh_FromSave(ItemEnh *e, const ItemEnhSave *s, const CraftSave *c, u8 tier)
{
    memset(e, 0, sizeof *e);
    e->used = s->used & 15;
    e->ok = s->ok & 15;
    e->up = (u8)(s->used >> 4 | (s->ok >> 4 & 7) << 4);
    memcpy(e->v, s->v, sizeof e->v);
    for (int k = 0; (s->ok & 0x80) && k < 2; k++) {
        e->pw |= (u8)(((u16)s->v[k] >> 12) << (4 * k));
        e->v[k] = (s16)((s16)((u16)s->v[k] << 4) >> 4);
    }
    int n = 0;
    for (int i = 0; c && i < ENH_BONUS; i++)
        if (c->bv[i] && (EnhIndex(c->bs[i]) >= 0 || (c->bs[i] & ENH_SKILL_MARK) ||
                         ((c->bs[i] & ENH_SEC_MARK) && (c->bs[i] & 0x3F) < STAT_COUNT))) {
            e->bs[n] = c->bs[i];                        // (no gaps: an unknown one drops out, the rest close up)
            e->bv[n] = c->bv[i];
            Enh_SetTier(e, n++, 1 + ((tier >> (2 * i)) & 3));   // (its tier with it; 3 in the bits: T3)
        }
}

int Enh_StatTier(const ItemEnh *e, int stat)
{
    int t = 0;
    for (int k = 0; e && k < ENH_BONUS && e->bv[k]; k++)
        if (!(e->bs[k] & ENH_SKILL_MARK) && (e->bs[k] & 0x3F) == stat && Enh_Tier(e, k) > t)
            t = Enh_Tier(e, k);
    return t;
}

int Enh_Secs(const ItemEnh *e)
{
    int n = 0;
    for (int k = 0; e && k < ENH_BONUS && e->bv[k]; k++)
        n += Enh_IsSec(e, k);
    return n;
}

// the pair a secondary stat is in or would go in, -1 = none free
static int SecPair(const ItemEnh *e, int stat)
{
    for (int k = 0; k < ENH_BONUS; k++)
        if (!e->bv[k] || e->bs[k] == (ENH_SEC_MARK | stat))
            return k;
    return -1;
}

bool Enh_HasRoom(u16 scroll, const ItemEnh *e)
{
    const ScrollDef *s = gItems[scroll].use->scroll;
    for (int i = 0; e && i < s->modCount; i++)
        if (EnhIndex(s->mods[i].stat) < 0 && SecPair(e, s->mods[i].stat) < 0)
            return false;
    return true;
}

const char *Enh_ScrollFor(u16 scroll)
{
    const ScrollDef *s = gItems[scroll].use->scroll;
    if (s->restore)                      return "Any gear";
    if (s->slot == SCROLL_ANY_ARMOR)     return "Any armor";
    if (s->slot == SCROLL_ANY_ACCESSORY) return "Any accessory";
    if (s->slot == SCROLL_ANY_GEAR)      return "All but weapons";
    if (s->slot == SLOT_WEAPON && s->weaponType == 0xFF) return "Any weapon";
    return s->weaponType != 0xFF ? gWeaponTypes[s->weaponType].name : gSlotInfo[s->slot].name;
}

int Enh_Bonuses(const ItemEnh *e)
{
    int n = 0;
    for (int k = 0; e && k < ENH_BONUS && e->bv[k]; k++)
        n += !Enh_IsSec(e, k);
    return n;
}

const char *Enh_QualityName(const ItemEnh *e)
{
    static const char *const kQ[ENH_BONUS + 1] = { NULL, "Fine", "Superior", "Exquisite", "Masterwork" };
    return kQ[Enh_Bonuses(e)];
}

u8 Enh_QualityColor(const ItemEnh *e) { return Text_RarityColor((u8)Enh_Bonuses(e)); }

// ------------------------------------------------------------------ crafted skill bonuses

static u16 StableOf(const ItemEnh *e, int k)
{
    return (u16)(((e->bs[k] & 0x7F) << 6) | ((e->bv[k] - 1) & 0x3F));
}

u16 Enh_SkillOf(const ItemEnh *e, int k)
{
    if (!e || k >= ENH_BONUS || !Enh_IsSkill(e, k))
        return 0xFFFF;
    u16 sid = StableOf(e, k);
    for (u16 i = 0; i < SKILL_COUNT; i++)
        if (gSkillStableId[i] == sid)
            return i;
    return 0xFFFF;                                      // a skill since removed: the bonus does nothing
}

u8 Enh_SkillLevels(const ItemEnh *e, u16 skillId)
{
    u8 n = 0;
    if (!e || skillId >= SKILL_COUNT)
        return 0;
    for (int k = 0; k < ENH_BONUS && e->bv[k]; k++)
        if ((e->bs[k] & ENH_SKILL_MARK) && StableOf(e, k) == gSkillStableId[skillId])
            n++;
    return n;
}

int Enh_BonusLabel(const ItemEnh *e, int k, char *b, int n)
{
    if (Enh_IsSkill(e, k)) {
        u16 s = Enh_SkillOf(e, k);
        return snprintf(b, n, "+1 %s", s < SKILL_COUNT ? gSkills[s].name : "(lost skill)");
    }
    int st = e->bs[k] & 0x3F;
    return snprintf(b, n, "+%d%s %s", e->bv[k], Stat_IsPct(st) ? "%" : "", gStatLabel[st]);
}

static void SetSkill(ItemEnh *e, int k, u16 skillId)
{
    u16 sid = gSkillStableId[skillId];
    e->bs[k] = (u8)(ENH_SKILL_MARK | ((sid >> 6) & 0x7F));
    e->bv[k] = (s8)(1 + (sid & 0x3F));
}

// a skill the crafter has learned, worth a level (not an ultimate, max level 3+); 0xFFFF = none
static u16 CraftSkillPick(const ItemData *it, EnhRnd rnd)
{
    if (!((Player_ItemClassMask((u16)(it - gItems)) >> gPlayer.classId) & 1))
        return 0xFFFF;                                  // a piece the crafter's class can't wear
    u16 pick[MAX_CLASS_SKILLS];
    int n = 0;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        if (gPlayer.skillLv[i] && s->maxLevel >= 3 && s->shape != SHAPE_MAP)
            pick[n++] = gClasses[gPlayer.classId].skills[i];
    }
    return n ? pick[rnd((u32)n)] : 0xFFFF;
}

bool Enh_Fits(u16 scroll, u16 equip)
{
    if (scroll >= ITEM_COUNT || equip >= ITEM_COUNT || !gItems[scroll].use->scroll || gItems[equip].type != ITYPE_EQUIP)
        return false;
    const ScrollDef *s = gItems[scroll].use->scroll;
    const ItemData *e = &gItems[equip];
    if (s->restore)                                     // a Clean Slate: any piece of gear
        return e->upgrades > 0;
    bool slot = s->slot == e->slot || (s->slot == SLOT_RING1 && e->slot == SLOT_RING2);
    if (s->slot >= SCROLL_ANY_ARMOR) {
        bool armor = e->slot == SLOT_CAP || e->slot == SLOT_COAT || e->slot == SLOT_PANTS || e->slot == SLOT_SHOES ||
                     e->slot == SLOT_GLOVES || e->slot == SLOT_CAPE || e->slot == SLOT_SHIELD;
        slot = e->slot != SLOT_WEAPON && (s->slot == SCROLL_ANY_GEAR || armor == (s->slot == SCROLL_ANY_ARMOR));
    }
    return slot && (s->weaponType == 0xFF || s->weaponType == e->weaponType);
}

int Enh_SlotsLeft(u16 equip, const ItemEnh *e)
{
    int left = gItems[equip].upgrades - (e ? e->used : 0);
    return left > 0 ? left : 0;
}

int Enh_Chance(u16 scroll)
{
    int c = gItems[scroll].use->scroll->success + clamp_s32(gPlayer.stats.v[STAT_SCROLL_BONUS], 0, 100);
    return c > 100 ? 100 : c;
}

static bool Apply(u16 scroll, ItemEnh *e, int chance, EnhRnd rnd)
{
    const ScrollDef *s = gItems[scroll].use->scroll;
    e->used++;
    if ((int)rnd(100) >= chance)
        return false;
    e->ok++;
    for (int i = 0; i < s->modCount; i++) {
        int k = EnhIndex(s->mods[i].stat);
        if (k >= 0) {
            e->v[k] += s->mods[i].value;
        } else if ((k = SecPair(e, s->mods[i].stat)) >= 0) {     // a secondary stat
            int v = e->bv[k] + s->mods[i].value;
            if (!e->bv[k])
                Enh_SetTier(e, k, 1);                           // (a scrolled line of its own: T1)
            e->bs[k] = (u8)(ENH_SEC_MARK | s->mods[i].stat);
            e->bv[k] = (s8)(v > 127 ? 127 : v);
        }
    }
    return true;
}

bool Enh_IsRestore(u16 scroll) { return scroll < ITEM_COUNT && gItems[scroll].use->scroll && gItems[scroll].use->scroll->restore; }

int Enh_Failed(const ItemEnh *e) { return e && e->used > e->ok ? e->used - e->ok : 0; }

static int Roll(u16 scroll, ItemEnh *e)
{
    if (gItems[scroll].use->scroll->restore) {       // Clean Slate: one failed slot back, or nothing at all
        if (Enh_Failed(e) && (int)Rng_Range(100) < Enh_Chance(scroll)) {
            e->used--;
            return ENH_OK;
        }
        return ENH_FAIL;
    }
    if (Apply(scroll, e, Enh_Chance(scroll), Rng_Range))
        return ENH_OK;
    return (int)Rng_Range(100) < gItems[scroll].use->scroll->destroy ? ENH_DESTROYED : ENH_FAIL;
}

int Enh_Roll(u16 scroll, u16 equip, ItemEnh *e)
{
    u16 was = Loadout_Print(equip, e);
    int r = Roll(scroll, e);
    if (r != ENH_DESTROYED)                         // a loadout that names it names it still
        Loadout_Repoint(equip, was, Loadout_Print(equip, e));
    return r;
}

void Enh_SimulateScrolls(u16 equip, int tries, ItemEnh *e, EnhRnd rnd)
{
    u16 fit[128];                                       // not the secondary ones: players keep those
    int n = 0;
    for (u16 i = 0; i < ITEM_COUNT && n < 128; i++)
        if (gItems[i].use->scroll && !gItems[i].use->scroll->destroy && gItems[i].rarity < RARITY_EPIC && Enh_Fits(i, equip))
            fit[n++] = i;
    for (int t = 0; n && t < tries && Enh_SlotsLeft(equip, e); t++) {
        u16 sc = fit[rnd((u32)n)];
        Apply(sc, e, gItems[sc].use->scroll->success, rnd);
    }
}

// ------------------------------------------------------------------ crafted bonus stats

static bool IsMagicWeapon(const ItemData *it)
{
    return it->slot == SLOT_WEAPON && (it->weaponType == WEAPON_WAND || it->weaponType == WEAPON_STAFF);
}

static int BonusValue(int stat, int lv, bool great, EnhRnd rnd)
{
    int v;
    switch (stat) {
    case STAT_WATK: case STAT_MATK: v = 1 + (int)rnd((u32)(1 + lv / 20)); break;
    case STAT_WDEF: case STAT_MDEF: v = 1 + (int)rnd((u32)(2 + lv / 8)); break;
    case STAT_MAX_HP: case STAT_MAX_MP: v = 5 + (int)rnd((u32)(6 + lv)); break;
    case STAT_SPEED: case STAT_JUMP: v = 1 + (int)rnd(3); break;
    case STAT_ACC: case STAT_EVA: v = 1 + (int)rnd((u32)(2 + lv / 10)); break;
    default: v = 1 + (int)rnd((u32)(1 + lv / 10)); break;      // STR DEX INT LUK
    }
    if (great)
        v += stat == STAT_MAX_HP || stat == STAT_MAX_MP ? 5 : 1;
    return v > 120 ? 120 : v;
}

void Enh_CraftRoll(u16 equip, int score, int quality, ItemEnh *e, EnhRnd rnd)
{
    memset(e->bs, 0, sizeof e->bs);
    memset(e->bv, 0, sizeof e->bv);
    e->tier = 0;
    e->rf = 0;
    const ItemData *it = &gItems[equip];
    if (it->type != ITYPE_EQUIP)
        return;
    u8 pool[12];
    int n = 0;
    if (it->slot == SLOT_WEAPON) {
        pool[n++] = IsMagicWeapon(it) ? STAT_MATK : STAT_WATK;
        pool[n++] = IsMagicWeapon(it) ? STAT_MATK : STAT_WATK;   // attack is the likeliest
        pool[n++] = STAT_STR; pool[n++] = STAT_DEX; pool[n++] = STAT_INT; pool[n++] = STAT_LUK;
        pool[n++] = STAT_ACC;
    } else {
        pool[n++] = STAT_WDEF; pool[n++] = STAT_MDEF; pool[n++] = STAT_MAX_HP; pool[n++] = STAT_MAX_MP;
        pool[n++] = STAT_STR; pool[n++] = STAT_DEX; pool[n++] = STAT_INT; pool[n++] = STAT_LUK;
        pool[n++] = STAT_ACC; pool[n++] = STAT_EVA;
        if (it->slot == SLOT_SHOES) { pool[n++] = STAT_SPEED; pool[n++] = STAT_JUMP; }
    }
    score = score < 0 ? 0 : score > 100 ? 100 : score;
    quality = quality < 0 ? 0 : quality > 60 ? 60 : quality;
    // first bonus: up to 45% at a perfect score (+ quality); each further one about half as likely
    int p = score * 45 / 100 + quality;
    bool skill = false;
    for (int k = 0; k < ENH_BONUS; k++) {
        if ((int)rnd(100) >= p)
            break;
        // a good craft may give +1 to a skill the crafter knows instead
        // of a stat: about 1 in 8 bonuses at a score of 80+, more with craft_quality; one per piece
        if (!skill && score >= 80 && (int)rnd(100) < 12 + quality / 4) {
            u16 sk = CraftSkillPick(it, rnd);
            if (sk != 0xFFFF) {
                SetSkill(e, k, sk);
                skill = true;
                p = p / 2 + quality / 4;
                continue;
            }
        }
        int s;
        for (int tries = 0;; tries++) {                 // a stat it doesn't have a bonus in yet
            s = pool[rnd((u32)n)];
            bool dup = false;
            for (int j = 0; j < k; j++)
                dup |= e->bs[j] == s;
            if (!dup || tries > 16)
                break;
        }
        e->bs[k] = (u8)s;
        e->bv[k] = (s8)BonusValue(s, it->reqLevel, score >= 95 && (int)rnd(100) < 50 + quality, rnd);
        p = p / 2 + quality / 4;
    }
}

// ------------------------------------------------------------------ dropped gear's bonus lines

typedef struct { u8 stat, w, top, weapon; } DropSec;     // weight; value at Lv 120 legendary; 1 = weapons too
static const DropSec kDropSec[] = {
    { STAT_CRIT_RATE, 10, 6, 1 }, { STAT_CRIT_DMG, 8, 10, 1 }, { STAT_DMG_PCT, 8, 6, 1 }, { STAT_BOSS_PCT, 8, 12, 1 },
    { STAT_HP_REGEN, 8, 10, 0 }, { STAT_MP_REGEN, 7, 8, 0 }, { STAT_KB_RESIST, 6, 15, 0 },
    { STAT_DROP_RATE, 5, 10, 0 }, { STAT_MESO_RATE, 5, 10, 0 }, { STAT_EXP_RATE, 4, 6, 0 },
    { STAT_DEF_IGNORE_PCT, 4, 8, 1 }, { STAT_NORMAL_PCT, 4, 6, 1 },
    { STAT_SPAWN_RATE, 2, 8, 0 }, { STAT_SHINY_RATE, 2, 10, 0 }, { STAT_COOLDOWN_CUT, 2, 4, 1 },
    { STAT_BUFF_DUR, 2, 10, 0 }, { STAT_SUMMON_PCT, 2, 8, 1 }, { STAT_DOT_PCT, 2, 8, 1 }, { STAT_HP_COST_CUT, 2, 8, 0 },
    { STAT_FINAL_PCT, 1, 4, 1 }, { STAT_LUCK_EVENT, 1, 15, 0 },
};
#define DROP_SECS (int)(sizeof kDropSec / sizeof kDropSec[0])

// another line of the piece already has this pair (line k itself and empty lines don't count)
static bool HasLine(const ItemEnh *e, int k, u8 bs)
{
    for (int j = 0; j < ENH_BONUS; j++)
        if (j != k && e->bv[j] && e->bs[j] == bs)
            return true;
    return false;
}

// (R8) the tiers, per mille.
// T3 is a rare find: about 1 field line in 140 (was 1 in 20), more from bosses, Hard and deep floors and on a
// legendary; T2 about 1 in 4. A reforge rolls its own odds, T3 rarer still (6 a mille a fresh line; ENH_PITY_* caps the
// tail). A line's value sits inside its tier's band of the line's range (top = 100 %).
#define TIER3_PM        7           // + TIER3_BOOST a boost step, + TIER3_LEG on a legendary
#define TIER3_BOOST     3
#define TIER3_LEG       2
#define TIER2_PM        250         // + TIER2_BOOST a boost step
#define TIER2_BOOST     30
#define REFORGE_T3_PM   6           // a reforge's fresh line (+ TIER3_LEG on a legendary)
#define REFORGE_T2_PM   60
static const u8 kTierLo[3] = { 50, 80, 100 }, kTierHi[3] = { 80, 95, 115 };
#define REFORGE_BOOST   1           // a reforge rolls at a boss drop's values
#define TIER_REFORGE    (-1)        // RollTier's boost for a reforge

static int RollTier(int r, int boost, EnhRnd rnd)
{
    int leg = r >= RARITY_LEGENDARY ? TIER3_LEG : 0;
    int t3 = boost == TIER_REFORGE ? REFORGE_T3_PM + leg : TIER3_PM + TIER3_BOOST * boost + leg;
    int t2 = boost == TIER_REFORGE ? REFORGE_T2_PM : TIER2_PM + TIER2_BOOST * boost;
    int x = (int)rnd(1000);
    return x < t3 ? 3 : x < t3 + t2 ? 2 : 1;
}

static int TierPct(int t, EnhRnd rnd)
{
    return kTierLo[t - 1] + (int)rnd((u32)(kTierHi[t - 1] - kTierLo[t - 1] + 1));
}

// the top of a main stat's range (BonusValue's highest roll, before an epic's extra)
static int MainTop(int stat, int lv)
{
    switch (stat) {
    case STAT_WATK: case STAT_MATK: return 1 + lv / 20;
    case STAT_WDEF: case STAT_MDEF: return 2 + lv / 8;
    case STAT_MAX_HP: case STAT_MAX_MP: return 10 + lv;
    case STAT_SPEED: case STAT_JUMP: return 3;
    case STAT_ACC: case STAT_EVA: return 2 + lv / 10;
    default: return 1 + lv / 10;                // STR DEX INT LUK
    }
}

// what a piece's lines roll from: its main stats (the crafted pool, plus the wearer's two AP stats again: the item's
// one class, else the finder's) and the secondaries it can have
typedef struct { u8 pool[16]; int np, wsum, lv, r; bool weapon; } LinePool;

static void PoolOf(const ItemData *it, LinePool *L)
{
    L->np = 0;
    L->weapon = it->slot == SLOT_WEAPON;
    u8 *pool = L->pool;
    int np = 0;
    if (L->weapon) {
        pool[np++] = IsMagicWeapon(it) ? STAT_MATK : STAT_WATK;
        pool[np++] = IsMagicWeapon(it) ? STAT_MATK : STAT_WATK;
        pool[np++] = STAT_ACC;
    } else {
        pool[np++] = STAT_WDEF; pool[np++] = STAT_MDEF; pool[np++] = STAT_MAX_HP; pool[np++] = STAT_MAX_MP;
        pool[np++] = STAT_ACC; pool[np++] = STAT_EVA;
        if (it->slot == SLOT_SHOES) { pool[np++] = STAT_SPEED; pool[np++] = STAT_JUMP; }
    }
    pool[np++] = STAT_STR; pool[np++] = STAT_DEX; pool[np++] = STAT_INT; pool[np++] = STAT_LUK;
    int cls = gPlayer.classId;
    u16 m = it->reqClassMask;
    if (m && !(m & (m - 1)))
        for (cls = 0; cls < CLASS_COUNT && !(m & BIT(cls)); cls++)
            ;
    if (cls < CLASS_COUNT)
        for (int i = 0; i < 2; i++)
            if (gClasses[cls].apStat[i] < STAT_COUNT && np < 16)
                pool[np++] = gClasses[cls].apStat[i];
    L->np = np;
    L->wsum = 0;
    for (int i = 0; i < DROP_SECS; i++)
        if (!L->weapon || kDropSec[i].weapon)
            L->wsum += kDropSec[i].w;
    L->lv = it->reqLevel > 120 ? 120 : it->reqLevel;
    L->r = it->rarity > RARITY_LEGENDARY ? RARITY_LEGENDARY : it->rarity;
}

// a line's value: stat bs (a main StatId, or ENH_SEC_MARK | a secondary's) at tier t; -1 = not a stat lines roll
static int LineValue(const LinePool *L, int boost, u8 bs, int t, EnhRnd rnd)
{
    int v;
    if (!(bs & ENH_SEC_MARK)) {
        v = (MainTop(bs, L->lv) * TierPct(t, rnd) + 50) / 100;
        if (L->r >= RARITY_EPIC)
            v += bs == STAT_MAX_HP || bs == STAT_MAX_MP ? 5 : 1;
        v = v * (100 + 15 * boost) / 100;
    } else {
        int i = 0;
        while (i < DROP_SECS && (ENH_SEC_MARK | kDropSec[i].stat) != bs)
            i++;
        if (i >= DROP_SECS)
            return -1;
        // the top value (Lv 120 legendary) x (35 + 65 * level / 120) % x (60 + 10 * rarity) % x the tier's band %
        v = kDropSec[i].top * (35 + 65 * L->lv / 120) * (60 + 10 * L->r);
        v = v / 100 * TierPct(t, rnd) / 100 * (100 + 15 * boost) / 100;
        v = (v + 50) / 100;
    }
    return v < 1 ? 1 : v > 120 ? 120 : v;
}

// one line into pair k: a main stat (55 %) or a secondary, not one another line has; its tier (tierBoost: a drop's
// boost, or TIER_REFORGE), then its value (at boost's values)
static bool RollLine(const LinePool *L, int boost, int tierBoost, int tier, ItemEnh *e, int k, EnhRnd rnd)     // tier 0: rolled
{
    for (int tries = 0; tries < 12; tries++) {
        u8 bs;
        if ((int)rnd(100) < 55) {                               // a main stat
            bs = L->pool[rnd((u32)L->np)];
        } else {
            int pick = (int)rnd((u32)L->wsum), i = 0;           // a secondary
            for (; i < DROP_SECS; i++) {
                if (L->weapon && !kDropSec[i].weapon)
                    continue;
                if (pick < kDropSec[i].w)
                    break;
                pick -= kDropSec[i].w;
            }
            if (i >= DROP_SECS)
                continue;
            bs = ENH_SEC_MARK | kDropSec[i].stat;
        }
        if (HasLine(e, k, bs))
            continue;
        int t = tier ? tier : RollTier(L->r, tierBoost, rnd);
        int v = LineValue(L, boost, bs, t, rnd);
        if (v < 0)
            continue;
        e->bs[k] = bs;
        e->bv[k] = (s8)v;
        Enh_SetTier(e, k, t);
        return true;
    }
    return false;
}

void Enh_DropRoll(u16 equip, int boost, ItemEnh *e, EnhRnd rnd)
{
    memset(e->bs, 0, sizeof e->bs);
    memset(e->bv, 0, sizeof e->bv);
    e->tier = 0;
    e->rf = 0;
    if (equip >= ITEM_COUNT)
        return;
    const ItemData *it = &gItems[equip];
    if (it->type != ITYPE_EQUIP)
        return;
    boost = boost < 0 ? 0 : boost > 3 ? 3 : boost;
    int r = it->rarity > RARITY_LEGENDARY ? RARITY_LEGENDARY : it->rarity;
    // lines: a sure number, then each further one by chance (boost: +15 % each, and from 2 one more sure line)
    static const u8 kSure[5] = { 0, 0, 1, 2, 3 };
    static const u8 kMore[5][3] = { { 15, 0, 0 }, { 40, 25, 0 }, { 50, 30, 0 }, { 50, 40, 0 }, { 50, 0, 0 } };
    int n = kSure[r] + (boost >= 2);
    for (int i = 0; i < 3 && n < ENH_BONUS; i++) {
        int c = kMore[r][i];
        if (!c || (int)rnd(100) >= c + boost * 15)
            break;
        n++;
    }
    if (n > ENH_BONUS)
        n = ENH_BONUS;
    LinePool L;
    PoolOf(it, &L);
    for (int k = 0; k < n; k++)
        if (!RollLine(&L, boost, boost, 0, e, k, rnd))
            break;                                              // (no gaps)
}

// ------------------------------------------------------------------ reforging (R8)

bool Enh_CanReforge(const ItemEnh *e, int k)
{
    return e && k >= 0 && k < ENH_BONUS && e->bv[k] && !(e->bs[k] & ENH_SKILL_MARK);
}

// a sure tier is worth more than the line it replaces: the bands of small stats round to the same number
static int PityValue(const ItemEnh *e, int k, u8 bs, int v)
{
    if (v > 0 && bs == e->bs[k] && v <= e->bv[k])
        v = e->bv[k] < 127 ? e->bv[k] + 1 : 127;
    return v;
}

bool Enh_ReforgeRoll(u16 equip, const ItemEnh *e, int k, bool pity, const ItemEnh *other, u8 *bs, s8 *bv, u8 *tier, EnhRnd rnd)
{
    if (equip >= ITEM_COUNT || gItems[equip].type != ITYPE_EQUIP || !Enh_CanReforge(e, k))
        return false;
    LinePool L;
    PoolOf(&gItems[equip], &L);
    int up = Enh_Tier(e, k) + 1;
    if (pity && up <= 3) {                          // (pity) its own stat, a tier up
        int v = PityValue(e, k, e->bs[k], LineValue(&L, REFORGE_BOOST, e->bs[k], up, rnd));
        if (v > 0) {
            *bs = e->bs[k];
            *bv = (s8)v;
            *tier = (u8)up;
            return true;
        }
    }
    ItemEnh t = *e;
    t.bv[k] = 0;                                    // (its own old stat may come again)
    if (!RollLine(&L, REFORGE_BOOST, TIER_REFORGE, 0, &t, k, rnd))
        return false;
    // not the old line again, nor the other fresh one: another stat or value, at the tier rolled (the
    // tiers' odds stay)
    for (int tries = 0, ft = Enh_Tier(&t, k); tries < 16; tries++) {
        bool same = (t.bs[k] == e->bs[k] && t.bv[k] == e->bv[k] && ft == Enh_Tier(e, k)) ||
                    (other && t.bs[k] == other->bs[k] && t.bv[k] == other->bv[k]);
        if (!same)
            break;
        t.bv[k] = 0;
        if (!RollLine(&L, REFORGE_BOOST, TIER_REFORGE, ft, &t, k, rnd))
            return false;
    }
    if (pity && up <= 3 && Enh_Tier(&t, k) < up) {  // (a stat lines don't roll, e.g. scrolled: a fresh one a tier up)
        int v = PityValue(e, k, t.bs[k], LineValue(&L, REFORGE_BOOST, t.bs[k], up, rnd));
        if (v > 0) {
            t.bv[k] = (s8)v;
            Enh_SetTier(&t, k, up);
        }
    }
    *bs = t.bs[k];
    *bv = t.bv[k];
    *tier = (u8)Enh_Tier(&t, k);
    return true;
}

// (a Mabinogi-sized sink) (9 x level squared + 900) x rarity, +1 % a reforge since the piece last
// rose a tier (up to 2x): Lv 65 rare ~39,000 a try, Lv 115 legendary ~204,000
#define REFORGE_LV2   9             // x level squared ...
#define REFORGE_BASE  900           // ... + this
#define REFORGE_RISE  1             // % a reforge since a tier rose ...
#define REFORGE_RISE_MAX 100        // ... up to +100 %
static const u8 kReforgeRarity[5] = { 60, 80, 100, 130, 170 };
u32 Enh_ReforgePrice(u16 equip, u8 rf)
{
    if (equip >= ITEM_COUNT)
        return 0;
    const ItemData *it = &gItems[equip];
    u32 lv = it->reqLevel < 1 ? 1 : it->reqLevel;
    u32 p = (REFORGE_LV2 * lv * lv + REFORGE_BASE) * kReforgeRarity[it->rarity > 4 ? 4 : it->rarity] / 100;
    u32 rise = (u32)rf * REFORGE_RISE;
    p = p * (100 + (rise > REFORGE_RISE_MAX ? REFORGE_RISE_MAX : rise)) / 100;
    s32 disc = gPlayer.stats.v[STAT_SHOP_DISCOUNT];
    p -= p * (u32)(disc < 0 ? 0 : disc > 50 ? 50 : disc) / 100;
    return p < 10 ? 10 : p / 10 * 10;
}

// ------------------------------------------------------------------ stats

s32 Enh_Stat(const ItemEnh *e, int stat)
{
    int k = EnhIndex(stat);
    s32 v = e && k >= 0 ? e->v[k] : 0;
    for (int i = 0; e && i < ENH_BONUS && e->bv[i]; i++)
        if (e->bs[i] == (ENH_SEC_MARK | stat))
            v += e->bv[i];
    return v;
}

s32 Enh_CraftStat(const ItemEnh *e, int stat)
{
    s32 v = 0;
    for (int i = 0; e && i < ENH_BONUS && e->bv[i]; i++)
        if (e->bs[i] == stat)
            v += e->bv[i];
    return v;
}

void Enh_AddMods(StatBlock *s, const ItemEnh *e)
{
    if (Enh_Empty(e))
        return;
    for (int i = 0; i < ENH_STATS; i++)
        s->v[kEnhStat[i]] += e->v[i];
    for (int i = 0; i < ENH_BONUS && e->bv[i]; i++)
        if (!(e->bs[i] & ENH_SKILL_MARK))               // (a skill bonus works through skill.c Skill_GearBonus)
            s->v[e->bs[i] & 0x3F] += e->bv[i];          // (& 0x3F: a secondary stat's mark off)
}

static int Add(u8 stat[], s32 val[], u8 up[], int n, int max, int s, s32 v, u8 how)
{
    for (int i = 0; i < n; i++)
        if (stat[i] == s) {
            val[i] += v;
            up[i] |= how;
            return n;
        }
    if (n >= max)
        return n;
    stat[n] = (u8)s;
    val[n] = v;
    up[n] = how;
    return n + 1;
}

int Enh_ItemStats(u16 item, const ItemEnh *e, u8 stat[], s32 val[], u8 up[], int max)
{
    int n = 0;
    if (item >= ITEM_COUNT)
        return 0;
    const ItemData *it = &gItems[item];
    s32 v[GEAR_MODS];
    Gear_BaseStats(item, e, v);
    for (int i = 0; i < it->modCount; i++)
        n = Add(stat, val, up, n, max, it->mods[i].stat, v[i], 0);
    for (int k = 0; e && k < ENH_STATS; k++)
        if (e->v[k])
            n = Add(stat, val, up, n, max, kEnhStat[k], e->v[k], 1);
    for (int k = 0; e && k < ENH_BONUS && e->bv[k]; k++)
        if (!(e->bs[k] & ENH_SKILL_MARK))               // (skill bonuses: their own line, ui_slots.c)
            n = Add(stat, val, up, n, max, e->bs[k] & 0x3F, e->bv[k], Enh_IsSec(e, k) ? 1 : 2);
    return n;
}

s32 Enh_ItemStat(u16 item, const ItemEnh *e, int stat)
{
    s32 v = Enh_Stat(e, stat) + Enh_CraftStat(e, stat), b[GEAR_MODS];
    if (item < ITEM_COUNT) {
        Gear_BaseStats(item, e, b);
        for (int i = 0; i < gItems[item].modCount; i++)
            if (gItems[item].mods[i].stat == stat)
                v += b[i];
    }
    return v;
}

// MapleStory: "+N" = successful scrolls. a crafted "+1 <skill>" adds that skill's prefix:
// "Rending Dark Guiltian +3" (gSkillAffix, tools/skill_affix.py)
void Enh_Name(char *b, int n, u16 item, const ItemEnh *e)
{
    const char *pre = NULL;
    for (int k = 0; e && k < ENH_BONUS && e->bv[k] && !pre; k++) {
        u16 s = Enh_SkillOf(e, k);
        if (s < SKILL_COUNT)
            pre = gSkillAffix[s];
    }
    int o = pre ? snprintf(b, n, "%s ", pre) : 0;
    if (o >= n)
        o = n - 1;
    if (e && e->ok)
        snprintf(b + o, n - o, "%s +%u", gItems[item].name, e->ok);
    else
        snprintf(b + o, n - o, "%s", gItems[item].name);
}

u32 Enh_ValuePct(const ItemEnh *e)
{
    if (Enh_Empty(e))
        return 100;
    static const u16 kQ[ENH_BONUS + 1] = { 0, 30, 80, 160, 300 };
    return 100 + kQ[Enh_Bonuses(e)];
}
