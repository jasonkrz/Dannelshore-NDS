// The drawn places' shared parts: ui_parts.h.
#include <stdio.h>
#include <string.h>

#include "enhance.h"
#include "inventory.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_parts.h"
#include "ui_slots.h"
#include "gen/assets.h"

u8 Part_Rarity(u8 rarity, bool paper)
{
    return rarity == 0 ? (paper ? PC_INK : TC_WHITE) : rarity == 1 ? TC_GREEN : Text_RarityColor(rarity);
}

void Part_Dith(int x, int y, int w, int h, u8 col, int k)
{
    static const u8 kB[2][2] = { { 0, 2 }, { 3, 1 } };
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            if (kB[yy & 1][xx & 1] < k)
                Text_FillRect(xx, yy, 1, 1, col);
}

void Part_Grain(int x, int y, int w, int h, bool shade)
{
    u8 lo = shade ? TC_MUTED : PC_FOLD, hi = shade ? PC_PAPER : TC_WHITE;
    for (int r = 0; r < h; r++) {                       // short fibres, the same ones every time
        u32 q = (u32)(r * 2654435761u) ^ (u32)(x * 40503u);
        for (int c = 2 + (q >> 28); c < w - 5; c += 12 + (q >> 26)) {
            q = q * 1664525u + 1013904223u;
            Text_FillRect(x + c, y + r, 1 + (q >> 31), 1, (q >> 20 & 7) ? hi : lo);
        }
    }
    int m = h > 40 ? 5 : 2;                             // lit from the upper left, darker to the lower right
    Part_Dith(x + 1, y + 1, w * 2 / 3, m - 1, hi, 2);
    Part_Dith(x + 1, y + 1, m - 1, h * 2 / 3, hi, 2);
    Part_Dith(x + w / 3, y + h - m, w - w / 3 - 1, m - 1, lo, 2);
    Part_Dith(x + w - m, y + h / 3, m - 1, h - h / 3 - 1, lo, 2);
}

void Part_Swap(void)
{
    swiWaitForVBlank();
    oamUpdate(&oamSub);
    Text_Flush();
}

void Part_Plate(int x, int y, int w, int h, u8 col, u8 edge)
{
    bool paper = col == PC_PAPER, brass = col == PC_BRASS;
    u8 hi = paper ? TC_WHITE : brass ? TC_GOLD : PC_BRASS, lo = paper ? PC_FOLD : brass ? PC_WOOD : PC_DARK;
    Text_Pill(x, y, w, h, col, edge);
    Part_Dith(x + 2, y + h - 5, w - 4, 2, lo, 1);
    Part_Dith(x + 2, y + h - 3, w - 4, 2, lo, 2);
    Text_FillRect(x + 2, y + 1, w - 4, 1, hi);
    Part_Dith(x + 2, y + 2, w - 4, 2, hi, 1);
}

void Part_Paper(int x, int y, int w, int h)
{
    Text_FillRect(x + 2, y + 2, w, h, PC_DARK);
    Text_FillRect(x, y, w, h, PC_PAPER);
    Part_Grain(x, y, w, h, false);
    Text_FillRect(x, y, w, 1, TC_WHITE);
    Text_FillRect(x, y, 1, h, TC_WHITE);
    Text_FillRect(x + w - 1, y, 1, h, PC_FOLD);
    Text_FillRect(x, y + h - 1, w, 1, PC_FOLD);
}

void Part_Button(int x, int y, int w, const char *label, bool on, u8 edge)
{
    Text_FillRect(x + 1, y + 15, w - 1, 1, PC_DARK);
    Part_Plate(x, y, w, 15, on ? PC_BRASS : PC_WOOD, edge ? edge : on ? TC_GOLD : PC_BRASS);
    Text_DrawCentered(x + w / 2, y + 1, label, on ? TC_WHITE : PC_FOLD);
}

