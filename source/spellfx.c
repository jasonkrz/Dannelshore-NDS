#include "spellfx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "physics.h"
#include "feel.h"
#include "gfx.h"
#include "level.h"
#include "log.h"
#include "mob.h"
#include "player.h"
#include "fixed.h"
#include "sfx.h"
#include "gen/assets.h"
#include "gen/spell_cells.h"                    // SC_*: first cell and count of each picture

#define CELLS_MAX  32

typedef struct {
    s32 x, y, vx, vy;                           // 24.8, the cell's middle and its bottom
    s32 floorY;                                 // world y it lands on (0: it doesn't)
    u8 first, n, per;                           // cells first..first+n-1, `per` frames each; the last one stays
    u8 landFirst, landN;
    s8 ay;                                      // 24.8 a frame
    u8 delay, life;                             // frames before it shows; frames it lasts (after landing: landN * 4)
    u8 t;
    bool on, flip, loop, shake, front;          // front: over everybody (what falls), else behind the hero
} Piece;
static Piece sP[SPELL_PIECES];
static u8 *sBuf;                                // its file
static u8 sCells, sPal[2] = { 0xFF, 0xFF };
static s8 sSheet = -1;                          // the sheet up (SPELL_*), -1 none
static int sBossId = -1;
static u16 sPlant;

bool SpellFx_On(void) { return sSheet >= 0; }

// what a boss's field leaves free, all behind the hero and in front of the folk: monster sprites past the field's own (the boon
// icons take the ones after), the loot room's chest, a board's garland, quest marks 3-6, the 4th road. SpellFx_Draw comes last in
// the frame, and only touches a sprite while a piece has it
static bool sShown[SPELL_PIECES];
#define MOB_SPARE 7
static int Oam(int k)
{
    static const u8 kOam[SPELL_PIECES] = { OAM_MOB_FIRST + MOB_SPARE, OAM_MOB_FIRST + MOB_SPARE + 1, OAM_MOB_FIRST + MOB_SPARE + 2,
        OAM_MOB_FIRST + MOB_SPARE + 3, OAM_GADGET_FIRST, OAM_GADGET_LAST, OAM_MARK_MORE, OAM_MARK_MORE + 1, OAM_MARK_MORE + 2,
        OAM_MARK_MORE + 3, OAM_PORTAL_4 };
    return kOam[k];
}

static void Hide(int k)
{
    if (sShown[k])
        Gfx_Hide(Oam(k));
    sShown[k] = false;
}

static void Drop(void)
{
    if (sBuf) {
        free(sBuf);
        sBuf = NULL;
        Gfx_StreamForget();
    }
    for (int k = 0; k < 2; k++)
        if (sPal[k] != 0xFF) {
            Pal_Free(sPal[k]);
            sPal[k] = 0xFF;
        }
    if (sSheet >= 0)
        for (int k = 0; k < SPELL_PIECES; k++)
            Hide(k);
    memset(sP, 0, sizeof sP);
    sSheet = -1;
    sCells = 0;
    sPlant = 0;
}

void SpellFx_Clear(void) { Drop(); sBossId = -1; }

// "SPL1", cells, palettes, 0, 0; a palette number a cell (CELLS_MAX of them); 2 x 16 colours; then the cells as a MOB2 file has its
// frames (gfx.c Gfx_Unsparse): u16 offsets / 4, and only the tiles with something in them. It stays in main memory (15-25 KB) and
// each piece's cell goes to sprite memory as it shows: all of a mage's 26 cells there left no room for the ground warnings
#define HEAD (8 + CELLS_MAX + 64)
static bool Open(int sheet)
{
    char path[24];
    snprintf(path, sizeof path, "fx/spell/%d.bin", sheet);
    u32 size = 0;
    sBuf = Asset_Load(path, &size);
    if (!sBuf || size < HEAD || memcmp(sBuf, "SPL1", 4) || sBuf[4] > CELLS_MAX) {
        Log("spellfx: %s not loaded", path);
        return false;
    }
    sCells = sBuf[4];
    for (int k = 0; k < sBuf[5] && k < 2; k++) {
        if ((sPal[k] = Pal_Alloc()) == 0xFF)
            return false;
        const u16 *c = (const u16 *)(sBuf + 8 + CELLS_MAX + k * 32);
        for (int i = 0; i < 16; i++)
            SPRITE_PALETTE[sPal[k] * 16 + i] = c[i];
    }
    return true;
}

