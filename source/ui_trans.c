// Themed page turns (see ui_trans.h). How it works on the hardware:
//   - Sub BG3 becomes an extended-rotation tile layer (8bpp tiles, 16-bit map, BG ext palette slot 3 in VRAM bank
//     H) for the turn's sheet: the tiles go into bank C slots nothing else uses while the turn runs (the pools),
//     the map at map base 3 (6 KB). The page's own BG3 set-up (the World Map's bitmap) is put back at the end.
//   - The main loop builds a table of 193 UiTrLines (the sub registers 0x0E..0x57 for each scanline) once a frame;
//     a VBlank IRQ swaps it in, writes line 0 and re-arms an HBlank DMA (channel TR_DMA, repeat, 37 halfwords per
//     line). The IRQ does it even when the main loop stalls (a page build), so the last frame just repeats.
//   - The theme's frame() fills the table: windows 0 / 1 + outside carve the screen into the sheet, its shadow and
//     the page; per-line BG3 affine bends / folds / scales the sheet; per-line fades shade it.
#include "ui_trans.h"
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "asset.h"
#include "log.h"
#include "sfx.h"
#include "testmode.h"

#define TR_DMA 1
#define TR_DMA_BD 2                     // the per-line backdrop colour (optional: UiTrCtx.grad)
#define TR_PAGE_ROOM (21 * 1024)       // a page's backdrop (20.4 KB, ui/bd_*.bin), in one block
#define LINES 193
#define NREG 37
#define REGS ((vu16 *)0x0400100E)
// The sheet's map: map base 4 (8..10 KB of bank C). Not just any free 2 KB: libnds' bgGetGfxPtr() for a bitmap
// BG reads the base from BG3CNT itself, and while a turn runs BG3CNT holds the sheet's set-up. With map base 4 it
// still says "64 KB", where the World Map / minigame bitmaps live, so a page building its bitmap under the cover
// writes it to the right place (with base 3 the map landed 16 KB low, over the text canvas and the gap pool).
#define SHEET_MAP_BASE 4
#define MIP_MAP_BASE 5                  // a second sheet's map (the spec player's mip): 10..12 KB, in the gap pool,
                                        // which only the World Map uses (never with a wide-pool theme)
#define OWN_DISP (DISPLAY_WIN0_ON | DISPLAY_WIN1_ON | DISPLAY_SPR_WIN_ON | DISPLAY_BG3_ACTIVE | DISPLAY_BG_EXT_PALETTE)
#define RUN_DISP (DISPLAY_WIN0_ON | DISPLAY_WIN1_ON | DISPLAY_BG3_ACTIVE | DISPLAY_BG_EXT_PALETTE)
#define EXTPAL_BG3 ((u16 *)VRAM_H + 3 * 4096)   // bank H as LCD: slot 3 (BG3), 16 palettes of 256
#define MAXPAL 2

_Static_assert(sizeof(UiTrLine) == NREG * 2, "UiTrLine = sub registers 0x0E..0x57");
static const UiTrTheme *sTheme;         // the turn running

void Ui_SubWindowShadow(u16 h[2], u16 v[2]);     // ui_sub.c
const UiPageDef *Ui_SettingsPage(void);

// ------------------------------------------------------------------ maths

static const u16 kSin[257] = {
    0, 25, 50, 75, 101, 126, 151, 176, 201, 226, 251, 276, 301, 326, 351, 376,
    401, 426, 451, 476, 501, 526, 551, 576, 601, 626, 651, 675, 700, 725, 750, 774,
    799, 824, 848, 873, 897, 922, 946, 971, 995, 1020, 1044, 1068, 1092, 1117, 1141, 1165,
    1189, 1213, 1237, 1261, 1285, 1309, 1332, 1356, 1380, 1404, 1427, 1451, 1474, 1498, 1521, 1544,
    1567, 1591, 1614, 1637, 1660, 1683, 1706, 1729, 1751, 1774, 1797, 1819, 1842, 1864, 1886, 1909,
    1931, 1953, 1975, 1997, 2019, 2041, 2062, 2084, 2106, 2127, 2149, 2170, 2191, 2213, 2234, 2255,
    2276, 2296, 2317, 2338, 2359, 2379, 2399, 2420, 2440, 2460, 2480, 2500, 2520, 2540, 2559, 2579,
    2598, 2618, 2637, 2656, 2675, 2694, 2713, 2732, 2751, 2769, 2788, 2806, 2824, 2843, 2861, 2878,
    2896, 2914, 2932, 2949, 2967, 2984, 3001, 3018, 3035, 3052, 3068, 3085, 3102, 3118, 3134, 3150,
    3166, 3182, 3198, 3214, 3229, 3244, 3260, 3275, 3290, 3305, 3320, 3334, 3349, 3363, 3378, 3392,
    3406, 3420, 3433, 3447, 3461, 3474, 3487, 3500, 3513, 3526, 3539, 3551, 3564, 3576, 3588, 3600,
    3612, 3624, 3636, 3647, 3659, 3670, 3681, 3692, 3703, 3713, 3724, 3734, 3745, 3755, 3765, 3775,
    3784, 3794, 3803, 3812, 3822, 3831, 3839, 3848, 3857, 3865, 3873, 3881, 3889, 3897, 3905, 3912,
    3920, 3927, 3934, 3941, 3948, 3954, 3961, 3967, 3973, 3979, 3985, 3991, 3996, 4002, 4007, 4012,
    4017, 4022, 4027, 4031, 4036, 4040, 4044, 4048, 4052, 4055, 4059, 4062, 4065, 4068, 4071, 4074,
    4076, 4079, 4081, 4083, 4085, 4087, 4088, 4090, 4091, 4092, 4093, 4094, 4095, 4095, 4096, 4096,
    4096,
};

int UiTr_Sin(int a)
{
    a &= 1023;
    if (a < 256) return kSin[a];
    if (a < 512) return kSin[512 - a];
    if (a < 768) return -kSin[a - 512];
    return -kSin[1024 - a];
}

int UiTr_EaseOut(int t)
{
    int u = 4096 - t;
    return 4096 - ((u * u) >> 12) * u / 4096;
}

int UiTr_Smooth(int t) { return ((t * t) >> 12) * (3 * 4096 - 2 * t) >> 12; }

u16 UiTr_Win(int a, int b)
{
    if (a < 0) a = 0;
    if (b > 256) b = 256;
    if (a >= 256 || b <= a)
        return 0;                       // x1 == x2: empty
    return (u16)((a << 8) | (b & 255)); // x2 = 256 -> 0: to the right edge
}

void UiTr_Sheet(UiTrLine *l, s32 u0, s32 v0, s32 du, s32 dv)
{
    l->pa = (s16)du;
    l->pb = 0;
    l->pc = (s16)dv;
    l->pd = 256;
    l->xl = (u16)u0;
    l->xh = (u16)(u0 >> 16);
    l->yl = (u16)v0;
    l->yh = (u16)(v0 >> 16);
}

// ------------------------------------------------------------------ the parchment page turn
// A sheet hinged on the screen's left edge. Cover: it swings down from upright onto the screen, the free edge
// sweeping left to right, the corners trailing the middle (the air bends it), bigger near the free edge
// (perspective: that edge is nearer the eye), darker while it stands up; its shadow runs ahead on the page.
// Reveal: the bottom corner peels up first and the sheet swings back to the left, uncovering the page.
// Same maths as tools/trans_sim.py (parch_*), which renders it offline.
#define PARCH_FOCAL (3 * 256)
#define PARCH_LAYERS (L_BG0 | L_BG1 | L_BG2 | L_BG3)
#define FADE_BLACK (3 << 6)
#define FADE_WHITE (2 << 6)

