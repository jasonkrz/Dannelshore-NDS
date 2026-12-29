#include "fx.h"
#include "construct.h"
#include "subgfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "asset.h"
#include "gen/segbar.h"
#include "player.h"
#include "evolve.h"
#include "formgear.h"
#include "gfx.h"
#include "log.h"
#include "prof.h"

static bool sActive;

// libnds asserts if an affine sprite is hidden: drop affine mode first.
static void Hide(int id)
{
    if (oamSub.oamMemory[id].isRotateScale)
        oamSetAffineIndex(&oamSub, id, -1, false);
    oamSetHidden(&oamSub, id, true);
}
// Art is read from uncompressed NitroFS files a piece at a time, as it is shown: small icons from
// ui/icons.raw (Asset_Icon), big ones from ui/icons_l.raw, UI sprites from ui/sprites.raw. Pages used to unpack
// all of icons.bin + sprites.bin (+ icons_l.bin in the bag) on every open: 0.2-0.5 s with the screen half drawn,
// and up to 1.4 MB of heap (a well-dressed hero in a busy town ran out opening the bag).
static u16 *sCellGfx[ICON_CELLS];              // 8bpp 16x16 each
static u16 sCellItem[ICON_CELLS];
// Big cells (bag): ui/icons_l.raw, 32x32 sprites holding ~1.3x icons (24 px box centred),
// same OAM ids / palette banks as the small cells; set up by SubGfx_UseBig.
#define BIG_BYTES (32 + 32 * 32)          // one icon unpacked: pal + one byte per pixel
#define BIG_FILE_BYTES (32 + 32 * 32 / 2) // as stored ("ICL2"): two pixels a byte
#define BIG_PATH  "ui/icons_l.raw"
static bool sBig;
static u16 *sBigGfx[BIG_CELLS];
#define WELL_TINTS 5
#define WELL_PAL   6
// UI sprite palettes: the packer gives each distinct palette a bank 0..47 (sprites cut from one piece of art
// share it): banks 0..15 live in ext palette 0, 16..31 in 7, 32..47 in 9, 48..63 in 12 (the launch
// event's props; 12 and 14 were free).
#define UI_BANK(ui) (sSprTab[ui].bank)
#define BANK_PAL(b) ((b) < 16 ? 0 : (b) < 32 ? 7 : (b) < 48 ? 9 : 12)
#define UI_PAL(ui)  BANK_PAL(UI_BANK(ui))
#define UI_RESIDENT UISPR_BOARD_END    // sprites before this one (bag / shop props) load with the page
static u16 *sWellGfx[WELL_TINTS];
static u16 sBigItem[BIG_CELLS];
static u16 *sDragGfx;                         // the dragged item's own 32x32 (SubGfx_DragItem), with the big icons
static u16 sDragItem;
static u8 sBigFit[BIG_CELLS];                 // the px it was made to fit (SubGfx_SetCellFit), 0 = as drawn
static bool sBigDim[BIG_CELLS];               // the cell's colours are the dimmed copy (SubGfx_SetCellBigEx)
static u16 *sUiGfx[UISPR_COUNT];
static SpriteSize sUiSize[UISPR_COUNT];
// ui/sprites.raw: "SPR2", u16 n, u16, then n UiSpriteEntry, then per sprite pal[16] + its frames (w * h / 2 bytes
// each: two pixels a byte, even one in the low nibble, unpacked to one a byte as they are read).
// The table and the palettes are read once (~2 KB), a sprite's pixels when it is first drawn. An
// animated one (knife / hammer swing, fire, bellows) keeps all its frames in RAM while it is loaded and
// uploads the one showing (SubGfx_UiFrame).
#define SPR_PATH "ui/sprites.raw"
static UiSpriteEntry sSprTab[UISPR_COUNT];
static u16 sSprPal[UISPR_COUNT][16];
static u16 sSprN;                       // sprites in the file (0 = table not read yet)
static u8 *sUiPx[UISPR_COUNT];          // animated sprites: every frame, while loaded
static u8 sUiFrame[UISPR_COUNT];
static u16 *sPreviewGfx;
static u16 *sSpecimenGfx;
static u16 *sQuickGfx[4];               // header quick slots: allocated once, never released
static u16 sQuickItem[4];               // 64x64 8bpp, ext palette 4
static u16 sSpecimenKey = 0xFFFF;
static u8 *sBarFile;                    // ui/bars.bin's head (the gauges' palette + table) while a gauge has been opened

// (memory) scratch for whichever loader runs: an icon unpacked (its colours, then 32 x 32 px), as it is in the
// file, and 32 x 32 px more; and a sprite's 256 colours. The loaders don't call each other.
static u8 sWork[1056 + 544 + 1024] ALIGN(4);
#define WORK_IC  sWork
#define WORK_REC (sWork + 1056)
#define WORK_PX  (sWork + 1056 + 544)
static u16 sPal256[256];

static SpriteSize SizeOf(u8 w, u8 h)
{
    if (w == 8 && h == 8) return SpriteSize_8x8;
    if (w == 16 && h == 16) return SpriteSize_16x16;
    if (w == 32 && h == 16) return SpriteSize_32x16;
    if (w == 16 && h == 32) return SpriteSize_16x32;
    if (w == 64 && h == 32) return SpriteSize_64x32;
    if (w == 32 && h == 64) return SpriteSize_32x64;
    if (w == 64 && h == 64) return SpriteSize_64x64;
    return SpriteSize_32x32;
}

static void ExtPal(u8 pal, u8 bank, const u16 *src16)
{
    vramSetBankI(VRAM_I_LCD);
    u16 *dst = (u16 *)VRAM_I + pal * 256 + bank * 16;
    for (int i = 0; i < 16; i++)
        dst[i] = src16[i];
    vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
}

// 4-bit-per-pixel-value source (one byte per pixel, 0 = clear) -> 8bpp tiles in VRAM,
// remapped into palette bank `bank`. Written as u16 (VRAM has no byte writes).
// (perf) ITCM / ARM: a 32x32 icon's conversion and upload ran ~0.5 ms each in Thumb (the hub draws 8)
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void Upload8(u16 *dst, const u8 *px, int w, int h, u8 bank)
{
    for (int ty = 0; ty < h / 8; ty++)
        for (int tx = 0; tx < w / 8; tx++)
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x += 2) {
                    u8 a = px[(ty * 8 + y) * w + tx * 8 + x], b = px[(ty * 8 + y) * w + tx * 8 + x + 1];
                    u16 lo = a ? bank * 16 + a : 0, hi = b ? bank * 16 + b : 0;
                    dst[((ty * (w / 8) + tx) * 64 + y * 8 + x) / 2] = lo | (hi << 8);
                }
}

// 16-colour tiles (4bpp, half the VRAM): the care scene's pet frames
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void Upload4(u16 *dst, const u8 *px, int w, int h)
{
    for (int ty = 0; ty < h / 8; ty++)
        for (int tx = 0; tx < w / 8; tx++)
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x += 4) {
                    const u8 *q = &px[(ty * 8 + y) * w + tx * 8 + x];
                    dst[((ty * (w / 8) + tx) * 64 + y * 8 + x) / 4] =
                        (u16)((q[0] & 15) | (q[1] & 15) << 4 | (q[2] & 15) << 8 | (q[3] & 15) << 12);
                }
}

// Minigame props are big (the axe alone is 9 KB) and only one game's worth is ever on screen, so their
// pixels go to VRAM the first time a game draws them and leave again when the game ends
// (SubGfx_UiUnloadProps): bank D holds one game's props instead of every game's.
static bool SprTable(void)
{
    if (sSprN)
        return true;
    u8 h[8];
    if (!Asset_ReadAt(SPR_PATH, 0, h, 8) || memcmp(h, "SPR2", 4))
        return false;
    u16 n = (u16)(h[4] | h[5] << 8);
    if (n > UISPR_COUNT)
        n = UISPR_COUNT;
    if (!Asset_ReadAt(SPR_PATH, 8, sSprTab, n * sizeof(UiSpriteEntry)))
        return false;
    for (int i = 0; i < n; i++)
        if (!Asset_ReadAt(SPR_PATH, sSprTab[i].off, sSprPal[i], 32))
            return false;
    sSprN = n;
    return true;
}

// (memory) one 4 KB work buffer for a still prop (UiLoad), the pig's portrait and the specimen, which had one
// each. Safe to share: each fills it and uploads it to VRAM inside one call, none calls another, and nothing draws from
// an interrupt. The specimen's pixels stay in it for a second look, so whoever else borrows it sets sPxKey to 0xFFFF.
static u8 sSpecimenPx[64 * 64] ALIGN(4);
static u16 sPxKey = 0xFFFF;                     // the specimen kept in sSpecimenPx (0xFFFF none)
static bool UiLoad(u8 ui)
{
    if (!sActive || ui >= sSprN)
        return false;
    if (sUiGfx[ui])
        return true;
    const UiSpriteEntry *e = &sSprTab[ui];
    u32 px = (u32)e->w * e->h, n = e->frames > 1 ? e->frames : 1;
    u8 *const one = sSpecimenPx;                    // a still sprite's pixels on their way to VRAM
    if (n <= 1)
        sPxKey = 0xFFFF;
    u8 *buf = n > 1 ? Asset_Alloc(px * n) : one;    // (the music cache makes room; was a plain malloc)
    static u8 told = 0xFF;                          // (a prop that fails is tried at every draw: one log line)
    if (!buf) {
        if (told != ui)
            Log("no memory for prop %d (%lu B), largest block %lu KB", ui, (unsigned long)(px * n), (unsigned long)Log_HeapLargestKb());
        told = (u8)ui;
        return false;
    }
    u16 *g = oamAllocateGfx(&oamSub, sUiSize[ui], SpriteColorFormat_256Color);
    // packed into the back half, unpacked in place to one byte a pixel
    if (!g || !Asset_ReadAt(SPR_PATH, e->off + 32, buf + px * n / 2, px * n / 2)) {
        if (told != ui)
            Log("prop %d: %s", ui, g ? "unreadable" : "out of sprite VRAM");
        told = (u8)ui;
        if (g)
            oamFreeGfx(&oamSub, g);                 // out of sprite VRAM / unreadable: the prop just doesn't show
        if (buf != one)
            free(buf);
        return false;
    }
    Asset_Unnibble(buf, buf + px * n / 2, px * n);
    ExtPal(BANK_PAL(e->bank), e->bank & 15, sSprPal[ui]);
    Upload8(g, buf, e->w, e->h, e->bank & 15);
    sUiGfx[ui] = g;
    sUiPx[ui] = buf != one ? buf : NULL;
    sUiFrame[ui] = 0;
    return true;
}

static void UiUnload(int i)
{
    if (!sUiGfx[i])
        return;
    oamFreeGfx(&oamSub, sUiGfx[i]);
    sUiGfx[i] = NULL;
    free(sUiPx[i]);
    sUiPx[i] = NULL;
}

void SubGfx_UiUnloadProps(void)
{
    for (int i = UI_RESIDENT; i < UISPR_COUNT; i++)
        UiUnload(i);
}

// One colour of a UI sprite's palette (hw index 1..15), e.g. the ore flecks of the mining rock.
void SubGfx_UiColor(u8 ui, int index, u16 color)
{
    if (!sActive || ui >= sSprN || index < 1 || index > 15)
        return;
    u8 bank = UI_BANK(ui);
    vramSetBankI(VRAM_I_LCD);
    ((u16 *)VRAM_I)[BANK_PAL(bank) * 256 + (bank & 15) * 16 + index] = color;
    vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
}

void SubGfx_UiTint(u8 ui, u16 color, int pct)
{
    if (!sActive || ui >= sSprN)
        return;
    int tr = color & 31, tg = color >> 5 & 31, tb = color >> 10 & 31;
    int tl = (tr * 3 + tg * 6 + tb) / 10;
    for (int i = 1; i < 16; i++) {
        u16 c = sSprPal[ui][i];
        int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
        int l = (r * 3 + g * 6 + b) / 10;           // the colour's lightness, carried by the tint
        int nr = tl ? clamp_s32(tr * l / tl, 0, 31) : l, ng = tl ? clamp_s32(tg * l / tl, 0, 31) : l;
        int nb = tl ? clamp_s32(tb * l / tl, 0, 31) : l;
        r += (nr - r) * pct / 100; g += (ng - g) * pct / 100; b += (nb - b) * pct / 100;
        SubGfx_UiColor(ui, i, (u16)(r | g << 5 | b << 10));
    }
}

void SubGfx_Init(void)
{
    vramSetBankD(VRAM_D_SUB_SPRITE);
    vramSetBankI(VRAM_I_LCD);
    oamInit(&oamSub, SpriteMapping_1D_128, true);
    vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
    for (int k = 0; k < 4; k++) {
        sQuickGfx[k] = oamAllocateGfx(&oamSub, SpriteSize_16x16, SpriteColorFormat_256Color);
        sQuickItem[k] = ITEM_NONE;
    }
}

bool SubGfx_Active(void) { return sActive; }

#ifdef DEBUG_UIPERF
u32 gPerfAcqTicks;                      // time spent in Acquire / UseBig since ui_sub.c last reset it
#define PERF_BEGIN u32 perfT0 = cpuGetTiming()
#define PERF_END   gPerfAcqTicks += cpuGetTiming() - perfT0
#else
#define PERF_BEGIN
#define PERF_END
#endif

void SubGfx_Acquire(void)
{
    if (sActive)
        return;
    PERF_BEGIN;
    if (!SprTable())
        Asset_Fail("ui sprites missing", SPR_PATH);
    sActive = true;                                 // (UiLoad needs it)
    for (int i = 0; i < UISPR_COUNT; i++) {
        sUiSize[i] = i < sSprN ? SizeOf(sSprTab[i].w, sSprTab[i].h) : SpriteSize_8x8;
        sUiGfx[i] = NULL;
        sUiPx[i] = NULL;
    }
    for (int i = 0; i < sSprN && i < UI_RESIDENT; i++)
        UiLoad((u8)i);
    for (int c = 0; c < ICON_CELLS; c++) {
        sCellGfx[c] = oamAllocateGfx(&oamSub, SpriteSize_16x16, SpriteColorFormat_256Color);
        sCellItem[c] = ITEM_NONE;
    }
    sPreviewGfx = oamAllocateGfx(&oamSub, PLAYER_CELL == 64 ? SpriteSize_64x64 : SpriteSize_32x32,
                                 SpriteColorFormat_256Color);
    sSpecimenGfx = oamAllocateGfx(&oamSub, SpriteSize_64x64, SpriteColorFormat_256Color);
    sSpecimenKey = 0xFFFF;
    sActive = true;
    PERF_END;
}

static void PorFree(void);
void SubGfx_PetClose(void);
void SubGfx_DuelClose(void);

static void PhotoFree(void);
void SubGfx_Release(void)
{
    if (!sActive)
        return;
    SubGfx_GaugeCloseAll();
    SubGfx_PetClose();                            // the care scene's pet frames + emotes, if open
    SubGfx_DuelClose();                           // the pet battle's two fighters, if open
    PorFree();                                    // the portrait cache (~64 KB) goes with the page
    free(sBarFile);
    sBarFile = NULL;
    for (int i = 0; i < SOAM_QUICK_FIRST; i++)    // header quick slots stay
        Hide(i);
    for (int i = 0; i < UISPR_COUNT; i++)
        UiUnload(i);
    for (int c = 0; c < ICON_CELLS; c++) {        // NULL after: a page that never claimed its cells draws nothing
        if (sCellGfx[c])
            oamFreeGfx(&oamSub, sCellGfx[c]);
        sCellGfx[c] = NULL;
    }
    if (sBig) {
        for (int c = 0; c < BIG_CELLS; c++) {
            if (sBigGfx[c])
                oamFreeGfx(&oamSub, sBigGfx[c]);
            sBigGfx[c] = NULL;
        }
        oamFreeGfx(&oamSub, sDragGfx);
        sDragGfx = NULL;
        for (int t = 0; t < WELL_TINTS; t++) {
            oamFreeGfx(&oamSub, sWellGfx[t]);
            sWellGfx[t] = NULL;
        }
        sBig = false;
    }
    PhotoFree();
    oamFreeGfx(&oamSub, sPreviewGfx);
    oamFreeGfx(&oamSub, sSpecimenGfx);
    sActive = false;
}


// rarity hues (0 = none: plain leather); the centre = the rim darkened, blended toward the hue
static const u8 kWellHue[WELL_TINTS][3] = { { 0, 0, 0 }, { 6, 20, 6 }, { 6, 13, 28 }, { 18, 7, 24 }, { 28, 14, 2 } };
#define WELL_DARK 62            // centre brightness, % of the rim
#define WELL_HUE  50            // rarity: % of the centre taken from the hue

// the rim's lower-left quarter (colour 14), drawn under the item: the same colours as UiSlot_RimColor's
// in the satchel's wood rows (text.c: TC_CHIP_ON brass, then the rarity colours)
static const u16 kWellRing[WELL_TINTS] = { RGB15(24, 17, 6), RGB15(14, 28, 12), RGB15(14, 22, 31), RGB15(25, 15, 31),
                                           RGB15(31, 20, 6) };

void SubGfx_WellColoursRing(u16 rim, bool ring)
{
    int rr = rim & 31, rg = (rim >> 5) & 31, rb = (rim >> 10) & 31;
    for (int t = 0; t < WELL_TINTS; t++) {
        u16 p[16] = { 0 };
        u8 c[3] = { (u8)(rr * WELL_DARK / 100), (u8)(rg * WELL_DARK / 100), (u8)(rb * WELL_DARK / 100) };
        if (t)
            for (int i = 0; i < 3; i++)
                c[i] = (u8)((c[i] * (100 - WELL_HUE) + kWellHue[t][i] * WELL_DARK / 100 * WELL_HUE) / 100);
        for (int k = 1; k < 14; k++) {               // 1 = centre .. 13, then 15 = the panel itself
            int f = (k - 1) * 256 / 13;
            p[k] = RGB15(c[0] + (rr - c[0]) * f / 256, c[1] + (rg - c[1]) * f / 256, c[2] + (rb - c[2]) * f / 256);
        }
        p[15] = rim;
        p[14] = ring ? kWellRing[t] : p[13];         // no rim on this page: the ramp's own colour there
        ExtPal(WELL_PAL, t, p);
    }
}

void SubGfx_WellColours(u16 rim) { SubGfx_WellColoursRing(rim, false); }

bool UiSlot_RimAt(int dx, int dy);   // ui_slots.c

static void MakeWells(void)
{
    static const u8 kBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    u8 px[32 * 32];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            int dx = 2 * x - 31, dy = 2 * y - 31;           // half-pixel units from the centre
            int d2 = dx * dx + dy * dy, R = 29;             // radius 14.5 px
            if (d2 > R * R) {
                px[y * 32 + x] = 0;
                continue;
            }
            // t = (d / R)^1.5 in 1/16 steps of a 15-step ramp, ordered-dithered between steps
            int d = 0;
            while ((d + 1) * (d + 1) <= d2) d++;
            int t256 = d * 256 / R;
            t256 = t256 * t256 / 256 * 3 / 4 + t256 / 4;   // ease: stays dark longer, then opens out
            int s16 = t256 * 13 * 16 / 256 + kBayer[y & 3][x & 3];
            int k = 1 + s16 / 16;                           // 1..14: 14 = the panel (colour 15)
            int ry = y - 16, rx = x - 16;                   // from the slot's centre (the sprite sits at cell - 1)
            if (ry < -3 && 4 * (rx * rx + ry * ry) < 23 * 23)   // an inner shadow under the top edge
                k -= ry < -7 ? 2 : 1;
            if (k < 1) k = 1;
            if (rx < 0 && ry > 0 && UiSlot_RimAt(rx, ry))  // the rim's lower-left quarter: under the item
                px[y * 32 + x] = 14;
            else
                px[y * 32 + x] = (u8)(k >= 14 ? 15 : k);
        }
    for (int t = 0; t < WELL_TINTS; t++) {
        sWellGfx[t] = oamAllocateGfx(&oamSub, SpriteSize_32x32, SpriteColorFormat_256Color);
        Upload8(sWellGfx[t], px, 32, 32, (u8)t);
    }
}

// ------------------------------------------------------------------ quest reward slots
#define QSLOT_BANK0 8                               // WELL_PAL sub-banks 8..12 (the bag's wells use 0..4)
static u16 *sQSlotGfx[WELL_TINTS];