int SpellFx_Of(MobId species)
{
    static const u16 kWho[] = { MOB_COUNCIL_GOLEM, MOB_COUNCIL_CHAMPION, MOB_COUNCIL_DRUID, MOB_COUNCIL_WIZARD, MOB_ARCHDRUID_BOSS };
    for (u32 i = 0; i < sizeof kWho / sizeof *kWho; i++)
        if (species == kWho[i])
            return (int)i;
    return -1;
}

void SpellFx_Boss(int mob)
{
    static s8 sFailed = -1;                     // (no room for it: not asked for again this fight)
    int want = mob >= 0 && gMobCount <= MOB_SPARE ? SpellFx_Of(gMobs[mob].species) : -1;
    sBossId = want >= 0 ? mob : -1;
    if (want < 0)
        sFailed = -1;                           // the fight is over: the next one may try again
    if (want != sSheet && !(want >= 0 && want == sFailed)) {
        Drop();
        sFailed = -1;
        if (want >= 0) {
            sSheet = (s8)want;
            if (!Open(want)) {
                Drop();
                sFailed = (s8)want;
            }
        }
    }
}

// ------------------------------------------------------------------ pieces

static Piece *New(int cell, int n, int per, s32 x, s32 y, int delay, int life)
{
    Piece *p = NULL;
    for (int k = 0; k < SPELL_PIECES && !p; k++)
        if (!sP[k].on)
            p = &sP[k];
    if (!p)                                     // full: the one nearest its end makes room
        for (int k = 0; k < SPELL_PIECES; k++)
            if (!p || sP[k].life + sP[k].delay - sP[k].t < p->life + p->delay - p->t)
                p = &sP[k];
    memset(p, 0, sizeof *p);
    p->on = true;
    p->x = x << 8, p->y = y << 8;
    p->first = (u8)cell, p->n = (u8)n, p->per = (u8)per;
    p->delay = (u8)delay, p->life = (u8)life;
    return p;
}

static s32 GroundAt(s32 x, s32 y)               // the floor near y there (a slope), y itself if none
{
    for (s32 d = 0; d <= 40; d += 4) {
        if (Body_FloorAt(x, y - d))
            return y - d;
        if (Body_FloorAt(x, y + d))
            return y + d;
    }
    return y;
}

// something that falls on x: from over the screen, landing `at` frames from now
static Piece *Falls(int cell, int n, int per, s32 x, s32 y, int at, s32 vx, int landFirst, int landN)
{
    s32 vy = 9 << 8, drop = 22;                 // frames it is in the air
    Piece *p = New(cell, n, per, 0, 0, at > drop ? at - drop : 0, 80);
    if (at < drop)
        drop = at > 4 ? at : 4;
    p->floorY = y;
    p->vy = vy, p->vx = vx;
    p->y = (y << 8) - vy * drop;
    p->x = (x << 8) - vx * drop;
    p->landFirst = (u8)landFirst, p->landN = (u8)landN;
    p->front = true;
    return p;
}

static Piece *Grows(int cell, int n, int per, s32 x, s32 y, int at, int life)
{
    return New(cell, n, per, x, GroundAt(x, y), at, life);
}

static s32 Between(s32 a, s32 b, int k, int n)  // k of n spots spread over a..b, a little uneven
{
    s32 step = (b - a) / n;
    return a + step * k + step / 2 + (s32)Rng_Range(17) - 8;
}

static const Mob *Boss(void) { return sBossId >= 0 ? &gMobs[sBossId] : NULL; }

static void Bolt(s32 x, s32 y, int at, int cells)       // two cells high, flickering
{
    for (int half = 0; half < 2; half++) {
        Piece *p = New(cells + half * 2, 2, 3, x, y - half * 64, at, 15);
        p->loop = p->front = true;
        p->shake = !half;
    }
}

