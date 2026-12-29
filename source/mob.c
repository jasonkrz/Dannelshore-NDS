#include "tower.h"
#include "boon.h"
#include "spellfx.h"
#include "hardcore.h"
#include "demo.h"
#include "testmode.h"
#include "sfx.h"
#include "mob.h"
#include "gearpower.h"
#include "heat.h"
#include "expfeed.h"
#include "croft.h"
#include "event.h"
#include "worlddrop.h"
#include "achieve.h"
#include "rep.h"
#include "errand.h"
#include "calendar.h"
#include "dungeon.h"
#include "log.h"
#include "music.h"
#include "asset.h"
#include <time.h>
#include "life.h"
#include "quest.h"
#include "recall.h"
#include "weaponskill.h"
#include "scene.h"
#include "drops.h"
#include "gfx.h"
#include "level.h"
#include "player.h"
#include "combat.h"
#include "dmgnum.h"
#include "autohunt.h"
#include "fx.h"
#include "ui_common.h"
#include "save.h"
#include "text.h"
#include <stdio.h>
#include <string.h>
#include "gen/assets.h"
#include "gen/tables.h"
#include "feel.h"
#include "mobbar.h"
#include "skill.h"
#include "hfx.h"

static u8 sThorn;                       // struck the hero: index + 1, Thorned Hide answers at the next update
static u32 sMobFrame;
static void Thorns(Mob *m);
static void Wildfire(const Mob *dead, s32 per);
static void ClearSubclassStatus(Mob *m);    // bleed / burn / chill / shock / spores off
#include "death.h"
#include "areatitle.h"
#include "bossfight.h"
#include "npc.h"
#include "worldboss.h"
#include "festival.h"
#include "plague.h"
#include "ailment.h"
#include "dps.h"
#include "companion.h"
#include "evolve.h"
#include "folk.h"
#include "follower.h"
#include "mount.h"
#include "pet.h"

Mob gMobs[MAX_MOBS];
u8 gMobCount;

// Gameplay stats: gMobStats, generated from content/mobs.json.

#define HIT_STUN      24
#define AGGRO_TICKS   (60 * 6)
#define RESPAWN_TICKS (60 * 5)
#define KNOCK_VX      FX(1.8)
#define MOB_POISE     75          // ticks after a stagger: hits only flinch a plain walker

static bool sSpawned;                               // gMobs is this map's (off while a map loads)
static void SetAnim(Mob *m, u8 anim)
{
    if (m->anim == anim)
        return;
    m->anim = anim;
    m->animStep = 0;
    m->animTick = 0;
}

// Returns true when a non-looping pass just finished.
static bool TickAnim(Mob *m)
{
    const MobGfx *g = Gfx_Mob(m->species);
    const AnimRange *r = &g->hdr.anims[m->anim];
    if (m->anim == ANIM_ATTACK && g->hdr.strike && m->state == MS_WINDUP && m->animStep + 1 == g->hdr.strike)
        return false;                                   // drawn back until the blow lands, however long that is
    if (++m->animTick < g->delay[r->first + m->animStep])
        return false;
    m->animTick = 0;
    if (++m->animStep < r->count)
        return false;
    m->animStep = m->anim == ANIM_ATTACK ? r->count - 1 : 0;   // an attack holds its last frame till it's done
    return true;
}

// ------------------------------------------------------------------ the huge ones (the Abomination)
#define SINK_TICKS  44                  // the melt (death frames 0..3), then it's gone
#define RISE_STEP   6                   // up again: the melt backwards, this long a frame
#define RISE_TICKS  (RISE_STEP * 4 + 44)   // ... and it towers there, arms up
#define TURN_STEP   9                   // turning round: it sags, runs over itself and re-forms
#define TURN_TICKS  (TURN_STEP * 6)
#define TURN_SLACK  30                  // px past its own side before it bothers

bool Mob_Heavy(const Mob *m)
{
    const MobGfx *g = Gfx_Mob(m->species);
    if (!g || g->hdr.w != 128)
        return false;
    for (int i = 0; i < BOSS_MECH_COUNT; i++)           // Moander's avatar; the council are 128x128 only to be sharp
        if (gBossMechs[i].species == m->species)
            return gBossMechs[i].theme == BTHEME_MOANDER;
    return true;
}

bool Mob_Gone(const Mob *m) { return m->under == UND_GONE; }

// the steps of their attack art where a boss has its weapon up, before the blow (picked by eye; two: that step and
// the next in turn; one: it trembles, Mob_Draw). Two only where the body stays put between them (measured on a sheet: the
// Champion and the Archdruid slid 18 px, Magnus's legs dropped 8; the Golem's second has its fist cut off, the Goblin's first its club).
// The others cast as they stand: their art leaps or strikes at once.
static const struct { u16 species; u8 step, two; } kCastPose[] = {
    { MOB_KING_AUGUST_BOSS, 1, 1 }, { MOB_KING_AUGUST_FACE2, 2, 0 }, { MOB_VALDEROTH_BOSS, 1, 1 }, { MOB_MAGNUS_BOSS, 2, 0 },
    { MOB_MAGNUS_LAST, 2, 0 }, { MOB_COUNCIL_CHAMPION, 1, 0 }, { MOB_COUNCIL_DRUID, 1, 0 }, { MOB_COUNCIL_WIZARD, 1, 1 },
    { MOB_COUNCIL_GOLEM, 1, 0 }, { MOB_ARCHDRUID_BOSS, 1, 0 }, { MOB_BLUE_KING_GOBLIN, 1, 0 }, { MOB_MANON, 1, 1 },
    { MOB_LICH, 0, 1 }, { MOB_ASTAROTH, 1, 1 }, { MOB_PIANUS, 1, 1 },
};

// the Abomination shows which blow is coming: it stares, its eyes burning up out of the sockets, or its limbs rear and
// go down into the ground (body 1 has no arms: its two thickest roots); for the rest it leans back over its arms. All of it is only
// drawn over what it does: it crawls on under it, but not while its limbs are in the ground. Its art's "jump" frames, 0-1 and
// 2-3 (it never leaps; tools/abomination_sludge_2026_12_23.py).
enum { TELL_NONE, TELL_LEAN, TELL_STARE, TELL_DIG };
#define TELL_UP  22                     // the eyes kindle, the limbs rear
#define TELL_OUT 12                     // the same frame on the way out of it
static u8 sTell, sTellT;

static bool TellDug(void) { return sTell == TELL_DIG && sTellT >= TELL_UP; }

// before it moves, each frame it stands or crawls
static void TellTick(Mob *m, int i)
{
    if (!m->boss || !Mob_Heavy(m))
        return;
    if (m->stun || m->state > MS_WALK) {                // it strikes, or it is staggered
        sTell = TELL_NONE;
        return;
    }
    u8 want = TELL_NONE;
    switch (BossFight_CastMech(i)) {
    case MECH_NONE: break;
    case MECH_GAZE: case MECH_DOOM: want = TELL_STARE; break;
    case MECH_LINE: case MECH_ERUPT: want = TELL_DIG; break;
    default: want = TELL_LEAN; break;
    }
    if (want >= TELL_STARE && Gfx_Mob(m->species)->hdr.anims[ANIM_JUMP].count < 4)
        want = TELL_LEAN;
    if (want && want != sTell) {
        sTell = want;
        sTellT = 0;
    }
    if (!sTell)
        return;
    bool dug = TellDug();
    if (want) {
        if (sTellT <= TELL_UP)
            sTellT++;
    } else {
        if (sTellT > TELL_OUT)
            sTellT = TELL_OUT;
        if (sTell == TELL_LEAN || !sTellT || !--sTellT)
            sTell = TELL_NONE;
    }
    if (TellDug() != dug) {                             // in, and out again: the soil jumps
        s32 x = FX_INT(m->body.x) + m->dir * 42, y = Body_DrawFeet(&m->body) - 6;
        Fx_Spawn(FX_DUST, x - 12, y, false);
        Fx_Spawn(FX_DUST, x + 12, y, true);
        Feel_Shake(2, 10);
    }
    if (dug || TellDug() || (sTell == TELL_DIG && !want))
        m->body.vx = 0;
}

// the frame it shows instead of its own
static bool TellPose(const Mob *m, u8 *anim, u8 *step)
{
    if (!sTell || !m->boss || m->under || m->stun || m->state > MS_WALK || !Mob_Heavy(m))
        return false;
    *anim = sTell == TELL_LEAN ? ANIM_ATTACK : ANIM_JUMP;
    *step = sTell == TELL_LEAN ? 0 : (u8)((sTell - TELL_STARE) * 2 + (sTellT >= TELL_UP));
    return Gfx_Mob(m->species)->hdr.anims[*anim].count > *step;
}

// a beast that means every blow: it stands still and shows which one is coming, turns no
// more once it has begun, strikes where it aimed, and stands open after it. {the step it holds; 1: the next one in turn, 2: the next one once, a
// third of a second in (the seal has grown, the foot is up); the step of the blow}
enum { BP_CHARGE, BP_STAMP, BP_CIRCLE, BP_LINE, BP_CLEAVE, BP_SLAM, BP_COUNT };
typedef struct { u8 hold, two, blow; } BeastPose;
static const struct { u16 species; BeastPose pose[BP_COUNT]; } kBeast[] = {
    { MOB_HUNT_GRIFFIN, { { 0, 1, 1 }, { 5, 2, 7 }, { 5, 2, 7 }, { 8, 1, 10 }, { 2, 1, 4 }, { 2, 0, 4 } } },
};
#define BEAST_OPEN  58                  // frames it stands open after a cast
#define BEAST_BLOW  22                  // ... of them in the blow's own pose
#define BEAST_WALL  100                 // it ran its charge into a wall: stunned
static struct { s8 mob; u8 pose, t; } sBlow = { -1, 0, 0 };
static u8 sBeastHeld[MAX_MOBS];         // frames it has shown the blow that comes

static const BeastPose *Beast(const Mob *m)
{
    for (u32 k = 0; m->boss && k < sizeof kBeast / sizeof *kBeast; k++)
        if (kBeast[k].species == m->species)
            return kBeast[k].pose;
    return NULL;
}

static u8 BeastCast(u8 mech)
{
    return mech == MECH_CIRCLE ? BP_CIRCLE : mech == MECH_LINE ? BP_LINE : mech == MECH_CLEAVE ? BP_CLEAVE : BP_SLAM;
}

// the lean of a crushing blow, 1/8 degrees back from the hero (< 0: forward), for a boss without a casting pose
static s16 sLean;
static s8 sLeanMob = -1;
static bool HasCastPose(const Mob *m)
{
    for (u32 k = 0; k < sizeof kCastPose / sizeof kCastPose[0]; k++)
        if (kCastPose[k].species == m->species)
            return true;
    return false;
}
static void LeanTick(int i, u16 left, bool spent)       // left: frames till it strikes
{
    if (left) {
        if (sLeanMob != i)
            sLean = 0;
        sLeanMob = (s8)i;
        if (left > 8)
            sLean += (43 - sLean) / 8;                  // back, about 5 degrees, and there it stays
        else
            sLean -= 11;                                // ... and over
    } else if (sLeanMob == i) {
        if (sLean)
            sLean -= sLean / (spent ? 12 : 4) ? sLean / (spent ? 12 : 4) : sLean < 0 ? -1 : 1;
        else
            sLeanMob = -1;
    }
}

static bool CastTrembles(const Mob *m)
{
    u8 a, s;
    if (TellPose(m, &a, &s))
        return sTell == TELL_LEAN || sTellT >= TELL_UP;
    if (!m->boss || m->anim != ANIM_ATTACK || m->state > MS_WALK || !BossFight_CastBy((int)(m - gMobs)))
        return false;
    for (u32 k = 0; k < sizeof kCastPose / sizeof kCastPose[0]; k++)
        if (kCastPose[k].species == m->species)
            return !kCastPose[k].two;
    return false;
}

static void Pose(Mob *m, u8 anim, u8 step)
{
    const MobGfx *g = Gfx_Mob(m->species);
    if (!g || !g->hdr.anims[anim].count)
        return;
    m->anim = anim;
    m->animStep = step < g->hdr.anims[anim].count ? step : g->hdr.anims[anim].count - 1;
    m->animTick = 0;
}

static void Under(Mob *m, u8 how)
{
    if (m->boss && Mob_Heavy(m))
        sTell = TELL_NONE;
    m->under = how;
    m->underT = 0;
    m->body.vx = 0;
    m->squash = 0;
    if (how != UND_NONE && m->state < MS_DIE) {
        m->state = MS_IDLE;
        m->timer = 30;
    }
}

void Mobs_Sink(int i)
{
    if (i >= 0 && (u32)i < gMobCount && gMobs[i].state < MS_DIE)
        Under(&gMobs[i], UND_SINK);
}

void Mobs_KeepUnder(int i)
{
    if (i >= 0 && (u32)i < gMobCount && gMobs[i].under == UND_GONE)
        gMobs[i].underT = 0;
}

static bool RoomAt(const Mob *m, s32 x, s32 y)          // floor under both its sides, no wall in them
{
    s32 w = m->body.halfW;
    if (x - w < 8 || x + w > (s32)gLevel.pixelW - 8)
        return false;
    for (s32 d = -w; d <= w; d += w / 2)
        if (!Body_FloorAt(x + d, y) || Level_CollAt(x + d, y - 8) == COLL_SOLID || Level_CollAt(x + d, y - 40) == COLL_SOLID)
            return false;
    return true;
}

static s32 RoomNear(const Mob *m, s32 x, s32 y)
{
    for (s32 d = 0; d < 240; d += 4) {
        if (RoomAt(m, x + d, y))
            return x + d;
        if (RoomAt(m, x - d, y))
            return x - d;
    }
    return x;
}

s32 Mobs_RoomNear(int i, s32 x)
{
    return i >= 0 && (u32)i < gMobCount ? RoomNear(&gMobs[i], x, FX_INT(gMobs[i].body.y)) : x;
}

void Mobs_RiseAt(int i, s32 x)
{
    if (i < 0 || (u32)i >= gMobCount || gMobs[i].state >= MS_DIE)
        return;
    Mob *m = &gMobs[i];
    m->body.x = FX_FROM(RoomNear(m, x, FX_INT(m->body.y)));
    m->dir = FX_INT(gPlayer.body.x) > FX_INT(m->body.x) ? 1 : -1;
    Under(m, UND_RISE);
}

// one frame of any of it; false = it's an ordinary monster this frame
static bool UnderTick(Mob *m)
{
    if (m->under == UND_NONE)
        return false;
    s32 x = FX_INT(m->body.x), feet = Body_DrawFeet(&m->body);
    u8 t = m->underT++;
    switch (m->under) {
    case UND_SINK:
        Pose(m, ANIM_DIE, (u8)(t * 4 / SINK_TICKS));
        if ((t % 10) == 0)
            Fx_Spawn(FX_DUST, x + (s32)Rng_Range(m->body.halfW * 2) - m->body.halfW, feet - 6, t & 1);
        if (t >= SINK_TICKS)
            Under(m, UND_GONE);
        break;
    case UND_GONE:
        if (t > 30)
            Mobs_RiseAt((int)(m - gMobs), x);
        break;
    case UND_RISE:
        if (t < RISE_STEP * 4)
            Pose(m, ANIM_DIE, (u8)(3 - t / RISE_STEP));
        else
            Pose(m, ANIM_ATTACK, 0);
        if (t >= RISE_TICKS) {
            Under(m, UND_NONE);
            m->state = MS_WALK;
            m->atkCd = m->atkCd < 70 ? 70 : m->atkCd;
            SetAnim(m, ANIM_STAND);
        }
        break;
    default: {                                          // UND_TURN
        int k = t / TURN_STEP;
        Pose(m, ANIM_DIE, (u8)(k < 3 ? k : 5 - k));
        if (t == TURN_STEP * 3)
            m->dir = (s8)-m->dir;
        if (t >= TURN_TICKS) {
            Under(m, UND_NONE);
            SetAnim(m, ANIM_STAND);
        }
        break;
    }
    }
    return true;
}

// face the side dx is on. A huge one only when it has gone well past its flank, and then it takes a while: false = it's
// turning now
static bool Face(Mob *m, s32 dx)
{
    s8 want = dx > 0 ? 1 : -1;
    if (!Mob_Heavy(m)) {
        m->dir = want;
        return true;
    }
    if (want == m->dir || abs_s32(dx) <= m->body.halfW + TURN_SLACK)
        return true;
    Under(m, UND_TURN);
    return false;
}

// its drag: the reach is slow, the haul and the spill carry it, then it settles (move frames 0..3; % of its speed)
static s32 DragPct(const Mob *m)
{
    static const u8 kDrag[4] = { 25, 90, 200, 85 };
    return m->anim == ANIM_MOVE && Mob_Heavy(m) ? kDrag[m->animStep & 3] : 100;
}

static bool HasAttackAnim(const Mob *m)            // a story boss's own MapleStory attack (ANIM_ATTACK)
{
    const MobGfx *g = Gfx_Mob(m->species);
    return g && g->hdr.anims[ANIM_ATTACK].count;
}

// (tools/mob_moves.py) the blow lands on its own frame of the attack
static u8 StrikeStep(const Mob *m)
{
    const MobGfx *g = Gfx_Mob(m->species);
    return g ? g->hdr.strike : 0;
}

// ------------------------------------------------------------------ shinies + luck (rates in mob.h)

bool Mob_RollShiny(void)
{
    u64 ppm = (u64)SHINY_BASE_PPM * (u32)(100 + clamp_s32(gPlayer.stats.v[STAT_SHINY_RATE], 0, 2000)) / 100;
    ppm *= (u32)Croft_ShinyMult();                      // the Croft grounds' Glimmer Lure
    return Rng_Range(1000000) < ppm;
}

bool Mob_RollLucky(void)
{
    u64 ppm = (u64)LUCK_BASE_PPM * (u32)(100 + clamp_s32(gPlayer.stats.v[STAT_LUCK_EVENT], 0, 2000)) / 100;
    return Rng_Range(1000000) < ppm;
}

// Zone mob level: MapleStory imports keep their own levels (beetle 103, tree rod
// 98), so a zone with "level" rebuilds the fighting numbers from one curve, fitted to the
// hand-tuned starter mobs (snail 1, stump 4, desert snail 10, plump flower 13, forest bug 21,
// wild boar 25). Speed, hitbox and drops stay the species' own; zone mobs are never bosses.
#ifdef DEBUG_BOSS_WEAK                                  // test builds: bosses at 1/24 of their HP (a quick phase test)
#define BOSS_HP(x) ((x) / 2)
#else
#define BOSS_HP(x) ((x) * 8)                    // (x12 -> x16, then x6 of the x3 field HP: x18 of the old;
                                                //  x8 with the subclasses: their setup / payoff pairs cut fights ~1.5x)
#endif

// Touch damage of a level-L zone monster: the old 3 + 0.7 L up to Lv 15, then up to 14 + 1.4 L by Lv 30
// (~7 % of a Lv L hero's MaxHP in that level's gear, after combat.c's gear check), the line in between; past Lv 60
// 98 + 2.4 a level (194 at Lv 100, was 154), so late zones push for blues and dungeon sets.
// rising from Lv 10 (was 15) to
// 14 + 1.6 L by Lv 20 (was 1.4 L by 30), and 110 + 2.9 a level past 60 (226 at Lv 100, was 194)
// (beta B15 / B34) field EXP +25 %: with a subclass the sim ran 1.1-1.4x the design hours a level
// (docs/PROGRESSION.md) and the beta's real play slower still (Lv 42: 1.5-1.9 h a level; Lv 108: 3.6-5.3 h)
// +20 % more (125 -> 150), and the
// level gap below (Mob_Reward)
// (EXP "closer to WoW and Diablo style": quests gave ~72 % of it) 150 -> 225 with quest turn-in
// EXP x0.8 (tools/econ_exp_2026_12_10.py): about 58 % turn-ins / 42 % kills, the same time to Lv 120
#define MOB_EXP_PCT 225
// a field / dungeon monster's meso, % of the old (bosses and world bosses keep
// theirs). Then consumables x2: set per band so a
// green-geared field hour about breaks even on its potions, cures and ammo.
// One value per band middle (Lv 5, 15 ... 115), straight lines between; tools/balance_sim.py meso_pct mirrors it.
// Lv 1-10 stays
// at 90 % flat (AB's value); Lv 11-15 climbs from it to the Lv 15 middle.
// (6.5M at Lv 65, "drop the meso ... considerably and raise the price of their drops instead"; it was 90, 100, 80,
// 90, 80, 90, 110, 95, 90, 70, 70, 80) under half from Lv 45; a monster's own drop sells for the rest (tools/meso_2026_12_28.py)
static const u8 kMesoPct[12] = { 90, 92, 62, 58, 44, 42, 50, 43, 41, 32, 32, 36 };
static u32 MesoPct(s32 L)
{
    if (L <= 10)
        return kMesoPct[0];
    if (L >= 115)
        return kMesoPct[11];
    s32 i = (L - 5) / 10, f = (L - 5) % 10;
    return (u32)((kMesoPct[i] * (10 - f) + kMesoPct[i + 1] * f) / 10);
}
// dungeon floor monsters (not their bosses): elites (tools/dungeon_pace_2026_11_16.py mirrors these)
#define DUNGEON_HP_PCT 200
#define DUNGEON_TOUCH_PCT 130
#define DUNGEON_ACC_PCT 120
// (delves paid ~18K EXP an hour against the field's 108K, "give them a little
// bit more exp to make it worth the while") an elite gives 1.5x a field monster's EXP (it has 2x the HP)
#define DUNGEON_EXP_PCT 150

// the sim had a Lv 5 Barbarian at 2 potions an hour, 0 at Lv 8. Lv 1-10 now 4 + 1.6 L
// (was 3 + 0.7 L: x1.8 at Lv 5, x2 at Lv 10), 20 -> 48 by Lv 20 (was 10 -> 44), the old line from Lv 30; past that
// unchanged (the gear check already bites there; the new lunges add their share everywhere).
static s32 TouchAt(s32 L)                          // (round 3: 14 + 1.5 L, 104 + 2.5 a level past 60)
{
    if (L <= 10) return 4 + L * 16 / 10;
    if (L > 60) return 104 + (L - 60) * 25 / 10;
    if (L >= 30) return 14 + L * 15 / 10;
    if (L >= 20) return 48 + (L - 20) * 11 / 10;
    return 20 + (48 - 20) * (L - 10) / 10;
}

// (bosses "too weak" -> longer fights, real danger from Lv 30, late bosses as deadly as
// before) a boss's HP and its blows (touch, Slam, attacks; bossfight.c MechDamage for its casts), % by the boss's level:
// one value per Lv 0, 10 ... 120, straight lines between. tools/balance_sim.py reads both tables from here;
// tools/boss_pass_2026_12_10.py is the report and the enrage timers that follow;
static const u16 kBossHpPct[13] = { 100, 130, 170, 220, 250, 265, 280, 280, 280, 285, 290, 300, 300 };
static const u8 kBossDmgPct[13] = { 100, 100, 100, 80, 80, 92, 70, 70, 68, 76, 72, 68, 66 };
static u32 BossCurve(const void *tab, bool wide, s32 L)
{
    if (L < 0)
        L = 0;
    if (L >= 120)
        L = 120;
    s32 i = L / 10, f = L % 10, a, b;
    a = wide ? ((const u16 *)tab)[i] : ((const u8 *)tab)[i];
    b = i < 12 ? (wide ? ((const u16 *)tab)[i + 1] : ((const u8 *)tab)[i + 1]) : a;
    return (u32)((a * (10 - f) + b * f) / 10);
}
u32 Mob_BossHpPct(s32 L) { return BossCurve(kBossHpPct, true, L); }
u32 Mob_BossDmgPct(s32 L) { return BossCurve(kBossDmgPct, false, L); }
// World and festival bosses keep their numbers: their x3 HP (worldboss.h WB_HP_MULT) already makes a fight of about two
// minutes, and their blows were already the hardest of any boss at their level
bool Mob_BossPassSkips(const Mob *m) { return m->boss && (m->world || m->festBoss); }
// (King Centipede and the Lycanthrope "are easy" -> "raise their damage") a boss's own blows %, on top
// of kBossDmgPct: gBossMechs .dmgPct (tools/boss_danger_2026_12_10.py), 100 for the rest
u32 Mob_BossOwnDmgPct(MobId species)
{
    for (int i = 0; i < BOSS_MECH_COUNT; i++)
        if (gBossMechs[i].species == species)
            return gBossMechs[i].dmgPct ? gBossMechs[i].dmgPct : 100;
    return 100;
}
s32 Mob_BossPassUndo(const Mob *m, s32 d)
{
    if (!Mob_BossPassSkips(m))
        return d;
    u32 pct = Mob_BossDmgPct(Mob_StatsAt(m->species, m->lv, m->boss)->level);
    return pct ? (s32)((s64)d * 100 / pct) : d;
}

static void ScaleTo(MobStats *o, const MobStats *b, s32 L, bool boss)
{
    *o = *b;
    if (!L) {                                       // no zone level: the species' own numbers
        L = b->level;
        if (boss) {
            o->maxHp = (s32)((s64)BOSS_HP(b->maxHp) * Mob_BossHpPct(L) / 100);
            o->touchDmg = (s16)(o->touchDmg * (s32)Mob_BossDmgPct(L) / 100);
            o->exp = b->exp * BOSS_EXP_MULT;
            o->boss = true;
        }
        return;
    }
    o->level = (u8)L;
    o->maxHp = (20 + L * L * 85 / 100) * MOB_HP_MULT;
    o->exp = (u32)(2 + L * 17 / 10) * MOB_EXP_PCT / 100;
    // under Lv 15 a zone monster pays more: +5 % a level below 15 (+70 % at Lv 1, +50 % at 5, +25 % at 10)
    if (L < 15)
        o->exp = o->exp * (u32)(100 + 5 * (15 - L)) / 100;
    o->acc = (s16)(10 + 2 * L);
    o->eva = (s16)(L / 8);
    o->wdef = o->mdef = (s16)(L / 3);
    o->touchDmg = (s16)TouchAt(L);
    o->mesoMin = (u16)(L * MOB_HP_MULT);          // (meso follows HP: the potions a longer fight costs are paid for)
    o->mesoMax = (u16)(2 * L * MOB_HP_MULT);
    if (!boss) {
        o->mesoMin = (u16)(o->mesoMin * MesoPct(L) / 100);
        o->mesoMax = (u16)(o->mesoMax * MesoPct(L) / 100);
    }
    o->boss = false;
    // (dungeons "should be on par with exp rates for the zone (maybe 1.2x at max) but give that good
    // gear as the incentive" ... "Dungeons should be harder then") a dungeon floor's monsters are elites: a floor packs
    // 2-3x a field's monsters a screen (beta B67: 3-5x the EXP an hour), so each takes twice the killing and hits
    // harder; EXP a kill stays a field monster's (LevelInfo.expPct, 0 = 100, for tuning), meso follows HP as in fields
    // (the potions a longer fight costs are paid for). tools/dungeon_pace_2026_11_16.py: the pace report.
    const LevelInfo *here = gLevel.info;
    if (!boss && here && here->dungeon != 0xFF) {
        o->maxHp = o->maxHp * DUNGEON_HP_PCT / 100;
        o->touchDmg = (s16)(o->touchDmg * DUNGEON_TOUCH_PCT / 100);
        o->acc = (s16)(o->acc * DUNGEON_ACC_PCT / 100);
        o->mesoMin = (u16)(o->mesoMin * DUNGEON_HP_PCT / 100);
        o->mesoMax = (u16)(o->mesoMax * DUNGEON_HP_PCT / 100);
        o->exp = o->exp * DUNGEON_EXP_PCT / 100;
        if (here->expPct)
            o->exp = o->exp * here->expPct / 100 ? o->exp * here->expPct / 100 : 1;
    }
    if (here && here->dungeon != 0xFF && Dungeon_Hard()) {   // a Hard run (dungeon.h): tougher, same monsters
        o->maxHp = o->maxHp * DUNGEON_HARD_HP_PCT / 100;
        o->touchDmg = (s16)(o->touchDmg * DUNGEON_HARD_DMG_PCT / 100);
        o->mesoMin = (u16)(o->mesoMin * DUNGEON_HARD_HP_PCT / 100);
        o->mesoMax = (u16)(o->mesoMax * DUNGEON_HARD_HP_PCT / 100);
        o->maxHp = (s32)((s64)o->maxHp * Heat_MobHpPct(boss) / 100);   // heat.h: Fortified / Tyrannical
    }
    if (!boss && Tower_Held()) {                    // the chase up the Unsteady Tower: ~30 s a floor (tower.h)
        o->maxHp = o->maxHp * TOWER_HP_PCT / 100;
        o->touchDmg = (s16)(o->touchDmg * TOWER_TOUCH_PCT / 100);
    }
    if (boss) {                                     // boss arena: one big fight per minute
        o->maxHp = (s32)((s64)BOSS_HP(o->maxHp) * Mob_BossHpPct(L) / 100);
        o->exp *= BOSS_EXP_MULT;
        o->touchDmg = (s16)(o->touchDmg * 2);       // x2 (was x1.5): a boss touch ~14 % of MaxHP, its slam ~40 %
        o->touchDmg = (s16)(o->touchDmg * (s32)Mob_BossDmgPct(L) / 100);   // the boss pass
        o->wdef = o->mdef = (s16)(o->wdef * 3 / 2);
        o->acc = (s16)(o->acc + L);
        o->mesoMin *= BOSS_MESO_MULT;
        o->mesoMax *= BOSS_MESO_MULT;
        o->boss = true;
    }
}

