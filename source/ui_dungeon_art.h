// Placeholder art for the dungeon entry window and the weekly chest (ui_dungeon_art.c: swap the bodies for real art).
#pragma once
#include <nds.h>

enum { DART_NORMAL, DART_HARD };

// the shared window: both pages put it at (DART_WIN_X, DART_WIN_Y, DART_WIN_W x DART_WIN_H), its header band on top
// (an icon at DART_ICON_X / DART_ICON_Y, the title at DART_TEXT_X, DART_WIN_Y + 4, a second line 11 px under it) and
// their body below DART_BODY_Y
#define DART_WIN_X   4
#define DART_WIN_Y   42
#define DART_WIN_W   248
#define DART_WIN_H   126
#define DART_ICON_X  (DART_WIN_X + 18)
#define DART_ICON_Y  (DART_WIN_Y + 14)
#define DART_TEXT_X  (DART_WIN_X + 34)
#define DART_BODY_Y  (DART_WIN_Y + 34)

bool DunArt_Backdrop(void);             // in the page's open(), after Ui_PagePanel: the scene behind the window
void DunArt_Frame(int x, int y, int w, int h);
void DunArt_Card(int x, int y, int w, int h);
void DunArt_Button(int x, int y, int w, int h, int kind, bool locked, bool selected);
void DunArt_Icon(int kind, int cx, int cy, bool locked);
void DunArt_DoorIcon(int cx, int cy);
void DunArt_ChestIcon(int cx, int cy, bool open);
