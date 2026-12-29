#include "expfeed.h"
#include <stdio.h>
#include <string.h>

#include "gfx.h"
#include "text.h"
#include "gen/assets.h"

// tiles: the shared HUD set ends at 559 (gBgTiles), the loot feed takes 900..1007, the level digits 1008..1010
#define EXPFEED_TILE0 600                       // the "+X EXP" region: EF_TW x EF_TH tiles
#define EF_COL        19                        // HUD map cols 19..31, rows 19..21 (x 152..255, y 152..175): above
#define EF_ROW        19                        // the HUD bar (rows 22-23), clear of the skill icons
#define EF_TW         13
#define EF_TH         3
#define EF_W          (EF_TW * 8)
#define EF_H          (EF_TH * 8)
#define EXPBAR_TILE0  (EXPFEED_TILE0 + EF_TW * EF_TH)   // the EXP bar's own tiles (up to 32)
_Static_assert(EXPBAR_TILE0 + 32 <= 900, "EXP tiles run into the loot feed's");
#define EF_LINES      2
#define EF_LINE_H     12
#define EF_LIFE       180                       // frames a line stays (3 s)
#define EF_MERGE      50                        // EXP again within this many frames adds up

// HUD palette bank 3 (tools/gen_art.py): 7 near-black, 6 near-white, 15 green
enum { C_OUT = 7, C_WHITE = 6, C_GREEN = 15 };

typedef struct { u32 n; u16 age; } Line;
static Line sL[EF_LINES];
static int sCount;
static bool sDirty, sMapped;
static u8 sPx[EF_H][EF_W];

static int StrW(const char *s, bool small)
{
    int w = 0;
    for (; *s; s++)
        w += (small ? gFontSmallAdvance : gFontAdvance)[Text_GlyphIndex((u8)*s)];
    return w;
}

// one pass of a string into a w x h buffer of palette indices (0 = clear): 0 = its 1 px dark outline, 1 = the fill
static void DrawPass(u8 *px, int w, int h, int x, int y, const char *s, u8 fill, bool small, int pass)
{
    const u8 *font = small ? gFontSmallRows : gFontRows;
    const u8 *adv = small ? gFontSmallAdvance : gFontAdvance;
    int ch = small ? FONT_SMALL_CELL_H : FONT_CELL_H;
    int cx = x;
    for (const char *p = s; *p; p++) {
        int g = Text_GlyphIndex((u8)*p);
        const u8 *rows = &font[g * ch];
        for (int r = 0; r < ch; r++)
            for (int b = 0; b < 8; b++) {
                if (!((rows[r] << b) & 0x80))
                    continue;
                if (pass == 0) {
                    for (int oy = -1; oy <= 1; oy++)
                        for (int ox = -1; ox <= 1; ox++) {
                            int X = cx + b + ox, Y = y + r + oy;
                            if (X >= 0 && X < w && Y >= 0 && Y < h && px[Y * w + X] != fill)
                                px[Y * w + X] = C_OUT;
                        }
                } else {
                    int X = cx + b, Y = y + r;
                    if (X >= 0 && X < w && Y >= 0 && Y < h)
                        px[Y * w + X] = fill;
                }
            }
        cx += adv[g];
    }
}

static void DrawStr(u8 *px, int w, int h, int x, int y, const char *s, u8 fill, bool small)
{
    DrawPass(px, w, h, x, y, s, fill, small, 0);
    DrawPass(px, w, h, x, y, s, fill, small, 1);
}

// a w x h palette-index buffer (w, h multiples of 8) -> 4bpp tiles at tile t0, row-major tiles
static void Upload(const u8 *px, int w, int h, int t0)
{
    u16 *dst = (u16 *)((u8 *)bgGetGfxPtr(gBg[BG_HUD]) + t0 * 32);
    for (int ty = 0; ty < h / 8; ty++)
        for (int tx = 0; tx < w / 8; tx++)
            for (int r = 0; r < 8; r++)
                for (int q = 0; q < 2; q++) {
                    const u8 *s = &px[(ty * 8 + r) * w + tx * 8 + q * 4];
                    *dst++ = (u16)(s[0] | (s[1] << 4) | (s[2] << 8) | (s[3] << 12));
                }
}

static void Commas(char *b, int n, u32 v)
{
    char t[16];
    int k = snprintf(t, sizeof t, "%lu", (unsigned long)v), o = 0;
    for (int i = 0; i < k && o < n - 1; i++) {
        if (i && (k - i) % 3 == 0 && o < n - 1)
            b[o++] = ',';
        b[o++] = t[i];
    }
    b[o] = 0;
}

// ------------------------------------------------------------------ the bar's numbers

