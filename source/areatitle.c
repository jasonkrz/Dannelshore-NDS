// Area title: entering a map shows its name across the top screen (big, outlined,
// white over gold, the region under it), which dissolves in through a dither pattern, holds, then dissolves
// away. Four 64x64 sprites borrow OAM 112-115 (visible loot and a busy town's extra quest marks wait while
// it's up), main OBJ ext palette 10 (the loot's, idle meanwhile).
// The suggested level range follows the region:
// "Heartland - Lv 10-13", the range flashing red while the zone's
// monsters start 4+ levels above you (the same rule as the arrival's "Danger" toast, main.c).
#include "areatitle.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "gfx.h"
#include "player.h"
#include "text.h"
#include "gen/assets.h"

#define AT_OAM   OAM_MARK_EXTRA
#define AT_PAL   10
#define AT_W     256
#define AT_H     48
#define AT_Y     44
#define T_IN     16
#define T_HOLD   96
#define T_OUT    20

static u16 *sGfx[4];
static u8 sMaster[AT_H][AT_W] ALIGN(4); // the title, palette indices
static char sKeyLine[48], sKeySub[64];  // (wave 4F) the boss banner sMaster holds (AreaTitle_Warn)
static bool sKeyOk, sKeySmall;           // (sKeySmall: it was the thin one)
static int sT = -1;                     // frame of the show, -1 = not showing
static int sLevelShown = -1;
static int sTilesLevel = -1;            // the dissolve level the sprites hold, -1 = new art
static bool sDanger;                    // the level range flashes red (palette entry LV_IDX)
#define PAL_N 16
static u16 sPal[PAL_N];                 // the title's colours, written every frame it's up: loot dropped meanwhile
                                        // loads its own colours into the same palette (boss signs mid-fight)
static int sPalN;                       // entries in use
static bool sWarn;                      // a boss sign: a red band that slides in from the left and out to the right
static u16 sFlashA, sFlashB;            // the flashing line's two colours
#define LV_IDX 5
static const u16 kLvCalm = RGB15(30, 26, 15), kLvRed = RGB15(31, 5, 4), kLvPale = RGB15(31, 19, 17);
_Static_assert(AT_H % 8 == 0 && AT_H <= 64, "the title fills whole tile rows of the 64x64 sprites");
#define AT_BYTES (AT_H / 8 * 8 * 64)    // bytes of each sprite the title covers (the rest stays zero)

static const u8 kBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

void AreaTitle_Init(void)
{
    for (int i = 0; i < 4; i++)
        sGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_64x64, SpriteColorFormat_256Color);
}

bool AreaTitle_Active(void) { return sT >= 0; }

// (perf, wave 4F) the banner's text and band were ~10 ms a boss sign (about 10k Put calls in Thumb from
// main RAM): Put is inlined and the loops that call it run as ARM from ITCM. Same pixels.
static inline __attribute__((always_inline)) void Put(int x, int y, u8 c, bool over)
{
    if (x < 0 || x >= AT_W || y < 0 || y >= AT_H)
        return;
    if (over || !sMaster[y][x])
        sMaster[y][x] = c;
}

