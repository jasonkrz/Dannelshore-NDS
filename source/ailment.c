// Hero ailments (ailment.h).
#include "ailment.h"
#include "gearpower.h"
#include "buffbar.h"
#include "boon.h"
#include "companion.h"
#include "debuff.h"

#include <stdio.h>
#include <string.h>
#include "bossfight.h"
#include "death.h"
#include "dmgnum.h"
#include "fixed.h"
#include "fx.h"
#include "gfx.h"
#include "level.h"
#include "log.h"
#include "life.h"
#include "mob.h"
#include "plague.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "ui_common.h"
#include "testmode.h"
#include "text.h"
#include "gen/assets.h"

extern const u8 gAilIconPx[AIL_COUNT + AFF_COUNT][128];   // gen/ailicons.c (tools/make_ailment_icons.py)

const char *const gAilmentName[AIL_COUNT] = { "Poison", "Darkness", "Weakness", "Slow", "Seal", "Curse", "Stun",
                                              "Rot" };
static const char *const kGot[AIL_COUNT] = { "Poisoned", "Blinded", "Weakened", "Slowed", "Sealed", "Cursed",
                                             "Stunned", "Rotting" };
#define STAT_AILS ((1u << AIL_WEAK) | (1u << AIL_SLOW) | (1u << AIL_CURSE))   // these change stats: a recalc
#define STUN_GUARD (3 * 60)     // after a stun ends, this long before another can land (no stun-lock)

static u16 sTicks[AIL_COUNT], sTotal[AIL_COUNT];
static u8 sDotTick;
static u16 sStunGuard;
// (boss ailments "detrimental if not taken care / prepped for") how hard each one bites: 0 a field
// monster's, 1 a boss's (Lv BOSS_AIL_LV and up: AIL_BOSS_SECS_PCT longer, the stronger effects below), 2 a boss's that
// landed again while it still ran (deepened; never deeper). A cure or the timer running out puts it back to 0.
static u8 sPow[AIL_COUNT];
static u16 sCureWait;                   // frames before a cure item works again in a boss fight (CURE_WAIT_S)
static const u8 kDotPm[2][3] = { { 10, 25, 30 }, { 15, 25, 30 } };   // poison, rot: MaxHP per mille a second
// a boss's poison starts at POISON_BOSS_PM and grows POISON_GROW_PM every
// second it runs, and POISON_STACK_PM more each time it lands again, to POISON_MAX_PM; it still never takes the last HP
#define POISON_BOSS_PM  15
#define POISON_GROW_PM  5
#define POISON_STACK_PM 10
#define POISON_MAX_PM   50
static u8 sPoisonPm;
static const u8 kWeakPct[3] = { 25, 35, 40 }, kSlow[3] = { 35, 45, 50 }, kCursePct[3] = { 20, 30, 35 };
static u16 *sGfx[AIL_COUNT + AFF_COUNT];

u16 gAfflictions;
const char *const gAfflictionName[AFF_COUNT] = { "Sporesick", "Bitten", "Thorned", "Grave Chill", "Frostbite",
                                                 "Wyrm Venom", "Mark of the Mist", "Cracked Bones", "Spellrot" };
static u8 sVenomTick;

void Ailment_Init(void)
{
    for (int k = 0; k < AIL_COUNT + AFF_COUNT; k++) {
        sGfx[k] = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color);
        if (sGfx[k])
            dmaCopy(gAilIconPx[k], sGfx[k], 128);
    }
}

const u8 *Ailment_IconPx(u8 kind) { return kind < AIL_COUNT ? gAilIconPx[kind] : NULL; }

bool Ailment_Has(u8 kind) { return kind < AIL_COUNT && sTicks[kind]; }

u8 Ailment_Mask(void)
{
    u8 m = 0;
    for (int k = 0; k < AIL_COUNT; k++)
        if (sTicks[k])
            m |= (u8)(1u << k);
    return m;
}

u16 Ailment_Ticks(u8 kind, u16 *total)
{
    if (kind >= AIL_COUNT)
        return 0;
    if (total)
        *total = sTotal[kind];
    return sTicks[kind];
}