u8 Mob_ZoneLevel(void)
{
    const LevelInfo *li = gLevel.info;
    if (Croft_IsGrounds())                          // the Croft's grounds: your level (croft.c)
        return Croft_GroundsLevel();
    if (!li || !li->mobLvMin)
        return 0;
    u32 lv = li->mobLvMin + Rng_Range(li->mobLvMax - li->mobLvMin + 1) + Dungeon_LevelBonus();   // endless: deeper = higher
    if (Dungeon_Hard())                             // a Hard dungeon run: +5, or the hero's level
        lv = Dungeon_HardLevel(lv);
    return (u8)(lv > 200 ? 200 : lv);
}

const MobStats *Mob_StatsAt(MobId species, u8 lv, bool boss)
{
    // (perf) 40: a 6-level band of 4 species (Greyrock Isle) is 24 pairs plus bosses, and round-robin over
    // more pairs than slots missed nearly every call (a ScaleTo each, several a monster a frame)
    enum { CACHE = 40 };                            // (species, level) pairs alive on one map
    static const LevelInfo *sFor;
    static u32 sKey[CACHE];
    static u8 sNext;
    static MobStats sStats[CACHE];
    if ((!lv && !boss) || species >= MOB_SPECIES_COUNT)
        return &gMobStats[species];
    static bool sHeld;                              //  or the tower floor's way up has opened
    if (gLevel.info != sFor || sHeld != Tower_Held()) {   // new map: forget the old zone's numbers
        sFor = gLevel.info;
        sHeld = Tower_Held();
        memset(sKey, 0xFF, sizeof sKey);
        sNext = 0;
    }
    u32 key = (u32)species << 9 | (u32)boss << 8 | lv;
    for (int i = 0; i < CACHE; i++)
        if (sKey[i] == key)
            return &sStats[i];
    int i = sNext;
    sNext = (u8)((sNext + 1) % CACHE);
    sKey[i] = key;
    ScaleTo(&sStats[i], &gMobStats[species], lv, boss);
    if (boss) {                                     // the gentle bosses' own blows % (Mob_BossOwnDmgPct)
        u32 own = Mob_BossOwnDmgPct(species);
        if (own != 100)
            sStats[i].touchDmg = (s16)(sStats[i].touchDmg * (s32)own / 100);
        for (int k = 0; k < BOSS_MECH_COUNT; k++)       //  and a last boss's own HP
            if (gBossMechs[k].species == species && gBossMechs[k].hpX10)
                sStats[i].maxHp = (s32)((s64)sStats[i].maxHp * gBossMechs[k].hpX10 / 10);
    }
    return &sStats[i];
}

void Mob_Reward(MobId species, u8 lv, bool boss, bool shiny, bool lucky, u32 *exp, u32 *meso)
{
    const MobStats *ms = Mob_StatsAt(species, lv, boss);
    u32 me = ms->mesoMin + Rng_Range(ms->mesoMax - ms->mesoMin + 1);
    me = me * (u32)(100 + gPlayer.stats.v[STAT_MESO_RATE] + Ach_SlayMesoPct(species)) / 100;   // (+ slayer feats)
    u32 ex = (u32)((u64)ms->exp * (u32)(100 + clamp_s32(gPlayer.stats.v[STAT_EXP_RATE] + Croft_ExpPct(), -90, 10000)) / 100);
    // (No: EXP grew with the
    // level, HP with its square, and a monster above you hits +10 % a level harder) the level gap: +8 % a level the
    // monster is above you (up to +60 %, 8 levels).
    // (the rule picked from tools/progression_sim.py --players) from 3 levels below you, -15 % a level: nothing
    // from 9 below. At the level cap EXP is Mastery and keeps the old, milder rule (-7 % a level from 6 below, down to -60 %)
    s32 gap = (s32)ms->level - (s32)gPlayer.level;
    s32 gapPct = gap > 0 ? (gap * 8 < 60 ? gap * 8 : 60) : 0;
    if (gPlayer.level >= PLAYER_LEVEL_CAP)
        gapPct = gap < -5 ? ((gap + 5) * 7 > -60 ? (gap + 5) * 7 : -60) : gapPct;
    else if (gap < -2)
        gapPct = (gap + 2) * 15 > -100 ? (gap + 2) * 15 : -100;
    ex = (u32)((u64)ex * (u32)(100 + gapPct) / 100);
    if (!ex && gapPct > -100)
        ex = 1;
    if (shiny) {
        me *= SHINY_REWARD_MULT;
        ex *= SHINY_REWARD_MULT;
    }
    if (lucky)
        me *= LUCKY_MESO_MULT;
    *exp = ex;
    *meso = me;
}

u16 Mob_DropPct(bool shiny, bool lucky)
{
    return (u16)((shiny ? SHINY_DROP_PCT : 100) * (lucky ? LUCKY_DROP_PCT : 100) / 100 *
                 (100 + Croft_DropPct()) / 100);        // the Croft grounds' Bounty Board
}

// ------------------------------------------------------------------ arrival points
// Where a player appears on this map (every portal: you arrive on the one leading back; and the map's
// start point: new heroes, respawns) is kept clear (a Lv 1 hero walked out of
// Gullhaven into Frostwater Beach onto three Lv 7-10 mobs and died in ~10 s). Spawn points there move out
// to the edge, and calm mobs don't wander or patrol in (angry ones still give chase).
#define ARRIVE_SAFE_R  48           // px either side
#define ARRIVE_SAFE_DY 40           // px above / below (the same floor, roughly)

// NPCs: every NPC on a
// hunting map keeps the same clear zone around it. Nothing (re)spawns there, calm monsters don't wander in, and a
// calm one doesn't take notice of a hero standing there (talking).
#define NPC_SAFE_R     56

// The arrival point / NPC (x) whose zone holds (x, y), or -1.
static s32 ArrivalZoneAt(s32 x, s32 y)
{
    const LevelInfo *l = gLevel.info;
    if (!l || !gLevel.hdr)
        return -1;
    for (int i = -1; i < (int)l->portalCount; i++) {
        s32 ax = i < 0 ? gLevel.hdr->playerX : gPortals[l->portalFirst + i].x;
        s32 ay = i < 0 ? gLevel.hdr->playerY : gPortals[l->portalFirst + i].y;
        if (abs_s32(x - ax) < ARRIVE_SAFE_R && abs_s32(y - ay) < ARRIVE_SAFE_DY)
            return ax;
    }
    for (int i = 0; i < (int)l->npcCount; i++) {
        const NpcPlace *p = &gNpcPlaces[l->npcFirst + i];
        if (abs_s32(x - p->x) < NPC_SAFE_R && abs_s32(y - p->y) < ARRIVE_SAFE_DY)
            return p->x;
    }
    return -1;
}

// A spawn point inside an arrival zone steps out to its edge (the side it was on) if there's floor there.
static void KeepSpawnClear(s16 *sx, s16 sy)
{
    for (int tries = 0; tries < 3; tries++) {          // (zones can touch: step again)
        s32 ax = ArrivalZoneAt(*sx, sy);
        if (ax < 0)
            return;
        s32 side = *sx >= ax ? 1 : -1, moved = -1;
        for (int k = 0; k < 2 && moved < 0; k++, side = -side) {
            s32 cx = ax + side * (NPC_SAFE_R + 2);      // past an arrival or an NPC zone
            if (cx >= 16 && cx < gLevel.pixelW - 16 && Body_FloorAt(cx, sy) && ArrivalZoneAt(cx, sy) < 0)
                moved = cx;
        }
        if (moved < 0)
            return;                                     // nowhere to go: leave it be
        *sx = (s16)moved;
    }
}

// A calm mob about to step from x towards dir: true if that walks it further into an arrival zone.
// (walking out of one, e.g. after a knockback, is fine)
static bool IntoArrivalZone(s32 x, s32 y, s32 ahead, s8 dir)
{
    s32 next = x + dir * ahead, ax = ArrivalZoneAt(next, y);
    return ax >= 0 && abs_s32(next - ax) <= abs_s32(x - ax);
}

#define FLY_TOP_PAD  4      // fliers: px kept clear of the top of the map
static bool FlyBoxSolid(const Mob *m, s32 x, s32 feet);
static void Squash(Mob *m, SquashKind kind, u8 ticks);

static bool ShinyUp(MobId species)                  // a shiny of it already out on this map
{
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].shiny && gMobs[i].species == species && gMobs[i].state < MS_DIE)
            return true;
    return false;
}

// Random spawns:
// every (re)spawn of a regular monster picks a random spot it can stand on, the floor or
// any platform: a random column, then one of the surfaces in it (so the floor and each platform come up alike). The
// spot needs headroom for the monster, floor under both its edges, and is clear of arrival points and of the player.
// The layout's spawn markers now only say how many monsters a map has (and stay the fallback).
static bool RandomSpot(const MobStats *st, s16 *sx, s16 *sy)
{
    s32 w = gLevel.pixelW, px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    s32 head = (st->h + TILE_SIZE - 1) / TILE_SIZE;
    if (w < 64)
        return false;
    for (int tries = 0; tries < 24; tries++) {
        s32 x = 16 + Rng_Range((u32)(w - 32));
        s16 ys[12];
        int n = 0;
        for (s32 r = 1; r < gLevel.h && n < 12; r++) {
            s32 feet = r * TILE_SIZE;
            if (!Body_FloorAt(x, feet) || Level_IsFloor(Level_CollAt(x, feet - 1)) || Level_CollAt(x, feet - 1) == COLL_ROPE)
                continue;                               // a floor tile with air (not more floor / a rope) above it
            if (gLevel.info->kind == ZKIND_JUMP && Level_CollAt(x, feet) != COLL_SOLID)
                continue;                               // a jump map: its solid ground only, the climb stays clear
            bool room = feet - head * TILE_SIZE >= 0;
            for (s32 k = 1; k <= head && room; k++)
                room = Level_CollAt(x, feet - k * TILE_SIZE) != COLL_SOLID;
            if (!room || !Body_FloorAt(x - st->halfW, feet) || !Body_FloorAt(x + st->halfW, feet) ||
                ArrivalZoneAt(x, feet) >= 0 || (abs_s32(x - px) < 72 && abs_s32(feet - py) < 48))
                continue;
            ys[n++] = (s16)feet;
        }
        if (n) {
            *sx = (s16)x;
            *sy = ys[Rng_Range((u32)n)];
            return true;
        }
    }
    return false;
}

// a kills-boss's count (test runs may shorten it: testmode.h)
static unsigned KillsNeeded(const BossDef *d) { return gTest.bossKills ? gTest.bossKills : d->arg; }

static u8 sForceLv;                                 // a boss with its own level (BossDef.level) about to appear

static void ThreatReset(int i);

const u8 kRotSharePct[5] = { 0, 20, 35, 50, 65 };  // by the zone's depth of rot (plague.c Plague_ZoneLevel)

// An ordinary field spawn in a zone the plague has reached: its share of them come up Spellrotted (only with a rot
// palette to give it: gfx.c keeps one pooled palette free for the rest)
static bool RotRoll(const Mob *m)
{
    if (m->lured || m->boss || m->add || m->world || m->festBoss || m->festHome || !gLevel.info || gLevel.info->town)
        return false;
    int d = Plague_ZoneLevel((int)(gLevel.info - gLevels));
    if (d <= 0 || (int)Rng_Range(100) >= kRotSharePct[d > 4 ? 4 : d])
        return false;
    return Gfx_RotPal(m->species) != 0xFF;
}

// the Rot Spore (tools/plague_mobs_2026_12_09.py), looked up once by name: ITEM_NONE in a pack without it
static u16 RotSpore(void)
{
    static u16 id = 0xFFFE;
    if (id == 0xFFFE) {
        id = ITEM_NONE;
        for (int i = 0; i < ITEM_COUNT; i++)
            if (gItems[i].name && !strcmp(gItems[i].name, "Rot Spore")) {
                id = (u16)i;
                break;
            }
    }
    return id;
}

static void Respawn(Mob *m)
{
    ThreatReset((int)(m - gMobs));                      // a new monster: nobody's threat
    if (m->festHome) {                                  // a festival monster stood in: the spawn's own
        m->species = (MobId)(m->festHome - 1);
        m->festHome = 0;
    }
    if (!m->boss && !m->lured && !m->add && !m->world && !m->festBoss && !Tower_Held())   // no festival guests in the chase
        Festival_Respawn(m);                            // ... or one stands in now (festival.c)
    m->lv = sForceLv ? sForceLv : Mob_ZoneLevel();  // a fresh level each respawn
    const MobStats *st = Mob_StatsAt(m->species, m->lv, m->boss);
    if (!m->boss && !m->lured && !m->add && gLevel.info && !gLevel.info->town) {
        s16 x, y;
        if (RandomSpot(st, &x, &y)) {
            m->spawnX = x;
            m->spawnY = y;
        }
    }
    m->body = (Body){ .x = FX_FROM(m->spawnX), .y = FX_FROM(m->spawnY),
                      .halfW = st->halfW, .h = st->h, .dropRowY = -1 };
    if (st->flier) {                                // fliers appear at cruise height over the spawn tile
        s32 y = m->spawnY - st->fly.cruise;
        while (y < m->spawnY && (y - st->h < FLY_TOP_PAD || FlyBoxSolid(m, m->spawnX, y)))
            y += TILE_SIZE;                          // (lower under a ceiling)
        m->body.y = FX_FROM(y > m->spawnY ? m->spawnY : y);
    }
    m->hp = st->maxHp;
    m->shiny = !m->lured && !(m->world || m->festBoss) && !gLevel.info->town && Mob_RollShiny() && Gfx_ShinyPal(m->species) != 0xFF;
    if (!m->shiny && !m->lured && !m->boss && !m->world && Quest_ShinyWanted(m->species) && !ShinyUp(m->species) &&
        Gfx_ShinyPal(m->species) != 0xFF)
        m->shiny = true;                            // a quest wants one netted here: there is always one about
    m->rot = !m->shiny && RotRoll(m);              // a plagued zone: a share come up Spellrotted
    if (m->rot)
        m->hp = m->hp * ROT_HP_PCT / 100;
    if (m->shiny) {
        m->hp *= SHINY_HP_MULT;
        char b[48];
        snprintf(b, sizeof b, "A shiny %s appeared!", gMobNames[m->species]);
        Ui_Toast(b, TC_GOLD);
    }
    m->state = MS_IDLE;
    m->timer = 30 + Rng_Range(90);
    m->aggro = 0;
    m->stun = m->blind = m->poison = m->expose = 0;
    ClearSubclassStatus(m);
    m->atkCd = 60 + Rng_Range(120);                 // no attack the moment it appears
    m->phase = 0;
    m->enraged = false;
    m->airborne = false;
    m->squash = 0;
    m->poise = 0;
    m->steady = 0;
    m->stagger = 0;
    m->under = m->underT = 0;
    m->combo = 0;
    m->dir = Rng_Range(2) ? 1 : -1;
    m->anim = 0xFF;
    SetAnim(m, ANIM_STAND);
}

// The Beginner's Golden Hour: an alive, ordinary monster turns shiny (its recolour, x4 HP kept in
// proportion, the shiny rewards). False if it can't (a boss, already shiny, no palette left).
bool Mobs_MakeShiny(int i)
{
    Mob *m = &gMobs[i];
    if (m->state >= MS_DIE || m->boss || m->shiny || Gfx_ShinyPal(m->species) == 0xFF)
        return false;
    m->shiny = true;
    m->rot = false;                                     // (the shiny look wins; its HP keeps the rot's share)
    m->hp *= SHINY_HP_MULT;
    return true;
}

// v * pct / 100 without running past an s32 (hits of millions)
static s32 PctOf(s32 v, s32 pct)
{
    s64 r = (s64)v * pct / 100;
    return r > 999999999 ? 999999999 : (s32)r;
}

s32 Mob_MaxHp(const Mob *m)
{
    if (m->totem)                                                     // blows, not HP
        return TOTEM_HITS(m->lv);
    s32 max = Mob_StatsAt(m->species, m->lv, m->boss)->maxHp;
    if ((m->world || m->festBoss)) {                                 // a world boss: x3 a boss's HP at its level
        u32 pct = Mob_BossHpPct(Mob_StatsAt(m->species, m->lv, m->boss)->level);
        max = (s32)((s64)max * WB_HP_MULT * 100 / (pct ? pct : 100));   // the boss pass leaves it out
    }
    if (m->boss)
        max = PctOf(max, Boon_BossHpPct(m->species));                 // the last two: as strong as who comes
    if (m->rot)
        max = max * ROT_HP_PCT / 100;
    return m->shiny ? max * SHINY_HP_MULT : max;
}

// a dungeon floor with no boss keeps its dead: nothing comes back, and the way down (portal.c) opens once every
// monster on it is down. The boss floor keeps its respawns (the boss comes after its kills).
// (waves) FLOOR_WAVES waves a floor: once a wave is down, the floor's spawn points fill
// again WAVE_TICKS later; the door counts what's alive plus the waves still to come.
#define FLOOR_WAVES 2
#define WAVE_TICKS  (60 * 2)
static s16 sFloorLeft = -1;                         // monsters left as last counted (-1: not a clear-out floor)
static u8 sWave;                                    // waves out so far (the first comes with the map)
static u16 sWaveTimer;                              // ticks to the next wave (0: none coming)

static bool Regular(const Mob *m) { return !m->lured && !m->boss && !m->add; }

bool Mobs_ClearFloor(void)
{
    const LevelInfo *li = gLevel.info;
    if (Tower_Held())                               // the chase up the Unsteady Tower: one wave, no more
        return true;
    if (!li || li->kind != ZKIND_DUNGEON || li->dungeon == 0xFF || li->dungeonFloor == 0)
        return false;
    for (int i = 0; i < BOSS_MAX; i++)
        if (li->bosses[i].species != MOB_NONE)
            return false;
    return true;
}

int Mobs_FloorLeft(void)
{
    if (!Mobs_ClearFloor())
        return 0;
    int alive = 0, regular = 0;
    for (u32 i = 0; i < gMobCount; i++)
        if (Regular(&gMobs[i])) {
            regular++;
            alive += gMobs[i].state < MS_DIE;
        }
    return alive + regular * (FLOOR_WAVES - sWave + (sWaveTimer ? 1 : 0));
}

static void FloorClearTick(void)
{
    if (sFloorLeft >= 0 && !Mobs_ClearFloor())      // the tower's way up is open: its monsters come back
        sFloorLeft = -1;
    if (sFloorLeft < 0)
        return;
    bool alive = false, dying = false;
    for (u32 i = 0; i < gMobCount; i++)
        if (Regular(&gMobs[i])) {
            alive |= gMobs[i].state < MS_DIE;
            dying |= gMobs[i].state == MS_DIE;
        }
    if (!alive && !sWaveTimer && sWave < FLOOR_WAVES) {
        sWave++;
        sWaveTimer = WAVE_TICKS;
    }
    if (sWaveTimer && !dying && --sWaveTimer == 0)  // (the last of a wave's deaths play out first)
        for (u32 i = 0; i < gMobCount; i++)
            if (Regular(&gMobs[i]) && gMobs[i].state == MS_DEAD)
                Respawn(&gMobs[i]);
    int n = Mobs_FloorLeft();
    if (n == 0 && sFloorLeft > 0) {
        Ui_Toast("Floor cleared", TC_GOLD);
        Dungeon_FloorCleared();                     // it stays empty for the rest of the run
    }
    sFloorLeft = (s16)n;
}

// Extra monsters: a field map holds a quarter more than its spawn points, and Mob Spawn Rate adds that
// share again (+100% doubles them); each is a copy of one of the map's own spawns, a little along the same floor.
// The last three slots stay free (lured monsters, world and festival bosses).
#define EXTRA_BASE_PCT 25
static void SpawnExtras(void)
{
    const LevelInfo *li = gLevel.info;
    u32 n = gMobCount;
    if (!li || li->town || li->kind != ZKIND_FIELD || !n)
        return;
    s32 pct = EXTRA_BASE_PCT + clamp_s32(gPlayer.stats.v[STAT_SPAWN_RATE], 0, 200);
    u32 want = (u32)((n * pct + 50) / 100), room = MAX_MOBS - 3 > n ? MAX_MOBS - 3 - n : 0;
    if (want > room)
        want = room;
    for (u32 k = 0; k < want; k++) {
        const Mob *src = &gMobs[(k * 7 + 3) % n];          // spread over the map's spawns
        s16 x = src->spawnX, y = src->spawnY;
        for (int t = 0; t < 4; t++) {                        // a step along its floor, either way
            s32 dx = (t & 1 ? -1 : 1) * (40 + 16 * (t >> 1));
            s32 nx = clamp_s32(src->spawnX + dx, 24, gLevel.pixelW - 24);
            if (Body_FloorAt(nx, src->spawnY)) {
                x = (s16)nx;
                break;
            }
        }
        Mob *m = &gMobs[gMobCount++];
        m->species = src->species;
        m->spawnX = x;
        m->spawnY = y;
        KeepSpawnClear(&m->spawnX, m->spawnY);
        m->lured = 0;
        m->boss = false;
        m->add = false;
        Respawn(m);
    }
}

static bool StoryAlone(void);

void Mobs_Spawn(void)
{
    gMobCount = 0;
    for (int i = 0; i < MAX_MOBS; i++) {
        ThreatReset(i);
        gMobs[i].guard = false;                         // hostile.c sets its own after this
        gMobs[i].totem = false;                         // bossfight.c plants its own
        gMobs[i].dummy = false;                         // dps.c plants its own
        gMobs[i].staged = false;
    }
    sFloorLeft = Mobs_ClearFloor() ? 0x7FFF : -1;   // counted on the first update
    sWave = Tower_Held() ? FLOOR_WAVES : 1;
    sWaveTimer = 0;
    // a floor cleared earlier this run (the hero fell and walked back): its monsters stay down, the way on is open
    bool emptied = sFloorLeft > 0 && Dungeon_FloorWasCleared();
    if (emptied) {
        sFloorLeft = 0;
        sWave = FLOOR_WAVES;
        Log("dungeon run: floor %u cleared earlier, left empty", gLevel.info->dungeonFloor);
    }
    for (int i = 0; i < MAX_MOBS; i++) {
        gMobs[i].world = 0;                     // no world boss left over from the last map's slots
        gMobs[i].festBoss = false;              // nor a festival's
        gMobs[i].festHome = 0;
    }
    for (u32 i = 0; !emptied && i < gLevel.hdr->spawnCount && gMobCount < MAX_MOBS; i++) {
        Mob *m = &gMobs[gMobCount++];
        m->species = gLevel.spawns[i].species;
        m->spawnX = gLevel.spawns[i].x;
        m->spawnY = gLevel.spawns[i].y;
        KeepSpawnClear(&m->spawnX, m->spawnY);  // not on top of where players arrive
        m->lured = 0;
        m->boss = false;
        m->add = false;
        Bestiary_MarkSeen(m->species);          // met: you've been where it lives
        Respawn(m);
        if (StoryAlone()) {                     // Moander's Tree, the wardens beaten: none on coming back
            m->state = MS_DEAD;
            m->timer = 1;
        }
    }
    SpawnExtras();
    Tower_Spawned();
    sSpawned = true;
}

// (tower.c) the map's own monsters of a kind, kept back till each is let out at a spot, looking left as its picture there does
void Mobs_Hold(MobId sp)
{
    for (u32 i = 0; i < gMobCount; i++)
        if (gMobs[i].species == sp && Regular(&gMobs[i])) {
            gMobs[i].state = MS_DEAD;
            gMobs[i].timer = 1;
        }
}