void ExpFeed_ExpBar(int x0, int y, int tiles, u32 exp, u32 next)
{
    if (tiles > 32)
        tiles = 32;
    static u8 px[8 * 32 * 8];
    int w = tiles * 8;
    u16 *map = bgGetMapPtr(gBg[BG_HUD]);
    int fill = next ? (int)((u64)(exp < next ? exp : next) * (u32)w / next) : 0;
    if (exp && !fill)
        fill = 1;
    for (int r = 0; r < 8; r++)                     // the HP / MP bars' box: 6 px of fill
        for (int c = 0; c < w; c++)
            px[r * w + c] = r == 0 || r == 7 ? 1 : c < fill ? (r == 1 ? 12 : 13) : 14;
    char a[16], b[16], s[48];
    Commas(a, sizeof a, exp);
    Commas(b, sizeof b, next);
    u32 pm = next ? (u32)((u64)exp * 1000 / next) : 0;
    snprintf(s, sizeof s, "%s / %s  %lu.%lu%%", a, b, (unsigned long)(pm / 10), (unsigned long)(pm % 10));
    if (StrW(s, true) > w - 4)
        snprintf(s, sizeof s, "%lu.%lu%%", (unsigned long)(pm / 10), (unsigned long)(pm % 10));
    DrawPass(px, w, 8, (w - StrW(s, true)) / 2, 1, s, C_WHITE, true, 1);
    Upload(px, w, 8, EXPBAR_TILE0);
    for (int i = 0; i < tiles; i++)
        map[y * 32 + x0 + i] = (u16)((EXPBAR_TILE0 + i) | (HUD_PAL << 12));
}

// the HP / MP bar with its numbers: the same box as SetBar's, 6 px of fill (a bright top line, a dark
// body), so the plain white digits read and the fill still shows between them. Too wide: no commas, then the value alone.
void ExpFeed_StatBar(int x0, int y, int tiles, int tile0, s32 value, s32 max, bool mp, bool alarm)
{
    static u8 px[8 * 8 * 8];                        // up to 8 tiles
    if (tiles > 8)
        tiles = 8;
    int w = tiles * 8;
    if (value < 0)
        value = 0;
    int fill = max > 0 ? (int)((s64)(value < max ? value : max) * w / max) : 0;
    if (value && !fill)
        fill = 1;
    u8 hi = mp ? 10 : alarm ? C_WHITE : 8, lo = mp ? 11 : alarm ? 8 : 9;
    for (int r = 0; r < 8; r++)                     // (alarm: the empty part is edged in bright red)
        for (int c = 0; c < w; c++)
            px[r * w + c] = r == 0 || r == 7 ? 1 : c < fill ? (r == 1 ? hi : lo) :
                            alarm && (r == 1 || r == 6 || c == w - 1) ? 8 : 14;
    char a[16], b[16], s[40];
    Commas(a, sizeof a, (u32)value);
    Commas(b, sizeof b, (u32)(max > 0 ? max : 0));
    if (mp) {
        snprintf(s, sizeof s, "%s", a);
        if (StrW(s, true) > w - 2)
            snprintf(s, sizeof s, "%ld", (long)value);
    } else {
        snprintf(s, sizeof s, "%s / %s", a, b);
        if (StrW(s, true) > w - 2)
            snprintf(s, sizeof s, "%ld / %ld", (long)value, (long)max);
        if (StrW(s, true) > w - 2)
            snprintf(s, sizeof s, "%s", a);
    }
    DrawPass(px, w, 8, (w - StrW(s, true) + 1) / 2, 1, s, C_WHITE, true, 1);
    Upload(px, w, 8, tile0);
    u16 *map = bgGetMapPtr(gBg[BG_HUD]);
    for (int i = 0; i < tiles; i++)
        map[y * 32 + x0 + i] = (u16)((tile0 + i) | (HUD_PAL << 12));
}

// ------------------------------------------------------------------ "+X EXP"

static void MapRegion(bool on)
{
    u16 *map = bgGetMapPtr(gBg[BG_HUD]);
    for (int y = 0; y < EF_TH; y++)
        for (int x = 0; x < EF_TW; x++)
            map[(EF_ROW + y) * 32 + EF_COL + x] = on ? (u16)((EXPFEED_TILE0 + y * EF_TW + x) | (HUD_PAL << 12)) : 0;
    sMapped = on;
}

void ExpFeed_Init(void)
{
    sCount = 0;
    sDirty = true;
    sMapped = false;
}

void ExpFeed_Gain(u32 exp)
{
    if (!exp)
        return;
    if (sCount && sL[sCount - 1].age < EF_MERGE) {     // kills in a row: one line that counts up
        sL[sCount - 1].n += exp;
        sL[sCount - 1].age = 0;
    } else {
        if (sCount == EF_LINES) {
            memmove(&sL[0], &sL[1], sizeof sL[0] * (EF_LINES - 1));
            sCount--;
        }
        sL[sCount++] = (Line){ exp, 0 };
    }
    sDirty = true;
}

static void Redraw(void)
{
    memset(sPx, 0, sizeof sPx);
    int y = EF_H - 1 - sCount * EF_LINE_H;             // newest at the bottom, against the HUD bar
    for (int i = 0; i < sCount; i++, y += EF_LINE_H) {
        char n[16], b[24];
        Commas(n, sizeof n, sL[i].n);
        snprintf(b, sizeof b, "+%s EXP", n);
        DrawStr(&sPx[0][0], EF_W, EF_H, EF_W - 3 - StrW(b, false), y, b, C_GREEN, false);
    }
    Upload(&sPx[0][0], EF_W, EF_H, EXPFEED_TILE0);
}

void ExpFeed_Update(void)
{
    for (int i = 0; i < sCount; i++)
        if (++sL[i].age >= EF_LIFE) {
            memmove(&sL[i], &sL[i + 1], sizeof sL[0] * (sCount - i - 1));
            sCount--;
            i--;
            sDirty = true;
        }
    if (!sDirty)
        return;
    sDirty = false;
    if (!sCount) {
        if (sMapped)
            MapRegion(false);
        return;
    }
    Redraw();
    if (!sMapped)
        MapRegion(true);
}