// ---- boss prep: wards and prep food's resistances
typedef struct { u16 item; u32 ticks, total; } WardRun;
static WardRun sWard[WARD_SLOTS];
static u16 sBlockQuiet;                 // frames before another "... warded" / "... resisted" toast (no spam)

static void Blocked(const char *name, const char *how)
{
    if (sBlockQuiet)
        return;
    char b[40];
    snprintf(b, sizeof b, "%s %s", name, how);
    Ui_Toast(b, TC_MUTED);
    sBlockQuiet = 3 * 60;
}

static u16 WardAff(void)
{
    u16 m = 0;
    for (int i = 0; i < WARD_SLOTS; i++)
        if (sWard[i].ticks) {
            const AilItemDef *d = Affliction_ItemDef(sWard[i].item);
            m |= d ? d->wardAff : 0;
        }
    return m;
}

static u8 WardAil(void)
{
    u8 m = 0;
    for (int i = 0; i < WARD_SLOTS; i++)
        if (sWard[i].ticks) {
            const AilItemDef *d = Affliction_ItemDef(sWard[i].item);
            m |= d ? d->wardAil : 0;
        }
    return m;
}

static int ResistPct(u8 kind)           // the running food buffs' resistance to this ailment (life.c), at most 90 %
{
    int r = 0;
    for (int i = 0; i < LIFE_BUFFS; i++)
        if (gLifeBuff[i].ticks) {
            const AilItemDef *d = Affliction_ItemDef(gLifeBuff[i].item);
            if (d && (d->resAil & (1u << kind)))
                r += d->resPct;
        }
    r += Companion_AilResist(kind) + gPw[PWX_AILMENT];  // the companion pet's resist, Antidote
    int most = Boon_On() ? 50 : 90;                     // the last two fights get through more
    return r > most ? most : r;
}

static void Give(u8 kind, u8 secs, u8 pow);
static MobId sBy = MOB_NONE;            // whose hit is landing (debuff.h: the cause)

void Ailment_Give(u8 kind, u8 secs) { Give(kind, secs, 0); }

static void Give(u8 kind, u8 secs, u8 pow)
{
    if (kind >= AIL_COUNT || !secs || gPlayer.hp <= 0 || Death_Active())
        return;
    if (kind == AIL_STUN && (sStunGuard || sTicks[AIL_STUN]))
        return;
    if (kind == AIL_SLOW && BossFight_NoSlow())     // the time to walk out of his blow is already running
        return;
    secs = Boon_AilSecs(kind, secs);                // Talona, in the last fight
    if (!secs)
        return;
    if (WardAil() & (1u << kind)) {                 // a ward: it doesn't land
        Blocked(gAilmentName[kind], "warded");
        return;
    }
    int res = ResistPct(kind);
    if (res && (int)Rng_Range(100) < res) {         // prep food: shrugged off ...
        Blocked(gAilmentName[kind], "resisted");
        return;
    }
    if (res) {                                      // ... or shorter
        int s = secs * (200 - res) / 200;
        secs = (u8)(s < 1 ? 1 : s);
    }
    u16 t = (u16)(secs * 60);
    if (gTest.on)                                   // test runs: a check reads the duration
        Log("test: ailment %s %u s%s", gAilmentName[kind], secs, pow ? " (boss)" : "");
    bool fresh = !sTicks[kind];
    if (t > sTicks[kind]) {                         // a second dose tops it up, never shortens it
        sTicks[kind] = t;
        sTotal[kind] = t;
    }
    Debuff_Landed(kind, sBy);
    if (!fresh) {
        u8 was = sPow[kind];                        // a boss's again while it runs: it deepens, once
        u8 now = pow && was ? 2 : pow > was ? pow : was;
        bool deeper = false;
        if (kind == AIL_POISON && pow) {            // a boss's poison stacks every time
            int pm = (was ? sPoisonPm : POISON_BOSS_PM) + (was ? POISON_STACK_PM : 0);
            u8 np = (u8)(pm > POISON_MAX_PM ? POISON_MAX_PM : pm);
            deeper = np > sPoisonPm;                // each stack says so, not only the first
            if (gTest.on && deeper)
                Log("test: poison %u per mille/s", (unsigned)np);
            sPoisonPm = np;
        }
        if (now != was || deeper) {
            sPow[kind] = now;
            char b[32];
            snprintf(b, sizeof b, "%s worsens", gAilmentName[kind]);
            Ui_ToastNow(b, TC_RED);
            if ((1u << kind) & STAT_AILS)
                Player_RecalcStats();
        }
        return;
    }
    sPow[kind] = pow;
    if (kind == AIL_POISON)
        sPoisonPm = pow ? POISON_BOSS_PM : 0;
    if (kind == AIL_STUN)
        sStunGuard = (u16)(t + STUN_GUARD);         // counted from the stun's end: no chain
    Ui_ToastNow(kGot[kind], TC_RED);
    if (kind == AIL_STUN)
        Fx_Spawn(FX_STARS, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - gPlayer.body.h - 6, false);
    else if (kind == AIL_POISON || kind == AIL_ROT)
        Fx_Spawn(FX_POISON, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - gPlayer.body.h / 2, false);
    else if (kind == AIL_DARK)
        Fx_Spawn(FX_BLIND, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - gPlayer.body.h - 6, false);
    if ((1u << kind) & STAT_AILS)
        Player_RecalcStats();
}