// Text at (x, y), each glyph pixel `sc` x `sc`, with a 1 px dark outline. fillTop / fillBot: the upper and
// lower half's colour (a gradient on the big title).
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void DrawStr(int x, int y, const char *s, int sc, u8 fillTop,
                                                                    u8 fillBot)
{
    for (int pass = 0; pass < 2; pass++) {
        int cx = x;
        for (const char *p = s; *p; p++) {
            int g = Text_GlyphIndex((u8)*p);
            const u8 *rows = &gFontRows[g * FONT_CELL_H];
            if (pass == 0 && sc <= 3) {
                // (wave 4F) the outline as the glyph's mask grown 1 px each way, each cell written once (the 3x3 Put
                // per pixel wrote most cells 3-9 times; it only ever filled empty cells with 1, so the same pixels)
                u32 m[FONT_CELL_H * 3 + 2] = { 0 };     // scaled rows; bit k+1 = pixel k (room to grow left)
                int hgt = FONT_CELL_H * sc;
                for (int r = 0; r < FONT_CELL_H; r++) {
                    u32 v = 0;
                    for (int b = 0; b < 8; b++)
                        if ((rows[r] << b) & 0x80)
                            v |= ((1u << sc) - 1) << (b * sc + 1);
                    for (int dy = 0; dy < sc; dy++)
                        m[1 + r * sc + dy] = v;
                }
                for (int yy = -1; yy <= hgt; yy++) {
                    u32 d = 0;
                    for (int k = yy; k <= yy + 2; k++)
                        if (k >= 0 && k < hgt + 2)
                            d |= m[k] | m[k] << 1 | m[k] >> 1;
                    for (int j = 0; d; j++, d >>= 1)
                        if (d & 1)
                            Put(cx + j - 1, y + yy, 1, false);
                }
                cx += gFontAdvance[g] * sc;
                continue;
            }
            for (int r = 0; r < FONT_CELL_H; r++)
                for (int b = 0; b < 8; b++)
                    if ((rows[r] << b) & 0x80)
                        for (int dy = 0; dy < sc; dy++)
                            for (int dx = 0; dx < sc; dx++) {
                                int px = cx + b * sc + dx, py = y + r * sc + dy;
                                if (pass == 0) {
                                    for (int oy = -1; oy <= 1; oy++)
                                        for (int ox = -1; ox <= 1; ox++)
                                            Put(px + ox, py + oy, 1, false);
                                } else {
                                    Put(px, py, r * 2 < FONT_CELL_H ? fillTop : fillBot, true);
                                }
                            }
            cx += gFontAdvance[g] * sc;
        }
    }
}

static int StrW(const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += gFontAdvance[Text_GlyphIndex((u8)*s)];
    return w;
}

void AreaTitle_Show(int levelId)
{
    if (levelId == sLevelShown || levelId < 0 || levelId >= LEVEL_COUNT)
        return;
    sLevelShown = levelId;
    const LevelInfo *l = &gLevels[levelId];
    sKeyOk = false;                                     // (the boss banner kept in sMaster is gone)
    memset(sMaster, 0, sizeof sMaster);
    int sc = StrW(l->name) * 2 <= AT_W - 8 ? 2 : 1;     // long names: normal size
    DrawStr((AT_W - StrW(l->name) * sc) / 2, 2, l->name, sc, 2, 3);
    // the subtitle: region, then the suggested level range (fields only: towns and interiors have none)
    char lv[24] = "";
    if (!l->town && l->mobLvMin) {
        if (l->mobLvMax > l->mobLvMin)
            snprintf(lv, sizeof lv, "Lv %u-%u", l->mobLvMin, l->mobLvMax);
        else
            snprintf(lv, sizeof lv, "Lv %u", l->mobLvMin);
    }
    const char *region = l->region && *l->region ? l->region : "", *sep = *region && *lv ? "  -  " : "";
    int sy = 2 + FONT_CELL_H * sc + 2, x = (AT_W - StrW(region) - StrW(sep) - StrW(lv)) / 2;
    DrawStr(x, sy, region, 1, 4, 4);
    DrawStr(x += StrW(region), sy, sep, 1, 4, 4);
    DrawStr(x + StrW(sep), sy, lv, 1, LV_IDX, LV_IDX);
    sDanger = *lv && l->mobLvMin >= gPlayer.level + DANGER_GAP;
    const u16 pal[6] = { 0, RGB15(2, 2, 5), RGB15(31, 31, 28), RGB15(31, 23, 9), RGB15(21, 24, 30),
                         sDanger ? kLvRed : kLvCalm };
    memcpy(sPal, pal, sizeof pal);
    sPalN = 6;
    sFlashA = kLvRed;
    sFlashB = kLvPale;
    sWarn = false;
    Gfx_WriteSpriteExtPalette(AT_PAL, pal, 6, 0);
    sT = 0;
    sTilesLevel = -1;                        // new art: the first upload is a full one
}

