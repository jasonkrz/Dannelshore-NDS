#include "skill.h"
#include "boon.h"

#include <stdio.h>
#include <string.h>

#include "ailment.h"
#include "areafx.h"
#include "areatitle.h"
#include "death.h"
#include "favor.h"
#include "feel.h"
#include "fx.h"
#include "fixed.h"
#include "gfx.h"
#include "hfx.h"
#include "level.h"
#include "log.h"
#include "mob.h"
#include "player.h"
#include "scene.h"
#include "sfx.h"
#include "testmode.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/boon_icons.h"

#define MARK_HP_PCT  15
#define MARK_ATK_PCT 8
#define RAISE_INVULN 180
#define HEAL_TICKS   300
#define SKILL_GUARD_CAP 25              // a hero's own guard skills count this much at most in these two fights (%):
                                        // Pilgrim's Guise alone (70 %, always up) made every blow a scratch
// any blow of theirs, before guards and Torm: at least this % of max HP, while it has over 60 %, over 25 %, then under
// (then "still not dying enough ... the player has all of its favor by the
// end of the fight": good armour made a slam 9 %, and a flat 38 % was healed off between blows)
static const u8 kBlowMin[3] = { 52, 68, 85 };
#define BLOW_CAP_PCT 100                // one blow, before Torm: % of max HP

enum { B_NONE, B_DMG, B_CRIT, B_GUARD, B_HEAL, B_MISS, B_AIL, B_ROT };
static const u8 kVal[][GOD_TIERS] = {
    [B_NONE] = { 0, 0, 0 }, [B_DMG] = { 8, 16, 25 }, [B_CRIT] = { 5, 10, 15 }, [B_GUARD] = { 7, 14, 20 },
    [B_HEAL] = { 1, 1, 2 }, [B_MISS] = { 4, 7, 10 }, [B_AIL] = { 20, 35, 50 }, [B_ROT] = { 6, 12, 18 },
};

static bool sRot;                       // Moander stands with the hero (the council's fight), not the gods
static int sHost = -1;                  // the boss's gMobs index while the boons are on
static const LevelInfo *sLevel;
static u8 sMarks, sLimit, sSpent, sLight, sHealT;
static s8 sBy = -1;                     // the god of the last raise, -1 Moander

static u8 KindOf(u8 god)                // by gods.json key order: the names are the stable part
{
    static const struct { const char *name; u8 kind; } k[] = {
        { "Lathander", B_DMG }, { "Tempus", B_CRIT }, { "Torm", B_GUARD }, { "Sylvanus", B_HEAL }, { "Leira", B_MISS }, { "Talona", B_AIL }, { "Moander", B_ROT },
    };
    for (u32 i = 0; i < sizeof k / sizeof *k; i++)
        if (!strcmp(gGods[god].name, k[i].name))
            return k[i].kind;
    return B_NONE;
}

static int Val(u8 kind)                 // what the hero's blessings give of it now
{
    if (sHost < 0 || (kind == B_ROT) != sRot)
        return 0;
    for (u8 g = 0; g < GOD_COUNT; g++)
        if (KindOf(g) == kind && Favor_Tier(g))
            return kVal[kind][Favor_Tier(g) - 1];
    return 0;
}

static u8 LimitOf(int i)
{
    if (i < 0 || (u32)i >= gMobCount || !gMobs[i].boss || gMobs[i].state >= MS_DIE)
        return 0;
    for (int k = 0; k < BOSS_MECH_COUNT; k++)
        if (gBossMechs[k].species == gMobs[i].species)
            return gBossMechs[k].marks;
    return 0;
}

// The last two bosses are as strong as who comes: a hero in the best of everything deals 20 times what one in
// found gear does (Lv 118 Oniwaban: 9 s against 200 s for the same HP). Their HP follows the might of the hero's gear and
// stats (Combat_Might: no buff, no god's boon, so those still shorten the fight), never far under the boss's own HP. Taken as
// the fight starts; better gear put on during it counts too.
#define MIGHT_REF 3400
#define MIGHT_MAX 6000
#define MIGHT_EASE 60                   // Lv 118 Oniwaban in found gear, partial favor: 42 % of it left at 400 s without this
#define MIGHT_LOW 50
#define NO_GOD_HP 30                    // % more HP with no god on the hero's side
static int sHpPct = 100;

