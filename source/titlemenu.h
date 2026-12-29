// The title's bottom-screen extras: the version in a corner, Patch notes and Sync icon buttons over the
// "Touch to begin" picture, the notes reader and the update page. Drawn straight into the title's 8bpp bitmap with
// the picture's own colours (title.c keeps the picture to draw back over).
#pragma once
#include <nds.h>

// vram = the sub screen's bitmap, pic = u16 pal[256] + u8 px[256*192] as shown. Starts the quiet update check when an
// update server is set (update.h).
void TitleMenu_Open(u16 *vram, const u8 *pic);
// once a frame, after scanKeys: true = start the game (a tap outside the buttons, A, B or START)
bool TitleMenu_Update(void);
void TitleMenu_Close(void);
void TitleMenu_Drop(void);          // only frees the notes