// Boss signs:
// the text in white / gold over a red band (darker to
// its top and bottom edges, gold rules along them, its ends dithering away), a yellow warning triangle each side of
// the big line, the whole banner sliding in from the left, holding, and sliding out to the right. The second line
// flashes gold / white. The map's own title isn't marked shown.
#define W_IN   12
#define W_HOLD 110
#define W_OUT  12
#define BAND_Y0 0
#define BAND_Y1 43                      // the band's rows (the big line + the small one, 2 px over)
enum { WI_OUT = 1, WI_TOP = 2, WI_BOT = 3, WI_FLASH = 5, WI_YELLOW = 6, WI_RULE = 7, WI_BAND = 8 };   // band: 8..12

ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void Triangle(int cx, int top, int h)   // a yellow warning
{                                                                   // triangle with a dark "!" (apex at cx, top)
    for (int pass = 0; pass < 2; pass++)
        for (int y = 0; y < h; y++) {
            int half = (y + 1) * (h + 2) / (2 * h) + (pass ? 0 : 1);
            for (int x = -half; x <= half; x++)
                Put(cx + x, top + y, pass ? WI_YELLOW : WI_OUT, true);
        }
    for (int y = 0; y < h; y++) {               // dark rim: the outer pixels of each row
        int half = (y + 1) * (h + 2) / (2 * h) + 1;
        Put(cx - half, top + y, WI_OUT, true);
        Put(cx + half, top + y, WI_OUT, true);
    }
    for (int x = -(h + 2) / 2 - 1; x <= (h + 2) / 2 + 1; x++)
        Put(cx + x, top + h, WI_OUT, true);
    for (int y = h * 3 / 10; y < h * 7 / 10; y++)   // the "!"
        for (int x = -1; x <= 0; x++)
            Put(cx + x, top + y, WI_OUT, true);
    for (int y = h * 8 / 10; y < h * 8 / 10 + 2; y++)
        for (int x = -1; x <= 0; x++)
            Put(cx + x, top + y, WI_OUT, true);
}

ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void Band(int y1)       // to row y1
{
    int mid = (BAND_Y0 + y1) / 2, half = (y1 - BAND_Y0) / 2;
    // (wave 4F) which pixels of a row the dithered ends leave, per Bayer row: 0xFF = drawn. Worked out once; a row
    // then goes 4 pixels at a time, the empty ones (most of them: the text is thin) straight from the mask.
    typedef u32 __attribute__((may_alias)) Word;
    static Word sMask[4][AT_W / 4];
    static bool sMaskOk;
    if (!sMaskOk) {
        for (int r = 0; r < 4; r++)
            for (int x = 0; x < AT_W; x++) {
                int edge = x < AT_W - 1 - x ? x : AT_W - 1 - x;
                bool on = !(edge < 40 && kBayer[r][x & 3] >= edge * 16 / 40);
                ((u8 *)sMask[r])[x] = on ? 0xFF : 0;
            }
        sMaskOk = true;
    }
    for (int y = BAND_Y0; y <= y1; y++) {
        bool rule = y == BAND_Y0 || y == y1;
        int shade = abs(y - mid) * 5 / (half + 1);         // 0 = the middle (brightest) .. 4 = the edges
        u32 c = (rule ? WI_RULE : (u32)(WI_BAND + shade)) * 0x01010101u;
        Word *row = (Word *)sMaster[y];
        const Word *mk = sMask[y & 3];
        for (int w = 0; w < AT_W / 4; w++) {
            u32 v = row[w];
            if (!v) {
                row[w] = mk[w] & c;
                continue;
            }
            for (int k = 0; k < 4; k++)             // (little-endian: byte k = pixel 4w + k)
                if (!(v & (0xFFu << (8 * k))))
                    v |= mk[w] & c & (0xFFu << (8 * k));
            row[w] = v;
        }
    }
}

// (perf, wave 4F) the boss's "Slam!" sign comes up every few seconds of a fight with the same words: the
// banner last drawn is kept, and the same words again use it as it is (a map title drawn since: drawn afresh)
static bool SameBanner(const char *line, const char *sub, bool small)
{
    if (!sub)
        sub = "";
    if (sKeyOk && small == sKeySmall && !strcmp(line, sKeyLine) && !strcmp(sub, sKeySub))
        return true;
    sKeyOk = strlen(line) < sizeof sKeyLine && strlen(sub) < sizeof sKeySub;
    sKeySmall = small;
    if (sKeyOk) {
        strcpy(sKeyLine, line);
        strcpy(sKeySub, sub);
    }
    return false;
}