static void MakeQSlots(void)
{
    static const u8 kBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    u8 px[32 * 32] = { 0 };
    const int S = QSLOT_PX;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            if (x == 0 || y == 0 || x == S - 1 || y == S - 1) {
                px[y * 32 + x] = 15;                // the edge
                continue;
            }
            int s16 = (y - 1) * 11 * 16 / (S - 3) + kBayer[y & 3][x & 3];   // 1 (top) .. 12 (bottom), dithered
            int k = 1 + s16 / 16;
            px[y * 32 + x] = (u8)(k > 12 ? 12 : k);
        }
    for (int t = 0; t < WELL_TINTS; t++) {
        u16 p[16] = { 0 };
        for (int k = 1; k <= 12; k++) {             // near-black at the top to a dark grey-brown, a touch of the hue
            int f = (k - 1) * 256 / 11;
            int r = 2 + 6 * f / 256, g = 2 + 5 * f / 256, b = 3 + 4 * f / 256;
            if (t) {
                r = (r * 85 + kWellHue[t][0] * 15 * (6 + f / 64) / 9) / 100;
                g = (g * 85 + kWellHue[t][1] * 15 * (6 + f / 64) / 9) / 100;
                b = (b * 85 + kWellHue[t][2] * 15 * (6 + f / 64) / 9) / 100;
            }
            p[k] = RGB15(r, g, b);
        }
        // the edge: the rarity's colour taken halfway to dark (a common's: a quiet grey)
        p[15] = t ? RGB15(kWellHue[t][0] * 55 / 100 + 2, kWellHue[t][1] * 55 / 100 + 2, kWellHue[t][2] * 55 / 100 + 2)
                  : RGB15(11, 10, 9);
        ExtPal(WELL_PAL, QSLOT_BANK0 + t, p);
        sQSlotGfx[t] = oamAllocateGfx(&oamSub, SpriteSize_32x32, SpriteColorFormat_256Color);
        if (sQSlotGfx[t])
            Upload8(sQSlotGfx[t], px, 32, 32, (u8)(QSLOT_BANK0 + t));
    }
}

void SubGfx_QuestSlot(u8 i, int x, int y, u8 rarity, bool show)
{
    if (i >= QSLOT_MAX)
        return;
    if (!show) {
        oamSetHidden(&oamSub, SOAM_WELL_FIRST + i, true);
        return;
    }
    if (!sQSlotGfx[0])
        MakeQSlots();
    u8 t = rarity < WELL_TINTS ? rarity : 0;
    if (!sQSlotGfx[t])
        return;
    oamSet(&oamSub, SOAM_WELL_FIRST + i, x, y, 2, WELL_PAL, SpriteSize_32x32, SpriteColorFormat_256Color,
           sQSlotGfx[t], -1, false, false, false, false, false);
}

void SubGfx_QuestSlotsFree(void)
{
    for (int i = 0; i < QSLOT_MAX; i++)
        oamSetHidden(&oamSub, SOAM_WELL_FIRST + i, true);
    for (int t = 0; t < WELL_TINTS; t++) {
        if (sQSlotGfx[t])
            oamFreeGfx(&oamSub, sQSlotGfx[t]);
        sQSlotGfx[t] = NULL;
    }
}

void SubGfx_SetWell(u8 cell, int x, int y, u8 rarity)
{
    if (!sWellGfx[0] || cell >= BIG_CELLS)
        return;
    if (rarity == WELL_HIDE) {                  // no well at all (treasure chest: empty / taken slots)
        oamSetHidden(&oamSub, SOAM_WELL_FIRST + cell, true);
        return;
    }
    u8 t = rarity < WELL_TINTS ? rarity : 0;
    // prio 2 like the icons, a higher OAM id: under the icon, over the parchment, under the text layer
    oamSet(&oamSub, SOAM_WELL_FIRST + cell, x - 1, y - 1, 2, WELL_PAL, SpriteSize_32x32, SpriteColorFormat_256Color,
           sWellGfx[t], -1, false, false, false, false, false);
}

void SubGfx_UseBig(void)
{
    if (sBig || !sActive)
        return;
    PERF_BEGIN;
    u8 h[4];
    if (!Asset_ReadAt(BIG_PATH, 0, h, 4) || memcmp(h, "ICL2", 4))
        Asset_Fail("big icons missing", BIG_PATH);
    MakeWells();
    sBig = true;
    sDragGfx = oamAllocateGfx(&oamSub, SpriteSize_32x32, SpriteColorFormat_256Color);
    sDragItem = ITEM_NONE;
    for (int c = 0; c < BIG_CELLS; c++) {
        sBigGfx[c] = oamAllocateGfx(&oamSub, SpriteSize_32x32, SpriteColorFormat_256Color);
        sBigItem[c] = ITEM_NONE;
        sBigDim[c] = false;
    }
    PERF_END;
}

// Load item's big icon into cell (dim: its colours turned slate: a sold-out / unsellable item). False = none.
_Static_assert(BIG_BYTES <= 1056 && BIG_FILE_BYTES <= 544, "sWork");
static bool BigLoad(u8 cell, u16 item, bool dim)
{
    if (!sBigGfx[cell])
        return false;
    if (sBigItem[cell] == item && sBigDim[cell] == dim && !sBigFit[cell])
        return true;
    if (sBigFit[cell]) {
        sBigFit[cell] = 0;
        sBigItem[cell] = ITEM_NONE;
    }
    u8 pal = 1 + cell / 16, bank = cell % 16;
    u8 *const ic = WORK_IC, *const rec = WORK_REC;
    if (!Asset_ReadAt(BIG_PATH, 8 + (u32)gItems[item].icon * BIG_FILE_BYTES, rec, BIG_FILE_BYTES))
        return false;
    memcpy(ic, rec, 32);
    if (dim) {                                         // (shop) slate, its shading kept
        u16 *c = (u16 *)ic;
        for (int i = 1; i < 16; i++) {
            int r = c[i] & 31, g = (c[i] >> 5) & 31, b = (c[i] >> 10) & 31, l = (r * 3 + g * 6 + b) / 10;
            c[i] = RGB15(5 + l * 11 / 31, 5 + l * 11 / 31, 7 + l * 12 / 31);
        }
    }
    if (sBigItem[cell] != item) {
        Asset_Unnibble(ic + 32, rec + 32, 32 * 32);
        Upload8(sBigGfx[cell], ic + 32, 32, 32, bank);
    }
    ExtPal(pal, bank, (const u16 *)ic);
    sBigItem[cell] = item;
    sBigDim[cell] = dim;
    sCellItem[cell] = ITEM_NONE;                       // the bank now holds this icon's colours
    return true;
}

void SubGfx_SetCellBig(u8 cell, u16 item, int x, int y, bool hide)
{
    if (item == ITEM_NONE || !sBig || cell >= BIG_CELLS || !BigLoad(cell, item, false)) {
        SubGfx_HideCell(cell);
        return;
    }
    u8 pal = 1 + cell / 16;
    // prio 2: under the text layer (stack counts draw over the icon), over the panel
    oamSet(&oamSub, SOAM_CELL_FIRST + cell, x - 4, y - 4, 2, pal, SpriteSize_32x32, SpriteColorFormat_256Color,
           sBigGfx[cell], -1, false, hide, false, false, false);
}

void SubGfx_SetCellBigEx(u8 cell, u16 item, int x, int y, u8 prio, bool dim)
{
    if (item == ITEM_NONE || !sBig || cell >= BIG_CELLS || !BigLoad(cell, item, dim)) {
        SubGfx_HideCell(cell);
        return;
    }
    oamSet(&oamSub, SOAM_CELL_FIRST + cell, x - 4, y - 4, prio, 1 + cell / 16, SpriteSize_32x32,
           SpriteColorFormat_256Color, sBigGfx[cell], -1, false, false, false, false, false);
}

// ic: 16 colours, then 32 x 32 px. The art's box averaged down to at most px, each result the nearest of its colours.
// (h: src is a creature's frame instead)
static int StgRow(const MobFileHeader *h, int y);
static int StgCol(const MobFileHeader *h, int x);
static u8 StgPx(const u8 *row, int c);
static inline u8 FitPx(const u8 *src, const MobFileHeader *h, int x, int y)
{
    return h ? StgPx(src + StgRow(h, y), StgCol(h, x)) : src[y * 32 + x];
}
static void FitIcon(const u16 *pal, const u8 *src, const MobFileHeader *h, u8 *out, int px)
{
    int W = h ? h->w : 32, H = h ? h->h : 32, x0 = W, x1 = 0, y0 = H, y1 = 0;
    for (int i = 0; i < W * H; i++)
        if (FitPx(src, h, i % W, i / W)) {
            int x = i % W, y = i / W;
            x0 = x < x0 ? x : x0; x1 = x >= x1 ? x + 1 : x1;
            y0 = y < y0 ? y : y0; y1 = y >= y1 ? y + 1 : y1;
        }
    memset(out, 0, 1024);
    if (x1 <= x0)
        return;
    int w = x1 - x0, ht = y1 - y0, m = w > ht ? w : ht, dw = m > px ? w * px / m : w, dh = m > px ? ht * px / m : ht;
    if (h && m > px) {                                  // a creature: by a whole factor, 2 x 2 or 3 x 3 pixels to one
        int f = (m + px - 1) / px;
        w = w / f * f; ht = ht / f * f;
        dw = w / f; dh = ht / f;
    }
    dw = dw ? dw : 1; dh = dh ? dh : 1;
    int ox = 16 - dw / 2, oy = 16 - dh / 2;
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++) {
            if (m <= px) {
                out[(oy + y) * 32 + ox + x] = FitPx(src, h, x0 + x, y0 + y);
                continue;
            }
            int fx0 = x * w * 16 / dw, fx1 = (x + 1) * w * 16 / dw, fy0 = y * ht * 16 / dh, fy1 = (y + 1) * ht * 16 / dh;
            int r = 0, g = 0, b = 0, a = 0, all = 0;
            for (int sy = fy0 >> 4; sy * 16 < fy1; sy++)
                for (int sx = fx0 >> 4; sx * 16 < fx1; sx++) {
                    int ax = (sx * 16 + 16 < fx1 ? sx * 16 + 16 : fx1) - (sx * 16 > fx0 ? sx * 16 : fx0);
                    int ay = (sy * 16 + 16 < fy1 ? sy * 16 + 16 : fy1) - (sy * 16 > fy0 ? sy * 16 : fy0);
                    int k = ax * ay;
                    all += k;
                    u8 v = FitPx(src, h, x0 + sx, y0 + sy);
                    if (!v)
                        continue;
                    a += k;
                    r += k * (pal[v] & 31); g += k * (pal[v] >> 5 & 31); b += k * (pal[v] >> 10 & 31);
                }
            if (a * 100 < all * 43)
                continue;
            r = r * 4 / a; g = g * 4 / a; b = b * 4 / a;
            int best = 1, bd = 1 << 30;
            for (int c = 1; c < 16; c++) {
                int er = (pal[c] & 31) * 4 - r, eg = (pal[c] >> 5 & 31) * 4 - g, eb = (pal[c] >> 10 & 31) * 4 - b;
                int d = 2 * er * er + 4 * eg * eg + 3 * eb * eb;
                if (d < bd) { bd = d; best = c; }
            }
            out[(oy + y) * 32 + ox + x] = (u8)best;
        }
}

static bool sOver;                      // big pictures and the stage over the text canvas's paper, not under it
void SubGfx_Over(bool on) { sOver = on; }

void SubGfx_SetCellFit(u8 cell, u16 item, int cx, int cy, int px)
{
    if (item == ITEM_NONE || !sBig || cell >= BIG_CELLS || !sBigGfx[cell]) {
        SubGfx_HideCell(cell);
        return;
    }
    u8 pal = 1 + cell / 16, bank = cell % 16;
    if (sBigItem[cell] != item || sBigFit[cell] != px || sBigDim[cell]) {
        u8 *const ic = WORK_IC, *const rec = WORK_REC, *const fit = WORK_PX;
        if (!Asset_ReadAt(BIG_PATH, 8 + (u32)gItems[item].icon * BIG_FILE_BYTES, rec, BIG_FILE_BYTES)) {
            SubGfx_HideCell(cell);
            return;
        }
        memcpy(ic, rec, 32);
        Asset_Unnibble(ic + 32, rec + 32, 32 * 32);
        FitIcon((const u16 *)ic, ic + 32, NULL, fit, px);
        Upload8(sBigGfx[cell], fit, 32, 32, bank);
        ExtPal(pal, bank, (const u16 *)ic);
        sBigItem[cell] = item;
        sBigFit[cell] = (u8)px;
        sBigDim[cell] = false;
        sCellItem[cell] = ITEM_NONE;
    }
    oamSet(&oamSub, SOAM_CELL_FIRST + cell, cx - 16, cy - 16, sOver ? 1 : 2, pal, SpriteSize_32x32, SpriteColorFormat_256Color,
           sBigGfx[cell], -1, false, false, false, false, false);
}

void SubGfx_SetCellArt(u8 cell, const u8 *art, int x, int y)
{
    u8 *const px = WORK_PX;
    static u16 pl[16];
    if (!art || !sBig || cell >= BIG_CELLS || !sBigGfx[cell]) {
        SubGfx_HideCell(cell);
        return;
    }
    u8 pal = 1 + cell / 16, bank = cell % 16;
    memcpy(pl, art, 32);
    Asset_Unnibble(px, art + 32, 32 * 32);
    Upload8(sBigGfx[cell], px, 32, 32, bank);
    ExtPal(pal, bank, pl);
    sBigItem[cell] = sCellItem[cell] = ITEM_NONE;               // (the next item here loads anew)
    sBigFit[cell] = 0;
    oamSet(&oamSub, SOAM_CELL_FIRST + cell, x, y, 2, pal, SpriteSize_32x32, SpriteColorFormat_256Color,
           sBigGfx[cell], -1, false, false, false, false, false);
}

void SubGfx_HideCell(u8 cell)
{
    Hide(SOAM_CELL_FIRST + cell);
}

// An empty equip slot's hint: an icon (icons.bin index) with its palette turned into a slate silhouette.
void SubGfx_SetCellGhost(u8 cell, u16 icon, int x, int y)
{
    if (icon == 0xFFFF || !sCellGfx[cell]) {
        SubGfx_HideCell(cell);
        return;
    }
    u8 pal = 1 + cell / 16, bank = cell % 16;
    const u8 *ic = Asset_Icon(icon);
    if (!ic) {
        SubGfx_HideCell(cell);
        return;
    }
    const u16 *src = (const u16 *)ic;
    u16 g[16];
    for (int i = 0; i < 16; i++) {
        int c = src[i], r = c & 31, gr = (c >> 5) & 31, b = (c >> 10) & 31;
        int l = (r * 3 + gr * 6 + b) / 10;                       // luma 0..31
        g[i] = i == 0 ? 0 : RGB15(8 + l * 12 / 31, 9 + l * 13 / 31, 12 + l * 14 / 31);
    }
    ExtPal(pal, bank, g);
    Upload8(sCellGfx[cell], ic + 32, 16, 16, bank);
    sCellItem[cell] = ITEM_NONE;                                  // the next real icon reloads its colours
    if (cell < BIG_CELLS)
        sBigItem[cell] = ITEM_NONE;
    oamSet(&oamSub, SOAM_CELL_FIRST + cell, x, y, 1, pal, SpriteSize_16x16, SpriteColorFormat_256Color,
           sCellGfx[cell], -1, false, false, false, false, false);
}

void SubGfx_SetCell(u8 cell, u16 item, int x, int y, bool dim)
{
    if (item == ITEM_NONE || !sCellGfx[cell]) {        // no pixels of its own: the upload went to address 0, a freeze
        SubGfx_HideCell(cell);
        sCellItem[cell] = ITEM_NONE;
        return;
    }
    u8 pal = 1 + cell / 16, bank = cell % 16;
    if (sCellItem[cell] != item) {
        const u8 *ic = Asset_Icon(gItems[item].icon);
        if (!ic) {
            SubGfx_HideCell(cell);
            return;
        }
        ExtPal(pal, bank, (const u16 *)ic);
        Upload8(sCellGfx[cell], ic + 32, 16, 16, bank);
        sCellItem[cell] = item;
        if (cell < BIG_CELLS)
            sBigItem[cell] = ITEM_NONE;
    }
    // Cells sit behind the text canvas (prio 1 < BG0 prio 0) so stack counts overlay them.
    // dim = the item is "lifted" (being dragged): its cell sprite is hidden.
    // Prio 1 = same as the text canvas (BG0): sprites win ties, so icons sit on
    // top of the cell fills; UI/drag sprites use prio 0.
    oamSet(&oamSub, SOAM_CELL_FIRST + cell, x, y, 1, pal, SpriteSize_16x16, SpriteColorFormat_256Color,
           sCellGfx[cell], -1, false, dim, false, false, false);
}

void SubGfx_Drag(u8 cell, int x, int y, int scale256, bool show)
{
    if (!show || scale256 <= 0) {
        Hide(SOAM_DRAG);
        return;
    }
    // affine matrix 0: scale about the sprite centre (no double-size: shrink only)
    oamRotateScale(&oamSub, 0, 0, (1 << 16) / scale256, (1 << 16) / scale256);
    if (sBig && cell < BIG_CELLS && sBigItem[cell] != ITEM_NONE) {     // a big (bag) icon
        oamSet(&oamSub, SOAM_DRAG, x - 4, y - 4, 0, 1 + cell / 16, SpriteSize_32x32, SpriteColorFormat_256Color,
               sBigGfx[cell], 0, false, false, false, false, false);
        return;
    }
    oamSet(&oamSub, SOAM_DRAG, x, y, 0, 1 + cell / 16, SpriteSize_16x16, SpriteColorFormat_256Color,
           sCellGfx[cell], 0, false, false, false, false, false);
}

void SubGfx_DragItem(u16 item, int cx, int cy, int scale256, bool show)
{
    if (!show || scale256 <= 0 || !sBig || !sDragGfx || item >= ITEM_COUNT) {
        Hide(SOAM_DRAG);
        return;
    }
    u8 pal = 1 + DRAG_CELL / 16, bank = DRAG_CELL % 16;
    if (sDragItem != item) {
        u8 *const ic = WORK_IC, *const rec = WORK_REC;
        if (!Asset_ReadAt(BIG_PATH, 8 + (u32)gItems[item].icon * BIG_FILE_BYTES, rec, BIG_FILE_BYTES)) {
            Hide(SOAM_DRAG);
            return;
        }
        Asset_Unnibble(ic + 32, rec + 32, 32 * 32);
        Upload8(sDragGfx, ic + 32, 32, 32, bank);
        memcpy(ic, rec, 32);
        ExtPal(pal, bank, (const u16 *)ic);
        sDragItem = item;
        sCellItem[DRAG_CELL] = ITEM_NONE;              // the bank holds this icon's colours
    }
    oamRotateScale(&oamSub, 0, 0, (1 << 16) / scale256, (1 << 16) / scale256);
    oamSet(&oamSub, SOAM_DRAG, cx - 16, cy - 16, 0, pal, SpriteSize_32x32, SpriteColorFormat_256Color, sDragGfx, 0, false,
           false, false, false, false);
}

// The drag sprite centred on (cx, cy), scaled (256 = 1x, may grow: double-size box) and rotated (degrees).
void SubGfx_DragEx(u8 cell, int cx, int cy, int scale256, int deg, bool show)
{
    SubGfx_DragExPrio(cell, cx, cy, scale256, deg, 0, show);
}

void SubGfx_DragExPrio(u8 cell, int cx, int cy, int scale256, int deg, u8 prio, bool show)
{
    if (!show || scale256 <= 0) {
        Hide(SOAM_DRAG);
        return;
    }
    bool big = sBig && cell < BIG_CELLS && sBigItem[cell] != ITEM_NONE;
    int sz = big ? 32 : 16, inv = (1 << 16) / scale256;
    oamRotateScale(&oamSub, 0, degreesToAngle(deg), inv, inv);
    oamSet(&oamSub, SOAM_DRAG, cx - sz, cy - sz, prio, 1 + cell / 16, big ? SpriteSize_32x32 : SpriteSize_16x16,
           SpriteColorFormat_256Color, big ? sBigGfx[cell] : sCellGfx[cell], 0, true, false, false, false, false);
}

void SubGfx_UiAt(u8 oamId, u8 ui, int x, int y, bool show)
{
    if (!show || !UiLoad(ui)) {
        Hide(oamId);
        return;
    }
    oamSet(&oamSub, oamId, x, y, 0, UI_PAL(ui), sUiSize[ui], SpriteColorFormat_256Color,
           sUiGfx[ui], -1, false, false, false, false, false);
}

void SubGfx_UiEx(u8 oamId, u8 ui, int x, int y, u8 prio, bool hflip, bool show)
{
    if (!show || !UiLoad(ui)) {
        Hide(oamId);
        return;
    }
    oamSet(&oamSub, oamId, x, y, prio, UI_PAL(ui), sUiSize[ui], SpriteColorFormat_256Color, // bank = ui % 16 (baked into the pixels)
           sUiGfx[ui], -1, false, false, hflip, false, false);
}

// A second, faded copy of a UI sprite's colours (ext palette UI_FADE_PAL, same bank), for drawing it faint:
// colours `from`..15 moved `pct` % of the way to `toward` (e.g. worn trail prints sinking into the dirt).
#define UI_FADE_PAL 8
void SubGfx_UiFade(u8 ui, int from, u16 toward, int pct)
{
    if (!sActive || ui >= sSprN)
        return;
    const UiSpriteEntry *e = &sSprTab[ui];
    const u16 *src = sSprPal[ui];
    u16 out[16];
    for (int i = 0; i < 16; i++) {
        u16 c = src[i];
        if (i < from) {
            out[i] = c;
            continue;
        }
        int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
        int tr = toward & 31, tg = toward >> 5 & 31, tb = toward >> 10 & 31;
        r += (tr - r) * pct / 100; g += (tg - g) * pct / 100; b += (tb - b) * pct / 100;
        out[i] = (u16)(r | g << 5 | b << 10);
    }
    ExtPal(UI_FADE_PAL, e->bank & 15, out);
}

