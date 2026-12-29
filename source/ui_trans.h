// HOW TO MAKE TURNS QUICKER: content/transitions.json "speed_percent" (per theme: parchment, map, bag, hero, market,
// life; 100 = as designed, 150 = 2/3 of the frames, 200 = half), then repack (python -I tools/trans_art.py build)
// and rebuild; or ./build.sh EXTRA_CFLAGS=-DUI_TR_RATE=150 for every theme. Only the cover / reveal shorten.
// Variants there too: "variant": {"bag": "pop"} (pops open, irises shut on its mouth: the default)
// or "dive" (the original, ~0.2 s longer: it dives inside the bag). Delete the .nds before rebuilding.
//
// Themed page turns on the bottom screen: a page opened from home can cover the screen with its own
// animation (the parchment page turn, the folded map...) instead of the plain fade. ui_sub.c's transition state
// machine (cover -> hold while the page builds -> reveal) calls in here when Settings > "Page turns" is Themed and
// the page has a theme; everything else (going back home, page -> page, no art) keeps the fade.
//
// ---------------------------------------------------------------- API note (for new themes)
// A theme = a row in ui_trans.c kThemes {page, &theme, art patch} + a UiTrTheme:
//   sheet / patch   TRS1 sheets in NitroFS ui/trans.raw (tools/trans_art.py; by name): an 8bpp tile sheet shown on sub BG3 as an
//                   extended-rotation (affine) layer, 256x192 (32x24 tiles, the map's other rows are clear),
//                   own 256-colour palettes (BG ext palette slot 3: palette 0 = the sheet, 1 = a patch, up to 15).
//                   The patch (a page's seal / emblem) overlays a rectangle of the sheet's map, tiles appended.
//                   pool UI_TR_POOL_WIDE = 896 tiles (bank C 56..112 KB: pages that don't use BG3 themselves),
//                   UI_TR_POOL_GAP = 360 tiles (free gaps below 64 KB: for pages that DO use BG3, e.g. the Map).
//   outSteps/inSteps frames of the cover and the reveal (~10 each: the whole turn should stay ~0.35-0.5 s).
//   frame(c)        called once a frame with c->phase (UI_TRP_OUT / HOLD / IN), c->step 1..c->steps and
//                   c->t = step * 4096 / steps. It fills c->ln[0..191]: one UiTrLine per scanline = the sub
//                   engine's registers 0x0400100E..0x04001057 (BG3CNT, BG0-3 scroll, BG3 affine, windows 0/1,
//                   WININ/WINOUT, blend). Every line arrives pre-filled with the page as it is (c->page: its
//                   scroll, no windows, no effects, BG3 = the sheet at identity but not enabled anywhere).
//                   The lines are written by an HBlank DMA, so each line can be different: per-line affine
//                   (bends, perspective, folds), per-line window spans (curved edges, shadows), per-line fades.
//                   Frame-level: c->bright (the sheet's palette brightness, 256 = as drawn), c->backdrop, or a
//                   per-line backdrop: fill c->grad[0..191] and set c->gradOn (a second HBlank DMA on colour 0).
//                   Helpers below build the common pieces (UiTr_Sheet / UiTr_Span / UiTr_Shadow / UiTr_Win).
//   HOLD must cover everything (the page is built underneath: only the sheet, BG3 alone) and must be a frame
//   that can stay up for any time (the build can stall the main loop: the vblank IRQ repeats the last frame).
//   load / unload   optional: extra art (sprites: OAM UI_TR_OAM_FIRST..LAST, affine matrices
//                   UI_TR_MTX_FIRST..LAST, sub sprite ext palette UI_TR_OBJ_PAL, gfx from oamAllocateGfx, freed in
//                   unload). Sprites are hidden by the windows wherever a line doesn't enable L_OBJ: the page's own
//                   sprites (built during HOLD) must not show over the cover, so OBJ is only safe in the page's
//                   uncovered part, or during OUT (home has no sprites over the menu).
// Spec themes (Bag / Hero / Market / Life): no C per theme. tools/trans_spec.py bakes a per-frame spec
// (tools/trans_art_props.py's <theme>_spec.json + PNGs) into a TRP1 program; the theme row is just
// { "tr_<t>", UI_TR_POOL_WIDE, 0, 0, true, SpecFrame, SpecLoad, SpecUnload, "tp_<t>" }. The spec player handles
// BG3 transforms (+ per-line wave, row window), window 0 rect / iris, layers, blend, backdrop and sprites (shared
// 256-colour palette, 64x64 quads for big cells, flip slots for big animated assets).
// While the screen is covered (from the last cover frame until the first reveal frame shows), every sprite but the
// turn's is hidden in OAM itself (oamUpdate puts them back): the page's sprites never show over a cover.
// Any tap / button during a themed turn skips to the end. The page's window / blend / BG3 state is saved at the
// start and put back at the end (a page that shows BG3 itself calls UiTrans_PageBg3 with its BG3CNT on open).
#pragma once
#include <nds.h>
#include "ui_common.h"