// The other story bosses keep their own HP, but no hero ends one in a few seconds. In melonDS on auto-hunt, no damage
// taken: Magnus fell to a Lv 112 Barbarian in the best gear in 3-5 s (769K HP) and in 10 s with 10.4M, to a Lv 84 in the level's
// own gear in 19 s (407K; 125 s in the boss pass of 12-10, before subclasses and the skill web). A hero deals 5-9 x might x
// ClassPct a second in such a fight: HP for LORE_SECS of MIGHT_DPS is the least a story boss has.
#define LORE_SECS 40
#define MIGHT_DPS 6
static int sLore = -1, sLorePct = 100;  // the story boss it holds for (gMobs index), its HP in % of its own
static u16 sLoreKind;

int Boon_BossHpPct(u16 species)
{
    if (sLore >= 0 && species == sLoreKind)
        return sLorePct;
    if (sHpPct == 100)
        return 100;
    for (int k = 0; k < BOSS_MECH_COUNT; k++)
        if (gBossMechs[k].species == species)
            return gBossMechs[k].marks ? sHpPct : 100;
    return 100;
}

// ... and its class: the same gear and stats do less in some hands. From one minute each in melonDS, Lv 118 in the best gear with
// every god (tools/last_fight_sim_2026_12_23.py CHECK): 15-20 % of its HP in 50 s, but Druid and Mob 8 %, Homesteader 5 %
static int ClassPct(void)
{
    switch (gPlayer.classId) {
    case CLASS_HOMESTEADER: return 42;
    case CLASS_DRUID: case CLASS_MOB: return 50;
    case CLASS_NECROMANCER: return 75;
    case CLASS_HUNTER: case CLASS_TINKERER: return 90;
    default: return 100;
    }
}

// how much of the easing for found gear the hero gets: the gods hold it back.
// Four who favour the hero: all of it, none: not a bit. Moander's own fight: all of it
static int Held(void)
{
    if (sRot)
        return 4;
    int n = 0;
    for (u8 g = 0; g < GOD_COUNT; g++)
        n += Favor_Tier(g) && KindOf(g) && KindOf(g) != B_ROT;
    return n > 4 ? 4 : n;
}

static void Match(bool fresh)
{
    s64 p = (s64)Player_Might() * 100 / MIGHT_REF;
    p = p * (100 + NO_GOD_HP * (4 - Held()) / 4) / 100 - MIGHT_EASE * Held() / 4;                                    // (nothing to the best gear, half off for found gear)
    int pct = (p < MIGHT_LOW ? MIGHT_LOW : p > MIGHT_MAX ? MIGHT_MAX : (int)p) * ClassPct() / 100;
    if (fresh ? pct == sHpPct : pct <= sHpPct)
        return;
    Mob *m = &gMobs[sHost];
    s64 was = Mob_MaxHp(m);
    sHpPct = pct;
    s64 hp = was > 0 ? (s64)m->hp * Mob_MaxHp(m) / was : Mob_MaxHp(m);
    m->hp = hp < 1 ? 1 : (s32)hp;
}

static void LoreFloor(int boss)
{
    if (sLore >= 0 && ((u32)sLore >= gMobCount || gMobs[sLore].species != sLoreKind || !gMobs[sLore].boss))
        sLore = -1;
    bool fresh = sLore < 0;
    if (fresh) {
        if (boss < 0 || (u32)boss >= gMobCount || gMobs[boss].state >= MS_DIE || !Mob_IsLore(&gMobs[boss]) || LimitOf(boss) ||
            Scene_Active())
            return;
        sLorePct = 100;
        sLoreKind = gMobs[boss].species;
        sLore = boss;
    }
    Mob *m = &gMobs[sLore];
    if (m->state >= MS_DIE)
        return;
    s64 was = Mob_MaxHp(m), own = was * 100 / sLorePct;
    s64 least = (s64)Player_Might() * ClassPct() / 100 * MIGHT_DPS * LORE_SECS;
    int pct = own > 0 && least > own ? (int)(least * 100 / own) : 100;
    if (gTest.on && fresh)
        Log("test: story boss, might %ld, HP %d%%", (long)Player_Might(), pct);
    if (pct <= sLorePct)                // (better gear put on during the fight counts, worse doesn't)
        return;
    sLorePct = pct;
    s64 hp = was > 0 ? (s64)m->hp * Mob_MaxHp(m) / was : Mob_MaxHp(m);
    m->hp = hp < 1 ? 1 : (s32)hp;
}