static u8 sHold = W_HOLD;
void AreaTitle_Brief(void) { sHold = 34; }
void AreaTitle_ForCast(void) { sHold = 60; }

static void ShowBanner(void);

// the thin one: "Slam! Infernal Rider" on one line, 18 rows
// instead of 44, gone after half the time
#define SMALL_Y1   17
#define SMALL_HOLD 50
void AreaTitle_WarnSmall(const char *line, const char *sub)
{
    if (!SameBanner(line, sub, true)) {
        memset(sMaster, 0, sizeof sMaster);
        int lw = StrW(line), gap = 8, w = lw + gap + StrW(sub), x = (AT_W - w) / 2;
        int y = (SMALL_Y1 + 1 - FONT_CELL_H) / 2 + 1;
        DrawStr(x, y, line, 1, WI_TOP, WI_BOT);
        DrawStr(x + lw + gap, y, sub, 1, WI_FLASH, WI_FLASH);
        if (x - 14 >= 2)
            Triangle(x - 12, 4, 10);
        Band(SMALL_Y1);
    }
    ShowBanner();
    sHold = SMALL_HOLD;
}

void AreaTitle_Warn(const char *line, const char *sub)
{
    if (SameBanner(line, sub, false))
        goto drawn;
    memset(sMaster, 0, sizeof sMaster);
    // a second line wider than the band ("Stand still, envoy. The cold is quicker that way.") breaks at the
    // space nearest its middle, under the first at its normal size
    char row[2][64] = { "", "" };
    snprintf(row[0], sizeof row[0], "%s", sub ? sub : "");
    if (StrW(row[0]) > AT_W - 12) {
        int n = strlen(row[0]), cut = -1;
        for (int i = 0; i < n; i++)
            if (row[0][i] == ' ' && (cut < 0 || abs(i * 2 - n) < abs(cut * 2 - n)))
                cut = i;
        if (cut > 0) {
            snprintf(row[1], sizeof row[1], "%s", row[0] + cut + 1);
            row[0][cut] = 0;
        }
    }
    int sc = StrW(line) * 2 <= AT_W - 60 && !row[1][0] ? 2 : 1;      // room for the triangles either side
    int lw = StrW(line) * sc, lx = (AT_W - lw) / 2;
    DrawStr(lx, row[1][0] ? 2 : 4, line, sc, WI_TOP, WI_BOT);
    for (int k = 0; k < 2; k++)
        if (row[k][0])
            DrawStr((AT_W - StrW(row[k])) / 2, (row[1][0] ? 2 : 6) + FONT_CELL_H * (sc + k), row[k], 1, WI_FLASH, WI_FLASH);
    int th = sc == 2 ? 20 : 14, ty = 4 + (FONT_CELL_H * sc - th) / 2;
    if (lx - 30 >= 2) {
        Triangle(lx - 18, ty, th);
        Triangle(lx + lw + 16, ty, th);
    }
    // the band under everything drawn so far: shades by distance from its middle row, gold rules on its edges,
    // its last 40 px each side dithered away
    Band(BAND_Y1);
drawn:
    ShowBanner();
}

static void ShowBanner(void)                // what sMaster holds, from the start
{
    sHold = W_HOLD;
    sDanger = true;
    const u16 pal[PAL_N] = { 0, RGB15(5, 1, 1), RGB15(31, 31, 30), RGB15(31, 27, 14), 0, RGB15(31, 27, 6),
                             RGB15(31, 27, 4), RGB15(31, 22, 6),
                             RGB15(26, 4, 3), RGB15(23, 3, 3), RGB15(19, 2, 2), RGB15(15, 1, 2), RGB15(11, 0, 1) };
    memcpy(sPal, pal, sizeof pal);
    sPalN = PAL_N;
    sFlashA = RGB15(31, 27, 6);
    sFlashB = RGB15(31, 31, 30);
    sWarn = true;
    Gfx_WriteSpriteExtPalette(AT_PAL, pal, PAL_N, 0);
    sT = 0;
    sTilesLevel = -1;
}

