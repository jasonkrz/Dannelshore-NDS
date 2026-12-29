#include "text.h"
#include <stdlib.h>
#include <string.h>
#include "gen/assets.h"

#define COLS 32
#define ROWS 24
#define TILE_BYTES 32
#define TEXT_PAL      15    // ink on parchment (journal pages)
#define TEXT_PAL_DARK 14    // light text on the navy header ribbon (and other dark panels)

static u8 sInkTc;                   // Text_InkOverride: the ink taken (0 = none) and what it was
static u16 sInkWas[2];

void Text_InkOverride(u8 tc, u16 color)
{
    if (!tc || tc > 15)
        return;
    if (sInkTc != tc) {
        Text_InkRestore();
        sInkWas[0] = BG_PALETTE_SUB[TEXT_PAL * 16 + tc];
        sInkWas[1] = BG_PALETTE_SUB[TEXT_PAL_DARK * 16 + tc];
        sInkTc = tc;
    }
    BG_PALETTE_SUB[TEXT_PAL * 16 + tc] = color;
    BG_PALETTE_SUB[TEXT_PAL_DARK * 16 + tc] = color;
}

void Text_InkRestore(void)
{
    if (!sInkTc)
        return;
    BG_PALETTE_SUB[TEXT_PAL * 16 + sInkTc] = sInkWas[0];
    BG_PALETTE_SUB[TEXT_PAL_DARK * 16 + sInkTc] = sInkWas[1];
    sInkTc = 0;
}

static u8 sCanvas[ROWS * COLS * TILE_BYTES] ALIGN(32);  // 24 KB (cache-line aligned: rows flush on their own)
static u32 sDirtyRows;                                    // bit per tile row
static u16 *sTilesVram, *sMap;

// Same colour roles in both palettes (enum TextColor), tuned for the background.
static const u16 sPalInk[16] = {
    0, RGB15(8, 5, 3), RGB15(28, 25, 19), RGB15(19, 10, 2), RGB15(5, 14, 6), RGB15(21, 5, 4),
    RGB15(16, 12, 8), RGB15(5, 10, 20), RGB15(24, 27, 18), RGB15(28, 25, 19), RGB15(20, 14, 9),
    RGB15(5, 16, 6), RGB15(4, 11, 24), RGB15(16, 6, 21), RGB15(24, 12, 0), RGB15(27, 23, 17),
};
static const u16 sPalDark[16] = {
    0, RGB15(30, 30, 29), RGB15(2, 2, 3), RGB15(29, 23, 11), RGB15(15, 27, 16), RGB15(30, 12, 11),
    RGB15(19, 20, 24), RGB15(16, 24, 31), RGB15(5, 14, 9), RGB15(6, 7, 11), RGB15(2, 3, 5),
    RGB15(13, 28, 13), RGB15(11, 20, 31), RGB15(23, 13, 31), RGB15(31, 19, 6), RGB15(4, 5, 9),
};

// Dialogue bubble: white bubble, black ink. Swapped into the ink palette while
// the talk page is open; same colour roles, so every page's drawing code works unchanged.
static const u16 sPalBubble[16] = {
    0, RGB15(3, 3, 5), RGB15(24, 24, 26), RGB15(19, 11, 0), RGB15(3, 15, 5), RGB15(22, 4, 3),
    RGB15(13, 13, 15), RGB15(3, 9, 25), RGB15(26, 27, 29), RGB15(31, 31, 31), RGB15(5, 5, 8),
    RGB15(5, 16, 6), RGB15(4, 11, 24), RGB15(16, 6, 21), RGB15(24, 12, 0), RGB15(31, 29, 17),
};

