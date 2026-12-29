#include "mobbar.h"
#include "scene.h"
#include "gfx.h"
#include "mob.h"
#include "nametag.h"

#define SHOW_TICKS  (60 * 3)            // after the last hit
#define LAG_HOLD    18                  // frames the lost chunk stays yellow before draining
#define BAR_W       24                  // px incl. the outline
#define BAR_H       6                   // outline + 4 inner rows: gloss, base, base, shade
#define COL_EDGE    3                   // UI palette: dark outline (hud.c)
#define COL_FILL    10                  // UI palette 10..15 (free): the bar's own ramp
#define COL_EMPTY   11
#define COL_LAG     12
#define COL_FILL_HI 13
#define COL_FILL_LO 14
#define COL_LAG_HI  15

static u16 *sGfx[MOBBAR_MAX];
static s8 sMob[MOBBAR_MAX];             // -1 = unused
static u16 sTimer[MOBBAR_MAX];
static u8 sLagHold[MOBBAR_MAX];
static s16 sFill[MOBBAR_MAX], sLag[MOBBAR_MAX];     // inner px (0 .. BAR_W - 2)
static s16 sDrawnFill[MOBBAR_MAX], sDrawnLag[MOBBAR_MAX];

void MobBar_Init(void)
{
    // glossy ramp: a pale highlight on top, the base colour, a deeper shade along the bottom
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + COL_FILL_HI] = RGB15(31, 22, 20);
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + COL_FILL] = RGB15(29, 6, 5);
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + COL_FILL_LO] = RGB15(17, 2, 4);
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + COL_LAG_HI] = RGB15(31, 31, 22);
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + COL_LAG] = RGB15(31, 25, 6);
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + COL_EMPTY] = RGB15(6, 3, 5);
    for (int i = 0; i < MOBBAR_MAX; i++)
        sGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_32x8, SpriteColorFormat_16Color);
    MobBar_Clear();
}

void MobBar_Clear(void)
{
    for (int i = 0; i < MOBBAR_MAX; i++) {
        sMob[i] = -1;
        sTimer[i] = 0;
        sDrawnFill[i] = sDrawnLag[i] = -1;
    }
}

static s16 FillOf(int mob)
{
    const Mob *m = &gMobs[mob];
    s32 max = Mob_MaxHp(m), inner = BAR_W - 2;
    if (m->hp <= 0 || max <= 0)
        return 0;
    s32 f = (s32)((s64)m->hp * inner / max);
    return (s16)(f < 1 ? 1 : f > inner ? inner : f);    // alive = at least a sliver
}

void MobBar_OnHit(int mob)
{
    NameTag_OnMobHit(mob);                  // its name and level under it (nametag.c)
    int slot = -1, oldest = 0;
    for (int i = 0; i < MOBBAR_MAX; i++) {
        if (sMob[i] == mob) { slot = i; break; }
        if (slot < 0 && sMob[i] < 0) slot = i;
        if (sTimer[i] < sTimer[oldest]) oldest = i;
    }
    if (slot < 0)
        slot = oldest;                  // all in use: take the one closest to fading
    if (sMob[slot] != mob) {            // new bar: starts from the HP it had (full if unhurt)
        sMob[slot] = (s8)mob;
        sLag[slot] = BAR_W - 2;
        sDrawnFill[slot] = sDrawnLag[slot] = -1;
    } else if (sLagHold[slot] == 0) {
        sLag[slot] = sFill[slot];       // a fresh chunk: hold from what was showing
    }
    sFill[slot] = FillOf(mob);
    if (sLag[slot] < sFill[slot])
        sLag[slot] = sFill[slot];
    sLagHold[slot] = LAG_HOLD;
    sTimer[slot] = SHOW_TICKS;
}

void MobBar_Update(void)
{
    for (int i = 0; i < MOBBAR_MAX; i++) {
        if (sMob[i] < 0)
            continue;
        const Mob *m = &gMobs[sMob[i]];
        // (beta B44: empty bars floated where a mob had died) gone as the mob dies or leaves
        if (sMob[i] >= gMobCount || m->state >= MS_DIE || !sTimer[i]) {
            sMob[i] = -1;
            continue;
        }
        sTimer[i]--;
        sFill[i] = FillOf(sMob[i]);     // poison ticks, regen
        if (sLagHold[i])
            sLagHold[i]--;
        else if (sLag[i] > sFill[i])
            sLag[i]--;                  // drain the yellow chunk
        if (sLag[i] < sFill[i])
            sLag[i] = sFill[i];
    }
}

// 4bpp 32x8 sprite in 1D mapping: 4 tiles side by side, 32 bytes each, 4 px per u16.
static void Paint(int i)
{
    u16 *g = sGfx[i];
    for (int t = 0; t < 4; t++)
        for (int y = 0; y < 8; y++)
            for (int w = 0; w < 2; w++) {
                u16 v = 0;
                for (int k = 0; k < 4; k++) {
                    int x = t * 8 + w * 4 + k;
                    u16 c = 0;
                    bool corner = (x == 0 || x == BAR_W - 1) && (y == 0 || y == BAR_H - 1);
                    if (x < BAR_W && y < BAR_H && !corner) {        // rounded: no corner pixels
                        int row = y - 1;                            // inner rows 0..3
                        if (x == 0 || x == BAR_W - 1 || y == 0 || y == BAR_H - 1)
                            c = COL_EDGE;
                        else if (x - 1 < sFill[i])
                            c = row == 0 ? COL_FILL_HI : row == 3 ? COL_FILL_LO : COL_FILL;
                        else if (x - 1 < sLag[i])
                            c = row == 0 ? COL_LAG_HI : COL_LAG;
                        else
                            c = row == 3 ? COL_EDGE : COL_EMPTY;    // the empty trough sits a little deeper
                        if (row == 0 && x == 2 && c == COL_FILL_HI)
                            c = COL_LAG_HI;                         // a glint at the left end
                    }
                    v |= c << (k * 4);
                }
                g[t * 16 + y * 2 + w] = v;      // VRAM: 16-bit writes only
            }
    sDrawnFill[i] = sFill[i];
    sDrawnLag[i] = sLag[i];
}

void MobBar_Draw(void)
{
    for (int i = 0; i < MOBBAR_MAX; i++) {
        int id = OAM_MOBBAR_FIRST + i;
        if (sMob[i] < 0) {
            Gfx_Hide(id);
            continue;
        }
        const Mob *m = &gMobs[sMob[i]];
        if (sTimer[i] < 30 && (sTimer[i] & 4)) {        // blinks out at the end (dying: drains to empty)
            Gfx_Hide(id);
            continue;
        }
        if (sDrawnFill[i] != sFill[i] || sDrawnLag[i] != sLag[i])
            Paint(i);
        s32 sx, sy;
        s32 x = FX_INT(m->body.x) - BAR_W / 2, y = Body_DrawFeet(&m->body) - m->body.h - 9;
        bool vis = Gfx_ToScreen(x, y, 32, 8, &sx, &sy) && (m->boss || !Scene_Alone());    // (as the monster: mob.c)
        oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_OVER, SPRITE_PAL_UI, SpriteSize_32x8, SpriteColorFormat_16Color,
               sGfx[i], -1, false, !vis, false, false, false);
    }
}