void Ailment_CureText(u8 mask, char *out, int n)
{
    if ((mask & AIL_ALL) == AIL_ALL) {
        snprintf(out, n, "Cures all ailments");
        return;
    }
    int len = snprintf(out, n, "Cures");
    bool first = true;
    for (int k = 0; k < AIL_COUNT && len < n - 1; k++)
        if (mask & (1u << k)) {
            len += snprintf(out + len, n - len, "%s %s", first ? "" : ",", gAilmentName[k]);
            first = false;
        }
}

u8 Ailment_Cure(u8 mask)
{
    u8 had = Ailment_Mask() & mask;
    if (!had)
        return 0;
    bool stats = had & STAT_AILS;
    for (int k = 0; k < AIL_COUNT; k++)
        if (had & (1u << k))
            sTicks[k] = sTotal[k] = sPow[k] = 0;
    if (Ailment_HardFight())
        sCureWait = CURE_WAIT_S * 60;               // the next cure waits, in a boss fight
    char b[48];
    int n = 0;
    for (int k = 0; k < AIL_COUNT; k++)
        if (had & (1u << k))
            n++;
    if (n == 1) {
        int k = 0;
        while (!(had & (1u << k)))
            k++;
        snprintf(b, sizeof b, "%s cured", gAilmentName[k]);
    } else
        snprintf(b, sizeof b, "%d ailments cured", n);
    Ui_ToastNow(b, TC_GREEN);
    if (stats)
        Player_RecalcStats();
    return had;
}

void Ailment_Clear(void)
{
    bool stats = Ailment_Mask() & STAT_AILS;
    memset(sTicks, 0, sizeof sTicks);
    memset(sTotal, 0, sizeof sTotal);
    memset(sPow, 0, sizeof sPow);
    sDotTick = sStunGuard = 0;
    sCureWait = 0;
    if (stats)
        Player_RecalcStats();
}

// a second's damage over time: straight off HP (no Player_TakeHit: no knockback, no Hard Shell), never below 1 HP
static void Dot(s32 permille)
{
    s32 d = Player_MaxHp() * permille / 1000;
    if (d < 1)
        d = 1;
    if (gPlayer.hp - d < 1)
        d = gPlayer.hp - 1;
    if (d <= 0)
        return;
    gPlayer.hp -= d;
    DmgNum_Spawn(FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - gPlayer.body.h - 8, d, DMG_POISON);
}

