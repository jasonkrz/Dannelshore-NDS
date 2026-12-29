// Holiday flair on the bottom screen's main menu.
//
// While a festival runs (Festival_Current) the home page's backdrop is tinted toward the festival's colours: its dark
// frame wood leans to the festival's deep colour, the parchment a touch toward its light one. A strand hangs across
// the top of the panel in swags, pinned at five points, with short tails down the sides:
//   pine     a thick evergreen rope with red and gold baubles (Frostfall)
//   bunting  a cord of little pennants in turn (the fairs, the carnival, the nights, the anniversary)
//   vine     a green vine with blossoms (the Sowing Fair, Midsummer)
#include "festive.h"
#include <string.h>
#include "event.h"
#include "festival.h"
#include "gen/tables.h"
#include "text.h"

enum { G_PINE, G_BUNTING, G_VINE };

typedef struct {
    const char *key;        // events.json key
    u8 style;
    u16 dark, light;        // the tint's targets: frame wood, parchment
    u8 dk, lt;              // how far (of 32) each leans
    u8 ink[4];              // baubles / pennants / blossoms, in turn (TC_*)
} Theme;

static const Theme kThemes[] = {
    { "frostfall", G_PINE, RGB15(17, 3, 4), RGB15(29, 30, 31), 11, 5, { TC_RED, TC_GOLD, TC_RED, TC_RARE } },
    { "millbrook_harvest_fair", G_BUNTING, RGB15(20, 9, 2), RGB15(31, 27, 18), 9, 3, { TC_LEGEND, TC_RED, TC_GOLD, TC_GREEN } },
    { "pie_vs_cake", G_BUNTING, RGB15(20, 8, 10), RGB15(31, 27, 24), 9, 3, { TC_RED, TC_GOLD, TC_EPIC, TC_LEGEND } },
    { "carnival_fair", G_BUNTING, RGB15(8, 6, 20), RGB15(29, 27, 31), 9, 3, { TC_RED, TC_RARE, TC_GOLD, TC_EPIC } },
    { "sowing_fair", G_VINE, RGB15(6, 15, 6), RGB15(29, 31, 24), 9, 3, { TC_EPIC, TC_GOLD, TC_RED, TC_GOLD } },
    { "midsummer_fires", G_VINE, RGB15(22, 9, 2), RGB15(31, 28, 18), 9, 3, { TC_LEGEND, TC_GOLD, TC_RED, TC_GOLD } },
    { "night_of_veils", G_BUNTING, RGB15(12, 4, 16), RGB15(27, 25, 30), 10, 3, { TC_EPIC, TC_LEGEND, TC_EPIC, TC_GREEN } },
    { "mischief_night", G_BUNTING, RGB15(14, 5, 14), RGB15(30, 27, 24), 10, 3, { TC_LEGEND, TC_EPIC, TC_GREEN, TC_LEGEND } },
    { "anniversary", G_BUNTING, RGB15(6, 8, 20), RGB15(31, 29, 22), 9, 3, { TC_GOLD, TC_RARE, TC_RED, TC_EPIC } },
};

static const Theme *Current(void)
{
    int f = Festival_Current();
    if (f < 0)
        return NULL;
    const char *key = gEvents[gFestivals[f].event].key;
    for (unsigned i = 0; key && i < sizeof kThemes / sizeof kThemes[0]; i++)
        if (!strcmp(kThemes[i].key, key))
            return &kThemes[i];
    return &kThemes[sizeof kThemes / sizeof kThemes[0] - 1];     // a festival without its own: confetti bunting
}

bool Festive_On(void) { return Current() != NULL; }

static u16 Lerp(u16 a, u16 b, int t)            // t of 32
{
    int r = (a & 31) + (((b & 31) - (a & 31)) * t >> 5);
    int g = (a >> 5 & 31) + (((b >> 5 & 31) - (a >> 5 & 31)) * t >> 5);
    int bl = (a >> 10 & 31) + (((b >> 10 & 31) - (a >> 10 & 31)) * t >> 5);
    return (u16)(r | g << 5 | bl << 10);
}