void Part_Seal(int cx, int cy, int r, bool broken)
{
    static const u8 kLeaf[7] = { 0x08, 0x2A, 0x7F, 0x3E, 0x1C, 0x2A, 0x08 };
    u8 wax = broken ? TC_MUTED : PC_WAX, hi = broken ? PC_FOLD : TC_RED;
    static const s8 kDrip[4][2] = { { -1, -3 }, { 1, 2 }, { 2, 1 }, { -3, 1 } };
    for (int pass = 0; pass < 2; pass++)                // the disc, then the pressed ring in it
        for (int dy = -r; dy <= r; dy++) {
            int q = pass ? r - 2 : r, dx = 0;
            if (dy < -q || dy > q)
                continue;
            while ((dx + 1) * (dx + 1) + dy * dy <= q * q + q)
                dx++;
            Text_FillRect(cx - dx, cy + dy, 2 * dx + 1, 1, wax);
            if (pass) {
                Text_FillRect(cx - dx, cy + dy, 1, 1, hi);
                Text_FillRect(cx + dx, cy + dy, 1, 1, hi);
            }
        }
    for (int i = 0; i < 4; i++) {
        int ex = kDrip[i][0] * (i < 2 ? r - 1 : 1), ey = kDrip[i][1] * (i < 2 ? 1 : r - 1);
        Text_FillRect(cx + ex - 1, cy + ey - 1, 3, 3, wax);
    }
    for (int y = 0; y < 7; y++)
        for (int x = 0; x < 7; x++)
            if (kLeaf[y] & (0x40 >> x))
                Text_FillRect(cx - 3 + x, cy - 3 + y, 1, 1, hi);
    if (broken)
        for (int i = 0; i <= 2 * r; i++)
            Text_FillRect(cx + ((i >> 1) & 1), cy - r + i, 1 + (i & 1), 1, PC_PAPER);
}

void Part_Small(int x, int y, const char *s, u8 col)
{
    Text_SetSmall(true);
    Text_Draw(x, y, s, col);
    Text_SetSmall(false);
}
void Part_SmallR(int x, int y, const char *s, u8 col)
{
    Text_SetSmall(true);
    Text_DrawRight(x, y, s, col);
    Text_SetSmall(false);
}
void Part_SmallC(int x, int y, const char *s, u8 col)
{
    Text_SetSmall(true);
    Text_DrawCentered(x, y, s, col);
    Text_SetSmall(false);
}

int Part_BigW(const char *s) { return Text_Width(s) * 2; }

void Part_Big(int cx, int y, const char *s, u8 col)
{
    int x = cx - Part_BigW(s) / 2;
    for (; *s; s++) {
        int g = Text_GlyphIndex((u8)*s);
        for (int r = 0; r < 12; r++)
            for (int b = 0; b < 8; b++)
                if (gFontRows[g * 12 + r] & (0x80 >> b))
                    Text_FillRect(x + b * 2, y + r * 2, 2, 2, col);
        x += gFontAdvance[g] * 2;
    }
}

bool Part_Run(const UiTouch *t, int x, int y, int w, int h)
{
    static s16 sX, sY;                                  // the button held, and for how long
    static u8 sN;
    if (t->down && Ui_In(t->x, t->y, x, y, w, h)) {
        sX = (s16)x;
        sY = (s16)y;
        sN = 0;
        return true;
    }
    if (!t->held || t->down || sX != x || sY != y)
        return false;
    if (!Ui_In(t->x, t->y, x - 4, y - 4, w + 8, h + 8)) {
        sX = -1;
        return false;
    }
    if (++sN < 24)
        return false;
    sN = sN >= 90 ? 88 : sN;                            // (faster after a second)
    return sN >= 80 ? !(sN & 1) : !(sN & 3);
}

// ------------------------------------------------------------------ pockets

