// Top-screen buff bar: every running buff shows its skill
// icon (16x16) in the top-right corner. As the buff runs out the icon darkens
// in a clockwise sweep from 12 o'clock, and blinks for its last 3 seconds.
//
// DS sprites can't alpha-blend over other sprites, so the sweep is done with
// the palette: each icon is 8bpp with its own extended palette (bank F slots
// 1..4), colours 1..15 normal and 17..31 darkened; the CPU re-writes the
// icon's 256 pixel bytes a few times a second, adding 16 inside the wedge.
#pragma once
#include <nds.h>

void BuffBar_Init(void);
int  BuffBar_Y(void);                   // the icons' top (lower while a boss's bars are up)
int  BuffBar_Left(void);                // the icons' left edge while a boss's bars push them down, else 256 (lootfeed.c)
void BuffBar_Draw(void);
extern u8 gIconAngle[16 * 16];      // clockwise angle of each icon pixel from 12 o'clock, 0..255 (hud.c's cooldowns too)
