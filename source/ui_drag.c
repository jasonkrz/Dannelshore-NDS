// Dragging an item across a grid with pages: see ui_drag.h.
#include "ui_drag.h"

#include "subgfx.h"
#include "text.h"

#define EDGE_W   14                 // the edge zones: this far in from each side
#define BAR_W    3                  // their bars: x 0..2 and 253..255 (outside every grid's frame)
#define DWELL    24                 // frames on an edge before the page turns
#define AGAIN    34                 // ... and between turns after that

static void Bars(UiDrag *d, u8 want, u8 left, u8 right)
{
    int h = d->bottom - d->top;
    for (int k = 0; k < 2; k++) {
        int x = k ? 256 - BAR_W : 0;
        if (want >> k & 1)
            Text_FillRect(x, d->top, BAR_W, h, k ? right : left);
        else if (d->shown >> k & 1)
            Text_FillRect(x, d->top, BAR_W, h, TC_CLEAR);
    }
    d->shown = want;
}

void UiDrag_Begin(UiDrag *d, u16 item, int top, int bottom)
{
    *d = (UiDrag){ .on = true, .item = item, .top = (s16)top, .bottom = (s16)bottom };
}

int UiDrag_Step(UiDrag *d, const UiTouch *t, int page, int pages)
{
    d->x = (s16)t->x;
    d->y = (s16)t->y;
    SubGfx_DragItem(d->item, d->x, d->y, 256, true);
    bool in = d->y >= d->top && d->y < d->bottom;
    s8 edge = in && d->x < EDGE_W ? -1 : in && d->x >= 256 - EDGE_W ? 1 : 0;
    if ((edge < 0 && page <= 0) || (edge > 0 && page + 1 >= pages))
        edge = 0;                                   // the first / last page
    if (edge != d->edge) {
        d->edge = edge;
        d->dwell = 0;
        d->turned = false;
    }
    d->blink++;
    if (pages > 1 && d->blink % 4 == 1) {           // can turn: a slow pulse; rested on: bright
        bool lit = d->blink & 16;
        Bars(d, (u8)((page > 0) | (page + 1 < pages) << 1), edge < 0 || lit ? TC_GOLD : TC_MUTED,
             edge > 0 || lit ? TC_GOLD : TC_MUTED);
    }
    if (!edge || ++d->dwell < (d->turned ? AGAIN : DWELL))
        return 0;
    d->dwell = 0;
    d->turned = true;
    return edge;
}

void UiDrag_End(UiDrag *d)
{
    if (!d->on)
        return;
    SubGfx_DragItem(d->item, 0, 0, 0, false);
    Bars(d, 0, 0, 0);
    d->on = false;
}