static void ParchLine(UiTrLine *l, int y, int e, int k, bool only, int curl)
{
    if (e < 3)
        return;                         // gone (the pre-filled line shows the page)
    if (e > 1024)
        e = 1024;
    s32 ve = 96 * 256 + (y - 96) * 256 * 4096 / k;          // texel row at the free edge (8.8)
    UiTr_Sheet(l, 0, y << 8, (256 << 8) / e, (ve - (y << 8)) / e);
    u8 layers = only ? L_BG3 : PARCH_LAYERS;              // the page shows through the torn edge's gaps
    if (e >= 256) {
        l->winout = layers;
    } else {
        l->win0h = UiTr_Win(0, e - curl);   // the last `curl` px of the sheet go to window 1 (ParchShadow)
        l->winin = layers;
        l->winout = L_PAGE;
    }
}

// Window 1 runs from `curl` px inside the sheet's free edge (its trailing edge, turning away from the light) across
// its shadow on the page, darkened as one: no hard step where the sheet meets its shadow. The shadow's far edge
// moves out by `feather` px on every other frame (a temporal dither: on the LCD that band reads as half as dark,
// a soft fall-off; alternating lines instead read as stripes).
static void ParchShadow(UiTrLine *l, int e, int w, int dark, int curl, int feather)
{
    if (e < 3 || e >= 256 || w <= 0)
        return;
    l->win1h = UiTr_Win(e - curl, e + w + feather);
    l->winin |= (L_PAGE | L_BG3 | L_FX) << 8;
    l->bldcnt = FADE_BLACK | L_PAGE | L_BG3;
    l->bldy = (u16)dark;
}

static void SheetFlat(UiTrCtx *c)       // the hold: the sheet alone, flat
{
    for (int y = 0; y < 192; y++)
        ParchLine(&c->ln[y], y, 256, 4096, true, 0);
    c->bright = 256;
}

static void ParchFrame(UiTrCtx *c)
{
    bool out = c->phase == UI_TRP_OUT;
    if (c->phase == UI_TRP_HOLD || (out && c->step >= c->steps)) {
        SheetFlat(c);
        return;
    }
    int a = out ? 256 - UiTr_EaseOut(c->t) * 256 / 4096   // 256 = upright .. 0 = flat
                : ((c->t * c->t) >> 12) * 256 >> 12;       // lifts gently, then whips over
    int co = UiTr_Cos(a), si = UiTr_Sin(a);
    int ec = 256 * co / 4096;                               // the free edge, centre line
    int k = PARCH_FOCAL * 4096 / (PARCH_FOCAL - 256 * si / 4096);
    int bend = out ? 34 * UiTr_Sin(a * 2) / 4096 : 46 * UiTr_Sin(a * 2) / 4096 + 10 * si / 4096;
    c->bright = (s16)(120 + 136 * co / 4096);
    int sw = 4 + 22 * si / 4096, sd = 9 - 4 * si / 4096;
    int curl = 2 + 12 * si / 4096, feather = (c->step & 1) ? 4 + 10 * si / 4096 : 0;
    for (int y = 0; y < 192; y++) {
        int off;
        if (out) {
            int u = (y - 96) * 4096 / 96;
            off = bend * ((u * u) >> 12) / 4096 + bend * u / (4096 * 5);
        } else {
            int v = y * 4096 / 191;
            off = bend * ((v * v) >> 12) / 4096;
        }
        int e = ec - off;
        ParchLine(&c->ln[y], y, e, k, false, curl);
        ParchShadow(&c->ln[y], e, sw, sd, curl, feather);
    }
}

// ------------------------------------------------------------------ the World Map: unfold, turn over
// Cover: the folded map (6 accordion panels of 32 px) drops open from the top, each panel a little after the one
// above; tilted panels are foreshortened (rows squeezed), the valley rows sit further away (narrower) and the
// panels facing down are shaded (fade to black), the ones facing up lit (fade to white): per-row shading. A soft
// shadow falls on the page under the sheet's lower edge. Reveal: the sheet is turned over about its middle (rows
// squeezed toward the centre line, darkening edge-on, the desk around it) and the map page comes up on the other
// side, every layer's rows remapped the same way.
#define MAP_PANELS 6
#define MAP_PANEL_H 32

static void MapOut(UiTrCtx *c)
{
    if (c->step >= c->steps) {
        SheetFlat(c);
        return;
    }
    int y0[MAP_PANELS], h[MAP_PANELS], ang[MAP_PANELS], yy = 0;
    for (int k = 0; k < MAP_PANELS; k++) {
        int q = (c->t - k * 330) * 4096 / (4096 - (MAP_PANELS - 1) * 330);
        q = q < 0 ? 0 : q > 4096 ? 4096 : q;
        ang[k] = 238 - UiTr_EaseOut(q) * 238 / 4096;        // ~84 degrees folded .. flat
        h[k] = MAP_PANEL_H * UiTr_Cos(ang[k]) / 4096;
        y0[k] = yy;
        yy += h[k];
    }
    int bottom = yy, k = 0;
    c->bright = 256;
    for (int y = 0; y < 192; y++) {
        UiTrLine *l = &c->ln[y];
        if (y >= bottom) {
            int d = y - bottom;
            if (d < 8) {                                    // soft shadow under the sheet
                l->winout = L_PAGE | L_FX;
                l->bldcnt = FADE_BLACK | L_PAGE;
                l->bldy = (u16)((8 - d) * 9 / 8);
            }
            continue;
        }
        while (k < MAP_PANELS - 1 && y >= y0[k] + h[k])
            k++;
        int hk = h[k] > 0 ? h[k] : 1, dy = y - y0[k];
        s32 v = ((k * MAP_PANEL_H) << 8) + (dy << 8) * MAP_PANEL_H / hk;
        int frac = dy * 4096 / hk, depth = UiTr_Sin(ang[k]);
        int z = ((k & 1) ? 4096 - frac : frac) * depth / 4096 * 40 / 4096;   // 0..40 px away from the eye
        int scale = 4096 * 640 / (640 + z);
        int pa = 256 * 4096 / scale;
        UiTr_Sheet(l, (128 << 8) - 128 * pa, v, pa, 0);
        int half = 128 * scale / 4096;
        u8 layers = PARCH_LAYERS | L_FX;
        if (half >= 128) {
            l->winout = layers;
        } else {
            l->win0h = UiTr_Win(128 - half, 128 + half);
            l->winin = layers;
        }
        if (!(k & 1)) {                                     // faces the light: a touch brighter at its top
            l->bldcnt = FADE_WHITE | L_BG3;
            l->bldy = (u16)(depth * 5 / 4096 * (4096 - frac) / 4096);
        } else {                                            // faces away: darker toward the valley crease
            l->bldcnt = FADE_BLACK | L_BG3;
            l->bldy = (u16)(depth * 10 / 4096 * (2048 + frac / 2) / 4096);
        }
    }
}

