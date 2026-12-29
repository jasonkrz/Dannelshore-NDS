// Item level of one piece, and its worth to this hero: see gearlevel.h. The numbers behind both
// were measured with tools/balance_sim.py.
#include "gearlevel.h"
#include <string.h>

#include "fixed.h"
#include "heirloom.h"
#include "inventory.h"
#include "life.h"
#include "player.h"
#include "skill.h"

#define SKILL_W 400         // "+1 <skill>" in the same points x 100 (tools/item_level.py SKILL_W)
#define PAD     1400        // points x 100 on both sides of the scale at the lowest levels, none from PAD_LV up (the same: PAD)
#define PAD_LV  30

// what a stat is worth on this piece. WATK on a wand or staff: nothing, every spell reads INT / 2 + MATK
// (combat.c MagicRaw). The same: tools/item_level.py MAGIC_WEAPONS
static s32 Weight(const ItemData *it, int stat, int lv)
{
    if (stat == STAT_WATK && it->slot == SLOT_WEAPON && (it->weaponType == WEAPON_WAND || it->weaponType == WEAPON_STAFF))
        return 0;
    return kIlvlW[stat][0] + (kIlvlW[stat][1] - kIlvlW[stat][0]) * clamp_s32(lv - 20, 0, 100) / 100;
}

// a list of base stats in points x 100
static s32 Points(const ItemData *it, const s32 *v, int L)
{
    s32 p = SKILL_W * it->bonusLevels, a = 0, b = 0;
    for (int m = 0; m < it->modCount; m++) {
        s32 w = Weight(it, it->mods[m].stat, L) * v[m];
        p += w;
        if (it->mods[m].stat == STAT_WATK) a += w;
        if (it->mods[m].stat == STAT_MATK) b += w;
    }
    if (it->slot != SLOT_WEAPON && a > 0 && b > 0)                   // WATK and MATK on one piece: a hero uses one, the better counts
        p -= a < b ? a : b;
    return p;
}

// a green's points at this level, and the points both sides get at the lowest ones
static s32 GreenPoints(const ItemData *it, int L)
{
    bool w = it->slot == SLOT_WEAPON;
    const s32 *c = w ? kIlvlWeapon[it->weaponType] : kIlvlArmor;
    return (c[0] + c[1] * L) / 10 * (w ? 100 : kIlvlShare[it->slot] ? kIlvlShare[it->slot] : 50) / 100;
}
static s32 PadPoints(int L) { return L < PAD_LV ? PAD * (PAD_LV - L) / PAD_LV : 0; }

// ------------------------------------------------------------------ raised gear (docs/GEAR_POWERS.md)
// tools/gear_raise_check.py does the same sums over the whole catalogue: keep the two alike.
#define RAISE_NEW  95       // % of what a new piece's flat stats would have grown to

int Gear_RaisedLv(u16 item, const ItemEnh *e)
{
    int from = gItems[item].reqLevel, lv = e && e->up < gPlayer.level ? e->up : gPlayer.level;
    return e && e->up && lv > from ? lv : from;
}

static bool RaiseKind(u16 item)
{
    return item < ITEM_COUNT && gItems[item].type == ITYPE_EQUIP && gItems[item].ilvl && gItems[item].modCount &&
           Heirloom_Of(item) < 0 && Life_ToolSkill(item) < 0;
}

static s32 Grown(const ItemData *it, int m, int L)      // a flat stat as gear's own grow with its level
{
    s32 v = it->mods[m].value;
    int st = it->mods[m].stat, off = st == STAT_WDEF || st == STAT_MDEF ? 5 : 30;
    if (v <= 0 || st > STAT_EVA || st == STAT_ATTACK_POWER)     // (percent stats stay)
        return v;
    s32 n = v * (L + off) * RAISE_NEW / ((it->reqLevel + off) * 100);
    return n > v ? n : v;
}

