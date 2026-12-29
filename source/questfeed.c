#include "questfeed.h"
#include "expfeed.h"
#include <stdio.h>
#include <string.h>

#include "gfx.h"
#include "text.h"
#include "gen/assets.h"

// tiles: the shared HUD set ends at 559, the EXP feed + bar take 600..670, the loot feed 900..1007
#define QUESTFEED_TILE0 680
#define QF_COL      4                           // HUD map cols 4..27, rows 8..10 (x 32..223, y 64..87): centred, under
#define QF_ROW      8                           // the loot feed (rows 3..7) and the minimap (rows 0..5), over the hero
#define QF_TW       24
#define QF_TH       3
#define QF_W        (QF_TW * 8)
#define QF_H        (QF_TH * 8)
_Static_assert(QUESTFEED_TILE0 + QF_TW * QF_TH <= STATBAR_TILE_HP, "quest feed tiles run into the HP bar's");
#define QF_LINES    2
#define QF_LINE_H   12
#define QF_LIFE     150                         // frames a line stays (2.5 s)

// HUD palette bank 3 (tools/gen_art.py): 7 near-black, 6 near-white, 15 green
enum { C_OUT = 7, C_WHITE = 6, C_GREEN = 15 };

typedef struct { u16 key, age; bool met; char txt[80]; } Line;
static Line sL[QF_LINES];
static int sCount;
static bool sDirty, sMapped;
static u8 sPx[QF_H][QF_W];

static void MapRegion(bool on)
{
    u16 *map = bgGetMapPtr(gBg[BG_HUD]);
    for (int y = 0; y < QF_TH; y++)
        for (int x = 0; x < QF_TW; x++)
            map[(QF_ROW + y) * 32 + QF_COL + x] = on ? (u16)((QUESTFEED_TILE0 + y * QF_TW + x) | (HUD_PAL << 12)) : 0;
    sMapped = on;
}

void QuestFeed_Init(void)
{
    sCount = 0;
    sDirty = true;
    sMapped = false;
}

void QuestFeed_Push(u16 key, const char *text, bool met)
{
    for (int i = 0; i < sCount; i++)
        if (sL[i].key == key) {                     // that goal again: its line moves on, and comes to the bottom
            memmove(&sL[i], &sL[i + 1], sizeof sL[0] * (sCount - i - 1));
            sCount--;
            break;
        }
    if (sCount == QF_LINES) {
        memmove(&sL[0], &sL[1], sizeof sL[0] * (QF_LINES - 1));
        sCount--;
    }
    Line *l = &sL[sCount++];
    l->key = key;
    l->age = 0;
    l->met = met;
    snprintf(l->txt, sizeof l->txt, "%s", text);
    sDirty = true;
}

static int StrW(const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += gFontAdvance[Text_GlyphIndex((u8)*s)];
    return w;
}

// a 1 px drop shadow down-right, then the fill: lighter than the loot
// feed's all-round outline
static void DrawStr(int x, int y, const char *s, u8 fill)
{
    for (int pass = 0; pass < 2; pass++) {
        int cx = x;
        for (const char *p = s; *p; p++) {
            int g = Text_GlyphIndex((u8)*p);
            const u8 *rows = &gFontRows[g * FONT_CELL_H];
            for (int r = 0; r < FONT_CELL_H; r++)
                for (int b = 0; b < 8; b++) {
                    if (!((rows[r] << b) & 0x80))
                        continue;
                    int X = cx + b + (pass ? 0 : 1), Y = y + r + (pass ? 0 : 1);
                    if (X < 0 || X >= QF_W || Y < 0 || Y >= QF_H)
                        continue;
                    if (pass)
                        sPx[Y][X] = fill;
                    else if (!sPx[Y][X])
                        sPx[Y][X] = C_OUT;
                }
            cx += gFontAdvance[g];
        }
    }
}

static void Redraw(void)
{
    memset(sPx, 0, sizeof sPx);
    int y = 1;                                      // from the top of the region (clear of the hero's head), the newest below
    for (int i = 0; i < sCount; i++, y += QF_LINE_H) {
        char b[80];
        snprintf(b, sizeof b, "%s", sL[i].txt);
        const char *tail = Text_CountTail(sL[i].txt);   // too long: the name ends in "...", the count stays
        if (!tail)
            tail = "";
        b[strlen(b) - strlen(tail)] = 0;
        if (StrW(sL[i].txt) > QF_W - 4)
            while (StrW(b) + StrW(tail) > QF_W - 4 && strlen(b) > 4)
                memcpy(b + strlen(b) - 4, "...", 4);
        strcat(b, tail);
        DrawStr((QF_W - StrW(b)) / 2, y, b, sL[i].met ? C_GREEN : C_WHITE);
    }
    u16 *dst = (u16 *)((u8 *)bgGetGfxPtr(gBg[BG_HUD]) + QUESTFEED_TILE0 * 32);
    for (int ty = 0; ty < QF_TH; ty++)
        for (int tx = 0; tx < QF_TW; tx++)
            for (int r = 0; r < 8; r++)
                for (int q = 0; q < 2; q++) {
                    const u8 *s = &sPx[ty * 8 + r][tx * 8 + q * 4];
                    *dst++ = (u16)(s[0] | (s[1] << 4) | (s[2] << 8) | (s[3] << 12));
                }
}

void QuestFeed_Update(void)
{
    for (int i = 0; i < sCount; i++)
        if (++sL[i].age >= QF_LIFE) {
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
