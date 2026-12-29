// The Armorer's counter (out of ui_reforge.c): what Reforge and Gear powers are both drawn with. Leather, iron
// straps, ember light (Text_SetSmithLook), the strip with the smith's face, six pockets on the left, a card on the right.
#pragma once
#include "enhance.h"

#define STRIP_Y   40
#define BAND1_Y   70                        // iron straps: under the strip, over the bar
#define GOODS_Y   75
#define BAND2_Y   167
#define BAR_Y     172
#define EMBER     TC_BLUE                   // this look's ember orange (Text_SetSmithLook)
// pockets
#define PCOLS     3
#define PPER      (PCOLS * 2)
#define PCELL     30
#define PG_PREV_X 69
#define PG_NEXT_X 97
#define PG_W      12
// the card
#define CARD_X    113
#define CARD_W    140
#define PLATE_X   117
#define PLATE_W   132
#define ACT_X     114
#define ACT_W     78

void Smithy_Glow(int cx, int cy, int rx, int ry, int y1);   // ember light round the anvil, dithered; down to y1
void Smithy_Leather(int y0, int y1, int grains);
void Smithy_Rivet(int x, int y);
void Smithy_Strap(int y);
void Smithy_Anvil(int cx, int y);
void Smithy_Plate(int x, int y, int w, int h, u8 fill, u8 edge);
int Smithy_Name(int x, int y, int w, u16 item, const ItemEnh *e);   // two lines of the card font, else up to four of the
                                                            // small one; returns the y under it
void Smithy_PocketPos(int c, int *x, int *y);
void Smithy_Lining(bool on);                                // the pockets' bottoms: dark iron over the panel's leather
