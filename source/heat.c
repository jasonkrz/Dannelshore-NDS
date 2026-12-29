#include "hardcore.h"
#include "heat.h"
#include <string.h>

#include "areafx.h"
#include "areatitle.h"
#include "death.h"
#include "gfx.h"
#include "physics.h"
#include "dungeon.h"
#include "feel.h"
#include "fixed.h"
#include "fx.h"
#include "level.h"
#include "mob.h"
#include "player.h"
#include "scene.h"
#include "sfx.h"
#include "text.h"
#include "ui_common.h"

const HeatDef gHeat[HEAT_COUNT] = {
    [HEAT_FORTIFIED]  = { "Fortified",  "Monsters: +20% HP, +10% damage a rank", 3, 1 },
    [HEAT_TYRANNICAL] = { "Tyrannical", "The boss: +25% HP, +10% damage a rank", 3, 1 },
    [HEAT_RAGING]     = { "Raging",     "Monsters under 30% HP hit 40% harder", 1, 2 },
    [HEAT_BOLSTERING] = { "Bolstering", "A death heals monsters near it; +10% damage", 1, 2 },
    [HEAT_BURSTING]   = { "Bursting",   "A death bursts after 1.5 s (rank 2: harder)", 2, 2 },
    [HEAT_VOLCANIC]   = { "Volcanic",   "Vents open under you (rank 2: more often)", 2, 1 },
    [HEAT_QUAKING]    = { "Quaking",    "The floor quakes every 14 s; airborne is safe", 1, 2 },
    [HEAT_GRIEVOUS]   = { "Grievous",   "Healing 40% weaker", 1, 1 },
    [HEAT_DEADLINE]   = { "Deadline",   "Par time 30% shorter", 1, 1 },
    [HEAT_SPITEFUL]   = { "Spiteful",   "A death leaves a shade that chases you for 8 s", 1, 2 },
    [HEAT_SANGUINE]   = { "Sanguine",   "A death leaves a pool that heals monsters in it", 1, 1 },
    [HEAT_STORMING]   = { "Storming",   "Whirlwinds sweep the floor (rank 2: more often)", 2, 1 },
    [HEAT_ENTANGLING] = { "Entangling", "Vines sprout under you and root you for 2 s", 1, 1 },
    [HEAT_HASTY]      = { "Hasty",      "Monsters move and attack 25% faster", 1, 2 },
};

static u8 sPick[HEAT_SAVE];
static u8 sBest[HEAT_SAVE_DUNS];

int Heat_Pick(int k) { return k >= 0 && k < HEAT_COUNT ? sPick[k] : 0; }

void Heat_SetPick(int k, int rank)
{
    if (k >= 0 && k < HEAT_COUNT)
        sPick[k] = (u8)(rank < 0 ? 0 : rank > gHeat[k].ranks ? gHeat[k].ranks : rank);
}

int Heat_PactTotal(void)
{
    int t = 0;
    for (int k = 0; k < HEAT_COUNT; k++)
        t += sPick[k] * gHeat[k].heat;
    return t;
}

int Heat_Max(void)
{
    int t = 0;
    for (int k = 0; k < HEAT_COUNT; k++)
        t += gHeat[k].ranks * gHeat[k].heat;
    return t;
}

static bool InRun(void) { return Dungeon_Hard() && gLevel.info && gLevel.info->dungeon != 0xFF; }

int Heat_Rank(int k) { return InRun() ? Heat_Pick(k) : 0; }
int Heat_Now(void) { return InRun() ? Heat_PactTotal() : 0; }
int Heat_LootPct(void) { return 100 + HEAT_LOOT_PER * Heat_Now(); }
u8 Heat_Best(int d) { return d >= 0 && d < HEAT_SAVE_DUNS ? sBest[d] : 0; }

void Heat_OnHardClear(int d)
{
    int h = Heat_PactTotal();
    if (d >= 0 && d < HEAT_SAVE_DUNS && h > sBest[d])
        sBest[d] = (u8)h;
}

s32 Heat_MobHpPct(bool boss)
{
    return boss ? 100 + 25 * Heat_Rank(HEAT_TYRANNICAL) : 100 + 20 * Heat_Rank(HEAT_FORTIFIED);
}

// ------------------------------------------------------------------ per monster (RAM only: a map change clears it)