static void Raised(const ItemData *it, int L, s32 *v)
{
    s32 was[GEAR_MODS], full[GEAR_MODS];
    for (int m = 0; m < it->modCount; m++) {
        was[m] = it->mods[m].value;
        full[m] = Grown(it, m, L);
    }
    s32 a = Points(it, was, L), b = Points(it, full, L), pad = PadPoints(L);
    // it stops at the item level of a usual blue piece of its slot at that level (tools/item_level.py raise_caps), + 2.5 % of
    // a green's points an item level, as Gear_Level counts
    int n = L / 5 < RAISE_STEPS ? L / 5 : RAISE_STEPS - 1, to = it->slot == SLOT_WEAPON ? kRaiseWeapon[it->weaponType][n] : kRaiseSlot[it->slot][n];
    s32 cap = (GreenPoints(it, L) + pad) * 16, part = 1000;
    for (int k = L; k < to; k++)
        cap += cap / 40;
    for (int k = L; k > to; k--)
        cap -= cap / 41;
    cap = cap / 16 - pad;
    if (b > cap)
        part = b > a && cap > a ? (cap - a) * 1000 / (b - a) : 0;
    for (int m = 0; m < it->modCount; m++)
        v[m] = was[m] + (full[m] - was[m]) * part / 1000;
}

void Gear_BaseStats(u16 item, const ItemEnh *e, s32 *v)
{
    const ItemData *it = &gItems[item];
    int L;
    if (e && e->up && RaiseKind(item) && (L = Gear_RaisedLv(item, e)) > it->reqLevel)
        Raised(it, L, v);
    else
        for (int m = 0; m < it->modCount && m < GEAR_MODS; m++)
            v[m] = Heirloom_Value(item, it->mods[m].stat, it->mods[m].value);
}

int Gear_RaiseTo(u16 item, const ItemEnh *e)
{
    if (!RaiseKind(item) || gPlayer.level <= Gear_RaisedLv(item, e))
        return 0;
    ItemEnh t = e ? *e : (ItemEnh){ 0 };
    s32 now[GEAR_MODS], then[GEAR_MODS], more = 0;
    Gear_BaseStats(item, e, now);
    t.up = (u8)gPlayer.level;
    Gear_BaseStats(item, &t, then);
    for (int m = 0; m < gItems[item].modCount; m++) {
        if (then[m] < now[m])
            return 0;
        more += then[m] - now[m];
    }
    return more > 0 ? gPlayer.level : 0;                // (nothing to win: a piece past the usual blue as it is)
}

int Gear_Level(u16 item, const ItemEnh *e)
{
    if (item >= ITEM_COUNT || !gItems[item].ilvl)
        return 0;
    const ItemData *it = &gItems[item];
    if (Enh_Empty(e))
        return it->ilvl;
    int L = Gear_RaisedLv(item, e);
    bool up = L > it->reqLevel;
    s32 add = 0, v[GEAR_MODS];                                       // points x 100
    for (int i = 0; i < ENH_STATS; i++)
        if (e->v[i])
            add += Weight(it, kEnhStat[i], L) * e->v[i];
    for (int k = 0; k < ENH_BONUS && e->bv[k]; k++)
        add += e->bs[k] & ENH_SKILL_MARK ? SKILL_W : Weight(it, e->bs[k] & 0x3F, L) * e->bv[k];
    if (up)
        Gear_BaseStats(item, e, v);
    else
        for (int m = 0; m < it->modCount; m++)
            v[m] = it->mods[m].value;
    s32 base = Points(it, v, L), green = GreenPoints(it, L), pad = PadPoints(L);
    // a piece with next to none of its own counts as the thinnest the scale knows (15 levels under), so one line can't
    // send it far up
    s32 low = ((green > 50 ? green : 50) + pad) * 69 / 100;
    base += pad;
    if (base < low)
        base = low;
    // + 10 levels per x 1.28: x 1.025 a level, to the nearest. A raised piece is measured against its new level's green
    s32 want = (base + add > base / 4 ? base + add : base / 4) * 16, at = (up ? green + pad : base) * 16, lv = up ? L : it->ilvl;
    for (; at * 81 / 80 < want && lv < 250; lv++)
        at += at / 40;
    for (; at * 79 / 80 > want && lv > 1; lv--)
        at -= at / 41;
    return lv;
}