static void MapIn(UiTrCtx *c)
{
    int a = (c->t + UiTr_Smooth(c->t)) * 256 / 4096;     // 0 .. 512 (half a turn)
    int co = UiTr_Cos(a), ac = co < 0 ? -co : co;
    int dark = (4096 - ac) * 12 / 4096;
    c->bright = 256;
    for (int y = 0; y < 192; y++) {
        UiTrLine *l = &c->ln[y];
        l->winout = 0;                                      // the desk (backdrop)
        if (ac < 40)
            continue;
        s32 v = 96 * 256 + (y - 96) * 256 * 4096 / ac;
        if (v < 0 || v >= 192 * 256)
            continue;
        l->bldy = (u16)dark;
        if (co > 0) {                                       // still the back: the sheet
            UiTr_Sheet(l, 0, v, 256, 0);
            l->winout = L_BG3 | L_FX;
            l->bldcnt = FADE_BLACK | L_BG3;
        } else {                                            // the face: the page, its rows remapped
            int dv = (v >> 8) - y;
            for (int i = 0; i < 3; i++)
                l->ofs[i * 2 + 1] = (u16)(c->page.ofs[i * 2 + 1] + dv);
            u8 layers = L_BG0 | L_BG1 | L_BG2;
            if (c->pageBg3) {
                l->bg3cnt = c->pageCnt;
                UiTr_Sheet(l, bgState[7].scrollX, bgState[7].scrollY + v, 256, 0);
                layers |= L_BG3;
            }
            l->winout = layers | L_FX;
            l->bldcnt = FADE_BLACK | layers;
        }
    }
}

static void MapFrame(UiTrCtx *c)
{
    if (c->phase == UI_TRP_OUT)
        MapOut(c);
    else if (c->phase == UI_TRP_IN)
        MapIn(c);
    else
        SheetFlat(c);
}

static void SpecFrame(UiTrCtx *c);
static bool SpecLoad(UiTrCtx *c);
static void SpecUnload(UiTrCtx *c);
static const UiTrTheme kBag = { "tr_bag", UI_TR_POOL_WIDE, 0, 0, true, SpecFrame, SpecLoad, SpecUnload, "tp_bag", 2 };
static const UiTrTheme kMirror = { "tr_mirror", UI_TR_POOL_WIDE, 0, 0, true, SpecFrame, SpecLoad, SpecUnload, "tp_mirror", 3 };
static const UiTrTheme kMarket = { "tr_market", UI_TR_POOL_WIDE, 0, 0, true, SpecFrame, SpecLoad, SpecUnload, "tp_market", 4 };
static const UiTrTheme kGloves = { "tr_gloves", UI_TR_POOL_WIDE, 0, 0, true, SpecFrame, SpecLoad, SpecUnload, "tp_gloves", 5 };
static const UiTrTheme kParchment = { "tr_parch", UI_TR_POOL_WIDE, 10, 11, false, ParchFrame, NULL, NULL, NULL, 0 };
static const UiTrTheme kMapFold = { "tr_mapback", UI_TR_POOL_GAP, 12, 12, false, MapFrame, NULL, NULL, NULL, 1 };

// page -> theme (+ the art patch over its sheet: the page's wax seal). page NULL = Settings (ui_sub.c's own page).
static const struct { const UiPageDef *page; const UiTrTheme *theme; const char *patch; } kThemes[] = {
    { &gPageQuests, &kParchment, "tr_seal_quests" },
    { &gPageSkills, &kParchment, "tr_seal_skills" },
    { &gPageJournal, &kParchment, "tr_seal_journal" },
    { NULL, &kParchment, "tr_seal_options" },
    { &gPageWorld, &kMapFold, "tr_seal_map" },
    { &gPageBag, &kBag, NULL },
    { &gPageEquip, &kMirror, NULL },
    { &gPageMarket, &kMarket, NULL },
    { &gPageLife, &kGloves, NULL },
};

// ------------------------------------------------------------------ engine state

enum { IRQ_IDLE, IRQ_RUN, IRQ_STOP, IRQ_DONE };
static UiTrCtx sC;
static bool sActive;
static UiTrLine *sBuf[2];               // LINES lines, then LINES u16 backdrop colours
#define GRAD(b) ((u16 *)((b) + LINES))
static volatile bool sGradNext, sGradFront;
static UiTrLine *volatile sFront, *volatile sNext;
static volatile u8 sIrq;
static UiTrLine sFinal;
static volatile u16 sBackdrop;
static u16 sPal[MAXPAL][256], sPalOut[MAXPAL][256];
static u8 sNpal;
static s16 sBright;
static volatile bool sPalDirty;
static u16 sTilesUsed;
static u16 sWideHigh;                   // wide-pool tiles written since the last clear (PoolClear wipes only those)
// the work space of a turn's load, on the heap for that long only (8 KB of static RAM before: the King's fight
// was short of a block for a page's own art)
typedef struct { u16 sheet[32 * 32], mip[32 * 32], map[32 * 32]; u32 bounce[32 * 16]; } TrWork;     // 32 tiles at a time
static TrWork *sWk;
static struct { u32 disp; u16 winin, winout, bldcnt, pal0, bg3cnt; } sSaved;
static u8 sHeldDirty;                   // libnds bgState dirty flags held back while the turn owns the registers
static bool sPageBg3;
static bool sMaskOam;                   // the page's sprites are hidden (it builds under the cover)
static u16 sPageCnt;
#ifdef UI_TR_SLOW
static u8 sSlow;                        // test builds: each step held UI_TR_SLOW frames (recording)
#endif

// pools: the tile slots a sheet may use (tile base, slot ranges)
// WIDE: tile base 3 (48 KB), slots 128..1023 = 56..112 KB (nothing there while home / a non-BG3 page shows).
// GAP: tile base 0, the unused gaps below 64 KB: 10..16 KB (after the maps: UI 0, text 1, icons 2, the sheet's 4),
// 18..24 KB (after the UI 9-slices), 29.5..32 KB (after the icon slots), 56..64 KB (after the text canvas).
static const u16 kPoolGap[][2] = { { 160, 256 }, { 288, 384 }, { 472, 512 }, { 896, 1024 } };
// MIP (a wide-pool theme's second, half-size sheet): the gap pool's slots the wide pool and the mip's own map
// (map base 5 = slots 160..191) don't touch: 12..16, 18..24, 29.5..32 KB, 200 tiles, tile base 0.
static const u16 kPoolMip[][2] = { { 192, 256 }, { 288, 384 }, { 472, 512 }, { 0, 0 } };

static u16 PoolSize(u8 pool) { return pool == UI_TR_POOL_WIDE ? 896 : pool == UI_TR_POOL_MIP ? 200 : 360; }

static void PoolClear(u8 pool)          // no leftovers: the pages that borrow 64..128 KB expect it clean
{
    u8 *v = (u8 *)BG_GFX_SUB;
    dmaFillWords(0, v + SHEET_MAP_BASE * 0x800, 0x800);
    if (pool == UI_TR_POOL_WIDE) {
        dmaFillWords(0, v + MIP_MAP_BASE * 0x800, 0x800);
        // only the slots this turn's sheet wrote: the Free Market page keeps its stall scene's tiles
        // at 104..128 KB, built under the Market turn's 768-tile sheet (56..104 KB) and still on screen after it
        dmaFillWords(0, v + 56 * 1024, sWideHigh * 64u);
        sWideHigh = 0;
        for (int r = 0; r < 3; r++)
            dmaFillWords(0, v + kPoolMip[r][0] * 64, (kPoolMip[r][1] - kPoolMip[r][0]) * 64);
        return;
    }
    for (int r = 0; r < 4; r++)
        dmaFillWords(0, v + kPoolGap[r][0] * 64, (kPoolGap[r][1] - kPoolGap[r][0]) * 64);
}