void SubGfx_UiFaded(u8 oamId, u8 ui, int x, int y, u8 prio, bool show)
{
    if (!show || !UiLoad(ui)) {
        Hide(oamId);
        return;
    }
    oamSet(&oamSub, oamId, x, y, prio, UI_FADE_PAL, sUiSize[ui], SpriteColorFormat_256Color,
           sUiGfx[ui], -1, false, false, false, false, false);
}

// A UI sprite turned and scaled about its centre (cx, cy) with its own affine matrix (double-size box,
// so the corners never clip). Matrices 0 (drag) and 1 (preview) are taken; games use 2..31.
void SubGfx_UiSpin(u8 oamId, u8 ui, int cx, int cy, u8 matrix, int deg, int scale256, u8 prio, bool show)
{
    if (!show || scale256 <= 0 || !UiLoad(ui)) {
        Hide(oamId);
        return;
    }
    int inv = (1 << 16) / scale256;
    oamRotateScale(&oamSub, matrix, degreesToAngle(deg), inv, inv);
    int w = 8, h = 8;
    switch (sUiSize[ui]) {
    case SpriteSize_16x16: w = h = 16; break;
    case SpriteSize_32x32: w = h = 32; break;
    case SpriteSize_64x64: w = h = 64; break;
    case SpriteSize_32x16: w = 32; h = 16; break;
    case SpriteSize_16x32: w = 16; h = 32; break;
    case SpriteSize_64x32: w = 64; h = 32; break;
    case SpriteSize_32x64: w = 32; h = 64; break;
    default: break;
    }
    oamSet(&oamSub, oamId, cx - w, cy - h, prio, UI_PAL(ui), sUiSize[ui], SpriteColorFormat_256Color,
           sUiGfx[ui], matrix, true, false, false, false, false);
}

int SubGfx_UiFrames(u8 ui)
{
    if (!sActive || ui >= sSprN)
        return 1;
    const UiSpriteEntry *e = &sSprTab[ui];
    return e->frames ? e->frames : 1;
}

void SubGfx_UiFrame(u8 ui, int frame)
{
    if (!sActive || ui >= sSprN)
        return;
    const UiSpriteEntry *e = &sSprTab[ui];
    int n = e->frames ? e->frames : 1;
    frame = frame < 0 ? 0 : frame >= n ? n - 1 : frame;
    if (!UiLoad(ui) || sUiFrame[ui] == frame || !sUiPx[ui])
        return;
    sUiFrame[ui] = (u8)frame;
    Upload8(sUiGfx[ui], sUiPx[ui] + frame * e->w * e->h, e->w, e->h, e->bank & 15);
}

void SubGfx_UiFrom(u8 ui, const u16 *pal, const u8 *px, int w, int h, int ox, int oy)
{
    if (!sActive || ui >= sSprN || !UiLoad(ui))
        return;
    const UiSpriteEntry *e = &sSprTab[ui];
    if (e->w * e->h > (int)sizeof sSpecimenPx)
        return;
    sPxKey = 0xFFFF;                                    // (the still sprites' shared buffer)
    memset(sSpecimenPx, 0, e->w * e->h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int tx = x + ox, ty = y + oy;
            if (tx >= 0 && ty >= 0 && tx < e->w && ty < e->h)
                sSpecimenPx[ty * e->w + tx] = x & 1 ? px[y * (w / 2) + x / 2] >> 4 : px[y * (w / 2) + x / 2] & 15;
        }
    Upload8(sUiGfx[ui], sSpecimenPx, e->w, e->h, e->bank & 15);
    ExtPal(UI_PAL(ui), e->bank & 15, pal);
    sUiFrame[ui] = 0xFF;
}

void SubGfx_Ui(u8 ui, int x, int y, bool show) { SubGfx_UiAt(SOAM_UI_FIRST + ui, ui, x, y, show); }

void SubGfx_Preview(int x, int y, bool show)
{
    if (!show) {
        Hide(SOAM_PREVIEW);
        return;
    }
    // stand frame of the merged player sprite + its palette, 2x via affine double-size
    u16 *const pal = sPal256;
    Player_PaletteInto(pal);
    vramSetBankI(VRAM_I_LCD);
    memcpy((u16 *)VRAM_I + 3 * 256, pal, sizeof sPal256);
    vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
    const u8 *f = Player_MergedFrame(gPlayerGfx.seq[gPlayerGfx.anims[Player_PoseAnim(PANIM_STAND)].first]);
    const u16 *src = (const u16 *)f;
    for (int i = 0; i < PLAYER_CELL * PLAYER_CELL / 2; i++)
        sPreviewGfx[i] = src[i];
    // a 32x32 hero is shown 2x (affine double-size); a 64x64 one already fills the same 64x64 box
    if (PLAYER_CELL == 64) {
        oamRotateScale(&oamSub, 1, 0, -(1 << 8), 1 << 8);       // 1x, negative x = face right
        oamSet(&oamSub, SOAM_PREVIEW, x, y, 2, 3, SpriteSize_64x64, SpriteColorFormat_256Color,
               sPreviewGfx, 1, false, false, false, false, false);
    } else {
        oamRotateScale(&oamSub, 1, 0, -(1 << 7), 1 << 7);       // 2x, negative x = face right
        oamSet(&oamSub, SOAM_PREVIEW, x, y, 2, 3, SpriteSize_32x32, SpriteColorFormat_256Color,
               sPreviewGfx, 1, true, false, false, false, false);
    }
}

// Full-scale hero portrait (equip page): portrait/<key>.bin layers (stand frame, 64x96 =
// 64x64 top + 64x32 bottom, 4bpp tiles) merged back to front like the game sprite, into the preview's gfx
// (top) and the specimen's (bottom), ext palette 3. Prio 2: text-layer cards draw over it.
#define POR_TOP_BYTES4 (64 * 64 / 2)
#define POR_BYTES4     (64 * 96 / 2)
// per draw-order position: the portrait file it came from, its frame and palette (only changed files reload)
#define POR_PATH 80                             // "portrait/<key>.bin" (item keys run past 34 characters)
typedef struct { char path[POR_PATH]; u8 var, pose2, erase; bool ok; u16 pal[16]; u8 px[POR_BYTES4] ALIGN(4); } PorCache;
static PorCache *sPor;
static const u16 *sPorWear;                     // another hero's worn pieces (SubGfx_HeroFace), NULL: this one's
static bool sPorDone;                           // the last build reached the sprite
static bool sPorNoCap;                          // the salon mirror: the hero bareheaded (SubGfx_MirrorHead)

// the cache was kept for the session once the Hero page opened (~64 KB held in every later zone and
// boss fight). SubGfx_Release frees it when the page closes; the next open reads its files again (~35 ms with the
// 16 portrait folders). Inside a page (tabs, outfit changes) it stays, so only changed layers reload.
static void PorFree(void)
{
    free(sPor);
    sPor = NULL;
}

// portrait/<b>/<key>.bin, b = the low hex digit of FNV-1a(key) (tools/pack_assets.py portrait_path):
// a NitroFS open walks its folder's name table, and one flat folder of 2,555 files cost 3-20 ms an open. `name` is
// "<key>" or "<key>.bin"; the hash stops at ".bin".
static void PorPath(char *out, size_t n, const char *name)      // name: a gear key, a look's key or "gear/body.bin"
{
    if (!strncmp(name, "gear/", 5))
        name += 5;
    u32 h = 2166136261u;
    const char *e = strstr(name, ".bin");
    for (const char *c = name; *c && c != e; c++)
        h = (h ^ (u8)*c) * 16777619u;
    snprintf(out, n, e ? "portrait/%x/%s" : "portrait/%x/%s.bin", (unsigned)(h & 15), name);
}
static int sPorTop;                             // the merged portrait's first drawn row (the top of the hair)
static inline int PorAt(int x, int y) { return ((y >> 3) * 8 + (x >> 3)) * 64 + (y & 7) * 8 + (x & 7); }   // tiled 64 wide
#define MIRROR_ROWS 46                          // the mirror: rows from just above the hair (head + shoulders)

// portrait/<key>.bin is "POR2" (tile-sparse like the gear layers' LAY2, data_types.h): the header,
// palette variants, u16 frameOff[frameCount] (block offset / 4, 0 = empty), then per frame u32 tileMask[3] (the
// 96 tiles: 64 of the top, 32 of the bottom) + the set tiles. Unpacks frame `frame` into the dense dst.
#define POR_TILES 96
static bool PorFrame(const u8 *buf, u32 size, u8 frame, u8 *dst)
{
    const LayerFileHeader *h = (const LayerFileHeader *)buf;
    u32 offTab = sizeof(LayerFileHeader) + h->variants * 32u;
    if (frame >= h->frameCount || offTab + h->frameCount * 2u > size)
        return false;
    memset(dst, 0, POR_BYTES4);
    u32 at = ((const u16 *)(buf + offTab))[frame] * 4u;
    if (!at)
        return true;                                // an empty frame: nothing of this layer shows
    if (at < offTab + h->frameCount * 2u || at + 12 > size)
        return false;
    const u32 *m = (const u32 *)(buf + at);
    const u8 *src = buf + at + 12;
    for (u32 t = 0; t < POR_TILES; t++)
        if ((m[t >> 5] >> (t & 31)) & 1) {
            if ((u32)(src - buf) + 32 > size)
                return false;
            memcpy(dst + t * 32, src, 32);
            src += 32;
        }
    return true;
}

// a look tried on: held in both hands when its weapon is and has that picture (else it showed no weapon)
static bool PorTwoHanded(u16 weapon)
{
    if (weapon >= ITEM_COUNT || gWeaponTypes[gItems[weapon].weaponType].stand != PANIM_STAND2)
        return false;
    const char *gear = gItems[weapon].layerFile;
    if (!gear)
        return false;
    char path[POR_PATH];
    PorPath(path, sizeof path, gear);
    u32 size = 0;
    u8 *buf = Asset_Load(path, &size);
    const LayerFileHeader *h = (const LayerFileHeader *)buf;
    bool two = false;
    if (buf && size >= sizeof(LayerFileHeader) && !memcmp(h->magic, "POR2", 4) && h->frameCount > 1) {
        u32 tab = sizeof(LayerFileHeader) + h->variants * 32u;
        two = tab + 4 <= size && ((const u16 *)(buf + tab))[1];
    }
    free(buf);
    return two;
}

// The Mob class is a ribbon pig: the equip page shows the pig with its worn hat / top / weapon
// (formgear.c composite, 8bpp 64x32 in the preview's gfx, colours 224-255 of ext palette 3) at 2x, facing right.
static u8 sFormFrame, sFormFrames;              // the standing frame on show, how many it has (0: a person's portrait)
static bool FormPortrait(int x, int y, bool rebuild)
{
    sFormFrames = 0;
    MobId species = Evolve_Form();                      // the Mob's evolution stage when it fits the 64x32 composite
    const MobGfx *g = species < MOB_SPECIES_COUNT ? Gfx_Mob(species) : NULL;
    if (!g || g->hdr.w != 64 || g->hdr.h != 32) {       // else the class form (the pig)
        species = gClasses[gPlayer.classId].form;
        g = species < MOB_SPECIES_COUNT ? Gfx_Mob(species) : NULL;
    }
    if (!g || g->hdr.w != 64 || g->hdr.h != 32 || !sPreviewGfx)
        return false;
    if (rebuild) {
        u8 *const px = sSpecimenPx;
        sPxKey = 0xFFFF;
        u16 pal[32];
        if (!FormGear_Compose(species, g->seq[g->hdr.anims[ANIM_STAND].first + sFormFrame % (g->hdr.anims[ANIM_STAND].count ? g->hdr.anims[ANIM_STAND].count : 1)], px, pal))
            return false;
        vramSetBankI(VRAM_I_LCD);
        memcpy((u16 *)VRAM_I + 3 * 256 + 224, pal, sizeof pal);
        vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
        const u16 *m = (const u16 *)px;
        for (int i = 0; i < 64 * 32 / 2; i++)
            sPreviewGfx[i] = m[i];
    }
    sFormFrames = g->hdr.anims[ANIM_STAND].count;
    Hide(SOAM_SPECIMEN);
    oamRotateScale(&oamSub, 1, 0, -(1 << 7), 1 << 7);           // 2x, negative x = face right
    // double-size box 128x64; the pig's feet (cell bottom) on the portrait's feet line, centred on the box
    oamSet(&oamSub, SOAM_PREVIEW, x - 32, y + 26, 2, 3, SpriteSize_64x32, SpriteColorFormat_256Color,
           sPreviewGfx, 1, true, false, false, false, false);
    return true;
}

// where pixel `at` of the 64 x 96 portrait (sprite tiles) lies in VRAM: the preview's gfx, then the specimen's
static vu16 *PorVram(int at) { return (vu16 *)(at < 64 * 64 ? sPreviewGfx + at / 2 : sSpecimenGfx + (at - 64 * 64) / 2); }

void SubGfx_Portrait(int x, int y, bool rebuild, bool show)
{
    if (!show) {
        Hide(SOAM_PREVIEW);
        Hide(SOAM_SPECIMEN);
        return;
    }
    if (!sPorWear && FormPortrait(x, y, rebuild))
        return;
    if (rebuild) {
        u16 *const pal = sPal256;
        // on the heap only while it is built (was 6 KB of static RAM for the whole game: the select
        // screen's stage, a big town's map, came up 2 KB short of a block)
        // a plain block: a page never puts the map's song out. No room for it: the layers are put together
        // in the sprite's own VRAM (slower, the same picture); the mirror re-tiles them, so it needs the block
        u8 *merged = Asset_Fits(64 * 96 + 12 * 1024) ? malloc(64 * 96) : NULL;
        if ((!merged && sPorNoCap) || !Asset_Fits(10 * 1024)) {
            Log("no memory for the portrait, largest block %lu KB", (unsigned long)Log_HeapLargestKb());
            free(merged);
            return;                                 // no room now: the last portrait stays
        }
        if (merged)
            memset(merged, 0, 64 * 96);
        else
            for (int i = 0; i < 64 * 96 / 2; i++)
                *PorVram(i * 2) = 0;
        memset(pal, 0, sizeof sPal256);
        // only with room to spare: where it left none, the layers' files put the map's song out
        if (!sPor && !sPorWear && Asset_Fits((SLOT_COUNT + 2) * sizeof *sPor + 24 * 1024))
            sPor = calloc(SLOT_COUNT + 2, sizeof *sPor);
        // (seen in a UI sweep: an empty Hero page in Peridot) the cache is ~50 KB in one block; in a busy
        // town there may be no such block, and every layer was skipped (a blank portrait). Then one layer at a time
        // goes through a single 3 KB scratch entry, read fresh each time.
        // the scratch entry is the still sprites' shared buffer
        _Static_assert(sizeof(PorCache) <= sizeof sSpecimenPx, "a portrait layer outgrew sSpecimenPx");
        PorCache *one = sPor && !sPorWear ? NULL : (PorCache *)sSpecimenPx;
        if (one)
            sPxKey = 0xFFFF;
        bool pose2 = sPorWear ? PorTwoHanded(sPorWear[SLOT_WEAPON]) : Player_PoseAnim(PANIM_STAND) == PANIM_STAND2;
#ifdef DEBUG_PROF
        u32 porT0 = Prof_Now(), porFiles = 0;
#endif
        // same order as the game sprite: gear back to front, face + hair (banks 12, 13) before the face acc.
        for (int q = 0; q < SLOT_COUNT + 2; q++) {
            int s = q < SLOT_FACE_ACC ? q : q < SLOT_FACE_ACC + 2 ? 12 + (q - SLOT_FACE_ACC) : q - 2;
            bool look = q >= SLOT_FACE_ACC && q < SLOT_FACE_ACC + 2;
            u8 var = s == SLOT_BODY ? Player_SkinVariant() : 0xFF;
            char path[POR_PATH], alt[POR_PATH] = "";
            u8 ckey;                                    // cache key: the face also follows the skin (SkinFixPal)
            if (sPorNoCap && s == SLOT_CAP)
                continue;
            if (look) {
                const char *key = Player_LookKey((u8)(s - 12), &var);
                if (!key)
                    continue;
                PorPath(path, sizeof path, key);
            } else {
                if (s >= 12)
                    continue;
                u16 own = sPorWear && s != SLOT_BODY ? sPorWear[s] : ITEM_NONE;
                const char *gear = !sPorWear || s == SLOT_BODY ? Player_VisualFile((u8)s) : own != ITEM_NONE && gSlotInfo[s].visual ? gItems[own].layerFile : NULL;
                if (!gear)
                    continue;
                PorPath(path, sizeof path, gear);
                // (beta B10) a look with no portrait art yet (a set's outfit, a new cosmetic): the worn
                // item's portrait instead of a bare body
                u16 eq = sPorWear ? own : gPlayer.equip[s];
                const char *eg = eq != ITEM_NONE ? gItems[eq].layerFile : NULL;
                if (eg && strcmp(eg, gear))
                    PorPath(alt, sizeof alt, eg);
            }
            PorCache *pc = one ? one : sPor ? &sPor[q] : NULL;
            if (!pc)
                continue;
            if (pc == one)
                pc->path[0] = 0;                        // (the scratch entry holds nothing yet: read it)
            ckey = (look && s == 12) ? (u8)(var + 16 * Player_SkinVariant()) : var;
            if (strcmp(pc->path, path) || pc->var != ckey || pc->pose2 != pose2) {
                snprintf(pc->path, sizeof pc->path, "%s", path);
                pc->var = ckey;
                pc->pose2 = pose2;
                pc->ok = false;
                u32 size = 0;
#ifdef DEBUG_PROF
                porFiles++;
#endif
                u8 *buf = Asset_Load(path, &size);
                if (!buf && alt[0])
                    buf = Asset_Load(alt, &size);
                const LayerFileHeader *h = (const LayerFileHeader *)buf;
                if (buf && size >= sizeof(LayerFileHeader) && !memcmp(h->magic, "POR2", 4) &&
                    sizeof(LayerFileHeader) + h->variants * 32u <= size &&
                    // frame 1 = stand2 (two-handed weapons)
                    PorFrame(buf, size, h->frameCount > 1 && pose2 ? 1 : 0, pc->px)) {
                    const u16 *hp = var < h->variants ? (const u16 *)(buf + sizeof(LayerFileHeader)) + var * 16 : h->pal;
                    memcpy(pc->pal, hp, sizeof pc->pal);
                    if (look && s == 12)
                        Player_SkinFixPal(pc->pal);
                    pc->erase = h->eraseIndex;
                    pc->ok = true;
                }
                free(buf);                          // no portrait art for this item: the layer is skipped
            }
            if (!pc->ok)
                continue;
            memcpy(&pal[s * 16], pc->pal, sizeof pc->pal);
            const u32 *src = (const u32 *)pc->px;
            for (int w = 0; w < POR_BYTES4 / 4; w++) {
                u32 v = src[w];
                if (!v)
                    continue;
                if (!merged) {
                    vu16 *g = PorVram(w * 8);
                    for (int p = 0; p < 4; p++, v >>= 8) {      // (VRAM: two pixels at a time)
                        u8 a0 = v & 0xF, a1 = (v >> 4) & 0xF;
                        u16 was = g[p];
                        if (a0)
                            was = (u16)((was & 0xFF00) | (a0 == pc->erase ? 0 : s * 16 + a0));
                        if (a1)
                            was = (u16)((was & 0xFF) | (a1 == pc->erase ? 0 : s * 16 + a1) << 8);
                        g[p] = was;
                    }
                    continue;
                }
                u8 *d = merged + w * 8;
                for (int p = 0; p < 8; p++, v >>= 4) {
                    u8 a = v & 0xF;
                    if (a)
                        d[p] = a == pc->erase ? 0 : (u8)(s * 16 + a);
                }
            }
        }
#ifdef DEBUG_PROF
        if (porFiles)
            Log("portrait: %lu files loaded in %lu us", (unsigned long)porFiles,
                (unsigned long)((Prof_Now() - porT0) * 1000ull / 33514));
#endif
        // the first drawn row: the top of the hair. merged is in sprite tiles (8 x 8 px, 8 tiles a row),
        // not pixel rows: this scanned tiles as rows, so the mirror's start fell mid tile-row whenever the hair's
        // first tile wasn't in column 0, and the face slid sideways and wrapped (a spiky cut such as Rebel)
        for (sPorTop = 0; sPorTop < 95; sPorTop++) {
            bool any = false;
            for (int x = 0; x < 64 && !any; x++)
{
                int at = PorAt(x, sPorTop);
                any = merged ? merged[at] != 0 : (*PorVram(at) >> (at & 1) * 8 & 0xFF) != 0;
            }
            if (any)
                break;
        }
        vramSetBankI(VRAM_I_LCD);
        memcpy((u16 *)VRAM_I + 3 * 256, pal, sizeof sPal256);
        vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
        if (sPorNoCap) {                            // the mirror: 64 rows from just above the hair, the rest blank
            int y0 = sPorTop > 3 ? sPorTop - 3 : 0;
            int rows = 96 - y0 < MIRROR_ROWS ? 96 - y0 : MIRROR_ROWS;    // head and shoulders only
            for (int i = 0; i < 64 * 64 / 2; i++) {     // re-tiled from row y0 (VRAM: 16-bit writes)
                int at = i * 2, y = (at >> 9) * 8 + ((at & 63) >> 3), x = ((at >> 6) & 7) * 8 + (at & 7);
                const u8 *px = y < rows ? &merged[PorAt(x, y0 + y)] : NULL;
                sPreviewGfx[i] = px ? (u16)(px[0] | px[1] << 8) : 0;
            }
            sSpecimenKey = 0xFFFF;
            free(merged);
            sPorDone = true;
            return;
        }
        const u16 *m = (const u16 *)merged;
        for (int i = 0; m && i < 64 * 64 / 2; i++)
            sPreviewGfx[i] = m[i];
        for (int i = 0; m && i < 64 * 32 / 2; i++)
            sSpecimenGfx[i] = m[64 * 64 / 2 + i];
        free(merged);
        sSpecimenKey = 0xFFFF;                      // the specimen gfx now holds the portrait
    }
    // faces right like the preview: hflip both halves (each is 64 wide, so they stay aligned)
    oamSet(&oamSub, SOAM_PREVIEW, x, y, 2, 3, SpriteSize_64x64, SpriteColorFormat_256Color,
           sPreviewGfx, -1, false, false, true, false, false);
    oamSet(&oamSub, SOAM_SPECIMEN, x, y + 64, 2, 3, SpriteSize_64x32, SpriteColorFormat_256Color,
           sSpecimenGfx, -1, false, false, true, false, false);
}

