// Hair salon
// ("Every salon should also have the other 49 plain cuts on top of those ... change the
// interface to be a mirror, close up on the face (use equipment render but with no helmet) and have a more salon UI?
// And the 'pay' or cut hair button should be a pair of scissors with a little border around it").
// A stylist NPC (npcs.json "opens": "salon") opens this page on the salon backdrop (tools/ui_backdrops.py bd_salon):
// MapleStory's Orbis salon wall mirror on the left shows your face, bareheaded (SubGfx_MirrorHead), wearing the cut and
// colour being tried; the card on the right lists the cuts (this town's own in gold, then every salon's, then all 49
// basic cuts, any gender); the scissors cut it and pay (appearance.json "salon_prices"). Leaving without cutting puts
// your hair back.
#include <stdio.h>
#include <string.h>

#include "level.h"
#include "npc.h"
#include "player.h"
#include "save.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

// = tools/ui_backdrops.py SALON_* (the mirror's glass, the card, the rail)
#define GLASS_CX   71
#define GLASS_CY   123
#define FACE_SCALE 448          // x1.75 (256 = 1x): a close-up that keeps spiky cuts inside the glass
#define FACE_DY    16           // the 46 drawn rows' middle (row 23) on the glass's centre, not the sprite's (32)
#define CARD_X     126
#define CARD_W     122
#define HEAD_Y     45
#define ROW_Y      57
#define ROW_H      13
#define ROWS       6
// (beta B59: the scissors' 32 px icon covered "Black") the colour row ends above the scissors (y 163)
#define INFO_Y     (ROW_Y + ROWS * ROW_H + 1)
#define COL_Y      (INFO_Y + 11)
#define CUT_Y      167          // the scissors' button: taller than the pills, its gold frame round the icon
#define CUT_H      24
#define CUT_X      150
#define CUT_W      34
#define BAR_X      (CARD_X + CARD_W + 1)    // the list's scrollbar, on the card's right edge
#define DRAG_PX    6
_Static_assert(COL_Y + 15 <= CUT_Y + CUT_H / 2 - 16, "the colour row runs into the scissors");

static u8 sList[LOOK_HAIR_COUNT];
static int sCount, sTop, sSel = -1;
// the list scrolls with the stylus (drag) or follows the D-pad;
// a tap that doesn't drag picks the cut under it
static bool sPress, sDrag;
static int sPressY, sPressTop;
static u8 sHere;                        // this salon's exclusive group (HAIR_SHOP_*), 0 = none (all of them)
static u8 sColour;                      // the colour being tried
static PlayerLook sOrig;
static bool sKept;

static u8 HereShop(void)
{
    u8 r = gLevel.info ? gLevel.info->regionId : 0;
    return r == 1 ? HAIR_SHOP_PERIDOT : r == 3 ? HAIR_SHOP_LEIGHWRALDI : r == 5 ? HAIR_SHOP_CRESTHILL : 0;
}

static bool Offered(const LookStyle *s)
{
    if (s->shop == HAIR_SHOP_CREATION)
        return true;                                // every basic cut, either gender
    if (!s->art || (s->gender != 2 && s->gender != sOrig.gender))
        return false;
    return s->shop == HAIR_SHOP_ANY || !sHere || s->shop == sHere;
}

static int Rank(const LookStyle *s) { return s->shop == HAIR_SHOP_CREATION ? 2 : s->shop == HAIR_SHOP_ANY ? 1 : 0; }

static void BuildList(void)
{
    sCount = 0;
    for (int rank = 0; rank < 3; rank++)            // this town's own first, then every salon's, then the basics
        for (int i = 0; i < LOOK_HAIR_COUNT; i++)
            if (Offered(&gLookHairs[i]) && Rank(&gLookHairs[i]) == rank)
                sList[sCount++] = (u8)i;
}

static int Hair(void) { return sSel >= 0 ? sList[sSel] : sOrig.hair; }

static u32 Price(int hair, int colour)
{
    u32 p = hair != sOrig.hair ? gSalonPrice[gLookHairs[hair].shop] : 0;
    if (colour != sOrig.hairColor)
        p += SALON_COLOUR_PRICE;
    return p;
}

static bool Same(void) { return Hair() == sOrig.hair && sColour == sOrig.hairColor; }

static void TryOn(void)
{
    PlayerLook l = sOrig;
    l.hair = (u8)Hair();
    l.hairColor = sColour;
    Player_SetLook(&l);
    SubGfx_MirrorHead(GLASS_CX, GLASS_CY + FACE_DY, FACE_SCALE, true, true);   // the mirror follows
}