#define BOLSTER_MAX 5
static u8 sBolster[MAX_MOBS];       // Bolstering stacks
static bool sRaged[MAX_MOBS];       // Raging's flash shown

s32 Heat_MobDmg(const void *mob, s32 d)
{
    const Mob *m = mob;
    if (!InRun())
        return d;
    int i = (int)(m - gMobs);
    int pct = 100 + 10 * Heat_Rank(m->boss ? HEAT_TYRANNICAL : HEAT_FORTIFIED);
    if (!m->boss && Heat_Rank(HEAT_RAGING) && (s64)m->hp * 100 < (s64)Mob_MaxHp(m) * 30) {
        pct += 40;
        if (i >= 0 && i < MAX_MOBS && !sRaged[i]) {
            sRaged[i] = true;
            Fx_Spawn(FX_RAGE, FX_INT(m->body.x), Body_DrawFeet(&m->body) - 16, false);
        }
    }
    if (i >= 0 && i < MAX_MOBS)
        pct += 10 * sBolster[i];
    return d * pct / 100;
}

s32 Heat_Heal(s32 hp) { return Heat_Rank(HEAT_GRIEVOUS) ? hp * 60 / 100 : hp; }
u32 Heat_Par(u32 par) { return Heat_Pick(HEAT_DEADLINE) ? par * 70 / 100 : par; }

// Hasty: trash only (a boss keeps its own pace: its patterns are timed)
s32 Heat_MobSpeed(const void *mob, s32 v)
{
    const Mob *m = mob;
    return Heat_Rank(HEAT_HASTY) && !m->boss ? v * 125 / 100 : v;
}

bool Heat_HastyTick(const void *mob)        // one frame in three counts twice: cooldowns run 4/3 as fast (-25 %)
{
    const Mob *m = mob;
    static u8 sTick;
    return Heat_Rank(HEAT_HASTY) && !m->boss && m->atkCd > 1 && (++sTick % 3) == 0;
}

// ------------------------------------------------------------------ blasts: a zone on the floor, a fuse, then a hit

#define BLASTS 6
typedef struct { s32 x0, x1, y; u16 t; u8 pct, burn; bool on; } Blast;   // burn: frames the pillar still stands
static Blast sBlast[BLASTS];

static void Arm(s32 x, s32 half, s32 y, u16 fuse, u8 pct)
{
    for (int k = 0; k < BLASTS; k++)
        if (!sBlast[k].on) {
            sBlast[k] = (Blast){ x - half, x + half, y, fuse, pct, 0, true };
            Fx_Spawn(FX_GLYPH, x, y - 8, false);    // (the catalog's rune circle: make_fx.py heat_fx)
            return;
        }
}

static void ShadeAt(s32 x, s32 y);
static void PoolAt(s32 x, s32 y);

void Heat_OnMobDeath(const void *mob)
{
    const Mob *dead = mob;
    if (!InRun())
        return;
    s32 x = FX_INT(dead->body.x), y = Body_DrawFeet(&dead->body);
    if (Heat_Rank(HEAT_BOLSTERING) && !dead->boss)
        for (u32 i = 0; i < gMobCount && i < MAX_MOBS; i++) {
            Mob *m = &gMobs[i];
            if (m == dead || !Mobs_Alive(i) || m->boss || abs_s32(FX_INT(m->body.x) - x) > 200)
                continue;
            s32 max = Mob_MaxHp(m);
            m->hp = m->hp + max / 5 > max ? max : m->hp + max / 5;
            if (sBolster[i] < BOLSTER_MAX)
                sBolster[i]++;
            Fx_Spawn(FX_BOLSTER, FX_INT(m->body.x), Body_DrawFeet(&m->body) - m->body.h / 2, false);
        }
    int b = Heat_Rank(HEAT_BURSTING);
    if (b && !dead->boss)
        Arm(x, 40, y, 90, (u8)(b > 1 ? 20 : 12));
    if (Heat_Rank(HEAT_SPITEFUL) && !dead->boss)
        ShadeAt(x, y);
    if (Heat_Rank(HEAT_SANGUINE) && !dead->boss && !Mob_IsFlier(dead))
        for (s32 dy = 0; dy <= 48; dy++)            // on the floor under it (a blow may have thrown it up)
            if (Body_FloorAt(x, y + dy)) {
                PoolAt(x, y + dy);
                break;
            }
}

static u16 sVent, sQuake;

// ------------------------------------------------------------------ shades, pools, whirlwinds, vines