void Festive_Tint(int firstBank, int banks)
{
    const Theme *th = Current();
    if (!th)
        return;
    for (int b = firstBank; b < firstBank + banks; b++)
        for (int i = 1; i < 16; i++) {
            u16 c = BG_PALETTE_SUB[b * 16 + i];
            int lum = (c & 31) * 3 + (c >> 5 & 31) * 6 + (c >> 10 & 31);   // 0..310
            // dark wood leans to the festival's deep colour, light parchment to its light one, the middle a little of each
            int t = lum < 120 ? th->dk : lum > 210 ? th->lt : (th->dk + th->lt) / 2;
            BG_PALETTE_SUB[b * 16 + i] = Lerp(c, lum < 165 ? th->dark : th->light, t);
        }
}

// ---- the strand
// the tracker redraws a few rows the strand hangs into (each quest step, kill count, scroll): the
// whole strand is ~1,200 one-pixel fills, 5.4 ms. Festive_DrawHubRows puts down only its pixels in those rows: the
// strand is drawn once into a list of them (in drawing order, so the last fill of a pixel still wins), and each
// redraw plots the list (Text_Plots). The same pixels as a whole redraw there; the rows above are untouched by the
// tracker's clear. The list is kept while the theme and the rows stay the same.
#define PX_MAX 1024
static int sClipY0 = 0, sClipY1 = 192;
static bool sRec, sOver;
static u8 sPx[3][PX_MAX];                       // x, y, colour
static int sPxN;
static const void *sPxTheme;
static int sPxY0 = -1, sPxY1 = -1;
static void Fill(int x, int y, int w, int h, u8 c)
{
    if (!sRec) {
        Text_FillRect(x, y, w, h, c);
        return;
    }
    int x1 = x + w > 256 ? 256 : x + w, ye = y + h > sClipY1 ? sClipY1 : y + h;
    if (x < 0) x = 0;
    for (int yy = y < sClipY0 ? sClipY0 : y; yy < ye; yy++)
        for (int xx = x; xx < x1; xx++) {
            if (sPxN >= PX_MAX) {
                sOver = true;
                return;
            }
            sPx[0][sPxN] = (u8)xx;
            sPx[1][sPxN] = (u8)yy;
            sPx[2][sPxN++] = c;
        }
}

#define PIN_Y   40              // the band between the header (to 39) and the tracker's text (from 47)
#define SAG     3
static const s16 kPins[] = { 3, 65, 128, 191, 252 };
#define PINS ((int)(sizeof kPins / sizeof kPins[0]))
#define TAIL    22

static int SagAt(int x, int x0, int x1)          // a swag: a parabola from pin to pin
{
    int w = x1 - x0, u = x - x0;
    return PIN_Y + 4 * SAG * u * (w - u) / (w * w);
}

static void Bauble(int x, int y, u8 c)
{
    Fill(x - 1, y - 1, 3, 3, c);
    Fill(x, y - 2, 1, 1, TC_GOLD);         // its cap
    Fill(x - 1, y - 1, 1, 1, TC_CHIP_ON);  // a glint
}

static void Pine(int x, int y)                  // a rope of needles, 4 px thick
{
    Fill(x, y - 1, 1, 3, (x % 3) ? TC_GREEN : TC_UNCOMMON);
    Fill(x, y + 2, 1, 1, TC_WHITE);         // (the ink palette's darkest: shade under it)
    if ((x % 5) == 1)
        Fill(x, y - 2, 1, 1, TC_GREEN);     // needles poking out
    if ((x % 7) == 3)
        Fill(x, y, 1, 1, TC_CHIP_ON);       // a glint of frost
}