bool Mobs_Release(MobId sp, s32 x, s32 y)
{
    for (u32 i = 0; i < gMobCount; i++) {
        Mob *m = &gMobs[i];
        if (m->species != sp || !Regular(m) || m->state != MS_DEAD)
            continue;
        Respawn(m);
        m->shiny = m->rot = false;
        m->hp = Mob_MaxHp(m);
        m->spawnX = (s16)x;
        m->spawnY = (s16)y;
        m->body.x = FX_FROM(x);
        m->body.y = FX_FROM(y);
        m->dir = -1;
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ room for a spawn
// after a sprung snare said "no room": "just despawn the furthest away mob in the map to make room. I need checks
// like this throughout the game". A map's list never shrank: every snared creature took one of its few spare slots for
// good, and a full one refused the next. Anything that comes out now (a snared creature, a boss, its adds and totems, a
// world or festival boss) takes, in order: a spare slot, one a snared creature / an add has finished with, a fallen
// ordinary monster's, the furthest ordinary monster's (a shiny one last).

static bool Ordinary(const Mob *m)
{
    return Regular(m) && !m->staged && !m->world && !m->festBoss && !m->guard && !m->totem && !m->dummy;
}

static s32 FarOff(const Mob *m)
{
    return abs_s32(FX_INT(m->body.x) - FX_INT(gPlayer.body.x)) + abs_s32(FX_INT(m->body.y) - FX_INT(gPlayer.body.y));
}

static void ClearSlot(Mob *m)
{
    m->lured = 0;
    m->boss = m->add = m->festBoss = m->guard = m->totem = m->staged = m->dummy = m->shiny = m->rot = false;
    m->world = 0;
    m->festHome = 0;
}

static int TakeSlot(void)                           // -1: nothing here can go (bosses, guards)
{
    int slot = -1;
    if (gMobCount < MAX_MOBS)
        slot = gMobCount++;
    for (int i = 0; i < gMobCount && slot < 0; i++)
        if (gMobs[i].state == MS_DEAD && (gMobs[i].lured || gMobs[i].add))
            slot = i;
    for (int i = 0; i < gMobCount && slot < 0; i++)
        if (gMobs[i].state == MS_DEAD && Ordinary(&gMobs[i]))
            slot = i;
    if (slot < 0) {
        s32 best = -1;
        for (int i = 0; i < gMobCount; i++) {
            if (!Ordinary(&gMobs[i]))
                continue;
            s32 d = gMobs[i].shiny ? 0 : 1 + FarOff(&gMobs[i]);
            if (d > best)
                best = d, slot = i;
        }
        if (slot >= 0) {
            Log("mobs: full, %s %ld px off makes room", gMobNames[gMobs[slot].species], (long)FarOff(&gMobs[slot]));
            Mobs_Dismiss(slot);
        }
    }
    if (slot >= 0)
        ClearSlot(&gMobs[slot]);
    return slot;
}

static MobId HomeOf(const Mob *m) { return m->festHome ? (MobId)(m->festHome - 1) : m->species; }

static bool ArtWorn(MobId s)                    // a species the hero, a companion or a summons wears
{
    for (int c = 0; c < CLASS_COUNT; c++)
        if (gClasses[c].form == s)
            return true;
    if (Skill_IsFormSpecies(s) || Skill_FormSpecies() == s || Evolve_Form() == s || Festival_Costume() == s || Skill_SummonUses(s) ||
        Pet_Species() == s || Follower_Species() == s)
        return true;
    if (Mount_Active() >= 0 && gMounts[Mount_Active()].species == s)
        return true;
    return Companion_Active() >= 0 && gCompanions[Companion_Active()].mob == s;
}

// a species something other than an ordinary monster here wears, or that this map's boss comes as
static bool ArtSpecial(MobId s)
{
    if (ArtWorn(s))
        return true;
    for (int i = 0; i < BOSS_MAX; i++) {
        MobId b = gLevel.info->bosses[i].species;
        for (int k = 0; k < 8 && b != MOB_NONE; k++) {
            if (b == s)
                return true;
            const BossFightDef *bf = Mob_BossFight(b);
            b = bf ? bf->becomes : MOB_NONE;
        }
    }
    return false;
}

// (memory) a story boss has fallen: its art and cries go now, not at the next map (the Abomination's body holds
// 94 KB, and the scene after it wants its own song and a voice). Come again (a past battle), Boss_Update loads them again.
static void BossArtGone(MobId s)
{
    if (!Gfx_Mob(s) || ArtWorn(s))
        return;
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].species == s && gMobs[i].state != MS_DEAD)
            return;
    Gfx_DropMob(s);
    if (gTest.on)
        Log("test: %s's art goes, heap free %lu KB", gMobNames[s], (unsigned long)Log_HeapFreeKb());
}

static bool ArtPinned(MobId s)
{
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].species == s && !Ordinary(&gMobs[i]) && gMobs[i].state != MS_DEAD)
            return true;
    return ArtSpecial(s);
}

// A snare's creature (or a boss's helper) gives its art up: the fallen ones first, then (alive) the one furthest off.
static bool LuredLeaves(MobId want, bool alive)
{
    MobId out = MOB_NONE;
    s32 far = -1;
    for (int i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        MobId s = m->species;
        if (!(m->lured || (m->add && !alive)) || s == want || !Gfx_Mob(s) || ArtSpecial(s))
            continue;
        bool only = true;                           // nothing else here wears it
        for (int j = 0; j < gMobCount && only; j++)
            if (gMobs[j].species == s || HomeOf(&gMobs[j]) == s)
                only = !Ordinary(&gMobs[j]) && (gMobs[j].state == MS_DEAD || (alive && gMobs[j].lured));
        if (only && FarOff(m) > far)
            far = FarOff(m), out = s;
    }
    if (out == MOB_NONE)
        return false;
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].species == out && gMobs[i].state != MS_DEAD)
            Mobs_Dismiss(i);
    Gfx_DropMob(out);
    Log("mobs: %s (lured) leaves for %s", gMobNames[out], gMobNames[want]);
    return true;
}

// The species whose nearest monster is furthest off gives its art up; its monsters come back as another of this map's.
// False = there is no second species to take its place.
static bool TradeSpecies(MobId want)
{
    MobId out = MOB_NONE, in = MOB_NONE;
    s32 far = -1;
    int q = Quest_Tracked();
    for (int i = 0; i < gMobCount; i++) {
        MobId s = gMobs[i].species;
        if (!Ordinary(&gMobs[i]) || s == want || s == out || !Gfx_Mob(s) || ArtPinned(s))
            continue;
        s32 near = 0x3FFFFFFF;
        for (int j = 0; j < gMobCount; j++)
            if (gMobs[j].species == s && gMobs[j].state != MS_DEAD) {
                s32 d = FarOff(&gMobs[j]);
                near = d < near ? d : near;
            }
        if (q >= 0 && Quest_GoalMob(q, s))
            near = 0;                               // (what the tracked quest hunts: last)
        if (near > far)
            far = near, out = s;
    }
    if (out == MOB_NONE)
        return false;
    for (int i = 0; i < gMobCount && in == MOB_NONE; i++)
        if (Ordinary(&gMobs[i]) && HomeOf(&gMobs[i]) != out && Gfx_Mob(HomeOf(&gMobs[i])))
            in = HomeOf(&gMobs[i]);
    if (in == MOB_NONE)
        return false;
    u32 back = 0;
    for (int i = 0; i < gMobCount; i++) {
        Mob *m = &gMobs[i];
        if (!Ordinary(m) || (m->species != out && HomeOf(m) != out))
            continue;
        if (m->state != MS_DEAD) {
            Mobs_Dismiss(i);
            back |= 1u << i;
        }
        m->species = in;
        m->festHome = 0;
        m->shiny = m->rot = false;
    }
    Gfx_DropMob(out);
    bool ok = Gfx_AddMob(want);
    Log("mobs: %s leaves for %s (%s)", gMobNames[out], gMobNames[want], ok ? "loaded" : "still short");
    for (int i = 0; i < gMobCount; i++)
        if (back & (1u << i))
            Respawn(&gMobs[i]);
    return true;
}

bool Mobs_LoadArt(MobId want)
{
    if (Gfx_AddMob(want))
        return true;
    if (want >= MOB_SPECIES_COUNT || !gLevel.info || !sSpawned)
        return false;
    bool freed = false;
    for (int i = 0; i < gMobCount; i++) {           // first the recolours nobody is wearing now
        MobId s = gMobs[i].species;
        bool shiny = false, rot = false;
        for (int j = 0; j < gMobCount; j++)
            if (gMobs[j].species == s && gMobs[j].state != MS_DEAD)
                shiny |= gMobs[j].shiny, rot |= gMobs[j].rot;
        Gfx_DropVariants(s, !shiny, !rot);
        freed = true;
    }
    if (freed && Gfx_AddMob(want))
        return true;
    while (LuredLeaves(want, false))
        if (Gfx_AddMob(want))
            return true;
    for (int tries = 0; tries < 4 && TradeSpecies(want); tries++)
        if (Gfx_Mob(want))
            return true;
    if ((Folk_GiveRoom() && Gfx_AddMob(want)) || (Companion_GiveRoom() && Gfx_AddMob(want)))
        return true;
    while (LuredLeaves(want, true))
        if (Gfx_AddMob(want))
            return true;
    return false;
}

void Mobs_Stage(MobId sp, s32 dx)
{
    for (int i = 0; i < gMobCount; i++)
        if (gMobs[i].staged) {
            gMobs[i].staged = false;
            gMobs[i].add = true;                        // (its slot is free to take, and nothing respawns in it)
            gMobs[i].state = MS_DEAD;
            gMobs[i].timer = 0;
        }
    int slot = sp < MOB_SPECIES_COUNT && Mobs_LoadArt(sp) ? TakeSlot() : -1;
    if (slot < 0)
        return;
    Mob *m = &gMobs[slot];
    s32 x = FX_INT(gPlayer.body.x) + dx, half = gMobStats[sp].halfW;
    x = x < half ? half : x > (s32)gLevel.pixelW - half ? (s32)gLevel.pixelW - half : x;
    m->species = sp;
    m->spawnX = (s16)x;
    m->spawnY = (s16)FX_INT(gPlayer.body.y);
    m->add = true;                                      // (no random spot, no variant)
    Respawn(m);
    m->shiny = m->rot = false;
    m->body.x = FX_FROM(x);
    m->dir = dx > 0 ? -1 : 1;                           // facing the hero
    m->staged = true;
    if (Mob_Heavy(m))                                   // up out of the ground
        Under(m, UND_RISE);
    m->state = MS_DIE;
}

bool Mobs_SpawnLured(MobId species, u8 trap)
{
    if (gLevel.info->town || !Mobs_LoadArt(species))
        return false;
    int slot = TakeSlot();
    if (slot < 0)
        return false;
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    s32 x = clamp_s32(px + gPlayer.facing * 56, 24, gLevel.pixelW - 24);
    if (!Body_FloorAt(x, py))
        x = px;                                  // no floor out front: appear beside the player
    Mob *m = &gMobs[slot];
    m->species = species;
    m->spawnX = (s16)x;
    m->spawnY = (s16)py;
    m->lured = trap + 1;
    m->boss = false;
    m->add = false;
    m->world = 0;
    m->festBoss = false;
    m->festHome = 0;
    Bestiary_MarkSeen(species);
    Respawn(m);
    return true;
}

// (hostile.c) a town's guard at (x, feet y), at level lv: spawned on a town map (Mobs_SpawnLured and the
// giants won't), out for you on sight, never back once cut down. -1 = no slot or no art.
int Mobs_SpawnGuard(MobId species, u8 lv, s16 x, s16 y)
{
    if (!gLevel.info || gMobCount >= MAX_MOBS - 3 || !Gfx_AddMob(species))
        return -1;
    int slot = (int)gMobCount++;
    Mob *m = &gMobs[slot];
    m->species = species;
    m->spawnX = x;
    m->spawnY = y;
    KeepSpawnClear(&m->spawnX, m->spawnY);
    m->lured = 0;
    m->boss = false;
    m->add = false;
    m->world = 0;
    m->festBoss = false;
    m->festHome = 0;
    sForceLv = lv;
    Respawn(m);
    sForceLv = 0;
    m->shiny = false;
    m->guard = true;
    Bestiary_MarkSeen(species);
    return slot;
}

// ------------------------------------------------------------------ world bosses (worldboss.c)
// A giant of one of the zone's own monsters (its art is already loaded), fought as a boss at its own level with x3 HP.
// It rises on any floor it fits on, away from the hero, and roams (Think). Body and sprite are 1.75x (Mobs_Draw).
static u8 WbSize(u8 v) { u32 n = (u32)v * WB_DRAW_SCALE >> 8; return (u8)(n > 255 ? 255 : n); }

static int SpawnGiant(MobId species, u8 lv, u8 wb, bool fest);
int Mobs_SpawnWorldBoss(MobId species, u8 lv, u8 wb) { return SpawnGiant(species, lv, wb, false); }
int Mobs_SpawnFestBoss(MobId species, u8 lv) { return SpawnGiant(species, lv, 0, true); }

static int SpawnGiant(MobId species, u8 lv, u8 wb, bool fest)
{
    if (!gLevel.info || gLevel.info->town || !Mobs_LoadArt(species))
        return -1;
    int slot = TakeSlot();
    if (slot < 0)
        return -1;
    Mob *m = &gMobs[slot];
    m->species = species;
    m->lured = 0;
    m->boss = true;
    m->add = false;
    m->world = fest ? 0 : (u8)(wb + 1);
    m->festBoss = fest;
    m->festHome = 0;
    MobStats big = *Mob_StatsAt(species, lv, true);
    big.halfW = WbSize(big.halfW);
    big.h = WbSize(big.h);
    s16 x, y;
    if (!RandomSpot(&big, &x, &y)) {                    // nowhere it fits: on the hero's floor, a screen off
        s32 px = FX_INT(gPlayer.body.x);
        x = (s16)clamp_s32(px + (px < gLevel.pixelW / 2 ? 1 : -1) * 160, 32, gLevel.pixelW - 32);
        y = (s16)FX_INT(gPlayer.body.y);
        for (s32 yy = (y & ~7) - 8; yy < gLevel.pixelH; yy += 8)
            if (yy > 8 && Body_FloorAt(x, yy) && Level_CollAt(x, yy - 8) != COLL_SOLID) {
                y = (s16)yy;
                break;
            }
    }
    m->spawnX = x;
    m->spawnY = y;
    sForceLv = lv;
    Respawn(m);
    sForceLv = 0;
    m->body.halfW = WbSize(m->body.halfW);
    m->body.h = WbSize(m->body.h);
    m->hp = Mob_MaxHp(m);
    m->timer = 0;                                       // straight off on its walk
    Bestiary_MarkSeen(species);
    Bestiary_MarkKnown(species);
    Fx_Spawn(FX_DUST, x - 16, y - 6, true);
    Fx_Spawn(FX_DUST, x + 16, y - 6, false);
    return slot;
}

// (bossfight.c MECH_TOTEM) a boss's totem at (x, feet y): an add (it goes when the boss falls) that
// stands where it rose. A fallen totem's slot is used again; -1 = no slot or no art.
int Mobs_SpawnTotem(const Mob *boss, s16 x, s16 y)
{
    int slot = -1;
    for (u32 j = 0; j < gMobCount && slot < 0; j++)
        if (gMobs[j].totem && gMobs[j].state == MS_DEAD)
            slot = (int)j;
    if (!Mobs_LoadArt(MOB_BOSS_TOTEM))
        return -1;
    if (slot < 0)
        slot = TakeSlot();
    if (slot < 0)
        return -1;
    Mob *t = &gMobs[slot];
    t->species = MOB_BOSS_TOTEM;
    t->spawnX = x;
    t->spawnY = y;
    t->lured = 0;
    t->boss = false;
    t->add = true;
    t->world = 0;
    t->festBoss = false;
    t->festHome = 0;
    t->guard = false;
    t->totem = true;
    sForceLv = Mob_StatsAt(boss->species, boss->lv, true)->level;
    Respawn(t);
    sForceLv = 0;
    t->shiny = false;
    t->rot = false;
    t->hp = Mob_MaxHp(t);
    t->dir = x < FX_INT(boss->body.x) ? 1 : -1;        // facing its boss
    t->atkCd = 0xFFFF;
    Fx_Spawn(FX_DUST, x - 8, y - 4, true);
    Fx_Spawn(FX_DUST, x + 8, y - 4, false);
    return slot;
}

void Mobs_Dismiss(int i)
{
    if (i < 0 || (u32)i >= gMobCount)
        return;
    Mob *m = &gMobs[i];
    if (m->state < MS_DIE)
        Fx_Spawn(FX_DUST, FX_INT(m->body.x), FX_INT(m->body.y) - 6, false);
    m->state = MS_DEAD;
    m->aggro = 0;
}

const char *Mob_Name(const Mob *m)
{
    if (m->rot) {                                       // callers draw or copy it at once
        static char b[4][40];
        static u8 k;
        k = (u8)((k + 1) & 3);
        snprintf(b[k], sizeof b[k], "Spellrotted %s", gMobNames[m->species]);
        return b[k];
    }
    if (m->festBoss && Festival_BossName())
        return Festival_BossName();                     // the festival's boss of the day
    return m->world && m->world <= WORLD_BOSS_COUNT ? gWorldBosses[m->world - 1].name : gMobNames[m->species];
}

// ------------------------------------------------------------------ boss arenas
// A boss arena (maps.json kind boss) is a small regular map with up to BOSS_MAX bosses ("bosses").
// Each appears on the floor when its own condition is met and doesn't respawn by itself: its
// condition starts over when it dies. Counting is per visit (leaving the map resets it). A boss
// keeps its mob slot between appearances.
static struct { u32 ticks; u16 kills, mines; s8 slot; bool up, summoned; u8 signs; } sBoss[BOSS_MAX];

// (memory) a boss whose next body is bigger needs one block that holds both (gfx.c Gfx_BigNext). Right after King
// August the free memory was in pieces, the biggest 1 KB short, and the Abomination never grew its arms. The pictures
// nobody wears step out while it loads, and come back behind it.
static bool BossLoad(MobId boss)
{
    MobId out[8];
    int n = 0;
    u32 need = Gfx_Mob(boss) ? 0 : Gfx_BigNext(boss);
    if (need && !Asset_Fits(need) && !(Sfx_MakeRoom(need) && Asset_Fits(need)) && !(Music_EvictHold() && Asset_Fits(need))) {
        for (int i = 0; i < gMobCount && n < 8; i++) {
            MobId s = gMobs[i].species;
            if (!Ordinary(&gMobs[i]) || !Gfx_Mob(s) || ArtPinned(s))
                continue;
            Gfx_DropMob(s);
            out[n++] = s;
        }
        for (int c = 0; c < CLASS_COUNT && n < 8; c++) {    // another class's shape, kept in case
            MobId s = gClasses[c].form;
            if (s == MOB_NONE || c == gPlayer.classId || !Gfx_Mob(s) || Skill_FormSpecies() == s || Evolve_Form() == s)
                continue;
            Gfx_DropMob(s);
            out[n++] = s;
        }
        for (int k = 0; k < BOSS_MAX; k++)              // the map's other bosses, not up: each loads its own when it comes
            if (gLevel.info->bosses[k].species != MOB_NONE && gLevel.info->bosses[k].species != boss && !sBoss[k].up)
                BossArtGone(gLevel.info->bosses[k].species);
    }
    bool ok = Mobs_LoadArt(boss);
    for (int i = 0; i < n; i++)
        Mobs_LoadArt(out[i]);
    if (gTest.on && need)
        Log("test: boss block %lu KB, %d other pictures moved, largest now %lu KB", (unsigned long)need / 1024, n,
            (unsigned long)Log_HeapLargestKb());
    return ok;
}

// (the last boss mustn't fight in silence) a story boss that stands alone: the field's monsters go down and
// their pictures and cries leave RAM (35 KB in the Ossuary Garden), with those of the map's bosses that aren't up. The boss's
// song has that room. Each comes back with its monster (MS_DEAD in Mobs_Update; Boss_Update).
static void AloneRoom(const Mob *boss)
{
    for (int k = 0; k < gMobCount; k++)
        if (&gMobs[k] != boss && !gMobs[k].boss && gMobs[k].state < MS_DIE)
            Mobs_Dismiss(k);
    for (int k = 0; k < gMobCount; k++)
        if (Ordinary(&gMobs[k])) {
            if (Skill_RaisesDead())                     // (a Necromancer's ghosts wear these: only the cries go)
                Sfx_MobUnload(gMobs[k].species);
            else
                BossArtGone(gMobs[k].species);
        }
    for (int c = 0; c < CLASS_COUNT; c++) {             // another class's shape (kept for the character select, which loads its own)
        MobId s = gClasses[c].form;
        if (s != MOB_NONE && c != gPlayer.classId && Gfx_Mob(s) && Skill_FormSpecies() != s && Evolve_Form() != s && !Skill_SummonUses(s))
            Gfx_DropMob(s);
    }
    for (int k = 0; k < BOSS_MAX; k++)
        if (gLevel.info->bosses[k].species != MOB_NONE && !sBoss[k].up && gLevel.info->bosses[k].species != boss->species)
            BossArtGone(gLevel.info->bosses[k].species);
    Asset_TrickleHold(true);
    Sfx_SongLeavesRoom();
    Music_RoomAgain();
    Gfx_LogMobs();
}

static s8 sDrop = -1;                   // the one still falling: its landing is felt
static u16 sMineZone = 0xFFFF, sMineCount;   // Boss_OnMine: ore mined in that zone this session // signs: warnings shown

// (beta B61) A map's bosses load with its terrain, before the rest of the map change spends the sprite
// slots and the 13 pool palettes (gathering nodes, NPCs, the pet, mount, townsfolk, then the hero's forms and
// summons). A boss used to ask only when it was due; with the pool spent, a Mob-class hero at the Proving Hall killed
// 60+ Onieyes and the Suspicious Oni never came (Gfx_AddMob failed and the boss stayed "due" for ever).
void Boss_Preload(void)
{
    sSpawned = false;                                   // (a map is loading: gMobs is still the last one's)
    const LevelInfo *li = gLevel.info;
    if (!li)
        return;
    bool alone = false;                                 // a story boss will stand alone: the others load when they come
    for (int i = 0; i < BOSS_MAX; i++)
        alone |= li->bosses[i].species != MOB_NONE && li->bosses[i].spawn == BOSS_QUEST && (li->bosses[i].arg & BOSSQ_ALONE) &&
                 (Quest_WantsBoss(li->bosses[i].quest, li->bosses[i].species) || Recall_Wants(li->bosses[i].quest, li->bosses[i].species));
    for (int i = 0; i < BOSS_MAX; i++)
        if (li->bosses[i].species != MOB_NONE && !(alone && li->bosses[i].spawn != BOSS_QUEST) &&         // (the council's five one at a time)
            (li->bosses[i].spawn != BOSS_QUEST || !(li->bosses[i].arg & BOSSQ_ALONE) || Quest_WantsBoss(li->bosses[i].quest, li->bosses[i].species) ||
             Quest_BossOpen(li->bosses[i].quest, li->bosses[i].species)))   // (held by a past battle: it comes after)
            Gfx_AddMob(li->bosses[i].species);
}

static bool BossDue(const BossDef *d, int i);
static bool BossMissing(const BossDef *d, char *why, int n);

// (beta B61 hunt) the debug page's boss line: the first boss's counters, as Boss_Update sees them
void Boss_DebugText(char *out, int n)
{
    const LevelInfo *li = gLevel.info;
    if (!li || li->bosses[0].species == MOB_NONE) {
        snprintf(out, n, "none here");
        return;
    }
    const BossDef *d = &li->bosses[0];
    char why[40] = "";
    BossMissing(d, why, sizeof why);
    int k = d->spawn == BOSS_MINES                      // a mine-woken boss: the ore mined so far
        ? snprintf(out, n, "mine %u/%u (z%u) t%lu %s%s %.12s", gLevel.info->zone == sMineZone ? sMineCount : 0, d->arg,
                   sMineZone == 0xFFFF ? 0 : sMineZone, (unsigned long)sBoss[0].ticks, sBoss[0].up ? "UP" : "",
                   BossDue(d, 0) ? "due" : "", why)
        : snprintf(out, n, "k%u/%u t%lu %s%s sp%u %.12s", sBoss[0].kills, d->arg, (unsigned long)sBoss[0].ticks,
                   sBoss[0].up ? "UP" : "", BossDue(d, 0) ? "due" : "", d->spawn, why);
    if (li->bosses[1].species != MOB_NONE && sBoss[1].slot >= 0 && k > 0 && k < n) {
        const Mob *m = &gMobs[sBoss[1].slot];       // the second boss: where it is, its state
        snprintf(out + k, n - k, " | 2: %ld,%ld s%u t%lu", (long)FX_INT(m->body.x), (long)FX_INT(m->body.y),
                 m->state, (unsigned long)sBoss[1].ticks);
    }
}

void Boss_OnMapChange(void)
{
    Asset_TrickleHold(false);
    Recall_OnMapChange();
    const LevelInfo *li = gLevel.info;
    for (int i = 0; i < BOSS_MAX; i++) {
        sBoss[i] = (typeof(sBoss[0])){ 0, 0, 0, -1, false, false, 0 };
        // a dungeon boss already met this run (the hero fell and walked back): its kills are done, it
        // comes back at once at full HP (WoW: the trash stays dead, the boss waits)
        if (li && li->bosses[i].species != MOB_NONE && Dungeon_BossWasUp(i)) {
            sBoss[i].kills = (u16)KillsNeeded(&li->bosses[i]);
            sBoss[i].summoned = true;
            sBoss[i].signs = 0xFF;
            Log("dungeon run: boss %d met earlier, comes back now", i);
        }
    }
    WorldBoss_OnMapChange();                            // the world boss of this map, if one is up
    Festival_OnMapChange();                             // the festival's boss of the day, its Gauntlet
}

// the ore mined for a mine-woken boss counts
// across visits (this session): it was per visit, and mining stops while a monster chases you, so a hero who left
// the quarry to sell or heal started over at 0 of 6 every time. Starts over when the boss comes.

void Boss_OnMine(void)                                  // ore mined here (BOSS_MINES: the quarry's Mole King)
{
    const LevelInfo *li = gLevel.info;
    for (int i = 0; li && i < BOSS_MAX; i++)
        if (li->bosses[i].species != MOB_NONE && li->bosses[i].spawn == BOSS_MINES && !sBoss[i].up) {
            if (sMineZone != li->zone) {
                sMineZone = li->zone;
                sMineCount = 0;
            }
            if (sMineCount < 0xFFFF)
                sMineCount++;
            sBoss[i].mines = sMineCount;
            if (sBoss[i].mines + 1 == li->bosses[i].arg)
                Ui_Toast("Something shifts under the rock.", TC_RED);   // one more, and it comes
        }
}

static bool BossDue(const BossDef *d, int i)
{
#ifdef DEBUG_BOSS_NOW                                   // test builds: every arena boss appears at once
    return sBoss[i].ticks > 30;
#endif
    switch (d->spawn) {
    case BOSS_KILLS: return sBoss[i].kills >= KillsNeeded(d);
    case BOSS_MINES: return (gLevel.info->zone == sMineZone ? sMineCount : sBoss[i].mines) >= d->arg;
    case BOSS_NIGHT:
        return Cal_Night((u32)time(NULL)) && sBoss[i].ticks >= 60 * 30;   // 30 s in, so it isn't instant
    case BOSS_FULL_MOON:
    case BOSS_NEW_MOON: {                               // only on that night of the moon's cycle
        u32 now = (u32)time(NULL);
        return Cal_Night(now) && Cal_MoonPhase(now) == (d->spawn == BOSS_FULL_MOON ? MOON_FULL : MOON_NEW) &&
               sBoss[i].ticks >= 60 * 30;
    }
    case BOSS_USE:
    case BOSS_TRASH: return sBoss[i].summoned;
    case BOSS_QUEST:                                    // a story boss: while its quest wants it beaten
        return (Tower_Top() ? Tower_Talked() : sBoss[i].ticks >= 90) && Quest_WantsBoss(d->quest, d->species) &&
               (!(d->arg & BOSSQ_AFTER_KILLS) || Quest_KillsMet(d->quest) || Recall_Wants(d->quest, d->species));
    default:         return sBoss[i].ticks >= (u32)d->arg * 60 * 60;
    }
}

// Does a boss still need something before it can appear (requires)? why (may be NULL): a short hint.
static bool BossMissing(const BossDef *d, char *why, int n)
{
    char tmp[2];
    if (!why) { why = tmp; n = sizeof tmp; }
    if (d->reqQuest != QUEST_NONE && d->reqQuest < QUEST_COUNT && gQuest.state[d->reqQuest] != QS_DONE) {
        snprintf(why, n, "Finish the quest %s first", gQuests[d->reqQuest].name);
        return true;
    }
    if (d->reqFeat != 0xFF && !Ach_Done(d->reqFeat)) {
        snprintf(why, n, "Earn the Feat %s first", gAchs[d->reqFeat].name);
        return true;
    }
    if (d->reqKills && gPlayer.kills < d->reqKills) {
        snprintf(why, n, "Only veterans of %lu kills may call it", (unsigned long)d->reqKills);
        return true;
    }
    if (d->reqLife != 0xFF && d->reqLife < LIFE_COUNT && gLife.level[d->reqLife] < d->reqLifeLv) {
        snprintf(why, n, "Needs %s Lv %u", gLifeSkills[d->reqLife].name, d->reqLifeLv);
        return true;
    }
    return false;
}