bool SpellFx_Cast(u8 mech, s8 surge, s32 x0, s32 x1, s32 y)
{
    const Mob *m = Boss();
    if (!SpellFx_On() || !m || surge > 1 || mech == MECH_POLY || (sSheet == 2 && mech != MECH_CIRCLE && mech != MECH_SLAM && surge < 0))
        return false;                           // drawn all through the cast, not at its end (SpellFx_During)
    s32 bx = m->body.x >> FX_SHIFT, px = gPlayer.body.x >> FX_SHIFT, py = gPlayer.body.y >> FX_SHIFT;
    int dir = (mech == MECH_CLEAVE || mech == MECH_DONUT ? (x0 + x1) / 2 : px) < bx ? -1 : 1, L = SPELL_LEAD;
    if (mech == MECH_SLAM && sSheet) {          // the runes left standing: its biggest, round the hero
        static const u8 kBig[] = { 0, MECH_BUSTER, MECH_CIRCLE, MECH_CIRCLE, MECH_CIRCLE };
        mech = kBig[sSheet];
        x0 = px - 110, x1 = px + 110, y = py;
    }
    memset(sP, 0, sizeof sP);
    if (surge == 0) {                           // Fireball: it comes down on the caster's own spot
        s32 mid = (x0 + x1) / 2;
        Falls(SC_METEOR, SC_METEOR_N, 4, mid, y, L, (s32)(dir * 3) << 8, SC_FIRE, SC_FIRE_N)->shake = true;
        for (int k = -1; k <= 1; k += 2)
            New(SC_FIRE, SC_FIRE_N, 5, mid + k * 54, y, L + 5, SC_FIRE_N * 5);
        return true;
    }
    if (surge == 1) {                           // Chain Lightning
        Bolt((x0 + x1) / 2, y, L - 2, SC_ZAP);
        Bolt((x0 + x1) / 2 + dir * 44, y, L + 8, SC_ZAP);
        return true;
    }
    switch (sSheet * 32 + mech) {
#define S(sheet, mech) (sheet) * 32 + (mech)
    // stone
    case S(0, MECH_ERUPT):                      // Bones of the Earth: pillars out of the whole floor
        for (int k = 0; k < 8; k++)
            Grows(SC_PILLAR, SC_PILLAR_N, 3, Between(x0, x1, k, 8), y, L + (k * 5) % 9 - 6, 46)->shake = k == 0;
        break;
    case S(0, MECH_DONUT):                      // Wall of Stone: it closes in from far to near
        for (int k = 0; k < 5; k++)
            Grows(SC_PILLAR, SC_PILLAR_N, 3, bx + dir * (84 + k * 40), y, L - 2 + k * 2, 50)->shake = k == 0;
        break;
    case S(0, MECH_STAGGER):                    // Earthquake
    case S(0, MECH_SLAM):
        for (int k = 0; k < 7; k++)
            Falls(SC_BOULDER, 1, 1, Between(px - 120, px + 120, k, 7), y, L + (k * 7) % 20 - 4, 0, SC_RUBBLE, SC_RUBBLE_N)->shake = k < 3;
        break;
    // steel
    case S(1, MECH_CLEAVE):                     // Steel Wind Strike: crescents tear across the side
        for (int k = 0; k < 6; k++) {
            Piece *p = New(SC_CRESCENT, SC_CRESCENT_N, 2, bx + dir * 24, y - 2 - (k % 3) * 20, L - 8 + k * 4, 34);
            p->vx = (s32)(dir * 9) << 8;
            p->flip = dir > 0;
            p->loop = true;
        }
        break;
    case S(1, MECH_BUSTER):                     // Banishing Smite: the hammer comes down on the marked hero
        Falls(SC_HAMMER, 1, 1, px, py, L, 0, SC_BLAST, SC_BLAST_N)->shake = true;
        break;
    case S(1, MECH_LINE):                       // Thunderous Smite: a column of light where you stood
        Bolt((x0 + x1) / 2, y, L - 3, SC_BEAM);
        New(SC_BLAST, SC_BLAST_N, 4, (x0 + x1) / 2, y, L, SC_BLAST_N * 4);
        break;
    // wild
    case S(2, MECH_CIRCLE):                     // Spike Growth
        for (int k = 0; k < 6; k++)
            Grows(SC_BRAMBLE, SC_BRAMBLE_N, 4, Between(x0, x1, k, 6), y, L - 8 + abs(k * 2 - 5) * 2, 60)->flip = k & 1;
        break;
    // ice
    case S(3, MECH_CIRCLE):                     // Ice Storm: icicles rain on the ring
        for (int k = 0; k < 10; k++)
            Falls(SC_ICICLE, 1, 1, Between(x0, x1, (k * 3) % 10, 10), y, L - 5 + k * 3, 0, SC_SHATTER, SC_SHATTER_N)->shake = !(k & 3);
        break;
    case S(3, MECH_DONUT):                      // Sleet Storm: the same, slanting, everywhere but at her feet
        for (int k = 0; k < 10; k++)
            Falls(SC_ICICLE, 1, 1, bx + (k & 1 ? 1 : -1) * (74 + (k / 2) * 26), y, L - 5 + (k * 5) % 24, -512, SC_SHATTER, SC_SHATTER_N)->flip = false;
        break;
    case S(3, MECH_CLEAVE): {                   // Cone of Cold: her breath, and the ground freezing after it
        s32 my = y - 30;
        for (int k = 0; k < 6; k++) {
            Piece *p = New(SC_BREATH, SC_BREATH_N, 7, bx + dir * 34, my + 18, L - 12 + k * 5, 32);
            p->vx = (s32)dir * 1500;
            p->vy = (k % 3 - 1) * 110;
            p->flip = dir > 0;
        }
        for (int k = 0; k < 5; k++)
            Grows(SC_CRYSTAL, SC_CRYSTAL_N, 3, bx + dir * (62 + k * 38), y, L - 4 + k * 5, 44)->flip = k & 1;
        break;
    }
    // storm
    case S(4, MECH_CIRCLE):                     // Call Lightning
        for (int k = 0; k < 4; k++)
            Bolt(Between(x0, x1, (k * 2) % 4 + (k > 1), 4), y, L - 4 + k * 7, SC_LIGHTNING);
        break;
    case S(4, MECH_LINE):                       // Lightning Bolt
        Bolt((x0 + x1) / 2, y, L - 2, SC_LIGHTNING);
        Bolt((x0 + x1) / 2, y, L + 9, SC_LIGHTNING);
        break;
    case S(4, MECH_REACT):                      // Thunderwave
        for (int k = 0; k < 2; k++)
            Bolt(bx + (k ? 50 : -50), y, L - 4 + k * 4, SC_LIGHTNING);
        break;
    case S(4, MECH_CAST):                       // Tsunami: a wall of water over the whole ground
        y = GroundAt(bx, m->body.y >> FX_SHIFT);
        for (int k = 0; k < 8; k++) {           // the low row in front, and in each the hindmost: its crest hides the cut edge ahead
            Piece *p = New(SC_WAVE, SC_WAVE_N, 5, bx - dir * (60 + (3 - (k & 3)) * 46 + (k >> 2) * 20), y - (k >> 2) * 26 + 2, 0, 76);
            p->vx = (s32)dir * 1500;
            p->flip = dir > 0;
            p->loop = true;
        }
        break;
    case S(4, MECH_BUSTER):                     // Moonbeam
        for (int half = 0; half < 2; half++)
            New(SC_MOON + half, 1, 1, px, py - half * 64, L - 10, 40);
        break;
#undef S
    default:
        return false;
    }
    return true;
}