// ------------------------------------------------------------------ this hero

static void Add(StatBlock *s, u16 item, const ItemEnh *e)
{
    if (item >= ITEM_COUNT || !Player_ItemRepOk(item))
        return;
    const ItemData *it = &gItems[item];
    s32 v[GEAR_MODS];
    Gear_BaseStats(item, e, v);                                      // (an heirloom's and a raised piece's by their level)
    for (int m = 0; m < it->modCount; m++)
        s->v[it->mods[m].stat] += v[m];
    if (e)
        Enh_AddMods(s, e);
}

static void AddSet(StatBlock *s, u8 set, int n, int sign)            // the tier that n pieces of a set reach
{
    for (int t = 0; set < SET_COUNT && t < gSets[set].tierCount; t++)
        if (gSets[set].tierN[t] == n)
            for (int m = 0; m < gSets[set].tierModCount[t]; m++)
                s->v[gSets[set].tierMods[t][m].stat] += sign * gSets[set].tierMods[t][m].value;
}

static void AddMastery(StatBlock *s, u8 weapon, int sign)            // passives that need this weapon family
{
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *k = Skill_Def(i);
        u8 lv;
        if (k->kind != SK_PASSIVE || !(k->weaponMask & BIT(weapon)) || k->killBuffS || k->dodgeBuffS || !(lv = Skill_EffLv(i)))
            continue;
        for (int m = 0; m < k->modCount; m++)
            if (!k->mods[m].life)
                s->v[k->mods[m].stat] += sign * Skill_Val(&(LvScale){ k->mods[m].lo, k->mods[m].hi }, lv, k->maxLevel);
    }
}

static int SkillPlus(u16 item, const ItemEnh *e, u16 id)
{
    return item >= ITEM_COUNT ? 0 : (gItems[item].bonusSkill == id ? gItems[item].bonusLevels : 0) + Enh_SkillLevels(e, id);
}

static bool HasPlus(u16 item, const ItemEnh *e)
{
    return item < ITEM_COUNT && (gItems[item].bonusLevels || (e && ((e->bs[0] | e->bs[1] | e->bs[2] | e->bs[3]) & ENH_SKILL_MARK)));
}

// the "+N <skill>" of both pieces: a passive's stats go into s; -> what the attacks gain, 1/100 %
static s32 Skills(StatBlock *s, u16 item, const ItemEnh *e, u16 worn, const ItemEnh *we)
{
    if (!HasPlus(item, e) && !HasPlus(worn, we))
        return 0;
    s32 best = 0, gain = 0;
    int top = -1;
    for (u8 i = 0; i < Skill_Count(); i++) {                         // the attack auto-hunt would lean on
        const SkillData *k = Skill_Def(i);
        u8 lv = Skill_EffLv(i);
        if (k->kind != SK_ATTACK || !lv || !k->autoUse || k->shape == SHAPE_MAP)
            continue;
        s32 p = Skill_At(k, &k->damagePct, lv) * (k->hits ? k->hits : 1) * (9 + clamp_s32(Skill_At(k, &k->targets, lv), 1, 8));
        if (p > best)
            best = p, top = i;
    }
    for (u8 i = 0; i < Skill_Count(); i++) {
        u8 lv = Skill_EffLv(i);
        if (!lv)
            continue;
        u16 id = gClasses[gPlayer.classId].skills[i];
        int d = SkillPlus(item, e, id) - SkillPlus(worn, we, id);
        if (!d)
            continue;
        const SkillData *k = Skill_Def(i);
        u8 to = (u8)clamp_s32(lv + d, 1, 99);
        if (i == top) {
            s32 a = Skill_At(k, &k->damagePct, lv), b = Skill_At(k, &k->damagePct, to);
            gain += a > 0 ? (b - a) * 10000 / a : 0;
        } else if (k->kind == SK_PASSIVE && !k->killBuffS && !k->dodgeBuffS) {
            if (!k->weaponMask || (k->weaponMask & BIT(Player_WeaponType())))
                for (int m = 0; m < k->modCount; m++)
                    if (!k->mods[m].life) {
                        LvScale v = { k->mods[m].lo, k->mods[m].hi };
                        s->v[k->mods[m].stat] += Skill_Val(&v, to, k->maxLevel) - Skill_Val(&v, lv, k->maxLevel);
                    }
        } else {
            gain += d * 20;                                          // (the average of all skills)
        }
    }
    return gain;
}