void Pockets_Build(UiPockets *p)
{
    int per = p->cols * p->rows;
    for (int pass = 0; pass < 2; pass++) {              // (again when the page is past the end)
        int n = 0, from = p->page * per;
        memset(p->at, 0xFF, sizeof p->at);
        for (int k = 0; k < INV_TABS; k++) {
            u8 tab = Inv_TabAt(k);
            if (p->cat && p->cat != tab + 1)
                continue;
            for (int i = 0; i < gInv.capacity[tab]; i++) {
                if (gInv.slot[tab][i].item == ITEM_EMPTY || !gInv.slot[tab][i].count || (p->keep && !p->keep(tab, (u8)i)))
                    continue;
                if (n >= from && n < from + per)
                    p->at[n - from] = (u16)(tab << 8 | i);
                n++;
            }
        }
        p->count = (u16)n;
        p->pages = (u8)(n ? (n + per - 1) / per : 1);
        if (p->page < p->pages)
            break;
        p->page = (u8)(p->pages - 1);
    }
}

static void PocketAt(const UiPockets *p, int c, int *x, int *y)
{
    *x = p->x + c % p->cols * p->dx;
    *y = p->y + c / p->cols * p->dy;
}

void Pockets_Hide(const UiPockets *p)
{
    for (int c = 0; c < p->cols * p->rows; c++) {
        SubGfx_SetWell((u8)(p->cell0 + c), 0, 0, WELL_HIDE);
        SubGfx_HideCell((u8)(p->cell0 + c));
    }
}

void Pockets_Draw(UiPockets *p)
{
    char b[12];
    Pockets_Build(p);
    for (int c = 0; c < p->cols * p->rows; c++) {
        int x, y;
        PocketAt(p, c, &x, &y);
        Text_FillRect(x - 2, y - 2, POCKET + 4, POCKET + 4, TC_CLEAR);
        if (p->at[c] == 0xFFFF) {
            SubGfx_SetWell((u8)(p->cell0 + c), x, y, 0xFF);
            SubGfx_HideCell((u8)(p->cell0 + c));
            UiSlot_Ring(x, y, POCKET, PC_WOOD);
            continue;
        }
        u8 tab = (u8)(p->at[c] >> 8), idx = (u8)p->at[c], m = p->mark ? p->mark(tab, idx) : PMARK_NONE;
        const ItemStack *st = &gInv.slot[tab][idx];
        UiSlot_Ring(x - 1, y - 1, POCKET + 2, m == PMARK_SEL || m == PMARK_IN ? TC_GOLD : PC_BRASS);
        SubGfx_SetWell((u8)(p->cell0 + c), x, y, m == PMARK_OFF ? 0xFF : gItems[st->item].rarity);
        SubGfx_SetCellBigEx((u8)(p->cell0 + c), st->item, x + 3, y + 3, 2, m == PMARK_IN || m == PMARK_OFF);
        if (st->count > 1) {
            Ui_FormatShort(b, sizeof b, st->count);
            Text_SetSmall(true);
            Text_DrawOutlinedRight(x + POCKET + 1, y + 23, b, PC_DARK, TC_WHITE);
            Text_SetSmall(false);
        }
        if (m == PMARK_IN)
            UiSlot_Badge(x + 21, y + 1, true);
        Focus_Add(x, y, POCKET, POCKET);
    }
    bool more = p->pages > 1;                           // the pager: arrows go round at the ends
    Text_FillRect(p->pageX0, p->pageY, 14, 12, TC_CLEAR);
    Text_FillRect(p->pageX1, p->pageY, 14, 12, TC_CLEAR);
    if (more) {
        static const char *const kA[2] = { "<", ">" };
        for (int k = 0; k < 2; k++) {
            int x = k ? p->pageX1 : p->pageX0;
            Part_Plate(x, p->pageY, 14, 12, PC_WOOD, TC_GOLD);
            Text_DrawCentered(x + 7, p->pageY, kA[k], TC_GOLD);
            Focus_Add(x, p->pageY, 14, 12);
        }
    }
}

