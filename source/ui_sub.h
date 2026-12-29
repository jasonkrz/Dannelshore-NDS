// Bottom-screen touch UI (Fantasy Life-style menu shell).
//   BG0 sub: VWF text canvas (monogram, palette bank 15) prio 0
//   BG1 sub: 9-slice panels/buttons (palette bank 0) prio 1
// The top-screen game keeps running (and auto-hunting) while this is used.
#pragma once
#include <nds.h>

void Ui_Init(void);
void Ui_Update(u16 down, u16 held, u16 up);   // touch handling + header refresh
void Ui_Vblank(void);                // upload text canvas changes
