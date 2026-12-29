#include "lootfeed.h"
#include <stdio.h>
#include <string.h>

#include "buffbar.h"
#include "gfx.h"
#include "text.h"
#include "gen/assets.h"

// region: HUD map cols 14..31, rows 3..7 (x 112..255, y 24..63): under the buff icons (y 4..20) and the boss bar
// (row 1), right of the minimap (cols 0..9). (rows 3..7, three lines: the quest feed sits under it,
// rows 8..10, questfeed.c)
#define LF_COL      14
#define LF_ROW      3
#define LF_TW       18
#define LF_TH       5
#define LF_W        (LF_TW * 8)
#define LF_H        (LF_TH * 8)
#define LOOTFEED_TILE0 900                     // HUD map entries reach tile 1023; the shared set ends at 559
_Static_assert(LOOTFEED_TILE0 + LF_TW * LF_TH <= 1024, "loot feed tiles past what a map entry can address");
#define LF_LINES    4
#define LF_LINE_H   12
#define LF_LIFE     180                        // frames a line stays (3 s)
#define LF_MERGE    50                         // the same thing again within this many frames adds up

// HUD palette bank 3 (tools/gen_art.py): 7 near-black, 6 near-white, 12 gold, 10 blue, 15 green, 4 amber
enum { C_OUT = 7, C_WHITE = 6, C_GOLD = 12, C_BLUE = 10, C_GREEN = 15, C_AMBER = 4 };
enum { K_MESO, K_GRIST, K_ITEM };

typedef struct { u8 kind, color; u16 item; u32 n; u16 age; u8 up; s16 lv; } Line;
static Line sL[LF_LINES];
static int sCount;
static bool sDirty, sMapped;
static s16 sIconL = 256, sIconY;                // the buff icons beside the lines (a boss fight), 256 = none
static u8 sPx[LF_H][LF_W];                     // palette indices, 0 = clear
static s32 sBoxL, sBoxB;                       // what the drawn lines cover (screen px), for LootFeed_Box

static void MapRegion(bool on)
{
    u16 *map = bgGetMapPtr(gBg[BG_HUD]);
    for (int y = 0; y < LF_TH; y++)
        for (int x = 0; x < LF_TW; x++)
            map[(LF_ROW + y) * 32 + LF_COL + x] = on ? (u16)((LOOTFEED_TILE0 + y * LF_TW + x) | (HUD_PAL << 12)) : 0;
    sMapped = on;
}

void LootFeed_Init(void)
{
    sCount = 0;
    sDirty = true;
    sMapped = false;
}

void LootFeed_Clear(void)
{
    sCount = 0;
    sDirty = true;
}

static void Push(u8 kind, u16 item, u32 n, u8 color)
{
    if (sCount && sL[sCount - 1].kind == kind && sL[sCount - 1].item == item && sL[sCount - 1].age < LF_MERGE) {
        sL[sCount - 1].n += n;                 // the same pickup again: one line that counts up
        sL[sCount - 1].age = 0;
        sDirty = true;
        return;
    }
    if (sCount == LF_LINES) {                  // full: the oldest goes
        memmove(&sL[0], &sL[1], sizeof sL[0] * (LF_LINES - 1));
        sCount--;
    }
    sL[sCount++] = (Line){ kind, color, item, n, 0, 0, 0 };
    sDirty = true;
}


void LootFeed_Meso(u32 amount)  { if (amount) Push(K_MESO, 0, amount, C_GOLD); }
void LootFeed_Grist(u32 amount) { if (amount) Push(K_GRIST, 0, amount, C_BLUE); }

void LootFeed_Item(u16 item, u16 count)
{
    if (item >= ITEM_COUNT || !count)
        return;
    u8 r = gItems[item].rarity;                // common white, uncommon green, rare blue, epic / legendary amber
    Push(K_ITEM, item, count, r == 0 ? C_WHITE : r == 1 ? C_GREEN : r == 2 ? C_BLUE : C_AMBER);
}

