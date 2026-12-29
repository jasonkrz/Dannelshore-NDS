#include "fx.h"
#include "heat.h"
#include <stdlib.h>
#include <string.h>
#include "areafx.h"
#include "spellfx.h"
#include "asset.h"
#include "gfx.h"
#include "mob.h"
#include "ailment.h"
#include "feel.h"
#include "player.h"

#define MAX_FX (OAM_FX_LAST - OAM_FX_FIRST + 1)
#define MAX_FX_FRAMES 144           // (the bite family, 106 used)

typedef struct {
    u8 fx, frame, tick;
    bool active, flip;
    s16 x, y;
} FxInst;

static FxInst sFx[MAX_FX];

#define MAX_CHOMP 8                 // (Frenzy's flurry and Beast Cleave's pack want several)
typedef struct {
    bool active, letGo;             // letGo: past the snap, skip the grind (a crit's second chomp follows)
    u8 kind;                        // ChompKind
    s8 t;                           // frame of the chomp (below 0: waiting to show)
    s8 mob;                         // the monster it bites (-1: a fixed spot)
    s8 dx;                          // from the monster's middle (Sneak Bite: its far side)
    u16 species;
    s16 x, y;                       // centre where the jaws meet
} Chomp;
static Chomp sChomp[MAX_CHOMP];
// per frame: how far each jaw sits from the bite line (px at the 32x16 jaw; below 0 the fangs cross), and the faded
// frame or not. Open and waiting, shutting, the snap past shut (kSnap), the rebound, a grind, the fade (from kFade).
// CHOMP_BITE (the Bite): open 0-3, shutting 4-5, the snap 6, ~0.35 s.
static const s8 kGapBite[] = { 12, 10, 9, 8, 3, -3, -8, -7, -6, -6, -6, -6, -6, -6, -6, -6, -6, -5, -4, -3, -2 };
// CHOMP_QUICK: a nip, snap on 3, gone in 9 frames (Frenzy's flurry, Beast Cleave's pack, the pets)
static const s8 kGapQuick[] = { 10, 8, 2, -8, -6, -6, -5, -3, -2 };
// CHOMP_SHARP: Sneak Bite: held wide, then shut in one frame (snap on 4), a short hold
static const s8 kGapSharp[] = { 13, 12, 12, 11, -9, -7, -6, -6, -6, -6, -6, -5, -4, -3, -2 };
// CHOMP_HEAVY: Ferocious Bite: a slower, wider gape (snap on 8), a long grind
static const s8 kGapHeavy[] = { 12, 13, 13, 12, 11, 10, 4, -2, -8, -7, -6, -6, -6, -6, -6, -6, -6, -6, -6, -5, -4, -3, -2 };
typedef struct {
    const s8 *gap;
    u8 len, snap, fade;             // frames; the snap; the first faded frame of the end
    u8 fx;                          // the jaw (FxId): its size sets the scale of the gaps
} ChompKindInfo;
static const ChompKindInfo kChompKind[CHOMP_KIND_COUNT] = {
    [CHOMP_BITE]   = { kGapBite,  sizeof kGapBite,  6, 17, FX_BITE },
    [CHOMP_SMALL]  = { kGapQuick, sizeof kGapQuick, 3,  6, FX_BITE_SMALL },
    [CHOMP_QUICK]  = { kGapQuick, sizeof kGapQuick, 3,  6, FX_BITE },
    [CHOMP_SHADOW] = { kGapSharp, sizeof kGapSharp, 4, 11, FX_BITE_SHADOW },
    [CHOMP_FERAL]  = { kGapHeavy, sizeof kGapHeavy, 8, 19, FX_BITE_FERAL },
};
_Static_assert(FX_CHOMP_SNAP == 6, "the Bite's snap is kGapBite's -8");
_Static_assert(sizeof kGapBite < 64 && sizeof kGapHeavy < 64, "Chomp.t is an s8");