static u16 PoolSlot(u8 pool, u16 i)
{
    if (pool == UI_TR_POOL_WIDE)
        return (u16)(128 + i);
    const u16 (*t)[2] = pool == UI_TR_POOL_MIP ? kPoolMip : kPoolGap;
    for (int r = 0; r < 4; r++) {
        u16 n = t[r][1] - t[r][0];
        if (i < n)
            return (u16)(t[r][0] + i);
        i -= n;
    }
    return 0;
}

static u8 PoolTileBase(u8 pool) { return pool == UI_TR_POOL_WIDE ? 3 : 0; }

// ------------------------------------------------------------------ the IRQ: swap the table in, re-arm the DMA

static void TrIrq(void)
{
    u8 st = sIrq;
    if (st == IRQ_RUN) {
        DMA_CR(TR_DMA) = 0;
        DMA_CR(TR_DMA_BD) = 0;
        if (sNext) {
            sFront = sNext;
            sGradFront = sGradNext;
            sNext = NULL;
        }
        if (!sFront)
            return;
        if (sPalDirty) {
            vramSetBankH(VRAM_H_LCD);
            u32 *d = (u32 *)EXTPAL_BG3;
            const u32 *s = (const u32 *)sPalOut;
            for (int i = 0; i < sNpal * 128; i++)
                d[i] = s[i];
            vramSetBankH(VRAM_H_SUB_BG_EXT_PALETTE);
            sPalDirty = false;
        }
        REG_DISPCNT_SUB = (REG_DISPCNT_SUB & ~OWN_DISP) | RUN_DISP;
        BG_PALETTE_SUB[0] = sBackdrop;
        const u16 *s = (const u16 *)sFront;
        for (int i = 0; i < NREG; i++)
            REGS[i] = s[i];
        DMA_SRC(TR_DMA) = (u32)(sFront + 1);
        DMA_DEST(TR_DMA) = (u32)REGS;
        DMA_CR(TR_DMA) = DMA_ENABLE | DMA_REPEAT | DMA_START_HBL | DMA_16_BIT | DMA_DST_RESET | DMA_SRC_INC | NREG;
        if (sGradFront) {
            const u16 *g = GRAD(sFront);
            BG_PALETTE_SUB[0] = g[0];
            DMA_SRC(TR_DMA_BD) = (u32)(g + 1);
            DMA_DEST(TR_DMA_BD) = (u32)BG_PALETTE_SUB;
            DMA_CR(TR_DMA_BD) = DMA_ENABLE | DMA_REPEAT | DMA_START_HBL | DMA_16_BIT | DMA_DST_FIX | DMA_SRC_INC | 1;
        }
    } else if (st == IRQ_STOP) {
        DMA_CR(TR_DMA) = 0;
        DMA_CR(TR_DMA_BD) = 0;
        const u16 *s = (const u16 *)&sFinal;
        for (int i = 0; i < NREG; i++)
            REGS[i] = s[i];
        REG_DISPCNT_SUB = (REG_DISPCNT_SUB & ~OWN_DISP) | sSaved.disp;
        BG_PALETTE_SUB[0] = sSaved.pal0;
        sIrq = IRQ_DONE;
    }
}

void UiTrans_Irq(void)
{
    irqSet(IRQ_VBLANK, TrIrq);
    irqEnable(IRQ_VBLANK);
}

void UiTrans_Init(void)
{
    vramSetBankH(VRAM_H_SUB_BG_EXT_PALETTE);
    UiTrans_Irq();
}

// ------------------------------------------------------------------ art

static void UploadPalettes(void)        // not shown yet (ext palettes off): any time
{
    vramSetBankH(VRAM_H_LCD);
    u32 *d = (u32 *)EXTPAL_BG3;
    const u32 *s = (const u32 *)sPal;
    for (int i = 0; i < sNpal * 128; i++)
        d[i] = s[i];
    vramSetBankH(VRAM_H_SUB_BG_EXT_PALETTE);
    sBright = 256;
}

static void ScalePalettes(s16 bright)
{
    for (int p = 0; p < sNpal; p++)
        for (int i = 0; i < 256; i++) {
            u16 c = sPal[p][i];
            int r = (c & 31) * bright >> 8, g = ((c >> 5) & 31) * bright >> 8, b = ((c >> 10) & 31) * bright >> 8;
            sPalOut[p][i] = (u16)((r > 31 ? 31 : r) | (g > 31 ? 31 : g) << 5 | (b > 31 ? 31 : b) << 10);
        }
    sBright = bright;
    sPalDirty = true;
}

// ui/trans.raw (tools/trans_art.py): "TRA1", u16 count, u16, count x {char name[24], u32 off, u32 size}, the TRS1
// blobs. Uncompressed, read through one Asset_ReadAt handle: the tiles go straight from the file to VRAM through a
// small bounce buffer (no unpack, no 50 KB buffer: the parchment loads in a few ms instead of ~33).
#define TR_RAW "ui/trans.raw"
#define TR_DIR_MAX 24
static struct { char name[24]; u32 off, size; } sDir[TR_DIR_MAX];
static u16 sDirN;

static bool DirFind(const char *name, u32 *off, u32 *size)
{
    if (!sDirN) {
        u8 h[8];
        if (!Asset_ReadAt(TR_RAW, 0, h, 8) || memcmp(h, "TRA1", 4))
            return false;
        u16 n = (u16)(h[4] | h[5] << 8);
        if (n > TR_DIR_MAX)
            n = TR_DIR_MAX;
        if (!Asset_ReadAt(TR_RAW, 8, sDir, n * sizeof sDir[0]))
            return false;
        sDirN = n;
    }
    for (int i = 0; i < sDirN; i++)
        if (!strncmp(sDir[i].name, name, sizeof sDir[i].name)) {
            *off = sDir[i].off;
            if (size)
                *size = sDir[i].size;
            return true;
        }
    return false;
}

// One TRS1 sheet: its tiles into the pool after the ones already there, its map entries into mapRam (rectangle
// rx, ry, rw, rh), its palettes into sPal[palBase..].
enum { SHEET_BASE, SHEET_PATCH, SHEET_SECOND };
// mode: SHEET_BASE = the first sheet (tiles from slot 0, a fresh map); SHEET_PATCH = over the map, tiles appended;
// SHEET_SECOND = tiles appended, its own fresh map (`map`): a second sheet BG3 can switch to per line (the mip).
static bool LoadSheet(const char *name, u8 pool, u8 mode, u16 *mapRam)
{
    bool base = mode == SHEET_BASE;
    static u8 h[16] ALIGN(4);
    u16 *map = sWk->map;
    u32 *bounce = sWk->bounce;
    u32 off;
    if (!DirFind(name, &off, NULL) || !Asset_ReadAt(TR_RAW, off, h, 16) || memcmp(h, "TRS1", 4) || h[4] != pool)
        return false;
    u8 palBase = h[5], npal = h[6];
    u16 ntiles = (u16)(h[8] | h[9] << 8);
    u8 rx = h[12], ry = h[13], rw = h[14], rh = h[15];
    u16 first = base || pool == UI_TR_POOL_MIP ? 0 : sTilesUsed;     // (the mip pool is a sheet of its own)
    if (palBase + npal > MAXPAL || first + ntiles > PoolSize(pool) || rx + rw > 32 || ry + rh > 32)
        return false;
    off += 16;
    if (!Asset_ReadAt(TR_RAW, off, sPal[palBase], npal * 512u))
        return false;
    off += npal * 512u;
    if (!Asset_ReadAt(TR_RAW, off, map, rw * rh * 2u))
        return false;
    off += rw * rh * 2u;
    if (palBase + npal > sNpal)
        sNpal = (u8)(palBase + npal);
    u8 *vbase = (u8 *)BG_GFX_SUB + PoolTileBase(pool) * 0x4000;
    if (pool == UI_TR_POOL_WIDE && first + ntiles > sWideHigh)
        sWideHigh = (u16)(first + ntiles);
    for (u16 i = 0; i < ntiles; i += 32) {
        u16 n = ntiles - i < 32 ? ntiles - i : 32;
        if (!Asset_ReadAt(TR_RAW, off + i * 64u, bounce, n * 64u))
            return false;
        for (u16 k = 0; k < n; k++) {
            u32 *d = (u32 *)(vbase + PoolSlot(pool, (u16)(first + i + k)) * 64);
            for (int w = 0; w < 16; w++)
                d[w] = bounce[k * 16 + w];
        }
    }
    if (mode != SHEET_PATCH) {
        u16 clear = PoolSlot(pool, first);                  // tile 0 of a whole sheet is the clear one
        for (int i = 0; i < 32 * 32; i++)
            mapRam[i] = clear;
    }
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++) {
            u16 e = map[y * rw + x];
            mapRam[(ry + y) * 32 + rx + x] = (u16)(PoolSlot(pool, (u16)(first + (e & 0x3FF))) | (e & 0xFC00));
        }
    if (pool != UI_TR_POOL_MIP)
        sTilesUsed = (u16)(first + ntiles);
    return true;
}

