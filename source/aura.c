#include "aura.h"
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "death.h"
#include "fixed.h"
#include "gfx.h"
#include "physics.h"
#include "player.h"
#include "wardrobe.h"

// fx/aura.bin (tools/aura_fx.py): "AUR1", u8 count, 3 pad, then count records
typedef struct {
    u16 pal[16];
    u8 motion, nspr, maxp, every;   // motion: AM_*; at most maxp particles; a new one every `every` frames
    u8 speed, life, radius, flags;  // speed in 1/16 px a frame; life in frames; radius px (orbit / swirl)
    u8 w[8], h[8];
    u8 px[8][256];                  // 16x16 per sprite, 1 byte a pixel (0 = clear)
} AuraDef;
_Static_assert(sizeof(AuraDef) == 2104, "AuraDef layout (tools/aura_fx.py)");

enum { AM_FALL, AM_RISE, AM_ORBIT, AM_BURST, AM_SWIRL };
#define AF_ANIM    1                // the particle steps through the sprites (spinning coins)
#define AF_TWINKLE 2                // it blinks now and then

#define CANVAS     64               // the sprite: 64x64 4bpp, centred on the hero's upper body
#define HALF       (CANVAS / 2)
#define LIFT       28               // canvas centre above the feet (px)
#define MAXP       12
// (beta B10: an ember read as a stray red pixel on the cheek) the face (look_face_* rows 35..42 of the
// 64 px hero cell, feet at its bottom: 29..21 px over the feet, a few px either side; the forehead up to the hair line
// above them) is kept clear: particles pass behind it. Canvas rows: HALF + (y - (feet - LIFT)).
#define FACE_Y0    (HALF + LIFT - 37)
#define FACE_Y1    (HALF + LIFT - 18)
#define FACE_HW    12

typedef struct { s16 x, y, vx, vy; u8 age, life, spr, phase; bool on; } Part;   // x/y: 1/16 px from the centre

static AuraDef *sDef;               // the active aura's record (malloc'd), NULL = none
static s8 sAura = -1;
static u8 sPal = 0xFF;
static u16 *sGfx;                   // the canvas in sprite VRAM
static u8 sCanvas[CANVAS * CANVAS / 2] ALIGN(4);
static Part sP[MAXP];
static u16 sTick;

// sin(i * 2pi / 64) * 64
static const s8 kSin[64] = {
    0, 6, 12, 19, 24, 30, 36, 41, 45, 49, 53, 56, 59, 61, 63, 64,
    64, 64, 63, 61, 59, 56, 53, 49, 45, 41, 36, 30, 24, 19, 12, 6,
    0, -6, -12, -19, -24, -30, -36, -41, -45, -49, -53, -56, -59, -61, -63, -64,
    -64, -64, -63, -61, -59, -56, -53, -49, -45, -41, -36, -30, -24, -19, -12, -6,
};
static inline int Sin(int a) { return kSin[a & 63]; }
static inline int Cos(int a) { return kSin[(a + 16) & 63]; }

int Aura_Active(void) { return sAura; }

static int Wanted(void)             // the highest-level complete set with an aura (its pieces' level), -1 = none
{
    int best = -1, bestLv = -1;
    u8 look = Wardrobe_LookSet();               // a whole look from the Wardrobe shows its set's aura
    if (look < SET_COUNT && gSets[look].aura != 0xFF)
        return gSets[look].aura;
    for (int s = 0; s < SET_COUNT; s++) {
        if (gSets[s].aura == 0xFF || Player_SetWorn((u8)s) < gSets[s].slots)
            continue;
        int lv = 0;
        for (int k = 0; k < SLOT_COUNT; k++)
            if (gPlayer.equip[k] != ITEM_NONE && gItems[gPlayer.equip[k]].set == s && gItems[gPlayer.equip[k]].reqLevel > lv)
                lv = gItems[gPlayer.equip[k]].reqLevel;
        if (lv > bestLv) {
            bestLv = lv;
            best = gSets[s].aura;
        }
    }
    return best;
}

static void Off(void)
{
    free(sDef);
    sDef = NULL;
    if (sPal != 0xFF)
        Pal_Free(sPal);
    sPal = 0xFF;
    sAura = -1;
    memset(sP, 0, sizeof sP);
    Gfx_Hide(OAM_AURA);
}

void Aura_Refresh(void)
{
    int want = Wanted();
    if (want == sAura)
        return;
    Off();
    if (want < 0)
        return;
    u8 *buf = Asset_Load("fx/aura.bin", NULL);
    if (!buf || memcmp(buf, "AUR1", 4) != 0 || want >= buf[4]) {
        free(buf);
        return;
    }
    sDef = malloc(sizeof(AuraDef));
    if (!sDef || (sPal = Pal_Alloc()) == 0xFF) {    // no palette to spare: no aura (the rest of the game first)
        free(buf);
        free(sDef);
        sDef = NULL;
        sPal = 0xFF;
        return;
    }
    memcpy(sDef, buf + 8 + want * sizeof(AuraDef), sizeof(AuraDef));
    free(buf);
    Pal_Write(sPal, sDef->pal);
    if (!sGfx)
        sGfx = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_16Color);
    sAura = (s8)want;
}