void SubGfx_PortraitDrop(void) { PorFree(); }

void SubGfx_PortraitIdle(int x, int y, int t)
{
    if (sFormFrames) {
        int f = t / 11 % sFormFrames;
        if (f != sFormFrame) {
            sFormFrame = (u8)f;
            FormPortrait(x, y, true);
        }
        return;
    }
    static const u8 kUp[4] = { 0, 0, 1, 1 };                    // chest and head sink a pixel over the hips, and rise
    oamSetXY(&oamSub, SOAM_PREVIEW, x, y + kUp[t / 22 & 3]);
}

// The salon mirror:
// the portrait without the cap, from just above the hair, scale256/256 times (affine 1,
// double size: a 64x64 sprite in a 128x128 box centred on (cx, cy)), facing right like the portrait.
void SubGfx_MirrorHead(int cx, int cy, int scale256, bool rebuild, bool show)
{
    if (!show) {
        Hide(SOAM_PREVIEW);
        Hide(SOAM_SPECIMEN);
        return;
    }
    if (rebuild) {
        sPorNoCap = true;
        SubGfx_Portrait(0, 0, true, true);
        sPorNoCap = false;
        Hide(SOAM_SPECIMEN);
    }
    s32 inv = (1 << 16) / scale256;
    oamRotateScale(&oamSub, 1, 0, -inv, inv);                      // negative x = face right
    oamSet(&oamSub, SOAM_PREVIEW, cx - 64, cy - 64, 2, 3, SpriteSize_64x64, SpriteColorFormat_256Color,
           sPreviewGfx, 1, true, false, false, false, false);
}

// (the post counter) Another of your heroes, bareheaded like the salon mirror: built from what their save says
// they wear, without touching this one's gear. false: a monster form, or no room; nothing is drawn then.
bool SubGfx_HeroFace(const PlayerLook *look, const u16 *equip, const u16 *cosmetic, u8 classId)
{
    if (!sActive || classId >= CLASS_COUNT || gClasses[classId].form < MOB_SPECIES_COUNT)
        return false;
    u16 wear[SLOT_COUNT];
    for (int s = 0; s < SLOT_COUNT; s++) {
        wear[s] = cosmetic[s] < ITEM_COUNT ? cosmetic[s] : equip[s] < ITEM_COUNT ? equip[s] : ITEM_NONE;
        if (s == SLOT_WEAPON || s == SLOT_SHIELD)
            wear[s] = ITEM_NONE;                    // (they would cross the face)
    }
    PlayerLook own = gPlayer.look;                  // the look's art and colours are read from here
    gPlayer.look = *look;
    sPorWear = wear;
    sPorNoCap = true;
    sPorDone = false;
    SubGfx_Portrait(0, 0, true, true);
    sPorNoCap = false;
    sPorWear = NULL;
    gPlayer.look = own;
    Hide(SOAM_PREVIEW);
    Hide(SOAM_SPECIMEN);
    return sPorDone;
}

// that face at scale256 / 256, its lower edge (the shoulders) on y, over the text layer
void SubGfx_HeroFaceAt(int cx, int y, int scale256, bool show)
{
    if (!show) {
        Hide(SOAM_PREVIEW);
        return;
    }
    s32 inv = (1 << 16) / scale256;
    oamRotateScale(&oamSub, 1, 0, -inv, inv);
    oamSet(&oamSub, SOAM_PREVIEW, cx - 64, y - (MIRROR_ROWS - 32) * scale256 / 256 - 64, 1, 3, SpriteSize_64x64,
           SpriteColorFormat_256Color, sPreviewGfx, 1, true, false, false, false, false);
}

// 4bpp mob frame (w x h, row-major 8x8 tiles) -> one byte per pixel in a 64x64 box,
// centred horizontally with the feet on the bottom edge.
static bool sSpecimenOnDark;

void SubGfx_SpecimenOnDark(bool on) { sSpecimenOnDark = on; }
static bool sSpecimenFlip;          // mirrored (a snare's animal walking the other way)
void SubGfx_SpecimenFlip(bool on) { sSpecimenFlip = on; }

// (the Black Knight was a dark figure on the boss panel's dark card) the mean brightness of the
// drawn pixels, 0..31; under SPEC_DARK on a dark card, every clear pixel touching the figure becomes SPEC_EDGE_IX,
// a light edge (ext palette 4, entry 16: the mob's own 16 colours are entries 0..15)
#define SPEC_DARK    9                  // (Black Knight 6.6, Stumpy 6.9 get it; Pianus 11, Mano 15 don't)
#define SPEC_EDGE_IX 16
#define SPEC_EDGE    RGB15(25, 23, 19)

static int SpecimenLuma(const u16 *pal)
{
    u32 sum = 0, n = 0, l[16];
    for (int i = 0; i < 16; i++) {
        u16 c = pal[i];
        l[i] = (u32)(2 * (c & 31) + 5 * ((c >> 5) & 31) + ((c >> 10) & 31)) / 8;   // ~ Rec.601, 0..31
    }
    for (int i = 0; i < 64 * 64; i++)
        if (sSpecimenPx[i]) {
            sum += l[sSpecimenPx[i]];
            n++;
        }
    return n ? (int)(sum / n) : 31;
}

static void SpecimenEdge(void)
{
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            u8 *p = &sSpecimenPx[y * 64 + x];
            if (*p)
                continue;
            bool touch = (x > 0 && sSpecimenPx[y * 64 + x - 1] && sSpecimenPx[y * 64 + x - 1] != SPEC_EDGE_IX) ||
                         (x < 63 && sSpecimenPx[y * 64 + x + 1] && sSpecimenPx[y * 64 + x + 1] != SPEC_EDGE_IX) ||
                         (y > 0 && sSpecimenPx[(y - 1) * 64 + x] && sSpecimenPx[(y - 1) * 64 + x] != SPEC_EDGE_IX) ||
                         (y < 63 && sSpecimenPx[(y + 1) * 64 + x] && sSpecimenPx[(y + 1) * 64 + x] != SPEC_EDGE_IX);
            if (touch)
                *p = SPEC_EDGE_IX;
        }
}

void SubGfx_Specimen(MobId species, int x, int y, bool silhouette, bool show)
{
    if (!show || !sActive) {
        Hide(SOAM_SPECIMEN);
        sSpecimenFlip = false;                          // (a hidden one is done with: the next starts unmirrored)
        return;
    }
    u16 key = species | (silhouette ? 0x8000 : 0) | (sSpecimenOnDark ? 0x4000 : 0);
    // (perf, wave 4F) the picture last worked out stays in sSpecimenPx: the same one again (the boss
    // panel opening on the same boss; each open's Acquire makes a new sprite) only goes back up (~4 ms a time)
    static u16 sPxPal[16];
    static bool sPxEdge;
    if (sSpecimenKey != key && sPxKey == key) {
        ExtPal(4, 0, sPxPal);
        if (sPxEdge) {
            u16 edge[16] = { SPEC_EDGE };
            ExtPal(4, 1, edge);
        }
        Upload8(sSpecimenGfx, sSpecimenPx, 64, 64, 0);
        sSpecimenKey = key;
    }
    if (sSpecimenKey != key) {
        sPxKey = 0xFFFF;                                // (sSpecimenPx is rewritten below)
        // (perf, wave 4F) a monster on this map: its sheet is in RAM already (gfx.c), read from there; the
        // boss panel's open re-read the world boss's file every time (~9 ms of a 32 ms open)
        const MobGfx *mg = Gfx_Mob(species);
        u8 *own = mg && mg->buf ? NULL : Asset_Load(gMobFiles[species], NULL);
        const u8 *buf = own ? own : mg ? mg->buf : NULL;
        if (!buf || (memcmp(buf, "MOB2", 4) && memcmp(buf, "MOB1", 4))) {   // no memory for it (DS mode, a
            free(own);                                  // full map): no picture, where it used to stop the game
            sSpecimenKey = 0xFFFF;
            Hide(SOAM_SPECIMEN);
            return;
        }
        const MobFileHeader *h = (const MobFileHeader *)buf;
        const u8 *seq = buf + sizeof(MobFileHeader);
        const u8 *body = buf + ((sizeof(MobFileHeader) + 2 * h->seqLen + 3) & ~3u);
        u8 frame = seq[h->anims[ANIM_STAND].first];
        u32 *dense = malloc(h->frameBytes);             // the frame expanded (MOB2: its chunks in turn)
        if (!dense) {
            free(own);
            sSpecimenKey = 0xFFFF;
            Hide(SOAM_SPECIMEN);
            return;
        }
        if (buf[3] == '2') {
            static const u32 kClear[2] = { 0, 0 };
            u32 chunks = h->frameBytes > 2048 ? h->frameBytes / 2048u : 1u, cb = h->frameBytes / chunks;
            const u16 *chunkOff = (const u16 *)body;
            for (u32 c = 0; c < chunks; c++) {
                u16 o = chunkOff[frame * chunks + c];
                Gfx_Unsparse(o ? buf + (u32)o * 4 : (const u8 *)kClear, dense + c * cb / 4, cb / 32);
            }
        } else
            memcpy(dense, body + frame * h->frameBytes, h->frameBytes);
        const u8 *src = (const u8 *)dense;
        memset(sSpecimenPx, 0, sizeof sSpecimenPx);
        if (h->w == 128 && h->h == 128) {               // the Abomination: its four 64x64 quarters
#define BIGPX(X, Y) ({ int q_ = ((Y) >= 64) * 2 + ((X) >= 64), lx_ = (X) & 63, ly_ = (Y) & 63; \
            u8 b_ = src[q_ * (64 * 64 / 2) + ((ly_ / 8) * 8 + lx_ / 8) * 32 + (ly_ % 8) * 4 + (lx_ % 8) / 2]; \
            (u8)((lx_ & 1) ? b_ >> 4 : b_ & 15); })
            int x0 = 128, x1 = -1, y0 = 128, y1 = -1;   // (mob.c DrawBig) the figure alone, at its own size if
            for (int py = 0; py < 128; py++)            // it fits the box (the council), else shrunk to it
                for (int px = 0; px < 128; px++)
                    if (BIGPX(px, py)) {
                        if (px < x0) x0 = px;
                        if (px > x1) x1 = px;
                        if (py < y0) y0 = py;
                        if (py > y1) y1 = py;
                    }
            int fw = x1 - x0 + 1, fh = y1 - y0 + 1, big = fw > fh ? fw : fh, div = big > 64 ? big : 64;
            int ow = fw * 64 / div, oh = fh * 64 / div;
            for (int py = 0; py < oh; py++)
                for (int px = 0; px < ow; px++)
                    sSpecimenPx[(64 - oh + py) * 64 + (64 - ow) / 2 + px] = BIGPX(x0 + px * div / 64, y0 + py * div / 64);
        }
        int z = (h->w <= 32 && h->h <= 32) ? 2 : 1;      // small mobs shown at 2x
        int ox = (64 - h->w * z) / 2, oy = 64 - h->h * z;
        int tw = h->w / 8;
        for (int py = 0; h->w <= 64 && h->h <= 64 && py < h->h; py++)
            for (int px = 0; px < h->w; px++) {
                u8 b = src[((py / 8) * tw + px / 8) * 32 + (py % 8) * 4 + (px % 8) / 2];
                u8 v = (px & 1) ? b >> 4 : b & 15;
                for (int dy = 0; dy < z; dy++)
                    for (int dx = 0; dx < z; dx++)
                        sSpecimenPx[(oy + py * z + dy) * 64 + ox + px * z + dx] = v;
            }
        u16 pal[16];
        for (int i = 0; i < 16; i++)
            pal[i] = silhouette ? RGB15(9, 6, 5) : h->pal[i];
        ExtPal(4, 0, pal);
        sPxEdge = false;
        if (sSpecimenOnDark && !silhouette && SpecimenLuma(pal) < SPEC_DARK) {
            u16 edge[16] = { SPEC_EDGE };
            ExtPal(4, 1, edge);
            SpecimenEdge();
            sPxEdge = true;
        }
        memcpy(sPxPal, pal, sizeof pal);
        Upload8(sSpecimenGfx, sSpecimenPx, 64, 64, 0);
        free(dense);
        free(own);
        sSpecimenKey = key;
        sPxKey = key;
    }
    oamSet(&oamSub, SOAM_SPECIMEN, x, y, 1, 4, SpriteSize_64x64, SpriteColorFormat_256Color,
           sSpecimenGfx, -1, false, false, sSpecimenFlip, false, false);
}

// (the Cohort's shop showed a stranger's face) a keeper's own face for the shop page: the NPC's
// stand frame, its head and shoulders (the top 32 rows of its art, centred on them) in the specimen sprite's top-left
// 32x32, the rest clear. The sheets are MOB1 / MOB2 like a monster's. npc < 0 (or no memory) hides it.
static u8 *StgFile(const char *file);
bool SubGfx_NpcFace(int npc, int x, int y, bool show)
{
    if (!show || !sActive || npc < 0 || npc >= NPC_COUNT) {
        Hide(SOAM_SPECIMEN);
        return false;
    }
    u16 key = 0x2000 | (u16)npc;                        // (apart from SubGfx_Specimen's species keys)
    if (sSpecimenKey != key) {
        u8 *buf = StgFile(gNpcs[npc].file);
        if (!buf || (memcmp(buf, "MOB2", 4) && memcmp(buf, "MOB1", 4))) {
            free(buf);
            sSpecimenKey = 0xFFFF;
            Hide(SOAM_SPECIMEN);
            return false;
        }
        const MobFileHeader *h = (const MobFileHeader *)buf;
        const u8 *seq = buf + sizeof(MobFileHeader);
        const u8 *body = buf + ((sizeof(MobFileHeader) + 2 * h->seqLen + 3) & ~3u);
        u8 frame = seq[0];
        u32 *dense = h->w <= 64 && h->h <= 64 ? malloc(h->frameBytes) : NULL;
        if (!dense) {
            free(buf);
            sSpecimenKey = 0xFFFF;
            Hide(SOAM_SPECIMEN);
            return false;
        }
        if (buf[3] == '2') {
            static const u32 kClear[2] = { 0, 0 };
            u32 chunks = h->frameBytes > 2048 ? h->frameBytes / 2048u : 1u, cb = h->frameBytes / chunks;
            const u16 *chunkOff = (const u16 *)body;
            for (u32 c = 0; c < chunks; c++) {
                u16 o = chunkOff[frame * chunks + c];
                Gfx_Unsparse(o ? buf + (u32)o * 4 : (const u8 *)kClear, dense + c * cb / 4, cb / 32);
            }
        } else
            memcpy(dense, body + frame * h->frameBytes, h->frameBytes);
        const u8 *src = (const u8 *)dense;
        int tw = h->w / 8;
#define NPX(px, py) ((src[(((py) / 8) * tw + (px) / 8) * 32 + ((py) % 8) * 4 + ((px) % 8) / 2] >> (((px) & 1) * 4)) & 15)
        int top = -1;                                   // the art's first row, and the middle of its top 24 rows
        for (int py = 0; py < h->h && top < 0; py++)
            for (int px = 0; px < h->w; px++)
                if (NPX(px, py)) {
                    top = py;
                    break;
                }
        long sx = 0, n = 0;
        for (int py = top; top >= 0 && py < top + 24 && py < h->h; py++)
            for (int px = 0; px < h->w; px++)
                if (NPX(px, py)) {
                    sx += px;
                    n++;
                }
        int cx = n ? (int)(sx / n) : h->w / 2;
        int x0 = cx - 16, y0 = top < 0 ? 0 : top - 1;
        memset(sSpecimenPx, 0, sizeof sSpecimenPx);
        for (int py = 0; py < 32; py++)
            for (int px = 0; px < 32; px++) {
                int ax = x0 + px, ay = y0 + py;
                if (ax >= 0 && ax < h->w && ay >= 0 && ay < h->h)
                    sSpecimenPx[py * 64 + px] = NPX(ax, ay);
            }
#undef NPX
        ExtPal(4, 0, h->pal);
        Upload8(sSpecimenGfx, sSpecimenPx, 64, 64, 0);
        free(dense);
        free(buf);
        sSpecimenKey = key;
    }
    oamSet(&oamSub, SOAM_SPECIMEN, x, y, 1, 4, SpriteSize_64x64, SpriteColorFormat_256Color,
           sSpecimenGfx, -1, false, false, false, false, false);
    return true;
}

void SubGfx_QuickSlot(u8 k, u16 item, int x, int y)
{
    if (item == ITEM_NONE) {
        Hide(SOAM_QUICK_FIRST + k);
        return;
    }
    if (sQuickItem[k] != item) {
        const u8 *ic = Asset_Icon(gItems[item].icon);
        if (!ic)
            return;
        ExtPal(5, k, (const u16 *)ic);
        Upload8(sQuickGfx[k], ic + 32, 16, 16, k);
        sQuickItem[k] = item;
    }
    // prio 1 = the text canvas's: sprites win ties, so the icon sits on top of its box
    oamSet(&oamSub, SOAM_QUICK_FIRST + k, x, y, 1, 5, SpriteSize_16x16, SpriteColorFormat_256Color,
           sQuickGfx[k], -1, false, false, false, false, false);
}

void SubGfx_HideQuick(void)
{
    for (int k = 0; k < 4; k++)
        Hide(SOAM_QUICK_FIRST + k);
}

// ------------------------------------------------------------------ gauges (bar kit)
// ui/bars.bin (tools/bar_art.py pack): "BAR1", count, the 256-colour palette (ext palette 10), a table of
// canvases (frame box, well box, orientation, the hw piece size it's cut into) and their 8bpp pixels.

#define GAUGE_PAL 10
#define GAUGE_SIDES 3
#define GAUGE_PIECES 8
typedef struct { u16 w, h; u8 fx, fy, fw, fh, wx, wy, ww, wh, orient, pw, ph, _p; u32 off; } BarEntry;
_Static_assert(sizeof(BarEntry) == 20, "ui/bars.bin table entry");
typedef struct { s16 lo, hi; u8 tone; } GaugeSeg;
typedef struct {
    bool open, dirty, noArt;                    // noArt: px not read yet (SubGfx_GaugeFlush)
    u8 art, oam0, pieces;
    s16 x, y;
    u8 *buf;                                    // the composed canvas (w * h, palette indices)
    u8 *px;                                     // the art it is composed from (w * h)
    u16 *gfx[GAUGE_PIECES];
    GaugeSeg seg[GAUGE_SEGS], side[GAUGE_SIDES];
    s16 needle, markLo, markHi;
} Gauge;
static Gauge sGauge[GAUGE_SLOTS];
static u8 sGaugeOam = SOAM_GAUGE_FIRST;         // next free OAM id (gauges open in order, close all together)

#define BAR_ENTRY(a) ((const BarEntry *)(sBarFile + 8 + 512) + (a))
#define B_INK    (BAR_MARK_BASE + 0)
#define B_NEEDLE (BAR_MARK_BASE + 1)
#define B_GOLDHI (BAR_MARK_BASE + 2)
#define B_GOLD   (BAR_MARK_BASE + 3)
#define B_GOLDDK (BAR_MARK_BASE + 4)

// (memory) ui/bars.bin is 60 KB unpacked, in one block: Oakhaven has 112 KB free but its largest hole is
// 42 KB, so every minigame there ran without its gauges. Streamed now (Asset_LzStream, as the backdrops since 12-16):
// the palette and the table stay (860 B), and each open gauge keeps its own art (1-8 KB).
#define BAR_HEAD (8 + 512 + BAR_COUNT * sizeof(BarEntry))
static void BarCopy(u8 *dst, u32 from, u32 len, const u8 *p, u32 n, u32 at)   // what of dst's range this piece holds
{
    u32 lo = at > from ? at : from, hi = at + n < from + len ? at + n : from + len;
    if (lo < hi)
        memcpy(dst + (lo - from), p + (lo - at), hi - lo);
}