void LootFeed_Gear(u16 item, int arrows, int lv)
{
    int was = sCount && sL[sCount - 1].kind == K_ITEM && sL[sCount - 1].item == item ? sL[sCount - 1].up : 0;
    LootFeed_Item(item, 1);
    if (arrows > was) {
        sL[sCount - 1].up = (u8)arrows;
        sL[sCount - 1].lv = (s16)lv;
    }
}

// ------------------------------------------------------------------ drawing

static void Put(int x, int y, u8 c, bool over)
{
    if (x < 0 || x >= LF_W || y < 0 || y >= LF_H)
        return;
    if (over || !sPx[y][x])
        sPx[y][x] = c;
}

static int StrW(const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += gFontAdvance[Text_GlyphIndex((u8)*s)];
    return w;
}

static void DrawStr(int x, int y, const char *s, u8 fill)      // 1 px dark outline, like the area title
{
    for (int pass = 0; pass < 2; pass++) {
        int cx = x;
        for (const char *p = s; *p; p++) {
            int g = Text_GlyphIndex((u8)*p);
            const u8 *rows = &gFontRows[g * FONT_CELL_H];
            for (int r = 0; r < FONT_CELL_H; r++)
                for (int b = 0; b < 8; b++)
                    if ((rows[r] << b) & 0x80) {
                        if (pass == 0) {
                            for (int oy = -1; oy <= 1; oy++)
                                for (int ox = -1; ox <= 1; ox++)
                                    Put(cx + b + ox, y + r + oy, C_OUT, false);
                        } else {
                            Put(cx + b, y + r, fill, true);
                        }
                    }
            cx += gFontAdvance[g];
        }
    }
}

static void Trim(char *b, int maxW)             // too long: trim the end, keep "..."
{
    while (StrW(b) > maxW && strlen(b) > 4) {
        size_t n = strlen(b);
        memcpy(b + n - 4, "...", 4);
    }
}

#define LF_ROWS (LF_H / LF_LINE_H)

// the upgrade sign after a piece's name: one or two arrows up, then the item levels
static int SignW(const Line *l, char *b, size_t n)
{
    b[0] = 0;
    if (!l->up)
        return 0;
    if (l->lv)
        snprintf(b, n, "+%d", l->lv);
    return 3 + 8 * l->up + (l->lv ? 1 + StrW(b) : 0);
}

static void DrawSign(int x, int y, const Line *l, const char *b)
{
    static const u8 kUp[8] = { 0x08, 0x1C, 0x3E, 0x7F, 0x1C, 0x1C, 0x1C, 0x00 };
    x += 3;
    for (int a = 0; a < l->up; a++, x += 8)
        for (int pass = 0; pass < 2; pass++)
            for (int r = 0; r < 7; r++)
                for (int c = 0; c < 7; c++)
                    if (kUp[r] >> (6 - c) & 1) {
                        for (int k = 0; !pass && k < 9; k++)
                            Put(x + c + k % 3 - 1, y + 2 + r + k / 3 - 1, C_OUT, false);
                        if (pass)
                            Put(x + c, y + 2 + r, C_GREEN, true);
                    }
    if (b[0])
        DrawStr(x + 1, y, b, C_GREEN);
}