// ------------------------------------------------------------------ the spec player (Bag, Hero, Market, Life)
// The art themes (tools/trans_art_props.py) are per-frame specs baked by tools/trans_spec.py into a TRP1
// program in ui/trans.raw: one record per 60 fps frame (BG3 transform + per-line wave / row window, window 0 as a
// rectangle or an iris circle, the layers inside / outside, the blend, the backdrop) and its sprites (asset,
// frame, centre in 1/16 px, scale 8.8, rotation /1024, under / over BG3, hflip). The frames before the hold are
// the cover (the last cover step shows the first hold frame, so the cover ends covered), the hold frames cycle
// while the page builds, the rest is the reveal. Sprites: one shared 256-colour palette (sub sprite ext palette
// UI_TR_OBJ_PAL), cut at pack time into hardware-size pieces (64x64 quads, overlapping, for bigger cells: one
// affine matrix for all of a cell's quads); small assets keep every frame in VRAM, big ones two flip slots.
typedef struct { u8 nf, npieces, firstPiece, resident; u16 cw, ch; } TpAsset;
typedef struct { u8 dx, dy, size, _p; } TpPiece;
typedef struct {
    u8 flags, nspr, winIn, winOut;
    s16 w[4];                           // rect x0, y0, x1, y1 / iris cx, cy, r
    u16 bldcnt, bldalpha, bldy, backdrop;
    s16 pa, pb, pc, pd;                 // BG3, 8.8
    s32 x0, y0;                         // the texel at screen (0, 0), 8.8
    s16 waveAmp;                        // 8.8 px
    u16 wavePeriod, wavePhase;          // px, /1024 of a turn
    s16 rows0, rows1;
    u16 _p;
} TpFrame;
typedef struct { u8 asset, frame, flags, _p; s16 x, y, sx, sy, rot, _q; } TpSprite;
_Static_assert(sizeof(TpFrame) == 48 && sizeof(TpSprite) == 16, "tools/trans_spec.py records");
#define TPF_BG3 1
#define TPF_WIN 2
#define TPF_IRIS 4
#define TPF_WAVE 8
#define TPF_ROWS 16
#define TPF_MIP 64                      // BG3 shrunk a lot: draw the half-size mip sheet (transform already halved)
#define TPS_UNDER 1
#define TPS_HFLIP 2
#define TPS_AFFINE 4
#define TP_ASSETS 8
#define TP_FRAMES 8
#define TP_PIECES 4

static const u8 kSprW[12] = { 8, 16, 32, 64, 16, 32, 32, 64, 8, 8, 16, 32 };
static const u8 kSprH[12] = { 8, 16, 32, 64, 8, 8, 16, 32, 16, 32, 32, 64 };
static const SpriteSize kSprSize[12] = { SpriteSize_8x8, SpriteSize_16x16, SpriteSize_32x32, SpriteSize_64x64,
    SpriteSize_16x8, SpriteSize_32x8, SpriteSize_32x16, SpriteSize_64x32, SpriteSize_8x16, SpriteSize_8x32,
    SpriteSize_16x32, SpriteSize_32x64 };

static struct {
    u8 *file;
    u8 nframes, holdFirst, holdCount, nassets;
    const TpAsset *asset;
    const TpPiece *piece;
    const u32 *frOff, *blobOff;
    const u8 *frames, *blobs;
    u16 blobBase[TP_ASSETS];
    u16 *gfx[TP_ASSETS][TP_FRAMES][TP_PIECES];      // resident: [frame]; flip: [slot]
    s8 slotFrame[TP_ASSETS][2];
    u8 cur[TP_ASSETS];
    u8 lastOam;
    u16 mipCnt;                         // BG3CNT for the mip sheet (0 = none)
} sTp;

static void TpHide(int id)
{
    vu16 *a = (vu16 *)&oamSub.oamMemory[id];
    a[0] = 0x0200;                      // not affine, not shown
    a[1] = 0;
    a[2] = 0;
}

static void TpExpand(int ai, int frame, u16 *const *dst)       // a frame's pieces (sparse tiles) -> VRAM
{
    const TpAsset *a = &sTp.asset[ai];
    for (int p = 0; p < a->npieces; p++) {
        const TpPiece *pc = &sTp.piece[a->firstPiece + p];
        const u8 *b = sTp.blobs + sTp.blobOff[sTp.blobBase[ai] + frame * a->npieces + p];
        u32 lo = b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24, hi = b[4] | b[5] << 8 | b[6] << 16 | (u32)b[7] << 24;
        const u32 *t = (const u32 *)(b + 8);
        u32 *d = (u32 *)dst[p];
        int n = (kSprW[pc->size] / 8) * (kSprH[pc->size] / 8);
        for (int k = 0; k < n; k++, d += 16) {
            bool on = k < 32 ? (lo >> k) & 1 : (hi >> (k - 32)) & 1;
            if (on) {
                for (int w = 0; w < 16; w++)
                    d[w] = t[w];
                t += 16;
            } else {
                for (int w = 0; w < 16; w++)
                    d[w] = 0;
            }
        }
    }
}

static void SpecUnload(UiTrCtx *c)
{
    for (int id = UI_TR_OAM_FIRST; id <= UI_TR_OAM_LAST; id++)
        TpHide(id);
    for (int a = 0; a < TP_ASSETS; a++)
        for (int f = 0; f < TP_FRAMES; f++)
            for (int p = 0; p < TP_PIECES; p++)
                if (sTp.gfx[a][f][p]) {
                    oamFreeGfx(&oamSub, sTp.gfx[a][f][p]);
                    sTp.gfx[a][f][p] = NULL;
                }
    free(sTp.file);
    sTp.file = NULL;
}