// Level 0..16 of the dissolve, straight into the sprites, four pixels a word (it went through a 16 KB copy of
// them in main memory, kept all the time). A pixel shows while its Bayer threshold < level; the dither repeats every four
// pixels, so one mask does a row.
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void Upload(int level)
{
    typedef u32 __attribute__((may_alias)) Word;
    if (sTilesLevel < 0)                                // the rows under the title
        for (int s = 0; s < 4; s++)
            for (int k = AT_BYTES / 4; k < 64 * 64 / 4; k++)
                ((vu32 *)sGfx[s])[k] = 0;
    sTilesLevel = level;
    for (int y = 0; y < AT_H; y++) {
        u32 mask = 0;
        for (int x = 0; x < 4; x++)
            if (kBayer[y & 3][x] < level)
                mask |= 0xFFu << (8 * x);
        const Word *src = (const Word *)sMaster[y];
        for (int s = 0; s < 4; s++) {
            vu32 *dst = (vu32 *)sGfx[s] + (y >> 3) * 8 * 16 + (y & 7) * 2;
            for (int c = 0; c < 8; c++, src += 2, dst += 16) {      // an 8 px tile column: two words
                dst[0] = src[0] & mask;
                dst[1] = src[1] & mask;
            }
        }
    }
}

void AreaTitle_Update(void)
{
    if (sT < 0)
        return;
    int t = sT++, level;
    if (sWarn) {                                // a boss sign: whole, sliding (the sprites move, no re-upload)
        int off;
        if (t < W_IN) {                         // in from the left, easing out
            int q = W_IN - 1 - t;
            off = -AT_W * q * q * q / ((W_IN - 1) * (W_IN - 1) * (W_IN - 1));
        } else if (t < W_IN + sHold) {
            off = 0;
        } else if (t < W_IN + sHold + W_OUT) {  // out to the right, easing in
            int q = t - W_IN - sHold + 1;
            off = AT_W * q * q * q / (W_OUT * W_OUT * W_OUT);
        } else {
            sT = -1;
            sWarn = false;
            for (int s = 0; s < 4; s++)
                Gfx_Hide(AT_OAM + s);
            return;
        }
        sPal[WI_FLASH] = (t / 10) & 1 ? sFlashB : sFlashA;
        Gfx_WriteSpriteExtPalette(AT_PAL, sPal, sPalN, 0);
        if (t == 0)
            Upload(16);
        for (int s = 0; s < 4; s++) {
            int x = s * 64 + off;
            if (x <= -64 || x >= SCREEN_WIDTH)
                Gfx_Hide(AT_OAM + s);
            else
                oamSet(&oamMain, AT_OAM + s, x, AT_Y, 0, AT_PAL, SpriteSize_64x64, SpriteColorFormat_256Color,
                       sGfx[s], -1, false, false, false, false, false);
        }
        return;
    }
    if (t < T_IN)
        level = (t + 1) * 16 / T_IN;
    else if (t < T_IN + T_HOLD)
        level = 16;
    else if (t < T_IN + T_HOLD + T_OUT)
        level = 16 - (t - T_IN - T_HOLD + 1) * 16 / T_OUT;
    else {
        sT = -1;
        for (int s = 0; s < 4; s++)
            Gfx_Hide(AT_OAM + s);
        return;
    }
    if (sDanger)                                // the range flashes: red / pale, 10 frames each
        sPal[LV_IDX] = (t / 10) & 1 ? sFlashB : sFlashA;
    Gfx_WriteSpriteExtPalette(AT_PAL, sPal, sPalN, 0);
    static int sLast = -1;
    if (level != sLast || t == 0) {
        Upload(level);
        sLast = level;
    }
    for (int s = 0; s < 4; s++)
        oamSet(&oamMain, AT_OAM + s, s * 64, AT_Y, 0, AT_PAL, SpriteSize_64x64, SpriteColorFormat_256Color,
               sGfx[s], -1, false, false, false, false, false);
}