static const char *Tag(const LookStyle *s)
{
    switch (s->shop) {
    case HAIR_SHOP_PERIDOT: return "Peridot only";
    case HAIR_SHOP_LEIGHWRALDI: return "Leighwraldi only";
    case HAIR_SHOP_CRESTHILL: return "Cresthill only";
    case HAIR_SHOP_ANY: return "Any salon";
    default: return "Basic cut";
    }
}

static void DrawList(void)
{
    char b[24];
    Text_FillRect(CARD_X - 2, HEAD_Y, CARD_W + 6, ROW_Y + ROWS * ROW_H - HEAD_Y, TC_CLEAR);
    const NpcData *n = Npc_TalkData();
    if (n)                                          // (with no stylist to name)
        snprintf(b, sizeof b, "%s's", n->name);
    else
        snprintf(b, sizeof b, "Salon");
    Text_DrawFit(CARD_X, HEAD_Y, CARD_W - 44, b, TC_GOLD);
    snprintf(b, sizeof b, "%d cuts", sCount);
    Text_DrawRight(CARD_X + CARD_W, HEAD_Y, b, TC_MUTED);
    Text_FillRect(BAR_X, ROW_Y - 1, 2, ROWS * ROW_H, TC_CHIP_EDGE);        // the scrollbar: track, then thumb
    if (sCount > ROWS) {
        int th = ROWS * ROW_H * ROWS / sCount, ty = (ROWS * ROW_H - th) * sTop / (sCount - ROWS);
        Text_FillRect(BAR_X, ROW_Y - 1 + ty, 2, th < 6 ? 6 : th, TC_GOLD);
    }
    for (int r = 0; r < ROWS; r++) {
        int i = sTop + r, y = ROW_Y + r * ROW_H;
        if (i >= sCount)
            break;
        const LookStyle *s = &gLookHairs[sList[i]];
        if (i == sSel)
            Text_Pill(CARD_X - 2, y - 1, CARD_W + 4, ROW_H, TC_CHIP_ON, TC_GOLD);
        u8 col = s->shop >= HAIR_SHOP_PERIDOT ? TC_GOLD : s->shop == HAIR_SHOP_ANY ? TC_WHITE : TC_MUTED;
        Text_DrawFit(CARD_X + 2, y, CARD_W - 14, s->name, col);
        if (sList[i] == sOrig.hair)
            Text_DrawRight(CARD_X + CARD_W - 1, y, "\x81", TC_GREEN);     // the one you wear
    }
}

static void DrawInfo(void)
{
    char b[24], p[32];
    Text_FillRect(CARD_X - 2, INFO_Y - 1, CARD_W + 4, COL_Y + 16 - INFO_Y + 1, TC_CLEAR);
    const LookStyle *s = &gLookHairs[Hair()];
    u32 price = Price(Hair(), sColour);
    bool same = Same();
    Text_DrawFit(CARD_X, INFO_Y, CARD_W - 50, Tag(s), s->shop >= HAIR_SHOP_PERIDOT ? TC_GOLD : TC_MUTED);
    Ui_FormatThousands(b, sizeof b, price);
    snprintf(p, sizeof p, "\x80 %s", b);
    Text_DrawRight(CARD_X + CARD_W, INFO_Y, same ? "yours" : p, same ? TC_GREEN : gPlayer.meso >= price ? TC_GOLD : TC_RED);
    Text_Pill(CARD_X - 2, COL_Y, CARD_W + 4, 15, TC_CHIP_OFF, TC_CHIP_EDGE);       // < colour >
    Text_Draw(CARD_X + 2, COL_Y + 1, "<", TC_GOLD);
    Text_DrawRight(CARD_X + CARD_W - 2, COL_Y + 1, ">", TC_GOLD);
    Text_DrawCentered(CARD_X + CARD_W / 2, COL_Y + 1, gLookHairColors[sColour].name, TC_WHITE);
    // the scissors: a bordered button (gold when there's a cut to pay for)
    Text_FillRect(CUT_X - 1, CUT_Y - 1, CUT_W + 2, CUT_H + 2, TC_CLEAR);
    Text_Pill(CUT_X, CUT_Y, CUT_W, CUT_H, same ? TC_CHIP_OFF : TC_CHIP_ON, same ? TC_CHIP_EDGE : TC_GOLD);
    SubGfx_UiEx(SOAM_UI_FIRST, UISPR_SCISSORS, CUT_X + CUT_W / 2 - 16, CUT_Y + CUT_H / 2 - 16, 0, false, true);
}

static void Redraw(void) { DrawList(); DrawInfo(); Ui_BackPill(); }