bool Boss_Out(MobId s)
{
    for (u32 i = 0; i < gMobCount; i++)
        if (gMobs[i].boss && gMobs[i].species == s && gMobs[i].state < MS_DIE)
            return true;
    return false;
}

bool Boss_SummonItemHere(u16 item)
{
    const LevelInfo *li = gLevel.info;
    if (!li || li->kind != ZKIND_BOSS || item == ITEM_NONE)
        return false;
    for (int i = 0; i < BOSS_MAX; i++)
        if (li->bosses[i].species != MOB_NONE && li->bosses[i].spawn == BOSS_USE && li->bosses[i].item == item)
            return true;
    return false;
}

bool Boss_OnItem(u16 item, bool used)
{
    const LevelInfo *li = gLevel.info;
    if (!li || li->kind != ZKIND_BOSS || item == ITEM_NONE)
        return false;
    for (int i = 0; i < BOSS_MAX; i++) {
        const BossDef *d = &li->bosses[i];
        if (d->species == MOB_NONE || d->item != item || d->spawn != (used ? BOSS_USE : BOSS_TRASH))
            continue;
        char b[56];
        if (sBoss[i].up || sBoss[i].summoned) {
            if (sBoss[i].up)
                snprintf(b, sizeof b, "%s is already here", gMobNames[d->species]);
            else                                    // on its way: no name yet
                snprintf(b, sizeof b, "The ground is already trembling");
            Ui_Toast(b, TC_MUTED);
            return false;
        }
        if (!Mobs_LoadArt(d->species)) {            // no room for it now: the item is kept
            Ui_Toast("Nothing answers", TC_MUTED);
            return false;
        }
        if (BossMissing(d, b, sizeof b)) {
            Ui_Toast(b, TC_RED);                    // nothing happens: what it still needs
            return false;
        }
        sBoss[i].summoned = true;
        Ui_Toast("The ground trembles...", TC_RED);
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ story bosses (BOSS_QUEST)
// The Act 2 villains (Valderoth on the Unsteady Tower, Magnus in the Desecrated Colony) stand on their maps as story
// NPCs. While their quest wants them beaten (a boss goal), arriving brings the boss version up where the NPC stands
// (2 s in, after the area title) and the NPC steps aside (npc.c Shown). Beaten, the NPC is back for the talk and the
// choice; die or leave and it's there again next visit. mobs.json "boss_fight" gives the line it says and its second
// phase (BossPhase below).
static bool NpcSpot(const LevelInfo *li, int npc, s16 *x, s16 *y)
{
    for (u32 k = 0; k < li->npcCount; k++) {
        const NpcPlace *p = &gNpcPlaces[li->npcFirst + k];
        if (p->npc == npc) {
            *x = p->x;
            *y = p->y;
            return true;
        }
    }
    return false;
}

bool Boss_HidesNpc(int npc)              // (a story boss's NPC is one of the first 255: BossDef.npc)
{
    const LevelInfo *li = gLevel.info;
    if (li && Tower_Top() && (li->bosses[0].npc == npc || strstr(gNpcs[npc].file, "tower_sword")))   // he hasn't laid it down yet
        return true;
    for (int i = 0; li && npc != 0xFF && i < BOSS_MAX; i++)
        if (li->bosses[i].species != MOB_NONE && li->bosses[i].npc == npc && sBoss[i].up && sBoss[i].slot >= 0 &&
            gMobs[sBoss[i].slot].state != MS_DEAD)
            return true;
    for (int i = 0; li && npc != 0xFF && i < BOSS_MAX; i++) {   // the Archdruid: killed, he stays dead
        const BossDef *d = &li->bosses[i];
        if (d->species != MOB_NONE && d->npc == npc && d->spawn == BOSS_QUEST && (d->arg & BOSSQ_NPC_DIES) &&
            d->quest < QUEST_COUNT && gQuest.state[d->quest] != QS_NONE &&
            (!Quest_BossOpen(d->quest, d->species) || Recall_Wants(d->quest, d->species)))
            return true;
        if (d->species != MOB_NONE && d->npc == npc && d->spawn == BOSS_QUEST && (d->arg & BOSSQ_NPC_AFTER) &&
            d->quest < QUEST_COUNT && (Quest_WantsBoss(d->quest, d->species) || Quest_BossOpen(d->quest, d->species)))
            return true;
    }
    return false;
}

// (Moander's Tree) the map's own monsters stay down: a story boss that fights alone is up, or is next
static bool StoryAlone(void)
{
    const LevelInfo *li = gLevel.info;
    for (int i = 0; li && i < BOSS_MAX; i++) {
        const BossDef *d = &li->bosses[i];
        if (d->species != MOB_NONE && d->spawn == BOSS_QUEST && (d->arg & BOSSQ_ALONE) && d->quest < QUEST_COUNT &&
            (sBoss[i].up || (Quest_WantsBoss(d->quest, d->species) && !(d->arg & BOSSQ_AFTER_KILLS)) || Recall_Wants(d->quest, d->species) || Quest_KillsMet(d->quest) ||
             ((d->arg & BOSSQ_NPC_DIES) && gQuest.state[d->quest] == QS_DONE)))    // (... or it's been: nobody is left)
            return true;
    }
    return false;
}

const BossFightDef *Mob_BossFight(MobId species)
{
    for (int i = 0; i < BOSS_FIGHT_COUNT; i++)
        if (gBossFights[i].species == species)
            return &gBossFights[i];
    return NULL;
}

// Field bosses (engine lane): an ordinary hunting map may have one boss too (content.py: at most one,
// spawn timer / kills / night / a moon). Same rules as an arena's; it rises
// at the map's mob spawn point nearest the middle (a floor monsters already stand on, clear of the arrival zones)
// and the toast says which way it is.
static bool FieldBossSpawn(u8 spawn)
{
    return spawn == BOSS_TIMER || spawn == BOSS_KILLS || spawn == BOSS_NIGHT || spawn == BOSS_FULL_MOON ||
           spawn == BOSS_NEW_MOON;
}

static bool FieldBossSpot(int self, s16 *sx, s16 *sy)
{
    s32 mid = gLevel.pixelW / 2, best = -1;
    for (u32 k = 0; k < gMobCount; k++) {
        const Mob *o = &gMobs[k];
        if ((int)k == self || o->boss || o->lured || Mob_IsFlier(o) || ArrivalZoneAt(o->spawnX, o->spawnY) >= 0)
            continue;                                   // (its own slot may still hold another map's monster)
        if (best < 0 || abs_s32(o->spawnX - mid) < abs_s32(gMobs[best].spawnX - mid))
            best = (s32)k;
    }
    if (best < 0)
        return false;
    *sx = gMobs[best].spawnX;
    *sy = gMobs[best].spawnY;
    return true;
}

// ------------------------------------------------------------------ boss signs
// "have some kind of way to visually indicate when field bosses occur ... 'a monstorous presence stomps nearby' for timed
// spawns / as kills continue", "or like top screen notifications ('something large is approaching..!')".
// A boss that comes by itself (timer, kills, night, a moon) gives two signs on the way: halfway there a toast and a
// small stomp (the screen shakes), near the end a red banner across the top screen (the area title's) and a bigger
// stomp; when it comes, its name across the top screen. Heard of (a rumour, a quest: Bestiary_Known), arriving on its
// map says when it comes.
bool Boss_Find(MobId s, const LevelInfo **where, const BossDef **def)
{
    const LevelInfo *best = NULL;
    const BossDef *bd = NULL;
    for (u32 l = 0; s != MOB_NONE && l < LEVEL_COUNT; l++)
        for (int i = 0; i < BOSS_MAX; i++)
            if (gLevels[l].bosses[i].species == s && (!best || (best->dungeon != 0xFF && gLevels[l].dungeon == 0xFF))) {
                best = &gLevels[l];                     // a field or arena before a dungeon floor
                bd = &gLevels[l].bosses[i];
            }
    if (where) *where = best;
    if (def) *def = bd;
    return best != NULL;
}

void Boss_When(const BossDef *d, bool brief, char *out, int n)
{
    switch (d->spawn) {
    case BOSS_NIGHT:     snprintf(out, n, brief ? "Night" : "after dark"); break;
    case BOSS_FULL_MOON: snprintf(out, n, brief ? "Full moon" : "on full-moon nights"); break;
    case BOSS_NEW_MOON:  snprintf(out, n, brief ? "New moon" : "on new-moon nights"); break;
    case BOSS_KILLS:     snprintf(out, n, brief ? "At %u kills" : "after %u kills", KillsNeeded(d)); break;
    case BOSS_MINES:     snprintf(out, n, brief ? "Mining" : "when its rock is mined"); break;
    case BOSS_USE:       snprintf(out, n, brief ? "Summoned" : "when %s is used", gItems[d->item].name); break;
    case BOSS_TRASH:     snprintf(out, n, brief ? "Summoned" : "if %s is thrown away", gItems[d->item].name); break;
    case BOSS_QUEST:     snprintf(out, n, brief ? "Story" : "during %s", d->quest < QUEST_COUNT ? gQuests[d->quest].name : "a quest"); break;
    default:             snprintf(out, n, brief ? "Every %um" : "every %u minutes", d->arg); break;
    }
}

static bool Comes(u8 spawn)                             // comes by itself (the signs are for these)
{
    return spawn == BOSS_TIMER || spawn == BOSS_KILLS || spawn == BOSS_NIGHT || spawn == BOSS_FULL_MOON ||
           spawn == BOSS_NEW_MOON;
}

// how close boss i is: 0 = not yet, 1 = halfway (a presence), 2 = nearly here (approaching)
static int Nearness(const BossDef *d, int i)
{
    u32 t = sBoss[i].ticks;
    switch (d->spawn) {
    case BOSS_KILLS:
        if (KillsNeeded(d) < 4)
            return 0;
        return sBoss[i].kills * 5u >= KillsNeeded(d) * 4u ? 2 : sBoss[i].kills * 2u >= KillsNeeded(d) ? 1 : 0;
    case BOSS_NIGHT:
    case BOSS_FULL_MOON:
    case BOSS_NEW_MOON: {                               // it comes 30 s in, on its night
        u32 now = (u32)time(NULL);
        if (!Cal_Night(now) || (d->spawn != BOSS_NIGHT &&
                                Cal_MoonPhase(now) != (d->spawn == BOSS_FULL_MOON ? MOON_FULL : MOON_NEW)))
            return 0;
        return t >= 60 * 18 ? 2 : t >= 60 * 8 ? 1 : 0;
    }
    case BOSS_TIMER: {
        u32 total = (u32)d->arg * 60 * 60;
        if (total <= 60 * 40)
            return 0;
        return t + 60 * 20 >= total ? 2 : t * 2 >= total ? 1 : 0;
    }
    default: return 0;
    }
}

static bool Dark(u8 spawn) { return spawn == BOSS_NIGHT || spawn == BOSS_FULL_MOON || spawn == BOSS_NEW_MOON; }

// The banners' second lines, picked at random.
// Kills: you've been thinning its herd; dark: night and the moons.
static const char *const kNear[] = { "is approaching..!", "is stomping this way..!", "has caught your scent..!",
                                     "is getting closer..!", "heard all that..!" };
static const char *const kComeKills[] = { "has something to say to you!", "comes to see why!", "took that personally!",
                                          "wants a word!", "is here about the noise!", "would like to speak to you!" };
static const char *const kComeDark[] = { "comes to say hello!", "comes out of the dark!", "is up past its bedtime!",
                                         "followed you home!", "brought the night with it!" };
static const char *const kComeTime[] = { "has arrived!", "comes to say hello!", "is right on time!",
                                         "drops by for a visit!", "was in the neighbourhood!" };
#define PICK(a) (a[Rng_Range(sizeof a / sizeof a[0])])

static void Signs(const BossDef *d, int i)
{
    int near = Nearness(d, i);
    if (near >= 1 && !(sBoss[i].signs & 1)) {
        sBoss[i].signs |= 1;
        Ui_Toast(Dark(d->spawn) ? "Something is moving in the dark." : "Heavy footsteps, somewhere close.", TC_RED);
        Feel_Shake(2, 18);
    }
    if (near >= 2 && !(sBoss[i].signs & 2)) {
        sBoss[i].signs |= 3;
        AreaTitle_Warn("Something large", PICK(kNear));
        Feel_Shake(4, 30);
    }
}

void Boss_Update(void)
{
    Recall_Update();                                    // a past battle's clock
    WorldBoss_Update();                                 // world bosses: the clock, banners, this map's
    Festival_Update();                                  // festival boss / Gauntlet / flame relay
    const LevelInfo *li = gLevel.info;
    if (!li)
        return;
#ifdef DEBUG_MINE_KEY
    if ((keysHeld() & KEY_L) && (keysDown() & KEY_R))   // (test builds) L + R: one ore mined here
        Boss_OnMine();
#endif
    bool arena = li->kind == ZKIND_BOSS || li->kind == ZKIND_DUNGEON;
    bool field = !arena && !li->town && !li->safe;
    bool alone = StoryAlone(), scene = Scene_Active();
    for (int i = 0; i < BOSS_MAX; i++) {
        const BossDef *d = &li->bosses[i];
        bool story = d->spawn == BOSS_QUEST;            // a story boss: on its map, whatever the map
        if (d->species == MOB_NONE ||
            (!arena && !story && d->spawn != BOSS_MINES && !(field && FieldBossSpawn(d->spawn))))
            continue;                                   // elsewhere only a mine-woken boss (the quarry) or a field boss
        if (sBoss[i].up) {                              // out: wait for it to die, then start over
            Mob *u = &gMobs[sBoss[i].slot];
            if (u->state != MS_DEAD) {
                // a story boss engages a hero who comes near (else it wanders its floor, a leap may land it on a
                // ledge, and it waits there): it comes at you, across floors with its leap
                if (story && u->state < MS_DIE && abs_s32(FX_INT(u->body.x) - FX_INT(gPlayer.body.x)) < 200 &&
                    abs_s32(FX_INT(u->body.y) - FX_INT(gPlayer.body.y)) < 120 && u->aggro < 60)
                    u->aggro = 60;
                continue;
            }
            sBoss[i].up = false;
            sBoss[i].ticks = sBoss[i].kills = sBoss[i].mines = 0;
            sBoss[i].summoned = false;
            sBoss[i].signs = 0;
            if (story) {
                Asset_TrickleHold(false);
                Music_RoomAgain();
            }
            if (story)
                for (MobId s = d->species, n = 0; s != MOB_NONE && n < 8; n++) {     // (and the faces it would have turned into)
                    BossArtGone(s);
                    const BossFightDef *bf = Mob_BossFight(s);
                    s = bf ? bf->becomes : MOB_NONE;
                }
            if (d->npc != 0xFF)
                Npc_FlagsChanged();                     // a story boss beaten: the NPC is back, to talk
            s16 nx, ny;
            if (story && (d->arg & BOSSQ_NPC_AFTER) && NpcSpot(li, d->npc, &nx, &ny)) {   // (Lathander: in a light)
                Fx_Spawn(FX_AURA_GOLD, nx, ny - 20, false);
                for (int k = -1; k <= 1; k++)
                    Fx_Spawn(FX_SPARKLE, nx + k * 14, ny - 24 - k * k * 8, false);
            }
        }
        if (story && scene) {                           // not on top of whoever is still talking
            sBoss[i].ticks = 0;
            continue;
        }
        if (!story && alone)
            continue;
        sBoss[i].ticks++;
        if (BossMissing(d, NULL, 0))
            continue;
        if (Comes(d->spawn) && sBoss[i].ticks == 60 * 2 + 30 && Bestiary_Known(d->species)) {   // after the area title
            char w[40], b[80];
            Boss_When(d, false, w, sizeof w);
            snprintf(b, sizeof b, "%s comes here %s.", gMobNames[d->species], w);
            Ui_ToastFor(b, TC_RED, 60 * 4);
        }
        if (Comes(d->spawn))
            Signs(d, i);
        if (!BossDue(d, i))
            continue;
        if (story && (d->arg & BOSSQ_ALONE))            // the one before it is dead: its art makes room
            for (int k = 0; k < BOSS_MAX; k++)
                if (k != i && sBoss[k].slot >= 0 && !sBoss[k].up && gMobs[sBoss[k].slot].state == MS_DEAD &&
                    gMobs[sBoss[k].slot].species == li->bosses[k].species && Gfx_Mob(li->bosses[k].species))
                    Gfx_DropMob(li->bosses[k].species);
        if (sBoss[i].slot < 0) {                        // first appearance this visit: take a mob slot
            if (!BossLoad(d->species))
                continue;
            int s = TakeSlot();
            if (s < 0)
                continue;
            sBoss[i].slot = (s8)s;
        } else if (!BossLoad(d->species))                 // back after it turned into another (becomes):
            continue;                                   // its own art again
        for (const BossFightDef *bf = Mob_BossFight(d->species); bf && bf->becomes != MOB_NONE;
             bf = Mob_BossFight(bf->becomes))
            if (Gfx_BigNext(bf == Mob_BossFight(d->species) ? d->species : MOB_NONE) || !Gfx_AddMob(bf->becomes))               // its next faces now, while the heap is calm
                break;                                  // (mid-fight a 20 KB block may not be there: Become tries again)
        Mob *m = &gMobs[sBoss[i].slot];
        m->species = d->species;
        bool npcSpot = d->npc != 0xFF && !(d->arg & BOSSQ_NPC_AFTER && story) && NpcSpot(li, d->npc, &m->spawnX, &m->spawnY);   // where the story NPC stands
        bool fieldSpot = !npcSpot && !arena && d->spawn != BOSS_MINES &&
                         FieldBossSpot(sBoss[i].slot, &m->spawnX, &m->spawnY);
        if (npcSpot) {
        } else if (!fieldSpot && (!arena || story || d->spawn == BOSS_MINES || d->spawn == BOSS_USE)) {   // (called: before the caller)
            // a mine-woken boss
            // comes up beside the hero too: in the quarry it rose at the bottom of the middle pit, out of sight
            // a field boss on a map with no monsters' floors (Pier Landing's Leviathan): on the hero's
            // floor, a little ahead of them. The lowest floor under mid-map was the seabed, under the water.
            // a story boss with no NPC to rise from (the Abomination, STORY.md 6: it wakes when you
            // come close) too, a body's width further off
            s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
            s32 ahead = 96 + (story || d->spawn == BOSS_USE ? gMobStats[d->species].halfW : 0), way = gPlayer.facing;
            if (d->spawn == BOSS_USE && (px + way * ahead < 40 || px + way * ahead > gLevel.pixelW - 40))
                way = -way;                             // (the wall is there: behind them then)
            m->spawnX = (s16)clamp_s32(px + way * ahead, 32, gLevel.pixelW - 32);
            m->spawnY = (s16)py;
            for (s32 y = (py & ~7) - 8; y < gLevel.pixelH; y += 8)   // the first floor at or under the hero's feet
                if (y > 8 && Body_FloorAt(m->spawnX, y) && Level_CollAt(m->spawnX, y - 8) != COLL_SOLID) {
                    m->spawnY = (s16)y;
                    break;
                }
        } else if (!fieldSpot) {
            m->spawnX = (s16)(i == 0 ? gLevel.pixelW / 2 : gLevel.pixelW * 3 / 4);   // boss 1 mid-floor, boss 2 further in
            m->spawnY = (s16)FX_INT(gPlayer.body.y);
            for (s32 y = 8; y < gLevel.pixelH; y += 8)     // feet on the lowest floor under that spot: its
                if (Body_FloorAt(m->spawnX, y) && Level_CollAt(m->spawnX, y - 8) != COLL_SOLID)   // surface, not inside the slab
                    m->spawnY = (s16)y;
        }
        m->lured = 0;
        m->boss = true;
        m->add = false;
        m->world = 0;
        m->festBoss = false;
        m->festHome = 0;
        sBoss[i].up = true;
        Dungeon_BossCame(i);                            // a fall in the dungeon brings it straight back
        if (d->spawn == BOSS_MINES)
            sMineCount = 0;                             // it came: the next one takes six more
        Bestiary_MarkSeen(m->species);
        Bestiary_MarkKnown(m->species);
        sForceLv = d->level;
        if (story && Recall_Wants(d->quest, d->species) && gPlayer.level > d->level)
            sForceLv = gPlayer.level;                   // a past battle meets you at your level
        Respawn(m);
        sForceLv = 0;
        if (Tower_Top()) {                              // the man of the scene, changed: facing the hero
            m->dir = gPlayer.body.x < m->body.x ? -1 : 1;
        }
        if (story && (d->arg & BOSSQ_ALONE))            // nothing else is left standing
            AloneRoom(m);
        if (Mob_Heavy(m)) {                             // it climbs out of the arena's lowest floor
            for (s32 y = 8; y < gLevel.pixelH; y += 8)
                if (RoomAt(m, RoomNear(m, m->spawnX, y), y))
                    m->spawnY = (s16)y;
            m->body.y = FX_FROM(m->spawnY);
            Mobs_RiseAt((int)(m - gMobs), m->spawnX);
            m->spawnX = (s16)FX_INT(m->body.x);
            Feel_Shake(6, 60);
        }
        if (d->spawn == BOSS_USE) {                     // it answers out of the sky
            m->dir = FX_INT(gPlayer.body.x) < m->spawnX ? -1 : 1;
            m->body.y -= FX(130);
            m->body.grounded = false;
            sDrop = sBoss[i].slot;
        }
        if (gTest.bossHp)                               // (test mode boss_hp) worn down already
            m->hp = (s32)((s64)Mob_MaxHp(m) * gTest.bossHp / 100);
        char b[64];
        s32 dx = m->spawnX - FX_INT(gPlayer.body.x);
        if (fieldSpot && abs_s32(dx) > SCREEN_WIDTH / 2)   // out of sight on a big map: which way to go
            snprintf(b, sizeof b, "%s appeared to the %s!", gMobNames[m->species], dx > 0 ? "east" : "west");
        else
            snprintf(b, sizeof b, "%s appeared!", gMobNames[m->species]);
        Ui_Toast(b, TC_RED);
        if (Comes(d->spawn)) {                          // its name across the top screen, and the ground jumps
            AreaTitle_Warn(gMobNames[m->species], d->spawn == BOSS_KILLS ? PICK(kComeKills) :
                           Dark(d->spawn) ? PICK(kComeDark) : PICK(kComeTime));
            Feel_Shake(6, 40);
        } else if (d->spawn == BOSS_USE) {
            AreaTitle_Warn(gMobNames[m->species], "answers the horn!");
            Quest_BossMoved();
        } else if (d->spawn == BOSS_MINES) {            // out of the rock, where you can see it
            AreaTitle_Warn(gMobNames[m->species], "bursts out of the rock!");
            Feel_Shake(6, 40);
            Fx_Spawn(FX_DUST, m->spawnX - 12, m->spawnY - 6, true);
            Fx_Spawn(FX_DUST, m->spawnX + 12, m->spawnY - 6, false);
        }
        const BossFightDef *bf = Mob_BossFight(m->species);
        if (story) {                                    // a story boss: what they say as they draw steel
            AreaTitle_Warn(gMobNames[m->species], bf && bf->intro ? bf->intro : "won't let you pass!");
            Feel_Shake(4, 30);
            Fx_Spawn(FX_AURA_GOLD, m->spawnX, m->spawnY - m->body.h / 2, false);
        }
        if (d->npc != 0xFF)
            Npc_FlagsChanged();                         // the NPC steps aside while their boss is up
    }
}

// ------------------------------------------------------------------ fliers
// Fliers (mobs.json "ai": "flier"; tunables "flight" -> MobFlyDef, defaults in tools/pack_assets.py,
// like MapleStory DS's FlyRoaming / FlyAChase + a dash attack). No gravity:
//  - Calm, a flier cruises fly.cruise px (feet) above the floor under it, never lower than that over its
//    own spawn floor, on a slow sine bob, drifting fly.patrol px either side of its spawn point and
//    turning at walls, the map edges, arrival zones and now and then by itself. Up there melee still
//    reaches it (MOB_FLY_HURT_PAD), chest-high arrows about half the time (the bob), ranged skills always.
//  - A player within fly.sight below it: it winds up (stops, pulls up, "!") and swoops at where they
//    stood, then hangs low for a moment (open to punishment) and climbs back to cruise height. One flier
//    dives at a time; calm ones wait 1-2 x swoop_cd between dives, angry ones 0.75-1.5 x.
//  - Hit (or taunted) it is angry for AGGRO_TICKS: it follows the hero just over their head (in reach of
//    attacks thanks to MOB_FLY_HURT_PAD, but not touching) and keeps swooping, bouncing up and away after
//    each touch. It gives up past its leash (patrol + 64 px from its spawn) or when the hero dies. (First
//    version chased at chest height: a flock of angry fliers touching all the time wore a Lv 75 down in
//    two minutes where walkers barely scratched it.)
//  - Knockback and stun work in the air (stunned, it sinks slowly towards the floor). Bosses swoop at
//    the player anywhere in the arena. A dying flier drops to the floor.
// Fliers pass through one-way platforms (they fly) but never into solid ground, ceilings or off the map.
static u16 gMobShinyTick;                          // frame counter (shiny sparkles, flier bob)
#define FLY_HOVER    36     // px: an angry flier's feet this far above the hero's (just clear of the head)
#define FLY_DIVE     4      // px: a swoop dives to feet this far above the hero's
#define FLY_BOB      4      // px: the bob either way
#define FLY_RECOVER  36     // frames hanging low after a swoop (bosses 50)
#define FLY_BOUNCE   28     // frames backing off after a touch

bool Mob_IsFlier(const Mob *m) { return gMobStats[m->species].flier; }

static const MobFlyDef *Fly(const Mob *m) { return &gMobStats[m->species].fly; }

// Any solid tile in the pixel box [l, r] x [t, b]? (outside the map left / right / below = solid)
static bool SolidIn(s32 l, s32 r, s32 t, s32 b)
{
    for (s32 y = t;; y += TILE_SIZE) {
        if (y > b)
            y = b;
        for (s32 x = l;; x += TILE_SIZE) {
            if (x > r)
                x = r;
            if (Level_CollAt(x, y) == COLL_SOLID)
                return true;
            if (x == r)
                break;
        }
        if (y == b)
            break;
    }
    return false;
}

static bool FlyBoxSolid(const Mob *m, s32 x, s32 feet)
{
    return SolidIn(x - m->body.halfW + 1, x + m->body.halfW - 2, feet - m->body.h, feet - 1);
}

// Feet y of the first floor (solid or one-way) at or below fromY under the flier's body, or -1.
static s32 FloorUnder(const Mob *m, s32 fromY, s32 maxDown)
{
    s32 x = FX_INT(m->body.x), hw = m->body.halfW - 2;
    for (s32 y = (fromY + TILE_SIZE - 1) & ~(TILE_SIZE - 1); y <= fromY + maxDown && y < gLevel.pixelH; y += TILE_SIZE)
        if (Body_FloorAt(x - hw, y) || Body_FloorAt(x, y) || Body_FloorAt(x + hw, y))
            return y;
    return -1;
}

// Move without gravity: each axis steps only if the box stays out of solid tiles (a flier caught inside
// one, e.g. spawned there, floats up out of it).
static void FlyStep(Mob *m)
{
    Body *b = &m->body;
    s32 x = FX_INT(b->x), feet = FX_INT(b->y);
    b->grounded = false;
    if (FlyBoxSolid(m, x, feet)) {
        b->y -= FX(1);
        b->vx = b->vy = 0;
        return;
    }
    if (b->vx) {
        fx nx = b->x + b->vx;
        if (FlyBoxSolid(m, FX_INT(nx), feet))
            b->vx = 0;
        else
            b->x = nx;
    }
    if (b->vy) {
        fx ny = b->y + b->vy;
        s32 nf = FX_INT(ny);
        if (nf - b->h < FLY_TOP_PAD || FlyBoxSolid(m, FX_INT(b->x), nf))
            b->vy = 0;
        else
            b->y = ny;
    }
}

// Steer towards (tx, ty) (feet) at up to `v` per axis, easing in (gentle turns, no snapping).
static void FlyToward(Mob *m, s32 tx, s32 ty, fx v, u8 ease)
{
    s32 dx = tx - FX_INT(m->body.x), dy = ty - FX_INT(m->body.y);
    fx wantX = dx > 2 ? v : dx < -2 ? -v : (fx)(dx * FX_ONE / 4);
    fx wantY = clamp_s32(dy * FX_ONE / 8, -v, v);
    m->body.vx += (wantX - m->body.vx) / ease;
    m->body.vy += (wantY - m->body.vy) / ease;
}

// (elements) held: it can't walk or fly at the hero, it still strikes what is next to it. Bosses are only slowed
static inline bool BossLike(const Mob *m) { return m->boss || m->world || m->festBoss; }
static inline bool Held(const Mob *m) { return m->hold && !BossLike(m); }
static inline bool Slowed(const Mob *m) { return m->chill || m->slow || (m->hold && BossLike(m)); }
#define HELD_REACH 24                   // px past its own half width: "next to it"

static fx FlySpeed(const Mob *m, u16 pct, fx min)
{
    fx v = Heat_MobSpeed(m, Mob_StatsAt(m->species, m->lv, m->boss)->speed * pct / 100);   // Hasty
    if (Slowed(m))
        v /= 2;                                          // chilled: half speed
    return v < min ? min : v;
}

// Calm cruise height (feet y): above whatever floor is under its body, never lower than its band over
// the spawn floor, with the bob.
static s32 CruiseY(const Mob *m, u32 i)
{
    const MobFlyDef *f = Fly(m);
    s32 y = FX_INT(m->body.y), ty = m->spawnY - f->cruise;
    s32 fl = FloorUnder(m, y - m->body.h / 2, 200);
    if (fl >= 0 && fl - f->cruise < ty)
        ty = fl - f->cruise;                            // higher ground under it: rise over it
    ty += (sinLerp((s16)((gMobShinyTick * 273 + i * 9001) & 0x7FFF)) * FLY_BOB) >> 12;   // ~2 s sine
    if (ty - m->body.h < FLY_TOP_PAD)
        ty = FLY_TOP_PAD + m->body.h;
    return ty;
}

static void FlyPatrol(Mob *m, u32 i)
{
    const MobFlyDef *f = Fly(m);
    s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y);
    if (m->timer == 0) {                                // now and then turn round
        if (Rng_Range(3) == 0)
            m->dir = -m->dir;
        m->timer = 90 + Rng_Range(150);
    } else {
        m->timer--;
    }
    s32 ahead = x + m->dir * (m->body.halfW + 4);
    bool turn = (m->dir > 0 && x > m->spawnX + f->patrol) || (m->dir < 0 && x < m->spawnX - f->patrol) ||
                FlyBoxSolid(m, x + m->dir * 4, y) || ahead < 8 || ahead >= gLevel.pixelW - 8 ||
                IntoArrivalZone(x, m->spawnY, m->body.halfW + 2, m->dir);   // nor over where players arrive
    if (turn)
        m->dir = -m->dir;
    FlyToward(m, x + m->dir * 32, CruiseY(m, i), FlySpeed(m, f->cruisePct, FX(0.3)), 8);
}

static void FlyChase(Mob *m)
{
    const MobFlyDef *f = Fly(m);
    s32 x = FX_INT(m->body.x), px = FX_INT(gPlayer.body.x);
    if (abs_s32(px - x) > 4)
        m->dir = px > x ? 1 : -1;
    FlyToward(m, px, FX_INT(gPlayer.body.y) - FLY_HOVER, FlySpeed(m, f->chasePct, FX(0.5)), 6);
}

// Swoop now? Calm: a player within sight below it (not at an arrival point); angry: a bit further;
// bosses: anywhere near in the arena.
static bool FlyWantsSwoop(const Mob *m)
{
    const MobFlyDef *f = Fly(m);
    if (m->atkCd || m->stun || Held(m) || Death_Active() || gPlayer.hp <= 0)
        return false;
    s32 dx = abs_s32(FX_INT(gPlayer.body.x) - FX_INT(m->body.x));
    s32 dy = FX_INT(gPlayer.body.y) - FX_INT(m->body.y);   // > 0: the player is below
    if (m->boss)
        return dx < 200 && dy > -48 && dy < 160;
    s32 sight = m->aggro ? f->sight * 3 / 2 + 24 : f->sight;
    if (!sight || dx > sight || dy < -16 || dy > sight + 24)
        return false;
    if (!m->aggro && ArrivalZoneAt(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y)) >= 0)
        return false;
    for (u32 k = 0; k < gMobCount; k++)                 // one swoop at a time (a flock diving
        if (&gMobs[k] != m && (gMobs[k].state == MS_WINDUP || gMobs[k].state == MS_ACTION) &&
            Mob_IsFlier(&gMobs[k]))                     // together wore a Lv 75 down in two minutes)
            return false;
    return true;
}