void Ailment_EffectText(u8 kind, u8 pow, bool now, char *out, int n)
{
    int pm = kind == AIL_POISON ? (!pow ? kDotPm[0][0] : now ? sPoisonPm : POISON_BOSS_PM) : kDotPm[1][pow];
    char pc[8];
    if (pm % 10)
        snprintf(pc, sizeof pc, "%d.%d", pm / 10, pm % 10);
    else
        snprintf(pc, sizeof pc, "%d", pm / 10);
    switch (kind) {
    case AIL_POISON:
        snprintf(out, n, "Lose %s%% of max HP a second%s", pc, pow ? ", growing" : "");
        break;
    case AIL_DARK:  snprintf(out, n, "%s of your hits miss", pow ? "Half" : "A third"); break;
    case AIL_WEAK:  snprintf(out, n, "WATK and MATK -%d%%", kWeakPct[pow]); break;
    case AIL_SLOW:  snprintf(out, n, "Move -%d%%, attacks take a third longer", kSlow[pow]); break;
    case AIL_SEAL:  snprintf(out, n, "No skills, only basic attacks"); break;
    case AIL_CURSE:
        snprintf(out, n, "Max HP -%d%%%s", kCursePct[pow], !pow ? "" : pow > 1 ? ", potions heal a quarter" : ", potions heal half");
        break;
    case AIL_STUN:  snprintf(out, n, "No moving, jumping or skills"); break;
    default:
        snprintf(out, n, "Lose %s%% of max HP a second, healing halved%s", pc, pow ? ", no HP regen" : "");
    }
}

void Ailment_Test(u8 k, MobId by)
{
    sBy = by;
    if (k < AIL_COUNT)
        Give(k, 60, 0);
    else
        Affliction_Give((u8)(k - AIL_COUNT));
}

void Ailment_Update(void)
{
    Debuff_TestUpdate();
    if (sStunGuard)
        sStunGuard--;
    if (sBlockQuiet)
        sBlockQuiet--;
    if (sCureWait && (--sCureWait == 0 || !Ailment_HardFight()))
        sCureWait = 0;                              // out of the fight: cures work at once again
    Ward_Update();
    if (!Ailment_Mask())
        return;
    if (Death_Active() || gPlayer.hp <= 0)
        return;
    if (++sDotTick >= 60) {                         // once a second
        sDotTick = 0;
        if (sTicks[AIL_POISON] && sPow[AIL_POISON]) {   // a boss's: compounding
            Dot(sPoisonPm);
            sPoisonPm = (u8)(sPoisonPm + POISON_GROW_PM > POISON_MAX_PM ? POISON_MAX_PM : sPoisonPm + POISON_GROW_PM);
        } else if (sTicks[AIL_POISON])
            Dot(kDotPm[0][0]);
        if (sTicks[AIL_ROT])
            Dot(kDotPm[1][sPow[AIL_ROT]]);
    }
    bool stats = false;
    for (int k = 0; k < AIL_COUNT; k++)
        if (sTicks[k] && --sTicks[k] == 0) {
            sTotal[k] = sPow[k] = 0;
            stats |= ((1u << k) & STAT_AILS) != 0;
        }
    if (stats)
        Player_RecalcStats();
}

void Ailment_AddMods(StatBlock *s)
{
    if (sTicks[AIL_WEAK]) {
        int k = 100 - kWeakPct[sPow[AIL_WEAK]];
        s->v[STAT_WATK] = s->v[STAT_WATK] * k / 100;
        s->v[STAT_MATK] = s->v[STAT_MATK] * k / 100;
    }
    if (sTicks[AIL_SLOW])
        s->v[STAT_SPEED] -= kSlow[sPow[AIL_SLOW]];
    if (sTicks[AIL_CURSE])
        s->v[STAT_MAX_HP] = s->v[STAT_MAX_HP] * (100 - kCursePct[sPow[AIL_CURSE]]) / 100;
    u16 a = gAfflictions;                           // lingering afflictions
    int hpPct = 100 - (a & BIT(AFF_BITTEN) ? 5 : 0) - (a & BIT(AFF_CRACKED) ? 8 : 0) - (a & BIT(AFF_SPELLROT) ? 10 : 0);
    if (hpPct < 100)
        s->v[STAT_MAX_HP] = s->v[STAT_MAX_HP] * hpPct / 100;
    if (a & BIT(AFF_THORNED))
        s->v[STAT_SPEED] -= 5;
    if (a & BIT(AFF_FROSTBITE))
        s->v[STAT_SPEED] -= 10;
}

s32 Ailment_Heal(s32 hp)
{
    if (hp <= 1)
        return hp;
    if (sTicks[AIL_ROT])
        hp /= 2;
    int pct = 100 - (gAfflictions & BIT(AFF_GRAVECHILL) ? 10 : 0) - (gAfflictions & BIT(AFF_SPELLROT) ? 25 : 0);
    return pct < 100 ? (hp * pct / 100 > 1 ? hp * pct / 100 : 1) : hp;
}