int Pockets_Touch(UiPockets *p, const UiTouch *t, u8 *tab, u8 *idx)
{
    int per = p->cols * p->rows, turn = 0;
    if (p->pages > 1) {
        if (Part_Run(t, p->pageX1 - 3, p->pageY - 4, 20, 20))
            turn = 1;
        else if (Part_Run(t, p->pageX0 - 3, p->pageY - 4, 20, 20))
            turn = -1;
    }
    if (!turn && p->held) {
        int mx = t->x - p->downX, my = t->y - p->downY;
        if (t->held && (mx > 24 || mx < -24)) {         // a swipe turns the page
            p->held = 0;
            if (p->pages < 2)
                return POCKET_WAIT;
            turn = mx < 0 ? 1 : -1;
        } else if (t->held || !t->up) {
            for (int c = 0; c < per && t->held && p->held < 255 && ++p->held == UIHOLD_FRAMES; c = per) {
                int x, y;
                for (int k = 0; k < per; k++) {
                    PocketAt(p, k, &x, &y);
                    if (p->at[k] == 0xFFFF || !Ui_In(p->downX, p->downY, x - 2, y - 2, p->dx, p->dy))
                        continue;
                    u8 tb = (u8)(p->at[k] >> 8), i = (u8)p->at[k];
                    p->held = 0;
                    UiTip_ShowEnh(gInv.slot[tb][i].item, Inv_Enh(tb, i), x, y, POCKET, 44, -1, 0);
                    return POCKET_WAIT;
                }
            }
            if (!t->held)
                p->held = 0;
            return POCKET_WAIT;
        } else {
            p->held = 0;
            if (mx > 8 || mx < -8 || my > 12 || my < -12)
                return POCKET_WAIT;
            for (int k = 0; k < per; k++) {
                int x, y;
                PocketAt(p, k, &x, &y);
                if (p->at[k] != 0xFFFF && Ui_In(p->downX, p->downY, x - 2, y - 2, p->dx, p->dy)) {
                    *tab = (u8)(p->at[k] >> 8);
                    *idx = (u8)p->at[k];
                    return POCKET_PICK;
                }
            }
            return POCKET_WAIT;
        }
    }
    if (turn) {
        p->page = (u8)((p->page + p->pages + turn) % p->pages);
        Sfx_Play(SND_CURSOR);
        return POCKET_PAGE;
    }
    if (t->down && Ui_In(t->x, t->y, p->x - 2, p->y - 2, p->cols * p->dx, p->rows * p->dy)) {
        p->downX = (s16)t->x;
        p->downY = (s16)t->y;
        p->held = 1;
        return POCKET_WAIT;
    }
    return POCKET_NONE;
}

// ------------------------------------------------------------------ the D-pad's cursor

#define FOCUS_MAX 52            // the bug report's keyboard
static struct { s16 x, y; u8 w, h; } sF[FOCUS_MAX];
static u8 sFN;
static s16 sFX = -1, sFY;                               // the middle of what the cursor is on (-1: not used yet)

void Focus_Reset(void) { sFX = -1; }
void Focus_Begin(void) { sFN = 0; }
void Focus_Where(int *x, int *y) { *x = sFX; *y = sFY; }
void Focus_To(int x, int y) { sFX = (s16)x; sFY = (s16)y; }

void Focus_Add(int x, int y, int w, int h)
{
    if (sFN < FOCUS_MAX) {
        sF[sFN].x = (s16)x;
        sF[sFN].y = (s16)y;
        sF[sFN].w = (u8)w;
        sF[sFN++].h = (u8)h;
    }
}

static int FocusAt(void)                                // the stop under the cursor, else the nearest
{
    int best = -1, bestD = 1 << 30;
    for (int i = 0; i < sFN && sFX >= 0; i++) {
        int dx = sF[i].x + sF[i].w / 2 - sFX, dy = sF[i].y + sF[i].h / 2 - sFY, d = dx * dx + dy * dy;
        if (d < bestD) {
            best = i;
            bestD = d;
        }
    }
    return best;
}

