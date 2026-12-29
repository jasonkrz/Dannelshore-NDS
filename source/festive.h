// Holiday flair on the bottom screen's main menu while a festival runs (festive.c)
#pragma once
#include <nds.h>

bool Festive_On(void);
void Festive_Tint(int firstBank, int banks);    // the home backdrop's palette banks, toward the festival's colours
void Festive_DrawHub(void);                     // the garland / bunting / vine across the top of the home panel
void Festive_DrawHubRows(int y0, int y1);       // only its pixels in rows y0..y1-1 (the tracker's redraw)