static void Spawn(Part *p)
{
    const AuraDef *d = sDef;
    *p = (Part){ 0 };
    p->on = true;
    p->spr = (u8)Rng_Range(d->nspr);
    p->phase = (u8)Rng_Range(64);
    p->life = d->life ? (u8)(d->life - Rng_Range(d->life / 4 + 1)) : 255;
    int sp = d->speed + (int)Rng_Range(d->speed / 2 + 1);
    switch (d->motion) {
    case AM_FALL:                   // from above the head, drifting down past the shoulders
        p->x = (s16)(((int)Rng_Range(52) - 26) * 16);
        p->y = (s16)(-HALF * 16 + 8 * 16);
        p->vy = (s16)sp;
        break;
    case AM_RISE:                   // off the body, up past the head
        p->x = (s16)(((int)Rng_Range(36) - 18) * 16);
        p->y = (s16)(((int)Rng_Range(20) + 6) * 16);
        p->vy = (s16)-sp;
        break;
    case AM_BURST:                  // popped out of the head, then falling
        p->x = 0;
        p->y = -14 * 16;
        p->vx = (s16)((int)Rng_Range(41) - 20);
        p->vy = (s16)(-28 - (int)Rng_Range(14));
        break;
    case AM_SWIRL:                  // round the body, climbing
        p->y = 22 * 16;
        p->vy = (s16)-sp;
        break;
    }
}

void Aura_Update(void)
{
    if (!sDef)
        return;
    const AuraDef *d = sDef;
    sTick++;
    int n = d->maxp < MAXP ? d->maxp : MAXP;
    if (d->motion == AM_ORBIT) {    // a ring that never ends: every slot on, evenly spaced
        for (int i = 0; i < n; i++)
            if (!sP[i].on) {
                sP[i] = (Part){ .on = true, .spr = (u8)(i % d->nspr), .phase = (u8)(i * 64 / n), .life = 255 };
            }
    } else if (d->every && sTick % d->every == 0) {
        for (int i = 0; i < n; i++)
            if (!sP[i].on) {
                Spawn(&sP[i]);
                break;
            }
    }
    for (int i = 0; i < n; i++) {
        Part *p = &sP[i];
        if (!p->on)
            continue;
        p->age++;
        switch (d->motion) {
        case AM_FALL:
        case AM_RISE:
            p->y += p->vy;
            p->x += (s16)(Sin(p->phase + p->age * 2) / 6);   // sway
            break;
        case AM_BURST:
            p->vy += 3;                                       // gravity
            p->x += p->vx;
            p->y += p->vy;
            break;
        case AM_ORBIT: {
            int a = p->phase + (sTick * d->speed) / 16;
            p->x = (s16)(Cos(a) * d->radius / 4);              // (x 64 / 4 = x16: 1/16 px)
            p->y = (s16)(Sin(a) * d->radius / 10 - 16 * 16);   // a flat ring over the head
            break;
        }
        case AM_SWIRL: {
            int r = 6 + (d->radius - 6) * p->age / (p->life ? p->life : 1);
            int a = p->phase + p->age * 2;
            p->x = (s16)(Cos(a) * r / 4);
            p->y += p->vy;
            break;
        }
        }
        if (p->age >= p->life || p->y > HALF * 16 || p->y < -HALF * 16 || p->x < -HALF * 16 || p->x >= HALF * 16)
            p->on = false;
    }
}

static void Blit(const Part *p)
{
    const AuraDef *d = sDef;
    int s = (d->flags & AF_ANIM) ? (p->spr + p->age / 6) % d->nspr : p->spr;
    int w = d->w[s], h = d->h[s];
    int x0 = HALF + p->x / 16 - w / 2, y0 = HALF + p->y / 16 - h / 2;
    const u8 *src = d->px[s];
    for (int y = 0; y < h; y++) {
        int cy = y0 + y;
        if (cy < 0 || cy >= CANVAS)
            continue;
        for (int x = 0; x < w; x++) {
            int cx = x0 + x;
            u8 c = src[y * 16 + x];
            if (!c || cx < 0 || cx >= CANVAS)
                continue;
            if (cy >= FACE_Y0 && cy < FACE_Y1 && cx >= HALF - FACE_HW && cx < HALF + FACE_HW)
                continue;                               // behind the face

            u8 *b = &sCanvas[((cy >> 3) * 8 + (cx >> 3)) * 32 + (cy & 7) * 4 + ((cx & 7) >> 1)];
            *b = (cx & 1) ? (u8)((*b & 0x0F) | (c << 4)) : (u8)((*b & 0xF0) | c);
        }
    }
}

void Aura_Draw(void)
{
    if (!sDef || !sGfx || Death_Active()) {
        Gfx_Hide(OAM_AURA);
        return;
    }
    memset(sCanvas, 0, sizeof sCanvas);
    for (int i = 0; i < MAXP; i++) {
        const Part *p = &sP[i];
        if (!p->on)
            continue;
        if ((sDef->flags & AF_TWINKLE) && ((sTick + p->phase * 5) & 63) < 4)
            continue;                                   // a blink
        if (p->life != 255 && p->life - p->age < 8 && (p->age & 1))
            continue;                                   // fading out: flicker the last frames
        Blit(p);
    }
    DC_FlushRange(sCanvas, sizeof sCanvas);
    dmaCopy(sCanvas, sGfx, sizeof sCanvas);
    int sx = FX_INT(gPlayer.body.x) - gCamera.x - HALF;
    int sy = Body_DrawFeet(&gPlayer.body) - LIFT - gCamera.y - HALF;
    if (sx < -CANVAS || sx > SCREEN_WIDTH || sy < -CANVAS || sy > SCREEN_HEIGHT) {
        Gfx_Hide(OAM_AURA);
        return;
    }
    oamSet(&oamMain, OAM_AURA, sx, sy, SPRITE_PRIO_WORLD, sPal, SpriteSize_64x64, SpriteColorFormat_16Color,
           sGfx, -1, false, false, false, false, false);
}