static void FlyStartSwoop(Mob *m)
{
    const MobFlyDef *f = Fly(m);
    m->state = MS_WINDUP;
    m->timer = f->windup;
    m->dir = FX_INT(gPlayer.body.x) >= FX_INT(m->body.x) ? 1 : -1;
    if (HasAttackAnim(m))
        SetAnim(m, ANIM_ATTACK);
    Squash(m, SQ_WINDUP, f->windup);
    s32 x = FX_INT(m->body.x), top = FX_INT(m->body.y) - m->body.h;
    Fx_Spawn(FX_TAUNT, x, top - 8, false);              // the "!" over its head
    if (m->boss)
        Fx_Spawn(FX_AURA_GOLD, x, Body_DrawFeet(&m->body) - m->body.h / 2, false);
}

static void FlyRecover(Mob *m, u16 ticks)
{
    m->state = MS_RECOVER;
    m->timer = ticks;
    SetAnim(m, ANIM_MOVE);
}

static bool Touch(Mob *m, u16 pct);

// One frame of a living flier (everything but MS_DIE / MS_DEAD).
static void UpdateFlier(Mob *m, u32 i)
{
    const MobFlyDef *f = Fly(m);
    Body *b = &m->body;
    if (m->stun && m->state != MS_HIT) {                // stunned: drifts to a stop and sinks a little
        if (m->state == MS_WINDUP || m->state == MS_ACTION) {
            m->squash = 0;
            m->atkCd = f->swoopCd / 2;
        }
        m->state = MS_IDLE;
        b->vx -= b->vx / 6;
        s32 y = FX_INT(b->y), fl = FloorUnder(m, y, 64);
        b->vy = (fl < 0 || fl - y > 10) ? FX(0.2) : 0;
        SetAnim(m, ANIM_STAND);
        return;
    }
    switch (m->state) {
    case MS_HIT:                                        // knocked back in the air: decays
        b->vx -= b->vx / 8;
        b->vy -= b->vy / 8;
        if (m->stun)
            b->vy = FX(0.2);
        if (--m->timer == 0)
            m->state = MS_WALK;
        return;                                         // stunned / hit: no touch damage
    case MS_WINDUP: {                                   // pulls up, tracking the player
        b->vx -= b->vx / 4;
        b->vy = -FX(0.35);
        s32 dx = FX_INT(gPlayer.body.x) - FX_INT(b->x);
        if (abs_s32(dx) > 4)
            m->dir = dx > 0 ? 1 : -1;
        if (--m->timer == 0) {                          // commit: dive at where the player is now
            m->state = MS_ACTION;
            m->flyTx = (s16)FX_INT(gPlayer.body.x);
            m->flyTy = (s16)(FX_INT(gPlayer.body.y) - FLY_DIVE);
            m->timer = 100;                             // safety: never dives forever
            Pose(m, ANIM_ATTACK, StrikeStep(m));
            Squash(m, SQ_LAUNCH, 8);
        }
        break;
    }
    case MS_ACTION: {                                   // the dive
        s32 dx = m->flyTx - FX_INT(b->x), dy = m->flyTy - FX_INT(b->y);
        s32 adx = abs_s32(dx), ady = abs_s32(dy);
        s32 dist = (adx > ady ? adx + ady / 2 : ady + adx / 2) + 1;
        fx v = clamp_s32(FlySpeed(m, f->swoopPct, FX(1.6)), FX(1.6), FX(4.5));
        if (dist <= FX_INT(v) + 2 || --m->timer == 0) {
            FlyRecover(m, m->boss ? 50 : FLY_RECOVER);  // arrived: hangs there a moment
            b->vx /= 3;
            b->vy /= 3;
            break;
        }
        b->vx = (fx)(dx * v / dist);
        b->vy = (fx)(dy * v / dist);
        if (dx)
            m->dir = dx > 0 ? 1 : -1;
        if (Touch(m, f->swoopPower)) {
            b->vx = -m->dir * FX(2);                    // bounce up and away
            b->vy = -FX(1.8);
            FlyRecover(m, FLY_BOUNCE);
        }
        return;
    }
    case MS_RECOVER:                                    // hanging low / backing off: harmless
        b->vx -= b->vx / 8;
        b->vy -= b->vy / 8;
        if (--m->timer == 0) {
            m->state = MS_WALK;
            u16 cd = m->boss ? f->swoopCd * 2 / 3 : m->aggro ? f->swoopCd * 3 / 2 : f->swoopCd * 2;   // calm: rarer
            if (m->atkCd < cd)
                m->atkCd = (u16)(cd / 2 + Rng_Range(cd / 2 + 1));
        }
        return;
    default:                                            // MS_IDLE / MS_WALK: cruise or chase
        m->state = MS_WALK;
        if (m->atkCd)
            m->atkCd--;
        if (m->aggro) {
            m->aggro--;
            if ((abs_s32(FX_INT(b->x) - m->spawnX) > f->patrol + 64 && !m->boss) || Death_Active())
                m->aggro = 0;                           // leashed: gives up and flies home
        }
        if (FlyWantsSwoop(m)) {
            FlyStartSwoop(m);
            break;
        }
        if ((m->aggro || m->boss) && !Death_Active())
            FlyChase(m);
        else
            FlyPatrol(m, i);
        SetAnim(m, ANIM_MOVE);                          // a flier's fly anim is packed as stand / move
        break;
    }
    if (m->shiny && ((gMobShinyTick + i * 23) % 75) == 0)
        Fx_Spawn(FX_SPARKLE, FX_INT(b->x) + (s32)Rng_Range(b->halfW * 2 + 1) - b->halfW,
                 FX_INT(b->y) - (s32)Rng_Range(b->h + 1), false);
    if (m->state != MS_RECOVER && Touch(m, 100)) {      // contact: bounce up and away
        b->vx = -m->dir * FX(2);
        b->vy = -FX(1.8);
        m->squash = 0;
        FlyRecover(m, FLY_BOUNCE);
    }
}

static bool FloorCell(s32 tx, s32 ty) { return Level_IsFloor(Level_CollAt(tx << TILE_SHIFT, ty << TILE_SHIFT)); }
static bool WallCell(s32 tx, s32 ty) { return Level_CollAt(tx << TILE_SHIFT, ty << TILE_SHIFT) == COLL_SOLID; }
static bool TopCell(s32 tx, s32 ty) { return FloorCell(tx, ty) && !WallCell(tx, ty - 1); }

// Can it walk on this way without stepping off a ledge or into a wall?.
// The ground is followed column by column from the cell the feet stand on (nearest the body's centre) to
// just past the front: flat, or one row up / down where a slope rises / falls that way; anything else is a ledge or a
// wall. Then head room at the front. It used to test one point a pixel past the front: on a 45-degree ramp a wide
// body's front lands two cells along, on the ramp's solid inside or past its foot, so mobs wider than ~28 px "saw"
// walls both ways mid-ramp and stood still; and tall ones walked forever into a low overhang (the feet were clear).
// A Python port of this and physics.c (walked over the real maps: 461, 213, 315, 452, 440, 211, 112, 115, 514, mobs
// 12-40 px wide) gets every one over every ramp; the only stops left are ledges narrower than the mob.
static bool CanWalk(const Mob *m, s8 dir)
{
    const Body *b = &m->body;
    s32 x = FX_INT(b->x), feet = FX_INT(b->y);
    if (feet & (TILE_SIZE - 1))
        return true;                                    // mid-air / mid-step: physics decides
    s32 r = feet >> TILE_SHIFT, mid = x >> TILE_SHIFT;
    s32 lo = (x - b->halfW + 1) >> TILE_SHIFT, hi = (x + b->halfW - 2) >> TILE_SHIFT;
    s32 c = 0, best = -1;
    for (s32 cs = lo; cs <= hi; cs++) {                 // the cells the feet stand on: the one nearest the centre
        if (!FloorCell(cs, r))
            continue;
        s32 dist = abs_s32(cs - mid);
        if (best < 0 || dist < best || (dist == best && cs * dir > c * dir)) {
            best = dist;
            c = cs;
        }
    }
    if (best < 0)
        return true;                                    // (not on the tiles: a moving platform)
    s32 t = r, cf = (x + dir * (b->halfW + 1)) >> TILE_SHIFT;
    if ((cf - c) * dir < 0)
        return true;
    while (c != cf) {
        s32 n = c + dir;
        if (TopCell(n, t)) {
        } else if (TopCell(n, t - 1) && WallCell(n, t - 1)) {
            t--;                                        // up a slope, or a knee-high step (physics.c StepUp)
        } else if (!FloorCell(n, t) && TopCell(n, t + 1)) {
            t++;                                        // down a slope, or a step one tile down
        } else {
            return false;                               // a ledge, a wall
        }
        c = n;
    }
    s32 front = x + dir * b->halfW, floorY = t << TILE_SHIFT;
    for (s32 y = floorY - b->h; y < floorY - TILE_SIZE; y += TILE_SIZE)
        if (Level_CollAt(front, y) == COLL_SOLID)
            return false;                               // an overhang: turn before pushing into it
    return true;
}

// ------------------------------------------------------------------ threat
// Each walking monster keeps the damage done to it, by whom: the hero, or a summon slot (skill.c tags
// its summons' blows, Mob_SetHitSource). A summon's counts 3 times (6 for a golem, which also draws threat just standing by: Skill_SummonTaunt).
// Every THREAT_TICK frames it decays a quarter and the monster goes for the most threat (a newcomer needs
// THREAT_SWITCH_PCT % of the current target's): the hero (-1), or a summon with HP (skill.c Skill_SummonTarget). On a
// summon it walks up to it and stops there, and its blows and touches land on it (Touch, Shockwave). Fliers keep to
// the hero.
#define THREAT_SLOTS       8
#define THREAT_SWITCH_PCT  110
#define THREAT_TICK        20
static s32 sThrP[MAX_MOBS], sThrS[MAX_MOBS][THREAT_SLOTS];
static s8 sTgt[MAX_MOBS];               // -1 the hero, else a summon slot
static s8 sHitSrc = -1;

void Mob_SetHitSource(int slot) { sHitSrc = (s8)slot; }
int Mob_TargetOf(int i) { return i >= 0 && i < MAX_MOBS ? sTgt[i] : -1; }

static void ThreatReset(int i)
{
    sThrP[i] = 0;
    for (int k = 0; k < THREAT_SLOTS; k++)
        sThrS[i][k] = 0;
    sTgt[i] = -1;
}

static void ThreatAdd(int i, s32 dmg)
{
    if (sHitSrc >= 0 && sHitSrc < THREAT_SLOTS)
        sThrS[i][sHitSrc] += dmg * Skill_SummonThreatMul(sHitSrc);   // x3; golems x6
    else
        sThrP[i] += dmg;
}

static void ThreatTick(Mob *m, int i)
{
    if (sTgt[i] >= 0 && !Skill_SummonTarget(sTgt[i], NULL, NULL)) {     // its target is gone
        sThrS[i][sTgt[i]] = 0;
        sTgt[i] = -1;
    }
    if ((gMobShinyTick + (u32)i * 3) % THREAT_TICK)
        return;
    sThrP[i] -= sThrP[i] / 4;
    s32 cur = sTgt[i] < 0 ? sThrP[i] : sThrS[i][sTgt[i]];
    s8 best = sTgt[i];
    s32 bestT = cur * THREAT_SWITCH_PCT / 100;
    if (sTgt[i] >= 0 && sThrP[i] > bestT) { best = -1; bestT = sThrP[i]; }
    for (int k = 0; k < THREAT_SLOTS; k++) {
        sThrS[i][k] -= sThrS[i][k] / 4;
        sThrS[i][k] += Skill_SummonTaunt(k, FX_INT(m->body.x), FX_INT(m->body.y));   // a golem close by draws it
        if (k != sTgt[i] && sThrS[i][k] > bestT && Skill_SummonTarget(k, NULL, NULL)) {
            best = (s8)k;
            bestT = sThrS[i][k];
        }
    }
    sTgt[i] = best;
    if (best >= 0 && m->aggro < AGGRO_TICKS)
        m->aggro = AGGRO_TICKS;                         // it keeps after the summon
}

// where the monster's target stands (feet): the hero, or the summon it's after
static void TargetPos(const Mob *m, s32 *x, s32 *y)
{
    int i = (int)(m - gMobs);
    if (sTgt[i] < 0 || !Skill_SummonTarget(sTgt[i], x, y)) {
        *x = FX_INT(gPlayer.body.x);
        *y = FX_INT(gPlayer.body.y);
    }
}

static void Think(Mob *m)
{
    s32 px, py;
    TargetPos(m, &px, &py);
    if (m->aggro) {
        m->aggro--;
        s32 dx = px - FX_INT(m->body.x), dy = py - FX_INT(m->body.y);
        // after a summon: up to it, then stand there and fight it (not through it)
        if (sTgt[m - gMobs] >= 0 && abs_s32(dx) <= m->body.halfW + 6 && abs_s32(dy) <= 24) {
            m->body.vx = 0;
            if (abs_s32(dx) > 2)
                m->dir = dx > 0 ? 1 : -1;
            SetAnim(m, ANIM_STAND);
            return;
        }
        // a player on
        // another floor right over / under it: wait there facing them instead of walking past and back every few
        // frames; and turn only once they're clearly on the other side (no flip-flop at a few px)
        if (abs_s32(dx) <= 16 && abs_s32(dy) > 24 && m->body.grounded) {
            m->body.vx = 0;
            SetAnim(m, ANIM_STAND);
            return;
        }
        if (abs_s32(dx) > 12 && !Face(m, dx))
            return;
        if (abs_s32(dx) <= 24 && Mob_Heavy(m)) {        // it's on top of them: it stays there
            m->body.vx = 0;
            SetAnim(m, ANIM_STAND);
            return;
        }
        // one with an attack of its own waits
        // for its next blow at arm's length, facing its target, instead of pacing to and fro over it. On top of it (after a
        // charge) it steps back first: a lunge needs that much room (TryAttack)
        if (HasAttackAnim(m) && abs_s32(dx) <= m->body.halfW && abs_s32(dy) <= 24 && m->body.grounded) {
            s8 to = abs_s32(dx) > 2 ? (dx > 0 ? 1 : -1) : m->dir;
            bool close = abs_s32(dx) < m->body.halfW * 3 / 4;
            if (!close || CanWalk(m, (s8)-to)) {
                m->dir = to;
                m->body.vx = close ? -to * Mob_StatsAt(m->species, m->lv, m->boss)->speed / (Slowed(m) ? 2 : 1) : 0;
                SetAnim(m, close ? ANIM_MOVE : ANIM_STAND);
                return;
            }
        }
        m->state = MS_WALK;
    } else if (m->timer == 0) {
        // Wander: alternate short idles and patrol walks.
        // a world boss roams: it walks its floor end to end and back (turning at ledges and walls below),
        // only standing a moment where it is boxed in
        if ((m->world || m->festBoss)) {
            m->state = MS_WALK;
            m->timer = 600;
        } else if (m->state == MS_IDLE) {
            m->state = MS_WALK;
            m->dir = Rng_Range(2) ? 1 : -1;
            m->timer = 60 + Rng_Range(120);
        } else {
            m->state = MS_IDLE;
            m->timer = 40 + Rng_Range(80);
        }
    } else {
        m->timer--;
    }

    if (m->state == MS_WALK && m->body.grounded) {
        s32 mx = FX_INT(m->body.x), my = FX_INT(m->body.y), ah = m->body.halfW + 1;
        // calm: don't patrol into where players arrive, nor off a ledge / into a wall
        bool blocked = !CanWalk(m, m->dir) || (!m->aggro && IntoArrivalZone(mx, my, ah, m->dir));
        if (blocked) {
            if (m->aggro) {
                m->body.vx = 0;             // wait at the ledge, still facing the player
                SetAnim(m, ANIM_STAND);
                return;
            }
            if (CanWalk(m, (s8)-m->dir) && !IntoArrivalZone(mx, my, ah, (s8)-m->dir)) {
                m->dir = (s8)-m->dir;
            } else {                        // blocked both ways (it used to flip every frame): stand a while
                m->state = MS_IDLE;
                m->timer = 60 + Rng_Range(60);
                m->body.vx = 0;
                SetAnim(m, ANIM_STAND);
                return;
            }
        }
        m->body.vx = m->dir * Heat_MobSpeed(m, Mob_StatsAt(m->species, m->lv, m->boss)->speed) / (Slowed(m) ? 2 : 1) * DragPct(m) / 100;   // (Hasty)
        SetAnim(m, ANIM_MOVE);
    } else if (m->state == MS_IDLE) {
        m->body.vx = 0;
        SetAnim(m, ANIM_STAND);
    }
}

// King August gives ground before he casts, both faces: a short step back, his eyes on the hero. The whole way must be
// level floor with room for him (no ledge, no wall), or he stays. Then he stands, weapon up, until the blow lands: all of a cast of
// 2.5 s or less, the last 1.5 s of a longer one (he walks until then), so the pose always ends in the blow.
#define STEP_PX   26
#define HOLD_ALL  150                   // ticks: a cast up to this long he stands through
#define HOLD_LAST 90                    // ... of a longer one, only this much of its end
static s8 sStepMob = -1, sStepDir;
static u8 sStepT;

static bool IsKing(const Mob *m) { return m->boss && (m->species == MOB_KING_AUGUST_BOSS || m->species == MOB_KING_AUGUST_FACE2); }

static void StepEnd(int i)
{
    if (i == sStepMob)
        sStepMob = -1;
}

void Mob_StepBack(int i)
{
    if (!IsKing(&gMobs[i]))
        return;
    sStepMob = (s8)i;
    sStepDir = 0;                                       // (its way is looked at when it starts: it may be in a blow now)
    sStepT = 0;
}

static bool Holds(int i)                // he is in the part of his cast he stands through
{
    u16 done, len;
    return BossFight_CastBy(i) && BossFight_CastBar(&done, &len) && (len <= HOLD_ALL || len - done <= HOLD_LAST);
}

// a step back that has begun; false once it is over (or there is no room)
static bool Stepping(Mob *m, int i)
{
    if (i != sStepMob)
        return false;
    s32 x = FX_INT(m->body.x), y = Body_DrawFeet(&m->body), dx = FX_INT(gPlayer.body.x) - x;
    if (!sStepT) {
        if (!m->body.grounded)
            return false;
        sStepDir = dx > 0 ? -1 : dx < 0 ? 1 : (s8)-m->dir;
        for (s32 d = 4; d <= STEP_PX + 4; d += 4)
            if (!RoomAt(m, x + sStepDir * d, y)) {
                sStepMob = -1;
                return false;
            }
    }
    if (sStepT < KING_STEP) {                           // off quickly, and it settles
        m->dir = (s8)-sStepDir;
        m->body.vx = sStepDir * FX(STEP_PX) * 2 * (KING_STEP - sStepT) / (KING_STEP * (KING_STEP + 1));
        m->state = MS_WALK;
        SetAnim(m, ANIM_MOVE);
        sStepT++;
        return true;
    }
    if (sStepT++ < KING_STEP + 4) {
        m->body.vx = 0;
        SetAnim(m, ANIM_STAND);
        return true;
    }
    sStepMob = -1;
    return false;
}

// true: it stepped, or stands in its cast, this frame
static bool StepTick(Mob *m, int i)
{
    if (!IsKing(m))
        return false;
    if (Stepping(m, i))
        return true;
    if (!m->body.grounded || !Holds(i))
        return false;
    s32 dx = FX_INT(gPlayer.body.x) - FX_INT(m->body.x);
    m->body.vx = 0;
    if (abs_s32(dx) > 8)
        m->dir = dx > 0 ? 1 : -1;
    SetAnim(m, ANIM_STAND);
    return true;
}

static bool Overlaps(const Mob *m, s32 l, s32 t, s32 r, s32 b);
static bool HurtOverlaps(const Mob *m, s32 l, s32 t, s32 r, s32 b);
static bool CanWalk(const Mob *m, s8 dir);

// ------------------------------------------------------------------ attacks (mobs.json "attacks")
// Ready -> Action -> End, as in MapleStory DS (BossDashAttackState_Ready/_Action/_End): every attack
// is announced (the mob stops, a "!" pops over it and it crouches, trembling at the end), then acts,
// then stands open for a moment. Plain mobs only attack once angered (aggro); bosses always do, and
// a boss without its own attacks uses kBossKit. Hitting a plain mob during the wind-up cancels it.

static const MobAttackDef kBossKit[MOB_ATTACKS] = {
    { MATK_SLAM, 54, 108, 0, 220, 60 * 6 },
    { MATK_LEAP, 36, 180, 0, 180, 60 * 5 },
};

static void Squash(Mob *m, SquashKind kind, u8 ticks)
{
    m->squashKind = kind;
    m->squash = m->squashTotal = ticks;
}

// its stun (bossfight.c) is what holds it: the state only changes where it just stands, so an attack under way ends as
// it always did
void Mob_Stagger(int i)
{
    if (i < 0 || (u32)i >= gMobCount || gMobs[i].state >= MS_DIE || gMobs[i].under)
        return;
    Mob *m = &gMobs[i];
    Squash(m, SQ_LAND, 24);
    const MobGfx *g = Gfx_Mob(m->species);
    if ((m->state == MS_IDLE || m->state == MS_WALK) && !Mob_IsFlier(m) && g && g->hdr.anims[ANIM_HIT].count) {
        m->state = MS_HIT;
        m->timer = HIT_STUN;
        m->body.vx = 0;
        SetAnim(m, ANIM_HIT);
    }
}

static const MobAttackDef *Kit(const Mob *m)
{
    if (m->phase) {                                     // a boss's second phase (boss_fight phase_attacks)
        const BossFightDef *bf = Mob_BossFight(m->species);
        if (bf && bf->atk[0].kind != MATK_NONE)
            return bf->atk;
    }
    const MobStats *st = Mob_StatsAt(m->species, m->lv, m->boss);
    if (m->boss && (st->atk[0].kind == MATK_NONE || (st->atk[0].flags & MATKF_DEFAULT)))
        return kBossKit;                                // (the default lunge kit is for the field)
    return st->atk;
}

static s32 TouchOf(const Mob *m)
{
    s32 d = Combat_MobTouch(Mob_StatsAt(m->species, m->lv, m->boss), &gPlayer.stats, gPlayer.level, gClasses[gPlayer.classId].armorRefPct);
    d = Mob_BossPassUndo(m, d);                         // world bosses keep their blows
    if (m->rot)
        d = d * ROT_HP_PCT / 100;                       // Spellrotted: harder blows
    d = Heat_MobDmg(m, d);                              // heat.h: Fortified, Tyrannical, Raging, Bolstering
    return m->enraged ? d * DUNGEON_ENRAGE_DMG_PCT / 100 : d;
}

