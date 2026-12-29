#include "ui_keys.h"
#include <stdio.h>
#include <string.h>

#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"

static const char *const kRows[4] = { "ABCDEFGHIJK", "LMNOPQRSTUV", "WXYZ.,!?'-:", "0123456789&" };
static const char *const kCodeRows[3] = { "0123456789A", "BCDEFGHJKMN", "PQRSTVWXYZ" };   // Crockford base32
#define COLS   11
#define KEY_X0 18
#define KEY_W  20
#define KEY_H  18
#define FIELD_DY 12             // field below the title
#define KEYS_DY  32             // first key row below y0
#define FN_W   52
#define FN_DX  56
#define CFN_W  70               // code keys: three wider function keys
#define CFN_DX 74
static const char *const kFn[4] = { "aA", "Space", "Del", "Done" };
static const char *const kCodeFn[3] = { "Clear", "Del", "Done" };
enum { FN_CASE, FN_SPACE, FN_DEL, FN_DONE, FN_CLEAR };

static int Rows(const UiKeys *k) { return k->code ? 3 : 4; }
static int RowW(const UiKeys *k, int r) { return r < Rows(k) ? (int)strlen(k->code ? kCodeRows[r] : kRows[r]) : k->code ? 3 : 4; }
static int FnX(const UiKeys *k, int i) { return KEY_X0 + i * (k->code ? CFN_DX : FN_DX); }
static int FnW(const UiKeys *k) { return k->code ? CFN_W : FN_W; }
static int FnY(const UiKeys *k, int y0) { return y0 + KEYS_DY + Rows(k) * KEY_H + 2; }
static int FnId(const UiKeys *k, int i)
{
    static const u8 kCodeIds[3] = { FN_CLEAR, FN_DEL, FN_DONE };
    return k->code ? kCodeIds[i] : i;
}

void UiKeys_Open(UiKeys *k, char *buf, u8 max, const char *title)
{
    k->buf = buf;
    k->max = max;
    k->key = 0;
    k->title = title;
    k->lower = buf[0] != 0;                         // capital first, then lower case (as charsel)
    k->code = false;
}

void UiKeys_OpenCode(UiKeys *k, char *buf, u8 max, const char *title)
{
    UiKeys_Open(k, buf, max, title);
    k->lower = false;
    k->code = true;
}

static char KeyChar(const UiKeys *k, int key)
{
    if (k->code)
        return kCodeRows[key / COLS][key % COLS];
    char ch = kRows[key / COLS][key % COLS];
    if (k->lower && ch >= 'A' && ch <= 'Z')
        ch += 32;
    return ch;
}