u8 Fx_ChompSnap(u8 kind) { return kind < CHOMP_KIND_COUNT ? kChompKind[kind].snap : FX_CHOMP_SNAP; }

// Stolen Fang: a tooth flying back to the hero
#define MAX_FLY 2
#define FLY_LEN 14
typedef struct { bool active; u8 t; s16 x, y; } Fly;
static Fly sFly[MAX_FLY];
static u16 *sFrames[MAX_FX_FRAMES];
static u8 sFirst[FX_COUNT];         // index of each effect's frame 0 in sFrames

void Fx_Init(void)
{
    u8 *buf = Asset_Load(FX_FILE, NULL);
    if (!buf || memcmp(buf, "FX01", 4) != 0)
        Asset_Fail("fx missing or corrupt", FX_FILE);
    const u16 *pal = (const u16 *)(buf + 8);
    DC_FlushRange(pal, 32);     // (bughunt) just unpacked by the CPU: DMA reads RAM, not the cache
    dmaCopy(pal, SPRITE_PALETTE + 16 * SPRITE_PAL_FX, 32);
    const u8 *px = buf + 8 + 32;
    u32 n = 0;
    for (u32 i = 0; i < FX_COUNT; i++) {
        const FxInfo *f = &gFxInfo[i];
        u32 bytes = f->w * f->h / 2;
        sFirst[i] = n;
        for (u32 k = 0; k < f->frames; k++) {
            sassert(n < MAX_FX_FRAMES, "raise MAX_FX_FRAMES");
            u16 *dst = oamAllocateGfx(&oamMain, Gfx_SizeFor(f->w, f->h), SpriteColorFormat_16Color);
            if (!dst)
                Asset_Fail("sprite VRAM full (fx)", FX_FILE);
            // VRAM has no byte writes: copy as halfwords
            const u8 *src = px + f->off + k * bytes;
            for (u32 b = 0; b < bytes; b += 2)
                dst[b / 2] = src[b] | (src[b + 1] << 8);
            sFrames[n++] = dst;
        }
    }
    free(buf);
}

u16 *Fx_Frame(u8 fx, u8 frame) { return sFrames[sFirst[fx] + frame]; }

void Fx_Clear(void) { memset(sFx, 0, sizeof sFx); memset(sChomp, 0, sizeof sChomp); memset(sFly, 0, sizeof sFly); AreaFx_Clear(); SpellFx_Clear(); }

static void ChompAt(Chomp *c)                   // on its monster's middle while it lives
{
    if (c->mob < 0 || (u32)c->mob >= gMobCount)
        return;
    const Mob *m = &gMobs[c->mob];
    if (m->state >= MS_DIE || m->species != c->species) {
        c->mob = -1;                            // it died under the jaws: they finish where it was
        return;
    }
    c->x = (s16)(FX_INT(m->body.x) + c->dx);
    c->y = (s16)(Body_DrawFeet(&m->body) - m->body.h / 2);
}

void Fx_ChompKind(int mob, s32 x, s32 y, u8 delay, u8 kind, s8 dx)
{
    int slot = 0;
    for (int i = 0; i < MAX_CHOMP; i++)
        if (!sChomp[i].active) { slot = i; goto found; }
    for (int i = 1; i < MAX_CHOMP; i++)         // all busy: the one furthest along makes way
        if (sChomp[i].t > sChomp[slot].t)
            slot = i;
found:;
    Chomp *c = &sChomp[slot];
    // t starts a frame early: Fx_Update steps it before this frame's Fx_Draw shows frame 0
    *c = (Chomp){ .active = true, .kind = kind < CHOMP_KIND_COUNT ? kind : CHOMP_BITE,
                  .t = (s8)(-1 - (delay > 60 ? 60 : delay)), .mob = (s8)(mob >= 0 ? mob : -1), .dx = dx,
                  .x = (s16)x, .y = (s16)y };
    if (mob >= 0 && (u32)mob < gMobCount)
        c->species = (u16)gMobs[mob].species;
    ChompAt(c);
}