void Focus_Draw(void)
{
    int i = FocusAt();
    if (i < 0)
        return;
    int x = sF[i].x - 2, y = sF[i].y - 2, w = sF[i].w + 4, h = sF[i].h + 4;
    for (int k = 0; k < 2; k++) {                       // brackets at the corners, over anything
        u8 c = k ? TC_WHITE : PC_DARK;
        int o = k ? 0 : 1;
        for (int q = 0; q < 4; q++) {
            int cx = q & 1 ? x + w - 6 : x, cy = q & 2 ? y + h - 1 : y;
            Text_FillRect(cx + o, cy + o, 6, 1, c);
            Text_FillRect((q & 1 ? x + w - 1 : x) + o, (q & 2 ? y + h - 6 : y) + o, 1, 6, c);
        }
    }
}

int Focus_Nav(u16 nav, UiTouch *t)
{
    if (!(nav & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A)) || !sFN)
        return FOCUS_NONE;
    int at = FocusAt();
    if (at < 0) {                                       // the first press shows it
        sFX = (s16)(sF[0].x + sF[0].w / 2);
        sFY = (s16)(sF[0].y + sF[0].h / 2);
        return FOCUS_MOVED;
    }
    int cx = sF[at].x + sF[at].w / 2, cy = sF[at].y + sF[at].h / 2;
    if (nav & KEY_A) {
        *t = (UiTouch){ .down = true, .x = cx, .y = cy };
        return FOCUS_PRESS;
    }
    int dx = (nav & KEY_RIGHT) ? 1 : (nav & KEY_LEFT) ? -1 : 0, dy = dx ? 0 : (nav & KEY_DOWN) ? 1 : -1;
    int best = -1, bestS = 0;
    for (int i = 0; i < sFN; i++) {
        int ex = sF[i].x + sF[i].w / 2 - cx, ey = sF[i].y + sF[i].h / 2 - cy;
        int along = dx ? ex * dx : ey * dy, across = dx ? (ey < 0 ? -ey : ey) : (ex < 0 ? -ex : ex);
        if (i == at || along <= 2)
            continue;
        int s = along + 2 * across;
        if (best < 0 || s < bestS) {
            best = i;
            bestS = s;
        }
    }
    if (best < 0)
        return FOCUS_NONE;
    sFX = (s16)(sF[best].x + sF[best].w / 2);
    sFY = (s16)(sF[best].y + sF[best].h / 2);
    Sfx_Play(SND_CURSOR);
    return FOCUS_MOVED;
}

// ------------------------------------------------------------------ a number

#define AKEY_Y(r) (AMT_Y + 36 + (r) * 19)
static const char *const kAKeys[10] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" };

void Amount_Draw(const UiAmount *a)
{
    char b[24], n[16];
    Text_FillRect(AMT_X - 2, AMT_Y - 2, 141, 103, TC_CLEAR);
    Part_Paper(AMT_X, AMT_Y, 136, 100);
    Text_SetFlat(true);
    Text_DrawEllipsis(AMT_X + 6, AMT_Y + 3, 124, a->title, a->titleCol);
    Text_FillRect(AMT_X + 26, AMT_Y + 17, 84, 15, TC_WHITE);
    Text_FillRect(AMT_X + 26, AMT_Y + 17, 84, 1, TC_MUTED);
    Ui_FormatThousands(n, sizeof n, a->val);
    snprintf(b, sizeof b, a->meso ? "\x80%s" : "%s", n);
    Text_DrawCentered(AMT_X + 68, AMT_Y + 19, b, a->typed ? PC_WAX : PC_INK);
    Text_SetFlat(false);
    Part_Button(AMT_X + 5, AMT_Y + 17, 18, "-", a->val > a->min, 0);
    Part_Button(AMT_X + 113, AMT_Y + 17, 18, "+", a->val < a->max, 0);
    Focus_Add(AMT_X + 5, AMT_Y + 17, 18, 15);
    Focus_Add(AMT_X + 113, AMT_Y + 17, 18, 15);
    for (int k = 0; k < 10; k++) {
        int x = AMT_X + 5 + k % 5 * 26, y = AKEY_Y(k / 5);
        Part_Button(x, y, 22, kAKeys[k], false, PC_FOLD);
        Focus_Add(x, y, 22, 15);
    }
    const char *q[4] = { "Del", "Half", a->all, "OK" };
    for (int k = 0; k < 4; k++) {
        int x = AMT_X + 5 + k * 32;
        Part_Button(x, AKEY_Y(2), 30, q[k], k == 3, 0);
        Focus_Add(x, AKEY_Y(2), 30, 15);
    }
}

