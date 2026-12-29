// The Hard run's clock on the top screen (dungeon.h): "Hard 3:12 / 9:00" under the minimap while a Hard
// dungeon run is on, white under par, amber past it, gold once the boss fell (the time stays). Drawn into the HUD BG like
// the quest feed (palette bank 3, tiles HARDTIMER_TILE0..): no OAM.
#include "hardtimer.h"

#include <stdio.h>
#include <string.h>

#include "dungeon.h"
#include "gfx.h"
#include "text.h"
#include "gen/assets.h"

#define HARDTIMER_TILE0 800                     // free HUD tiles: the MP bar ends at 762, the loot feed starts at 900
#define HT_COL      0                           // HUD map cols 0..13, rows 6..7 (x 0..111, y 48..63): under the minimap
#define HT_ROW      6                           // frame (rows 0..5), left of the loot feed (cols 14..)
#define HT_TW       14
#define HT_TH       2
#define HT_W        (HT_TW * 8)
#define HT_H        (HT_TH * 8)
_Static_assert(HARDTIMER_TILE0 + HT_TW * HT_TH <= 900, "the Hard timer's tiles run into the loot feed's");

// HUD palette bank 3 (tools/gen_art.py): 7 near-black, 6 near-white, 12 gold, 4 amber
enum { C_OUT = 7, C_WHITE = 6, C_GOLD = 12, C_AMBER = 4 };

static u8 sPx[HT_H][HT_W];
static bool sMapped;
static u32 sShown = 0xFFFFFFFF;

static void MapRegion(bool on)
{
    u16 *map = bgGetMapPtr(gBg[BG_HUD]);
    for (int y = 0; y < HT_TH; y++)
        for (int x = 0; x < HT_TW; x++)
            map[(HT_ROW + y) * 32 + HT_COL + x] = on ? (u16)((HARDTIMER_TILE0 + y * HT_TW + x) | (HUD_PAL << 12)) : 0;
    sMapped = on;
}

static void DrawStr(int x, int y, const char *s, u8 fill)
{
    for (int pass = 0; pass < 2; pass++) {      // a 1 px outline, then the fill
        int cx = x;
        for (const char *p = s; *p; p++) {
            int g = Text_GlyphIndex((u8)*p);
            const u8 *rows = &gFontRows[g * FONT_CELL_H];
            for (int r = 0; r < FONT_CELL_H; r++)
                for (int b = 0; b < 8; b++) {
                    if (!((rows[r] << b) & 0x80))
                        continue;
                    for (int dy = pass ? 0 : -1; dy <= (pass ? 0 : 1); dy++)
                        for (int dx = pass ? 0 : -1; dx <= (pass ? 0 : 1); dx++) {
                            int X = cx + b + dx, Y = y + r + dy;
                            if (X < 0 || X >= HT_W || Y < 0 || Y >= HT_H)
                                continue;
                            if (pass)
                                sPx[Y][X] = fill;
                            else if (!sPx[Y][X])
                                sPx[Y][X] = C_OUT;
                        }
                }
            cx += gFontAdvance[g];
        }
    }
}

void HardTimer_Init(void)
{
    sMapped = false;
    sShown = 0xFFFFFFFF;
}

void HardTimer_Update(void)
{
    u32 secs, par;
    bool done;
    if (!Dungeon_Timer(&secs, &par, &done)) {
        if (sMapped)
            MapRegion(false);
        sShown = 0xFFFFFFFF;
        return;
    }
    u32 key = secs << 1 | done;
    if (key == sShown && sMapped)
        return;
    sShown = key;
    char b[32];
    snprintf(b, sizeof b, "%lu:%02lu / %lu:%02lu",   // (no "Hard" label)
             (unsigned long)(secs / 60), (unsigned long)(secs % 60),
             (unsigned long)(par / 60), (unsigned long)(par % 60));
    memset(sPx, 0, sizeof sPx);
    DrawStr(3, 2, b, done ? C_GOLD : secs > par ? C_AMBER : C_WHITE);
    u16 *dst = (u16 *)((u8 *)bgGetGfxPtr(gBg[BG_HUD]) + HARDTIMER_TILE0 * 32);
    for (int ty = 0; ty < HT_TH; ty++)
        for (int tx = 0; tx < HT_TW; tx++)
            for (int r = 0; r < 8; r++)
                for (int q = 0; q < 2; q++) {
                    const u8 *s = &sPx[ty * 8 + r][tx * 8 + q * 4];
                    *dst++ = (u16)(s[0] | (s[1] << 4) | (s[2] << 8) | (s[3] << 12));
                }
    if (!sMapped)
        MapRegion(true);
}