static void Open(void)
{
    SubGfx_Acquire();
    Player_HoldGear(true);                         // each cut re-merges the outfit: from RAM, not the card
    Ui_PagePanel();
    Ui_Backdrop("salon");
    sOrig = gPlayer.look;
    sKept = false;
    sHere = HereShop();
    sColour = sOrig.hairColor;
    BuildList();
    sSel = -1;
    sTop = 0;
    for (int i = 0; i < sCount; i++)
        if (sList[i] == sOrig.hair) {               // start on the cut you wear
            sSel = i;
            sTop = i - ROWS / 2 < 0 ? 0 : i - ROWS / 2;
            if (sTop > sCount - ROWS)
                sTop = sCount - ROWS < 0 ? 0 : sCount - ROWS;
        }
    sPress = sDrag = false;
    Redraw();
    SubGfx_MirrorHead(GLASS_CX, GLASS_CY + FACE_DY, FACE_SCALE, true, true);
}

static void Close(void)
{
    SubGfx_MirrorHead(0, 0, 256, false, false);
    SubGfx_UiEx(SOAM_UI_FIRST, UISPR_SCISSORS, 0, 0, 0, false, false);
    if (!sKept)
        Player_SetLook(&sOrig);                    // not cut: your own hair back
    Player_HoldGear(false);
    SubGfx_Release();
    Npc_EndTalk();
}

static void Cut(void)
{
    int hair = Hair();
    u32 price = Price(hair, sColour);
    if (Same())
        return;
    if (gPlayer.meso < price) {
        Ui_Toast("Not enough meso", TC_RED);
        return;
    }
    gPlayer.meso -= price;
    TryOn();
    sOrig = gPlayer.look;                          // the new cut is yours
    sKept = true;
    char b[48];
    snprintf(b, sizeof b, "Snip! %s", gLookHairs[hair].name);
    Ui_Toast(b, TC_GREEN);
    Ui_HeaderDirty();
    Save_RequestSoon();
    Redraw();
}

static void Select(int i)
{
    if (i < 0 || i >= sCount)
        return;
    sSel = i;
    if (sSel < sTop)                                // keep it in view
        sTop = sSel;
    if (sSel >= sTop + ROWS)
        sTop = sSel - ROWS + 1;
    TryOn();
    DrawList();
    DrawInfo();
}

static void Colour(int d)
{
    sColour = (u8)((sColour + d + LOOK_HAIR_COLOR_COUNT) % LOOK_HAIR_COLOR_COUNT);
    TryOn();
    DrawInfo();
}

static void Update(const UiTouch *t)
{
    if (gUiNav & KEY_UP)                            // the D-pad picks the cut / the colour, A cuts
        Select(sSel - 1);
    if (gUiNav & KEY_DOWN)
        Select(sSel + 1);
    if (gUiNav & KEY_LEFT)
        Colour(-1);
    if (gUiNav & KEY_RIGHT)
        Colour(1);
    if (gUiNav & KEY_A)
        Cut();
    if (sPress && t->held) {                        // dragging the list scrolls it, a row at a time
        int dy = t->y - sPressY;
        if (!sDrag && (dy > DRAG_PX || dy < -DRAG_PX))
            sDrag = true;
        if (sDrag) {
            int top = sPressTop - dy / ROW_H, max = sCount - ROWS < 0 ? 0 : sCount - ROWS;
            top = top < 0 ? 0 : top > max ? max : top;
            if (top != sTop) {
                sTop = top;
                DrawList();
            }
        }
        return;
    }
    if (sPress && t->up) {                          // a tap (no drag): the cut under it
        if (!sDrag) {
            int i = sTop + (sPressY - ROW_Y + 1) / ROW_H;
            if (i < sCount)
                Select(i);
        }
        sPress = sDrag = false;
        return;
    }
    if (!t->down)
        return;
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (Ui_In(t->x, t->y, CUT_X, CUT_Y, CUT_W, CUT_H)) {
        Cut();
        return;
    }
    if (Ui_In(t->x, t->y, CARD_X - 2, COL_Y - 1, CARD_W + 4, 17)) {
        Colour(t->x >= CARD_X + CARD_W / 2 ? 1 : -1);
        return;
    }
    if (Ui_In(t->x, t->y, CARD_X - 2, ROW_Y - 1, CARD_W + 6, ROWS * ROW_H)) {
        sPress = true;
        sDrag = false;
        sPressY = t->y;
        sPressTop = sTop;
    }
}

const UiPageDef gPageSalon = { Open, Update, Close, NULL, false, true };