static void BarHeadPiece(void *ctx, const u8 *p, u32 n, u32 at) { BarCopy(ctx, 0, BAR_HEAD, p, n, at); }

static void BarArtPiece(void *ctx, const u8 *p, u32 n, u32 at)   // every gauge still waiting for its art, in one pass
{
    (void)ctx;
    for (int s = 0; s < GAUGE_SLOTS; s++)
        if (sGauge[s].open && sGauge[s].noArt) {
            const BarEntry *e = BAR_ENTRY(sGauge[s].art);
            BarCopy(sGauge[s].px, e->off, e->w * e->h, p, n, at);
        }
}

static bool BarsLoad(void)
{
    if (sBarFile)
        return true;
    sBarFile = Asset_Alloc(BAR_HEAD);
    if (!sBarFile || !Asset_LzStream("ui/bars.bin", BarHeadPiece, sBarFile) || memcmp(sBarFile, "BAR1", 4) || *(u16 *)(sBarFile + 4) != BAR_COUNT) {
        free(sBarFile);
        sBarFile = NULL;
        return false;                               // no gauges: the games still play, just without bars
    }
    vramSetBankI(VRAM_I_LCD);
    memcpy((u16 *)VRAM_I + GAUGE_PAL * 256, sBarFile + 8, 512);
    vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
    return true;
}

void SubGfx_GaugeBox(u8 art, int *fx, int *fy, int *wx, int *wy, int *ww, int *wh)
{
    if (!BarsLoad() || art >= BAR_COUNT) {
        *fx = *fy = *wx = *wy = *ww = *wh = 0;
        return;
    }
    const BarEntry *e = BAR_ENTRY(art);
    *fx = e->fx; *fy = e->fy; *wx = e->wx; *wy = e->wy; *ww = e->ww; *wh = e->wh;
}

void SubGfx_GaugeClose(u8 slot)
{
    if (slot >= GAUGE_SLOTS || !sGauge[slot].open)
        return;
    Gauge *g = &sGauge[slot];
    for (int i = 0; i < g->pieces; i++) {
        Hide(g->oam0 + i);
        oamFreeGfx(&oamSub, g->gfx[i]);
    }
    free(g->buf);
    free(g->px);
    memset(g, 0, sizeof *g);
}

void SubGfx_GaugeCloseAll(void)
{
    for (int s = 0; s < GAUGE_SLOTS; s++)
        SubGfx_GaugeClose((u8)s);
    sGaugeOam = SOAM_GAUGE_FIRST;
}

bool SubGfx_GaugeOpen(u8 slot, u8 art, int x, int y)
{
    if (slot >= GAUGE_SLOTS || art >= BAR_COUNT || !sActive || !BarsLoad())
        return false;
    SubGfx_GaugeClose(slot);
    const BarEntry *e = BAR_ENTRY(art);
    int cols = e->w / e->pw, rows = e->h / e->ph, n = cols * rows;
    if (n > GAUGE_PIECES || sGaugeOam + n - 1 > SOAM_GAUGE_LAST)
        return false;
    Gauge *g = &sGauge[slot];
    g->buf = Asset_Alloc(e->w * e->h);              // (Asset_Alloc: the music cache makes room when it must)
    g->px = Asset_Alloc(e->w * e->h);               // (two blocks: they fit a fragmented heap more often)
    if (!g->buf || !g->px) {
        Log("no memory for gauge %d (2 x %d B), largest block %lu KB", art, e->w * e->h, (unsigned long)Log_HeapLargestKb());
        free(g->buf);
        free(g->px);
        memset(g, 0, sizeof *g);
        return false;
    }
    SpriteSize sz = SizeOf(e->pw, e->ph);
    for (int i = 0; i < n; i++)
        if (!(g->gfx[i] = oamAllocateGfx(&oamSub, sz, SpriteColorFormat_256Color))) {
            for (int k = 0; k < i; k++)
                oamFreeGfx(&oamSub, g->gfx[k]);
            free(g->buf);
            free(g->px);
            memset(g, 0, sizeof *g);
            return false;
        }
    g->open = g->noArt = true;
    g->art = art;
    g->pieces = (u8)n;
    g->oam0 = sGaugeOam;
    sGaugeOam = (u8)(sGaugeOam + n);
    g->x = (s16)x;
    g->y = (s16)y;
    g->needle = g->markLo = g->markHi = -1;
    g->dirty = true;
    for (int i = 0; i < n; i++)                     // prio 1: over the text layer and the scene
        oamSet(&oamSub, g->oam0 + i, x + (i % cols) * e->pw, y + (i / cols) * e->ph, 1, GAUGE_PAL, sz,
               SpriteColorFormat_256Color, g->gfx[i], -1, false, true, false, false, false);
    return true;
}

static void GaugeSet(GaugeSeg *s, int lo, int hi, u8 tone, bool *dirty)
{
    lo = lo < 0 ? 0 : lo > 1000 ? 1000 : lo;
    hi = hi < 0 ? 0 : hi > 1000 ? 1000 : hi;
    if (hi <= lo)
        lo = hi = 0;
    if (s->lo != lo || s->hi != hi || s->tone != tone) {
        s->lo = (s16)lo;
        s->hi = (s16)hi;
        s->tone = tone;
        *dirty = true;
    }
}

void SubGfx_GaugeSeg(u8 slot, u8 i, int lo, int hi, u8 tone)
{
    if (slot < GAUGE_SLOTS && sGauge[slot].open && i < GAUGE_SEGS)
        GaugeSet(&sGauge[slot].seg[i], lo, hi, tone, &sGauge[slot].dirty);
}

void SubGfx_GaugeSide(u8 slot, u8 i, int lo, int hi, u8 tone)
{
    if (slot < GAUGE_SLOTS && sGauge[slot].open && i < GAUGE_SIDES)
        GaugeSet(&sGauge[slot].side[i], lo, hi, tone, &sGauge[slot].dirty);
}

void SubGfx_GaugeNeedle(u8 slot, int pm)
{
    if (slot >= GAUGE_SLOTS || !sGauge[slot].open)
        return;
    Gauge *g = &sGauge[slot];
    pm = pm < 0 ? -1 : pm > 1000 ? 1000 : pm;
    if (g->needle != pm) {
        g->needle = (s16)pm;
        g->dirty = true;
    }
}

void SubGfx_GaugeMarks(u8 slot, int lo, int hi)
{
    if (slot >= GAUGE_SLOTS || !sGauge[slot].open)
        return;
    Gauge *g = &sGauge[slot];
    if (lo < 0 || hi <= lo)
        lo = hi = -1;
    if (g->markLo != lo || g->markHi != hi) {
        g->markLo = (s16)lo;
        g->markHi = (s16)hi;
        g->dirty = true;
    }
}

// Paint one segment of a 4-tone ramp into the well: lit edge, body, shaded edge (across the bar), a glint
// every 8 px along the lit edge, a bright leading edge where it stops short of the end (the meniscus).
static void PaintSeg(u8 *b, int stride, const BarEntry *e, const GaugeSeg *s)
{
    if (s->hi <= s->lo)
        return;
    u8 t = (u8)(BAR_TONE_BASE + 4 * s->tone), HI = t, LT = t + 1, BODY = t + 2, SH = t + 3;
    if (!e->orient) {
        int L = e->ww, a = e->wx + s->lo * L / 1000, z = e->wx + s->hi * L / 1000;
        for (int y = 0; y < e->wh; y++) {
            u8 c = y == 0 || (y == 1 && e->wh >= 5) ? LT : y == e->wh - 1 ? SH : BODY;
            u8 *row = b + (e->wy + y) * stride;
            for (int x = a; x < z; x++)
                row[x] = y == 0 && ((x - e->wx) & 7) >= 2 && ((x - e->wx) & 7) < 4 ? HI : c;
            if (s->lo > 0 && z > a)
                row[a] = LT;
            if (s->hi < 1000 && z > a)
                row[z - 1] = HI;
        }
    } else {
        int L = e->wh, bot = e->wy + e->wh, a = bot - s->hi * L / 1000, z = bot - s->lo * L / 1000;
        for (int y = a; y < z; y++) {
            u8 *row = b + y * stride + e->wx;
            for (int x = 0; x < e->ww; x++) {
                u8 c = x == 0 || (x == 1 && e->ww >= 5) ? LT : x == e->ww - 1 ? SH : BODY;
                row[x] = x == 0 && ((bot - y) & 7) >= 2 && ((bot - y) & 7) < 4 ? HI : c;
            }
            if (y == a && s->hi < 1000)
                memset(row, HI, e->ww);
            else if (y == z - 1 && s->lo > 0)
                memset(row, LT, e->ww);
        }
    }
}

static inline void Put(u8 *b, const BarEntry *e, int x, int y, u8 c)
{
    if ((unsigned)x < e->w && (unsigned)y < e->h)
        b[y * e->w + x] = c;
}

static void GaugeCompose(Gauge *g)
{
    const BarEntry *e = BAR_ENTRY(g->art);
    u8 *b = g->buf;
    int W = e->w;
    memcpy(b, g->px, W * e->h);
    for (int i = 0; i < GAUGE_SEGS; i++)
        PaintSeg(b, W, e, &g->seg[i]);
    if (g->needle >= 0) {                           // a white needle with an ink outline, reaching past the well
        if (!e->orient) {
            int x = e->wx + g->needle * (e->ww - 1) / 1000;
            for (int y = e->wy - 2; y <= e->wy + e->wh + 1; y++) {
                Put(b, e, x - 1, y, B_INK);
                Put(b, e, x, y, B_NEEDLE);
                Put(b, e, x + 1, y, B_INK);
            }
            Put(b, e, x, e->wy - 3, B_INK);
            Put(b, e, x, e->wy + e->wh + 2, B_INK);
        } else {
            int y = e->wy + e->wh - 1 - g->needle * (e->wh - 1) / 1000;
            for (int x = e->wx - 2; x <= e->wx + e->ww + 1; x++) {
                Put(b, e, x, y - 1, B_INK);
                Put(b, e, x, y, B_NEEDLE);
                Put(b, e, x, y + 1, B_INK);
            }
            Put(b, e, e->wx - 3, y, B_INK);
            Put(b, e, e->wx + e->ww + 2, y, B_INK);
        }
    }
    if (g->markLo >= 0 && !e->orient) {             // gold brackets over and under the target span
        int a = e->wx + g->markLo * e->ww / 1000, z = e->wx + g->markHi * e->ww / 1000;
        if (z <= a)
            z = a + 1;
        for (int k = 0; k < 2; k++) {
            int y0 = k ? e->fy + e->fh : e->fy - 4;     // 4 rows in the margin (or over the rail if there's none)
            if (y0 < 0) y0 = 0;
            if (y0 + 4 > e->h) y0 = e->h - 4;
            for (int x = a - 1; x <= z; x++) {
                bool end = x == a - 1 || x == z;
                Put(b, e, x, y0, B_INK);
                Put(b, e, x, y0 + 1, end ? B_INK : k ? B_GOLD : B_GOLDHI);
                Put(b, e, x, y0 + 2, end ? B_INK : k ? B_GOLDDK : B_GOLD);
                Put(b, e, x, y0 + 3, B_INK);
            }
            int tip = k ? y0 - 1 : y0 + 4;              // the ends point at the well
            Put(b, e, a - 1, tip, B_INK);
            Put(b, e, z, tip, B_INK);
            int c = (a + z) / 2, d = k ? -1 : 1;        // and a gold arrow in the middle, over the rail
            for (int r = 0; r < 3; r++)
                for (int x = c - 2 + r; x <= c + 2 - r; x++)
                    Put(b, e, x, tip + d * r, x == c - 2 + r || x == c + 2 - r ? B_INK : r ? B_GOLDHI : B_GOLD);
        }
    }
    if (e->orient) {                                // zone strips left of a vertical gauge
        for (int i = 0; i < GAUGE_SIDES; i++) {
            const GaugeSeg *s = &g->side[i];
            if (s->hi <= s->lo || e->fx < 4)
                continue;
            int bot = e->wy + e->wh, a = bot - s->hi * e->wh / 1000, z = bot - s->lo * e->wh / 1000;
            u8 t = (u8)(BAR_TONE_BASE + 4 * s->tone);
            for (int y = a - 1; y <= z; y++) {
                bool end = y == a - 1 || y == z;
                Put(b, e, e->fx - 4, y, B_INK);
                Put(b, e, e->fx - 3, y, end ? B_INK : t + 1);
                Put(b, e, e->fx - 2, y, end ? B_INK : t + 2);
                Put(b, e, e->fx - 1, y, B_INK);
            }
        }
    }
    // upload: each piece row-major, 8x8 tiles, two pixels per halfword write
    int cols = W / e->pw;
    for (int p = 0; p < g->pieces; p++) {
        int x0 = (p % cols) * e->pw, y0 = (p / cols) * e->ph, tw = e->pw / 8;
        u16 *dst = g->gfx[p];
        for (int ty = 0; ty < e->ph / 8; ty++)
            for (int tx = 0; tx < tw; tx++)
                for (int y = 0; y < 8; y++) {
                    const u8 *src = b + (y0 + ty * 8 + y) * W + x0 + tx * 8;
                    u16 *d = dst + ((ty * tw + tx) * 64 + y * 8) / 2;
                    for (int x = 0; x < 8; x += 2)
                        d[x / 2] = src[x] | (src[x + 1] << 8);
                }
    }
}

void SubGfx_GaugeFlush(void)
{
    bool want = false;
    for (int s = 0; s < GAUGE_SLOTS; s++)
        want |= sGauge[s].open && sGauge[s].noArt;
    if (want) {                                     // the gauges a game has just opened: their art, one read for all
        bool ok = Asset_LzStream("ui/bars.bin", BarArtPiece, NULL);
        for (int s = 0; s < GAUGE_SLOTS; s++)
            if (sGauge[s].open && sGauge[s].noArt) {
                sGauge[s].noArt = false;
                if (!ok)
                    SubGfx_GaugeClose((u8)s);
            }
    }
    for (int s = 0; s < GAUGE_SLOTS; s++) {
        Gauge *g = &sGauge[s];
        if (!g->open || !g->dirty)
            continue;
        GaugeCompose(g);
        g->dirty = false;
        for (int i = 0; i < g->pieces; i++)
            oamSetHidden(&oamSub, g->oam0 + i, false);
    }
}

// ---- Tree icons (ui_tree.c): the Skills / Talents pages show UiIcons (32x32 4bpp BG art) as 24x24
// sprites, up to 32 at once (the BG icon layer has 11 palette slots). Each slot has its own 16-colour bank in ext
// palette 11 (slots 0-15) or 13 (16-31), so a tone (dim / glow) is only a palette. OAM ids = the icon cells'.
#define TREE_PAL_A 11
#define TREE_PAL_B 13
static u16 *sTreeGfx[TREE_ICON_SLOTS];
static u32 sTreeKey[TREE_ICON_SLOTS];          // icon | tone << 16 | size << 24 shown (0xFFFFFFFF = none)

// 32 -> 24 px: each pixel averages a 4x4 grid of samples (1/3 source px apart), then takes the nearest colour of
// the icon's own 16 (so outlines stay crisp); under half covered = clear.
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void TreePixels(u16 *dst, u16 icon, u8 bank, int S)
{
    u8 *const px = WORK_PX;
    memset(px, 0, 1024);
    u8 *const src = WORK_REC;
    _Static_assert(UI_ICON_BYTES <= BIG_FILE_BYTES, "the workspace holds a UI icon");
    Asset_UiIcon(icon, src);
    const u16 *pal = Asset_UiIconPal(icon);
    if (S >= 32) {                                  // full size (the hub's cards): the pixels as they are
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++) {
                u8 by = src[((y >> 3) * 4 + (x >> 3)) * 32 + (y & 7) * 4 + ((x & 7) >> 1)];
                px[y * 32 + x] = x & 1 ? by >> 4 : by & 15;
            }
        Upload8(dst, px, 32, 32, bank);
        return;
    }
    // the sample positions, worked out once: they were two divisions a sample, 18,000 for a 24 px icon
    // (~1.6 ms of every quest tracker icon and Skills page icon)
    u8 at[4 * 32];
    for (int k = 0; k < 4 * S; k++)
        at[k] = (u8)((2 * k + 1) * 32 / (8 * S));
    for (int ty = 0; ty < S; ty++)
        for (int tx = 0; tx < S; tx++) {
            int n = 0, r = 0, g = 0, b = 0;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) {
                    int sx = at[tx * 4 + i], sy = at[ty * 4 + j];
                    u8 by = src[((sy >> 3) * 4 + (sx >> 3)) * 32 + (sy & 7) * 4 + ((sx & 7) >> 1)];
                    u8 k = sx & 1 ? by >> 4 : by & 15;
                    if (!k)
                        continue;
                    n++;
                    r += pal[k] & 31; g += (pal[k] >> 5) & 31; b += (pal[k] >> 10) & 31;
                }
            if (n < 7)
                continue;
            r = (r + n / 2) / n; g = (g + n / 2) / n; b = (b + n / 2) / n;
            int best = 1, bd = 1 << 30;
            for (int k = 1; k < 16; k++) {
                int dr = (pal[k] & 31) - r, dg = ((pal[k] >> 5) & 31) - g, db = ((pal[k] >> 10) & 31) - b;
                int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
                if (d < bd) { bd = d; best = k; }
            }
            px[ty * 32 + tx] = (u8)best;
        }
    Upload8(dst, px, 32, 32, bank);
}

static void TreePal(u8 slot, u16 icon, u8 tone)
{
    u16 c16[16];
    const u16 *src = Asset_UiIconPal(icon);
    for (int i = 0; i < 16; i++) {
        u16 c = src[i];
        int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
        if (tone == TREE_TONE_DIM) {            // greyed out and darker, like WoW's unlearned talents
            int l = (r * 3 + g * 6 + b) / 10;
            r = l * 11 / 20 + 1; g = l * 11 / 20 + 1; b = l * 11 / 20 + 3;
        } else if (tone == TREE_TONE_GLOW) {
            r += (31 - r) / 4; g += (31 - g) / 4; b += (31 - b) / 6;
        } else if (tone == TREE_TONE_DARK) {    // only the faintest shape shows
            int l = (r * 3 + g * 6 + b) / 10;
            r = 1 + l / 10; g = 1 + l / 14; b = 2 + l / 8;
        } else if (tone == TREE_TONE_SIL) {     // the shape in one deep navy (was warm brown)
            r = 2; g = 3; b = 6;
        } else if (tone == TREE_TONE_PALE) {
            r = 9; g = 11; b = 17;
        } else if (tone == TREE_TONE_LOCK) {    // yours, not open yet: readable, in the night's blue
            int l = (r * 3 + g * 6 + b) / 10;
            r = l * 2 / 5 + 1; g = l * 9 / 20 + 1; b = l * 3 / 5 + 3;
        }
        c16[i] = RGB15(r, g, b);
    }
    ExtPal(slot < 16 ? TREE_PAL_A : TREE_PAL_B, slot & 15, c16);
}

void SubGfx_TreeIcon(u8 slot, u16 icon, int x, int y, u8 tone, u8 prio, bool show)
{
    SubGfx_TreeIconPx(slot, icon, x, y, tone, prio, TREE_ICON_PX, show);
}

static bool sTreeFlip;
void SubGfx_TreeIconFlip(bool on) { sTreeFlip = on; }

void SubGfx_TreeIconPx(u8 slot, u16 icon, int x, int y, u8 tone, u8 prio, u8 px, bool show)
{
    if (slot >= TREE_ICON_SLOTS)
        return;
    int oam = SOAM_CELL_FIRST + slot;
    if (!show || icon >= UI_ICON_COUNT) {
        Hide(oam);
        return;
    }
    if (!sTreeGfx[slot]) {
        sTreeGfx[slot] = oamAllocateGfx(&oamSub, SpriteSize_32x32, SpriteColorFormat_256Color);
        sTreeKey[slot] = 0xFFFFFFFF;
        if (!sTreeGfx[slot])
            return;                             // out of sprite VRAM: the icon just doesn't show
    }
    u32 key = icon | (u32)tone << 16 | (px == 16 ? 0x4000000u : px == 32 ? 0x2000000u : px == 8 ? 0x1000000u : 0);
    if (sTreeKey[slot] != key) {
        if (sTreeKey[slot] == 0xFFFFFFFF || (sTreeKey[slot] & 0x700FFFF) != (key & 0x700FFFF))
            TreePixels(sTreeGfx[slot], icon, slot & 15, px == 16 || px == 32 || px == 8 ? px : TREE_ICON_PX);
        TreePal(slot, icon, tone);
        sTreeKey[slot] = key;
    }
    oamSet(&oamSub, oam, x, y, prio, slot < 16 ? TREE_PAL_A : TREE_PAL_B, SpriteSize_32x32, SpriteColorFormat_256Color,
           sTreeGfx[slot], -1, false, false, sTreeFlip, false, false);
}

void SubGfx_TreeIconsFree(void)
{
    for (int s = 0; s < TREE_ICON_SLOTS; s++) {
        Hide(SOAM_CELL_FIRST + s);
        if (sTreeGfx[s])
            oamFreeGfx(&oamSub, sTreeGfx[s]);
        sTreeGfx[s] = NULL;
        sTreeKey[s] = 0xFFFFFFFF;
    }
}