void Fx_Chomp(int mob, s32 x, s32 y, u8 delay) { Fx_ChompKind(mob, x, y, delay, CHOMP_BITE, 0); }

void Fx_FangFly(s32 x, s32 y)
{
    for (int i = 0; i < MAX_FLY; i++)
        if (!sFly[i].active) {
            sFly[i] = (Fly){ .active = true, .x = (s16)x, .y = (s16)y };
            return;
        }
}

void Fx_Spawn(u8 fx, s32 x, s32 y, bool flip)
{
    if (fx >= FX_COUNT)
        return;
    int slot = 0;
    for (int i = 0; i < MAX_FX; i++)
        if (!sFx[i].active) { slot = i; goto found; }
    // pool full: replace the oldest-looking (furthest along) effect
    for (int i = 1; i < MAX_FX; i++)
        if (sFx[i].frame > sFx[slot].frame)
            slot = i;
found:
    sFx[slot] = (FxInst){ .fx = fx, .active = true, .flip = flip, .x = (s16)x, .y = (s16)y };
}

void Fx_Update(void)
{
    if (!Feel_Frozen())                 // with the cast: through a hitstop its rocks fell on, and landed early
        SpellFx_Update();
    AreaFx_Update();                    // the skill area effect (areafx.c)
    for (int i = 0; i < MAX_FX; i++) {
        FxInst *e = &sFx[i];
        if (!e->active || ++e->tick < gFxInfo[e->fx].ticks)
            continue;
        e->tick = 0;
        if (++e->frame >= gFxInfo[e->fx].frames)
            e->active = false;
    }
    if (Feel_Frozen())                  // the jaws hold still (shut) through a hitstop, like the blow they land
        return;
    for (int i = 0; i < MAX_CHOMP; i++) {
        Chomp *c = &sChomp[i];
        if (!c->active)
            continue;
        const ChompKindInfo *k = &kChompKind[c->kind];
        if (++c->t > (s8)k->snap && c->letGo && c->t < (s8)k->fade)
            c->t = (s8)k->fade;                     // let go: straight to the fade
        if (c->t >= (s8)k->len)
            c->active = false;
        else
            ChompAt(c);
    }
    for (int i = 0; i < MAX_FLY; i++)
        if (sFly[i].active && ++sFly[i].t >= FLY_LEN)
            sFly[i].active = false;
}

void Fx_ChompLetGo(int mob)
{
    for (int i = 0; i < MAX_CHOMP; i++)
        if (sChomp[i].active && sChomp[i].mob == mob)
            sChomp[i].letGo = true;                 // (the snap may be this frame's step still: Fx_Update skips on)
}