// the summons' share of this hero's damage, 1/1000: what the learned summons deal in a second against the attack
// auto-hunt would lean on. Within 2 points in 100 of tools/balance_sim.py on average (76 heroes: every subclass at Lv 60 and 110).
// Damage over time is left out: no such short sum came near the simulator's.
static s32 SummonShare(void)
{
    static const u8 kBusy[] = { [SUMMON_UNDEAD] = 60, [SUMMON_TURRET] = 50, [SUMMON_ZONE] = 70, [SUMMON_BEAST] = 60 };  // % of its
    s32 best = 0, hit = 100, pets = 0;                               // chances with a monster in reach (balance_sim SUMMON_BUSY)
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *k = Skill_Def(i);
        u8 lv = Skill_EffLv(i);
        if (!lv)
            continue;
        if (k->kind == SK_ATTACK && k->autoUse && k->shape != SHAPE_MAP) {
            s32 d = Skill_At(k, &k->damagePct, lv) * (k->hits ? k->hits : 1);
            s32 p = d * (9 + clamp_s32(Skill_At(k, &k->targets, lv), 1, 8));
            if (p > best)
                best = p, hit = d;
        } else if (k->kind == SK_SUMMON && k->summon < sizeof kBusy) {
            s32 n = k->summon == SUMMON_TURRET ? 1 : Skill_At(k, &k->count, lv), every = Skill_At(k, &k->everyDs, lv);
            pets += Skill_At(k, &k->damagePct, lv) * (n > 0 ? n : 1) * kBusy[k->summon] / (every > 0 ? 10 * every : 100);   // a second
        }
    }
    s32 a = hit * 60 / 48;                                            // (a swing: 48 ticks with nearly every weapon)
    return pets > 0 ? pets * 1000 / (a + pets) : 0;
}

typedef struct { s64 dmg; s32 tough; } Power;