static bool SpecLoad(UiTrCtx *c)
{
    u32 off, size;
    memset(&sTp, 0, sizeof sTp);
    if (!DirFind(sTheme->prog, &off, &size) || !(sTp.file = malloc(size)) || !Asset_ReadAt(TR_RAW, off, sTp.file, size)
        || memcmp(sTp.file, "TRP1", 4)) {
        free(sTp.file);
        sTp.file = NULL;
        return false;
    }
    const u8 *f = sTp.file;
    sTp.nframes = f[4];
    sTp.holdFirst = f[5];
    sTp.holdCount = f[6];
    sTp.nassets = f[7];
    u16 npieces = (u16)(f[8] | f[9] << 8), nblobs = (u16)(f[10] | f[11] << 8);
    const u16 *pal = (const u16 *)(f + 16);
    sTp.asset = (const TpAsset *)(f + 16 + 512);
    sTp.piece = (const TpPiece *)(sTp.asset + sTp.nassets);
    u32 at = (16 + 512 + sTp.nassets * sizeof(TpAsset) + npieces * sizeof(TpPiece) + 3) & ~3u;
    const u32 *o = (const u32 *)(f + at);
    sTp.frOff = o + 2;
    sTp.blobOff = sTp.frOff + sTp.nframes;
    sTp.frames = f + o[0];
    sTp.blobs = f + o[1];
    if (sTp.nassets > TP_ASSETS || !sTp.holdCount || sTp.holdFirst + sTp.holdCount > sTp.nframes) {
        SpecUnload(c);
        return false;
    }
    char mipName[24];                   // "<sheet>_mip": a half-size cover for the deep zoom-out frames
    snprintf(mipName, sizeof mipName, "%s_mip", sTheme->sheet);
    if (sTheme->pool == UI_TR_POOL_WIDE && DirFind(mipName, &off, NULL) &&
        LoadSheet(mipName, UI_TR_POOL_MIP, SHEET_SECOND, sWk->mip)) {
        DC_FlushRange(sWk->mip, sizeof sWk->mip);
        dmaCopy(sWk->mip, (u8 *)BG_GFX_SUB + MIP_MAP_BASE * 0x800, sizeof sWk->mip);
        sTp.mipCnt = (u16)(BG_RS_32x32 | BG_MAP_BASE(MIP_MAP_BASE) | BG_TILE_BASE(PoolTileBase(UI_TR_POOL_MIP)) |
                           BG_PRIORITY(0));
    }
    vramSetBankI(VRAM_I_LCD);           // the sprites' palette: sub sprite ext palette UI_TR_OBJ_PAL
    memcpy((u16 *)VRAM_I + UI_TR_OBJ_PAL * 256, pal, 512);
    vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
    u16 blob = 0;
    for (int ai = 0; ai < sTp.nassets; ai++) {
        const TpAsset *a = &sTp.asset[ai];
        sTp.blobBase[ai] = blob;
        blob = (u16)(blob + a->nf * a->npieces);
        int slots = a->resident ? a->nf : 2;
        if (slots > TP_FRAMES || a->npieces > TP_PIECES || blob > nblobs) {
            SpecUnload(c);
            return false;
        }
        for (int s = 0; s < slots; s++) {
            for (int p = 0; p < a->npieces; p++) {
                u16 *g = oamAllocateGfx(&oamSub, kSprSize[sTp.piece[a->firstPiece + p].size], SpriteColorFormat_256Color);
                if (!g) {
                    SpecUnload(c);
                    return false;               // out of sprite VRAM: the fade instead
                }
                sTp.gfx[ai][s][p] = g;
            }
            if (a->resident)
                TpExpand(ai, s, sTp.gfx[ai][s]);
        }
        sTp.slotFrame[ai][0] = sTp.slotFrame[ai][1] = -1;
    }
    c->outSteps = (u8)(sTp.holdFirst + 1);
    c->inSteps = (u8)(sTp.nframes - sTp.holdFirst - sTp.holdCount);
    return true;
}

static int ISqrt(int v)
{
    int r = 0;
    for (int b = 1 << 14; b; b >>= 2) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else {
            r >>= 1;
        }
    }
    return r;
}

static void SpecSprites(const TpFrame *fr)
{
    const TpSprite *s = (const TpSprite *)(fr + 1);
    struct { s16 sx, sy, rot; u8 hf; } mt[UI_TR_MTX_LAST - UI_TR_MTX_FIRST + 1];
    int nm = 0, id = UI_TR_OAM_FIRST;
    for (int k = 0; k < fr->nspr; k++, s++) {
        if (s->asset >= sTp.nassets)
            continue;
        const TpAsset *a = &sTp.asset[s->asset];
        int frame = s->frame < a->nf ? s->frame : 0, slot = frame;
        if (!a->resident) {             // flip slots: a new frame goes into the one not on screen
            u8 cur = sTp.cur[s->asset];
            if (sTp.slotFrame[s->asset][cur] != frame) {
                cur ^= 1;
                if (sTp.slotFrame[s->asset][cur] != frame) {
                    TpExpand(s->asset, frame, sTp.gfx[s->asset][cur]);
                    sTp.slotFrame[s->asset][cur] = (s8)frame;
                }
                sTp.cur[s->asset] = cur;
            }
            slot = cur;
        }
        bool aff = s->flags & TPS_AFFINE, hf = s->flags & TPS_HFLIP;
        int m = -1, sx = hf && aff ? -s->sx : s->sx, sy = s->sy;
        int co = UiTr_Cos(s->rot), si = UiTr_Sin(s->rot);
        if (aff) {
            for (int i = 0; i < nm && m < 0; i++)
                if (mt[i].sx == s->sx && mt[i].sy == s->sy && mt[i].rot == s->rot && mt[i].hf == hf)
                    m = i;
            if (m < 0 && nm <= UI_TR_MTX_LAST - UI_TR_MTX_FIRST) {
                m = nm++;
                mt[m].sx = s->sx; mt[m].sy = s->sy; mt[m].rot = s->rot; mt[m].hf = hf;
                SpriteRotation *r = &oamSub.oamRotationMemory[UI_TR_MTX_FIRST + m];
                int ax = sx ? sx : 1, ay = sy ? sy : 1;
                r->hdx = (s16)(co * 16 / ax);       // PA = cos / sx
                r->vdx = (s16)(si * 16 / ax);       // PB = sin / sx
                r->hdy = (s16)(-si * 16 / ay);      // PC = -sin / sy
                r->vdy = (s16)(co * 16 / ay);       // PD = cos / sy
            }
            if (m < 0)
                continue;
        }
        for (int p = 0; p < a->npieces && id <= UI_TR_OAM_LAST; p++) {
            const TpPiece *pc = &sTp.piece[a->firstPiece + p];
            int pw = kSprW[pc->size], ph = kSprH[pc->size], x16, y16, bw, bh;
            if (aff) {                  // the piece's centre, carried by the cell's scale / rotation
                int ox = pc->dx * 2 + pw - a->cw, oy = pc->dy * 2 + ph - a->ch;     // half px
                x16 = s->x + (int)(((s32)co * sx * ox - (s32)si * sy * oy) >> 17);
                y16 = s->y + (int)(((s32)si * sx * ox + (s32)co * sy * oy) >> 17);
                x16 -= pw * 16;
                y16 -= ph * 16;
                bw = pw * 2;
                bh = ph * 2;
            } else {
                int left = s->x - a->cw * 8, top = s->y - a->ch * 8;
                x16 = left + (hf ? a->cw - pc->dx - pw : pc->dx) * 16;
                y16 = top + pc->dy * 16;
                bw = pw;
                bh = ph;
            }
            int x = (x16 + 8) >> 4, y = (y16 + 8) >> 4;
            if (x <= -bw || x >= 256 || y <= -bh || y >= 192)
                continue;
            vu16 *e = (vu16 *)&oamSub.oamMemory[id++];
            int shape = pc->size >> 2, sz = pc->size & 3;
            e[0] = (u16)((y & 255) | (aff ? 0x300 : 0) | BIT(13) | shape << 14);
            e[1] = (u16)((x & 511) | (aff ? (UI_TR_MTX_FIRST + m) << 9 : hf ? (int)BIT(12) : 0) | sz << 14);
            e[2] = (u16)(oamGfxPtrToOffset(&oamSub, sTp.gfx[s->asset][slot][p]) |
                         ((s->flags & TPS_UNDER) ? 1 : 0) << 10 | UI_TR_OBJ_PAL << 12);
        }
    }
    for (int i = id; i < sTp.lastOam; i++)
        TpHide(i);
    sTp.lastOam = (u8)id;
}