// window layer bits (WININ / WINOUT bytes)
#define L_BG0 0x01
#define L_BG1 0x02
#define L_BG2 0x04
#define L_BG3 0x08
#define L_OBJ 0x10
#define L_FX  0x20
#define L_PAGE (L_BG0 | L_BG1 | L_BG2 | L_OBJ)         // the page's layers (BG3 is the theme's)

typedef struct {
    u16 bg3cnt;                 // 0x0E
    u16 ofs[8];                 // 0x10 BG0 H/V, BG1 H/V, BG2 H/V, BG3 H/V (BG3's ignored: affine)
    u16 bg2[8];                 // 0x20 BG2 affine (BG2 is a text layer in mode 3: ignored)
    s16 pa, pb, pc, pd;         // 0x30 BG3 affine, 8.8: texture step per screen pixel (pa: u, pc: v)
    u16 xl, xh, yl, yh;         // 0x38 BG3X / BG3Y reference point (20.8, halves): the texel at x = 0
    u16 win0h, win1h, win0v, win1v;     // 0x40 window spans: (x1 << 8) | x2, x2 exclusive (x2 = 0: to the edge)
    u16 winin, winout;          // 0x48
    u16 mosaic, _4e;            // 0x4C
    u16 bldcnt, bldalpha, bldy, _56;    // 0x50
} UiTrLine;                     // 37 halfwords: one HBlank DMA burst per scanline

enum { UI_TRP_OUT, UI_TRP_HOLD, UI_TRP_IN };
enum { UI_TR_POOL_WIDE, UI_TR_POOL_GAP, UI_TR_POOL_MIP };    // MIP: a wide theme's half-size second sheet

typedef struct UiTrCtx {
    u8 phase, step, steps;
    u8 outSteps, inSteps;       // the cover / reveal lengths (from the theme; its load() may set them)
    u16 t;                      // 0..4096 through the phase
    bool skip;                  // input asked to finish: jump to the end state
    bool pageBg3;               // the page (being revealed) uses BG3 itself; c->pageCnt is its BG3CNT
    u16 sheetCnt, pageCnt;
    UiTrLine *ln;               // [193]
    UiTrLine page;              // the page's own line (pre-filled into every line)
    s16 bright;                 // sheet palette brightness (256 = as drawn)
    u16 backdrop;               // sub colour 0 while the turn runs
    u16 *grad;                  // [193] per-line backdrop colours (a second HBlank DMA), used when gradOn is set
    bool gradOn;
    void *user;
} UiTrCtx;

typedef struct UiTrTheme {
    const char *sheet;          // a sheet in ui/trans.raw (tools/trans_art.py container), by name
    u8 pool, outSteps, inSteps;
    bool holdAnim;              // frame() runs every vblank of the hold (c->step counts them), not just once
    void (*frame)(UiTrCtx *c);
    bool (*load)(UiTrCtx *c);
    void (*unload)(UiTrCtx *c);
    const char *prog;           // spec player: the TRP1 program in ui/trans.raw (tools/trans_spec.py)
    u8 rateId;                  // its speed in content/transitions.json (tools/trans_art.py RATE_KEYS order)
} UiTrTheme;

#define UI_TR_OAM_FIRST 88      // sub OAM ids 88..123 (subgfx.h leaves them to minigame props: never at once)
#define UI_TR_OAM_LAST  123
#define UI_TR_MTX_FIRST 28      // sub affine matrices 28..31 (minigames use 2..)
#define UI_TR_MTX_LAST  31
#define UI_TR_OBJ_PAL   12      // sub sprite ext palette 12 (256 colours)

// helpers for frame(): sin / cos of a (0..1024 = a full turn), s.12; eases on 0..4096
int UiTr_Sin(int a);
static inline int UiTr_Cos(int a) { return UiTr_Sin(a + 256); }
int UiTr_EaseOut(int t);
int UiTr_Smooth(int t);
u16 UiTr_Win(int x1, int x2);                       // a window span, clamped; x2 <= x1 = empty
// the sheet on this line: texel (u0, v0) (8.8) at x = 0, stepping (du, dv) (8.8) per pixel
void UiTr_Sheet(UiTrLine *l, s32 u0, s32 v0, s32 du, s32 dv);

// ---------------------------------------------------------------- engine (ui_sub.c)
void UiTrans_Init(void);
void UiTrans_Irq(void);                     // the turns' vblank IRQ, put back after something else took it (film.c)
bool UiTrans_Begin(const UiPageDef *to);    // a themed turn to this page: art loaded, false = no theme / no art
bool UiTrans_Cover(void);                    // each vblank while covering: true once the screen is covered
void UiTrans_Hold(void);                     // each vblank while covered
bool UiTrans_Reveal(void);                   // each vblank while revealing: true when done (it then cleans up)
void UiTrans_Skip(void);                     // input: finish now
void UiTrans_Abort(void);                    // drop the theme now (registers back to the page's)
bool UiTrans_Active(void);                   // owns the sub screen registers (until the last cleanup)
void UiTrans_Vblank(void);                   // every Ui_Vblank (before bgUpdate)
void UiTrans_PageBg3(u16 bg3cnt);            // a page shows sub BG3 with this BG3CNT (call after bgInitSub / bgShow)
