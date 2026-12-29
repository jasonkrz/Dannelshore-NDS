// Reusable scrolling list for bottom-screen pages: fixed-height rows inside a box,
// a scrollbar on its right edge (up/down arrows + a draggable thumb), and
// drag-to-scroll on the rows themselves. The page draws its own rows (it knows
// what a row looks like); the widget owns scroll position, selection and touch.
//
//   static UiScroll sList = { .x = 4, .y = 60, .w = 124, .rowH = 18, .rows = 6 };
//   sList.count = n;                       // whenever the content changes
//   UiScroll_Clamp(&sList);
//   for (r = 0; r < sList.rows; r++) { int i = sList.top + r; ... draw row i at UiScroll_RowY(&sList, r) }
//   UiScroll_DrawBar(&sList);
//   switch (UiScroll_Touch(&sList, t)) { case UI_SCROLL_MOVED: redraw; case UI_SCROLL_PICKED: select sList.sel }
#pragma once
#include <nds.h>
#include "ui_common.h"

#define UI_SCROLL_BAR_W 9

typedef struct {
    s16 x, y, w;            // box in px; rows use [x, x + w - UI_SCROLL_BAR_W - 2)
    u8 rowH, rows;          // row height, visible rows
    u16 count, top, sel;    // items, first visible item, selected item
    u8 bg;                  // colour behind the bar (TC_CLEAR = the page panel)
    // touch state (internal)
    u8 mode;
    s16 grabY;
    u16 grabTop;
    bool moved;
} UiScroll;

enum { UI_SCROLL_NONE, UI_SCROLL_MOVED, UI_SCROLL_PICKED };

static inline int UiScroll_RowY(const UiScroll *s, int r) { return s->y + r * s->rowH; }
static inline int UiScroll_RowW(const UiScroll *s) { return s->w - UI_SCROLL_BAR_W - 2; }
static inline bool UiScroll_Needed(const UiScroll *s) { return s->count > s->rows; }

void UiScroll_Clamp(UiScroll *s);           // keep top/sel in range after count changes
void UiScroll_Show(UiScroll *s, int item);  // select item and scroll it into view
void UiScroll_DrawBar(const UiScroll *s);   // clears + draws the scrollbar (nothing if it all fits)
// Feed every frame's touch. Rows: drag scrolls, a tap (no drag) picks. Bar: arrows step one
// row, the track pages, the thumb drags.
int UiScroll_Touch(UiScroll *s, const UiTouch *t);
// menu mode: Up / Down (held: they repeat) move the selection and bring it into view. Every frame, with
// gUiNav; UI_SCROLL_PICKED when it moved.
int UiScroll_Nav(UiScroll *s, u16 nav);