// ------------------------------------------------------------------ the glove cursor
// MapleStory's white glove on the touch screen:
// the pressed glove where the stylus touches,
// the open glove a moment after it lifts, then nothing. ui/cursor.bin (tools/cursor_art.py): "CUR1", u16 frames,
// u16 pal[16], then 16x16 256-colour frames (open, pressed) in tile order. To remove it: CURSOR_GLOVE 0.
#define CURSOR_GLOVE 1
#define CURSOR_PAL 15                   // sub sprite ext palette 15 (its first 16 colours)
#define CURSOR_LINGER 18                // frames the open glove stays after the stylus lifts
#define CURSOR_FRAME_BYTES (16 * 16)

void SubGfx_TapCursor(u16 held)
{
#if CURSOR_GLOVE
    static u8 *file;
    static u16 *gfx;
    static bool off;
    static int x, y, linger;
    static s8 shown = -1;
    if (off)
        return;
    if (!file) {
        u32 n = 0;
        file = Asset_Load("ui/cursor.bin", &n);
        if (!file || n < 6 + 32 + 2 * CURSOR_FRAME_BYTES || memcmp(file, "CUR1", 4)) {
            free(file);
            file = NULL;
            off = true;                         // no art packed: no cursor
            return;
        }
        gfx = oamAllocateGfx(&oamSub, SpriteSize_16x16, SpriteColorFormat_256Color);
        ExtPal(CURSOR_PAL, 0, (const u16 *)(file + 6));
    }
    s8 want;
    if (held & KEY_TOUCH) {
        touchPosition t;
        touchRead(&t);
        x = t.px;
        y = t.py;
        linger = CURSOR_LINGER;
        want = 1;                               // pressed
    } else if (linger > 0) {
        linger--;
        want = 0;                               // open, just lifted
    } else {
        want = -1;
    }
    if (want >= 0 && want != shown) {
        DC_FlushRange(file + 6 + 32 + want * CURSOR_FRAME_BYTES, CURSOR_FRAME_BYTES);
        dmaCopy(file + 6 + 32 + want * CURSOR_FRAME_BYTES, gfx, CURSOR_FRAME_BYTES);
    }
    shown = want;
    oamSet(&oamSub, SOAM_CURSOR, x - 1, y - 1, 0, CURSOR_PAL, SpriteSize_16x16, SpriteColorFormat_256Color, gfx, -1,
           false, want < 0, false, false, false);
#else
    (void)held;
#endif
}

// ------------------------------------------------------------------ the pet care scene (ui_petcare.c)
// The pet that's out, drawn big: each frame of its stand / move / hit / jump / die anims gets its own 64x64 sprite,
// uploaded once on open, so a frame change (an expression) only repoints the OAM entry (no 4 ms re-upload).
// SOAM_SPECIMEN, affine matrix PET_MX (double size: up to 2x). Emotes (hearts, notes, Zzz, sweat, anger, sparkles,
// a ?) are 16x16 shaded sprites (pet_emotes.h), each slot with its own affine matrix; ext palette 4, bank 2 (the
// pet: bank 0).

#define PET_PAL16 4                 // the sub screen's plain (16-colour) OBJ palette bank for them
#define PET_SLOTS 24                // 64x64 frames in sprite VRAM (4 KB each): 9 of its body, the rest expressions
#define PET_MX 4
static u16 *sPetGfx[PET_SLOTS];
static u8 sPetN, sPetFirst[PET_ANIMS], sPetCount[PET_ANIMS];
static u8 sPetTop = 64, sPetLeft = 64, sPetRight;
static u16 *sEmoGfx[EMO_COUNT];

// drawn at 16x16 with a shade, a highlight and a plum outline: tools/pet_emotes_2026_12_11.py
#include "pet_emotes.h"
#define EMO_MX_FIRST 8                  // affine matrices 8..23, one an emote slot (games use 2..31; none open here)

static void EmoUpload(void)
{
    ExtPal(4, 2, kEmoPal);
    for (int e = 0; e < EMO_COUNT; e++) {
        if (!sEmoGfx[e])
            sEmoGfx[e] = oamAllocateGfx(&oamSub, SpriteSize_16x16, SpriteColorFormat_256Color);
        if (sEmoGfx[e])
            Upload8(sEmoGfx[e], kEmoPx[e], 16, 16, 2);
    }
}

// one frame of a mob file (MOB1 / MOB2) into a 64x64 box of 4-bit values, bottom-centred (small mobs at 2x)
static bool PetFramePx(const u8 *buf, u8 frame, u8 *out)
{
    const MobFileHeader *h = (const MobFileHeader *)buf;
    const u8 *seq = buf + sizeof(MobFileHeader);
    const u8 *body = buf + ((sizeof(MobFileHeader) + 2 * h->seqLen + 3) & ~3u);
    (void)seq;
    if (h->w > 64 || h->h > 64)
        return false;
    u32 *dense = malloc(h->frameBytes);
    if (!dense)
        return false;
    if (buf[3] == '2') {
        static const u32 kClear[2] = { 0, 0 };
        u32 chunks = h->frameBytes > 2048 ? h->frameBytes / 2048u : 1u, cb = h->frameBytes / chunks;
        const u16 *chunkOff = (const u16 *)body;
        for (u32 c = 0; c < chunks; c++) {
            u16 o = chunkOff[frame * chunks + c];
            Gfx_Unsparse(o ? buf + (u32)o * 4 : (const u8 *)kClear, dense + c * cb / 4, cb / 32);
        }
    } else
        memcpy(dense, body + frame * h->frameBytes, h->frameBytes);
    const u8 *src = (const u8 *)dense;
    memset(out, 0, 64 * 64);
    int z = (h->w <= 32 && h->h <= 32) ? 2 : 1;
    int ox = (64 - h->w * z) / 2, oy = 64 - h->h * z, tw = h->w / 8;
    for (int py = 0; py < h->h; py++)
        for (int px = 0; px < h->w; px++) {
            u8 b = src[((py / 8) * tw + px / 8) * 32 + (py % 8) * 4 + (px % 8) / 2];
            u8 v = (px & 1) ? b >> 4 : b & 15;
            if (!v)
                continue;
            for (int dy = 0; dy < z; dy++)
                for (int dx = 0; dx < z; dx++)
                    out[(oy + py * z + dy) * 64 + ox + px * z + dx] = v;
            int x0 = ox + px * z, y0 = oy + py * z;
            if (y0 < sPetTop) sPetTop = (u8)y0;
            if (x0 < sPetLeft) sPetLeft = (u8)x0;
            if (x0 + z > sPetRight) sPetRight = (u8)(x0 + z);
        }
    free(dense);
    return true;
}

int SubGfx_PetOpen(MobId species, int companion)
{
    SubGfx_PetClose();
    if (!sActive)
        return 0;
    sPetTop = 64; sPetLeft = 64; sPetRight = 0;
    u8 *own = NULL;
    u32 size = 0;
    if (companion >= 0) {                               // its own care art, with its expressions
        char path[24];
        snprintf(path, sizeof path, "pets/c%02d.bin", companion);
        own = Asset_Load(path, &size);
    }
    const MobGfx *mg = own ? NULL : Gfx_Mob(species);
    if (!own && !(mg && mg->buf))
        own = Asset_Load(gMobFiles[species], NULL), size = 0;
    const u8 *buf = own ? own : mg ? mg->buf : NULL;
    u8 *px = malloc(64 * 64);
    if (!buf || !px || (memcmp(buf, "MOB2", 4) && memcmp(buf, "MOB1", 4))) {
        free(own);
        free(px);
        return 0;
    }
    const MobFileHeader *h = (const MobFileHeader *)buf;
    const u8 *seq = buf + sizeof(MobFileHeader);
    static const u8 kWant[PET_ANIMS] = { 3, 3, 1, 1, 1, 0,                         // stand, move, hit, die (its
                                         2, 1, 1, 1, 2, 1, 1, 2, 2, 1, 2 };        // last), jump; expressions
    _Static_assert(PET_ANIMS == 17, "kWant: one per anim and expression");
    AnimRange rng[PET_ANIMS];
    for (int a = 0; a < MOB_ANIM_COUNT; a++)
        rng[a] = h->anims[a];
    memset(rng + MOB_ANIM_COUNT, 0, sizeof(AnimRange) * PEXP_COUNT);
    if (size > 9 && !memcmp(buf + size - 4, "PEX1", 4)) {           // the expressions' trailer
        int n = buf[size - 5];
        const u8 *t = buf + size - 5 - 2 * n;
        for (int e = 0; e < n && e < PEXP_COUNT; e++)
            if (t[2 * e + 1] && t[2 * e] + t[2 * e + 1] <= h->seqLen)
                rng[MOB_ANIM_COUNT + e] = (AnimRange){ t[2 * e], t[2 * e + 1] };
    }
    for (int a = 0; a < PET_ANIMS; a++) {
        sPetFirst[a] = sPetN;
        sPetCount[a] = 0;
        int n = rng[a].count < kWant[a] ? rng[a].count : kWant[a];
        for (int k = 0; k < n && sPetN < PET_SLOTS; k++) {
            int at = a == ANIM_DIE ? rng[a].count - 1 : k;
            u8 frame = seq[rng[a].first + at];
            u16 *g = oamAllocateGfx(&oamSub, SpriteSize_64x64, SpriteColorFormat_16Color);   // (2 KB a frame)
            if (!g)
                break;
            if (!PetFramePx(buf, frame, px)) {
                oamFreeGfx(&oamSub, g);
                break;
            }
            Upload4(g, px, 64, 64);
            sPetGfx[sPetN++] = g;
            sPetCount[a]++;
        }
    }
    ExtPal(4, 0, h->pal);                               // (the specimen view's 256-colour frames)
    dmaCopy(h->pal, &SPRITE_PALETTE_SUB[PET_PAL16 * 16], 32);   // the care frames: 16 colours, sub OBJ bank PET_PAL16
    Log("petcare: %d pet frames in VRAM", sPetN);
    free(px);
    free(own);
    sSpecimenKey = 0xFFFF;                              // (the bank's colours are the pet's now)
    EmoUpload();
    return sPetN;
}

void SubGfx_PetClose(void)
{
    for (int i = 0; i < sPetN; i++)
        oamFreeGfx(&oamSub, sPetGfx[i]);
    sPetN = 0;
    memset(sPetCount, 0, sizeof sPetCount);
    for (int e = 0; e < EMO_COUNT; e++) {
        if (sEmoGfx[e])
            oamFreeGfx(&oamSub, sEmoGfx[e]);
        sEmoGfx[e] = NULL;
    }
    for (int i = 0; i < EMO_SLOTS; i++)
        Hide(SOAM_EMO_FIRST + i);
    Hide(SOAM_SPECIMEN);
}

int SubGfx_PetFrames(u8 anim) { return anim < PET_ANIMS ? sPetCount[anim] : 0; }

void SubGfx_PetArt(int *top, int *left, int *right)
{
    *top = sPetTop < 64 ? sPetTop : 32;
    *left = sPetLeft < 64 ? sPetLeft : 16;
    *right = sPetRight > *left ? sPetRight : 48;
}

void SubGfx_Pet(u8 anim, int frame, int cx, int footY, int sx256, int sy256, int deg, bool flip, bool show)
{
    if (!show || !sActive || !sPetN) {
        Hide(SOAM_SPECIMEN);
        return;
    }
    if (anim >= PET_ANIMS || !sPetCount[anim])
        anim = ANIM_STAND;
    if (!sPetCount[anim]) {
        Hide(SOAM_SPECIMEN);
        return;
    }
    u16 *g = sPetGfx[sPetFirst[anim] + (frame % sPetCount[anim])];
    if (sx256 < 24) sx256 = 24;
    if (sy256 < 24) sy256 = 24;
    if (sx256 > 512) sx256 = 512;
    if (sy256 > 512) sy256 = 512;
    int ix = (1 << 16) / sx256, iy = (1 << 16) / sy256;
    oamRotateScale(&oamSub, PET_MX, degreesToAngle(deg), flip ? -ix : ix, iy);
    int cy = footY - 32 * sy256 / 256;                  // the box's middle: its bottom row on footY
    oamSet(&oamSub, SOAM_SPECIMEN, cx - 64, cy - 64, 1, PET_PAL16, SpriteSize_64x64, SpriteColorFormat_16Color,
           g, PET_MX, true, false, false, false, false);
}

// ------------------------------------------------------------------ the pet battle's fighters
// ui_petbattle.c: two pets at once (side 0 yours, 1 the foe's), each from its care art (pets/c<NN>.bin), a few frames
// of its stand / move / hit / die anims uploaded once per pet (16 colours, 2 KB a frame), its own OBJ palette bank and
// affine matrix. OAM ids DUEL_OAM + side (the minigames' extra prop ids: free on this page).
#define DUEL_FRAMES 7
#define DUEL_OAM 88
static u16 *sDuelGfx[2][DUEL_FRAMES];
static u8 sDuelN[2], sDuelFirst[2][MOB_ANIM_COUNT], sDuelCount[2][MOB_ANIM_COUNT];
static const u8 kDuelPal[2] = { PET_PAL16, PET_PAL16 + 1 };
static const u8 kDuelMx[2] = { PET_MX + 1, PET_MX + 2 };

static void DuelFree(int side)
{
    for (int i = 0; i < sDuelN[side]; i++)
        oamFreeGfx(&oamSub, sDuelGfx[side][i]);
    sDuelN[side] = 0;
    memset(sDuelCount[side], 0, sizeof sDuelCount[side]);
    Hide(DUEL_OAM + side);
}

// the world's
// damage digits (gDmgFontTiles, dmgnum.c) on the sub screen: one 64x32 16-colour canvas a side, OAM DMG_OAM + k,
// the font's palette in sub bank DMG_PAL16. Styles 0..4 are the font's (DMG_NORMAL, CRIT, TAKEN, MISS, HEAL).
#define DMG_OAM   90
#define DMG_PAL16 6
static u16 *sDmgGfx[2];
static void DmgFree(void)
{
    for (int k = 0; k < 2; k++) {
        if (sDmgGfx[k])
            oamFreeGfx(&oamSub, sDmgGfx[k]);
        sDmgGfx[k] = NULL;
        Hide(DMG_OAM + k);
    }
}

void SubGfx_DmgNum(u8 k, int cx, int y, s32 value, u8 style, bool show)
{
    if (k > 1)
        return;
    if (!show || !sActive) {
        Hide(DMG_OAM + k);
        return;
    }
    if (!sDmgGfx[k]) {
        sDmgGfx[k] = oamAllocateGfx(&oamSub, SpriteSize_64x32, SpriteColorFormat_16Color);
        if (!sDmgGfx[k])
            return;
        dmaCopy(gDmgFontPal, &SPRITE_PALETTE_SUB[DMG_PAL16 * 16], sizeof gDmgFontPal);
    }
    u8 chars[8];
    int len = 0;
    if (style == 3)                                     // DMG_MISS: "MISS"
        len = 0;
    char d[12];
    int n = snprintf(d, sizeof d, "%ld", (long)(value < 0 ? -value : value));
    for (int i = 0; i < n && len < 8; i++)
        chars[len++] = (u8)(d[i] - '0');
    static u8 canvas[64 * 32 / 2] ALIGN(4);
    memset(canvas, 0, sizeof canvas);
    u8 font = style > 4 ? 0 : style;
    for (int c = 0; c < len; c++) {
        const u8 *g = (const u8 *)gDmgFontTiles + (font * DMG_FONT_CHARS + chars[c]) * 32;
        int x0 = c * 6;
        for (int yy = 0; yy < 8; yy++)
            for (int xx = 0; xx < 8; xx++) {
                u8 v = (g[yy * 4 + (xx >> 1)] >> ((xx & 1) * 4)) & 15;
                int px = x0 + xx;
                if (!v || px >= 64)
                    continue;
                u8 *b = &canvas[(px >> 3) * 32 + yy * 4 + ((px & 7) >> 1)];
                *b = (px & 1) ? (u8)((*b & 0x0F) | (v << 4)) : (u8)((*b & 0xF0) | v);
            }
    }
    DC_FlushRange(canvas, sizeof canvas);
    dmaCopy(canvas, sDmgGfx[k], sizeof canvas);
    int w = len * 6 + 1;
    oamSet(&oamSub, DMG_OAM + k, cx - w / 2, y, 0, DMG_PAL16, SpriteSize_64x32, SpriteColorFormat_16Color,
           sDmgGfx[k], -1, false, false, false, false, false);
}

void SubGfx_DmgNumMove(u8 k, int cx, int y, int len)
{
    if (k > 1 || !sDmgGfx[k])
        return;
    int w = len * 6 + 1;
    oamSetXY(&oamSub, DMG_OAM + k, cx - w / 2, y);
}

// a pet's HP as a row of slanted red pips in a black frame: four 32x16 16-colour sprites a side (OAM
// SEG_OAM + 4 * side; the DS has no 64x16), sub bank SEG_PAL16. Lit pips red with a bright top edge and a dark bottom one; lost HP leaves
// dark sockets. SEGBAR_W x SEGBAR_H (gen/segbar.h, tools/segbar_art_2026_12_17.py).
#define SEG_OAM   92
#define SEG_PAL16 7
#define SEG_PARTS ((SEGBAR_W + 31) / 32)      // 32x16 sprites across the bar
int SubGfx_SegBarW(void) { return SEGBAR_W; }
static u16 *sSegGfx[2][SEG_PARTS];
static void SegFree(void)
{
    for (int k = 0; k < 2; k++)
        for (int h = 0; h < SEG_PARTS; h++) {
            if (sSegGfx[k][h])
                oamFreeGfx(&oamSub, sSegGfx[k][h]);
            sSegGfx[k][h] = NULL;
            Hide(SEG_OAM + SEG_PARTS * k + h);
        }
}

void SubGfx_SegBar(u8 side, int x, int y, int hp, int max, bool show)
{
    if (side > 1)
        return;
    if (!show || !sActive) {
        for (int h = 0; h < SEG_PARTS; h++)
            Hide(SEG_OAM + SEG_PARTS * side + h);
        return;
    }
    for (int h = 0; h < SEG_PARTS; h++)
        if (!sSegGfx[side][h]) {
            sSegGfx[side][h] = oamAllocateGfx(&oamSub, SpriteSize_32x16, SpriteColorFormat_16Color);
            if (!sSegGfx[side][h])
                return;
            dmaCopy(kSegbarPal, &SPRITE_PALETTE_SUB[SEG_PAL16 * 16], sizeof kSegbarPal);
        }
    static u8 buf[SEG_PARTS][32 * 16 / 2] ALIGN(4);
    memset(buf, 0, sizeof buf);
#define SEGPX(px, py, v) do { int h_ = (px) >> 5, lx_ = (px) & 31; u8 *b_ = &buf[h_][((py) >> 3) * 4 * 32 + (lx_ >> 3) * 32 + ((py) & 7) * 4 + ((lx_ & 7) >> 1)]; \
        *b_ = (lx_ & 1) ? (u8)((*b_ & 0x0F) | ((v) << 4)) : (u8)((*b_ & 0xF0) | (v)); } while (0)
    // the art is drawn in tools/segbar_art_2026_12_17.py
    // (gen/segbar.h): the gold-rimmed frame, then SEGBAR_PIPS pips, lit for the HP left, spent sockets after
    for (int py = 0; py < SEGBAR_H; py++)
        for (int px = 0; px < SEGBAR_W; px++)
            if (kSegbarFrame[py][px])
                SEGPX(px, py, kSegbarFrame[py][px]);
    int lit = max > 0 ? (hp * SEGBAR_PIPS + max - 1) / max : 0;
    if (hp > 0 && lit < 1)
        lit = 1;
    for (int k = 0; k < SEGBAR_PIPS; k++)
        for (int py = 0; py < SEGBAR_PIP_H; py++)
            for (int px = 0; px < SEGBAR_PIP_W; px++) {
                u8 v = k < lit ? kSegbarLit[py][px] : kSegbarSpent[py][px];
                int X = SEGBAR_PIP_X0 + k * SEGBAR_PITCH + px;
                if (v && X < SEGBAR_W - 3)
                    SEGPX(X, SEGBAR_PIP_Y0 + py, v);
            }
#undef SEGPX
    for (int h = 0; h < SEG_PARTS; h++) {
        DC_FlushRange(buf[h], sizeof buf[h]);
        dmaCopy(buf[h], sSegGfx[side][h], sizeof buf[h]);
        oamSet(&oamSub, SEG_OAM + SEG_PARTS * side + h, x + h * 32, y, 1, SEG_PAL16, SpriteSize_32x16, SpriteColorFormat_16Color,
               sSegGfx[side][h], -1, false, false, false, false, false);
    }
}

void SubGfx_DuelClose(void)
{
    DuelFree(0);
    DuelFree(1);
    DmgFree();
    SegFree();
}

static u8 sDuelTop[2];