bool Ailment_Miss(void) { return sTicks[AIL_DARK] && Rng_Range(sPow[AIL_DARK] ? 2 : 3) == 0; }   // a boss's: half

// a boss's curse: potions heal half (deepened: a quarter); a boss's rot: no natural regen
s32 Ailment_PotionHeal(s32 hp)
{
    hp = Ailment_Heal(hp);
    if (hp > 1 && sTicks[AIL_CURSE] && sPow[AIL_CURSE])
        hp = hp / (sPow[AIL_CURSE] > 1 ? 4 : 2) > 1 ? hp / (sPow[AIL_CURSE] > 1 ? 4 : 2) : 1;
    return hp;
}
bool Ailment_NoRegen(void) { return sTicks[AIL_ROT] && sPow[AIL_ROT]; }
u8 Ailment_Pow(u8 kind) { return kind < AIL_COUNT && sTicks[kind] ? sPow[kind] : 0; }

// a fight with a boss of Lv BOSS_AIL_LV or more under way (early bosses stay forgiving)
bool Ailment_HardFight(void)
{
    int b = BossFight_Current();
    if (b < 0 || !Mobs_Alive(b))
        return false;
    const MobStats *st = Mob_StatsAt(gMobs[b].species, gMobs[b].lv, true);
    return st && st->level >= BOSS_AIL_LV;
}
u16 Ailment_CureWait(void) { return sCureWait; }

static const AilmentHitDef *Find(MobId species, u8 mech)
{
    const AilmentHitDef *any = NULL;
    for (u32 i = 0; i < gAilmentHitCount; i++) {
        const AilmentHitDef *a = &gAilmentHits[i];
        if (a->species != species)
            continue;
        if (a->mech == mech)
            return a;
        if (a->mech == AIL_MECH_ANY && mech != AIL_MECH_HIT)
            any = a;
    }
    return any;
}

static void Roll(const AilmentHitDef *a)
{
    if (a && (a->chance >= 100 || (u8)Rng_Range(100) < a->chance))
        Ailment_Give(a->kind, a->secs);
}

// a boss's signature ailment: the one its casts inflict most (never stun), first row in pack order
static const AilmentHitDef *Signature(MobId species)
{
    u8 n[AIL_COUNT] = { 0 };
    const AilmentHitDef *first[AIL_COUNT] = { 0 };
    for (u32 i = 0; i < gAilmentHitCount; i++) {
        const AilmentHitDef *a = &gAilmentHits[i];
        if (a->species != species || a->mech == AIL_MECH_HIT || a->kind == AIL_STUN || a->kind >= AIL_COUNT)
            continue;
        if (!n[a->kind]++)
            first[a->kind] = a;
    }
    const AilmentHitDef *best = NULL;
    u8 bn = 0;
    for (u32 i = 0; i < gAilmentHitCount; i++) {     // ties: the kind whose first row comes first
        const AilmentHitDef *a = &gAilmentHits[i];
        if (a->species == species && a->kind < AIL_COUNT && first[a->kind] == a && n[a->kind] > bn) {
            best = a;
            bn = n[a->kind];
        }
    }
    return best;
}

// the last two bosses' plain
// slams leave something too, and more the less is left of them: only their big casts did, and those are sidestepped
static bool LastFightSlam(const Mob *m)
{
    static const struct { u8 kind, chance, secs; } k[3][3] = {
        { { AIL_ROT, 60, 10 }, { AIL_DARK, 20, 6 }, { AIL_SEAL, 15, 4 } },
        { { AIL_ROT, 75, 12 }, { AIL_SEAL, 30, 5 }, { AIL_DARK, 25, 8 } },
        { { AIL_ROT, 90, 12 }, { AIL_SEAL, 40, 6 }, { AIL_CURSE, 40, 12 } },
    };
    if (!Boon_On() || !m->boss || Boon_ByMoander())     // (to the council: their own)
        return false;
    sBy = m->species;
    int st = Boon_Stage();
    for (int i = 0; i < 3; i++)
        if ((u8)Rng_Range(100) < k[st][i].chance)
            Give(k[st][i].kind, k[st][i].secs, 1);
    return true;
}

