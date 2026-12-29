// Debug page (ui_debug.c): hold SELECT (~3/4 s), or L + R + SELECT. Heap, streamed sprite VRAM, palettes, species, mobs.
#pragma once
#include <nds.h>

void Debug_Tick(u16 down, u16 held);    // once per frame with the raw keys
bool Debug_Open(void);