static void AmountStep(UiAmount *a, int d)
{
    u32 v = a->val;
    if (a->steps) {
        v = d > 0 ? a->max : a->min;
        if (d > 0) {
            for (int k = 0; k < a->stepN; k++)
                if (a->steps[k] > a->val) { v = a->steps[k]; break; }
        } else {
            for (int k = a->stepN - 1; k >= 0; k--)
                if (a->steps[k] < a->val) { v = a->steps[k]; break; }
        }
    } else {
        u32 by = a->run > 20 ? 10 : 1;
        v = d > 0 ? (a->max - v > by ? v + by : a->max) : (v > a->min + by ? v - by : a->min);
    }
    a->val = v > a->max ? a->max : v < a->min ? a->min : v;
}

int Amount_Touch(UiAmount *a, const UiTouch *t)
{
    for (int d = 0; d < 2; d++)
        if (Part_Run(t, AMT_X + (d ? 111 : 3), AMT_Y + 15, 22, 19)) {
            a->run = t->down ? 0 : a->run < 255 ? a->run + 1 : 255;
            u32 was = a->val;
            AmountStep(a, d ? 1 : -1);
            a->typed = false;
            return a->val != was ? AMOUNT_CHANGED : AMOUNT_NONE;
        }
    if (!t->down)
        return AMOUNT_NONE;
    for (int k = 0; k < 10; k++)
        if (Ui_In(t->x, t->y, AMT_X + 3 + k % 5 * 26, AKEY_Y(k / 5) - 2, 26, 19)) {
            u64 v = (a->typed ? (u64)a->val * 10 : 0) + (u32)((k + 1) % 10);
            a->val = v > a->max ? a->max : (u32)v;      // (under the least while typing: OK lifts it)
            a->typed = true;
            return AMOUNT_CHANGED;
        }
    for (int k = 0; k < 4; k++)
        if (Ui_In(t->x, t->y, AMT_X + 3 + k * 32, AKEY_Y(2) - 2, 32, 20)) {
            if (k == 0) {
                a->val /= 10;
                a->typed = true;
                return AMOUNT_CHANGED;
            }
            if (k < 3) {
                a->val = k == 2 ? a->max : (a->max + 1) / 2;
                a->typed = false;
            }
            if (a->val < a->min)
                a->val = a->min;
            return k == 3 ? AMOUNT_DONE : AMOUNT_CHANGED;
        }
    return AMOUNT_NONE;
}

// ------------------------------------------------------------------ what can be pressed

static UiHot sHot[FOCUS_MAX];
static u8 sHots;

void Hot_Begin(void) { sHots = 0; Focus_Begin(); }

void Hot_Add(int x, int y, int w, int h, u8 kind, int arg)
{
    if (sHots >= FOCUS_MAX)
        return;
    sHot[sHots++] = (UiHot){ (s16)x, (s16)y, (u8)w, (u8)h, kind, (s16)arg };
    Focus_Add(x, y, w, h);
}