static void Off(void)
{
    if (sHost < 0)
        return;
    sHost = -1;
    sMarks = sSpent = sLight = 0;
    Player_RecalcStats();
}

void Boon_Update(int boss)
{
    if (sLevel != gLevel.info) {
        sLevel = gLevel.info;
        Off();
        sLore = -1;
        sLorePct = 100;
    }
    LoreFloor(boss);
    if (sHost >= 0 && (Death_Active() || !LimitOf(sHost)))
        Off();
    if (sHost < 0 && !Death_Active() && !Scene_Active() && LimitOf(boss)) {
        sHost = boss;                   // (it holds to the end: walking off, or the thing under the ground, doesn't end it)
        sLimit = LimitOf(boss) & ~MARKS_MOANDER;
        sRot = (LimitOf(boss) & MARKS_MOANDER) != 0;
        sHealT = 0;
        Player_RecalcStats();
        Match(true);
        Log("test: might %ld, boss HP %d%%", (long)Player_Might(), sHpPct);
        for (u8 g = 0; g < GOD_COUNT; g++) {
            char t[56];
            if (Favor_Tier(g) && KindOf(g) && (KindOf(g) == B_ROT) == sRot) {
                int n = snprintf(t, sizeof t, "%s: ", gGods[g].name);
                if (Boon_Text(g, Favor_Tier(g) - 1, t + n, sizeof t - n))
                    Ui_Toast(t, TC_GOLD);
            }
        }
        Log("test: boons on, damage +%d, crit +%d, guard %d, heal %d, miss %d", Val(B_DMG), Val(B_CRIT), Val(B_GUARD), Val(B_HEAL),
            Val(B_MISS));
    }
    if (sLight)
        sLight--;
    if (sHost >= 0)
        Match(false);
    if (sHost >= 0 && !Scene_Active() && gPlayer.hp > 0 && (sHealT = sHealT + 1 >= 60 ? 0 : sHealT + 1) == 0) {
        static u8 sec;                  // (a second at a time: HEAL_TICKS doesn't fit a u8)
        if (++sec >= HEAL_TICKS / 60) {
            sec = 0;
            s32 max = Player_MaxHp(), h = max * Val(B_HEAL) / 100;
            if (h && gPlayer.hp < max) {
                gPlayer.hp = gPlayer.hp + h > max ? max : gPlayer.hp + h;
                Fx_Spawn(FX_AURA_GOLD, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 14, false);
            }
        }
    }
}

void Boon_AddMods(StatBlock *s)
{
    if (sHost < 0)
        return;
    s->v[STAT_DMG_PCT] += Val(B_DMG) + Val(B_ROT);
    s->v[STAT_CRIT_RATE] += Val(B_CRIT);
    s->v[STAT_MAX_HP] = s->v[STAT_MAX_HP] * (100 - MARK_HP_PCT * sMarks) / 100;
    s->v[STAT_WATK] = s->v[STAT_WATK] * (100 - MARK_ATK_PCT * sMarks) / 100;
    s->v[STAT_MATK] = s->v[STAT_MATK] * (100 - MARK_ATK_PCT * sMarks) / 100;
}

int Boon_Stage(void)
{
    if (sHost < 0 || (u32)sHost >= gMobCount)
        return 0;
    s64 hp = (s64)gMobs[sHost].hp * 100, max = Mob_MaxHp(&gMobs[sHost]);
    return hp > max * 60 ? 0 : hp > max * 25 ? 1 : 2;
}