// buf: a mob file (freed here), kWant frames of each anim
static int DuelLoad(int side, u8 *buf, const u8 *kWant)
{
    u8 *px = malloc(64 * 64);
    if (!buf || !px || (memcmp(buf, "MOB2", 4) && memcmp(buf, "MOB1", 4))) {
        free(buf);
        free(px);
        return 0;
    }
    const MobFileHeader *h = (const MobFileHeader *)buf;
    const u8 *seq = buf + sizeof(MobFileHeader);
    u8 top = sPetTop, left = sPetLeft, right = sPetRight;          // (PetFramePx keeps the care scene's art box)
    sPetTop = 64;
    for (int a = 0; a < MOB_ANIM_COUNT; a++) {
        sDuelFirst[side][a] = sDuelN[side];
        int n = h->anims[a].count < kWant[a] ? h->anims[a].count : kWant[a];
        for (int k = 0; k < n && sDuelN[side] < DUEL_FRAMES; k++) {
            int at = a == ANIM_DIE ? h->anims[a].count - 1 : k;
            u16 *g = oamAllocateGfx(&oamSub, SpriteSize_64x64, SpriteColorFormat_16Color);
            if (!g)
                break;
            if (!PetFramePx(buf, seq[h->anims[a].first + at], px)) {
                oamFreeGfx(&oamSub, g);
                break;
            }
            Upload4(g, px, 64, 64);
            sDuelGfx[side][sDuelN[side]++] = g;
            sDuelCount[side][a]++;
        }
    }
    sDuelTop[side] = sPetTop < 64 ? sPetTop : 0;
    sPetTop = top; sPetLeft = left; sPetRight = right;
    dmaCopy(h->pal, &SPRITE_PALETTE_SUB[kDuelPal[side] * 16], 32);
    free(px);
    free(buf);
    return sDuelN[side];
}

int SubGfx_DuelOpen(int side, int companion)
{
    if (side < 0 || side > 1)
        return 0;
    DuelFree(side);
    if (!sActive || companion < 0)
        return 0;
    char path[24];
    snprintf(path, sizeof path, "pets/c%02d.bin", companion);
    static const u8 kWant[MOB_ANIM_COUNT] = { 2, 2, 1, 1, 1, 0 };     // stand, move, hit, die (its last), jump
    return DuelLoad(side, Asset_Load(path, NULL), kWant);
}

int SubGfx_DuelOpenMob(int side, MobId species)
{
    if (side < 0 || side > 1)
        return 0;
    DuelFree(side);
    if (!sActive || species >= MOB_SPECIES_COUNT)
        return 0;
    static const u8 kStand[MOB_ANIM_COUNT] = { 4 }, kMove[MOB_ANIM_COUNT] = { 0, 4 };
    int n = DuelLoad(side, Asset_Load(gMobFiles[species], NULL), kStand);
    if (!n && (n = DuelLoad(side, Asset_Load(gMobFiles[species], NULL), kMove)) > 0) {   // (one that never stands still)
        sDuelFirst[side][ANIM_STAND] = sDuelFirst[side][ANIM_MOVE];
        sDuelCount[side][ANIM_STAND] = sDuelCount[side][ANIM_MOVE];
    }
    return n;
}

void SubGfx_DuelShade(int side, u16 color)
{
    for (int i = 1; i < 16 && (side == 0 || side == 1); i++)
        SPRITE_PALETTE_SUB[kDuelPal[side] * 16 + i] = color;
}

int SubGfx_DuelTop(int side) { return side == 0 || side == 1 ? sDuelTop[side] : 0; }

// (r, g, b 0..31 added to every colour, 0 = the art's own): a hit's white flash, a faint's grey
void SubGfx_DuelTint(int side, int companion, int add)
{
    (void)companion;
    static u16 sKeep[2][16];
    static bool sKept[2];
    if (side < 0 || side > 1)
        return;
    u16 *pal = &SPRITE_PALETTE_SUB[kDuelPal[side] * 16];
    if (!sKept[side] || add == 0) {
        if (sKept[side]) {
            memcpy(pal, sKeep[side], 32);
            sKept[side] = false;
        }
        if (!add)
            return;
    }
    if (!sKept[side]) {
        memcpy(sKeep[side], pal, 32);
        sKept[side] = true;
    }
    for (int i = 1; i < 16; i++) {
        u16 c = sKeep[side][i];
        int r = (c & 31) + add, g = ((c >> 5) & 31) + add, b = ((c >> 10) & 31) + add;
        r = r < 0 ? 0 : r > 31 ? 31 : r;
        g = g < 0 ? 0 : g > 31 ? 31 : g;
        b = b < 0 ? 0 : b > 31 ? 31 : b;
        pal[i] = RGB15(r, g, b);
    }
}

void SubGfx_Duel(int side, u8 anim, int frame, int cx, int footY, int scale256, bool flip, bool show)
{
    if (side < 0 || side > 1)
        return;
    if (!show || !sActive || !sDuelN[side]) {
        Hide(DUEL_OAM + side);
        return;
    }
    if (anim >= MOB_ANIM_COUNT || !sDuelCount[side][anim])
        anim = ANIM_STAND;
    if (!sDuelCount[side][anim]) {
        Hide(DUEL_OAM + side);
        return;
    }
    u16 *g = sDuelGfx[side][sDuelFirst[side][anim] + (frame % sDuelCount[side][anim])];
    if (scale256 < 64) scale256 = 64;
    if (scale256 > 512) scale256 = 512;
    int inv = (1 << 16) / scale256;
    oamRotateScale(&oamSub, kDuelMx[side], 0, flip ? -inv : inv, inv);
    int cy = footY - 32 * scale256 / 256;
    oamSet(&oamSub, DUEL_OAM + side, cx - 64, cy - 64, 1, kDuelPal[side], SpriteSize_64x64,
           SpriteColorFormat_16Color, g, kDuelMx[side], true, false, false, false, false);
}

void SubGfx_Emote(u8 slot, u8 kind, int cx, int cy, bool show)
{
    SubGfx_EmoteFx(slot, kind, cx, cy, 256, 0, show);
}

// scaled (pop in, pop out, throb) and tilted about its centre: double-size box, so up to 2x
void SubGfx_EmoteFx(u8 slot, u8 kind, int cx, int cy, int scale256, int deg, bool show)
{
    if (slot >= EMO_SLOTS)
        return;
    if (!show || scale256 <= 0 || kind >= EMO_COUNT || !sEmoGfx[kind] || cx < -16 || cx > 272 || cy < -16 ||
        cy > 208) {
        Hide(SOAM_EMO_FIRST + slot);
        return;
    }
    if (scale256 > 512)
        scale256 = 512;
    int inv = (1 << 16) / scale256;
    oamRotateScale(&oamSub, EMO_MX_FIRST + slot, degreesToAngle(deg), inv, inv);
    oamSet(&oamSub, SOAM_EMO_FIRST + slot, cx - 16, cy - 16, 0, 4, SpriteSize_16x16, SpriteColorFormat_256Color,
           sEmoGfx[kind], EMO_MX_FIRST + slot, true, false, false, false, false);
}

// (the scroll page) an item at twice its big icon's size, smoothed (Scale2x: the same colours, no coarse
// steps), centred on cx, cy, with a shadow where it lies: four 32x32 cells, cell0 .. cell0 + 3 (not used otherwise on that
// page), in two palette banks. light -100 .. 100: its colours go dark / toward gold, and its outline glows.
// The same for an effect's picture (up to 32x32: the Workshop's turret), standing on cy + 32.
#define PIECE_TAG 0xFFFE
#define PIECE_CST 0xC000                               // sPieceItem: | the construct (construct.h)
#define PIECE_FX  0x8000                               // sPieceItem: | the effect
static u16 sPieceItem = ITEM_NONE;

static bool PieceRead(u16 item, u8 *a, u16 *col)       // -> one byte a pixel, 34 x 34 with a clear edge
{
    if ((item & 0xFF00) == PIECE_CST) {
        u8 *p = malloc(32 * 32);
        bool ok = p && Construct_Picture(item & 0xFF, p, col);
        for (int i = 0; ok && i < 32 * 32; i++)
            a[(i / 32 + 1) * 34 + i % 32 + 1] = p[i];
        free(p);
        return ok;
    }
    if (item & PIECE_FX) {
        const FxInfo *f = &gFxInfo[item & 0xFF];
        const u16 *g = Fx_Frame(item & 0xFF, 0);       // (the game's own picture, where the top screen has it)
        if (!g || f->w > 32 || f->h > 32)
            return false;
        for (int i = 0; i < 16; i++)
            col[i] = SPRITE_PALETTE[16 * SPRITE_PAL_FX + i];
        for (int y = 0; y < f->h; y++)
            for (int x = 0; x < f->w; x++) {
                int t = (y / 8 * (f->w / 8) + x / 8) * 32 + (y % 8) * 4 + x % 8 / 2;
                a[(y + 1 + (32 - f->h)) * 34 + x + 1 + (32 - f->w) / 2] = g[t / 2] >> ((t & 1) * 8 + (x & 1) * 4) & 15;
            }
        return true;
    }
    u8 *m = malloc(BIG_FILE_BYTES);
    bool ok = m && Asset_ReadAt(BIG_PATH, 8 + (u32)gItems[item].icon * BIG_FILE_BYTES, m, BIG_FILE_BYTES);
    if (ok) {
        memcpy(col, m, 32);
        for (int i = 0; i < 32 * 32; i++)
            a[(i / 32 + 1) * 34 + i % 32 + 1] = m[32 + i / 2] >> (i & 1 ? 4 : 0) & 15;
    }
    free(m);
    return ok;
}

void SubGfx_Piece2x(u8 cell0, u16 item, int cx, int cy, int light, bool show)
{
    static u16 col[16];
    if (!show || (item >= ITEM_COUNT && (!(item & PIECE_FX) || ((item & 0xFF00) != PIECE_CST && (item & 0x7FFF) >= FX_COUNT))) || !sBig || cell0 + 3 >= BIG_CELLS || !sBigGfx[cell0 + 3]) {
        for (int c = 0; c < 4; c++)
            SubGfx_HideCell((u8)(cell0 + c));
        return;
    }
    u8 pal = 1 + cell0 / 16, bank = cell0 % 16;
    bool have = sPieceItem == item;
    for (int c = 0; c < 4; c++)
        have &= sBigItem[cell0 + c] == PIECE_TAG;
    if (!have) {
        u8 *a = calloc(1, 34 * 34 + 64 * 64 + 32 * 32);
        if (!a)
            return;
        u8 *big = a + 34 * 34, *q = big + 64 * 64;
        if (!PieceRead(item, a, col)) {
            free(a);
            return;
        }
        int x0 = 32, x1 = -1, y0 = 32, y1 = -1;
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++)
                if (a[(y + 1) * 34 + x + 1]) {
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
        int ox = 31 - (x0 + x1), oy = item & PIECE_FX ? 61 - 2 * y1 : 31 - (y0 + y1);   // its drawing in the middle
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++) {
                const u8 *e = &a[(y + 1) * 34 + x + 1];
                u8 up = e[-34], rt = e[1], lf = e[-1], dn = e[34], v = *e;
                u8 o[4] = { lf == up && lf != dn && up != rt ? up : v, up == rt && up != lf && rt != dn ? rt : v,
                            dn == lf && dn != rt && lf != up ? lf : v, rt == dn && rt != up && dn != lf ? dn : v };
                for (int k = 0; k < 4; k++) {
                    int X = x * 2 + (k & 1) + ox, Y = y * 2 + (k >> 1) + oy;
                    if (o[k] && X >= 0 && X < 64 && Y >= 0 && Y < 64)
                        big[Y * 64 + X] = o[k];
                }
            }
        for (int y = 0; y < 64; y++)                                    // 17 = the outline, 18 = the shadow (the next bank)
            for (int x = 0; x < 64; x++) {
                u8 *b = &big[y * 64 + x];
                if (*b)
                    continue;
                #define SOLID(X, Y) ((X) >= 0 && (X) < 64 && (Y) >= 0 && (Y) < 64 && big[(Y) * 64 + (X)] - 1u < 15)
                if (SOLID(x - 1, y) || SOLID(x + 1, y) || SOLID(x, y - 1) || SOLID(x, y + 1))
                    *b = 17;
                else if (((x + y) & 1) && (SOLID(x - 3, y - 3) || SOLID(x - 2, y - 2) || SOLID(x - 4, y - 4)))
                    *b = 18;
            }
        for (int c = 0; c < 4; c++) {
            for (int y = 0; y < 32; y++)
                memcpy(q + y * 32, big + ((c >> 1) * 32 + y) * 64 + (c & 1) * 32, 32);
            Upload8(sBigGfx[cell0 + c], q, 32, 32, bank);
            sBigItem[cell0 + c] = PIECE_TAG;                            // (their own icons load again when asked for)
            sCellItem[cell0 + c] = ITEM_NONE;
        }
        free(a);
        sPieceItem = item;
    }
    u16 p[16], edge[16] = { 0, RGB15(3, 2, 2), RGB15(2, 1, 2) };
    p[0] = 0;
    for (int i = 1; i < 16; i++) {
        int r = col[i] & 31, g = col[i] >> 5 & 31, b = col[i] >> 10 & 31;
        if (light > 0) {
            r += (31 - r) * light / 100;
            g += (29 - g) * light / 100;
            b += (21 - b) * light / 100;
        } else {
            r += r * light / 100;
            g += g * light / 100;
            b += b * light / 100;
        }
        p[i] = RGB15(r, g, b);
    }
    if (light > 0)
        edge[1] = RGB15(3 + 28 * (light > 40 ? 40 : light) / 40, 2 + 24 * (light > 40 ? 40 : light) / 40, 2 + 10 * (light > 40 ? 40 : light) / 40);
    ExtPal(pal, bank, p);
    ExtPal(pal, bank + 1, edge);
    for (int c = 0; c < 4; c++)
        oamSet(&oamSub, SOAM_CELL_FIRST + cell0 + c, cx - 32 + (c & 1) * 32, cy - 32 + (c >> 1) * 32, 2, pal, SpriteSize_32x32,
               SpriteColorFormat_256Color, sBigGfx[cell0 + c], -1, false, false, false, false, false);
}

void SubGfx_Construct2x(u8 cell0, u8 id, int cx, int cy, int light, bool show) { SubGfx_Piece2x(cell0, PIECE_CST | id, cx, cy, light, show); }
void SubGfx_Fx2x(u8 cell0, u8 fx, int cx, int cy, int light, bool show) { SubGfx_Piece2x(cell0, PIECE_FX | fx, cx, cy, light, show); }

// ---- (the Mount Store and the Memory Keeper) a creature or a person on a painted stage: its frames, as large as
// fits (2x, 1x, or shrunk: the 128 px bosses), feet on `foot`, behind the text layer. Four 64x64 pieces, twice: one set
// is on the screen while the next picture is written into the other.
static u8 *sStgFile;
static u16 *sStgGfx[2][4];
static u8 sStgSet, sStgFrame;
static s16 sStgClip = 256;                              // nothing of it right of this column (it stands behind something there)
static s16 sStgTop;                                     // nothing of it above this row (a page's title bar), 0 = all of it
static s16 sStgCx, sStgBot, sStgZ;                      // the drawing's middle and feet in its frames, its size (256 = 1x)

static u32 *StgDense(const MobFileHeader *h, u8 frame)  // a frame expanded, NULL: no memory
{
    const u8 *buf = (const u8 *)h, *body = buf + ((sizeof(MobFileHeader) + 2 * h->seqLen + 3) & ~3u);
    u32 *dense = Asset_Alloc(h->frameBytes);
    if (!dense)
        return NULL;
    if (buf[3] != '2') {
        memcpy(dense, body + frame * h->frameBytes, h->frameBytes);
        return dense;
    }
    static const u32 kClear[2] = { 0, 0 };
    u32 chunks = h->frameBytes > 2048 ? h->frameBytes / 2048u : 1u, cb = h->frameBytes / chunks;
    const u16 *off = (const u16 *)body;
    for (u32 c = 0; c < chunks; c++) {
        u16 o = off[frame * chunks + c];
        Gfx_Unsparse(o ? buf + (u32)o * 4 : (const u8 *)kClear, dense + c * cb / 4, cb / 32);
    }
    return dense;
}

static int StgRow(const MobFileHeader *h, int y)        // a row's first byte in a frame, < 0 outside it
{
    if (y < 0 || y >= h->h)
        return -1;
    return h->w == 128 && h->frameBytes > 2048 ? (y >> 6) * 4096 + ((y & 63) >> 3) * 256 + (y & 7) * 4      // four 64x64 quarters
                                               : (y >> 3) * (h->w / 8) * 32 + (y & 7) * 4;
}
static int StgCol(const MobFileHeader *h, int x)        // a column's byte in that row * 2 + its nibble, < 0 outside
{
    if (x < 0 || x >= h->w)
        return -1;
    int o = h->w == 128 && h->frameBytes > 2048 ? (x >> 6) * 2048 + ((x & 63) >> 3) * 32 : (x >> 3) * 32;
    return (o + ((x & 7) >> 1)) * 2 + (x & 1);
}
static u8 StgPx(const u8 *row, int c) { return c < 0 ? 0 : row[c >> 1] >> (c & 1) * 4 & 15; }

static void StgShift(const MobFileHeader *h, u8 frame, int *dx, int *dy)    // where that frame stands from the others
{
    *dx = *dy = 0;
    if (h->magic[3] != '2' || !h->shiftOff4 || frame >= h->frameCount)
        return;
    const s8 *s = (const s8 *)h + h->shiftOff4 * 4;
    *dx = s[frame * 2];
    *dy = s[frame * 2 + 1];
}

void SubGfx_StageHide(void)
{
    for (int k = 0; k < 4; k++)
        Hide(SOAM_CELL_FIRST + k);
    sStgFrame = 0xFF;
}

void SubGfx_StageClip(int x) { sStgClip = (s16)x; }

void SubGfx_StageEnd(void)
{
    sStgClip = 256;
    sStgTop = 0;
    SubGfx_StageHide();
    free(sStgFile);
    sStgFile = NULL;
    for (int s = 0; s < 2; s++)
        for (int k = 0; k < 4; k++) {
            if (sStgGfx[s][k])
                oamFreeGfx(&oamSub, sStgGfx[s][k]);
            sStgGfx[s][k] = NULL;
        }
}

// a picture instead of a creature: u16 colours, u16 0, the colours, then a byte a pixel, 112 x 56 (tools/film_stills.py)
bool SubGfx_StageStill(const char *file, int x, int y)
{
    SubGfx_StageHide();
    free(sStgFile);
    sStgFile = NULL;
    u8 *a = sActive ? Asset_Load(file, NULL) : NULL;
    if (!a)
        return false;
    int n = *(const u16 *)a;
    const u8 *src = a + 4 + n * 2;
    vramSetBankI(VRAM_I_LCD);
    for (int i = 0; i < n && i < 255; i++)
        ((u16 *)VRAM_I)[4 * 256 + 1 + i] = ((const u16 *)(a + 4))[i];
    vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
    sPxKey = 0xFFFF;                                    // (sSpecimenPx is written over)
    bool ok = true;
    for (int k = 0; ok && k < 2; k++) {
        if (!sStgGfx[0][k] && !(sStgGfx[0][k] = oamAllocateGfx(&oamSub, SpriteSize_64x64, SpriteColorFormat_256Color))) {
            ok = false;
            break;
        }
        for (int r = 0; r < 64; r++)
            for (int c = 0; c < 64; c++) {
                int X = k * 64 + c;
                sSpecimenPx[r * 64 + c] = r < 56 && X < 112 ? src[r * 112 + X] : 0;
            }
        Upload8(sStgGfx[0][k], sSpecimenPx, 64, 64, 0);
        oamSet(&oamSub, SOAM_CELL_FIRST + k, x + k * 64, y, 2, 4, SpriteSize_64x64, SpriteColorFormat_256Color, sStgGfx[0][k], -1,
               false, false, false, false, false);
    }
    free(a);
    return ok;
}

static u16 *sPhotoGfx[2];
static void PhotoFree(void)
{
    for (int k = 0; k < 2; k++) {
        if (sPhotoGfx[k])
            oamFreeGfx(&oamSub, sPhotoGfx[k]);
        sPhotoGfx[k] = NULL;
    }
}