const UiHot *Hot_At(int x, int y)
{
    const UiHot *best = NULL;
    for (int i = 0, size = 1 << 20; i < sHots; i++) {
        const UiHot *k = &sHot[i];
        int m = k->h < 12 ? 3 : 1, s = k->w * k->h;
        if (s < size && Ui_In(x, y, k->x - m, k->y - m, k->w + 2 * m, k->h + 2 * m)) {
            best = k;
            size = s;
        }
    }
    return best;
}

void Hot_Button(int x, int y, int w, const char *s, bool on, u8 edge, u8 kind, int arg)
{
    Part_Button(x, y, w, s, on, edge);
    Hot_Add(x, y, w, 15, kind, arg);
}

void Hot_Leaves(int x, int y, int at, int n, u8 kind)
{
    char b[24];
    if (n < 2)
        return;
    snprintf(b, sizeof b, "%d/%d", at + 1, n);
    Text_SetSmall(true);
    int more = Text_Width(b) + 4 - 22;                  // (three digits a side) wider: to the left, at the screen's left edge to the right
    Text_SetSmall(false);
    more = more < 0 ? 0 : more;
    int w = 40 + more;
    x -= x >= more + 2 ? more : 0;
    for (int k = 0; k < 2; k++) {
        int px = k ? x + w - 9 : x;
        Part_Plate(px, y, 9, 9, PC_WOOD, PC_BRASS);
        Part_SmallC(px + 5, y + 1, k ? ">" : "<", TC_WHITE);
        Hot_Add(px, y, 9, 9, kind, k ? 1 : -1);
    }
    Part_SmallC(x + w / 2, y + 1, b, TC_MUTED);
}

void Hot_Arrow(int x, int y, bool right, u8 kind)
{
    Part_Plate(x, y, 14, 14, PC_WOOD, TC_GOLD);
    Text_DrawCentered(x + 7, y + 1, right ? ">" : "<", TC_WHITE);
    Hot_Add(x, y, 14, 14, kind, right ? 1 : -1);
}

void Hot_Tab(int x, int w, const char *s, bool on, u8 kind, int arg)
{
    Part_Plate(x, 42, w, 14, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
    Text_SetFlat(on);
    Text_DrawCentered(x + w / 2, 43, s, on ? PC_INK : PC_FOLD);
    Text_SetFlat(false);
    Hot_Add(x, 42, w, 14, kind, arg);
}

void Part_BrassSeal(int cx, int cy, int r)
{
    for (int k = 0; k < r; k++)
        Text_Ring(cx, cy, k, PC_BRASS);
    Text_Ring(cx, cy, r, PC_WOOD);
    Text_FillRect(cx - r / 2, cy, r / 2 * 2 + 1, 1, TC_WHITE);
    Text_FillRect(cx, cy - r / 2, 1, r / 2 * 2 + 1, TC_WHITE);
}

void Part_Bar(int x, int y, int w, int h, int have, int n)
{
    int f = n > 0 ? w * (have > n ? n : have) / n : 0;
    Text_FillRect(x, y, w, h, PC_FOLD);
    Text_FillRect(x, y, f, h, have >= n ? TC_GREEN : PC_BRASS);
}

void Hot_Small(int x, int y, int w, const char *s, bool on, u8 edge, u8 kind, int arg)  // a button in the small font
{
    Text_FillRect(x + 1, y + 15, w - 1, 1, PC_DARK);
    Part_Plate(x, y, w, 15, on ? PC_BRASS : PC_WOOD, edge ? edge : on ? TC_GOLD : PC_BRASS);
    Part_SmallC(x + w / 2, y + 4, s, on ? TC_WHITE : PC_FOLD);
    Hot_Add(x, y, w, 15, kind, arg);
}

void Part_Line(int x, int y, int w, int h, bool sel)       // a line of a list on paper; the picked one lies in shade
{
    if (sel) {
        Text_FillRect(x, y, w, h - 1, PC_FOLD);
        Text_FillRect(x, y, 2, h - 1, PC_WOOD);
    } else
        Text_FillRect(x + 2, y + h - 1, w - 4, 1, PC_FOLD);
}