static void SpecFrame(UiTrCtx *c)
{
    // the cover's steps spread over the cover frames (the last step: the first hold frame), the reveal's over the
    // reveal frames: a speed setting (content/transitions.json, UI_TR_RATE) changes the step counts, not the frames
    int nIn = sTp.nframes - sTp.holdFirst - sTp.holdCount, i;
    if (c->phase == UI_TRP_OUT)
        i = c->step >= c->steps ? sTp.holdFirst : (c->step * sTp.holdFirst + c->steps - 2) / (c->steps - 1) - 1;
    else if (c->phase == UI_TRP_HOLD)
        i = sTp.holdFirst + c->step % sTp.holdCount;
    else
        i = sTp.holdFirst + sTp.holdCount - 1 + (c->step * nIn + c->steps - 1) / c->steps;
    if (i < 0) i = 0;
    if (i >= sTp.nframes) i = sTp.nframes - 1;
    const TpFrame *fr = (const TpFrame *)(sTp.frames + sTp.frOff[i]);
    c->backdrop = fr->backdrop;
    c->bright = 256;
    for (int y = 0; y < 192; y++) {
        UiTrLine *l = &c->ln[y];
        bool bg3 = (fr->flags & TPF_BG3) && (!(fr->flags & TPF_ROWS) || (y >= fr->rows0 && y < fr->rows1));
        u8 in = fr->winIn, out = fr->winOut;
        if (bg3) {
            if ((fr->flags & TPF_MIP) && sTp.mipCnt)
                l->bg3cnt = sTp.mipCnt;
            s32 x = fr->x0 + fr->pb * y, yy = fr->y0 + fr->pd * y;
            if (fr->flags & TPF_WAVE) {         // the row slides by w px: the texel at x comes from x - w
                s32 w = fr->waveAmp * UiTr_Sin((int)(y * 1024 / (fr->wavePeriod ? fr->wavePeriod : 1)) + fr->wavePhase) >> 12;
                x -= fr->pa * w >> 8;
                yy -= fr->pc * w >> 8;
            }
            UiTr_Sheet(l, x, yy, fr->pa, fr->pc);
        } else {
            in &= ~L_BG3;
            out &= ~L_BG3;
        }
        int a = 0, b = 0;
        if (fr->flags & TPF_IRIS) {
            int dy = y - fr->w[1], r = fr->w[2];
            if (dy > -r && dy < r) {
                int h = ISqrt(r * r - dy * dy);
                a = fr->w[0] - h;
                b = fr->w[0] + h;
            }
        } else if ((fr->flags & TPF_WIN) && y >= fr->w[1] && y < fr->w[3]) {
            a = fr->w[0];
            b = fr->w[2];
        }
        if (b > a && a <= 0 && b >= 256) {
            l->winout = in;                     // window 0 spans the whole line: a window can't, the outside can
        } else if (b > a && a < 256 && b > 0) {
            l->win0h = UiTr_Win(a, b);
            l->winin = in;
            l->winout = out;
        } else {
            l->winout = out;
        }
        l->bldcnt = fr->bldcnt;
        l->bldalpha = fr->bldalpha;
        l->bldy = fr->bldy;
    }
    SpecSprites(fr);
}

// ------------------------------------------------------------------ frames

static void PageLine(UiTrLine *l)
{
    memset(l, 0, sizeof *l);
    l->bg3cnt = sC.sheetCnt;
    for (int i = 0; i < 3; i++) {
        l->ofs[i * 2] = (u16)(bgState[4 + i].scrollX >> 8);
        l->ofs[i * 2 + 1] = (u16)(bgState[4 + i].scrollY >> 8);
    }
    l->pa = l->pd = 256;
    l->win0v = l->win1v = 192;          // rows 0..191 (the spans come from WINxH, per line)
    l->winout = L_PAGE;
}

static void Build(void)
{
    if (sNext)
        return;                         // the IRQ hasn't taken the last one yet
    UiTrLine *b = sBuf[0] == sFront ? sBuf[1] : sBuf[0];
    PageLine(&sC.page);
    for (int y = 0; y < LINES; y++) {
        b[y] = sC.page;
        b[y].yl = (u16)(y << 8);        // the sheet at rest: texel row y on line y
        b[y].yh = 0;
    }
    sC.ln = b;
    sC.grad = GRAD(b);
    sC.gradOn = false;
    sC.pageBg3 = sPageBg3 && sC.phase == UI_TRP_IN;
    sC.pageCnt = sPageCnt;
    sTheme->frame(&sC);
    if (sC.bright != sBright)
        ScalePalettes(sC.bright);
    DC_FlushRange(b, LINES * (sizeof *b + 2));
    sBackdrop = sC.backdrop;
    sGradNext = sC.gradOn;
    sNext = b;
    if (sIrq == IRQ_IDLE)
        sIrq = IRQ_RUN;
}

static void Release(void)
{
    if (sTheme && sTheme->unload)
        sTheme->unload(&sC);
    if (sTheme)
        PoolClear(sTheme->pool);
    free(sWk);
    sWk = NULL;
    free(sBuf[0]);
    free(sBuf[1]);
    sBuf[0] = sBuf[1] = NULL;
    sFront = sNext = NULL;
    sTheme = NULL;
    sActive = false;
}

// Speed (content/transitions.json "speed_percent", baked into ui/trans.raw "tr_rate"; times UI_TR_RATE / 100):
// the cover's and the reveal's step counts shrink (or grow); the covered step and the hold are never cut.
#ifndef UI_TR_RATE
#define UI_TR_RATE 100
#endif
static int RatePercent(u8 id)
{
    static u8 rates[16];
    static bool read;
    u32 off;
    if (!read) {
        read = true;
        u8 n = 0;
        if (DirFind("tr_rate", &off, NULL) && Asset_ReadAt(TR_RAW, off, &n, 1) && n && n <= 16 &&
            !Asset_ReadAt(TR_RAW, off + 1, rates, n))
            memset(rates, 0, sizeof rates);     // unreadable: as designed
    }
    int r = (rates[id < 16 ? id : 0] ? rates[id < 16 ? id : 0] : 100) * UI_TR_RATE / 100;
    return r < 25 ? 25 : r > 400 ? 400 : r;
}

static u8 Scaled(int steps, int rate) { int n = (steps * 100 + rate / 2) / rate; return (u8)(n < 1 ? 1 : n > 250 ? 250 : n); }

