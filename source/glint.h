// A glint on a scrolled weapon.
// It is painted into the hero's own frame, on the pixels the weapon has in it (their palette bank says which): so it follows every
// weapon shape, pose and mount, turns, blinks and stretches with the hero, and is not there where the weapon isn't (a rope).
#pragma once
#include <nds.h>

#define GLINT_WHITE 16                      // the three colours lie in ext palette 0 where no layer has a pixel (a bank's colour 0)
#define GLINT_LIGHT 32
#define GLINT_GOLD  48

void Glint_Colours(u16 *pal256);
// one frame on: cell = the hero's 64x64 8bpp frame shown now, bank = the weapon's palette bank, landed = scrolls landed on it (0: none)
void Glint_Tick(const u8 *cell, u8 bank, int landed);
void Glint_Upload(const u8 *cell, u16 *vram, bool fresh);   // in the vertical blank; fresh: the whole cell was just copied
void Glint_Off(void);