static void Pennant(int x, int y, u8 c)          // a small downward triangle from the cord
{
    for (int r = 0; r < 3; r++)
        Fill(x - 2 + r, y + r, 5 - 2 * r, 1, c);
}

static void Blossom(int x, int y, u8 c)
{
    Fill(x - 1, y, 3, 1, c);
    Fill(x, y - 1, 1, 3, c);
    Fill(x, y, 1, 1, TC_GOLD);
}

void Festive_DrawHubRows(int y0, int y1)
{
    const Theme *th = Current();
    if (!th || y1 <= y0)
        return;
    if (th != sPxTheme || y0 != sPxY0 || y1 != sPxY1) {
        sPxN = 0;
        sOver = false;
        sClipY0 = y0;
        sClipY1 = y1;
        sRec = true;
        Festive_DrawHub();
        sRec = false;
        sPxTheme = sOver ? NULL : th;           // (too many to keep: the whole strand each time, as it was)
        sPxY0 = y0;
        sPxY1 = y1;
    }
    if (sPxTheme)
        Text_Plots(sPx[0], sPx[1], sPx[2], sPxN);
    else
        Festive_DrawHub();
}

void Festive_DrawHub(void)
{
    const Theme *th = Current();
    if (!th)
        return;
    int n = 0;
    for (int p = 0; p + 1 < PINS; p++) {
        int x0 = kPins[p], x1 = kPins[p + 1];
        for (int x = x0; x <= x1; x++) {
            int y = SagAt(x, x0, x1);
            if (th->style == G_PINE)
                Pine(x, y);
            else
                Fill(x, y, 1, 1, th->style == G_VINE ? TC_GREEN : TC_WHITE);
            if (th->style == G_VINE && (x % 9) == 4)
                Fill(x, y - 1, 2, 1, TC_UNCOMMON);  // a leaf
        }
        if (th->style == G_BUNTING)              // pennants along the cord, colours in turn
            for (int x = x0 + 6; x < x1 - 3; x += 9)
                Pennant(x, SagAt(x, x0, x1) + 1, th->ink[n++ & 3]);
        else if (th->style == G_VINE)
            for (int x = x0 + 10; x < x1 - 6; x += 16)
                Blossom(x, SagAt(x, x0, x1) + 1, th->ink[n++ & 3]);
        else                                     // baubles along the rope
            for (int x = x0 + 15; x < x1 - 8; x += 16)
                Bauble(x, SagAt(x, x0, x1) + 3, th->ink[n++ & 3]);
    }
    for (int p = 0; p < PINS; p++)               // the pins: a bow / knot
        if (th->style == G_PINE) {
            Fill(kPins[p] - 2, PIN_Y - 1, 2, 2, TC_RED);
            Fill(kPins[p] + 1, PIN_Y - 1, 2, 2, TC_RED);
            Fill(kPins[p], PIN_Y, 1, 1, TC_GOLD);
        } else {
            Fill(kPins[p] - 1, PIN_Y - 1, 3, 2, th->ink[p & 3]);
        }
    for (int side = 0; side < 2; side++) {       // the tails down the sides
        int x = side ? kPins[PINS - 1] : kPins[0];
        for (int y = PIN_Y + 1; y < PIN_Y + TAIL; y++) {
            if (th->style == G_PINE) {
                Fill(x - 1, y, 3, 1, TC_GREEN);
                if ((y & 3) == 0)
                    Fill(side ? x - 2 : x + 2, y, 1, 1, TC_UNCOMMON);
            } else {
                Fill(x, y, 1, 1, th->style == G_VINE ? TC_GREEN : TC_WHITE);
            }
        }
        if (th->style == G_PINE)
            Bauble(x, PIN_Y + TAIL + 1, th->ink[side + 1]);
        else if (th->style == G_VINE)
            Blossom(x, PIN_Y + TAIL, th->ink[side]);
        else
            Pennant(x, PIN_Y + TAIL, th->ink[side + 2]);
    }
}