#define SHADES      3
#define SHADE_RISE  45              // frames it rises before it moves or hits
#define SHADE_LIFE  (SHADE_RISE + 480)  // then 8 s
#define SHADE_V     FX(0.95)        // a touch slower than the hero's walk (1.35)
#define SHADE_PCT   8               // its touch: % of MaxHP, then it's gone
#define POOLS       3
#define POOL_LIFE   600             // 10 s
#define POOL_HALF   22
#define POOL_HEAL   4               // % MaxHP every POOL_EVERY frames to a monster in it
#define POOL_EVERY  30
#define STORM_LIFE  340
#define STORM_V     FX(0.9)
#define STORM_PCT   10
#define VINE_WARN   90              // the vines sprout, then shut
#define VINE_HOLD   120             // rooted 2 s
#define VINE_HALF   20

typedef struct { fx x, y; u16 t; bool on; } Shade;
typedef struct { s32 x, y; u16 t; bool on; } Pool;
static Shade sShade[SHADES];
static Pool sPool[POOLS];
static struct { fx x; s32 y; s8 dir; u16 t; bool on, hit; } sStorm;
static struct { s32 x, y; u16 t; bool on, held; } sVine;
static u16 sStormT, sVineT, sPoolTick;
static u8 sAnim;

bool Heat_Rooted(void) { return sVine.on && sVine.held; }

static void ShadeAt(s32 x, s32 y)
{
    int k = 0;
    for (int i = 0; i < SHADES; i++)            // a free one, else the oldest
        if (!sShade[i].on) {
            k = i;
            break;
        } else if (sShade[i].t > sShade[k].t) {
            k = i;
        }
    sShade[k] = (Shade){ FX(x), FX(y - 16), 0, true };
}

static void PoolAt(s32 x, s32 y)
{
    int k = 0;
    for (int i = 0; i < POOLS; i++)
        if (!sPool[i].on) {
            k = i;
            break;
        } else if (sPool[i].t > sPool[k].t) {
            k = i;
        }
    sPool[k] = (Pool){ x, y, 0, true };
}

static void HitHero(int pct, s32 fromX)
{
    gLastHitBy = MOB_NONE;
    Player_TakeHit(Player_MaxHp() * pct / 100, fromX);
}

static void TickShades(s32 px, s32 midY)
{
    for (int i = 0; i < SHADES; i++) {
        Shade *h = &sShade[i];
        if (!h->on)
            continue;
        if (++h->t >= SHADE_LIFE) {
            h->on = false;
            Fx_Spawn(FX_DRAIN, FX_INT(h->x), FX_INT(h->y), false);
            continue;
        }
        if (h->t < SHADE_RISE) {
            h->y -= FX(0.3);
            continue;
        }
        s32 dx = px - FX_INT(h->x), dy = midY - FX_INT(h->y);
        s32 d = abs_s32(dx) + abs_s32(dy);
        if (d > 0) {
            h->x += SHADE_V * dx / d;
            h->y += SHADE_V * dy / d;
        }
        if (abs_s32(dx) < 14 && abs_s32(dy) < 20 && !gPlayer.invuln) {
            HitHero(SHADE_PCT, FX_INT(h->x));
            Fx_Spawn(FX_DRAIN, FX_INT(h->x), FX_INT(h->y), false);
            h->on = false;
        }
    }
}

static void TickPools(void)
{
    bool heal = ++sPoolTick % POOL_EVERY == 0, glow = sPoolTick % (POOL_EVERY * 2) == 0;
    for (int k = 0; k < POOLS; k++) {
        Pool *p = &sPool[k];
        if (!p->on)
            continue;
        if (++p->t >= POOL_LIFE) {
            p->on = false;
            continue;
        }
        if (!heal)
            continue;
        for (u32 i = 0; i < gMobCount && i < MAX_MOBS; i++) {
            Mob *m = &gMobs[i];
            s32 mx = FX_INT(m->body.x), feet = Body_DrawFeet(&m->body);
            if (!Mobs_Alive(i) || m->boss || abs_s32(mx - p->x) > POOL_HALF || abs_s32(feet - p->y) > 16)
                continue;
            s32 max = Mob_MaxHp(m);
            if (m->hp >= max)
                continue;
            m->hp = m->hp + max * POOL_HEAL / 100 > max ? max : m->hp + max * POOL_HEAL / 100;
            if (glow)
                Fx_Spawn(FX_BOLSTER, mx, feet - m->body.h / 2, false);
        }
    }
}