bool UiTrans_Begin(const UiPageDef *to)
{
    if (sActive || sIrq != IRQ_IDLE)
        return false;
    const UiTrTheme *th = NULL;
    const char *patch = NULL;
    for (unsigned i = 0; i < sizeof kThemes / sizeof kThemes[0] && !th; i++)
        if (kThemes[i].page ? kThemes[i].page == to : to == Ui_SettingsPage()) {
            th = kThemes[i].theme;
            patch = kThemes[i].patch;
        }
    if (!th)
        return false;
    sNpal = 0;
    sTilesUsed = 0;
    if (!(sWk = malloc(sizeof *sWk)))
        return false;
    if (!LoadSheet(th->sheet, th->pool, SHEET_BASE, sWk->sheet) ||
        (patch && !LoadSheet(patch, th->pool, SHEET_PATCH, sWk->sheet))) {
        PoolClear(th->pool);
        free(sWk);
        sWk = NULL;
        return false;
    }
    DC_FlushRange(sWk->sheet, sizeof sWk->sheet);
    dmaCopy(sWk->sheet, (u8 *)BG_GFX_SUB + SHEET_MAP_BASE * 0x800, sizeof sWk->sheet);
    UploadPalettes();
    sBuf[0] = malloc(LINES * (sizeof(UiTrLine) + 2));
    sBuf[1] = malloc(LINES * (sizeof(UiTrLine) + 2));
    if (!sBuf[0] || !sBuf[1]) {
        PoolClear(th->pool);                            // (Release doesn't know the theme yet)
        Release();
        return false;
    }
    memset(&sC, 0, sizeof sC);
    sC.phase = UI_TRP_OUT;
    sC.outSteps = th->outSteps;
    sC.inSteps = th->inSteps;
    sC.sheetCnt = (u16)(BG_RS_32x32 | BG_MAP_BASE(SHEET_MAP_BASE) | BG_TILE_BASE(PoolTileBase(th->pool)) | BG_PRIORITY(0));
    sC.backdrop = RGB15(4, 3, 2);
    sC.bright = 256;
    sTheme = th;
    if (th->load && !th->load(&sC)) {
        Release();
        return false;
    }
    free(sWk);
    sWk = NULL;
    // the page's own art comes first: with no block left for its backdrop beside the turn, the fade plays (King
    // August's fight: Hero without portrait and backdrop, Quests without backdrop)
    if (!Sfx_MakeRoom(TR_PAGE_ROOM)) {
        if (gTest.on)
            Log("test: page turn left out, heap free %lu KB, largest block %lu KB", (unsigned long)Log_HeapFreeKb(),
                (unsigned long)Log_HeapLargestKb());
        Release();
        return false;
    }
    int rate = RatePercent(th->rateId);
    if (rate != 100) {
        sC.outSteps = (u8)(1 + Scaled(sC.outSteps - 1, rate));    // + the covered step, never cut
        sC.inSteps = Scaled(sC.inSteps, rate);
    }
    sC.steps = sC.outSteps;
    sSaved.disp = REG_DISPCNT_SUB & (DISPLAY_WIN0_ON | DISPLAY_WIN1_ON | DISPLAY_SPR_WIN_ON | DISPLAY_BG3_ACTIVE);
    sSaved.winin = REG_WININ_SUB;
    sSaved.winout = REG_WINOUT_SUB;
    sSaved.bldcnt = REG_BLDCNT_SUB;
    sSaved.pal0 = BG_PALETTE_SUB[0];
    sSaved.bg3cnt = REG_BG3CNT_SUB;
    sPageBg3 = false;
    sMaskOam = false;
    sHeldDirty = 0;
    sActive = true;
#ifdef UI_TR_SLOW
    sSlow = 0;
#endif
    return true;
}

// one step of a phase: true when the phase's last frame has been shown
static bool Advance(void)
{
    if (sC.step >= sC.steps)
        return true;                    // the last frame went out at this vblank
#ifdef UI_TR_SLOW
    if (!sC.skip && sC.step && ++sSlow < UI_TR_SLOW)
        return false;
    sSlow = 0;
#endif
    sC.step = sC.skip ? sC.steps : (u8)(sC.step + 1);
    sC.t = (u16)(sC.step * 4096 / sC.steps);
    if (sC.phase == UI_TRP_OUT && sC.step >= sC.steps)
        sMaskOam = true;                // covered from here: the page may build its sprites
    Build();
    return false;
}

bool UiTrans_Cover(void) { return sActive && Advance(); }

// Every vblank while covered: c->step counts the hold's frames (wrapping at 255) so a theme can animate it; the
// frames must all cover the screen (and any one of them may stay up while the page builds).
void UiTrans_Hold(void)
{
    if (!sActive)
        return;
    if (sC.phase != UI_TRP_HOLD) {
        sC.phase = UI_TRP_HOLD;
        sC.step = 0;
        sC.steps = 0;
        sC.t = 4096;
    } else if (!sTheme->holdAnim) {
        return;
    } else {
        sC.step++;
    }
    Build();
}

static void Finish(void)
{
    PageLine(&sFinal);
    u16 wh[2], wv[2];
    Ui_SubWindowShadow(wh, wv);
    sFinal.win0h = wh[0];
    sFinal.win1h = wh[1];
    sFinal.win0v = wv[0];
    sFinal.win1v = wv[1];
    sFinal.winin = sSaved.winin;
    sFinal.winout = sSaved.winout;
    sFinal.bldcnt = sSaved.bldcnt;
    sFinal.bg3cnt = sPageBg3 ? sPageCnt : sSaved.bg3cnt;
    if (bgState[7].scaleX)              // BG3 as libnds has it (bgUpdate rewrites it too: marked dirty below)
        UiTr_Sheet(&sFinal, bgState[7].scrollX, bgState[7].scrollY, 256, 0);
    if (sPageBg3)
        sSaved.disp |= DISPLAY_BG3_ACTIVE;
    sIrq = IRQ_STOP;
}

bool UiTrans_Reveal(void)
{
    if (!sActive)
        return true;
    if (sC.phase != UI_TRP_IN) {
        sC.phase = UI_TRP_IN;
        sC.step = 0;
        sC.steps = sC.inSteps;
    }
    if (!Advance())
        return false;
    Finish();
    return true;
}

void UiTrans_Skip(void)
{
    if (sActive)
        sC.skip = true;
}

void UiTrans_Abort(void)
{
    if (sActive && sIrq != IRQ_STOP && sIrq != IRQ_DONE) {
        if (sIrq == IRQ_IDLE) {         // nothing shown yet
            Release();
            return;
        }
        Finish();
    }
}

bool UiTrans_Active(void) { return sActive; }

void UiTrans_PageBg3(u16 cnt)
{
    if (!sActive)
        return;
    // the page's BG3 set-up: the DMA rewrites BG3CNT every line, so the page says what it wants (reading the
    // register back could catch the sheet's value)
    sPageBg3 = true;
    sPageCnt = cnt;
}

static void MaskOam(void)               // after oamUpdate: every sprite but the turn's, hidden in OAM itself
{
    vu16 *o = (vu16 *)OAM_SUB;
    for (int id = 0; id < 128; id++)
        if (id < UI_TR_OAM_FIRST || id > UI_TR_OAM_LAST)
            o[id * 4] = 0x0200;
}

void UiTrans_Vblank(void)
{
    if (!sActive)
        return;
    if (sMaskOam) {
        MaskOam();
        if (sC.phase == UI_TRP_IN)
            sMaskOam = false;           // the first reveal frame shows at the next vblank, with the page's sprites
    }
    if (sIrq == IRQ_DONE) {
        for (int id = 4; id < 8; id++)
            if ((sHeldDirty & BIT(id - 4)) || (id == 7 && bgState[7].scaleX))
                bgState[id].dirty = true;   // bgUpdate (right after this) puts the page's scroll / affine back
        sIrq = IRQ_IDLE;
        Release();
        return;
    }
    for (int id = 4; id < 8; id++)      // while the DMA owns them, bgUpdate mustn't write line 0's registers
        if (bgState[id].dirty) {
            sHeldDirty |= (u8)BIT(id - 4);
            bgState[id].dirty = false;
        }
}
