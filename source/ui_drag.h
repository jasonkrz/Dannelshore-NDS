// Dragging an item across a grid with pages:
// the Bag, the vault and the Croft chest.
// The item stays in its slot until it is dropped (a page closed, a talk or a boss panel over it mid-drag: nothing has
// moved); only a sprite of its own follows the stylus. Held at the left or right edge of the grid the page turns, again
// and again while it stays there, up to the first / last page; the edges that can turn pulse.
#pragma once
#include "ui_common.h"

typedef struct {
    bool on;
    u16 item;
    s16 x, y;               // the stylus
    s16 top, bottom;        // the grid's edge zones (px)
    s8 edge;                // the edge it rests on (-1 / +1), 0 none
    u8 dwell;               // frames there
    bool turned;            // a page has turned in this drag
    u8 blink;
    u8 shown;               // edge bars drawn: bit 0 left, bit 1 right
} UiDrag;

void UiDrag_Begin(UiDrag *d, u16 item, int top, int bottom);
// Every frame of the drag: moves the sprite, pulses the edges. -1 / +1 = turn the page now.
int UiDrag_Step(UiDrag *d, const UiTouch *t, int page, int pages);
void UiDrag_End(UiDrag *d);         // the sprite and the edge bars go