void Text_SetBubble(bool on)
{
    const u16 *p = on ? sPalBubble : sPalInk;
    for (int i = 0; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = p[i];
}

// NPC shop: ink on cream price tags over wood (TEXT_PAL), and light text on wood for the
// shopkeeper strip / counter bar (TEXT_PAL_WOOD, borrowing icon bank 13: the shop page draws no icons;
// every page switch resets the icon slots, which reload their palettes).
static const u16 sPalShop[16] = {
    0, RGB15(8, 5, 3), RGB15(29, 27, 21), RGB15(19, 10, 2), RGB15(5, 14, 6), RGB15(21, 5, 4),
    RGB15(13, 9, 5), RGB15(5, 10, 20), RGB15(19, 25, 31), RGB15(30, 28, 22), RGB15(9, 5, 2),
    RGB15(5, 16, 6), RGB15(4, 11, 24), RGB15(16, 6, 21), RGB15(24, 12, 0), RGB15(17, 10, 5),
};
static const u16 sPalWood[16] = {
    0, RGB15(31, 29, 22), RGB15(4, 2, 1), RGB15(31, 24, 8), RGB15(14, 28, 12), RGB15(31, 12, 10),
    RGB15(22, 18, 13), RGB15(16, 24, 31), RGB15(24, 17, 6), RGB15(13, 8, 4), RGB15(5, 3, 1),
    RGB15(14, 28, 12), RGB15(14, 22, 31), RGB15(25, 15, 31), RGB15(31, 20, 6), RGB15(17, 10, 5),
};

// The carnival conjurer's Grist shop: the same slots,
// re-coloured: lavender cards with plum ink over midnight velvet (TC_CELL), lilac selection; the strip / bar rows
// get pale text on velvet, gold trim and stars.
static const u16 sPalMystic[16] = {
    0, RGB15(7, 3, 11), RGB15(28, 26, 31), RGB15(19, 9, 3), RGB15(4, 14, 7), RGB15(21, 4, 6),
    RGB15(12, 8, 17), RGB15(6, 8, 22), RGB15(24, 19, 31), RGB15(28, 26, 31), RGB15(5, 2, 10),
    RGB15(5, 16, 6), RGB15(4, 11, 24), RGB15(16, 6, 21), RGB15(24, 12, 0), RGB15(7, 3, 14),
};
static const u16 sPalVelvet[16] = {
    0, RGB15(31, 30, 31), RGB15(2, 1, 5), RGB15(31, 25, 9), RGB15(14, 28, 12), RGB15(31, 12, 10),
    RGB15(21, 17, 27), RGB15(16, 24, 31), RGB15(17, 9, 25), RGB15(12, 6, 21), RGB15(3, 1, 8),
    RGB15(14, 28, 12), RGB15(14, 22, 31), RGB15(25, 15, 31), RGB15(31, 20, 6), RGB15(7, 3, 14),
};

// Bulletin board: ink on parchment notices pinned to cork. TC_CELL cork, TC_CHIP_OFF parchment, TC_CHIP_ON
// a picked notice, TC_CHIP_EDGE the notices' shadow, TC_LEGEND the board's dark frame, TC_RED pins and stamps.
static const u16 sPalBoard[16] = {
    0, RGB15(8, 5, 3), RGB15(29, 27, 21), RGB15(17, 8, 2), RGB15(4, 14, 5), RGB15(24, 4, 4),
    RGB15(14, 10, 6), RGB15(5, 10, 20), RGB15(31, 31, 25), RGB15(29, 26, 18), RGB15(12, 8, 4),
    RGB15(5, 16, 6), RGB15(4, 11, 24), RGB15(16, 6, 21), RGB15(8, 4, 2), RGB15(21, 14, 7),
};

// The gravestone (death.c), over its MapleStory backdrop (ui_backdrops.py bd_grave): TC_WHITE the cut
// letters' moonlit faces, TC_SHADOW the black of the cut under them (Text_Draw's shadow pass), TC_RED a red-stained cut,
// TC_BLUE the ghost line's spectral cyan, TC_GOLD the signboard's white lettering (MapleStory's signboards).
static const u16 sPalGrave[16] = {
    0, RGB15(19, 22, 17), RGB15(1, 2, 1), RGB15(31, 30, 24), RGB15(7, 15, 5), RGB15(24, 6, 5),
    RGB15(6, 6, 8), RGB15(24, 31, 31), RGB15(7, 13, 17), RGB15(16, 16, 18), RGB15(12, 12, 14),
    RGB15(9, 14, 6), RGB15(21, 21, 23), RGB15(15, 9, 4), RGB15(7, 4, 2), RGB15(3, 4, 9),
};

void Text_SetGraveLook(void)
{
    for (int i = 0; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = sPalGrave[i];
}

// the camp's character select: warm text on
// charcoal cards, ember-gold trim; slots 11-14 are the night and the firelight's three steps (TEXT_CAMP_*), 15 the
// room's dark. Undo: Text_SetBubble(false).
static const u16 sPalCamp[16] = {
    0, RGB15(30, 28, 24), RGB15(1, 1, 1), RGB15(31, 21, 8), RGB15(13, 27, 11), RGB15(31, 9, 7),
    RGB15(15, 13, 12), RGB15(16, 22, 31), RGB15(10, 6, 3), RGB15(4, 4, 5), RGB15(9, 8, 8),
    RGB15(2, 2, 3), RGB15(5, 3, 2), RGB15(9, 4, 1), RGB15(15, 6, 1), RGB15(3, 3, 4),
};

void Text_SetCampLook(void)
{
    for (int i = 0; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = sPalCamp[i];
}

// the skill web: light text over the night sky, with two quiet blues for its lines (TEXT_SKY_FAINT / MID)
// and a dull gold (TC_LEGEND) for the lines between nodes you have. Undo: Text_SetBubble(false).
static const u16 sPalSky[16] = {
    0, RGB15(30, 30, 29), RGB15(1, 1, 3), RGB15(31, 25, 12), RGB15(13, 27, 15), RGB15(30, 12, 11),
    RGB15(16, 18, 23), RGB15(16, 24, 31), RGB15(4, 12, 10), RGB15(5, 6, 11), RGB15(9, 11, 18),
    RGB15(5, 7, 13), RGB15(10, 13, 20), RGB15(23, 13, 31), RGB15(19, 13, 5), RGB15(2, 3, 7),
};

// Brannoc's reforge counter (ui_reforge.c): warm text on dark leather, iron plates, ember light. TC_BLUE the
// ember orange, TC_CHIP_ON the ember's glow, TC_CHIP_OFF / _EDGE iron, TC_CELL leather. Undo: Text_SetShop(false).
static const u16 sPalSmith[16] = {
    0, RGB15(31, 29, 25), RGB15(2, 1, 1), RGB15(31, 24, 8), RGB15(14, 27, 11), RGB15(31, 11, 7),
    RGB15(19, 16, 14), RGB15(31, 15, 3), RGB15(13, 5, 2), RGB15(7, 6, 7), RGB15(14, 13, 14),
    RGB15(14, 27, 11), RGB15(13, 20, 31), RGB15(24, 14, 31), RGB15(31, 19, 5), RGB15(5, 3, 2),
};

// the post counter and the stall's drawer (ui_mail.c, ui_market.c; colours by use: ui_parts.h): ivory and
// brass on dark wood, ink on paper, red wax. Undo: Text_SetShop(false).
static const u16 sPalPost[16] = {
    0, RGB15(31, 29, 24), RGB15(6, 3, 2), RGB15(31, 24, 9), RGB15(9, 17, 5), RGB15(29, 9, 6),
    RGB15(16, 12, 9), RGB15(24, 4, 4), RGB15(18, 12, 4), RGB15(14, 8, 4), RGB15(25, 19, 12),
    RGB15(30, 26, 18), RGB15(8, 14, 26), RGB15(18, 9, 25), RGB15(29, 15, 3), RGB15(7, 4, 2),
};

void Text_SetPostLook(void)
{
    for (int i = 0; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = sPalPost[i];
}

void Text_SetSmithLook(void)
{
    for (int i = 0; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = sPalSmith[i];
}

void Text_SmithHeat(int pct)                        // the ember glow flares (the hammer's blow), 0 = as it was
{
    BG_PALETTE_SUB[TEXT_PAL * 16 + TC_CHIP_ON] = RGB15(13 + 14 * pct / 100, 5 + 9 * pct / 100, 2 + 2 * pct / 100);
}

void Text_SetSkyLook(void)
{
    for (int i = 0; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = sPalSky[i];
}

void Text_SetBoardLook(void)
{
    for (int i = 0; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = sPalBoard[i];
}

void Text_SetShopLook(bool on, bool mystic)
{
    for (int i = 0; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = !on ? sPalInk[i] : mystic ? sPalMystic[i] : sPalShop[i];
    if (on)
        for (int i = 0; i < 16; i++)
            BG_PALETTE_SUB[TEXT_PAL_WOOD * 16 + i] = mystic ? sPalVelvet[i] : sPalWood[i];
}

void Text_SetShop(bool on) { Text_SetShopLook(on, false); }

void Text_SetWoodPal(const u16 *pal)
{
    for (int i = 1; i < 16; i++)
        BG_PALETTE_SUB[TEXT_PAL_WOOD * 16 + i] = pal[i];
}

void Text_SetRowsWood(int row0, int row1)
{
    for (int r = row0; r < row1 && r < ROWS; r++)
        for (int c = 0; c < COLS; c++)
            sMap[r * COLS + c] = (r * COLS + c) | (TEXT_PAL_WOOD << 12);
}

void Text_SetPostRows(int row0, int row1)           // those rows in the post counter's colours
{
    Text_SetWoodPal(sPalPost);
    Text_SetRowsWood(row0, row1);
}

void Text_SetRowsDark(int row0, int row1, bool dark)
{
    for (int r = row0; r < row1 && r < ROWS; r++)
        for (int c = 0; c < COLS; c++)
            sMap[r * COLS + c] = (r * COLS + c) | ((dark ? TEXT_PAL_DARK : TEXT_PAL) << 12);
}

void Text_SetRectDark(int tx, int ty, int tw, int th, bool dark)
{
    for (int r = ty; r < ty + th && r < ROWS; r++)
        for (int c = tx; c < tx + tw && c < COLS; c++)
            if (r >= 0 && c >= 0)
                sMap[r * COLS + c] = (r * COLS + c) | ((dark ? TEXT_PAL_DARK : TEXT_PAL) << 12);
}

void Text_Init(int bgLayer, int mapBase, int tileBase)
{
    int bg = bgInitSub(bgLayer, BgType_Text4bpp, BgSize_T_256x256, mapBase, tileBase);
    bgSetPriority(bg, 1);           // UI panels prio 2 below, sprites (prio 0/1) above
    sTilesVram = bgGetGfxPtr(bg);
    sMap = bgGetMapPtr(bg);
    Text_SetRowsDark(0, ROWS, false);
    for (int i = 0; i < 16; i++) {
        BG_PALETTE_SUB[TEXT_PAL * 16 + i] = sPalInk[i];
        BG_PALETTE_SUB[TEXT_PAL_DARK * 16 + i] = sPalDark[i];
    }
    Text_Clear();
}

static void MarqueeTick(void);

void Text_Flush(void)
{
    MarqueeTick();
    if (!sDirtyRows)
        return;
    // Flush only the rows going out (1 KB each): flushing the whole 24 KB canvas for one changed row (a toast, a
    // marquee step) cleaned and evicted 768 cache lines in the vblank window (perf).
    for (int r = 0; r < ROWS; r++)
        if (sDirtyRows & BIT(r)) {
            DC_FlushRange(&sCanvas[r * COLS * TILE_BYTES], COLS * TILE_BYTES);
            dmaCopy(&sCanvas[r * COLS * TILE_BYTES], (u8 *)sTilesVram + r * COLS * TILE_BYTES, COLS * TILE_BYTES);
        }
    sDirtyRows = 0;
}

static s16 sClipT = 0, sClipB = 192;                     // Text_ClipRows
static bool sFlat;                                       // Text_SetFlat: no drop shadow (ink on paper)
void Text_ClipRows(int y0, int y1) { sClipT = (s16)y0; sClipB = (s16)y1; }
void Text_SetFlat(bool on) { sFlat = on; }
static bool sPaper;
void Text_SetPaper(bool on) { sPaper = sFlat = on; }
static s16 sClipL = 0, sClipR = 256;                     // Text_DrawFit: x clip while drawing a marquee

static inline void Plot(int x, int y, u8 c)
{
    if ((unsigned)x >= 256 || (unsigned)y >= 192 || x < sClipL || x >= sClipR)
        return;
    u8 *b = &sCanvas[((y >> 3) * COLS + (x >> 3)) * TILE_BYTES + (y & 7) * 4 + ((x & 7) >> 1)];
    *b = (x & 1) ? (*b & 0x0F) | (c << 4) : (*b & 0xF0) | c;
}

static void MarkDirty(int y, int h);
void Text_Blit(int x, int y, int w, int h, const u8 *px)
{
    int r1 = y + h > sClipB ? sClipB - y : h;
    for (int r = y < sClipT ? sClipT - y : 0; r < r1; r++)
        for (int c = 0; c < w; c++) {
            u8 v = px[r * (w >> 1) + (c >> 1)];
            v = c & 1 ? v >> 4 : v & 15;
            if (v)
                Plot(x + c, y + r, v);
        }
    MarkDirty(y, h);
}

// the colour under a pixel (0 = clear; out of the canvas: 0), for things drawn over art and taken off again
u8 Text_Peek(int x, int y)
{
    if ((unsigned)x >= 256 || (unsigned)y >= 192)
        return 0;
    u8 b = sCanvas[((y >> 3) * COLS + (x >> 3)) * TILE_BYTES + (y & 7) * 4 + ((x & 7) >> 1)];
    return (x & 1) ? b >> 4 : b & 15;
}

u32 gTextDraws;

static void MarkDirty(int y, int h)
{
    if (h <= 0) return;
    gTextDraws++;
    int r0 = y < 0 ? 0 : y >> 3, r1 = (y + h - 1) >> 3;
    if (r1 >= ROWS) r1 = ROWS - 1;
    for (int r = r0; r <= r1; r++)
        sDirtyRows |= BIT(r);
}

// The font in use: the main one (monogram) or the small one (tools/small_font.py), Text_SetSmall.
static const u8 *sRows = gFontRows, *sAdv = gFontAdvance;
static int sCellH = FONT_CELL_H, sLineH = TEXT_LINE_H;
static bool sSmall;

bool Text_IsSmall(void) { return sSmall; }

void Text_SetSmall(bool on)
{
    sSmall = on;
    sRows = on ? gFontSmallRows : gFontRows;
    sAdv = on ? gFontSmallAdvance : gFontAdvance;
    sCellH = on ? FONT_SMALL_CELL_H : FONT_CELL_H;
    sLineH = on ? TEXT_SMALL_LINE_H : TEXT_LINE_H;
}

int Text_LineH(void) { return sLineH; }

static int GlyphIndex(u8 ch)
{
    if (ch >= FONT_FIRST && ch <= FONT_LAST)
        return ch - FONT_FIRST;
    if (ch >= FONT_EXTRA_FIRST && ch - FONT_EXTRA_FIRST + (FONT_LAST - FONT_FIRST + 1) < FONT_GLYPHS)
        return (FONT_LAST - FONT_FIRST + 1) + (ch - FONT_EXTRA_FIRST);
    return '?' - FONT_FIRST;
}

int Text_GlyphIndex(u8 ch) { return GlyphIndex(ch); }

// ITCM, ARM, O2: the world map redraws its dots, labels and buttons on every drag frame
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void DrawGlyph(int x, int y, int g, u8 c)
{
    static const u8 kInk[16] = { TC_CLEAR, TC_SHADOW, TC_SHADOW, TC_CHIP_OFF, TC_GREEN, TC_RED, TC_MUTED, TC_RARE, TC_CHIP_ON, TC_CHIP_OFF,
                                 TC_CHIP_EDGE, TC_GREEN, TC_RARE, TC_EPIC, TC_LEGEND, TC_CELL };
    if (sPaper)
        c = kInk[c & 15];
    if (x + 8 <= sClipL || x >= sClipR || x + 8 <= 0 || x >= 256 || y + sCellH <= 0 || y >= 192)
        return;                         // (perf) nothing of it lands: a marquee's text past its clip
    const u8 *rows = &sRows[g * sCellH];
    int r0 = y < sClipT ? sClipT - y : 0, r1 = y + sCellH > sClipB ? sClipB - y : sCellH;
    for (int r = r0; r < r1; r++) {
        u8 bits = rows[r];
        for (int b = 0; bits; b++, bits <<= 1)
            if (bits & 0x80)
                Plot(x + b, y + r, c);
    }
}

// ------------------------------------------------------------------ item links
#define MAX_LINKS 8
static struct { s16 x, y, w; u16 item; } sLinks[MAX_LINKS];
static u8 sLinkCount;
static bool sLinkRec;

void Text_LinksBegin(void) { sLinkCount = 0; sLinkRec = true; }
void Text_LinksEnd(void) { sLinkRec = false; }
void Text_LinksResume(void) { sLinkRec = true; }

u16 Text_LinkAt(int x, int y)
{
    for (int i = 0; i < sLinkCount; i++)
        if (x >= sLinks[i].x - 2 && x < sLinks[i].x + sLinks[i].w + 2 && y >= sLinks[i].y - 2 && y < sLinks[i].y + sCellH + 2)
            return sLinks[i].item;
    return ITEM_NONE;
}

// s points at TEXT_LINK: the linked item (ITEM_NONE if the code is cut off / out of range)
static u16 LinkItem(const char *s)
{
    if (!s[1] || !s[2])
        return ITEM_NONE;
    u32 i = (u32)((u8)s[1] - 1) * 255 + ((u8)s[2] - 1);
    return i < ITEM_COUNT ? (u16)i : ITEM_NONE;
}

static int PlainWidth(const char *s)
{
    int w = 0;
    for (; *s && *s != '\n'; s++)
        w += sAdv[GlyphIndex((u8)*s)];
    return w;
}

int Text_Width(const char *s)
{
    int w = 0;
    for (; *s && *s != '\n'; s++) {
        if ((u8)*s == TEXT_LINK) {
            u16 it = LinkItem(s);
            if (it != ITEM_NONE)
                w += PlainWidth(gItems[it].name);
            s += s[1] && s[2] ? 2 : (s[1] ? 1 : 0);
            continue;
        }
        w += sAdv[GlyphIndex((u8)*s)];
    }
    return w;
}

static int DrawPlain(int x, int y, const char *s, u8 color, bool shadow)
{
    for (; *s && *s != '\n'; s++) {
        int g = GlyphIndex((u8)*s);
        DrawGlyph(x + shadow, y + shadow, g, shadow ? TC_SHADOW : color);
        x += sAdv[g];
    }
    return x;
}

// the reveal window (text.h Text_RevealBegin): units counted across draws, only [from, to) drawn
static bool sRev;
static int sRevFrom, sRevTo, sRevN;
static char sRevCap[TEXT_REVEAL_MAX];
static const u8 *sRevStep;          // each unit's fade step (TEXT_FADE_*), NULL = all whole

// a glyph's lit pixels on one half of a checkerboard only (parity 0 / 1): the half-way steps of the fade
static void DrawGlyphHalf(int x, int y, int g, u8 c)
{
    const u8 *rows = &sRows[g * sCellH];
    for (int r = 0; r < sCellH; r++) {
        u8 bits = rows[r];
        for (int b = 0; bits; b++, bits <<= 1)
            if ((bits & 0x80) && !((x + b + y + r) & 1))
                Plot(x + b, y + r, c);
    }
}

void Text_RevealSteps(const u8 *steps) { sRevStep = steps; }

void Text_RevealBegin(int from, int to)
{
    sRev = true;
    sRevFrom = from;
    sRevTo = to;
    sRevN = 0;
}

int Text_RevealEnd(void)
{
    sRev = false;
    sRevStep = NULL;
    return sRevN;
}

const char *Text_RevealUnits(void) { return sRevCap; }

int Text_Draw(int x, int y, const char *s, u8 color)
{
    int x0 = x, u = 0;
    for (int pass = sFlat ? 1 : 0; pass < 2; pass++) {   // shadow pass first, then the ink
        bool shadow = pass == 0;
        x = x0;
        u = sRevN;
        for (const char *p = s; *p && *p != '\n'; p++, u++) {
            bool show = !sRev || (u >= sRevFrom && u < sRevTo);
            if ((u8)*p == TEXT_LINK) {
                u16 it = LinkItem(p);
                p += p[1] && p[2] ? 2 : (p[1] ? 1 : 0);
                if (it == ITEM_NONE)
                    continue;
                const char *nm = gItems[it].name;
                int w = PlainWidth(nm);
                if (sRev && !shadow && u < TEXT_REVEAL_MAX)
                    sRevCap[u] = nm[0];                  // (a link is one unit: it says its first letter)
                if (shadow) {                            // highlight behind, underline below
                    if (show)
                        Text_FillRect(x - 1, y + 2, w + 2, sCellH - 2, TC_CELL);
                    if (sLinkRec && sLinkCount < MAX_LINKS)
                        sLinks[sLinkCount++] = (typeof(sLinks[0])){ (s16)x, (s16)y, (s16)w, it };
                } else if (show) {
                    u8 c = sFlat ? TC_RARE : TC_BLUE;
                    if (sFlat && sLinkRec && sLinkCount < MAX_LINKS)
                        sLinks[sLinkCount++] = (typeof(sLinks[0])){ (s16)x, (s16)y, (s16)w, it };
                    Text_FillRect(x, y + sCellH - (sFlat && sSmall), w, 1, c);
                    DrawPlain(x, y, nm, c, false);
                }
                x += w;
                continue;
            }
            int g = GlyphIndex((u8)*p);
            if (sRev && !shadow && u < TEXT_REVEAL_MAX)
                sRevCap[u] = *p;
            // fading in: a muted half, the muted glyph, the ink over half of it, then whole (and its
            // shadow). Each step only adds or darkens pixels, so a step can be drawn over the one before.
            int st = show && sRev && sRevStep && u < TEXT_REVEAL_MAX ? sRevStep[u] : TEXT_FADE_WHOLE;
            if (!show)
                ;
            else if (st >= TEXT_FADE_WHOLE)
                DrawGlyph(x + shadow, y + shadow, g, shadow ? TC_SHADOW : color);
            else if (!shadow) {
                if (st == TEXT_FADE_HALF_MUTED)
                    DrawGlyphHalf(x, y, g, TC_MUTED);
                else
                    DrawGlyph(x, y, g, TC_MUTED);
                if (st == TEXT_FADE_HALF_INK)
                    DrawGlyphHalf(x, y, g, color);
            }
            x += sAdv[g];
        }
    }
    if (sRev) {                                          // a line ends in a space unit (words don't run together)
        if (u < TEXT_REVEAL_MAX)
            sRevCap[u] = ' ';
        sRevN = u + 1;
    }
    MarkDirty(y, sCellH + 1);
    return x;
}

// Rarity as a word next to its colour (QA: rarity colours sit close to the stat-meaning
// greens / blues, and colour alone isn't colour-blind safe).
const char *Text_RarityName(u8 rarity)
{
    static const char *const k[] = { NULL, "Uncommon", "Rare", "Epic", "Legendary" };
    return rarity < sizeof k / sizeof k[0] ? k[rarity] : NULL;
}

// Fill colour with a 1 px outline all round (stack counts over icons). Plain glyphs, no shadow or links.
void Text_DrawOutlinedRight(int rx, int y, const char *s, u8 fill, u8 outline)
{
    int x0 = rx - Text_Width(s);
    static const s8 d[8][2] = { {-1,-1}, {0,-1}, {1,-1}, {-1,0}, {1,0}, {-1,1}, {0,1}, {1,1} };
    for (int pass = 0; pass < 9; pass++) {
        int x = x0;
        for (const char *p = s; *p && *p != '\n'; p++) {
            int g = GlyphIndex((u8)*p);
            if (pass < 8)
                DrawGlyph(x + d[pass][0], y + d[pass][1], g, outline);
            else
                DrawGlyph(x, y, g, fill);
            x += sAdv[g];
        }
    }
    MarkDirty(y - 1, sCellH + 2);
}

// a block of tiles (pixels + which palette each uses), to put back exactly after a pop-up (UiTip).
// The map is VRAM: 16-bit reads and writes only.
void *Text_Snap(int tx, int ty, int tw, int th)
{
    u8 *s = malloc(tw * th * (TILE_BYTES + 2)), *p = s;
    if (!s)
        return NULL;
    for (int r = ty; r < ty + th; r++) {
        memcpy(p, &sCanvas[(r * COLS + tx) * TILE_BYTES], tw * TILE_BYTES);
        p += tw * TILE_BYTES;
        for (int c = 0; c < tw; c++, p += 2) {
            u16 m = sMap[r * COLS + tx + c];
            p[0] = (u8)m; p[1] = (u8)(m >> 8);
        }
    }
    return s;
}

void Text_Unsnap(void *snap, int tx, int ty, int tw, int th)
{
    const u8 *p = snap;
    if (!p)
        return;
    for (int r = ty; r < ty + th; r++) {
        memcpy(&sCanvas[(r * COLS + tx) * TILE_BYTES], p, tw * TILE_BYTES);
        p += tw * TILE_BYTES;
        for (int c = 0; c < tw; c++, p += 2)
            sMap[r * COLS + tx + c] = (u16)(p[0] | p[1] << 8);
    }
    MarkDirty(ty * 8, th * 8);
    free(snap);
}

// No drop shadow (a black glyph on a light tag: the shadow doubled a thin "!").
void Text_DrawPlainCentered(int cx, int y, const char *s, u8 color)
{
    DrawPlain(cx - Text_Width(s) / 2, y, s, color, false);
    MarkDirty(y, sCellH + 1);
}

void Text_DrawCentered(int cx, int y, const char *s, u8 color) { Text_Draw(cx - Text_Width(s) / 2, y, s, color); }
void Text_DrawRight(int rx, int y, const char *s, u8 color)    { Text_Draw(rx - Text_Width(s), y, s, color); }

// Word wrap: draws (or only measures) up to maxLines lines; *rest = where the text after them starts.
static int Wrap(int x, int y, int maxW, const char *s, u8 color, int maxLines, bool draw, bool dots, const char **rest)
{
    char line[64];
    int lines = 0;
    while (*s && lines < maxLines) {
        // take as many whole words as fit
        int n = 0, lastSpace = -1, w = 0;
        while (s[n] && s[n] != '\n' && n < (int)sizeof line - 3) {
            if ((u8)s[n] == TEXT_LINK && s[n + 1] && s[n + 2]) {     // an item link never splits
                u16 it = LinkItem(s + n);
                int gw = it != ITEM_NONE ? PlainWidth(gItems[it].name) : 0;
                if (w + gw > maxW && n > 0) break;
                w += gw;
                n += 3;
                continue;
            }
            int gw = sAdv[GlyphIndex((u8)s[n])];
            if (w + gw > maxW && n > 0) break;
            if (s[n] == ' ') lastSpace = n;
            w += gw;
            n++;
        }
        int take = (s[n] && s[n] != '\n' && lastSpace > 0) ? lastSpace : n;
        memcpy(line, s, take);
        line[take] = 0;
        if (dots && lines == maxLines - 1 && s[take] && s[take] != '\n' && take + 3 < (int)sizeof line) {
            while (take > 0 && Text_Width(line) + Text_Width("...") > maxW) {   // room for the dots
                take--;
                if (take >= 1 && (u8)line[take - 1] == TEXT_LINK) take -= 1;   // never cut inside a link code
                else if (take >= 2 && (u8)line[take - 2] == TEXT_LINK) take -= 2;
                line[take] = 0;
            }
            memcpy(line + take, "...", 4);
        }
        if (draw)
            Text_Draw(x, y + lines * sLineH, line, color);
        lines++;
        s += take;
        while (*s == ' ') s++;
        if (*s == '\n') s++;
    }
    if (rest)
        *rest = s;
    return lines;
}

int Text_DrawWrappedN(int x, int y, int maxW, const char *s, u8 color, int maxLines)
{
    return Wrap(x, y, maxW, s, color, maxLines, true, true, NULL);
}

const char *Text_DrawLines(int x, int y, int maxW, const char *s, u8 color, int lines)
{
    const char *rest = s;
    Wrap(x, y, maxW, s, color, lines, true, false, &rest);
    return rest;
}

int Text_DrawWrapped(int x, int y, int maxW, const char *s, u8 color)
{
    return Text_DrawWrappedN(x, y, maxW, s, color, 99);
}

const char *Text_WrapSkip(const char *s, int maxW, int lines)
{
    const char *rest = s;
    Wrap(0, 0, maxW, s, 0, lines, false, false, &rest);
    return rest;
}

static void MarqueeDrop(int x, int y, int w, int h);

ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) void Text_FillRect(int x, int y, int w, int h, u8 color)
{
    MarqueeDrop(x, y, w, h);
    if (x == 0 && w == 256 && !(y & 7) && !(h & 7) && y >= 0 && y + h <= 192) {   // whole tile rows: fast path
        memset(&sCanvas[(y >> 3) * COLS * TILE_BYTES], color * 0x11, (h >> 3) * COLS * TILE_BYTES);
        MarkDirty(y, h);
        return;
    }
    // Clip once, then per row: the ragged ends pixel by pixel, every whole 8 px tile between them as four
    // byte stores (it used to be a clipped read-modify-write per pixel: most of every panel, pill and bar).
    int x0 = x < sClipL ? sClipL : x, x1 = x + w > sClipR ? sClipR : x + w;
    int y0 = y < 0 ? 0 : y, y1 = y + h > 192 ? 192 : y + h;
    if (x0 < 0) x0 = 0;
    if (x1 > 256) x1 = 256;
    int a = (x0 + 7) & ~7, b = x1 & ~7;             // whole tiles span a..b
    u8 fill = (u8)((color & 15) * 0x11);
    for (int yy = y0; yy < y1; yy++) {
        if (a >= b) {
            for (int xx = x0; xx < x1; xx++)
                Plot(xx, yy, color);
            continue;
        }
        for (int xx = x0; xx < a; xx++)
            Plot(xx, yy, color);
        u8 *p = &sCanvas[((yy >> 3) * COLS + (a >> 3)) * TILE_BYTES + (yy & 7) * 4];
        for (int xx = a; xx < b; xx += 8, p += TILE_BYTES)
            p[0] = p[1] = p[2] = p[3] = fill;
        for (int xx = b; xx < x1; xx++)
            Plot(xx, yy, color);
    }
    MarkDirty(y, h);
}

// n pixels, in order (a later one over an earlier): what a one-pixel Text_FillRect each would draw,
// without a call apiece (the festive strand's pixels over the quest tracker, festive.c)
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) void Text_Plots(const u8 *xs, const u8 *ys, const u8 *cs, int n)
{
    if (n <= 0)
        return;
    int x0 = 255, x1 = 0, y0 = 191, y1 = 0;
    for (int i = 0; i < n; i++) {
        if (xs[i] < x0) x0 = xs[i];
        if (xs[i] > x1) x1 = xs[i];
        if (ys[i] < y0) y0 = ys[i];
        if (ys[i] > y1) y1 = ys[i];
    }
    MarqueeDrop(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    for (int i = 0; i < n; i++)
        Plot(xs[i], ys[i], cs[i]);
    MarkDirty(y0, y1 - y0 + 1);
}

void Text_Clear(void)
{
    MarqueeDrop(0, 0, 256, 192);
    memset(sCanvas, 0, sizeof(sCanvas));
    sDirtyRows = (1u << ROWS) - 1;
}

void Text_Pill(int x, int y, int w, int h, u8 fill, u8 edge)
{
    Text_FillRect(x + 1, y, w - 2, h, edge);
    Text_FillRect(x, y + 1, w, h - 2, edge);
    Text_FillRect(x + 2, y + 1, w - 4, h - 2, fill);
    Text_FillRect(x + 1, y + 2, w - 2, h - 4, fill);
}

void Text_PillBevel(int x, int y, int w, int h, u8 fill, u8 edge, u8 hi, u8 lo, u8 shadow)
{
    if (shadow != TEXT_NO_SHADOW) {
        Text_FillRect(x + 2, y + h, w - 2, 1, shadow);
        Text_FillRect(x + w, y + 2, 1, h - 2, shadow);
        Text_FillRect(x + w - 1, y + h - 1, 1, 1, shadow);
    }
    Text_Pill(x, y, w, h, fill, edge);
    Text_FillRect(x + 2, y + 1, w - 4, 1, hi);
    Text_FillRect(x + 2, y + h - 2, w - 4, 1, lo);
    Text_FillRect(x + w - 2, y + 2, 1, h - 4, lo);
}

void Text_Ring(int cx, int cy, int r, u8 color)
{
    int x = r, y = 0, err = 1 - r;          // midpoint circle
    while (x >= y) {
        static const s8 sx[8] = { 1, 1, -1, -1, 1, 1, -1, -1 }, sy[8] = { 1, -1, 1, -1, 1, -1, 1, -1 };
        for (int i = 0; i < 8; i++) {
            int px = i < 4 ? x : y, py = i < 4 ? y : x;
            Plot(cx + sx[i] * px, cy + sy[i] * py, color);
        }
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
    MarkDirty(cy - r, 2 * r + 1);
}

// (perf) ITCM / ARM, and straight runs for level and upright lines (the frames round every card and
// button: the hub's frames cost 4.5 ms a redraw pixel by pixel). Same pixels, same clipping as Plot.
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) void Text_Line(int x0, int y0, int x1, int y1, u8 color)
{
    if (y0 == y1) {
        int a = x0 < x1 ? x0 : x1, b = x0 < x1 ? x1 : x0;
        if ((unsigned)y0 < 192) {
            if (a < sClipL) a = sClipL;
            if (a < 0) a = 0;
            if (b > sClipR - 1) b = sClipR - 1;
            if (b > 255) b = 255;
            u8 *row = &sCanvas[(y0 >> 3) * COLS * TILE_BYTES + (y0 & 7) * 4];
            for (int x = a; x <= b; x++) {
                u8 *p = row + (x >> 3) * TILE_BYTES + ((x & 7) >> 1);
                *p = (x & 1) ? (*p & 0x0F) | (color << 4) : (*p & 0xF0) | color;
            }
        }
        MarkDirty(y0, 1);
        return;
    }
    if (x0 == x1) {
        int a = y0 < y1 ? y0 : y1, b = y0 < y1 ? y1 : y0;
        if ((unsigned)x0 < 256 && x0 >= sClipL && x0 < sClipR) {
            int ya = a < 0 ? 0 : a, yb = b > 191 ? 191 : b;
            for (int y = ya; y <= yb; y++) {
                u8 *p = &sCanvas[((y >> 3) * COLS + (x0 >> 3)) * TILE_BYTES + (y & 7) * 4 + ((x0 & 7) >> 1)];
                *p = (x0 & 1) ? (*p & 0x0F) | (color << 4) : (*p & 0xF0) | color;
            }
        }
        MarkDirty(a, b - a + 1);
        return;
    }
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, ymin = y0 < y1 ? y0 : y1;
    int h = (y0 < y1 ? y1 - y0 : y0 - y1) + 1;
    for (;;) {
        Plot(x0, y0, color);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    MarkDirty(ymin, h);
}

// a dotted line: every period-th pixel (the skill web's constellation strokes, ui_skills.c)
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) void Text_LineDotted(int x0, int y0, int x1, int y1, u8 color, int period)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, ymin = y0 < y1 ? y0 : y1;
    int h = (y0 < y1 ? y1 - y0 : y0 - y1) + 1;
    for (int k = 0;; k++) {
        if (k % period == 0)
            Plot(x0, y0, color);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    MarkDirty(ymin, h);
}

// ------------------------------------------------------------------ marquees
// Text too wide for its space is drawn clipped, then after a moment scrolls in place to its end, pauses,
// and starts over. The pixels behind it are kept (packed 4bpp), so it works on any background: pills,
// cards, selected rows. Clearing that area (FillRect / Pill / Clear) stops it; redrawing the same text at
// the same spot right after (page refreshes) keeps its place in the scroll.
#define MQ_MAX    12
#define MQ_W      232              // >= the widest scrolling line (toast chip 228)
#define MQ_H      (FONT_CELL_H + 1)
#define MQ_TEXT   112              // >= the longest scrolled text (chatter toasts 96+)
#define MQ_WAIT   60               // frames before it starts moving / at either end
#define MQ_STEP   3                // frames per pixel
#define MQ_POOL   6144             // bytes for what lies behind the scrolling lines (a 110 px line: 715)
#define MQ_GRACE  4                // frames a dropped marquee's state survives (redraw = same marquee)

typedef struct {
    bool live;
    s16 x, y, w;
    u8 color;
    bool small;                    // drawn in the small font (it scrolls in it too)
    u16 tick, offset, textW;
    u16 deadAt;                    // frame it was dropped (0 = live or empty)
    char text[MQ_TEXT];
    u8 *bg;                        // what lies behind it: (w * MQ_H + 1) / 2 bytes of sMqPool while live
} Marquee;
static Marquee sMq[MQ_MAX];
static u8 sMqPool[MQ_POOL];         // shared: was the widest line's 1.5 KB for each of the 12 (18 KB)
static u16 sFrame;

static inline u8 Peek(int x, int y)
{
    if ((unsigned)x >= 256 || (unsigned)y >= 192)
        return 0;
    u8 b = sCanvas[((y >> 3) * COLS + (x >> 3)) * TILE_BYTES + (y & 7) * 4 + ((x & 7) >> 1)];
    return (x & 1) ? b >> 4 : b & 15;
}

ITCM_CODE ARM_CODE static void MarqueeDrop(int x, int y, int w, int h)
{
    for (int i = 0; i < MQ_MAX; i++) {
        Marquee *m = &sMq[i];
        if (m->live && x < m->x + m->w && x + w > m->x && y < m->y + MQ_H && y + h > m->y) {
            m->live = false;
            m->deadAt = sFrame ? sFrame : 1;
        }
    }
}

// n bytes of the pool that no live marquee holds (first fit, behind one of them or at the start), NULL = none
static u8 *MarqueeRoom(int n)
{
    for (int c = -1; c < MQ_MAX; c++) {
        if (c >= 0 && !sMq[c].live)
            continue;
        u8 *p = c < 0 ? sMqPool : sMq[c].bg + (sMq[c].w * MQ_H + 1) / 2;
        bool ok = p + n <= sMqPool + MQ_POOL;
        for (int i = 0; ok && i < MQ_MAX; i++)
            ok = !sMq[i].live || p + n <= sMq[i].bg || p >= sMq[i].bg + (sMq[i].w * MQ_H + 1) / 2;
        if (ok)
            return p;
    }
    return NULL;
}

// The saved background of a marquee whose box starts on an even x, is an even width and lies wholly on the canvas
// (inside the clip): its packed nibble pairs are whole canvas bytes, so they copy a byte at a time
// (perf: a scrolling line restored ~2,100 pixels one Plot at a time every 3 frames, ~50k cycles).
static bool MarqueeBytewise(const Marquee *m)
{
    return !(m->x & 1) && !(m->w & 1) && m->x >= 0 && m->x >= sClipL && m->x + m->w <= 256 && m->x + m->w <= sClipR &&
           m->y >= 0 && m->y + MQ_H <= 192;
}

static inline u8 *CanvasByte(int x, int y)
{
    return &sCanvas[((y >> 3) * COLS + (x >> 3)) * TILE_BYTES + (y & 7) * 4 + ((x & 7) >> 1)];
}

static void MarqueeRender(Marquee *m)
{
    if (MarqueeBytewise(m)) {                          // background back
        const u8 *src = m->bg;
        for (int yy = 0; yy < MQ_H; yy++)
            for (int xx = 0; xx < m->w; xx += 2)
                *CanvasByte(m->x + xx, m->y + yy) = *src++;
    } else {
        for (int yy = 0; yy < MQ_H; yy++)
            for (int xx = 0; xx < m->w; xx++) {
                int k = yy * m->w + xx;
                u8 c = (k & 1) ? m->bg[k >> 1] >> 4 : m->bg[k >> 1] & 15;
                Plot(m->x + xx, m->y + yy, c);
            }
    }
    sClipL = m->x;
    sClipR = m->x + m->w;
    bool was = sSmall;
    Text_SetSmall(m->small);
    for (int pass = 0; pass < 2; pass++)
        DrawPlain(m->x - m->offset, m->y, m->text, m->color, pass == 0);
    Text_SetSmall(was);
    sClipL = 0;
    sClipR = 256;
    MarkDirty(m->y, MQ_H);
}

int Text_DrawEllipsis(int x, int y, int w, const char *s, u8 color)
{
    MarqueeDrop(x, y, w, 1);
    if (Text_Width(s) <= w)
        return Text_Draw(x, y, s, color);
    char b[96];
    int n = (int)strlen(s);
    if (n > (int)sizeof b - 4)
        n = (int)sizeof b - 4;
    while (n > 0) {                                     // whole glyphs + "..." in w
        memcpy(b, s, (size_t)n);
        while (n > 0 && b[n - 1] == ' ')
            n--;
        memcpy(b + n, "...", 4);
        if (Text_Width(b) <= w)
            return Text_Draw(x, y, b, color);
        n--;
    }
    return x;
}

const char *Text_CountTail(const char *s)
{
    const char *p = strrchr(s, ' '), *q;
    if (!p || p == s || p[1] < '0' || p[1] > '9')
        return NULL;
    for (q = p + 1; *q; q++)
        if (*q != '/' && (*q < '0' || *q > '9'))
            return NULL;
    return strchr(p, '/') ? p : NULL;
}

int Text_DrawGoal(int x, int y, int w, const char *s, u8 color)
{
    const char *tail = Text_Width(s) > w ? Text_CountTail(s) : NULL;
    char b[96];
    if (!tail || (size_t)(tail - s) >= sizeof b)
        return Text_DrawEllipsis(x, y, w, s, color);
    memcpy(b, s, (size_t)(tail - s));
    b[tail - s] = 0;
    return Text_Draw(Text_DrawEllipsis(x, y, w - Text_Width(tail), b, color), y, tail, color);
}

int Text_DrawFit(int x, int y, int w, const char *s, u8 color)
{
    int tw = Text_Width(s);
    if (tw > w && !sSmall && !strchr(s, TEXT_LINK)) {   // a few
        Text_SetSmall(true);                            // letters too long: whole and still in the small font
        bool fits = Text_Width(s) <= w;
        if (fits) {
            MarqueeDrop(x, y, w, 1);
            x = Text_Draw(x, y + 3, s, color);
        }
        Text_SetSmall(false);
        if (fits)
            return x;
    }
    if (tw <= w || w > MQ_W || w < 8 || strchr(s, TEXT_LINK)) {
        MarqueeDrop(x, y, w, 1);                        // fits: no marquee here any more
        if (tw <= w)
            return Text_Draw(x, y, s, color);
        sClipL = x; sClipR = x + w;                     // can't scroll this one: just clip it
        Text_Draw(x, y, s, color);
        sClipL = 0; sClipR = 256;
        return x + w;
    }
    MarqueeDrop(x, y, w, MQ_H);
    Marquee *m = NULL, *old = NULL;
    for (int i = 0; i < MQ_MAX; i++) {                  // same text just redrawn here: keep its place
        Marquee *q = &sMq[i];
        if (!q->live && q->deadAt && (u16)(sFrame - q->deadAt) <= MQ_GRACE && q->x == x && q->y == y &&
            q->w == w && !strncmp(q->text, s, MQ_TEXT - 1))
            old = q;
    }
    m = old;
    for (int i = 0; !m && i < MQ_MAX; i++)
        if (!sMq[i].live)
            m = &sMq[i];
    u8 *bg = m ? MarqueeRoom((w * MQ_H + 1) / 2) : NULL;
    if (!bg) {                                          // all busy: clip without scrolling
        sClipL = x; sClipR = x + w;
        Text_Draw(x, y, s, color);
        sClipL = 0; sClipR = 256;
        return x + w;
    }
    if (m != old) {
        m->tick = m->offset = 0;
        strncpy(m->text, s, MQ_TEXT - 1);
        m->text[MQ_TEXT - 1] = 0;
    }
    m->bg = bg;
    m->x = (s16)x; m->y = (s16)y; m->w = (s16)w;
    m->color = color;
    m->small = sSmall;
    m->textW = (u16)tw;
    if (MarqueeBytewise(m)) {                           // what's behind it now (whole bytes: see MarqueeBytewise)
        u8 *dst = m->bg;
        for (int yy = 0; yy < MQ_H; yy++)
            for (int xx = 0; xx < w; xx += 2)
                *dst++ = *CanvasByte(x + xx, y + yy);
    } else {
        for (int yy = 0; yy < MQ_H; yy++)
            for (int xx = 0; xx < w; xx++) {
                int k = yy * w + xx;
                u8 c = Peek(x + xx, y + yy);
                m->bg[k >> 1] = (k & 1) ? (m->bg[k >> 1] & 0x0F) | (c << 4) : (m->bg[k >> 1] & 0xF0) | c;
            }
    }
    m->live = true;
    m->deadAt = 0;
    MarqueeRender(m);
    return x + w;
}

int Text_FitFrames(int w, const char *s)
{
    int travel = Text_Width(s) - w + 2;
    return travel <= 2 ? 0 : MQ_WAIT + travel * MQ_STEP + MQ_WAIT;
}

static void MarqueeTick(void)
{
    sFrame++;
    for (int i = 0; i < MQ_MAX; i++) {
        Marquee *m = &sMq[i];
        if (!m->live)
            continue;
        int travel = m->textW - m->w + 2;               // px to bring its end into view
        int moveT = travel * MQ_STEP;
        int cycle = MQ_WAIT + moveT + MQ_WAIT;
        m->tick = (u16)((m->tick + 1) % cycle);
        int off = m->tick < MQ_WAIT ? 0 : m->tick < MQ_WAIT + moveT ? (m->tick - MQ_WAIT) / MQ_STEP : travel;
        if (off != m->offset) {
            m->offset = (u16)off;
            MarqueeRender(m);
        }
    }
}

void Text_SetInk(u8 col, u16 rgb) { BG_PALETTE_SUB[TEXT_PAL * 16 + col] = rgb; }
