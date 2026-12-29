#include <string.h>
#include "glint.h"
#include "fixed.h"

#define CELL  64
#define RUN   22                            // frames from the hand to the tip
#define SPARK 12                            // and two sparks fall off it
#define MIN_PIXELS 8                        // less of the weapon shows than this: nothing to run along
#define PUTS 32

typedef struct { u16 at, val; } Put;        // a halfword of the cell (VRAM takes no bytes)
static Put sPut[PUTS], sWas[PUTS];
static u8 sPuts, sWasN, sT;                 // sT: 0 = resting
static u16 sWait;
static s8 sTipX, sTipY;

static u16 Rest(int landed)                 // frames between two: ~7 s with one scroll, ~2.5 s from nine on
{
    s32 f = 420 - 35 * (landed - 1);
    if (f < 150)
        f = 150;
    return (u16)(f * 4 / 5 + (s32)Rng_Range((u32)(f * 2 / 5)));
}

void Glint_Colours(u16 *pal)
{
    pal[GLINT_WHITE] = RGB15(31, 31, 31);
    pal[GLINT_LIGHT] = RGB15(31, 30, 19);
    pal[GLINT_GOLD] = RGB15(31, 25, 8);
}

void Glint_Off(void)
{
    sT = 0;
    sPuts = 0;
}

static inline u32 At(s32 x, s32 y) { return (u32)(((y >> 3) * 8 + (x >> 3)) * 64 + (y & 7) * 8 + (x & 7)); }

static void Dot(const u8 *cell, s32 x, s32 y, u8 c)
{
    if ((u32)x >= CELL || (u32)y >= CELL)
        return;
    u32 i = At(x, y);
    int k = 0;
    while (k < sPuts && sPut[k].at != i >> 1)
        k++;
    if (k == sPuts) {
        if (sPuts == PUTS)
            return;
        sPut[k].at = (u16)(i >> 1);
        sPut[k].val = ((const u16 *)cell)[i >> 1];
        sPuts++;
    }
    sPut[k].val = i & 1 ? (u16)((sPut[k].val & 0xFF) | c << 8) : (u16)((sPut[k].val & 0xFF00) | c);
}

void Glint_Tick(const u8 *cell, u8 bank, int landed)
{
    sPuts = 0;
    if (landed <= 0) {
        sT = 0;
        sWait = 0;
        return;
    }
    if (!sT) {
        if (!sWait)
            sWait = Rest(landed);
        if (--sWait)
            return;
    }
    if (++sT > RUN + SPARK) {
        sT = 0;
        return;
    }
    if (sT > RUN) {                         // off the tip: one spark up and out, one down
        s32 k = sT - RUN;
        if (k < SPARK - 2)
            Dot(cell, sTipX + (sTipX < CELL / 2 ? -1 : 1) * (1 + k / 4), sTipY - 1 - k / 5, k < 6 ? GLINT_LIGHT : GLINT_GOLD);
        if (k > 2)
            Dot(cell, sTipX + (sTipX < CELL / 2 ? 1 : -1), sTipY + k / 3, k < 8 ? GLINT_LIGHT : GLINT_GOLD);
        return;
    }
    static u8 px[1024], py[1024];           // the weapon's pixels in this frame
    s32 n = 0, mx = 0, my = 0;
    const u32 *w = (const u32 *)cell;
    for (u32 t = 0; t < 64; t++)
        for (u32 r = 0; r < 16; r++, w++) {
            if (!*w)
                continue;
            const u8 *b = (const u8 *)w;
            for (u32 q = 0; q < 4; q++)
                if ((b[q] >> 4) == bank && n < 1024) {
                    px[n] = (u8)((t & 7) * 8 + (r & 1) * 4 + q);
                    py[n] = (u8)((t >> 3) * 8 + (r >> 1));
                    mx += px[n];
                    my += py[n];
                    n++;
                }
        }
    if (n < MIN_PIXELS) {                   // out of sight (a rope, a pose that hides it): over
        sT = 0;
        return;
    }
    mx /= n;
    my /= n;
    s32 a = 0, z = 0, far = -1;             // its two ends: the pixel farthest from the middle, and the one farthest from that
    for (s32 i = 0; i < n; i++) {
        s32 d = (px[i] - mx) * (px[i] - mx) + (py[i] - my) * (py[i] - my);
        if (d > far) far = d, a = i;
    }
    far = -1;
    for (s32 i = 0; i < n; i++) {
        s32 d = (px[i] - px[a]) * (px[i] - px[a]) + (py[i] - py[a]) * (py[i] - py[a]);
        if (d > far) far = d, z = i;
    }
    #define FROM_HAND(i) ((px[i] - 32) * (px[i] - 32) + (py[i] - 44) * (py[i] - 44))
    if (FROM_HAND(a) > FROM_HAND(z)) {      // from the hand out
        s32 s = a; a = z; z = s;
    }
    s32 vx = px[z] - px[a], vy = py[z] - py[a], len = vx * vx + vy * vy;
    if (!len) {
        sT = 0;
        return;
    }
    s32 at = len * sT / RUN, cx = 0, cy = 0, c = 0, band = len / 12 + 1;
    for (s32 i = 0; i < n; i++) {           // the middle of the weapon there
        s32 p = (px[i] - px[a]) * vx + (py[i] - py[a]) * vy - at;
        if (p < band && p > -band)
            cx += px[i], cy += py[i], c++;
    }
    if (c)
        cx /= c, cy /= c;
    else
        cx = px[a] + vx * sT / RUN, cy = py[a] + vy * sT / RUN;
    s32 best = 0, near = 1 << 20;           // ... on the weapon itself (a bow, a scythe: its middle is thin air)
    for (s32 i = 0; i < n; i++) {
        s32 d = (px[i] - cx) * (px[i] - cx) + (py[i] - cy) * (py[i] - cy);
        if (d < near) near = d, best = i;
    }
    s32 x = px[best], y = py[best];
    sTipX = (s8)x;
    sTipY = (s8)y;
    s32 arm = sT < 5 ? 1 : 2;
    for (s32 k = arm; k; k--) {
        u8 col = k == 2 ? GLINT_GOLD : GLINT_LIGHT;
        Dot(cell, x - k, y, col);
        Dot(cell, x + k, y, col);
        Dot(cell, x, y - k, col);
        Dot(cell, x, y + k, col);
    }
    Dot(cell, x, y, GLINT_WHITE);
}

void Glint_Upload(const u8 *cell, u16 *vram, bool fresh)
{
    if (!fresh)
        for (int k = 0; k < sWasN; k++)
            vram[sWas[k].at] = ((const u16 *)cell)[sWas[k].at];
    for (int k = 0; k < sPuts; k++)
        vram[sPut[k].at] = sPut[k].val;
    memcpy(sWas, sPut, sizeof sPut);
    sWasN = sPuts;
}