void Ailment_FromMob(const void *mob)
{
    if (gPlayer.hp > 0 && LastFightSlam(mob))
        return;
    const Mob *m = (const Mob *)mob;
    if (gPlayer.hp <= 0)
        return;
    sBy = m->species;
    Roll(Find(m->species, AIL_MECH_HIT));
    if (m->boss && (s32)Rng_Range(100) < BOSS_TOUCH_AIL_PCT) {   // a Lv 40+ boss's touch: its signature
        const MobStats *st = Mob_StatsAt(m->species, m->lv, true);
        const AilmentHitDef *a = st && st->level >= BOSS_AIL_LV ? Signature(m->species) : NULL;
        if (a) {
            int secs = a->secs * AIL_BOSS_SECS_PCT / 100;
            Give(a->kind, (u8)(secs > 60 ? 60 : secs), 1);
        }
    }
    if (m->rot && !m->boss) {                       // a Spellrotted monster: a little rot now and then
        int depth = Plague_ZoneLevel((int)(gLevel.info - gLevels));
        if ((s32)Rng_Range(100) < ROT_AIL_PCT + 2 * depth)
            Ailment_Give(AIL_ROT, ROT_AIL_SECS);
    }
}

void Ailment_FromBoss(MobId species, u8 mech)
{
    if (gPlayer.hp <= 0)
        return;
    const AilmentHitDef *a = Find(species, mech);
    if (!a || !(a->chance >= 100 || (u8)Rng_Range(100) < a->chance))
        return;
    sBy = species;
    int b = BossFight_Current();                    // the boss's level: Lv 40+ casts bite harder
    const MobStats *st = Mob_StatsAt(species, b >= 0 && gMobs[b].species == species ? gMobs[b].lv : 0, true);
    if (!st || st->level < BOSS_AIL_LV) {
        Ailment_Give(a->kind, a->secs);
        return;
    }
    // a boss's stun: 2 s to Lv 64, 3 s to Lv 104, 4 s from Lv 105
    int stun = st->level >= 105 ? 4 : st->level >= 65 ? 3 : 2;
    int secs = a->kind == AIL_STUN ? (a->secs > stun ? a->secs : stun) : a->secs * AIL_BOSS_SECS_PCT / 100;
    Give(a->kind, (u8)(secs > 60 ? 60 : secs), 1);
}

// icons over the hero's head, side by side (the effects palette), with the spare effect sprite ids
int Ailment_DrawOver(int id, int last)
{
    u8 mask = Ailment_Mask();
    if (!mask || Death_Active())
        return id;
    static u8 sBlink;
    sBlink++;
    int n = 0;
    for (int k = 0; k < AIL_COUNT; k++)
        if (mask & (1u << k))
            n++;
    s32 cx = FX_INT(gPlayer.body.x), top = Body_DrawFeet(&gPlayer.body) - gPlayer.body.h - 22;
    s32 x0 = cx - n * 7;                            // 14 px apart, centred over the head
    for (int k = 0; k < AIL_COUNT && id <= last; k++) {
        if (!(mask & (1u << k)) || !sGfx[k])
            continue;
        s32 sx, sy;
        bool vis = Gfx_ToScreen(x0, top, 16, 16, &sx, &sy);
        bool blink = sTicks[k] < 2 * 60 && (sBlink & 8);   // its last two seconds
        if (k == AIL_POISON && sPow[k] && sPoisonPm >= 30)
            blink = (sBlink & 4) != 0;              // a boss's poison grown past 3 %: a fast pulse
        oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_OVER, SPRITE_PAL_FX, SpriteSize_16x16, SpriteColorFormat_16Color,
               sGfx[k], -1, false, !vis || blink, false, false, false);
        id++;
        x0 += 14;
    }
    return id;
}

// ---- lingering afflictions (ailment.h)

bool Affliction_Has(u8 kind) { return kind < AFF_COUNT && (gAfflictions & BIT(kind)); }

void Affliction_Give(u8 kind)
{
    if (kind >= AFF_COUNT || (gAfflictions & BIT(kind)))
        return;
    gAfflictions |= BIT(kind);
    Debuff_Landed(AIL_COUNT + kind, sBy);
    Ui_ToastNow(gAfflictionName[kind], TC_RED);
    Player_RecalcStats();
    Save_RequestSoon();
}

