// The elements on the pages (docs/ELEMENTS.md): their names and small signs
#include "data_types.h"
#include "text.h"
#include "ui_common.h"

const char *Ui_ElemName(u8 e)
{
    static const char *const k[ELEM_COUNT] = { "", "Fire", "Cold", "Lightning", "Poison", "Necrotic", "Holy", "Bleed" };
    return e < ELEM_COUNT ? k[e] : "";
}

// a 9 x 9 sign in the page's own text colours; paper: the journal's inks (cold is TC_RARE there, TC_BLUE on dark pages)
void Ui_ElemIcon(int x, int y, u8 e, bool paper)
{
    static const char kArt[ELEM_COUNT][UI_ELEM_PX][UI_ELEM_PX + 1] = {
        [ELEM_FIRE] = { "....X....", "...XRX...", "...XRRX..", "..XRRRX..", ".XRRGRRX.", ".XRGGGRX.", ".XRGWGRX.", "..XRGRX..", "...XXX..." },
        [ELEM_COLD] = { "....C....", ".C..C..C.", "..C.C.C..", "...CWC...", "CCCWWWCCC", "...CWC...", "..C.C.C..", ".C..C..C.", "....C...." },
        [ELEM_LIGHTNING] = { "....XXXX.", "...XGGX..", "..XGGX...", ".XGGXXX..", ".XGGGGX..", "..XXGX...", "..XGX....", ".XGX.....", ".XX......" },
        [ELEM_POISON] = { "...XXX...", "...XWX...", "...XWX...", "..XWWWX..", ".XWEEEWX.", "XWEEWEEWX", "XEEEEEEEX", "XEEEEEEEX", ".XXXXXXX." },
        [ELEM_NECROTIC] = { ".XXXXXXX.", "XWWWWWWWX", "XWPPWPPWX", "XWPPWPPWX", "XWWWPWWWX", ".XWWWWWX.", ".XWXWXWX.", ".XWXWXWX.", "..XXXXX.." },
        [ELEM_HOLY] = { "....X....", ".X.XGX.X.", "..XGGGX..", ".XGGWGGX.", "XGGWWWGGX", ".XGGWGGX.", "..XGGGX..", ".X.XGX.X.", "....X...." },
        [ELEM_BLEED] = { "....X....", "...XRX...", "...XRX...", "..XRRRX..", ".XRRRRRX.", ".XRWRRRX.", ".XRWRRRX.", "..XRRRX..", "...XXX..." },
    };
    if (!e || e >= ELEM_COUNT)
        return;
    for (int r = 0; r < UI_ELEM_PX; r++)
        for (int c = 0; c < UI_ELEM_PX; c++) {
            char q = kArt[e][r][c];
            u8 col = q == 'X' ? TC_SHADOW : q == 'R' ? TC_RED : q == 'G' ? TC_GOLD : q == 'W' ? TC_WHITE : q == 'E' ? TC_GREEN :
                     q == 'P' ? TC_EPIC : q == 'C' ? (paper ? TC_RARE : TC_BLUE) : TC_CLEAR;
            if (col != TC_CLEAR)
                Text_FillRect(x + c, y + r, 1, 1, col);
        }
}

// one side of a monster's elements: the word, or an arrow (small) where there's no room for it, then the signs. Its end
int Ui_ElemRow(int x, int y, u8 bits, bool resists, bool small)
{
    if (!bits)
        return x;
    u8 col = resists ? TC_RED : TC_GREEN;
    if (small) {
        for (int i = 0; i < 3; i++)
            Text_FillRect(x + 2 - i, y + (resists ? 5 - i : 2 + i), 1 + 2 * i, 1, col);
        x += 7;
    } else {
        const char *s = resists ? "Resists" : "Weak";
        Text_SetSmall(true);
        Text_Draw(x, y + 1, s, col);
        x += Text_Width(s) + 2;
        Text_SetSmall(false);
    }
    for (u8 e = 1; e < ELEM_COUNT; e++)
        if (bits & ELEM_BIT(e)) {
            Ui_ElemIcon(x, y, e, true);
            x += UI_ELEM_PX + 1;
        }
    return x + 4;
}