#define PHOTO_COLS 120
bool SubGfx_Photo(int k, const u16 *px, int w, int h, int x, int y, int outW, int outH)
{
    int oam = k ? SOAM_SPECIMEN : SOAM_PREVIEW;
    if (!px || !sActive) {
        Hide(oam);
        return false;
    }
    if (!sPhotoGfx[k] && !(sPhotoGfx[k] = oamAllocateGfx(&oamSub, SpriteSize_64x64, SpriteColorFormat_256Color)))
        return false;
    u8 *cnt = calloc(2, 4096);                          // each colour (4 bits a channel): how often, then its entry
    if (!cnt)
        return false;
    u8 *idx = cnt + 4096;
    u16 pal[PHOTO_COLS];
    int n = 0;
#define PHOTO_AT(c, r) (px[((r) * h / outH) * w + (c) * w / outW])
#define PHOTO_KEY(q) ((q >> 1 & 15) | (q >> 6 & 15) << 4 | (q >> 11 & 15) << 8)
    for (int r = 0; r < outH; r++)
        for (int c = 0; c < outW; c++) {
            u16 q = PHOTO_AT(c, r), key = PHOTO_KEY(q);
            if (cnt[key] < 255)
                cnt[key]++;
        }
    for (int want = 255; n < PHOTO_COLS && want; ) {    // the commonest first
        int best = 0;
        for (int i = 0; i < 4096; i++)
            if (cnt[i] <= want && cnt[i] > best && !idx[i])
                best = cnt[i];
        if (!best)
            break;
        for (int i = 0; i < 4096 && n < PHOTO_COLS; i++)
            if (cnt[i] == best && !idx[i]) {
                pal[n++] = (u16)((i & 15) * 31 / 15 | ((i >> 4 & 15) * 31 / 15) << 5 | ((i >> 8) * 31 / 15) << 10);
                idx[i] = (u8)n;
            }
        want = best;
    }
    sPxKey = 0xFFFF;                                    // (sSpecimenPx is written over)
    memset(sSpecimenPx, 0, sizeof sSpecimenPx);
    for (int r = 0; r < outH; r++)
        for (int c = 0; c < outW; c++) {
            u16 q = PHOTO_AT(c, r), key = PHOTO_KEY(q);
            if (!idx[key]) {
                int bd = 1 << 30;
                for (int i = 0; i < n; i++) {
                    int a = (pal[i] & 31) - (q & 31), g = (pal[i] >> 5 & 31) - (q >> 5 & 31), b = (pal[i] >> 10 & 31) - (q >> 10 & 31);
                    int d = a * a * 3 + g * g * 5 + b * b * 2;
                    if (d < bd) {
                        bd = d;
                        idx[key] = (u8)(i + 1);
                    }
                }
            }
            sSpecimenPx[r * 64 + c] = (u8)(idx[key] + k * PHOTO_COLS);
        }
    free(cnt);
    vramSetBankI(VRAM_I_LCD);
    for (int i = 0; i < n; i++)
        ((u16 *)VRAM_I)[4 * 256 + 1 + k * PHOTO_COLS + i] = pal[i];
    vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
    Upload8(sPhotoGfx[k], sSpecimenPx, 64, 64, 0);
    oamSet(&oamSub, oam, x, y, 2, 4, SpriteSize_64x64, SpriteColorFormat_256Color, sPhotoGfx[k], -1, false, false, false, false, false);
    return true;
}

static s16 sStgHigh;
void SubGfx_StageTop(int y) { sStgTop = (s16)y; }
static s16 sStgOx, sStgOy;              // the shown frame's window, from the stage's: a sword swung wide of it moves it along
int SubGfx_StageSteps(int anim) { return sStgFile ? ((const MobFileHeader *)sStgFile)->anims[anim].count : 0; }
int SubGfx_StagePace(void) { return sStgFile ? ((const MobFileHeader *)sStgFile)->pace : 0; }     // its blow's step, 0 = the 4th
int SubGfx_StageHigh(void) { return sStgFile ? sStgHigh : 0; }

#define STG_SPARE (20 * 1024)            // a creature's whole file only with this much left beside it
// ---- (memory: the last battle has 34 KB free) one standing frame out of a creature's file, read in 512-byte pieces:
// a file of one frame in RAM ("MOB1"), which the stage and the thumbnails draw like any other
typedef struct { u8 *head, *part; u32 end, at[4], cb; u8 chunks; bool ok; } StgPick;
#define STG_HEAD 1024
static void StgPiece(void *ctx, const u8 *p, u32 n, u32 at)
{
    StgPick *k = ctx;
    if (at < STG_HEAD)
        memcpy(k->head + at, p, at + n > STG_HEAD ? STG_HEAD - at : n);
    const MobFileHeader *h = (const MobFileHeader *)k->head;
    if (!at && memcmp(h, "MOB2", 4))
        k->end = STG_HEAD * 2;                          // an older file: not this way
    if (!k->part) {
        u32 body = (sizeof(MobFileHeader) + 2 * h->seqLen + 3) & ~3u;
        k->chunks = h->frameBytes > 2048 ? h->frameBytes / 2048 : 1;
        k->cb = h->frameBytes / k->chunks;
        if (!k->end)
            k->end = body + 2 * h->frameCount * k->chunks;
        if (k->end > STG_HEAD || k->chunks > 4 || at + n < k->end)
            return;
        const u16 *off = (const u16 *)(k->head + body) + k->head[sizeof(MobFileHeader) + h->anims[ANIM_STAND].first] * k->chunks;
        for (int c = 0; c < k->chunks; c++)
            k->at[c] = off[c] * 4u;
        k->part = calloc(k->chunks, k->cb + 8);         // (a chunk's mask, then its tiles)
        k->ok = k->part != NULL;
    }
    for (int c = 0; k->ok && c < k->chunks; c++) {
        u32 a = k->at[c], e = a + k->cb + 8, lo = a > at ? a : at, hi = e < at + n ? e : at + n;
        if (a && lo < hi)
            memcpy(k->part + c * (k->cb + 8) + (lo - a), p + (lo - at), hi - lo);
    }
}

static u8 *StgStill(const char *file)
{
    StgPick k = { .head = calloc(1, STG_HEAD) };
    u8 *m = NULL;
    if (k.head && Asset_LzStream(file, StgPiece, &k) && k.ok) {
        const MobFileHeader *h = (const MobFileHeader *)k.head;
        u32 body = (sizeof(MobFileHeader) + 2 + 3) & ~3u;
        m = malloc(body + h->frameBytes);
        if (m) {
            MobFileHeader *o = (MobFileHeader *)m;
            memset(m, 0, body);
            *o = *h;
            o->magic[3] = '1';
            o->seqLen = o->frameCount = 1;
            o->shiftOff4 = 0;
            for (int a = 0; a < MOB_ANIM_COUNT; a++)
                o->anims[a] = (AnimRange){ 0, a == ANIM_STAND };
            for (int c = 0; c < k.chunks; c++)
                Gfx_Unsparse(k.part + c * (k.cb + 8), (u32 *)(m + body) + c * k.cb / 4, k.cb / 32);
        }
    }
    free(k.part);
    free(k.head);
    return m;
}

static u8 *StgFile(const char *file)                    // whole with room for it and its frames, else its one frame: it stands still
{
    u32 raw = Asset_RawSize(file);
    u8 *f = Asset_Fits((raw ? raw : 72 * 1024) + STG_SPARE) ? Asset_Load(file, NULL) : NULL;
    return f ? f : StgStill(file);
}

bool SubGfx_MobThumb(u8 cell, const char *file, int cx, int cy, int px)
{
    if (!sBig || cell >= BIG_CELLS || !sBigGfx[cell])
        return false;
    u8 *m = StgStill(file);
    if (!m) {
        SubGfx_HideCell(cell);
        return false;
    }
    const MobFileHeader *h = (const MobFileHeader *)m;
    u16 pal[16];
    for (int i = 0; i < 16; i++)
        pal[i] = h->pal[i];
    u8 *const fit = WORK_PX;
    FitIcon(pal, m + ((sizeof(MobFileHeader) + 2 + 3) & ~3u), h, fit, px);
    Upload8(sBigGfx[cell], fit, 32, 32, cell % 16);
    ExtPal(1 + cell / 16, cell % 16, pal);
    free(m);
    sBigItem[cell] = sCellItem[cell] = ITEM_NONE;
    sBigFit[cell] = (u8)px;
    sBigDim[cell] = false;
    oamSet(&oamSub, SOAM_CELL_FIRST + cell, cx - 16, cy - 16, sOver ? 1 : 2, 1 + cell / 16, SpriteSize_32x32, SpriteColorFormat_256Color,
           sBigGfx[cell], -1, false, false, false, false, false);
    return true;
}

static bool sStgRim;                                // a black shape: colour 15 is the line round it
static ARM_CODE void StgRim(u8 *px)                 // a 64 x 64 piece: the empty pixels beside a filled one
{
    for (int i = 0; i < 64 * 64; i++)
        if (px[i] == 15)
            px[i] = 14;
    for (int y = 0, i = 0; y < 64; y++)
        for (int x = 0; x < 64; x++, i++)
            if (!px[i] && ((x && (u8)(px[i - 1] - 1) < 14) || (x < 63 && (u8)(px[i + 1] - 1) < 14) ||
                           (y && (u8)(px[i - 64] - 1) < 14) || (y < 63 && (u8)(px[i + 64] - 1) < 14)))
                px[i] = 15;
}

bool SubGfx_StageSet(const char *file, int maxW, int maxH)
{
    if (sStgFile && sStgFrame != 0xFF) {                // the old one off the screen before its colours change (it showed a frame in the new one's)
        SubGfx_StageHide();
        swiWaitForVBlank();
        oamUpdate(&oamSub);
    }
    SubGfx_StageHide();
    sStgRim = false;
    free(sStgFile);
    sStgFile = sActive ? StgFile(file) : NULL;
    if (!sStgFile || (memcmp(sStgFile, "MOB2", 4) && memcmp(sStgFile, "MOB1", 4))) {
        free(sStgFile);
        sStgFile = NULL;
        return false;
    }
    for (int s = 0; s < 2; s++)
        for (int k = 0; k < 4; k++)
            if (!sStgGfx[s][k] && !(sStgGfx[s][k] = oamAllocateGfx(&oamSub, SpriteSize_64x64, SpriteColorFormat_256Color))) {
                SubGfx_StageEnd();
                return false;
            }
    const MobFileHeader *h = (const MobFileHeader *)sStgFile;
    const u8 *seq = sStgFile + sizeof(MobFileHeader);
    int x0 = 999, x1 = -999, y0 = 999, y1 = -999, sx0 = 999, sx1 = -999, sy1 = -999;
    u8 last = 0xFF;
    for (int a = ANIM_STAND; a <= ANIM_MOVE; a++)       // the room its frames take: one size, one ground for all of them
        for (int i = 0; i < h->anims[a].count; i++) {
            u8 f = seq[h->anims[a].first + i];
            if (f == last)
                continue;
            last = f;
            u32 *d = StgDense(h, f);
            if (!d)
                continue;
            int dx, dy;
            StgShift(h, f, &dx, &dy);
            for (int y = 0; y < h->h; y++)
                for (int x = 0; x < h->w; x++)
                    if (StgPx((const u8 *)d + StgRow(h, y), StgCol(h, x))) {
                        int X = x + dx, Y = y + dy;
                        if (X < x0) x0 = X;
                        if (X > x1) x1 = X;
                        if (Y < y0) y0 = Y;
                        if (Y > y1) y1 = Y;
                        if (a == ANIM_STAND) {
                            if (X < sx0) sx0 = X;
                            if (X > sx1) sx1 = X;
                            if (Y > sy1) sy1 = Y;
                        }
                    }
            free(d);
        }
    if (x1 < x0)
        return false;
    if (sx1 < sx0)
        sx0 = x0, sx1 = x1, sy1 = y1;
    sStgCx = (s16)((sx0 + sx1 + 1) / 2);
    sStgBot = (s16)(sy1 + 1);
    int half = sStgCx - x0 > x1 + 1 - sStgCx ? sStgCx - x0 : x1 + 1 - sStgCx, w = half * 2, t = sStgBot - y0;
    if (maxW > 128) maxW = 128;
    if (maxH > 126) maxH = 126;
    int z = 512;                                        // twice or as drawn: anything between makes some pixels bigger than others
    while (z > 256 && (w * z / 256 > maxW || t * z / 256 > maxH))
        z -= 256;
    if (w * z / 256 > maxW) z = maxW * 256 / w;
    if (t * z / 256 > maxH) z = maxH * 256 / t;
    sStgZ = (s16)(z < 32 ? 32 : z);
    sStgHigh = (s16)(t * sStgZ / 256);
    u16 pal[16];
    for (int i = 0; i < 16; i++)
        pal[i] = h->pal[i];
    ExtPal(4, 0, pal);
    return true;
}

// an attack's frames reach farther than the standing ones the size was chosen by: the 128 x 128 window goes where the frame is
static void StgWindow(const MobFileHeader *h, const u8 *d, int dx, int dy)
{
    int x0 = 999, x1 = -999, y1 = -999;
    for (int y = 0; y < h->h; y++) {
        const u8 *row = d + StgRow(h, y);
        for (int x = 0; x < h->w; x++)
            if (StgPx(row, StgCol(h, x))) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                y1 = y;
            }
    }
    if (x1 < x0)
        return;
    int l = (x0 + dx - sStgCx) * sStgZ / 256, r = (x1 + 1 + dx - sStgCx) * sStgZ / 256, down = (y1 + 1 + dy - sStgBot) * sStgZ / 256;
    sStgOx = (s16)(l < -64 ? l + 64 : r > 64 ? r - 64 : 0);
    sStgOy = (s16)(down > 2 ? down - 2 : 0);
}

ARM_CODE __attribute__((optimize("O2"))) void SubGfx_StageDraw(int anim, int step, int cx, int foot)
{
    if (!sStgFile)
        return;
    const MobFileHeader *h = (const MobFileHeader *)sStgFile;
    if (!h->anims[anim].count)
        anim = ANIM_STAND;
    int n = h->anims[anim].count ? h->anims[anim].count : 1;
    u8 f = sStgFile[sizeof(MobFileHeader) + h->anims[anim].first + step % n];
    if (f != sStgFrame) {
        u32 *d = StgDense(h, f);
        if (!d)
            return;
        int dx, dy, set = sStgSet ^ 1;
        s16 col[128];
        StgShift(h, f, &dx, &dy);
        sStgOx = sStgOy = 0;
        if (anim == ANIM_ATTACK)
            StgWindow(h, (const u8 *)d, dx, dy);
        for (int x = 0; x < 128; x++)                   // (+ 128 frame widths, so the division rounds down on both sides)
            col[x] = cx - 64 + sStgOx + x >= sStgClip ? -1 : (s16)StgCol(h, sStgCx - dx - 128 + ((x - 64 + sStgOx) * 256 + 128 + sStgZ * 128) / sStgZ);
        sPxKey = 0xFFFF;                                // (sSpecimenPx is written over)
        for (int k = 0; k < 4; k++) {
            for (int y = 0; y < 64; y++) {              // the feet on row 125 of the 128
                int up = 125 - ((k >> 1) * 64 + y) - sStgOy;
                int r = foot - 1 - up < sStgTop || (up < 0 && anim != ANIM_ATTACK) ? -1 : StgRow(h, sStgBot - dy - 1 + 128 - (up * 256 + 128 + sStgZ * 128) / sStgZ);
                u8 *to = sSpecimenPx + y * 64;
                if (r < 0) {
                    memset(to, 0, 64);
                    continue;
                }
                const u8 *row = (const u8 *)d + r;
                const s16 *c = col + (k & 1) * 64;
                for (int x = 0; x < 64; x++)
                    to[x] = StgPx(row, c[x]);
            }
            if (sStgRim)
                StgRim(sSpecimenPx);
            Upload8(sStgGfx[set][k], sSpecimenPx, 64, 64, 0);
        }
        free(d);
        sStgSet = (u8)set;
        sStgFrame = f;
    }
    for (int k = 0; k < 4; k++) {
        int x = cx - 64 + sStgOx + (k & 1) * 64, y = foot - 126 + sStgOy + (k >> 1) * 64;
        if (x <= -64 || x >= 256)
            Hide(SOAM_CELL_FIRST + k);
        else
            oamSet(&oamSub, SOAM_CELL_FIRST + k, x, y, sOver ? 1 : 2, 4, SpriteSize_64x64, SpriteColorFormat_256Color,
                   sStgGfx[sStgSet][k], -1, false, false, false, false, false);
    }
}

// ---- the hero in a pose of the world's (While you were away): the preview's sprite, its picture sent only when it changes
void SubGfx_HeroPose(int cx, int foot, int panim, int step, bool left)
{
    static int shown = -1;
    u16 *const pal = sPal256;
    const AnimRange *r = &gPlayerGfx.anims[Player_PoseAnim((u8)panim)];
    int f = gPlayerGfx.seq[r->first + step % (r->count ? r->count : 1)];
    if (f != shown || (step == 0)) {
        shown = f;
        Player_PaletteInto(pal);
        vramSetBankI(VRAM_I_LCD);
        memcpy((u16 *)VRAM_I + 3 * 256, pal, sizeof sPal256);
        vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
        const u16 *src = (const u16 *)Player_MergedFrame((u8)f);
        for (int i = 0; i < PLAYER_CELL * PLAYER_CELL / 2; i++)
            sPreviewGfx[i] = src[i];
    }
    oamRotateScale(&oamSub, 1, 0, left ? 1 << 8 : -(1 << 8), 1 << 8);   // the art faces left
    oamSet(&oamSub, SOAM_PREVIEW, cx - gPlayerGfx.originX, foot - gPlayerGfx.originY, 2, 3, SpriteSize_64x64, SpriteColorFormat_256Color,
           sPreviewGfx, 1, false, false, false, false, false);
}

// ---- (the Journal's road) the hero half as large. Each 2 x 2 pixels become one: the colour most of them have, a
// light one before the dark outline; then a new outline of one pixel goes round it. Its colours stay the hero's own.
void SubGfx_HeroMini(int cx, int foot, int panim, int step, bool right)
{
    static int shown = -1;
    if (panim < 0) {
        shown = -1;
        SubGfx_Preview(0, 0, false);
        return;
    }
    u16 *const pal = sPal256;
    const AnimRange *r = &gPlayerGfx.anims[Player_PoseAnim((u8)panim)];
    int f = gPlayerGfx.seq[r->first + step % (r->count ? r->count : 1)];
    if (f != shown) {
        const u8 *src = Player_MergedFrame((u8)f);
        u8 *out = calloc(1, PLAYER_CELL * PLAYER_CELL);
        if (!out)
            return;
        Player_PaletteInto(pal);
        if (shown < 0) {
            vramSetBankI(VRAM_I_LCD);
            memcpy((u16 *)VRAM_I + 3 * 256, pal, sizeof sPal256);
            vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
        }
        u8 lum[256], dark = 0;
        for (int i = 0; i < 256; i++) {
            lum[i] = (u8)((pal[i] & 31) + 2 * (pal[i] >> 5 & 31) + (pal[i] >> 10 & 31));
            if ((i & 15) && pal[i] && (!dark || lum[i] < lum[dark]))
                dark = (u8)i;
        }
        const int H = PLAYER_CELL / 2, off = PLAYER_CELL / 4;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < H; x++) {
                const u8 *p = src + ((y * 2 >> 3) * (PLAYER_CELL / 8) + (x * 2 >> 3)) * 64 + (y * 2 & 7) * 8 + (x * 2 & 7);    // (its frames lie in tiles)
                u8 q[4] = { p[0], p[1], p[8], p[9] };
                int best = 0, score = 0, full = 0;
                for (int i = 0; i < 4; i++) {
                    if (!q[i])
                        continue;
                    full++;
                    int s = lum[q[i]] < 20 ? 1 : 4;
                    for (int j = 0; j < 4; j++)
                        s += q[j] == q[i] ? 2 : 0;
                    if (s > score)
                        score = s, best = q[i];
                }
                if (full > 1)
                    out[(y + off) * PLAYER_CELL + x + off] = (u8)best;
            }
#define BARE(c) ((c) && (c) != dark && (c) != 0xFF)
        for (int y = 1; y < PLAYER_CELL - 1; y++)
            for (int x = 1; x < PLAYER_CELL - 1; x++) {
                u8 *o = out + y * PLAYER_CELL + x;
                if (!*o && (BARE(o[-1]) || BARE(o[1]) || BARE(o[-PLAYER_CELL]) || BARE(o[PLAYER_CELL])))
                    *o = 0xFF;
            }
        for (int i = 0; i < PLAYER_CELL * PLAYER_CELL; i++)     // (0xFF: outline, so an outline has none of its own)
            if (out[i] == 0xFF)
                out[i] = dark;
#undef BARE
        Upload8(sPreviewGfx, out, PLAYER_CELL, PLAYER_CELL, 0);
        free(out);
        shown = f;
    }
    int ox = PLAYER_CELL / 4 + gPlayerGfx.originX / 2, oy = PLAYER_CELL / 4 + gPlayerGfx.originY / 2;
    oamRotateScale(&oamSub, 1, 0, right ? -(1 << 8) : 1 << 8, 1 << 8);      // the art faces left
    oamSet(&oamSub, SOAM_PREVIEW, right ? cx - (PLAYER_CELL - ox) : cx - ox, foot - oy, panim == PANIM_WALK ? 1 : 2, 3, SpriteSize_64x64, SpriteColorFormat_256Color,
           sPreviewGfx, 1, false, false, false, false, false);
}

// ---- the Wardrobe
void SubGfx_CellShadow(u8 cell, u16 ink)
{
    u16 pal[16];
    if (!sBig || cell >= BIG_CELLS)
        return;
    for (int i = 0; i < 16; i++)
        pal[i] = ink;
    ExtPal(1 + cell / 16, cell % 16, pal);
    sBigItem[cell] = sCellItem[cell] = ITEM_NONE;
}

void SubGfx_PortraitIn(int x, int y, const u16 *looks)
{
    sPorWear = looks;
    SubGfx_Portrait(x, y, true, true);
    sPorWear = NULL;
}

void SubGfx_StageShade(u16 ink, u16 rim)
{
    u16 pal[16];
    if (!sStgFile)
        return;
    for (int i = 0; i < 16; i++)
        pal[i] = i == 15 ? rim : ink;
    ExtPal(4, 0, pal);
    sStgRim = true;
    sStgFrame = 0xFF;                                   // (drawn anew, with its rim)
}