// while it is still casting: what hangs on the hero or on it
void SpellFx_During(u8 mech, s8 surge, u16 left, u16 len)
{
    const Mob *m = Boss();
    if (!SpellFx_On() || !m || left < 3)
        return;
    s32 bx = m->body.x >> FX_SHIFT, px = gPlayer.body.x >> FX_SHIFT, by = m->body.y >> FX_SHIFT, py = gPlayer.body.y >> FX_SHIFT;
    u16 t = len - left;
    if (sSheet == 2 && mech == MECH_GAZE) {     // Hypnotic Pattern: it turns in front of her
        if (!(t % 32)) {
            Piece *p = New(SC_SPIRAL, SC_SPIRAL_N, 4, bx, by - m->body.h / 2 + 32, 0, 34);
            p->loop = true;
        }
    } else if (sSheet == 2 && mech == MECH_RHYTHM) {    // Irresistible Dance: the tune, round the hero
        if (!(t % 18)) {
            Piece *p = New(SC_NOTE + ((t / 18) & 1), 1, 1, px + (s32)Rng_Range(60) - 30, py - 8, 0, 44);
            p->vy = -220;
            p->vx = (s32)Rng_Range(160) - 80;
        }
    } else if (sSheet == 2 && mech == MECH_TETHER) {    // Thorn Whip: a chain of thorns from her hand to the hero
        if (!(t & 7)) {
            s32 y0 = by - m->body.h / 2 + 32, y1 = py + 14;
            for (int k = 0; k < 5; k++) {
                Piece *p = New(SC_THORN, 1, 1, bx + (px - bx) * (k + 1) / 6, y0 + (y1 - y0) * (k + 1) / 6, 0, 9);
                p->flip = k & 1;
            }
        }
    } else if (surge >= 2 || mech == MECH_POLY) {       // wild magic gathering: small puffs about the caster, or the hero
        if (!(t % 14)) {
            s32 x = mech == MECH_POLY ? px : bx, y = mech == MECH_POLY ? py : by;
            New(SC_SPARK, SC_SPARK_N, 5, x + (s32)Rng_Range(50) - 25, y + 14 - (s32)Rng_Range(50), 0, SC_SPARK_N * 5);
        }
    }
}