static void TickStorm(s32 px, s32 feet, bool fight)
{
    int r = Heat_Rank(HEAT_STORMING);
    if (r && fight && !sStorm.on && ++sStormT >= (r > 1 ? 600 : 900)) {
        sStormT = 0;
        s8 side = Rng_Range(2) ? 1 : -1;            // it comes in from off one side and crosses the hero's spot
        sStorm.x = FX(px + side * 150);
        sStorm.y = feet;
        sStorm.dir = (s8)-side;
        sStorm.t = 0;
        sStorm.on = true;
        sStorm.hit = false;
    }
    if (!sStorm.on)
        return;
    if (++sStorm.t >= STORM_LIFE) {
        sStorm.on = false;
        return;
    }
    sStorm.x += sStorm.dir * STORM_V;
    if ((sStorm.t & 15) == 0)
        Fx_Spawn(FX_DUST, FX_INT(sStorm.x) - sStorm.dir * 10, sStorm.y - 6, sStorm.dir > 0);
    s32 dx = px - FX_INT(sStorm.x);
    if (!sStorm.hit && abs_s32(dx) < 13 && feet <= sStorm.y + 8 && feet >= sStorm.y - 64 && !gPlayer.invuln) {
        sStorm.hit = true;
        HitHero(STORM_PCT, FX_INT(sStorm.x) - sStorm.dir * 8);   // thrown on the way it blows
        Feel_Shake(2, 10);
    }
}

static void TickVines(s32 px, s32 feet, bool fight)
{
    if (Heat_Rank(HEAT_ENTANGLING) && fight && !sVine.on && gPlayer.body.grounded && ++sVineT >= 720) {
        sVineT = 0;
        sVine.x = px;
        sVine.y = feet;
        sVine.t = 0;
        sVine.on = true;
        sVine.held = false;
    }
    if (!sVine.on)
        return;
    ++sVine.t;
    if (!sVine.held && sVine.t == VINE_WARN) {      // they shut
        if (abs_s32(px - sVine.x) <= VINE_HALF && abs_s32(feet - sVine.y) < 16) {
            sVine.held = true;
            sVine.x = px;
            Ui_Toast("Rooted", TC_RED);
        }
    }
    if ((sVine.held && sVine.t >= VINE_WARN + VINE_HOLD) || (!sVine.held && sVine.t >= VINE_WARN + 16)) {
        sVine.on = sVine.held = false;
        Fx_Spawn(FX_DUST, sVine.x, sVine.y - 6, false);
    }
}

int Heat_DrawFx(int id, int last)
{
    sAnim++;
    if (sStorm.on && id <= last)
        Fx_DrawAt(id++, FX_STORM, (sAnim / 6) & 1, FX_INT(sStorm.x), sStorm.y - 32, (sAnim / 12) & 1);
    for (int i = 0; i < SHADES && id <= last; i++)
        if (sShade[i].on) {
            const Shade *h = &sShade[i];
            bool fade = h->t >= SHADE_LIFE - 60 && (sAnim & 2);         // its last second: it flickers out
            if (h->t < SHADE_RISE && (h->t & 2))                       // rising: half there
                continue;
            Fx_DrawAt(id, FX_SHADE, (sAnim / 8) & 1, FX_INT(h->x), FX_INT(h->y), FX_INT(h->x) > FX_INT(gPlayer.body.x));
            if (fade)
                Gfx_Hide(id);
            id++;
        }
    if (sVine.on && id <= last) {
        u8 fr = sVine.held || sVine.t >= VINE_WARN ? 1 : 0;
        if (fr || (sAnim & 4))                                          // sprouting: it blinks
            Fx_DrawAt(id++, FX_VINES, fr, sVine.x, sVine.y - 8, false);
    }
    for (int k = 0; k < POOLS && id <= last; k++)
        if (sPool[k].on && !(sPool[k].t >= POOL_LIFE - 60 && (sAnim & 2))) {
            Fx_DrawAt(id, FX_POOL, (sAnim / 10) & 1, sPool[k].x, sPool[k].y - 8, false);
            oamMain.oamMemory[id++].priority = 3;                       // under the monsters standing in it
        }
    return id;
}