s32 Boon_Blow(s32 dmg)
{
    s32 min = Player_MaxHp() * (sHost >= 0 ? kBlowMin[Boon_Stage()] : 0) / 100;
    int m = sHpPct > 1000 ? 1000 : sHpPct, held = 1000 * (4 - Held()) / 4;
    m = m > held ? m : held;                            // (no god: the full weight of it, whatever the gear)
    min = min * (50 + 50 * m / 1000) / 100;                // a hero in found gear, four gods: about half of it
    if (sRot)                                           // Moander's side: raises only, no god turns a blow aside
        min = min * (sLimit > 1 ? 58 : 45) / 100;       // (five fights in a row: each councillor hits softer than the Archdruid)
    if (sHost < 0 || dmg <= 0)
        return dmg;
    s32 most = min * 3 / 2;                             // (the big casts took all of a light hero's HP at once: three falls in 50 s)
    return dmg < min ? min : dmg > most ? most : dmg;
}

s32 Boon_SkillGuard(s32 pct) { return sHost >= 0 && pct > SKILL_GUARD_CAP ? SKILL_GUARD_CAP : pct; }

s32 Boon_Guard(s32 dmg)
{
    if (sHost < 0 || dmg <= 0)
        return dmg;
    if ((int)Rng_Range(100) < Val(B_MISS)) {
        Ui_ToastNow("Leira hides you", TC_GOLD);
        return 0;
    }
    s32 cap = Player_MaxHp() * BLOW_CAP_PCT / 100;      // (these bosses hit hard enough that a caster's touch would be past it)
    dmg = (dmg > cap ? cap : dmg) * (100 - Val(B_GUARD)) / 100;
    return dmg < 1 ? 1 : dmg;
}

u8 Boon_AilSecs(u8 kind, u8 secs)
{
    return kind == AIL_ROT || kind == AIL_POISON ? (u8)(secs * (100 - Val(B_AIL)) / 100) : secs;
}

bool Boon_Raise(void)
{
    if (sHost < 0 || sMarks >= sLimit)
        return false;
    sBy = -1;
    for (u8 g = 0; g < GOD_COUNT && sBy < 0 && !sRot; g++)
        if (!gGods[g].secret && Favor_Earned(g) && !(sSpent >> g & 1))
            sBy = (s8)g;
    if (sBy < 0 && !sRot)               // no god left who favours the hero
        return false;
    if (sBy >= 0)
        sSpent |= (u8)(1u << sBy);
    sMarks++;
    Ailment_Clear();
    Player_RecalcStats();
    gPlayer.hp = sBy >= 0 ? Player_MaxHp() : Player_MaxHp() / 2;
    gPlayer.invuln = RAISE_INVULN;
    sLight = 70;
    s32 x = FX_INT(gPlayer.body.x), feet = Body_DrawFeet(&gPlayer.body);
    if (sBy < 0) {
        AreaFx_Play(AREAFX_HANDS, x - 40, x + 40, feet, false, 1, false);
        Skill_MoanderNear(x);
    }
    for (int k = -1; k <= 1; k++)
        Fx_Spawn(sBy >= 0 ? FX_AURA_GOLD : FX_DUST, x + k * 22, feet - 14, k < 0);
    Hfx_Ripple(8, 48);
    Feel_Shake(5, 40);
    Sfx_PlayPitch(sBy >= 0 ? SND_CHEST : SND_CAST, sBy >= 0 ? 700 : 380);
    char t[48];
    snprintf(t, sizeof t, "%s raises you", sBy >= 0 ? gGods[sBy].name : "Moander");
    Ui_ToastNow(t, sBy >= 0 ? TC_GOLD : TC_EPIC);
    snprintf(t, sizeof t, "%u of %u", sMarks, sLimit);
    AreaTitle_Warn("Mark of Moander", t);
    Log("test: raised by %s, mark %u of %u, HP %ld", sBy >= 0 ? gGods[sBy].name : "Moander", (unsigned)sMarks, (unsigned)sLimit,
        (long)gPlayer.hp);
    return true;
}

int Boon_Marks(u8 *limit)
{
    if (limit)
        *limit = sLimit;
    return sHost >= 0 ? sMarks : 0;
}

bool Boon_ByMoander(void) { return sHost >= 0 && sRot; }
bool Boon_On(void) { return sHost >= 0; }

int Boon_Light(void) { return !sLight ? 0 : sBy >= 0 ? 1 : -1; }

