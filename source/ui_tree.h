// The talent-tree look shared by the Skills and Talents pages
// (after Classic WoW's talent frame). Dark painted panels (Ui_TreePanel), 24 px icons as sprites
// (SubGfx_TreeIcon) with a rank badge on the corner, connector arrows, and a card with the details that opens when
// a node is tapped. Text on these pages uses the light-on-dark palette.
#pragma once
#include <nds.h>
#include "subgfx.h"

#define TREE_PX     TREE_ICON_PX
#define CARD_Y      42
#define CARD_W      124
#define CARD_H      124
#define CARD_SLOT   (TREE_ICON_SLOTS - 1)   // the card's own icon (drawn over the card)
#define CARD_BTN_H  16

void Tree_Begin(u16 pageTint);              // page open: dark text rows + the page's backdrop (whole panel area)
void Tree_End(void);                        // page close
void Tree_Icon(u8 slot, u16 icon, int x, int y, u8 tone);
void Tree_Badge(int x, int y, const char *s, u8 ink);       // over the bottom-right corner of the icon at (x, y)
void Tree_Frame(int x, int y, u8 color);                    // 1 px frame just outside the icon at (x, y)
void Tree_Arrow(int x0, int y0, int x1, int y1, u8 color);  // 2 px connector with a head at (x1, y1)
// The details card at x (CARD_Y, CARD_W x CARD_H) with `icon` in its corner. Returns the y where the body starts
// (below the icon); the page then writes the name at Tree_CardTextX, etc.
int  Tree_Card(int x, u16 icon, u8 tone);
void Tree_CardHide(void);
void Tree_CardButton(int x, const char *label, u8 ink, bool live);   // the action pill at the card's bottom
static inline int Tree_CardX(int iconCx) { return iconCx < 128 ? 256 - 4 - CARD_W : 4; }
static inline bool Tree_InCard(int cardX, int px, int py) { return px >= cardX && px < cardX + CARD_W && py >= CARD_Y && py < CARD_Y + CARD_H; }
static inline bool Tree_InCardButton(int cardX, int px, int py)
{
    return px >= cardX + 8 && px < cardX + CARD_W - 8 && py >= CARD_Y + CARD_H - CARD_BTN_H - 6 && py < CARD_Y + CARD_H;
}