bool Affliction_FromBoss(MobId species, u8 mech)
{
    if (gPlayer.hp <= 0)
        return false;
    for (u32 i = 0; i < gAfflictHitCount; i++) {
        const AfflictHitDef *a = &gAfflictHits[i];
        if (a->species != species || (a->mech != mech && a->mech != AIL_MECH_ANY))
            continue;
        if (gAfflictions & BIT(a->aff))
            return false;
        if (WardAff() & BIT(a->aff)) {              // a ward keeps it off (and spends this fight's one)
            char b[40];
            snprintf(b, sizeof b, "%s warded", gAfflictionName[a->aff]);
            Ui_Toast(b, TC_MUTED);
            return true;
        }
        sBy = species;
        Affliction_Give(a->aff);
        return true;
    }
    return false;
}

void Affliction_Update(void)
{
    if (!(gAfflictions & BIT(AFF_WYRMVENOM)) || Death_Active() || gPlayer.hp <= 1 || !gLevel.info || gLevel.info->town)
        return;
    if (++sVenomTick < 120)                         // every two seconds, 0.5 % of MaxHP, never below 1 HP
        return;
    sVenomTick = 0;
    Dot(5);
}

u32 Affliction_Exp(u32 exp) { return gAfflictions & BIT(AFF_MIST) ? exp - exp * 15 / 100 : exp; }

int Affliction_AtkPct(void)
{
    return (gAfflictions & BIT(AFF_SPORESICK) ? 5 : 0) + (gAfflictions & BIT(AFF_FROSTBITE) ? 10 : 0);
}

int Affliction_JumpPct(void) { return gAfflictions & BIT(AFF_CRACKED) ? 90 : 100; }

const AilItemDef *Affliction_ItemDef(u16 item)
{
    for (u32 i = 0; i < gAilItemCount; i++)
        if (gAilItems[i].item == item)
            return &gAilItems[i];
    return NULL;
}

void Affliction_RemedyText(u16 mask, char *out, int n)
{
    int len = snprintf(out, n, "Cures");
    bool first = true;
    for (int k = 0; k < AFF_COUNT && len < n - 1; k++)
        if (mask & BIT(k)) {
            len += snprintf(out + len, n - len, "%s %s", first ? "" : ",", gAfflictionName[k]);
            first = false;
        }
}

bool Affliction_UseRemedy(u16 item)
{
    const AilItemDef *d = Affliction_ItemDef(item);
    u16 had = d ? (u16)(d->remedy & gAfflictions) : 0;
    if (!had)
        return false;
    gAfflictions &= (u16)~had;
    char b[48];
    int k = 0;
    while (!(had & BIT(k)))
        k++;
    snprintf(b, sizeof b, "%s cured", gAfflictionName[k]);
    Ui_ToastNow(b, TC_GREEN);
    Player_RecalcStats();
    Save_RequestSoon();
    return true;
}

// the
// afflictions in the top right corner, no timer; the buff bar runs on to their left (buffbar.c)
int Affliction_Shown(void)
{
    int n = 0;
    for (int k = 0; k < AFF_COUNT; k++)
        if ((gAfflictions & BIT(k)) && sGfx[AIL_COUNT + k])
            n++;
    return n;
}

int Affliction_DrawRow(int id, int last)
{
    if (!gAfflictions)
        return id;
    int n = 0;
    for (int k = 0; k < AFF_COUNT && id <= last; k++) {
        if (!(gAfflictions & BIT(k)) || !sGfx[AIL_COUNT + k])
            continue;
        oamSet(&oamMain, id, 256 - 4 - (n + 1) * 18, BuffBar_Y(), 0, SPRITE_PAL_FX, SpriteSize_16x16,
               SpriteColorFormat_16Color, sGfx[AIL_COUNT + k], -1, false, false, false, false, false);
        id++;
        n++;
    }
    return id;
}

// ---- boss prep: wards (ailment.h)