// gear: only what is worn, for the two stats whose bonus is capped over the gear alone (player.c)
static Power PowerOf(const StatBlock *in, u8 weapon, s32 cut, s32 buff, s32 pets)
{
    StatBlock s = *in;
    int L = gPlayer.level;
    Power p;
    if (gClasses[gPlayer.classId].magic) {
        s32 n = s.v[STAT_INT];
        p.dmg = (s64)(n + 2 * s.v[STAT_MATK]) * (250000 + n * (70 * (clamp_s32(s.v[STAT_MASTERY], 0, 10) + 1) + 1000)) / 1000;
    } else {
        s32 lo, hi;
        s.v[STAT_WATK] *= 64;                                        // (a new hero's few points: finer steps)
        Combat_DamageRange(&s, weapon, &lo, &hi);
        p.dmg = (s64)lo + hi;
    }
    p.dmg = p.dmg * (100 + s.v[STAT_DMG_PCT]) * (200 + s.v[STAT_BOSS_PCT] + s.v[STAT_NORMAL_PCT]) / 256;
    p.dmg = p.dmg * (100 + s.v[STAT_FINAL_PCT]) * (100 + Player_GearSkillPct(cut)) / 1024;
    p.dmg = p.dmg * (10000 + clamp_s32(s.v[STAT_CRIT_RATE], 0, 100) * s.v[STAT_CRIT_DMG]) / 4096;
    s32 def = L * 5 / 12 * (100 - clamp_s32(s.v[STAT_DEF_IGNORE_PCT], 0, 100));      // a monster and a boss of the hero's level
    p.dmg = p.dmg * 1024 / (10000 + def);
    p.dmg = p.dmg * (Combat_HitPct(s.v[STAT_ACC], L, L, false) + Combat_HitPct(s.v[STAT_ACC], L, L + 3, false)) / 128;
    p.dmg = p.dmg * (1000 + 5 * Player_GearBuffPct(buff)) / 1024;                    // (a buff runs about half the time)
    p.dmg = p.dmg * (10000 + pets * s.v[STAT_SUMMON_PCT] / 10) / 8192;                // Summon Dmg on the summons' share
    s32 eva = s.v[STAT_EVA] > 0 ? s.v[STAT_EVA] : 0;
    s32 avoid = 500 * eva / (eva + 10 + 2 * L);
    p.tough = (s32)((s64)(s.v[STAT_MAX_HP] > 1 ? s.v[STAT_MAX_HP] : 1) * (100 + (s.v[STAT_WDEF] > 0 ? s.v[STAT_WDEF] : 0)) * 10 /
                    (1000 - avoid));
    if (p.dmg < 1)
        p.dmg = 1;
    if (p.tough < 1)
        p.tough = 1;
    return p;
}

static s32 GainOver(u16 item, const ItemEnh *e, int slot, bool bare)
{
    u16 worn = gPlayer.equip[slot];
    const ItemEnh *we = bare ? NULL : &gPlayer.equipEnh[slot];
    StatBlock d = { 0 }, w = { 0 }, t = gPlayer.stats;
    Add(&d, item, e);
    Add(&w, worn, we);
    u8 ns = gItems[item].set, os = worn < ITEM_COUNT ? gItems[worn].set : 0xFF;
    if (ns != os) {
        if (ns < SET_COUNT)
            AddSet(&d, ns, Player_SetWorn(ns) + 1, 1);
        if (os < SET_COUNT)
            AddSet(&w, os, Player_SetWorn(os), 1);
    }
    s32 cut = 0, buff = 0;
    for (int i = 0; i < SLOT_COUNT; i++) {
        u16 g = gPlayer.equip[i];
        if (g >= ITEM_COUNT)
            continue;
        for (int m = 0; m < gItems[g].modCount; m++) {
            cut += gItems[g].mods[m].stat == STAT_COOLDOWN_CUT ? gItems[g].mods[m].value : 0;
            buff += gItems[g].mods[m].stat == STAT_BUFF_DUR ? gItems[g].mods[m].value : 0;
        }
        cut += Enh_Stat(&gPlayer.equipEnh[i], STAT_COOLDOWN_CUT);
        buff += Enh_Stat(&gPlayer.equipEnh[i], STAT_BUFF_DUR);
    }
    u8 wt = Player_WeaponType(), to = slot == SLOT_WEAPON ? gItems[item].weaponType : wt;
    if (to != wt) {
        AddMastery(&d, to, 1);
        AddMastery(&w, wt, 1);
    }
    for (int i = 0; i < STAT_COUNT; i++)
        t.v[i] += d.v[i] - w.v[i];
    s32 g = Skills(&t, item, e, worn, we);
    // ACC, AVOID and DEF from the main stats that changed
    StatBlock a = { 0 }, b = { 0 };
    for (int i = STAT_STR; i <= STAT_LUK; i++) {
        a.v[i] = t.v[i];
        b.v[i] = gPlayer.stats.v[i];
    }
    Combat_AddDerived(&a, gClasses[gPlayer.classId].accKind, gPlayer.level);
    Combat_AddDerived(&b, gClasses[gPlayer.classId].accKind, gPlayer.level);
    t.v[STAT_ACC] += a.v[STAT_ACC] - b.v[STAT_ACC];
    t.v[STAT_EVA] += a.v[STAT_EVA] - b.v[STAT_EVA];
    t.v[STAT_WDEF] += a.v[STAT_WDEF] - b.v[STAT_WDEF];
    s32 pets = SummonShare();
    Power n = PowerOf(&t, to, cut + d.v[STAT_COOLDOWN_CUT] - w.v[STAT_COOLDOWN_CUT], buff + d.v[STAT_BUFF_DUR] - w.v[STAT_BUFF_DUR], pets);
    Power o = PowerOf(&gPlayer.stats, wt, cut, buff, pets);
    s64 r = n.dmg * 10000 / o.dmg;
    g += (s32)(r > 100000 ? 100000 : r) - 10000;
    r = (s64)n.tough * 10000 / o.tough;
    return g + ((s32)(r > 30000 ? 30000 : r) - 10000) / 4;
}