static void Redraw(void)
{
    memset(sPx, 0, sizeof sPx);
    // (beta B33: "+ Focused Blue Canal...") a long item name wraps onto a second row; the newest
    // lines that fit the LF_ROWS rows show
    // in a boss fight the buff icons sit on these rows: the lines there end left of them
    const int inset = 256 - sIconL, fullW = LF_W - 4 - inset, icT = sIconY - LF_ROW * 8, icB = icT + 16;
    char rows[LF_LINES][2][48];
    u8 nrows[LF_LINES];
    for (int i = 0; i < sCount; i++) {
        const Line *l = &sL[i];
        char *b = rows[i][0];
        if (l->kind == K_MESO)       snprintf(b, 48, "+%lu mesos", (unsigned long)l->n);
        else if (l->kind == K_GRIST) snprintf(b, 48, "+%lu Grist", (unsigned long)l->n);
        else if (l->n > 1)           snprintf(b, 48, "+ %s x%lu", gItems[l->item].name, (unsigned long)l->n);
        else                         snprintf(b, 48, "+ %s", gItems[l->item].name);
        char sg[8];
        const int wrapW = fullW - SignW(l, sg, sizeof sg);     // (its sign follows the last row)
        nrows[i] = 1;
        if (StrW(b) > wrapW) {
            int cut = -1;                       // the last space the first row can end at
            for (int k = 2; b[k]; k++)
                if (b[k] == ' ') {
                    char c = b[k];
                    b[k] = 0;
                    bool fits = StrW(b) <= wrapW;
                    b[k] = c;
                    if (!fits)
                        break;
                    cut = k;
                }
            if (cut > 0) {
                snprintf(rows[i][1], 48, "%s", b + cut + 1);
                b[cut] = 0;
                Trim(rows[i][1], wrapW);
                nrows[i] = 2;
            } else {
                Trim(b, wrapW);
            }
        }
    }
    int first = sCount, used = 0;               // newest back while they fit
    while (first > 0 && used + nrows[first - 1] <= LF_ROWS)
        used += nrows[--first];
    int y = 1, minX = LF_W;                     // from the top (under the buff icons): oldest first, newest below
    for (int i = first; i < sCount; i++)
        for (int r = 0; r < nrows[i]; r++, y += LF_LINE_H) {
            char sg[8];
            int sw = r == nrows[i] - 1 ? SignW(&sL[i], sg, sizeof sg) : 0;
            int x = LF_W - 2 - sw - StrW(rows[i][r]) - (y - 1 < icB && y + LF_LINE_H > icT ? inset : 0);
            if (sw)
                DrawSign(x + StrW(rows[i][r]), y, &sL[i], sg);
            DrawStr(x, y, rows[i][r], sL[i].color);
            if (x < minX)
                minX = x;
        }
    sBoxL = LF_COL * 8 + minX - 1;
    sBoxB = LF_ROW * 8 + y + 1;
    // 4bpp tiles: row-major tiles, 4 bytes a pixel row, low nibble = left pixel; VRAM wants 16-bit writes
    u16 *dst = (u16 *)((u8 *)bgGetGfxPtr(gBg[BG_HUD]) + LOOTFEED_TILE0 * 32);
    for (int ty = 0; ty < LF_TH; ty++)
        for (int tx = 0; tx < LF_TW; tx++)
            for (int r = 0; r < 8; r++)
                for (int h = 0; h < 2; h++) {
                    const u8 *s = &sPx[ty * 8 + r][tx * 8 + h * 4];
                    *dst++ = (u16)(s[0] | (s[1] << 4) | (s[2] << 8) | (s[3] << 12));
                }
}

bool LootFeed_Box(s32 *left, s32 *bottom)
{
    if (!sCount)
        return false;
    *left = sBoxL;
    *bottom = sBoxB;
    return true;
}

void LootFeed_Update(void)
{
    for (int i = 0; i < sCount; i++)
        if (++sL[i].age >= LF_LIFE) {          // lines are in arrival order: expired ones are at the front
            memmove(&sL[i], &sL[i + 1], sizeof sL[0] * (sCount - i - 1));
            sCount--;
            i--;
            sDirty = true;
        }
    int icL = BuffBar_Left(), icY = BuffBar_Y();
    if (icL < 176)                             // (a long row of icons: the lines keep 60 px)
        icL = 176;
    if (icL != sIconL || icY != sIconY) {      // the icons came, went or moved: the lines make room
        sIconL = (s16)icL;
        sIconY = (s16)icY;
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