bool Ward_Use(u16 item)
{
    const AilItemDef *d = Affliction_ItemDef(item);
    if (!d || !d->wardSec)
        return false;
    int slot = -1;
    for (int i = 0; i < WARD_SLOTS && slot < 0; i++)     // the same ward: it starts over
        if (sWard[i].ticks && sWard[i].item == item)
            slot = i;
    for (int i = 0; i < WARD_SLOTS && slot < 0; i++)     // else a free slot
        if (!sWard[i].ticks)
            slot = i;
    if (slot < 0) {                                      // else the one closest to running out
        slot = 0;
        for (int i = 1; i < WARD_SLOTS; i++)
            if (sWard[i].ticks < sWard[slot].ticks)
                slot = i;
    }
    sWard[slot].item = item;
    sWard[slot].total = sWard[slot].ticks = (u32)d->wardSec * 60 * (100 + Companion_WardPct()) / 100;   // + a pet's Ward Time
    char b[48];
    snprintf(b, sizeof b, "%s: %um", gItems[item].name, (unsigned)(d->wardSec / 60));
    Ui_ToastNow(b, TC_GREEN);
    return true;
}

void Ward_Update(void)
{
    for (int i = 0; i < WARD_SLOTS; i++)
        if (sWard[i].ticks)
            sWard[i].ticks--;
}

void Ward_Clear(void) { memset(sWard, 0, sizeof sWard); }

bool Ward_Slot(int i, u16 *item, u32 *left, u32 *total)
{
    if (i < 0 || i >= WARD_SLOTS || !sWard[i].ticks)
        return false;
    *item = sWard[i].item;
    *left = sWard[i].ticks;
    *total = sWard[i].total;
    return true;
}

static int Names(char *out, int n, int len, u16 aff, u8 ail, bool *first)
{
    for (int k = 0; k < AFF_COUNT && len < n - 1; k++)
        if (aff & BIT(k)) {
            len += snprintf(out + len, n - len, "%s%s", *first ? "" : ", ", gAfflictionName[k]);
            *first = false;
        }
    for (int k = 0; k < AIL_COUNT && len < n - 1; k++)
        if (ail & (1u << k)) {
            len += snprintf(out + len, n - len, "%s%s", *first ? "" : ", ", gAilmentName[k]);
            *first = false;
        }
    return len;
}

void Ward_EffectText(const AilItemDef *d, char *out, int n)
{
    bool first = true;
    int len = snprintf(out, n, "Blocks ");
    len = Names(out, n, len, d->wardAff, d->wardAil, &first);
    if (len < n - 1)
        snprintf(out + len, n - len, ", %um", (unsigned)(d->wardSec / 60));
}

void Ward_ResistText(const AilItemDef *d, char *out, int n)
{
    bool first = true;
    int len = 0;
    out[0] = 0;
    if ((d->resAil & AIL_ALL) == AIL_ALL)
        len = snprintf(out, n, "All ailments");
    else
        len = Names(out, n, 0, 0, d->resAil, &first);
    if (len < n - 1)
        snprintf(out + len, n - len, " resist %u%%", d->resPct);
}

// ---- a boss's facts (boss panel, dungeon door, bestiary)

bool Ailment_BossInflicts(MobId species, char *out, int n)
{
    u8 m = 0;
    for (u32 i = 0; i < gAilmentHitCount; i++)
        if (gAilmentHits[i].species == species)
            m |= (u8)(1u << gAilmentHits[i].kind);
    if (!m)
        return false;
    bool first = true;
    Names(out, n, snprintf(out, n, "Inflicts: "), 0, m, &first);
    return true;
}

bool Ailment_BossLeaves(MobId species, char *out, int n)
{
    u16 m = 0;
    for (u32 i = 0; i < gAfflictHitCount; i++)
        if (gAfflictHits[i].species == species)
            m |= BIT(gAfflictHits[i].aff);
    if (!m)
        return false;
    bool first = true;
    Names(out, n, snprintf(out, n, "Leaves: "), m, 0, &first);
    return true;
}

bool Ailment_BossInfo(MobId species, char *out, int n)
{
    char a[64], b[48];
    bool hi = Ailment_BossInflicts(species, a, sizeof a), hl = Ailment_BossLeaves(species, b, sizeof b);
    if (hi && hl)
        snprintf(out, n, "%s. %s", a, b);
    else if (hi || hl)
        snprintf(out, n, "%s", hi ? a : b);
    return hi || hl;
}