bool Boon_Text(u8 god, u8 tier, char *out, int n)
{
    static const char *const f[] = { "", "damage +%d%%", "crit rate +%d%%", "damage taken -%d%%", "heal %d%% / 5s", "%d%% of blows miss",
                                     "Rot, Poison -%d%%", "damage +%d%%" };
    u8 k = KindOf(god);
    if (!k || tier >= GOD_TIERS)
        return false;
    snprintf(out, n, f[k], kVal[k][tier]);
    return true;
}

// ---- the icons: 16x16, two shared palettes (tools/make_boon_icons_2026_12_23.py), pips drawn on as they go up

#define ICONS 8                         // the gods, then the Mark
#define OAM_BOON (OAM_MOB_LAST - 2 - ICONS)   // free monster sprites (slots fill from the front); the last three are a big boss's
_Static_assert(GOD_COUNT + 1 == ICONS && BOON_MARK == GOD_COUNT, "boon_icons.h: re-run tools/make_boon_icons_2026_12_23.py");

static u16 *sGfx[ICONS];
static u8 sPips[ICONS], sPal[2] = { 0xFF, 0xFF };
static bool sShown;

static void Upload(int g, u8 pips)
{
    static u8 px[128] ALIGN(4);
    memcpy(px, gBoonIconPx[g], sizeof px);
    for (int p = 0; p < pips && p < 5; p++)
        for (int y = 12; y < 16; y++)
            for (int x = p * 5; x < p * 5 + 5 && x < 16; x++) {
                u8 *b = &px[((y >> 3) * 2 + (x >> 3)) * 32 + (y & 7) * 4 + (x & 7) / 2];
                u8 c = y == 12 || y == 15 || x == p * 5 || x == p * 5 + 4 ? BOON_PAL_DARK : BOON_PAL_GOLD;
                *b = x & 1 ? (u8)((*b & 0x0F) | c << 4) : (u8)((*b & 0xF0) | c);
            }
    DC_FlushRange(px, sizeof px);
    dmaCopy(px, sGfx[g], sizeof px);
}

void Boon_Draw(void)
{
    if (sHost < 0 || Scene_Active()) {
        // the art goes back even if a scene had hidden the icons first: two of the few palettes stayed taken
        for (int g = 0; g < ICONS; g++) {
            if (sShown)
                Gfx_Hide(OAM_BOON + g);
            if (sHost < 0 && sGfx[g]) {
                oamFreeGfx(&oamMain, sGfx[g]);
                sGfx[g] = NULL;
            }
        }
        for (int k = 0; k < 2 && sHost < 0; k++)
            if (sPal[k] != 0xFF) {
                Pal_Free(sPal[k]);
                sPal[k] = 0xFF;
            }
        sShown = false;
        return;
    }
    sShown = true;
    for (int k = 0; k < 2; k++)
        if (sPal[k] == 0xFF) {
            sPal[k] = Pal_Alloc();
            if (sPal[k] == 0xFF)
                return;
            Pal_Write(sPal[k], gBoonIconPal[k]);
        }
    int n = 0;
    for (int i = 0; i < ICONS; i++) {
        int g = i ? i - 1 : BOON_MARK;                  // the Mark in the corner, then the gods in their order
        bool rot = g != BOON_MARK && KindOf((u8)g) == B_ROT;
        u8 pips = g == BOON_MARK ? sMarks : KindOf((u8)g) && rot == sRot ? Favor_Tier((u8)g) : 0;
        if (!pips && !(rot && sRot)) {                  // (Moander's shows with no blessings too: it is there)
            Gfx_Hide(OAM_BOON + g);
            continue;
        }
        if (!sGfx[g]) {
            sGfx[g] = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color);
            sPips[g] = 0xFF;
            if (!sGfx[g])
                continue;
        }
        if (sPips[g] != pips)
            Upload(g, sPips[g] = pips);
        oamSet(&oamMain, OAM_BOON + g, 256 - 4 - (n + 1) * 18, 23, 0, sPal[gBoonIconPalOf[g]], SpriteSize_16x16, SpriteColorFormat_16Color,
               sGfx[g], -1, false, false, false, false, false);
        n++;
    }
}