// a Hard dungeon's boss enrages under DUNGEON_ENRAGE_PCT % of its HP: harder blows, shorter waits between them
static void HardEnrage(Mob *m)
{
    if (m->enraged || m->world || !Dungeon_Hard() || (s64)m->hp * 100 > (s64)Mob_MaxHp(m) * DUNGEON_ENRAGE_PCT)
        return;
    m->enraged = true;
    s32 x = FX_INT(m->body.x), y = Body_DrawFeet(&m->body) - m->body.h / 2;
    AreaTitle_Warn(gMobNames[m->species], "is enraged!");
    Feel_Shake(4, 30);
    Fx_Spawn(FX_AURA_GOLD, x, y, false);
}

// A shockwave along the floor around the mob's feet: hits a grounded player within `reach`.
// Jumping over it dodges it.
// the jaws shut on whoever stands before them
static void Bite(Mob *m, s32 reach, u16 power)
{
    s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y), tx, ty;
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    #define IN_JAWS(ax, ay) (((ax) - x) * m->dir >= -6 && ((ax) - x) * m->dir <= reach + 8 && abs_s32((ay) - y) < 28)
    if (IN_JAWS(px, py)) {
        s32 was = gPlayer.hp;
        gLastHitBy = m->species;
        Player_TakeHit(TouchOf(m) * power / 100, x);
        if (gPlayer.hp < was) {
            Ailment_FromMob(m);
            sThorn = (u8)(m - gMobs + 1);
        }
    }
    for (int k = 0; k < THREAT_SLOTS; k++)
        if (Skill_SummonTarget(k, &tx, &ty) && IN_JAWS(tx, ty))
            Skill_SummonTakeHit(k, TouchOf(m) * power / 100, false);
    #undef IN_JAWS
}

static void Shockwave(Mob *m, s32 reach, u16 power)
{
    s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y);
    bool big = m->boss;
    Feel_Shake(big ? 5 : 2, big ? 24 : 12);
    Hfx_Ripple(big ? 10 : 4, big ? 48 : 26);
    Fx_Spawn(FX_DUST, x - reach / 2, y - 6, true);
    Fx_Spawn(FX_DUST, x + reach / 2, y - 6, false);
    if (big)
        SpellFx_On() ? (void)0 : (void)Fx_Spawn(FX_BOOM, x, y - 10, false);
    if (big && Boon_ByMoander()) {                      // the council's blows land hard
        Feel_Hitstop(4);
        Feel_Shake(7, 30);
        SpellFx_Blow(x, y, reach, m->dir);
    }
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    if (gPlayer.body.grounded && abs_s32(px - x) <= reach && abs_s32(py - y) < 36) {
        s32 was = gPlayer.hp;
        gLastHitBy = m->species;                        // (hardcore.h: who to carve on the memorial)
        Player_TakeHit(TouchOf(m) * power / 100, x);
        if (gPlayer.hp < was)                           // it landed: its ailment (ailment.h)
            Ailment_FromMob(m);
    }
    for (int k = 0; k < THREAT_SLOTS; k++) {            // the skeletons standing in it too
        s32 sx, sy;
        if (Skill_SummonTarget(k, &sx, &sy) && abs_s32(sx - x) <= reach && abs_s32(sy - y) < 36)
            Skill_SummonTakeHit(k, TouchOf(m) * power / 100, false);
    }
}

// Pick an attack whose range fits where the player is now. True = the wind-up started.
static bool TryAttack(Mob *m)
{
    if (m->atkCd) {
        m->atkCd--;
        return false;
    }
    if ((!m->aggro && !m->boss) || !m->body.grounded || m->stun || Death_Active())
        return false;
    const MobAttackDef *kit = Kit(m);
    s32 tx, ty;
    TargetPos(m, &tx, &ty);                             // the hero, or the summon it's after
    s32 dx = tx - FX_INT(m->body.x), dy = ty - FX_INT(m->body.y);
    u8 ok[MOB_ATTACKS], n = 0;
    for (u8 i = 0; i < MOB_ATTACKS; i++) {
        const MobAttackDef *a = &kit[i];
        if (a->kind == MATK_NONE || abs_s32(dx) > a->range)
            continue;
        if (a->kind == MATK_LEAP ? (dy < -108 || dy > 60) : abs_s32(dy) > 36)
            continue;                                   // leaps reach a platform or two up; the rest stay level
        if (Held(m) && a->kind != MATK_SLAM) {          // rooted: a charge or a leap is a blow where it stands
            if (abs_s32(dx) > m->body.halfW + HELD_REACH || abs_s32(dy) > 36)
                continue;
        } else if (a->kind == MATK_LUNGE && (abs_s32(dx) < m->body.halfW / 2 || !CanWalk(m, dx >= 0 ? 1 : -1)))
            continue;                                   // a lunge needs floor ahead (and someone not inside it)
        ok[n++] = i;
    }
    if (!n) {
        m->atkCd = 20;                                  // look again in a third of a second
        return false;
    }
    if (!Face(m, dx))                                   // a huge one comes round first
        return true;
    m->atk = ok[Rng_Range(n)];
    const MobAttackDef *a = &kit[m->atk];
    m->state = MS_WINDUP;
    m->timer = a->windup;
    if (!Mob_Heavy(m))
        m->dir = dx >= 0 ? 1 : -1;
    m->body.vx = 0;
    SetAnim(m, HasAttackAnim(m) ? ANIM_ATTACK : ANIM_STAND);   // its own MapleStory attack (most mobs)
    Squash(m, SQ_WINDUP, a->windup);
    s32 x = FX_INT(m->body.x), top = FX_INT(m->body.y) - m->body.h;
    if (!(a->flags & MATKF_QUIET) || m->boss)
        Fx_Spawn(FX_TAUNT, x, top - 8, false);          // the "!" over its head
    if (m->boss)
        Fx_Spawn(FX_AURA_GOLD, x, Body_DrawFeet(&m->body) - m->body.h / 2, false);
    return true;
}

#define STRIKE_FRAME 3                  // Paced: the frame of its attack the blow lands on, where its art names no other
static bool Paced(const Mob *m);
static u8 PacedAt(const Mob *m)
{
    const MobGfx *g = Gfx_Mob(m->species);
    return g && g->hdr.pace ? g->hdr.pace : STRIKE_FRAME;
}

static void StartAction(Mob *m)
{
    if (StrikeStep(m))
        Pose(m, ANIM_ATTACK, StrikeStep(m));
    if (Mob_Heavy(m))
        Pose(m, ANIM_ATTACK, 1);                        // the arms come down
    const MobAttackDef *a = &Kit(m)[m->atk];
    const MobStats *st = Mob_StatsAt(m->species, m->lv, m->boss);
    s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y);
    m->state = MS_ACTION;
    m->airborne = false;
    if (Held(m) && a->kind != MATK_SLAM) {
        Bite(m, m->body.halfW + HELD_REACH, a->power);
        Squash(m, SQ_LAND, 8);
        m->body.vx = 0;
        m->timer = 1;
        return;
    }
    switch (a->kind) {
    case MATK_DASH: {
        fx v = st->speed * 5;
        if (v < FX(3.3)) v = FX(3.3);
        if (v > FX(5.25)) v = FX(5.25);
        m->body.vx = m->dir * v;
        m->timer = (u16)(a->range * FX_ONE / v + 8);   // covers its range, a little past
        Squash(m, SQ_LAUNCH, 8);
        Fx_Spawn(FX_DUST, x - m->dir * 8, y - 6, m->dir < 0);
        SetAnim(m, ANIM_MOVE);
        break;
    }
    case MATK_LUNGE: {                                  // a quick burst to just past the hero
        s32 tx, ty;
        TargetPos(m, &tx, &ty);
        s32 dist = abs_s32(tx - x) + 12;
        fx v = FX(3.6);
        m->body.vx = m->dir * v;
        m->timer = (u16)(dist * FX_ONE / v + 2);
        if (m->timer > 30)
            m->timer = 30;
        Squash(m, SQ_LAUNCH, 8);
        Fx_Spawn(FX_DUST, x - m->dir * 8, y - 6, m->dir < 0);
        if (!HasAttackAnim(m))
            SetAnim(m, ANIM_MOVE);                      // (else the attack keeps playing / holds its last frame)
        break;
    }
    case MATK_LEAP: {
        s32 tx, ty;
        TargetPos(m, &tx, &ty);
        s32 dx = tx - x;
        m->body.vy = -FX(6.3);
        m->body.grounded = false;
        fx vx = (fx)(dx * FX_ONE / 42);                 // ~42 frames in the air on level ground
        m->body.vx = clamp_s32(vx, -FX(4.5), FX(4.5));
        m->timer = 150;                                 // safety: never stuck in the air
        Squash(m, SQ_LAUNCH, 10);
        SetAnim(m, ANIM_JUMP);
        break;
    }
    default:                                            // MATK_SLAM: the blow lands now
        if (Paced(m))
            Pose(m, ANIM_ATTACK, PacedAt(m));
        if (a->flags & MATKF_BITE) {
            Bite(m, a->range, a->power);
            m->timer = 1;
            break;
        }
        if (Beast(m)) {
            sBlow.mob = (s8)(m - gMobs);
            sBlow.pose = BP_STAMP;
            sBlow.t = BEAST_BLOW;
        }
        Squash(m, SQ_LAND, 14);
        Shockwave(m, a->range, a->power);
        m->timer = Mob_Heavy(m) ? 12 : 1;
        break;
    }
}

// the council's attack sheets are cut to one pattern (tools/council_boss_art_2026_12_23.py): frames 0-2 draw back over the
// whole wind-up, however long it is, 3 is the blow, the rest its follow-through, held while it stands open. The Fey
// Druid has more of them, to rise and to sink: PacedAt
static bool Paced(const Mob *m) { return m->boss && !Mob_Heavy(m) && Boon_ByMoander() && HasAttackAnim(m); }

// a boss's string of blows: straight into the next one while the
// hero is in reach, turning to face them each time, the last one the slowest; then it stands open for longer
void Mob_Blow(int mob, u8 mech)
{
    Mob *m = &gMobs[mob];
    if ((u32)mob >= gMobCount || !Beast(m) || m->state > MS_WALK || m->stun)
        return;
    sBlow.mob = (s8)mob;
    sBlow.pose = BeastCast(mech);
    sBlow.t = BEAST_BLOW;
    m->state = MS_RECOVER;
    m->timer = BEAST_OPEN;
    m->body.vx = 0;
    SetAnim(m, ANIM_STAND);
}

static bool Follow(Mob *m)
{
    const MobAttackDef *a = &Kit(m)[m->atk];
    int n = MATKF_COMBO(a->flags);
    if (!m->boss || m->stun || Mob_Heavy(m) || m->combo >= n || !m->body.grounded || Death_Active())
        return false;
    s32 tx, ty;
    TargetPos(m, &tx, &ty);
    s32 dx = tx - FX_INT(m->body.x);
    if (abs_s32(dx) > a->range * 5 / 4 || abs_s32(ty - FX_INT(m->body.y)) > 60)
        return false;
    m->combo++;
    m->state = MS_WINDUP;
    m->timer = (u16)(m->combo == n ? a->windup : a->windup * 6 / 10);
    m->dir = dx >= 0 ? 1 : -1;
    m->body.vx = 0;
    m->airborne = false;
    m->anim = 0xFF;                                     // the swing from its start again
    SetAnim(m, HasAttackAnim(m) ? ANIM_ATTACK : ANIM_STAND);
    Squash(m, SQ_WINDUP, (u8)m->timer);
    return true;
}

static void Recover(Mob *m)
{
    if (Follow(m))
        return;
    int struck = m->combo;
    m->combo = 0;
    m->state = MS_RECOVER;
    m->timer = m->boss ? 50 + struck * 18 : 32;
    m->body.vx = 0;
    m->airborne = false;
    if (Mob_Heavy(m)) {                                 // it lies over its arms before it hauls itself up
        Pose(m, ANIM_ATTACK, 2);
        m->timer = 70;
    } else if (!((Paced(m) || StrikeStep(m)) && Kit(m)[m->atk].kind == MATK_SLAM))
        SetAnim(m, ANIM_STAND);
}

static void UpdateAction(Mob *m)
{
    const MobAttackDef *a = &Kit(m)[m->atk];
    switch (a->kind) {
    case MATK_DASH:
        if ((m->timer & 7) == 0)
            Fx_Spawn(FX_DUST, FX_INT(m->body.x) - m->dir * 8, Body_DrawFeet(&m->body) - 6, m->dir < 0);
        if (--m->timer == 0 || (m->body.grounded && !CanWalk(m, m->dir))) {
            Squash(m, SQ_HIT, 8);                       // skids to a stop
            bool wall = Beast(m) && m->timer;           // the charge went past the hero and into the wall
            Recover(m);
            if (wall) {
                s32 x = FX_INT(m->body.x), y = Body_DrawFeet(&m->body);
                m->stun = BEAST_WALL;
                Fx_Spawn(FX_STARS, x, y - m->body.h, false);
                Fx_Spawn(FX_BOOM, x + m->dir * m->body.halfW, y - m->body.h / 2, false);
                Feel_Shake(5, 26);
                Sfx_PlayPitch(SND_CHEST, 700);
            }
        }
        break;
    case MATK_LUNGE:
        if (m->timer < 8)
            m->body.vx -= m->body.vx / 3;               // skids out of it
        if (--m->timer == 0 || (m->body.grounded && !CanWalk(m, m->dir))) {
            m->body.vx = 0;
            Recover(m);
        }
        break;
    case MATK_LEAP:
        if (!m->body.grounded) {
            m->airborne = true;
            // a boss coming down at a hero on a lower floor drops through the one-way ledges in between:
            // Magnus's leaps in the Desecrated Colony kept landing on the ledges over the hero's head and staying there
            s32 feet = FX_INT(m->body.y);
            if (m->boss && m->body.vy > 0 && FX_INT(gPlayer.body.y) > feet + 12)
                m->body.dropRowY = (s16)((feet + TILE_SIZE - 1) & ~(TILE_SIZE - 1));
        } else if (m->airborne) {                       // touchdown
            Squash(m, SQ_LAND, 12);
            Shockwave(m, 60 + m->body.halfW, a->power);
            Recover(m);
            break;
        }
        if (--m->timer == 0)
            Recover(m);
        break;
    default:
        if (--m->timer == 0)
            Recover(m);
        break;
    }
}

bool Mobs_Overlaps(int i, s32 l, s32 t, s32 r, s32 b) { return HurtOverlaps(&gMobs[i], l, t, r, b); }

static bool Overlaps(const Mob *m, s32 l, s32 t, s32 r, s32 b)
{
    s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y);
    return x - m->body.halfW < r && x + m->body.halfW > l && y - m->body.h < b && y > t;
}

// The player's attacks (hit boxes, projectiles, summons) reach a flier MOB_FLY_HURT_PAD px below its body:
// one hovering just over the hero's head can be struck (touching the hero still needs real contact).
static bool HurtOverlaps(const Mob *m, s32 l, s32 t, s32 r, s32 b)
{
    if (Mob_Gone(m))
        return false;
    if (!Mob_IsFlier(m))
        return Overlaps(m, l, t, r, b);
    s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y);
    return x - m->body.halfW < r && x + m->body.halfW > l && y - m->body.h < b && y + MOB_FLY_HURT_PAD > t;
}

static void Kill(Mob *m);

static void ClearSubclassStatus(Mob *m)
{
    m->bleed = m->burn = m->chill = m->shock = m->sporeTicks = m->hold = m->slow = 0;
    m->spores = 0;
}

// Mob.stagger counts down LORE_STAGGER + LORE_STAGGER_GAP: Staggered first, then none again for the gap (with no
// gap a quick stunner kept it up for good, and beat a story boss 20-30 % sooner: tools/balance_sim.py LORE_STUN)
#define LORE_STAGGER     (60 * 3)
#define LORE_STAGGER_GAP (60 * 12)
bool Mob_Staggered(const Mob *m) { return m->stagger > LORE_STAGGER_GAP; }

bool Mob_HasStatus(const Mob *m, u8 status)
{
    switch (status) {
    case STATUS_BLEED:  return m->bleed > 0;
    case STATUS_BURN:   return m->burn > 0;
    case STATUS_CHILL:  return m->chill > 0;
    case STATUS_SHOCK:  return m->shock > 0;
    case STATUS_SPORE:  return m->spores > 0;
    case STATUS_STUN:   return m->stun > 0 || Mob_Staggered(m);
    case STATUS_BLIND:  return m->blind > 0;
    case STATUS_POISON: return m->poison > 0;
    case STATUS_TAUNT:  return m->aggro > 0;
    case STATUS_EXPOSE: return m->expose > 0;
    case STATUS_HOLD:   return m->hold > 0 || m->stun > 0 || Mob_Staggered(m);   // (a stunned foe is held too)
    case STATUS_SLOW:   return m->slow > 0;
    default:            return false;
    }
}

// a damage-over-time channel: once a second; kills (unlike poison) unless `spare`
static void TickDot(Mob *m, u16 *left, u8 *tick, s32 dmg, bool spare, u8 style)
{
    if (!*left)
        return;
    (*left)--;
    if (++*tick < 60)
        return;
    *tick = 0;
    s32 d = spare ? (m->hp > 1 ? (dmg < m->hp ? dmg : m->hp - 1) : 0) : dmg;
    if (d <= 0)
        return;
    m->hp -= d;
    Dps_Add(d);
    DmgNum_SpawnFrom(DMG_SRC_MOB(m - gMobs), FX_INT(m->body.x), Body_DrawFeet(&m->body) - m->body.h - 8, d,
                     style);
    if (m->hp <= 0)
        Kill(m);
}

static void TickStatus(Mob *m)
{
    if (m->stun) m->stun--;
    if (m->steady) m->steady--;
    if (m->stagger) m->stagger--;
    if (m->blind) m->blind--;
    if (m->expose) m->expose--;
    if (m->chill) m->chill--;
    if (m->hold) m->hold--;
    if (m->slow) m->slow--;
    if (m->shock) m->shock--;
    TickDot(m, &m->bleed, &m->bleedTick, m->bleedDmg, false, DMG_BLEED);
    if (m->state >= MS_DIE)
        return;
    TickDot(m, &m->burn, &m->burnTick, m->burnDmg, false, DMG_BURN);
    if (m->state >= MS_DIE)
        return;
    TickDot(m, &m->sporeTicks, &m->sporeTick, m->sporeDmg * m->spores, true, DMG_SPORE);
    if (!m->sporeTicks)
        m->spores = 0;
    if (m->poison) {
        m->poison--;
        if (++m->poisonTick >= 60) {             // poison ticks once a second, never kills (MS rule)
            m->poisonTick = 0;
            s32 d = m->hp > 1 ? (m->poisonDmg < m->hp ? m->poisonDmg : m->hp - 1) : 0;
            if (d > 0) {
                m->hp -= d;
                Dps_Add(d);
                DmgNum_SpawnFrom(DMG_SRC_MOB(m - gMobs), FX_INT(m->body.x), Body_DrawFeet(&m->body) - m->body.h - 8, d,
                                 DMG_POISON);
            }
        }
    }
}


// Contact with the player: touch damage at pct % (a dash hits harder). True if it connected (or was
// dodged): the player wasn't blinking after an earlier hit (fliers then bounce off, UpdateFlier).
static bool Touch(Mob *m, u16 pct)
{
    int mi = (int)(m - gMobs);
    if (sTgt[mi] >= 0 && !Mob_IsFlier(m)) {             // on the summon it's after: that takes it
        s32 sx, sy;
        if (Skill_SummonTarget(sTgt[mi], &sx, &sy) && Overlaps(m, sx - 10, sy - 22, sx + 10, sy)) {
            bool miss = (m->blind && (s32)Rng_Range(100) < m->blindPct) ||
                        Combat_MobMisses(Mob_StatsAt(m->species, m->lv, m->boss), &gPlayer.stats);
            Skill_SummonTakeHit(sTgt[mi], TouchOf(m) * pct / 100, miss);   // (its i-frames: no stacking)
            return true;
        }
    }
    s32 pl, pt, pr, pb;
    Player_Bounds(&pl, &pt, &pr, &pb);
    if (m->under || !Overlaps(m, pl, pt, pr, pb) || Player_Untouchable() || Death_Active())
        return false;
    if ((m->blind && (s32)Rng_Range(100) < m->blindPct) ||
        Combat_MobMisses(Mob_StatsAt(m->species, m->lv, m->boss), &gPlayer.stats))   // avoid (EVA vs ACC)
        Player_Dodge();
    else if (Skill_GhostIntercept())                    // a Necromancer's ghost takes it (Raise Dead)
        Player_Guarded();                               // with a cooldown, as a hit or a miss
    else {
        s32 was = gPlayer.hp;
        gLastHitBy = m->species;
        Player_TakeHit(TouchOf(m) * pct / 100, FX_INT(m->body.x));
        if (gPlayer.hp < was) {                         // it landed: its ailment (ailment.h)
            Ailment_FromMob(m);
            sThorn = (u8)(m - gMobs + 1);
        }
    }
    return true;
}

// ------------------------------------------------------------------ boss phases (mobs.json boss_fight)
// At phaseAt % HP a boss with a boss_fight breaks off whatever it was doing, says its line across the top screen
// (the boss signs' red banner), calls in addN of its adds beside it, starts a 4-rune cast at once (bossfight.c: tap
// the runes or take castPower % of its touch damage) and from then on fights with its second kit.
static void CallAdd(const Mob *boss, MobId species, int k)
{
    int slot = -1;
    for (u32 j = 0; j < gMobCount && slot < 0; j++)     // an add that already fell: its slot again
        if (gMobs[j].add && gMobs[j].state == MS_DEAD && gMobs[j].species == species)
            slot = (int)j;
    if (!Mobs_LoadArt(species))
        return;
    if (slot < 0)
        slot = TakeSlot();
    if (slot < 0)
        return;
    Mob *a = &gMobs[slot];
    s32 bx = FX_INT(boss->body.x), y = FX_INT(boss->body.y);
    s32 x = clamp_s32(bx + ((k & 1) ? 1 : -1) * (36 + 20 * (k / 2)), 24, gLevel.pixelW - 24);
    if (!Body_FloorAt(x, y))
        x = bx;                                         // no floor there (a tower top): at the boss's feet
    a->species = species;
    a->spawnX = (s16)x;
    a->spawnY = (s16)y;
    a->lured = 0;
    a->boss = false;
    a->add = true;
    a->world = 0;
    Bestiary_MarkSeen(species);
    Respawn(a);
    a->shiny = false;
    a->rot = false;
    a->hp = Mob_StatsAt(a->species, a->lv, false)->maxHp;
    a->aggro = AGGRO_TICKS * 2;                         // straight for you
    a->atkCd = 90;
    Fx_Spawn(FX_DUST, x, y - 6, false);
    Fx_Spawn(FX_AURA_GOLD, x, y - a->body.h / 2, false);
}

// (King August's borrowed faces: boss_fight phase_becomes) the boss turns into another species where it
// stands: that one's art, kit and own boss fight, at the same share of its HP. Its faces load when it comes up
// (the spawn); one that didn't fit then is loaded here after the old art goes; no room: it stays as it was.
// False = it didn't change.
static bool Become(Mob *m, MobId to)
{
    MobId from = m->species;
    if (to == MOB_NONE || to == from)
        return false;
    s64 max0 = Mob_MaxHp(m), frac = max0 > 0 ? (s64)m->hp * 4096 / max0 : 4096;
    if (!Gfx_Mob(to)) {                                 // not loaded when it came up: make room with the old face
        Gfx_DropMob(from);
        if (!Mobs_LoadArt(to)) {
            Mobs_LoadArt(from);
            return false;
        }
    } else
        Gfx_DropMob(from);
    m->species = to;
    const MobStats *st = Mob_StatsAt(to, m->lv, true);
    m->body.halfW = st->halfW;                          // (feet stay where they were: body.y is the feet line)
    m->body.h = st->h;
    m->body.vx = 0;
    m->shiny = false;
    m->rot = false;
    s64 hp = (s64)Mob_MaxHp(m) * frac / 4096;
    m->hp = (s32)(hp < 1 ? 1 : hp);
    m->phase = 0;                                       // the new face's own phase change is still to come
    m->state = MS_IDLE;
    m->timer = 40;
    m->airborne = false;
    m->squash = 0;
    m->anim = 0xFF;
    SetAnim(m, ANIM_STAND);
    Bestiary_MarkSeen(to);
    return true;
}

void Mob_BreakOff(Mob *m)               // out of whatever blow it was at: it stands
{
    if (m->state < MS_HIT || m->state > MS_RECOVER)
        return;
    m->state = MS_IDLE;
    m->timer = 40;
    m->body.vx = 0;
    m->airborne = false;
    m->squash = 0;
    SetAnim(m, ANIM_STAND);
}

static void BossPhase(Mob *m, int i)
{
    const BossFightDef *bf = Mob_BossFight(m->species);
    if (!bf || !bf->phaseAt || (s64)m->hp * 100 > (s64)Mob_MaxHp(m) * bf->phaseAt)
        return;
    m->phase = 1;
    if (bf->becomes != MOB_NONE) {                      // a borrowed face: the line, a puff, the next
        s32 bx = FX_INT(m->body.x), by = Body_DrawFeet(&m->body) - m->body.h / 2;
        const char *say = bf->say;
        Fx_Spawn(FX_BOOM, bx, by, false);
        Fx_Spawn(FX_DUST, bx - 10, by + m->body.h / 2 - 4, true);
        Fx_Spawn(FX_DUST, bx + 10, by + m->body.h / 2 - 4, false);
        Feel_Shake(5, 30);
        if (Become(m, bf->becomes)) {
            const BossFightDef *nb = Mob_BossFight(m->species);
            AreaTitle_Warn(gMobNames[m->species], say ? say : nb && nb->intro ? nb->intro : "changes!");
            m->atkCd = 120;
            for (int k = 0; bf->add != MOB_NONE && k < bf->addN; k++)
                CallAdd(m, bf->add, k);
            if (bf->castPower)
                BossFight_PhaseCast(i, bf->castPower, bf->cast);
            return;
        }                                               // (no room for that face: an ordinary phase change)
    }
    Mob_BreakOff(m);                                    // stands and roars
    m->stun = 0;
    m->atkCd = 150;                                     // the cast first
    s32 x = FX_INT(m->body.x), y = Body_DrawFeet(&m->body) - m->body.h / 2;
    AreaTitle_Warn(gMobNames[m->species], bf->say ? bf->say : "is enraged!");
    Feel_Shake(6, 40);
    Hfx_Ripple(10, 48);
    Fx_Spawn(FX_BOOM, x, y, false);
    Fx_Spawn(FX_AURA_GOLD, x, y, false);
    for (int k = 0; bf->add != MOB_NONE && k < bf->addN; k++)
        CallAdd(m, bf->add, k);
    if (bf->castPower)
        BossFight_PhaseCast(i, bf->castPower, bf->cast);
}