void SpellFx_Blow(s32 x, s32 y, s32 reach, int dir)
{
    static const u8 kGrow[5][4] = {             // first cell, count, frames each, spots a side
        { SC_PILLAR, SC_PILLAR_N, 2, 3 }, { SC_BLAST, SC_BLAST_N, 4, 1 }, { SC_BRAMBLE, SC_BRAMBLE_N, 3, 3 },
        { SC_CRYSTAL, SC_CRYSTAL_N, 2, 4 }, { SC_BRAMBLE4, SC_BRAMBLE4_N, 3, 3 } };
    if (!SpellFx_On())
        return;
    const u8 *g = kGrow[sSheet];
    for (int side = -1; side <= 1; side += 2)
        for (int k = 0; k < g[3]; k++) {        // out from it, one after another
            s32 at = x + side * (g[3] == 1 ? dir * side > 0 ? 44 : 9999 : 30 + (reach - 24) * k / (g[3] - 1));
            if (at < 0 || at > gLevel.pixelW)
                continue;
            Piece *p = Grows(g[0], g[1], g[2], at, y, k * 4, g[1] * g[2] + (sSheet == 1 ? 0 : 22));
            p->flip = side > 0;
        }
}

void SpellFx_Poof(s32 x, s32 y)
{
    if (SpellFx_On() && sSheet >= 2 && sSheet <= 3)
        New(SC_POOF, SC_POOF_N, 5, x, y + 6, 0, SC_POOF_N * 5);
}

void SpellFx_Plant(u16 ticks)
{
    const Mob *m = Boss();
    if (!m || !SpellFx_On())
        return;
    sPlant = ticks;
    memset(sP, 0, sizeof sP);
    SpellFx_Poof(m->body.x >> FX_SHIFT, m->body.y >> FX_SHIFT);
}

bool SpellFx_Hides(int mob) { return sPlant && mob == sBossId && SpellFx_On(); }

void SpellFx_Update(void)
{
    if (sSheet < 0)
        return;
    if (sPlant && (--sPlant == 0 || !Boss() || Boss()->state >= MS_DIE)) {
        sPlant = 0;
        if (Boss())
            SpellFx_Poof(Boss()->body.x >> FX_SHIFT, Boss()->body.y >> FX_SHIFT);
    }
    for (int k = 0; k < SPELL_PIECES; k++) {
        Piece *p = &sP[k];
        if (!p->on)
            continue;
        if (p->delay) {
            if (--p->delay == 0 && p->shake && !p->floorY)
                Feel_Shake(4, 14);
            continue;
        }
        p->x += p->vx, p->y += p->vy;
        p->vy += p->ay;
        if (p->floorY && p->y >= p->floorY << 8) {      // down: it breaks
            p->y = p->floorY << 8;
            p->vx = p->vy = 0;
            p->floorY = 0;
            p->first = p->landFirst, p->n = p->landN, p->per = 4;
            p->life = (u8)(p->landN * 4), p->t = 0;
            if (p->shake) {
                Feel_Shake(4, 10);
                Sfx_PlayPitch(SND_HIT, sSheet == 3 ? 1700 : 640);
            }
            continue;
        }
        if (++p->t >= p->life)
            p->on = false;
    }
}

void SpellFx_Draw(void)
{
    if (sSheet < 0)
        return;
    for (int k = 0; k < SPELL_PIECES; k++) {
        const Piece *p = &sP[k];
        bool plant = k == 0 && SpellFx_Hides(sBossId) && sPlant;
        if ((!p->on || p->delay) && !plant) {
            Hide(k);
            continue;
        }
        int f = p->per ? p->t / p->per : 0;
        f = f < p->n ? f : p->loop && p->n ? f % p->n : p->n - 1;
        int c = p->first + f;
        s32 wx = p->x >> 8, wy = p->y >> 8;
        bool flip = p->flip;
        if (plant) {
            c = SC_PLANT;
            wx = Boss()->body.x >> FX_SHIFT, wy = Boss()->body.y >> FX_SHIFT;
            flip = false;
        } else if (!p->loop && p->life - p->t < 10 && !p->floorY && (p->t & 1) && p->life > 24) {   // going: it thins out
            Hide(k);
            continue;
        }
        s32 x = wx - 32 - gCamera.x - gShakeX, y = wy - 62 - gCamera.y - gShakeY;
        if (c >= sCells || x <= -64 || x >= SCREEN_WIDTH || y <= -64 || y >= SCREEN_HEIGHT) {
            Hide(k);
            continue;
        }
        sShown[k] = true;
        oamSet(&oamMain, Oam(k), x, y, p->front && !plant ? SPRITE_PRIO_OVER : SPRITE_PRIO_WORLD, sPal[sBuf[8 + c]], SpriteSize_64x64, SpriteColorFormat_16Color,
               Gfx_StreamSparse(Oam(k), sBuf + ((const u16 *)(sBuf + HEAD))[c] * 4, SpriteSize_64x64, true),
               -1, false, false, flip, false, false);
    }
}
