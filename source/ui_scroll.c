#include "ui_scroll.h"
#include "text.h"

enum { MODE_IDLE, MODE_ROWS, MODE_THUMB };

#define ARROW_H 10

static int MaxTop(const UiScroll *s) { return s->count > s->rows ? s->count - s->rows : 0; }
static int BarX(const UiScroll *s) { return s->x + s->w - UI_SCROLL_BAR_W; }
static int BarH(const UiScroll *s) { return s->rows * s->rowH; }

static void ThumbSpan(const UiScroll *s, int *ty, int *th)
{
    int track = BarH(s) - 2 * ARROW_H;
    int h = s->count ? track * s->rows / s->count : track;
    if (h < 8) h = 8;
    if (h > track) h = track;
    int mt = MaxTop(s);
    *th = h;
    *ty = s->y + ARROW_H + (mt ? (track - h) * s->top / mt : 0);
}

void UiScroll_Clamp(UiScroll *s)
{
    if (s->sel >= s->count)
        s->sel = s->count ? s->count - 1 : 0;
    if (s->top > MaxTop(s))
        s->top = MaxTop(s);
}

void UiScroll_Show(UiScroll *s, int item)
{
    s->sel = (u16)item;
    if (s->sel < s->top)
        s->top = s->sel;
    else if (s->sel >= s->top + s->rows)
        s->top = s->sel - s->rows + 1;
    UiScroll_Clamp(s);
}

static void Arrow(int cx, int cy, int dir, u8 col)     // small filled triangle, dir -1 up / +1 down
{
    for (int k = 0; k < 3; k++)
        Text_FillRect(cx - k, cy + dir * (k - 1), 2 * k + 1, 1, col);
}

void UiScroll_DrawBar(const UiScroll *s)
{
    int bx = BarX(s), h = BarH(s);
    Text_FillRect(bx, s->y, UI_SCROLL_BAR_W, h, s->bg);
    if (!UiScroll_Needed(s))
        return;
    Text_Pill(bx, s->y, UI_SCROLL_BAR_W, h, TC_CHIP_OFF, TC_CHIP_EDGE);
    int cx = bx + UI_SCROLL_BAR_W / 2;
    Arrow(cx, s->y + ARROW_H / 2, -1, s->top ? TC_GOLD : TC_CHIP_EDGE);
    Arrow(cx, s->y + h - ARROW_H / 2 - 1, 1, s->top < MaxTop(s) ? TC_GOLD : TC_CHIP_EDGE);
    int ty, th;
    ThumbSpan(s, &ty, &th);
    Text_FillRect(bx + 2, ty, UI_SCROLL_BAR_W - 4, th, TC_GOLD);
}

static bool SetTop(UiScroll *s, int top)
{
    if (top < 0) top = 0;
    if (top > MaxTop(s)) top = MaxTop(s);
    if (top == s->top)
        return false;
    s->top = (u16)top;
    return true;
}

int UiScroll_Touch(UiScroll *s, const UiTouch *t)
{
    int bx = BarX(s), h = BarH(s);
    if (t->down) {
        s->moved = false;
        s->mode = MODE_IDLE;
        if (UiScroll_Needed(s) && Ui_In(t->x, t->y, bx - 3, s->y, UI_SCROLL_BAR_W + 6, h)) {
            int ty, th;
            ThumbSpan(s, &ty, &th);
            if (t->y < s->y + ARROW_H)
                return SetTop(s, s->top - 1) ? UI_SCROLL_MOVED : UI_SCROLL_NONE;
            if (t->y >= s->y + h - ARROW_H)
                return SetTop(s, s->top + 1) ? UI_SCROLL_MOVED : UI_SCROLL_NONE;
            if (t->y >= ty && t->y < ty + th) {
                s->mode = MODE_THUMB;
                s->grabY = (s16)t->y;
                s->grabTop = s->top;
                return UI_SCROLL_NONE;
            }
            return SetTop(s, s->top + (t->y < ty ? -s->rows : s->rows)) ? UI_SCROLL_MOVED : UI_SCROLL_NONE;
        }
        if (Ui_In(t->x, t->y, s->x, s->y, UiScroll_RowW(s), h)) {
            s->mode = MODE_ROWS;
            s->grabY = (s16)t->y;
            s->grabTop = s->top;
        }
        return UI_SCROLL_NONE;
    }
    if (t->held && s->mode == MODE_THUMB) {
        int ty, th;
        ThumbSpan(s, &ty, &th);
        int track = h - 2 * ARROW_H - th, mt = MaxTop(s);
        int top = track > 0 ? s->grabTop + (t->y - s->grabY) * mt / track : s->grabTop;
        return SetTop(s, top) ? UI_SCROLL_MOVED : UI_SCROLL_NONE;
    }
    if (t->held && s->mode == MODE_ROWS) {
        int dy = t->y - s->grabY;
        if (dy > 4 || dy < -4)
            s->moved = true;
        if (s->moved && UiScroll_Needed(s))
            return SetTop(s, s->grabTop - dy / s->rowH) ? UI_SCROLL_MOVED : UI_SCROLL_NONE;
        return UI_SCROLL_NONE;
    }
    if (t->up && s->mode == MODE_ROWS) {
        s->mode = MODE_IDLE;
        if (s->moved)
            return UI_SCROLL_NONE;
        int i = s->top + (s->grabY - s->y) / s->rowH;
        if (i < s->count) {
            s->sel = (u16)i;
            return UI_SCROLL_PICKED;
        }
        return UI_SCROLL_NONE;
    }
    if (t->up)
        s->mode = MODE_IDLE;
    return UI_SCROLL_NONE;
}

int UiScroll_Nav(UiScroll *s, u16 nav)
{
    static const UiScroll *sOf;                     // the list whose key is held, for how long
    static u16 sKey;
    static u8 sT;
    u16 k = nav & (KEY_UP | KEY_DOWN);
    if (k) {
        sOf = s;
        sKey = k & KEY_DOWN ? KEY_DOWN : KEY_UP;
        sT = 0;
    } else {
        if (sOf != s)
            return UI_SCROLL_NONE;
        if (!(keysHeld() & sKey)) {
            sOf = NULL;
            return UI_SCROLL_NONE;
        }
        if (++sT < 20)
            return UI_SCROLL_NONE;
        sT = 16;                                    // after a third of a second, 15 a second
    }
    int to = (int)s->sel + (sKey == KEY_DOWN ? 1 : -1);
    if (to < 0 || to >= s->count)
        return UI_SCROLL_NONE;
    UiScroll_Show(s, to);
    return UI_SCROLL_PICKED;
}