s32 Gear_Gain(u16 item, const ItemEnh *e, bool bare)
{
    if (item >= ITEM_COUNT || gItems[item].type != ITYPE_EQUIP || gItems[item].slot >= SLOT_COUNT)
        return 0;
    return GainOver(item, e, Player_SlotFor(item), bare);
}

bool Gear_Compare(u16 item, const ItemEnh *e, GearCmp *out)
{
    memset(out, 0, sizeof *out);
    if (item >= ITEM_COUNT || gItems[item].type != ITYPE_EQUIP || !gItems[item].ilvl || gItems[item].slot >= SLOT_COUNT || !Player_CanEquip(item) ||
        Life_ToolSkill(item) >= 0)
        return false;
    int s = Player_SlotFor(item);
    s32 g = GainOver(item, e, s, false);
    u16 worn = gPlayer.equip[s];
    out->dir = g >= GEAR_EVEN ? 1 : g <= -GEAR_EVEN ? -1 : 0;
    out->big = g >= GEAR_BIG;
    if (worn < ITEM_COUNT && gItems[worn].ilvl) {
        out->lv = (s16)(Gear_Level(item, e) - Gear_Level(worn, &gPlayer.equipEnh[s]));
        out->num = out->dir && (out->dir > 0) == (out->lv > 0) && out->lv;
    }
    return true;
}

static u8 sCmp[INV_CAP];                    // per bag stack: 0 = not worked out, else CMP_*; the number is worked out again
static u32 sCmpKey;
#define CMP_NONE 1
#define CMP_AT   8                          // + dir + 1, + 4 big

bool Gear_CompareBag(int slot, GearCmp *out)
{
    memset(out, 0, sizeof *out);
    if (slot < 0 || slot >= INV_CAP)
        return false;
    u32 key = gInvStamp * 31 + gPlayer.level;
    for (int i = 0; i < 4; i++)
        key = key * 31 + (u32)gPlayer.baseStat[i];
    for (int i = 0; i < SLOT_COUNT; i++)
        key = key * 31 + gPlayer.equip[i];
    if (key != sCmpKey) {
        memset(sCmp, 0, sizeof sCmp);
        sCmpKey = key;
    }
    const ItemStack *k = &gInv.slot[ITYPE_EQUIP][slot];
    u8 c = sCmp[slot];
    if (!c) {
        bool ok = k->item < ITEM_COUNT && Gear_Compare(k->item, &gInv.enh[slot], out);
        sCmp[slot] = ok ? (u8)(CMP_AT + out->dir + 1 + 4 * out->big) : CMP_NONE;
        return ok;
    }
    if (c == CMP_NONE)
        return false;
    out->dir = (s8)(((c - CMP_AT) & 3) - 1);
    out->big = (c - CMP_AT) >> 2 & 1;
    return true;                            // (icons: the arrow alone; cards ask Gear_Compare for the number)
}
