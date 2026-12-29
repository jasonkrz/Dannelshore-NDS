#include "ui_tree.h"
#include <string.h>

#include "text.h"
#include "ui_common.h"

#define ROW0 5                                      // the page below the header (tile rows 5..23)

void Tree_Begin(u16 pageTint)
{
    Ui_TreeReset();
    Ui_TreePanelEx(0, ROW0, 32, 24 - ROW0, pageTint, true);
    Text_SetRowsDark(ROW0, 24, true);
}

void Tree_End(void)
{
    SubGfx_TreeIconsFree();
    Text_SetRowsDark(ROW0, 24, false);
    Ui_IconsReset();
}

void Tree_Icon(u8 slot, u16 icon, int x, int y, u8 tone)
{
    SubGfx_TreeIcon(slot, icon, x, y, tone, 2, true);
}

void Tree_Badge(int x, int y, const char *s, u8 ink)
{
    int w = Text_Width(s) + 4;
    int bx = x + TREE_PX + 3 - w, by = y + TREE_PX - 8;
    Text_Pill(bx, by, w, 11, TC_CHIP_EDGE, ink == TC_GOLD ? TC_GOLD : TC_CHIP_OFF);
    Text_Draw(bx + 2, by - 1, s, ink);
}

void Tree_Frame(int x, int y, u8 color)
{
    int a = x - 1, b = y - 1, c = x + TREE_PX, d = y + TREE_PX;
    Text_Line(a, b, c, b, color);
    Text_Line(a, d, c, d, color);
    Text_Line(a, b, a, d, color);
    Text_Line(c, b, c, d, color);
}

void Tree_Arrow(int x0, int y0, int x1, int y1, u8 color)
{
    Text_Line(x0, y0, x1, y1, color);
    Text_Line(x0 + 1, y0, x1 + 1, y1, color);
    Text_Line(x1 - 2, y1 - 2, x1, y1, color);       // head (they all point down)
    Text_Line(x1 + 3, y1 - 2, x1 + 1, y1, color);
}

int Tree_Card(int x, u16 icon, u8 tone)
{
    int y = CARD_Y;
    Text_FillRect(x, y, CARD_W, CARD_H, TC_CHIP_EDGE);              // WoW tooltip: near-black, grey-blue rim
    Text_FillRect(x + 1, y + 1, CARD_W - 2, CARD_H - 2, TC_MUTED);
    Text_FillRect(x + 2, y + 2, CARD_W - 4, CARD_H - 4, TC_CELL);
    SubGfx_TreeIcon(CARD_SLOT, icon, x + 5, y + 5, tone, 0, true);
    return y + 5;
}

void Tree_CardHide(void)
{
    SubGfx_TreeIcon(CARD_SLOT, 0, 0, 0, 0, 0, false);
}

void Tree_CardButton(int x, const char *label, u8 ink, bool live)
{
    int by = CARD_Y + CARD_H - CARD_BTN_H - 4;
    if (live) {
        Text_Pill(x + 10, by, CARD_W - 20, CARD_BTN_H, TC_CHIP_ON, ink == TC_GREEN ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(x + CARD_W / 2, by + 2, label, ink);
    } else if (Text_Width(label) > CARD_W - 8) {    // (beta 16c B3: a long one ran off the card's edge)
        Text_DrawFit(x + 4, by + 2, CARD_W - 8, label, ink);
    } else {
        Text_DrawCentered(x + CARD_W / 2, by + 2, label, ink);
    }
}