void Mobs_Update(void)
{
    gMobShinyTick++;
    sMobFrame++;
    if (sThorn && sThorn <= gMobCount)
        Thorns(&gMobs[sThorn - 1]);
    sThorn = 0;
    FloorClearTick();

    for (u32 i = 0; i < gMobCount; i++) {
        Mob *m = &gMobs[i];
        if (m->boss && !m->phase && m->state < MS_DIE && !m->under)
            BossPhase(m, i);
        if (m->boss && m->state < MS_DIE && m->hp > 0)
            HardEnrage(m);
        if (m->guard && m->state < MS_DIE && !Death_Active() && m->aggro < AGGRO_TICKS &&   // a guard:
            abs_s32(FX_INT(gPlayer.body.x) - FX_INT(m->body.x)) < 176 &&                      // on sight (not at a
            abs_s32(FX_INT(gPlayer.body.y) - FX_INT(m->body.y)) < 96 &&                       // door you came in by)
            ArrivalZoneAt(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y)) < 0)
            m->aggro = AGGRO_TICKS;
        if (m->dummy && m->state < MS_DIE) {         // (dps.h) the training dummy: it stands, takes
            sTgt[i] = -1;                              // statuses, fills up before it could fall
            m->aggro = 0;
            m->state = MS_IDLE;
            if (m->hp < Mob_MaxHp(m) / 4)
                m->hp = Mob_MaxHp(m);
            if (m->squash)
                m->squash--;
            TickStatus(m);
            TickAnim(m);
            continue;
        }
        if (m->staged) {
            if (m->squash)
                m->squash--;
            if (UnderTick(m))                           // it's still climbing out
                continue;
            TickAnim(m);
            continue;
        }
        if (m->totem && m->state < MS_DIE) {         // a boss's totem: it stands (no AI, no touch)
            sTgt[i] = -1;
            if (m->squash)
                m->squash--;
            TickAnim(m);
            continue;
        }
        if (m->state < MS_DIE && Heat_HastyTick(m))   // heat.h Hasty: cooldowns run a third faster
            m->atkCd--;
        if (m->state < MS_DIE && UnderTick(m)) {     // melting, under the ground, rising, turning
            if (m->state < MS_DIE) {
                TickStatus(m);
                Body_Step(&m->body, true);
            }
            continue;
        }
        bool fly = Mob_IsFlier(m);
        if (m->state >= MS_DIE || fly)
            sTgt[i] = -1;
        else
            ThreatTick(m, (int)i);
        // a crushing blow on the way, or just struck: it stands where it is and does not turn
        u16 planted = m->boss && !m->stun && m->state <= MS_WALK ? BossFight_Planted((int)i) : 0;
        bool spent = m->boss && !m->stun && m->state <= MS_WALK && BossFight_Spent((int)i);
        bool posed = (planted || (int)i == sLeanMob) && HasCastPose(m);
        if (!posed && (planted || (int)i == sLeanMob))
            LeanTick((int)i, planted, spent);
        if (planted || spent) {
            m->body.vx = 0;
            if (m->atkCd)
                m->atkCd--;
            if (!fly) {
                SetAnim(m, ANIM_STAND);
                if (planted && !posed)
                    m->animStep = m->animTick = 0;  // one still picture
            }
            if (planted)
                Touch(m, 100);
        }
        if (fly && m->state < MS_DIE) {
            if (planted || spent) {                 // it hangs in the air
                m->body.vy = 0;
                SetAnim(m, ANIM_STAND);
            } else
                UpdateFlier(m, i);
            if (Held(m) && m->state != MS_HIT) {    // held: it hangs where it is, a dive under way ends
                if (m->state == MS_WINDUP || m->state == MS_ACTION)
                    FlyRecover(m, FLY_RECOVER);
                m->body.vx = m->body.vy = 0;
            }
            if (m->squash)
                m->squash--;
            TickStatus(m);
            FlyStep(m);
            TickAnim(m);
            continue;
        }
        switch (m->state) {
        case MS_DEAD:
            if (m->lured || m->boss || m->add || m->guard || sFloorLeft >= 0)
                continue;                       // a snared creature / a boss / a boss's add / a delve floor's monster
                                                // doesn't come back by itself
            if (m->timer <= 1 && StoryAlone())
                continue;
            if (--m->timer == 0) {
                if (Gfx_Mob(m->species) || Mobs_LoadArt(m->species)) {   // (out while a story boss stood alone)
                    Sfx_MobLoad(m->species);
                    Respawn(m);
                } else
                    m->timer = 60;
            }
            continue;
        case MS_DIE:
            m->body.vx = 0;
            if (fly && !m->body.grounded) {             // a flier drops to the floor as it dies
                Body_Step(&m->body, true);
                if (m->body.grounded)
                    Squash(m, SQ_LAND, 10);
            }
            if (TickAnim(m)) {
                if (fly && !m->body.grounded && ++m->timer < 60) {   // last frame till it lands
                    m->animStep = Gfx_Mob(m->species)->hdr.anims[m->anim].count - 1;
                    continue;
                }
                m->state = MS_DEAD;
                // spawn_rate (Scouter) shortens respawns: 100% faster = half the wait
                m->timer = (u16)(RESPAWN_TICKS * 100 / (100 + clamp_s32(gPlayer.stats.v[STAT_SPAWN_RATE] + Croft_RespawnPct(), 0, 400)));
            }
            continue;
        case MS_HIT:
            // Knockback decays; stunned mobs don't deal touch damage.
            m->body.vx -= m->body.vx / 8;
            if (--m->timer == 0)
                m->state = MS_WALK;
            break;
        case MS_WINDUP: {
            if (m->stun) {                               // stunned mid wind-up: the attack is off
                m->squash = 0;
                Recover(m);
                break;
            }
            m->body.vx = 0;
            if (Mob_Heavy(m))
                Pose(m, ANIM_ATTACK, 0);                 // its arms stay up till they come down
            else if (Paced(m) && m->squashTotal)
                Pose(m, ANIM_ATTACK, (u8)((m->squashTotal - (m->timer < m->squashTotal ? m->timer : m->squashTotal)) * PacedAt(m) / (m->squashTotal + 1)));
            s32 tx, ty;
            TargetPos(m, &tx, &ty);
            s32 dx = tx - FX_INT(m->body.x);
            if (abs_s32(dx) > 4 && !Mob_Heavy(m) && !Beast(m))
                m->dir = dx > 0 ? 1 : -1;                // tracks its target until it commits
            if (--m->timer == 0)
                StartAction(m);
            Touch(m, 100);
            break;
        }
        case MS_ACTION:
            if (m->stun && !m->boss && m->body.grounded && !m->airborne) {   // ... or cut short on the ground
                m->squash = 0;
                Recover(m);
                break;
            }
            UpdateAction(m);
            if (m->state == MS_ACTION) {
                u8 k = Kit(m)[m->atk].kind;
                Touch(m, k == MATK_DASH || k == MATK_LUNGE ? Kit(m)[m->atk].power : 100);
            }
            break;
        case MS_RECOVER:
            m->body.vx -= m->body.vx / 4;
            if (--m->timer == 0) {
                m->state = MS_WALK;
                u16 cd = Kit(m)[m->atk].cooldown;
                m->atkCd = m->boss ? cd : (u16)(cd + Rng_Range(cd / 2 + 1));   // a pack doesn't sync up
                if (m->enraged)
                    m->atkCd = (u16)(m->atkCd * 2 / 3);
            }
            break;                                      // open: harmless while it recovers
        default:
            if (m->stun) {                       // stunned: frozen, harmless
                m->body.vx = 0;
                SetAnim(m, ANIM_STAND);
                break;
            }
            if (planted || spent) {                  // (the King's step back does not outlive his blow either)
                StepEnd((int)i);
                break;
            }
            if (Beast(m) && BossFight_CastBy((int)i)) {  // it stands where it began the cast
                u16 at, of;
                if (BossFight_CastBar(&at, &of) && at < 2)
                    m->dir = FX_INT(gPlayer.body.x) < FX_INT(m->body.x) ? -1 : 1;
                m->body.vx = 0;
                SetAnim(m, ANIM_STAND);
            } else if (TryAttack(m))
                StepEnd((int)i);
            else if (!StepTick(m, (int)i))
                Think(m);
            if (m->shiny && ((gMobShinyTick + i * 23) % 75) == 0)
                Fx_Spawn(FX_SPARKLE, FX_INT(m->body.x) + (s32)Rng_Range(m->body.halfW * 2 + 1) - m->body.halfW,
                         FX_INT(m->body.y) - (s32)Rng_Range(m->body.h + 1), false);
            Touch(m, 100);
            break;
        }
        if (m->squash)
            m->squash--;
        if (m->poise)
            m->poise--;
        TickStatus(m);
        // Mobs never drop off ledges while knocked back.
        if (m->state == MS_HIT && m->body.grounded && !CanWalk(m, m->body.vx > 0 ? 1 : -1))
            m->body.vx = 0;
        if (Held(m) && m->body.grounded && !m->airborne) {  // held: no step, but it turns and strikes
            if (m->body.vx && m->anim == ANIM_MOVE)
                SetAnim(m, ANIM_STAND);
            m->body.vx = 0;
        }
        TellTick(m, (int)i);
        Body_Step(&m->body, true);
        u8 step = m->animStep;
        TickAnim(m);
        // casting: the weapon up until it's done, two steps in turn (for show; it walks and strikes as ever)
        // (only one that stands: the Abomination's crawl starts slower than that, and it changed frame every frame)
        if (m->boss && !m->stun && m->state <= MS_WALK && !(m->anim == ANIM_MOVE && Mob_Heavy(m)) && abs_s32(m->body.vx) < FX(0.2) && BossFight_CastBy((int)i))
            for (u32 k = 0; k < sizeof kCastPose / sizeof kCastPose[0]; k++)
                if (kCastPose[k].species == m->species)
                    Pose(m, ANIM_ATTACK, kCastPose[k].step + (kCastPose[k].two && !planted && (gMobShinyTick >> 4 & 1)));   // (a crushing blow's is held)
        const BeastPose *bp = Beast(m);
        if (bp) {
            int up = -1;
            if (m->state == MS_WINDUP)
                up = Kit(m)[m->atk].kind == MATK_SLAM ? BP_STAMP : BP_CHARGE;
            else if (m->state <= MS_WALK && !m->stun && BossFight_CastBy((int)i))
                up = BeastCast(BossFight_CastMech((int)i));
            sBeastHeld[i] = up < 0 ? 0 : sBeastHeld[i] < 255 ? sBeastHeld[i] + 1 : 255;
            if (up >= 0)
                Pose(m, ANIM_ATTACK, bp[up].hold + (bp[up].two == 2 ? sBeastHeld[i] >= 20 : bp[up].two && (gMobShinyTick >> 3 & 1)));
            else if (sBlow.mob == (s8)i && sBlow.t) {
                sBlow.t--;
                if (m->state == MS_RECOVER && !m->stun)
                    Pose(m, ANIM_ATTACK, sBlow.t ? bp[sBlow.pose].blow : 0);
                if (!sBlow.t)
                    SetAnim(m, ANIM_STAND);
            }
        }
        if (sDrop == (s8)i && m->body.grounded) {           // down out of the sky
            sDrop = -1;
            Squash(m, SQ_LAND, 20);
            Feel_Shake(6, 40);
            Hfx_Ripple(8, 40);
            Fx_Spawn(FX_DUST, FX_INT(m->body.x) - m->body.halfW, Body_DrawFeet(&m->body) - 6, true);
            Fx_Spawn(FX_DUST, FX_INT(m->body.x) + m->body.halfW, Body_DrawFeet(&m->body) - 6, false);
        }
        // a councillor of weight (the golem, the champion): each footfall is felt
        if (m->boss && m->body.halfW >= 24 && m->anim == ANIM_MOVE && m->animStep != step && m->body.grounded && Boon_ByMoander() &&
            m->animStep % 3 == 0) {
            Feel_Shake(2, 8);
            Fx_Spawn(FX_DUST, FX_INT(m->body.x) + m->dir * (m->body.halfW / 2), Body_DrawFeet(&m->body) - 6, m->dir < 0);
        }
    }
}

static void Kill(Mob *m)
{
    m->under = UND_NONE;
    if (Demo_Active()) {                            // a class demonstration: it takes the hits, it fills up
        m->hp = Mob_MaxHp(m);
        return;
    }
    if (m->dummy) {                                 // the training dummy fills up again
        m->hp = Mob_MaxHp(m);
        return;
    }
    if (m->totem) {                                 // a boss's totem breaks: no reward, bossfight.c counts it
        s32 x = FX_INT(m->body.x), y = Body_DrawFeet(&m->body);
        Fx_Spawn(FX_BOOM, x, y - m->body.h / 2, false);
        Fx_Spawn(FX_DUST, x, y - 4, false);
        Feel_Hitstop(6);
        Sfx_PlayPitch(SND_CHEST, 900);
        m->state = MS_DEAD;
        m->aggro = 0;
        return;
    }
    DmgNum_Flush(DMG_SRC_MOB(m - gMobs));    // a held DoT tick shows at the kill
    Feel_Hitstop(m->boss ? 16 : 6);
    if (m->boss) {
        Feel_Shake(6, 40);
        Hfx_Ripple(12, 60);
        // (beta B61) the kill gets its own banner: an over-levelled hero beat the Proving Hall's boss in
        // ~2 s, before its arrival banner had finished, and it read as if nothing had happened
        char db[48];
        snprintf(db, sizeof db, "%s defeated!", Mob_Name(m));
        Ui_ToastFor(db, TC_GOLD, 60 * 3);
        for (u32 j = 0; j < gMobCount; j++) {          // its adds break and run (no reward: they leave)
            Mob *a = &gMobs[j];
            if (a->add && a->state < MS_DIE) {
                a->state = MS_DIE;
                a->anim = 0xFF;
                a->stun = a->blind = a->poison = 0;
                SetAnim(a, ANIM_DIE);
                a->timer = 0;
            }
        }
    }
    m->state = MS_DIE;
    Sfx_MobDie(m->species, (u8)(m - gMobs), m->boss);
    m->anim = 0xFF;
    m->stun = m->blind = m->poison = m->expose = 0;
    if (m->burn && gPw[PWX_WILDFIRE])                   // Wildfire: the fire jumps
        Wildfire(m, m->burnDmg);
    ClearSubclassStatus(m);
    SetAnim(m, ANIM_DIE);
    m->timer = 0;                               // fliers: frames held on the last frame while falling
    if (m->body.vy < 0)
        m->body.vy = 0;
    bool lucky = Mob_RollLucky();
    u32 exp, meso;
    Mob_Reward(m->species, m->lv, m->boss, m->shiny, lucky, &exp, &meso);
    if (AutoHunt_Unattended())                          // nobody there
        meso = meso * MESO_AWAY_PCT / 100;
    if (m->rot) {                                       // Spellrotted: pays for its extra HP
        exp = (u32)((u64)exp * ROT_REWARD_PCT / 100);
        meso = (u32)((u64)meso * ROT_REWARD_PCT / 100);
    }
    if (m->world || m->festBoss) {                      // a world boss: x3 a boss's EXP and meso
        exp *= WB_EXP_MULT;
        meso *= WB_EXP_MULT;
        Bestiary_MarkKnown(m->species);
    }
    gPlayer.kills++;
    Pw_OnKill();
    if (gPlayer.mobKills[m->species] < 0xFFFFFFFF)
        gPlayer.mobKills[m->species]++;        // bestiary (Journal)
    if (m->shiny && gPlayer.shinyKills[m->species] < 0xFFFF)
        gPlayer.shinyKills[m->species]++;
    WorldDrop_Begin(FX_INT(m->body.x), FX_INT(m->body.y));   // the meso goes into the purse when it reaches you
    WorldDrop_Meso(meso);
    u8 play = AutoHunt_KillMode();             // manual kills: rarer loot; unattended auto-hunt: less (drops.h)
    Drops_SetPlay(play);
    Drops_OnKill(m->species, (u16)(Mob_DropPct(m->shiny, lucky) * (m->boss ? BOSS_DROP_PCT : 100) / 100));
    Heat_OnMobDeath(m);                                 // heat.h: Bolstering, Bursting
    if (m->boss || m->world)                   // (R3) a boss's own pieces: bad-luck protection
        Drops_BossPity(m->species);
    if (!m->add && !m->lured)                   // the Endless Barrow's Barrow Talismans (a boss's adds: none)
        Drops_Endless(m->species, m->boss || m->world);
    if (m->rot && (int)Rng_Range(100) < ROT_SPORE_PCT && RotSpore() != ITEM_NONE)
        Drops_Extra(m->species, RotSpore());
    Events_OnKill();                            // running events' drops (Pie vs Cake's slices; event.c)
    Festival_OnKill(m);                         // festival monsters / boss / Gauntlet score (festival.c)
    Drops_GearRoll(m->species, m->lv ? m->lv : gMobStats[m->species].level, m->boss);
    if (m->festBoss)            // (festivals with real gear) one sure piece of your band, its lines
        Drops_WorldBoss(m->species, gPlayer.level, ITEM_NONE);   // rolled as a world boss's (Enh_DropRoll boost 2)
    Drops_SetPlay(PLAY_ATTENDED);
    if (lucky || m->shiny) {
        s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y) - m->body.h / 2;
        Fx_Spawn(FX_SPARKLE, x, y, false);
        Fx_Spawn(FX_AURA_GOLD, x, y + m->body.h / 2 - 4, false);
    }
    if (lucky) {
        char b[48];
        snprintf(b, sizeof b, "Lucky! x%d meso, better loot", LUCKY_MESO_MULT);
        Ui_Toast(b, TC_GOLD);
    }
    if (m->boss && !m->world)
        Recall_OnKill(m->species);                      // a past battle won
    Quest_OnKill(m->species, m->boss && !m->world);     // (a world boss counts as one of its kind, not as a boss)
    if (m->boss && !m->world)                           // a boss that turned into another (becomes):
        for (int k = 0; k < BOSS_MAX; k++)              // its first face's boss goal counts it too
            if (sBoss[k].up && sBoss[k].slot == (s8)(m - gMobs) && gLevel.info &&
                gLevel.info->bosses[k].species != m->species)
                Quest_OnKill(gLevel.info->bosses[k].species, true);
    bool delve = gLevel.info && gLevel.info->dungeon != 0xFF;   // the field pays no standing; a delve does
    u32 rep = m->world ? REP_WORLDBOSS : m->boss ? (delve ? REP_DBOSS : REP_BOSS) : (delve ? REP_DUNGEON : REP_KILL);
    if (delve && Dungeon_Hard())                        // a Hard run: x1.5 standing
        rep = rep * DUNGEON_HARD_REP_PCT / 100;
    if (m->guard)                                       // one of the town's own: it costs standing
        Rep_Lose(Rep_Here(), REP_GUARD_KILL);
    else
        Rep_Add(Rep_Here(), rep);
    Errand_OnKill();                                    // a townsperson's favour
    if (m->world)
        WorldBoss_OnKill(m->world - 1);                 // today's kill, its guaranteed piece and the exclusive roll
    else if (m->festBoss)
        ;                                               // (festival.c took it above)
    else if (m->boss)
        Dungeon_OnBossKill();                           // dungeon bosses: rare drops, weekly clear
    if (!m->boss)                                       // boss arenas: kills toward the bosses
        for (int i = 0; i < BOSS_MAX; i++)
            if (sBoss[i].kills < 0xFFFF)
                sBoss[i].kills++;
    Daily_OnKill();
    Skill_OnKillScrap();                                // Tinkerers salvage scrap
    Skill_OnKill(FX_INT(m->body.x), FX_INT(m->body.y), m->boss);   // Soul Harvest / Corpse Explosion
    if (m->lured)
        Life_GiveTrapLoot(m->lured - 1);
    if (play != PLAY_MANUAL)                            // auto-hunt farms gear, not levels
        exp = exp * DROP_AUTO_EXP_PCT / 100;
    exp += Croft_RestedBonus(exp);                      // rested (Croft or town): double EXP while it lasts
    Player_AddExp(exp);
    ExpFeed_Gain(exp);                                  // "+X EXP", bottom right
    AutoHunt_OnKill(exp, meso, play == PLAY_MANUAL);
}

// a story boss, one with a line of its own to say (mobs.json boss_fight "intro"): a
// stun takes hold LORE_STUN_PCT % of the time, half as long, and then none does for LORE_STEADY; none in the middle of a blow, or
// while it casts what a stun couldn't break anyway (bossfight.c). Plain hits don't make it flinch either (Mob_Damage).
#define LORE_STUN_PCT 50
#define LORE_STEADY   (60 * 10)
bool Mob_IsLore(const Mob *m)
{
    const BossFightDef *bf = m->boss && !m->world ? Mob_BossFight(m->species) : NULL;
    return bf && bf->intro && *bf->intro;
}

void Mob_Steady(Mob *m, u16 held)       // held this long by a stun or a broken cast, then steady
{
    if (Mob_IsLore(m))
        m->steady = held + LORE_STEADY;
}

static void LoreStun(Mob *m, u16 ticks)
{
    bool open = !(m->state >= MS_WINDUP && m->state <= MS_ACTION) && !BossFight_Unshaken();
    if (!m->stun && !m->stagger) {                      // it resists: Staggered
        m->stagger = LORE_STAGGER + LORE_STAGGER_GAP;
        if (gTest.on)
            Log("test: staggered");
    }
    if (m->steady || !open)
        return;
    if (Rng_Range(100) >= LORE_STUN_PCT) {
        m->steady = 60 * 2;                             // (one roll in two seconds: many quick blows are no better than one)
        return;
    }
    m->stun = ticks / 2;
    Mob_Steady(m, m->stun);
    if (gTest.on)
        Log("test: stun held, %d ticks", m->stun);
}

// (elements) elemPm: what the blow's own element was worth here. `dealt` holds it already; a status that brings an
// element of its own to a plain blow is worth its own. Its time runs longer or shorter by the same.
static void ApplyStatus(Mob *m, const AttackSpec *atk, s32 dealt, s32 elemPm)
{
    if (atk->status == STATUS_NONE || (s32)Rng_Range(100) >= atk->statusChance)
        return;
    u8 own = Combat_StatusElem(atk->status);
    u16 ticks = atk->statusTicks;
    if (own) {
        if (!atk->element) {
            elemPm = Combat_ElemPm(m->species, BossLike(m), own);
            dealt = (s32)((s64)dealt * elemPm / 1000);
        }
        ticks = (u16)((u32)ticks * elemPm / 1000);
    }
    dealt = PctOf(dealt, 100 + gPlayer.stats.v[STAT_DOT_PCT]);   // gear: DoT Dmg (poison, bleed, burn, spores)
    switch (atk->status) {
    case STATUS_STUN:
        if (Mob_IsLore(m))
            LoreStun(m, atk->statusTicks);
        else
            m->stun = atk->statusTicks;
        break;
    case STATUS_BLIND:  m->blind = atk->statusTicks; m->blindPct = (u8)atk->statusPower; break;
    case STATUS_POISON: {
        s32 per = PctOf(dealt, atk->statusPower);
        if (per < 1) per = 1;
        if (per > m->poisonDmg || !m->poison) m->poisonDmg = per;
        m->poison = Pw_DotTicks(ticks);
        break;
    }
    case STATUS_EXPOSE: m->expose = atk->statusTicks; break;
    case STATUS_BLEED:
    case STATUS_BURN: {                           // power % of the hit a second (the stronger one stays)
        s32 per = PctOf(dealt, atk->statusPower);
        if (per < 1) per = 1;
        bool bl = atk->status == STATUS_BLEED;
        s32 *dmg = bl ? &m->bleedDmg : &m->burnDmg;
        u16 *left = bl ? &m->bleed : &m->burn;
        if (per > *dmg || !*left) *dmg = per;
        *left = Pw_DotTicks(ticks);
        break;
    }
    case STATUS_CHILL:  m->chill = ticks; break;
    case STATUS_SHOCK:  m->shock = ticks; break;
    case STATUS_HOLD:   m->hold = ticks; break;
    case STATUS_SLOW:   m->slow = ticks; break;
    case STATUS_SPORE: {                          // power = stacks added; each rots 4 % of the hit a second
        int add = atk->statusPower > 0 ? atk->statusPower : 1;
        m->spores = (u8)(m->spores + add > SPORE_MAX ? SPORE_MAX : m->spores + add);
        s32 per = dealt * 4 / 100;
        if (per < 1) per = 1;
        if (per > m->sporeDmg || !m->sporeTicks) m->sporeDmg = per;
        m->sporeTicks = ticks;
        break;
    }
    case STATUS_TAUNT:
        m->aggro = atk->statusTicks;
        m->timer = 0;
        break;
    }
}

// ------------------------------------------------------------------ gear powers that reach a second foe
#define LEAP_PX    100          // Chain Lightning: the nearest other foe this close
#define LEAP_GAP   20           // ... at most once in so many frames (a crowd hit by one swing)
#define SPREAD_PX  70           // Wildfire
static bool PowerFoe(const Mob *m) { return m->state < MS_DIE && !Mob_Gone(m) && !m->totem && !m->dummy && !m->world && !m->festBoss; }

static void Splash(Mob *m, s32 d, u8 style)
{
    if (d < 1)
        d = 1;
    m->hp -= d;
    m->aggro = m->aggro > AGGRO_TICKS ? m->aggro : AGGRO_TICKS;
    Dps_Add(d);
    DmgNum_SpawnFrom(DMG_SRC_MOB(m - gMobs), FX_INT(m->body.x), Body_DrawFeet(&m->body) - m->body.h - 8, d, style);
    if (m->hp <= 0)
        Kill(m);
}

static u32 sLeapAt;
static void ChainLeap(int from, s32 dmg)
{
    if (sLeapAt && sMobFrame - sLeapAt < LEAP_GAP)
        return;
    int best = -1;
    s32 bd = LEAP_PX + 1, x = FX_INT(gMobs[from].body.x), y = FX_INT(gMobs[from].body.y);
    for (int i = 0; i < (int)gMobCount; i++) {
        const Mob *m = &gMobs[i];
        s32 d = abs_s32(FX_INT(m->body.x) - x) + abs_s32(FX_INT(m->body.y) - y);
        if (i != from && PowerFoe(m) && d < bd)
            bd = d, best = i;
    }
    if (best < 0)
        return;
    sLeapAt = sMobFrame ? sMobFrame : 1;
    Fx_Spawn(FX_SK_BOLT, FX_INT(gMobs[best].body.x), FX_INT(gMobs[best].body.y) - gMobs[best].body.h / 2, false);
    Splash(&gMobs[best], dmg, DMG_NORMAL);
}

static void Wildfire(const Mob *dead, s32 per)
{
    for (int i = 0; i < (int)gMobCount; i++) {
        Mob *m = &gMobs[i];
        if (m == dead || !PowerFoe(m) || abs_s32(m->body.x - dead->body.x) > FX_FROM(SPREAD_PX) ||
            abs_s32(m->body.y - dead->body.y) > FX_FROM(40))
            continue;
        if (per > m->burnDmg || !m->burn)
            m->burnDmg = per;
        u16 t = Pw_DotTicks((u16)(gPw[PWX_WILDFIRE] * 60));
        if (t > m->burn)
            m->burn = t;
        Fx_Spawn(FX_SK_FLAME, FX_INT(m->body.x), FX_INT(m->body.y), false);
    }
}

// Thorned Hide: a share of a plain swing back at what struck the hero
static void Thorns(Mob *m)
{
    if (!gPw[PWX_THORNS] || !PowerFoe(m))
        return;
    AttackSpec a = { .skillPct = gPw[PWX_THORNS], .action = 0xFF, .hits = 1, .magic = gClasses[gPlayer.classId].magic };
    HitResult hr = Combat_PlayerHitsMob(&gPlayer.stats, gPlayer.level, Player_WeaponType(), &a, Mob_StatsAt(m->species, m->lv, m->boss), Pw_ElemPm(m->species, BossLike(m), ELEM_NONE));
    if (!hr.miss)
        Splash(m, hr.damage, DMG_NORMAL);
}

