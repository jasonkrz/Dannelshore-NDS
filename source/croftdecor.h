// The Croft House's displays:
// the decor placed at the Croft Ledger (croft.h Croft_DecorAt) stands in the
// house (room 4731, tools/croft_house_2026_12_05.py), each item's icon on a wooden wall shelf.
#pragma once
#include <nds.h>

void CroftDecor_Init(void);     // once, at boot (its sprite gfx)
void CroftDecor_Draw(void);     // every frame after the world drops: shown in the house, hidden elsewhere