static void Key(const UiKeys *k, int x, int y, int w, const char *s, bool on, bool done)
{
    if (k->paper) {                                     // Done is brass once there is something to send
        Part_Button(x, y, w, s, on || (done && (k->code ? (int)strlen(k->buf) == k->max : k->buf[0] != 0)), on ? TC_GOLD : PC_FOLD);
        return;
    }
    Text_Pill(x, y, w, KEY_H - 2, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(x + w / 2, y + 2, s, done ? TC_GREEN : TC_WHITE);
}

void UiKeys_Draw(const UiKeys *k, int y0)
{
    char b[48];
    if (k->paper) {
        Part_Paper(1, y0 - 5, 252, KEYS_DY + (Rows(k) + 1) * KEY_H + 9);
        Text_SetFlat(true);
    } else
        Text_FillRect(0, y0, 256, KEYS_DY + 5 * KEY_H + 6, TC_CLEAR);
    Text_Draw(8, y0, k->title ? k->title : "", k->paper ? PC_INK : TC_GOLD);
    snprintf(b, sizeof b, "%u/%u", (unsigned)strlen(k->buf), k->max);
    Text_DrawRight(248, y0, b, TC_MUTED);
    if (k->paper) {
        Text_FillRect(6, y0 + FIELD_DY, 242, 17, TC_WHITE);
        Text_FillRect(6, y0 + FIELD_DY, 242, 1, TC_MUTED);
        Text_FillRect(6, y0 + FIELD_DY, 1, 17, TC_MUTED);
        Part_Dith(7, y0 + FIELD_DY + 1, 241, 2, PC_FOLD, 2);
    } else
        Text_Pill(6, y0 + FIELD_DY, 244, 17, TC_CHIP_OFF, TC_GOLD);
    if (k->code) {                                  // a code reads in groups of 6, like the Code tab shows it
        int o = 0, n = (int)strlen(k->buf);
        for (int i = 0; i < n && o < (int)sizeof b - 3; i++) {
            if (i && i % 6 == 0)
                b[o++] = ' ';
            b[o++] = k->buf[i];
        }
        if (n < k->max)
            b[o++] = '_';
        b[o] = 0;
    } else {
        snprintf(b, sizeof b, "%s_", k->buf);
    }
    int w = Text_Width(b);
    Text_Draw(w > 236 ? 248 - w : 10, y0 + FIELD_DY + 2, b, k->paper ? PC_INK : TC_WHITE);   // the end of a long note stays in view
    Text_SetFlat(false);
    for (int r = 0; r < Rows(k); r++)
        for (int i = 0; i < RowW(k, r); i++) {
            int key = r * COLS + i, x = KEY_X0 + i * KEY_W, y = y0 + KEYS_DY + r * KEY_H;
            char ch[2] = { KeyChar(k, key), 0 };
            Key(k, x, y, KEY_W - 2, ch, key == k->key, false);
        }
    for (int i = 0; i < RowW(k, Rows(k)); i++) {
        int key = Rows(k) * COLS + i, x = FnX(k, i), y = FnY(k, y0);
        bool done = FnId(k, i) == FN_DONE;
        Key(k, x, y, FnW(k), done && k->done ? k->done : k->code ? kCodeFn[i] : kFn[i], key == k->key, done && !k->doneOff);
    }
}

static int Press(UiKeys *k, int key)
{
    int n = (int)strlen(k->buf);
    if (key < Rows(k) * COLS) {
        char ch = KeyChar(k, key);
        if (n >= k->max)
            return UIKEYS_NONE;
        k->buf[n] = ch;
        k->buf[n + 1] = 0;
        if (n == 0 && !k->code)
            k->lower = true;
        return UIKEYS_TYPED;
    }
    switch (FnId(k, key - Rows(k) * COLS)) {
    case FN_CASE:
        k->lower = !k->lower;
        return UIKEYS_TYPED;
    case FN_SPACE:
        if (n == 0 || n >= k->max || k->buf[n - 1] == ' ')
            return UIKEYS_NONE;
        k->buf[n] = ' ';
        k->buf[n + 1] = 0;
        return UIKEYS_TYPED;
    case FN_DEL:
        if (n)
            k->buf[n - 1] = 0;
        if (n <= 1)
            k->lower = false;
        return UIKEYS_TYPED;
    case FN_CLEAR:
        k->buf[0] = 0;
        return UIKEYS_TYPED;
    default:
        while (n && k->buf[n - 1] == ' ')
            k->buf[--n] = 0;
        return UIKEYS_DONE;
    }
}

int UiKeys_Touch(UiKeys *k, int y0, int px, int py)
{
    for (int r = 0; r < Rows(k); r++)
        for (int i = 0; i < RowW(k, r); i++)
            if (Ui_In(px, py, KEY_X0 + i * KEY_W, y0 + KEYS_DY + r * KEY_H, KEY_W - 2, KEY_H - 2)) {
                k->key = (s8)(r * COLS + i);
                return Press(k, k->key);
            }
    for (int i = 0; i < RowW(k, Rows(k)); i++)
        if (Ui_In(px, py, FnX(k, i), FnY(k, y0), FnW(k), KEY_H - 2)) {
            k->key = (s8)(Rows(k) * COLS + i);
            return Press(k, k->key);
        }
    return UIKEYS_NONE;
}

int UiKeys_Nav(UiKeys *k, u16 down)
{
    int R = Rows(k), fn = R * COLS;
    if (down & KEY_B)
        return Press(k, fn + RowW(k, R) - 1);       // Done
    if (down & KEY_A)
        return Press(k, k->key);
    int r = k->key / COLS, i = k->key % COLS, was = k->key;
    if (k->key >= fn) {
        r = R;
        i = k->key - fn;
    }
    int w = RowW(k, r);
    if (down & KEY_LEFT) i = (i + w - 1) % w;
    if (down & KEY_RIGHT) i = (i + 1) % w;
    if (down & KEY_UP) r = (r + R) % (R + 1);
    if (down & KEY_DOWN) r = (r + 1) % (R + 1);
    if ((down & (KEY_UP | KEY_DOWN)) && r == R && RowW(k, r) < COLS)   // onto the function keys: the one below
        i = i * RowW(k, R) / COLS;
    else if ((down & (KEY_UP | KEY_DOWN)) && w < COLS && r < R)       // off them: the keys above
        i = i * COLS / w + COLS / (2 * w);
    if (i >= RowW(k, r)) i = RowW(k, r) - 1;
    k->key = (s8)(r < R ? r * COLS + i : fn + i);
    return k->key != was ? UIKEYS_TYPED : UIKEYS_NONE;
}