static bool sLastLanded, sLastCrit;             // the last Mobs_ApplyHit (the Bite's chomp)
bool Mobs_LastHitLanded(void) { return sLastLanded; }
bool Mobs_LastHitCrit(void) { return sLastCrit; }

s32 Mobs_ApplyHit(int i, const AttackSpec *atk, s8 dir)
{
    Mob *m = &gMobs[i];
    sLastLanded = sLastCrit = false;
    if (m->state >= MS_DIE || Mob_Gone(m))
        return 0;
    s32 numY = Body_DrawFeet(&m->body) - m->body.h - 8;
    if ((m->world || m->festBoss) && AutoHunt_Driving()) {               // auto-hunt's blows don't land on a world boss
        DmgNum_SpawnFrom(DMG_SRC_MOB(m - gMobs), FX_INT(m->body.x), numY, 0, DMG_MISS);
        return 0;
    }
    if (atk->hitFx != FX_NONE)                // status marks (taunt/blind) float above the head
        Fx_Spawn(atk->hitFx, FX_INT(m->body.x),
                 FX_INT(m->body.y) - (atk->skillPct <= 0 ? m->body.h + 8 : m->body.h / 2), dir < 0);
    if (atk->skillPct <= 0) {                 // status-only (taunt, blind)
        ApplyStatus(m, atk, 0, 1000);
        if (atk->status != STATUS_TAUNT)
            m->aggro = AGGRO_TICKS;
        return 0;
    }
    if (m->totem) {                           // a boss's totem: one point a landed blow, nothing else
        HitResult hr = Combat_PlayerHitsMob(&gPlayer.stats, gPlayer.level, Player_WeaponType(),
                                            atk, Mob_StatsAt(m->species, m->lv, false), 1000);
        if (hr.miss || Ailment_Miss()) {
            DmgNum_SpawnFrom(DMG_SRC_MOB(m - gMobs), FX_INT(m->body.x), numY, 0, DMG_MISS);
            return 0;
        }
        DmgNum_SpawnFrom(DMG_SRC_MOB(m - gMobs), FX_INT(m->body.x), numY, 1, DMG_NORMAL);
        sLastLanded = true;
        Squash(m, SQ_HIT, 10);
        Fx_Spawn(FX_HIT, FX_INT(m->body.x), numY + 8, dir < 0);
        if (--m->hp <= 0)
            Kill(m);
        else
            Sfx_MobHit(m->species, (u8)i, false);
        MobBar_OnHit(i);
        return 1;
    }
    s32 total = 0;
    bool anyHit = false, anyCrit = false;
    int lines = atk->hits ? atk->hits : 1;
    bool exploited = atk->exploit && Mob_HasStatus(m, atk->exploit);   // rotations: the setup's debuff
    s32 exploitPct = exploited ? atk->exploitPct * (atk->exploit == STATUS_SPORE ? m->spores : 1) : 0;
    if (exploited && ((atk->exploit == STATUS_STUN && !m->stun) || (atk->exploit == STATUS_HOLD && !m->stun && !m->hold)))
        exploitPct /= 2;                                // only Staggered (LoreStun): half of it
    const s32 slay = Ach_SlayDmgPct(m->species) + Pw_HitPct(m, Mob_MaxHp(m), dir);  // + the powers worn
    const s32 elemPm = atk->noKill ? 1000 : Pw_ElemPm(m->species, BossLike(m), atk->element);  // weak / resisted
    const u8 sign = elemPm > 1000 ? DMG_WEAK : elemPm < 1000 ? DMG_RESIST : 0;
    for (int h = 0; h < lines && m->state < MS_DIE; h++) {
        HitResult hr = Combat_PlayerHitsMob(&gPlayer.stats, gPlayer.level, Player_WeaponType(),
                                            atk, Mob_StatsAt(m->species, m->lv, m->boss), elemPm);
        s32 y = numY;                         // DmgNum stacks multi-hit numbers itself
        if (!hr.miss && Ailment_Miss())       // the hero is blinded (ailment.h): a third go wide
            hr.miss = true;
        if (hr.miss) {
            DmgNum_SpawnFrom(DMG_SRC_MOB(m - gMobs), FX_INT(m->body.x), y, 0, DMG_MISS);
            continue;
        }
        anyHit = true;
        anyCrit |= hr.crit;
        if (exploited)
            hr.damage = PctOf(hr.damage, 100 + exploitPct);
        if (m->shock)                                    // shocked: every hit lands harder
            hr.damage = PctOf(hr.damage, 100 + SHOCK_PCT);
        // slayer feats against its kind / family
        if (slay)
            hr.damage = PctOf(hr.damage, 100 + slay);
        if (atk->bossCapPct && m->boss) {   // a map-wide ultimate: a boss takes a capped chunk
            s32 cap = PctOf(Mob_MaxHp(m), atk->bossCapPct) / lines;
            if (hr.damage > cap)
                hr.damage = cap > 1 ? cap : 1;
        }
        if (m->boss && BossFight_Warded(i))             // its totems stand: half
            hr.damage = hr.damage > 1 ? hr.damage / 2 : 1;
        if (atk->noKill && hr.damage >= m->hp)          // a pet's strike: the kill stays the hero's
            hr.damage = m->hp > 1 ? m->hp - 1 : 0;
        DmgNum_SpawnFrom(DMG_SRC_MOB(m - gMobs), FX_INT(m->body.x), y, hr.damage, (hr.crit ? DMG_CRIT : DMG_NORMAL) | sign);
        m->hp -= hr.damage;
        total += hr.damage;
        Recall_OnHit(m);
        Dps_Add(hr.damage);                             // the damage meter
        ThreatAdd(i, hr.damage);                        // by whom
        if (m->hp <= 0)
            Kill(m);
    }
    sLastLanded = anyHit;
    sLastCrit = anyCrit;
    if (anyHit && sHitSrc < 0 && !atk->noKill)          // the hero's own hit: the weapon skill
        WeaponSkill_OnHit(m->lv);
    if (anyCrit && sHitSrc < 0 && !atk->noKill)         // the hero's own crit: Bloodthirst
        Skill_OnHeroCrit();
    if (exploited && atk->consume) {                     // a payoff that uses the debuff up
        if (atk->exploit == STATUS_SPORE) { m->spores = 0; m->sporeTicks = 0; }
        else if (atk->exploit == STATUS_BLEED) m->bleed = 0;
        else if (atk->exploit == STATUS_BURN) m->burn = 0;
        else if (atk->exploit == STATUS_CHILL) m->chill = 0;
        else if (atk->exploit == STATUS_SHOCK) m->shock = 0;
        else if (atk->exploit == STATUS_POISON) m->poison = 0;      // (Doom said it did)
        else if (atk->exploit == STATUS_EXPOSE) m->expose = 0;
    }
    m->aggro = m->aggro > AGGRO_TICKS ? m->aggro : AGGRO_TICKS;
    // a skill (not the plain swing: action 0xFF, one line, the plain hit mark) breaks a boss's big cast
    if (anyHit && m->boss && !(atk->action == 0xFF && lines == 1 && atk->hitFx == FX_HIT && atk->skillPct <= 100))
        BossFight_OnSkillHit(i);
    if (anyCrit && gPw[PWX_CHAIN] && !atk->noKill)
        ChainLeap(i, total * gPw[PWX_CHAIN] / 100);
    MobBar_OnHit(i);
    if (anyHit && m->state < MS_DIE)       // a killing blow plays the death cry only (Kill)
        Sfx_MobHit(m->species, (u8)i, anyCrit);
    if (m->state >= MS_DIE)
        return total;
    if (anyHit) {
        ApplyStatus(m, atk, total, elemPm);
        if (!atk->noKill)
            Pw_OnHit(m, total, anyCrit);                // gear powers: poison, burn, shock, chill, bleed
        Squash(m, SQ_HIT, 10);
        Feel_Hitstop(anyCrit ? 5 : 3);
        bool armoured = m->boss && m->state >= MS_WINDUP && m->state <= MS_RECOVER;
        // (mobs "feel lifeless", "don't hit very hard") a plain mob is staggered (knocked back,
        // its wind-up broken) at most once every MOB_POISE ticks: between, a hit is a flinch (the squash above) and
        // it keeps coming. A walker under steady fire used to sit in MS_HIT and never swing back. Committed to a
        // lunge / dash / leap, it doesn't stop either. Crits still stagger.
        if (!m->boss && !Mob_IsFlier(m) && !m->stun &&
            ((m->poise && !anyCrit) || m->state == MS_ACTION))
            armoured = true;
        if (Mob_IsLore(m) || (m->boss && BossFight_Planted(i)))   // nor a story boss, nor one that has committed to its blow
            armoured = true;
        if (m->dummy)                                   // the training dummy doesn't budge
            armoured = true;
        if (m->state == MS_WINDUP && !m->boss && !armoured)   // interrupted: it tries again sooner
            m->atkCd = Mob_IsFlier(m) ? Fly(m)->swoopCd / 2 : Kit(m)[m->atk].cooldown / 2;
        if (!m->stun && !armoured) {
            if (!m->boss)
                m->poise = MOB_POISE;
            m->state = MS_HIT;
            m->timer = HIT_STUN;
            m->dir = -dir;                    // turn to face the attacker
            m->body.vx = dir * KNOCK_VX;
            if (Mob_IsFlier(m))
                m->body.vy = FX(0.6);         // knocked back (and a little down) in the air
            m->anim = 0xFF;
            SetAnim(m, ANIM_HIT);
        }
    }
    return total;
}

int Mobs_HitBox(s32 l, s32 t, s32 r, s32 b, s32 fromX, const AttackSpec *atk, s8 dir, int maxTargets, s32 *dmgOut)
{
    int hits = 0;
    s32 dmg = 0;
    u64 done = 0;                           // mobs already hit by this attack
    _Static_assert(MAX_MOBS <= 64, "hit mask too small");
    while (hits < maxTargets) {
        int best = -1;
        s32 bestD = 0x7FFFFFFF;
        for (u32 i = 0; i < gMobCount; i++) {
            Mob *m = &gMobs[i];
            if ((done & (1ULL << i)) || m->state >= MS_DIE || !HurtOverlaps(m, l, t, r, b))
                continue;
            if (atk->groundOnly && gMobStats[m->species].flier)
                continue;                   // a charge along the ground passes under fliers
            s32 d = abs_s32(FX_INT(m->body.x) - fromX);
            if (d < bestD) { bestD = d; best = i; }
        }
        if (best < 0)
            break;
        done |= 1ULL << best;
        hits++;
        dmg += Mobs_ApplyHit(best, atk, dir);
    }
    if (dmgOut)
        *dmgOut = dmg;
    return hits;
}

int Mobs_NearestInBox(s32 l, s32 t, s32 r, s32 b, s32 fromX, bool groundOnly)
{
    int best = -1;
    s32 bestD = 0x7FFFFFFF;
    for (u32 i = 0; i < gMobCount; i++) {           // (Mobs_HitBox's first pick)
        Mob *m = &gMobs[i];
        if (m->state >= MS_DIE || !HurtOverlaps(m, l, t, r, b) || (groundOnly && gMobStats[m->species].flier))
            continue;
        s32 d = abs_s32(FX_INT(m->body.x) - fromX);
        if (d < bestD) { bestD = d; best = (int)i; }
    }
    return best;
}

int Mobs_PickInBox(s32 l, s32 t, s32 r, s32 b, s32 fromX, bool groundOnly, int max, s8 *out)
{
    int n = 0;
    u64 done = 0;                                   // (Mobs_HitBox's picks, in its order: nearest fromX first)
    while (n < max) {
        int best = -1;
        s32 bestD = 0x7FFFFFFF;
        for (u32 i = 0; i < gMobCount; i++) {
            Mob *m = &gMobs[i];
            if ((done & (1ULL << i)) || m->state >= MS_DIE || !HurtOverlaps(m, l, t, r, b) ||
                (groundOnly && gMobStats[m->species].flier))
                continue;
            s32 d = abs_s32(FX_INT(m->body.x) - fromX);
            if (d < bestD) { bestD = d; best = (int)i; }
        }
        if (best < 0)
            break;
        done |= 1ULL << best;
        out[n++] = (s8)best;
    }
    return n;
}

int Mobs_CountInBox(s32 l, s32 t, s32 r, s32 b)
{
    int n = 0;
    for (u32 i = 0; i < gMobCount; i++)
        if (gMobs[i].state < MS_DIE && HurtOverlaps(&gMobs[i], l, t, r, b))
            n++;
    return n;
}

int Mobs_CountCalmInBox(s32 l, s32 t, s32 r, s32 b)
{
    int n = 0;
    for (u32 i = 0; i < gMobCount; i++)
        if (gMobs[i].state < MS_DIE && !gMobs[i].aggro && HurtOverlaps(&gMobs[i], l, t, r, b))
            n++;
    return n;
}

// Nets (the Beginner's first quest): the nearest living monster within reach of (x, y); *weak = it is at or
// under NET_HP_PCT % of its HP (bosses never are). -1 = nothing in reach.
int Mobs_NetTarget(s32 x, s32 y, bool *weak)
{
    int best = -1;
    s32 bestD = 0x7FFFFFFF;
    for (u32 i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        if (m->state >= MS_DIE)
            continue;
        s32 dx = abs_s32(FX_INT(m->body.x) - x), dy = abs_s32(FX_INT(m->body.y) - y);
        if (dx > NET_REACH_X || dy > NET_REACH_Y + (Mob_IsFlier(m) ? MOB_FLY_HURT_PAD : 0))
            continue;
        if (dx + dy < bestD) { bestD = dx + dy; best = (int)i; }
    }
    if (best >= 0)
        *weak = !gMobs[best].boss && (s64)gMobs[best].hp * 100 <= (s64)Mob_MaxHp(&gMobs[best]) * NET_HP_PCT;
    return best;
}

void Mobs_Capture(int i)
{
    Mob *m = &gMobs[i];
    s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y) - m->body.h / 2;
    m->state = MS_DIE;                                  // gone into the net: no loot, it comes back as usual
    m->anim = 0xFF;
    m->stun = m->blind = m->poison = m->expose = 0;
    ClearSubclassStatus(m);
    SetAnim(m, ANIM_DIE);
    m->timer = 0;
    Fx_Spawn(FX_SPARKLE, x, y, false);
    Fx_Spawn(m->shiny ? FX_AURA_GOLD : FX_AURA_GREEN, x, y + m->body.h / 2 - 4, false);
    Feel_Hitstop(6);
    char b[56];
    snprintf(b, sizeof b, "Netted %s%s!", m->shiny ? "a shiny " : "", gMobNames[m->species]);
    Ui_Toast(b, TC_GOLD);
    u32 exp, meso;
    Mob_Reward(m->species, m->lv, false, m->shiny, false, &exp, &meso);
    Bestiary_MarkSeen(m->species);
    Quest_OnCapture(m->species, m->shiny);
    Daily_On(DAILY_NET);
    Player_AddExp(exp);                                 // a live catch is worth what a kill is, in EXP
    ExpFeed_Gain(exp);
}

// (the Wyrmbinder Net) one boss species only, measured to the edge of
// its body (the Black Dragon is wider than a net's reach), weak at the nets' own threshold
int Mobs_BindTarget(s32 x, s32 y, MobId species, bool *weak)
{
    int best = -1;
    s32 bestD = 0x7FFFFFFF;
    for (u32 i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        if (m->state >= MS_DIE || m->species != species)
            continue;
        s32 dx = abs_s32(FX_INT(m->body.x) - x) - m->body.halfW, dy = abs_s32(FX_INT(m->body.y) - m->body.h / 2 - y);
        if (dx < 0)
            dx = 0;
        if (dx > NET_REACH_X || dy > NET_REACH_Y + m->body.h / 2 + (Mob_IsFlier(m) ? MOB_FLY_HURT_PAD : 0))
            continue;
        if (dx + dy < bestD) { bestD = dx + dy; best = (int)i; }
    }
    if (best >= 0)
        *weak = (s64)gMobs[best].hp * 100 <= (s64)Mob_MaxHp(&gMobs[best]) * NET_HP_PCT;
    return best;
}

// Held alive: the kill's banner and its boss goal, a boss's EXP and standing; no loot, no head, no trophy, no capture
// goal (it isn't a pet: Ilse takes it down into the deep pit)
void Mobs_Bind(int i)
{
    Mob *m = &gMobs[i];
    s32 x = FX_INT(m->body.x), y = FX_INT(m->body.y) - m->body.h / 2;
    for (u32 j = 0; j < gMobCount; j++) {               // its adds break and run, as at a kill
        Mob *a = &gMobs[j];
        if (a->add && a->state < MS_DIE) {
            a->state = MS_DIE;
            a->anim = 0xFF;
            a->stun = a->blind = a->poison = 0;
            SetAnim(a, ANIM_DIE);
            a->timer = 0;
        }
    }
    m->state = MS_DIE;
    m->anim = 0xFF;
    m->stun = m->blind = m->poison = m->expose = 0;
    ClearSubclassStatus(m);
    SetAnim(m, ANIM_DIE);
    m->timer = 0;
    if (m->body.vy < 0)
        m->body.vy = 0;
    Fx_Spawn(FX_SPARKLE, x, y, false);
    Fx_Spawn(FX_AURA_GOLD, x, y + m->body.h / 2 - 4, false);
    Feel_Hitstop(16);
    Feel_Shake(6, 40);
    char b[56];
    snprintf(b, sizeof b, "Netted %s!", Mob_Name(m));
    Ui_ToastFor(b, TC_GOLD, 60 * 3);
    u32 exp, meso;
    Mob_Reward(m->species, m->lv, true, false, false, &exp, &meso);
    Bestiary_MarkSeen(m->species);
    Bestiary_MarkKnown(m->species);
    Quest_OnKill(m->species, true);                     // its boss goal (and the boss scene, if the quest has one)
    Rep_Add(Rep_Here(), REP_BOSS);
    Player_AddExp(exp);
    ExpFeed_Gain(exp);
    Save_RequestSoon();
}

int Mobs_FindNearest(s32 x, s32 y)
{
    int best = -1;
    s32 bestD = 0x7FFFFFFF;
    for (u32 i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        if (m->state >= MS_DIE)
            continue;
        s32 d = abs_s32(FX_INT(m->body.x) - x) + 2 * abs_s32(FX_INT(m->body.y) - y);
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

// a 128x128 monster (the Abomination, STORY.md 6): four 64x64 quarters moving as one, its own OAM
// entry for the top-left and OAM_BIGMOB_FIRST..+2 for the rest. The packer stores each frame as the four quarters'
// tiles in turn (TL, TR, BL, BR; tools/pack_assets.py). One at a time on a map; no squash or draw scale.
#define BIG_QUARTER_BYTES (64 * 64 / 2)
// The other quarters take the last monster slots when the map leaves them free (so the whole of it draws under
// the hero, like every monster), else OAM_BIGMOB_FIRST..+2.
static void DrawBig(int id, int extra, const MobGfx *g, u8 frame, bool flip, s32 sx, s32 sy, u8 pal)
{
    if (frame >= g->hdr.frameCount)
        frame = 0;
    for (int q = 0; q < 4; q++) {
        int oid = q == 0 ? id : extra + q - 1;
        s32 qx = (q & 1) * 64, qy = (q >> 1) * 64;
        if (flip)
            qx = 64 - qx;                           // mirrored: the right quarters draw on the left
        s32 x = sx + qx, y = sy + qy;
        bool vis = x > -64 && x < SCREEN_WIDTH && y > -64 && y < SCREEN_HEIGHT;
        oamSet(&oamMain, oid, vis ? x : 0, vis ? y : 0, SPRITE_PRIO_WORLD, pal, SpriteSize_64x64,   // (a quarter = a chunk)
               SpriteColorFormat_16Color, Gfx_MobStream(oid, g, frame, (u8)q, SpriteSize_64x64, vis), -1, false, !vis, flip,
               false, false);
    }
}

// The sprites: a monster keeps its sprite while it's on screen; one coming on takes a free one (the
// nearest to the hero first when they run out); the rest are hidden
static s8 sOamOf[MAX_MOBS];             // the sprite (0..MOB_OAMS-1) of each monster, -1 none
static s8 sOwner[MOB_OAMS];             // the monster of each sprite, -1 none
static bool sOamInit;

static bool OnScreen(u32 i)
{
    const Mob *m = &gMobs[i];
    const MobGfx *g = Gfx_Mob(m->species);
    s32 sx, sy, ox = m->dir > 0 ? g->hdr.w - g->hdr.originX : g->hdr.originX;
    return Gfx_ToScreen(FX_INT(m->body.x) - ox, Body_DrawFeet(&m->body) - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
}

static void AssignSprites(void)
{
    if (!sOamInit) {
        sOamInit = true;
        memset(sOamOf, -1, sizeof sOamOf);
        memset(sOwner, -1, sizeof sOwner);
    }
    bool want[MAX_MOBS];
    // a scene where a boss will stand alone: the field's own monsters don't wander through it
    bool arena = Scene_Alone();                         // nor through any other story scene
    for (int k = 0; k < BOSS_MAX && Scene_Active() && gLevel.info; k++) {
        const BossDef *d = &gLevel.info->bosses[k];
        arena |= d->species != MOB_NONE && d->spawn == BOSS_QUEST && (d->arg & BOSSQ_ALONE);
    }
    for (u32 i = 0; i < MAX_MOBS; i++) {
        want[i] = !(arena && !gMobs[i].boss && !gMobs[i].staged && !gMobs[i].world && !Tower_Thawed(gMobs[i].species)) && i < gMobCount && gMobs[i].state != MS_DEAD && !Mob_Gone(&gMobs[i]) && !SpellFx_Hides((int)i) && OnScreen(i);
        if (!want[i] && sOamOf[i] >= 0) {
            sOwner[(int)sOamOf[i]] = -1;
            sOamOf[i] = -1;
        }
    }
    for (int o = 0; o < MOB_OAMS; o++)          // (a slot whose monster went away: a map change)
        if (sOwner[o] >= 0 && sOamOf[(int)sOwner[o]] != o)
            sOwner[o] = -1;
    s32 px = FX_INT(gPlayer.body.x);
    for (;;) {                                  // the newcomers, nearest first
        int best = -1;
        s32 bd = 0x7FFFFFFF;
        for (u32 i = 0; i < MAX_MOBS; i++)
            if (want[i] && sOamOf[i] < 0) {
                s32 d = FX_INT(gMobs[i].body.x) - px;
                d = d < 0 ? -d : d;
                if (gMobs[i].boss)
                    d = -1;
                if (d < bd) {
                    bd = d;
                    best = (int)i;
                }
            }
        if (best < 0)
            break;
        int o = 0;
        while (o < MOB_OAMS && sOwner[o] >= 0)
            o++;
        if (o == MOB_OAMS)
            break;
        sOwner[o] = (s8)best;
        sOamOf[best] = (s8)o;
    }
}

int Mobs_OamOf(int i) { return i >= 0 && i < MAX_MOBS && sOamInit && sOamOf[i] >= 0 ? OAM_MOB_FIRST + sOamOf[i] : -1; }

void Mobs_Draw(void)
{
    bool big = false;
    int squashed = 0;
    struct { int id; const MobGfx *g; u8 frame; bool flip; s32 sx, sy; u8 pal; } b = { 0 };
    AssignSprites();
    for (int o = 0; o < MOB_OAMS; o++) {
        int id = OAM_MOB_FIRST + o;
        int i = sOwner[o];
        if (i < 0) {
            Gfx_Hide(id);
            continue;
        }
        const Mob *m = &gMobs[i];
        const MobGfx *g = Gfx_Mob(m->species);
        u8 anim = m->anim, step = m->animStep;
        TellPose(m, &anim, &step);
        u8 frame = g->seq[g->hdr.anims[anim].first + step];
        bool flip = m->dir > 0;             // source art faces left
        s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;
        s32 sx, sy, mx = 0, my = 0;
        Gfx_Shift(g, frame, flip, &mx, &my);
        bool vis = Gfx_ToScreen(FX_INT(m->body.x) - ox + mx, Body_DrawFeet(&m->body) - g->hdr.originY + my, g->hdr.w, g->hdr.h, &sx, &sy);
        u8 pal = m->shiny ? Gfx_ShinyPal(m->species) : m->rot ? Gfx_RotPal(m->species) : Gfx_MobPal(m->species);
        if (pal == 0xFF)
            pal = Gfx_MobPal(m->species);
        if (m->state == MS_WINDUP && m->timer < 16)
            sx += (m->timer & 2) ? 1 : -1;              // trembles just before it acts
        else if (CastTrembles(m))
            sx += (gMobShinyTick & 4) ? 1 : 0;          // one held pose for a whole cast: it shakes with it
        else if (m->boss && g->hdr.w == 128 && BossFight_Planted(i) && !HasCastPose(m))
            sx += (gMobShinyTick & 4) ? 1 : 0;
        if (g->hdr.w == 128 && !big) {              // drawn after the loop (it may use the last slots)
            big = true;
            b.id = id; b.g = g; b.frame = frame; b.flip = flip; b.sx = sx; b.sy = sy; b.pal = pal;
            continue;
        }
        s32 scx = 256, scy = 256;
        // a squashed sprite costs the
        // hardware 266 of a scanline's sprite cycles (double-size affine) against 64 plain, and past the line's budget
        // the sprites later in OAM lose those lines: at most four squash at once, the rest draw plain
        if (m->squash && vis && (m->boss || (!Gfx_LineTight() && squashed++ < 4)))
            Feel_SquashScale((SquashKind)m->squashKind, m->squash, m->squashTotal, &scx, &scy);
        s32 ds = gMobStats[m->species].drawScale;     // a big boss: the Leviathan, the hunt's dragons
        if (ds > 256) {
            scx = scx * ds >> 8;
            scy = scy * ds >> 8;
        }
        if ((m->world || m->festBoss)) {                                 // a world boss: 1.75x, never past the 2x box
            scx = scx * WB_DRAW_SCALE >> 8;
            scy = scy * WB_DRAW_SCALE >> 8;
            scx = scx > 512 ? 512 : scx;
            scy = scy > 512 ? 512 : scy;
        }
        sx += mx * (scx - 256) / 256;                   // (a stretched one: its shift stretched too)
        sy += my * (scy - 256) / 256;
        Feel_OamLeaning(id, FEEL_AFFINE_MOB + o, sx, sy, SPRITE_PRIO_WORLD, pal, g->size, SpriteColorFormat_16Color,
                        Gfx_MobFrameIf(id, m->species, frame, vis), g->hdr.w, g->hdr.h, flip, !vis, scx, scy, i == sLeanMob ? -m->dir * sLean : 0);
    }
    // the last three sprites, if free. The 5th NPC and on stand in the last ones (npc.c NpcOam): below theirs, or
    // an NPC took a quarter of the boss (Barrier's Edge: the gate, Fergus and the world boss)
    int npcs = Npc_Count(), last = (npcs <= OAM_NPC_CUE - OAM_NPC_FIRST ? OAM_MOB_LAST : npcs <= 8 ? OAM_NPC_EXTRA - 1 : OAM_NPC_EXTRA2 - 1) - OAM_MOB_FIRST;
    bool top = sOwner[last] < 0 && sOwner[last - 1] < 0 && sOwner[last - 2] < 0;
    if (big)
        DrawBig(b.id, top ? OAM_MOB_FIRST + last - 2 : OAM_BIGMOB_FIRST, b.g, b.frame, b.flip, b.sx, b.sy, b.pal);
    if (!big || top)
        for (int q = 0; q < 3; q++)
            Gfx_Hide(OAM_BIGMOB_FIRST + q);
}