static int ChompDraw(int id, int last)
{
    for (int i = 0; i < MAX_CHOMP && id + 1 <= last; i++) {
        const Chomp *c = &sChomp[i];
        if (!c->active || c->t < 0)
            continue;
        const ChompKindInfo *k = &kChompKind[c->kind];
        const FxInfo *f = &gFxInfo[k->fx];
        s32 w = f->w, h = f->h;
        s32 d = k->gap[c->t] * h / 16;                              // the gaps are for the 16 px tall jaw
        bool grind = k->gap == kGapBite || k->gap == kGapHeavy;
        s32 g = grind ? (c->t == k->snap + 3 ? 1 : c->t == k->snap + 5 ? -1 : 0) : 0;   // a pixel each way
        bool faded = c->t == 0 || c->t >= k->fade;
        u16 *gfx = Fx_Frame(k->fx, faded ? 1 : 0);
        for (int lower = 0; lower < 2; lower++) {
            s32 sx, sy, wy = lower ? c->y + d : c->y - h - d;
            bool vis = Gfx_ToScreen(c->x + g - w / 2, wy, w, h, &sx, &sy);
            oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, SPRITE_PAL_FX, Gfx_SizeFor(w, h), SpriteColorFormat_16Color,
                   gfx, -1, false, !vis, lower, lower, false);            // the lower jaw: flipped both ways
            oamMain.oamMemory[id++].priority = SPRITE_PRIO_OVER;          // over the monster and the foreground
        }
    }
    for (int i = 0; i < MAX_FLY && id <= last; i++) {               // Stolen Fang's tooth, to the hero
        const Fly *v = &sFly[i];
        if (!v->active)
            continue;
        s32 hx = FX_INT(gPlayer.body.x), hy = Body_DrawFeet(&gPlayer.body) - gPlayer.body.h / 2;
        s32 t = v->t, arc = t * (FLY_LEN - t) * 16 / (FLY_LEN * FLY_LEN);   // a little hop on the way
        s32 fx_ = v->x + (hx - v->x) * t / FLY_LEN, fy_ = v->y + (hy - v->y) * t / FLY_LEN - arc;
        Fx_DrawAt(id++, FX_FANG, 0, fx_, fy_, hx < v->x);
        oamMain.oamMemory[id - 1].priority = SPRITE_PRIO_OVER;
    }
    return id;
}

void Fx_DrawAt(int oamId, u8 fx, u8 frame, s32 cx, s32 cy, bool flip)
{
    const FxInfo *f = &gFxInfo[fx];
    s32 sx, sy;
    bool vis = Gfx_ToScreen(cx - f->w / 2, cy - f->h / 2, f->w, f->h, &sx, &sy);
    oamSet(&oamMain, oamId, sx, sy, SPRITE_PRIO_WORLD, SPRITE_PAL_FX, Gfx_SizeFor(f->w, f->h),
           SpriteColorFormat_16Color, Fx_Frame(fx, frame), -1, false, !vis, flip, false, false);
}

void Fx_Draw(void)
{
    static u8 sBlink;
    sBlink++;
    int id = OAM_FX_FIRST, last = AreaFx_Active() ? OAM_AREA_FIRST - 1 : OAM_FX_LAST;   // an area
    AreaFx_Draw();                                                  // effect takes the top of the range
    for (int i = 0; i < MAX_FX; i++)
        if (sFx[i].active && id <= last)
            Fx_DrawAt(id++, sFx[i].fx, sFx[i].frame, sFx[i].x, sFx[i].y, sFx[i].flip);
    id = ChompDraw(id, last);           // the Mob's Bite
    id = Heat_DrawFx(id, last);         // heat.h: shades, whirlwinds, vines, blood pools
    // status icons over mobs with the remaining ids
    for (u32 i = 0; i < gMobCount && id <= last; i++) {
        const Mob *m = &gMobs[i];
        if (m->state >= MS_DIE)
            continue;
        u8 fx = m->stun ? FX_STARS : m->blind ? FX_BLIND : FX_NONE;
        if (fx == FX_NONE)
            continue;
        Fx_DrawAt(id, fx, (sBlink >> 3) & 1, FX_INT(m->body.x), Body_DrawFeet(&m->body) - m->body.h - 5, false);
        oamMain.oamMemory[id++].priority = SPRITE_PRIO_OVER;   // status icons stay readable over the foreground
    }
    id = Affliction_DrawRow(id, last);      // the lingering afflictions under the buff bar
    id = Ailment_DrawOver(id, last);        // the hero's ailments over the head (ailment.c)
    while (id <= last)
        Gfx_Hide(id++);
}

void Fx_DropAt(int oamId)               // (Fx_Draw hands the ids to the active ones in order; status icons follow)
{
    int id = OAM_FX_FIRST;
    for (int i = 0; i < MAX_FX; i++)
        if (sFx[i].active && id++ == oamId) {
            sFx[i].active = false;
            return;
        }
}
