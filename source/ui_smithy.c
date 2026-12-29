#include "ui_smithy.h"

#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_slots.h"
#include "gen/assets.h"

void Smithy_Glow(int cx, int cy, int rx, int ry, int y1)    // ember light round the anvil, dithered; down to y1
{
    static const u8 kB[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    for (int y = cy - ry < GOODS_Y ? GOODS_Y : cy - ry; y < cy + ry && y < y1; y++) {
        int dy = (y - cy) * 64 / ry;
        for (int x = cx - rx; x < cx + rx; x++) {
            int dx = (x - cx) * 64 / rx, d = dx * dx + dy * dy;                     // 4096 = the rim
            if (d < 4096 && (4096 - d) >> 8 > kB[y & 3][x & 3] + 2)
                Text_FillRect(x, y, 1, 1, TC_CHIP_ON);
        }
    }
}

void Smithy_Leather(int y0, int y1, int grains)
{
    Text_FillRect(0, y0, 256, y1 - y0, TC_CELL);
    u32 h = 77u + (u32)y0;
    for (int i = 0; i < grains; i++) {
        h = h * 1664525u + 1013904223u;
        int x = (int)((h >> 8) % 254), y = y0 + (int)((h >> 17) % (u32)(y1 - y0));
        Text_FillRect(x, y, 1 + (int)((h >> 5) & 1), 1, TC_SHADOW);
    }
}

void Smithy_Rivet(int x, int y)
{
    Text_FillRect(x, y, 3, 3, TC_SHADOW);
    Text_FillRect(x, y, 2, 2, TC_CHIP_EDGE);
    Text_FillRect(x, y, 1, 1, TC_WHITE);
}

void Smithy_Strap(int y)
{
    Text_FillRect(0, y, 256, 5, TC_CHIP_OFF);
    Text_FillRect(0, y, 256, 1, TC_CHIP_EDGE);
    Text_FillRect(0, y + 4, 256, 1, TC_SHADOW);
    for (int x = 6; x < 256; x += 24)
        Smithy_Rivet(x, y + 1);
}

void Smithy_Anvil(int cx, int y)
{
    static const struct { s8 x, y; u8 w, h, c; } kA[] = {
        { -22, 0, 46, 4, TC_CHIP_EDGE }, { -22, 0, 46, 1, TC_WHITE }, { -30, 1, 8, 2, TC_CHIP_EDGE }, { -33, 1, 4, 1, TC_CHIP_EDGE },
        { -22, 4, 46, 1, TC_CHIP_OFF }, { -14, 5, 28, 2, TC_CHIP_OFF }, { -9, 7, 18, 3, TC_CHIP_OFF }, { -9, 7, 2, 3, TC_CHIP_EDGE },
        { -14, 10, 28, 2, TC_CHIP_OFF }, { -14, 10, 28, 1, TC_CHIP_EDGE }, { -19, 12, 38, 3, TC_CHIP_OFF },
        { -19, 12, 38, 1, TC_CHIP_EDGE }, { -19, 15, 38, 1, TC_SHADOW },
    };
    for (unsigned i = 0; i < sizeof kA / sizeof *kA; i++)
        Text_FillRect(cx + kA[i].x, y + kA[i].y, kA[i].w, kA[i].h, kA[i].c);
}

void Smithy_Plate(int x, int y, int w, int h, u8 fill, u8 edge)
{
    Text_Pill(x, y, w, h, fill, edge);
    if (w > 6)
        Text_FillRect(x + 2, y + 1, w - 4, 1, fill == TC_CHIP_OFF ? TC_MUTED : edge);
}

void Smithy_PocketPos(int c, int *x, int *y) { *x = 7 + (c % PCOLS) * 35; *y = 97 + (c / PCOLS) * 36; }

void Smithy_Lining(bool on)                         // the pockets' bottoms: dark iron over the panel's leather
{
    static const u16 kLining[3] = { RGB15(8, 7, 8), RGB15(7, 6, 7), RGB15(5, 4, 5) };
    for (int i = 0; i < 3; i++)
        BG_PALETTE_SUB[3 + i] = on ? kLining[i] : gUiPal[3 + i];
    if (on)
        SubGfx_WellColours(BG_PALETTE_SUB[4]);
}

int Smithy_Name(int x, int y, int w, u16 item, const ItemEnh *e)
{
    char b[48];
    u8 col = Text_RarityColor(gItems[item].rarity);
    Enh_Name(b, sizeof b, item, e);
    bool small = *Text_WrapSkip(b, w, 2) != 0;
    Text_SetSmall(small);
    y += Text_DrawWrappedN(x, y, w, b, col, small ? 4 : 2) * Text_LineH();        // (it returns the lines)
    Text_SetSmall(false);
    return y;
}