static bool Fighting(void)          // a monster still stands on this floor
{
    for (u32 i = 0; i < gMobCount; i++)
        if (Mobs_Alive(i))
            return true;
    return false;
}

void Heat_Tick(void)
{
    static const void *sMap;
    if (gLevel.info != sMap) {                      // a new floor: nothing carries over
        sMap = gLevel.info;
        Heat_Clear();
    }
    if (!InRun() || Death_Active() || Scene_Active()) {
        if (!InRun())
            Heat_Clear();
        return;
    }
    s32 px = FX_INT(gPlayer.body.x), feet = Body_DrawFeet(&gPlayer.body);
    for (int k = 0; k < BLASTS; k++) {
        Blast *z = &sBlast[k];
        if (!z->on)
            continue;
        s32 cx = (z->x0 + z->x1) / 2;
        if (z->burn) {                              // the pillar stands a moment (one effect play is 8 frames)
            if (--z->burn == 0)
                z->on = false;
            else if ((z->burn & 7) == 0)
                Fx_Spawn(FX_VENT, cx, z->y - 32, false);
            continue;
        }
        if (z->t && --z->t) {
            if ((z->t % 12) == 0)                   // the fuse: the rune circle pulses, a spark on its edge
                Fx_Spawn((z->t / 12) & 1 ? FX_GLYPH : FX_SK_FLAME, (z->t / 12) & 1 ? cx : z->x0 + (s32)Rng_Range((u32)(z->x1 - z->x0 + 1)),
                         z->y - 8, false);
            continue;
        }
        z->burn = 32;
        Fx_Spawn(FX_VENT, cx, z->y - 32, false);   // the fire pillar (the catalog's Explosion)
        Fx_Spawn(FX_BOOM, cx, z->y - 10, false);
        Feel_Shake(2, 12);
        if (px >= z->x0 && px <= z->x1 && abs_s32(feet - z->y) < 40) {
            gLastHitBy = MOB_NONE;
            Player_TakeHit(Player_MaxHp() * z->pct / 100, (z->x0 + z->x1) / 2);
        }
    }
    bool fight = Fighting();
    TickShades(px, feet - gPlayer.body.h / 2);
    TickPools();
    TickStorm(px, feet, fight);
    TickVines(px, feet, fight);
    int v = Heat_Rank(HEAT_VOLCANIC);
    if (v && fight && gPlayer.body.grounded && ++sVent >= (v > 1 ? 360 : 540)) {
        sVent = 0;
        Arm(px, 32, feet, 90, 15);
    }
    if (Heat_Rank(HEAT_QUAKING) && fight) {
        ++sQuake;
        if (sQuake == 780) {                        // a second's warning
            AreaTitle_Warn("Quaking", "Jump!");
            Feel_Shake(1, 60);
        } else if (sQuake >= 840) {
            sQuake = 0;
            Feel_Shake(5, 24);
            AreaFx_Play(AREAFX_QUAKE, px - 128, px + 128, feet, false, 1, false);   // Earthshaker's quake (skipped under a boss telegraph)
            Fx_Spawn(FX_DUST, px - 24, feet - 6, true);
            Fx_Spawn(FX_DUST, px + 24, feet - 6, false);
            if (gPlayer.body.grounded) {
                gLastHitBy = MOB_NONE;
                Player_TakeHit(Player_MaxHp() / 10, px);
            }
        }
    }
}

void Heat_Clear(void)
{
    memset(sBlast, 0, sizeof sBlast);
    memset(sBolster, 0, sizeof sBolster);
    memset(sRaged, 0, sizeof sRaged);
    sVent = sQuake = 0;
    memset(sShade, 0, sizeof sShade);
    memset(sPool, 0, sizeof sPool);
    sStorm.on = false;
    sVine.on = sVine.held = false;
    sStormT = sVineT = 0;
}

void Heat_Capture(u8 rank[HEAT_SAVE], u8 best[HEAT_SAVE_DUNS])
{
    memcpy(rank, sPick, HEAT_SAVE);
    memcpy(best, sBest, HEAT_SAVE_DUNS);
}

void Heat_Apply(const u8 rank[HEAT_SAVE], const u8 best[HEAT_SAVE_DUNS])
{
    memset(sPick, 0, sizeof sPick);
    for (int k = 0; k < HEAT_COUNT; k++)
        Heat_SetPick(k, rank[k]);
    memcpy(sBest, best, HEAT_SAVE_DUNS);
    Heat_Clear();
}
