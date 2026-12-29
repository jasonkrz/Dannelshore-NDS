// Odette the Appraiser's counter in Bouffon's Tent (liquid.h; npc.c NPC_OPENS_LIQUIDATE).
// and "add a 'Trade in for ticket(s)' box that can be used for a random cash shop item".
//
// Bouffon's own look (his Curios, ui_shop.c): midnight velvet with gold trim, the keeper's face in the strip, a velvet-
// lined satchel. Rows 5-8 the strip (Odette's face, name and line), 9-20 the counter, 21-23 the bar.
//   Left   the bag's Cash tab as the shop's satchel pockets (stitched, rarity wells, full-size icons), 4 x 2 a page, the
//          pager over them. Only the bag: worn pieces and the Wardrobe's are never offered.
//   Right  one framed box: the piece picked at 1.4x (or an empty box), its name, its rarity in its colour and "Event"
//          for a festival piece; then two offer plates side by side, the Grist (the star) and the Wish Tickets (the
//          ticket's own icon). A plate's first tap turns it "Sure?", the second sells / trades in.
//   Bar    the purse (Grist, Wish Tickets), Draw (its cost in tickets), Back. A draw takes the tickets, rolls the pool
//          (liquid.h Liquid_Draw) and shows the piece rising into the box; it goes to the bag's Cash tab.
// Keys: the D-pad walks the pockets, A = Sure? / sell for Grist, X = Draw.
#include <stdio.h>
#include <string.h>

#include "fixed.h"
#include "inventory.h"
#include "liquid.h"
#include "npc.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "shop.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_slots.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define STRIP_Y    40
#define GOODS_Y    72
#define BAR_ROW    21
#define BAR_Y      172
#define PORTRAIT_X 4
#define PORTRAIT_Y 43

// the satchel (left)
#define HEAD_Y     76
#define SAT_X      4
#define SAT_Y      91
#define SAT_W      140
#define SAT_H      75
#define GCOLS      4
#define GPER       (GCOLS * 2)
#define GCELL      30
#define GPITCH     34
#define GRID_X     9
#define GRID_Y     96
#define PG_PREV_X  90
#define PG_NEXT_X  132
#define PG_W       12

// the card (right): the box, the name, the rarity, the two offers
#define CARD_X     148
#define CARD_Y     74
#define CARD_W     104
#define CARD_H     93
#define BOX_W      44
#define BOX_X      (CARD_X + (CARD_W - BOX_W) / 2)
#define BOX_Y      77
#define BOX_SCALE  352                  // 1.375x: the 32 px icon sprite in a 44 px box
#define NAME_Y     123
#define RAR_Y      134
#define OFFER_Y    146
#define OFFER_W    49
#define OFFER_H    20
#define GRIST_PX   (CARD_X + 2)
#define TIX_PX     (CARD_X + CARD_W - 2 - OFFER_W)

// the bar
#define PURSE_X    4
#define PURSE_W    96
#define DRAW_X     104
#define DRAW_W     74

// sprite cells: the pockets 0..7 (big, with wells), the box 8 (big, drawn by the affine drag sprite), ticket icons 9..11
#define BOX_CELL   8
#define TIX_OFFER  9
#define TIX_PURSE  10
#define TIX_DRAW   11
#define RISE_T     14                   // frames the prize's pop takes to settle in the box
// the draw: pool pieces flicker through the box, slowing, and land on the prize (SPIN_T frames, ~1.7 s;
// A or a tap skips); then the prize pops, the box rim flashes, a ring of stars bursts in its rarity colour (two rings for
// epic and up) and, from rare up, confetti (the Mystery Box's, more for epic / legendary). The bag gets it at the reveal.
#define SPIN_T     100
#define FLASH_T    36
#define OAM_FX     88                   // confetti OAM 88..119 (SOAM_EMO_FIRST..: unused on this page)
#define FX_N       32

enum { SURE_NONE, SURE_GRIST, SURE_TIX };

static u8 sIdx[INV_CAP];                // bag Cash-tab slots with an offer, in slot order
static u16 sCount;
static s16 sSel = -1;                   // the picked pocket (index into sIdx), -1 = none
static u8 sPage;
static u8 sSure;
static u16 sDrawn = ITEM_EMPTY;          // the box shows a drawn piece (sSel = -1)
static u8 sRise;                        // its rise, 0..RISE_T
static u8 sTick;
static bool sOpened;                    // open() has run: the UI calls update() under the transition's cover first
static u8 sSpinT;                       // the draw's spin: frames so far, 0 = not spinning
static u8 sSpinNext;                    // the frame the box changes piece
static u16 sSpinShown = ITEM_EMPTY;     // the piece in the box while it spins
static u16 sPrize = ITEM_EMPTY;
static u8 sFlash;                       // the reveal's flourish: frames left
typedef struct { s32 x, y, vx, vy; u8 kind, life, flip; } Conf;   // 24.8 (mysterybox.c's confetti)
static Conf sConf[FX_N];
static u32 sInvSeen;

const LiquidDef *Liquid_Offer(u16 item)
{
    for (int i = 0; i < LIQUID_COUNT; i++)
        if (gLiquidOffers[i].item == item)
            return &gLiquidOffers[i];
    return NULL;
}

// a rarity by weight (only rarities the pool has), then one of its pieces evenly
u16 Liquid_Draw(void)
{
    u16 n[5] = { 0 };
    for (int i = 0; i < TICKET_POOL_COUNT; i++)
        n[gItems[gTicketPool[i]].rarity]++;
    u32 total = 0;
    for (int r = 0; r < 5; r++)
        total += n[r] ? gTicketWeights[r] : 0;
    if (!total)
        return gTicketPool[Rng_Range(TICKET_POOL_COUNT)];
    u32 roll = Rng_Range(total);
    int rar = 0;
    for (; rar < 5; rar++) {
        u32 w = n[rar] ? gTicketWeights[rar] : 0;
        if (roll < w)
            break;
        roll -= w;
    }
    u32 k = Rng_Range(n[rar]);
    for (int i = 0; i < TICKET_POOL_COUNT; i++)
        if (gItems[gTicketPool[i]].rarity == rar && !k--)
            return gTicketPool[i];
    return gTicketPool[0];
}

static int KeeperNpc(void)
{
    for (int i = 0; i < NPC_COUNT; i++)
        if (gNpcs[i].opens == NPC_OPENS_LIQUIDATE)
            return i;
    return -1;
}

static void Build(void)
{
    sCount = 0;
    for (int i = 0; i < gInv.capacity[ITYPE_CASH]; i++) {
        u16 it = gInv.slot[ITYPE_CASH][i].item;
        if (it != ITEM_EMPTY && it < ITEM_COUNT && Liquid_Offer(it))
            sIdx[sCount++] = (u8)i;
    }
    if (sSel >= sCount)
        sSel = -1;
    int pages = sCount ? (sCount + GPER - 1) / GPER : 1;
    if (sPage >= pages)
        sPage = (u8)(pages - 1);
    sInvSeen = gInvStamp;
}

static int Pages(void) { return sCount ? (sCount + GPER - 1) / GPER : 1; }
static u16 ItemAt(int i) { return gInv.slot[ITYPE_CASH][sIdx[i]].item; }
static u16 Picked(void) { return sSel >= 0 ? ItemAt(sSel) : ITEM_EMPTY; }
static u16 Tickets(void) { u32 n = Inv_Count(LIQ_TICKET); return n > 9999 ? 9999 : (u16)n; }

// ------------------------------------------------------------------ the strip

static void DrawStrip(void)
{
    Text_FillRect(PORTRAIT_X + 38, STRIP_Y + 2, 256 - PORTRAIT_X - 40, 28, TC_CELL);
    Text_Draw(PORTRAIT_X + 40, STRIP_Y + 3, "Odette the Appraiser", TC_GOLD);
    Text_DrawFit(PORTRAIT_X + 40, STRIP_Y + 17, 210, "\"I buy cosmetics and draw wishes.\"", TC_MUTED);
}

// stars in the bare velvet right of the name (as Bouffon's strip)
static void Twinkle(void)
{
    static const u8 kPt[][2] = { { 196, 45 }, { 214, 50 }, { 231, 44 }, { 247, 49 } };
    for (int i = 0; i < 4; i++) {
        int x = kPt[i][0], y = kPt[i][1], ph = (sTick / 6 + i * 5) % 12;
        Text_FillRect(x - 1, y - 1, 3, 3, TC_CELL);
        if (ph == 0 || ph == 4)
            Text_FillRect(x, y, 1, 1, TC_MUTED);
        else if (ph <= 3) {
            Text_FillRect(x - 1, y, 3, 1, TC_GOLD);
            Text_FillRect(x, y - 1, 1, 3, TC_GOLD);
            if (ph == 2)
                Text_FillRect(x, y, 1, 1, TC_WHITE);
        }
    }
}

// ------------------------------------------------------------------ the satchel

static void CellPos(int c, int *x, int *y) { *x = GRID_X + (c % GCOLS) * GPITCH; *y = GRID_Y + (c / GCOLS) * GPITCH; }

static int CellAt(int px, int py)
{
    for (int c = 0; c < GPER; c++) {
        int x, y;
        CellPos(c, &x, &y);
        if (Ui_In(px, py, x - 2, y - 2, GCELL + 4, GCELL + 4))
            return c;
    }
    return -1;
}

static void DrawHead(void)
{
    char b[16];
    Text_FillRect(SAT_X, HEAD_Y - 1, SAT_W, 16, TC_CELL);
    Text_Pill(SAT_X, HEAD_Y, PG_PREV_X - SAT_X - 4, 14, TC_CHIP_OFF, TC_CHIP_EDGE);
    Ui_DrawCatLabel(SAT_X + (PG_PREV_X - SAT_X - 4) / 2, HEAD_Y + 1, PG_PREV_X - SAT_X - 8, ITYPE_CASH, TC_GREEN);
    int pages = Pages();
    bool prev = sPage > 0, next = sPage + 1 < pages;
    Text_Pill(PG_PREV_X, HEAD_Y, PG_W, 14, TC_CHIP_OFF, prev ? TC_CHIP_EDGE : TC_CELL);
    Text_DrawCentered(PG_PREV_X + PG_W / 2, HEAD_Y + 1, "<", prev ? TC_GOLD : TC_MUTED);
    snprintf(b, sizeof b, "%d/%d", sPage + 1, pages);
    Text_Pill(PG_PREV_X + PG_W + 1, HEAD_Y, PG_NEXT_X - PG_PREV_X - PG_W - 2, 14, TC_CHIP_OFF, TC_CELL);
    Text_DrawCentered((PG_PREV_X + PG_W + PG_NEXT_X) / 2, HEAD_Y + 1, b, pages > 1 ? TC_WHITE : TC_MUTED);
    Text_Pill(PG_NEXT_X, HEAD_Y, PG_W, 14, TC_CHIP_OFF, next ? TC_CHIP_EDGE : TC_CELL);
    Text_DrawCentered(PG_NEXT_X + PG_W / 2, HEAD_Y + 1, ">", next ? TC_GOLD : TC_MUTED);
}

static void DrawPocket(int c)
{
    int x, y, i = sPage * GPER + c;
    CellPos(c, &x, &y);
    Text_FillRect(x - 1, y - 1, GCELL + 2, GCELL + 2, TC_CLEAR);
    bool any = i < sCount;
    if (any && i == sSel)
        UiSlot_Ring(x, y, GCELL, TC_GOLD);
    else
        UiSlot_Stitch(x + GCELL / 2, y + GCELL / 2, GCELL / 2 - 1, TC_MUTED);   // a stitched pocket
    if (!any) {
        SubGfx_SetWell((u8)c, x, y, 0xFF);
        SubGfx_HideCell((u8)c);
        return;
    }
    u16 item = ItemAt(i);
    SubGfx_SetWell((u8)c, x, y, gItems[item].rarity);
    SubGfx_SetCellBigEx((u8)c, item, x + 3, y + 3, 2, false);
    if (Liquid_Offer(item)->event)                      // a festival piece: a gold mark, top left
        Text_DrawOutlinedRight(x + 8, y + 1, "*", TC_SHADOW, TC_GOLD);
    u16 n = gInv.slot[ITYPE_CASH][sIdx[i]].count;
    if (n > 1) {
        char b[8];
        snprintf(b, sizeof b, "%u", n);
        Text_DrawOutlinedRight(x + GCELL - 3, y + GCELL - 11, b, TC_SHADOW, TC_WHITE);
    }
}

static void DrawSatchel(void)
{
    Text_FillRect(SAT_X, SAT_Y, SAT_W, SAT_H, TC_CLEAR);
    UiSlot_StitchRect(SAT_X + 2, SAT_Y + 1, SAT_W - 4, SAT_H - 2, TC_GOLD);
    for (int c = 0; c < GPER; c++)
        DrawPocket(c);
    if (!sCount)
        Text_DrawCentered(SAT_X + SAT_W / 2, SAT_Y + SAT_H / 2 - 5, "No cosmetics", TC_MUTED);
}

// ------------------------------------------------------------------ the card

// the whole name in w px: the card font, else the small one, else cut
static void NameLine(int cx, int y, int w, const char *s, u8 col)
{
    if (Text_Width(s) <= w) {
        Text_DrawCentered(cx, y, s, col);
        return;
    }
    Text_SetSmall(true);
    if (Text_Width(s) <= w)
        Text_DrawCentered(cx, y + 2, s, col);
    else
        Text_DrawEllipsis(cx - w / 2, y + 2, w, s, col);
    Text_SetSmall(false);
}

// a plate: the currency's icon and the number (outlined, as the bag's counts), the action small under it
static void OfferPlate(int x, bool can, bool sure, bool tickets, u16 n)
{
    char b[12];
    const char *what = tickets ? "Trade in" : "Sell";
    u8 edge = sure ? TC_GOLD : can ? (tickets ? TC_EPIC : TC_GOLD) : TC_CHIP_EDGE;
    Text_Pill(x, OFFER_Y, OFFER_W, OFFER_H, sure ? TC_CHIP_ON : TC_CHIP_OFF, edge);
    if (tickets)
        SubGfx_SetCell(TIX_OFFER, ITEM_EMPTY, 0, 0, false);
    if (sure)
        Text_DrawCentered(x + OFFER_W / 2, OFFER_Y + 4, "Sure?", TC_GOLD);
    else if (can) {
        snprintf(b, sizeof b, "%u", n);
        int w = Text_Width(b) + 14, x0 = x + (OFFER_W - w) / 2;
        if (tickets)                                    // the ticket's own icon
            SubGfx_SetCell(TIX_OFFER, LIQ_TICKET, x0 - 3, OFFER_Y - 1, false);
        else {                                          // the Grist star, as the header draws it
            Text_Draw(x0, OFFER_Y + 1, "\x82", TC_RARE);
            Text_Draw(x0, OFFER_Y + 1, "\x83", TC_WHITE);
        }
        Text_DrawOutlinedRight(x0 + w, OFFER_Y + 1, b, TC_SHADOW, tickets ? TC_EPIC : TC_GOLD);
    }
    if (!sure) {
        Text_SetSmall(true);
        Text_DrawCentered(x + OFFER_W / 2, OFFER_Y + 12, what, can ? TC_WHITE : TC_MUTED);
        Text_SetSmall(false);
    }
}

static void DrawBoxIcon(void)
{
    u16 item = sSpinT ? sSpinShown : sDrawn != ITEM_EMPTY ? sDrawn : Picked();
    if (item == ITEM_EMPTY) {
        SubGfx_DragEx(BOX_CELL, 0, 0, 0, 0, false);
        return;
    }
    int s = BOX_SCALE;
    if (sDrawn != ITEM_EMPTY && sRise < RISE_T)         // the prize pops: big, then settles
        s = BOX_SCALE + (RISE_T - sRise) * 10;
    SubGfx_DragEx(BOX_CELL, BOX_X + BOX_W / 2, BOX_Y + BOX_W / 2, s, 0, true);
}

// the box alone (the spin and the flourish): its rim in the shown piece's rarity colour (flash: white)
static void DrawBox(u16 item, bool flash)
{
    u8 edge = flash ? TC_WHITE : item == ITEM_EMPTY ? TC_CHIP_EDGE : Text_RarityColor(gItems[item].rarity);
    Text_Pill(BOX_X, BOX_Y, BOX_W, BOX_W, TC_CHIP_OFF, edge);
    Text_Pill(BOX_X + 2, BOX_Y + 2, BOX_W - 4, BOX_W - 4, TC_CHIP_OFF, flash ? edge : TC_CHIP_EDGE);
}

static bool InFx(int x, int y) { return x >= CARD_X + 4 && x < CARD_X + CARD_W - 4 && y >= CARD_Y + 3 && y < NAME_Y - 1; }

// a ring of four-point stars round the box, r px out (half again as wide as tall: the card is wide), in col; clipped
// to the card above the name
static void StarRing(int n, int r, int rot, u8 col)
{
    int cx = BOX_X + BOX_W / 2, cy = BOX_Y + BOX_W / 2;
    for (int k = 0; k < n; k++) {
        int a = (k * 32768 / n + rot) & 32767;          // libnds angles: 32768 a turn
        int x = cx + (int)((sinLerp(a) * r * 3 / 2) >> 12), y = cy - (int)((cosLerp(a) * r) >> 12);
        int arm = (k & 1) ? 2 : 3;
        if (!InFx(x - arm, y - arm) || !InFx(x + arm, y + arm))
            continue;
        Text_FillRect(x - arm, y, arm * 2 + 1, 1, col);
        Text_FillRect(x, y - arm, 1, arm * 2 + 1, col);
        Text_FillRect(x - 1, y - 1, 3, 3, col);
        Text_FillRect(x, y, 1, 1, TC_WHITE);
    }
}

// a sunburst: n rays out of the box's rim, from r0 to r1 px out, in col
static void Rays(int n, int r0, int r1, int rot, u8 col)
{
    int cx = BOX_X + BOX_W / 2, cy = BOX_Y + BOX_W / 2;
    for (int k = 0; k < n; k++) {
        int a = (k * 32768 / n + rot) & 32767, sx = sinLerp(a), cy0 = cosLerp(a);
        for (int r = r0; r < r1; r++) {
            int x = cx + (int)((sx * r * 3 / 2) >> 12), y = cy - (int)((cy0 * r) >> 12);
            if (InFx(x, y))
                Text_FillRect(x, y, 1, 1, col);
        }
    }
}

static void ConfettiBurst(int n)
{
    for (int i = 0; i < FX_N && i < n; i++) {
        Conf *c = &sConf[i];
        c->x = (BOX_X + BOX_W / 2 - 4 + (int)Rng_Range(17) - 8) << 8;
        c->y = (BOX_Y + 8) << 8;
        c->vx = (s32)Rng_Range(1600) - 800;             // out over the card ...
        c->vy = -(s32)(250 + Rng_Range(450));             // ... and not far up: it flutters down past the box
        c->kind = (u8)(i % 6);
        c->life = (u8)(60 + Rng_Range(30));
        c->flip = (u8)Rng_Range(2);
    }
}

static bool ConfettiStep(void)                          // (mysterybox.c's paper flutter) true while any is up
{
    bool any = false;
    for (int i = 0; i < FX_N; i++) {
        Conf *c = &sConf[i];
        if (!c->life) {
            SubGfx_UiEx(OAM_FX + i, UISPR_CONFETTI_0, 0, 0, 0, false, false);
            continue;
        }
        c->life--;
        c->vy += 22;
        if (c->vy > 300)
            c->vy = 300;
        c->vx = c->vx * 15 / 16 + ((c->life >> 3) & 1 ? 24 : -24);
        c->x += c->vx;
        c->y += c->vy;
        if ((c->life & 7) == 0)
            c->flip ^= 1;
        int x = c->x >> 8, y = c->y >> 8;
        bool show = c->life && y < 190 && y >= GOODS_Y && x > -8 && x < 256;
        if (y >= 190)
            c->life = 0;
        SubGfx_UiEx(OAM_FX + i, UISPR_CONFETTI_0 + c->kind, x, y, 0, c->flip, show);
        any |= c->life != 0;
    }
    return any;
}

static void ConfettiOff(void)
{
    for (int i = 0; i < FX_N; i++) {
        sConf[i].life = 0;
        SubGfx_UiEx(OAM_FX + i, UISPR_CONFETTI_0, 0, 0, 0, false, false);
    }
}

// the flourish, one frame: the card's top cleared, the box (rim flashing), the stars a step further out
static void Flourish(void)
{
    int f = FLASH_T - sFlash;                           // 0 .. FLASH_T - 1
    if (sDrawn == ITEM_EMPTY)
        return;
    u8 r = gItems[sDrawn].rarity, col = Text_RarityColor(r);
    bool high = r >= RARITY_EPIC;
    Text_FillRect(CARD_X + 3, CARD_Y + 2, CARD_W - 6, NAME_Y - CARD_Y - 2, TC_CLEAR);
    if (f < 14)                                         // the burst: rays out of the rim, longer for epic and up
        Rays(high ? 16 : 8, 24 + f, 30 + f * (high ? 3 : 2), 2048, (f & 2) ? TC_GOLD : col);
    DrawBox(sDrawn, f < 10 && (f & 2) == 0);            // the rim flashes white
    int n = r >= RARITY_RARE ? 12 : 8;
    if (f < 26)
        StarRing(n, 18 + f, f * 200, f < 18 ? col : TC_MUTED);
    if (high && f >= 8)
        StarRing(n, 14 + (f - 8), 16384 / n - f * 200, f < FLASH_T - 8 ? TC_GOLD : TC_MUTED);
}

static void DrawCard(void)
{
    static const char *const kRarity[] = { "Common", "Uncommon", "Rare", "Epic", "Legendary" };
    Text_FillRect(CARD_X, CARD_Y, CARD_W, CARD_H, TC_CLEAR);
    UiSlot_StitchRect(CARD_X + 2, CARD_Y + 1, CARD_W - 4, CARD_H - 2, TC_GOLD);
    SubGfx_SetCell(TIX_OFFER, ITEM_EMPTY, 0, 0, false);
    if (sSpinT) {                                       // spinning: the box alone
        DrawBox(sSpinShown, false);
        SubGfx_SetCellBig(BOX_CELL, sSpinShown, 0, 0, true);
        DrawBoxIcon();
        return;
    }
    u16 item = sDrawn != ITEM_EMPTY ? sDrawn : Picked();
    DrawBox(item, false);                               // the box
    if (item == ITEM_EMPTY) {
        Text_Pill(BOX_X + 2, BOX_Y + 2, BOX_W - 4, BOX_W - 4, TC_CHIP_OFF, TC_CELL);
        SubGfx_HideCell(BOX_CELL);
        SubGfx_DragEx(BOX_CELL, 0, 0, 0, 0, false);
        OfferPlate(GRIST_PX, false, false, false, 0);
        OfferPlate(TIX_PX, false, false, true, 0);
        return;
    }
    SubGfx_SetCellBig(BOX_CELL, item, 0, 0, true);    // loaded, hidden: the drag sprite draws it scaled
    DrawBoxIcon();
    u8 r = gItems[item].rarity;
    NameLine(CARD_X + CARD_W / 2, NAME_Y, CARD_W - 8, gItems[item].name, Text_RarityColor(r));
    const LiquidDef *o = Liquid_Offer(item);
    bool ev = sDrawn == ITEM_EMPTY && o && o->event;
    const char *rn = r < 5 ? kRarity[r] : "";
    int w = Text_Width(rn) + (ev ? Text_Width("Event") + 8 : 0), x = CARD_X + (CARD_W - w) / 2;
    x = Text_Draw(x, RAR_Y, rn, Text_RarityColor(r));
    if (ev)
        Text_Draw(x + 8, RAR_Y, "Event", TC_GOLD);
    if (sDrawn != ITEM_EMPTY) {                          // the draw's result: it is in the bag now
        SubGfx_SetCell(TIX_OFFER, ITEM_EMPTY, 0, 0, false);
        Text_DrawCentered(CARD_X + CARD_W / 2, OFFER_Y + 4, "Added to the bag", TC_GREEN);
        return;
    }
    OfferPlate(GRIST_PX, true, sSure == SURE_GRIST, false, o->grist);
    OfferPlate(TIX_PX, true, sSure == SURE_TIX, true, o->tickets);
}

// ------------------------------------------------------------------ the bar

static void DrawBar(void)
{
    char b[24], t[16];
    UiShop_Velvet(BAR_ROW * 8, 192);
    Text_Pill(PURSE_X, BAR_Y - 1, PURSE_W, 17, TC_CHIP_OFF, TC_CHIP_EDGE);   // the purse
    Ui_FormatThousands(t, sizeof t, gPlayer.grist);
    Text_Draw(PURSE_X + 5, BAR_Y + 2, "\x82", TC_RARE);
    Text_Draw(PURSE_X + 5, BAR_Y + 2, "\x83", TC_WHITE);
    int x = Text_Draw(PURSE_X + 16, BAR_Y + 2, t, TC_GOLD);
    SubGfx_SetCell(TIX_PURSE, LIQ_TICKET, x + 4, BAR_Y, false);
    snprintf(b, sizeof b, "%u", Tickets());
    Text_Draw(x + 21, BAR_Y + 2, b, TC_EPIC);
    bool can = Tickets() >= LIQ_DRAW_COST;
    Text_Pill(DRAW_X, BAR_Y - 1, DRAW_W, 17, can ? TC_CHIP_ON : TC_CHIP_OFF, can ? TC_GOLD : TC_CHIP_EDGE);
    x = Text_Draw(DRAW_X + 8, BAR_Y + 2, "Draw", can ? TC_WHITE : TC_MUTED);
    SubGfx_SetCell(TIX_DRAW, LIQ_TICKET, x + 5, BAR_Y, false);
    snprintf(b, sizeof b, "%d", LIQ_DRAW_COST);
    Text_Draw(x + 23, BAR_Y + 2, b, can ? TC_EPIC : TC_MUTED);
    Ui_BackPill();
}

static void Draw(void)
{
    Build();
    DrawHead();
    DrawSatchel();
    DrawCard();
    DrawBar();
}

// ------------------------------------------------------------------ page

static void Lining(bool on)                             // Bouffon's satchel lining (ui_shop.c Leather, mystic)
{
    static const u16 kLining[3] = { RGB15(12, 6, 21), RGB15(10, 5, 18), RGB15(8, 4, 15) };
    for (int i = 0; i < 3; i++)
        BG_PALETTE_SUB[3 + i] = on ? kLining[i] : gUiPal[3 + i];
    if (on)
        SubGfx_WellColours(BG_PALETTE_SUB[4]);
}

static void Open(void)
{
    Ui_PagePanel();
    Text_SetShopLook(true, true);
    Text_SetRowsWood(STRIP_Y / 8, 24);
    SubGfx_Acquire();
    SubGfx_UseBig();
    Lining(true);
    UiShop_Velvet(STRIP_Y, 192);
    Text_Pill(PORTRAIT_X, PORTRAIT_Y - 1, 36, 28, TC_CHIP_ON, TC_GOLD);          // Odette's frame
    SubGfx_NpcFace(KeeperNpc(), PORTRAIT_X + 2, PORTRAIT_Y - 6, true);
    sSel = -1;
    sPage = 0;
    sSure = SURE_NONE;
    sDrawn = ITEM_EMPTY;
    sRise = RISE_T;
    sSpinT = 0;
    sFlash = 0;
    sTick = 0;
    sOpened = true;
    DrawStrip();
    Draw();
}

static void Reveal(bool fx);
static void Close(void)
{
    sOpened = false;
    if (sSpinT)                                         // left mid-spin: the prize is still the player's
        Reveal(false);
    sFlash = 0;
    ConfettiOff();
    SubGfx_DragEx(BOX_CELL, 0, 0, 0, 0, false);
    Lining(false);
    SubGfx_Release();
    Text_SetShop(false);
    Text_SetRowsDark(STRIP_Y / 8, 24, false);
    if (Npc_Talking())
        Npc_EndTalk();
}

static void Pick(int i)
{
    sSel = (s16)i;
    sSure = SURE_NONE;
    sDrawn = ITEM_EMPTY;
    sFlash = 0;
    sRise = RISE_T;
}

static void Sell(bool tickets)
{
    u16 item = Picked();
    const LiquidDef *o = Liquid_Offer(item);
    if (!o)
        return;
    u8 want = tickets ? SURE_TIX : SURE_GRIST;
    if (sSure != want) {
        sSure = want;
        Sfx_Play(SND_CURSOR);
        return;
    }
    char b[48];
    if (tickets) {
        if (Inv_Room(LIQ_TICKET) < o->tickets) {
            sSure = SURE_NONE;
            Sfx_Play(SND_MENU_CLOSE);
            Ui_Toast("Etc tab full", TC_RED);
            return;
        }
        Inv_RemoveAt(ITYPE_CASH, sIdx[sSel], 1);
        Inv_Add(LIQ_TICKET, o->tickets);
        snprintf(b, sizeof b, o->tickets == 1 ? "Traded for 1 Wish Ticket" : "Traded for %u Wish Tickets", o->tickets);
        Ui_Toast(b, TC_EPIC);
    } else {
        Inv_RemoveAt(ITYPE_CASH, sIdx[sSel], 1);
        gPlayer.grist += o->grist;
        snprintf(b, sizeof b, "Sold for %u Grist", o->grist);
        Ui_Toast(b, TC_GOLD);
    }
    Sfx_Play(SND_MESO);
    sSel = -1;                                          // the box empties
    sSure = SURE_NONE;
    Ui_HeaderDirty();
    gInvStamp++;
    Save_Write();                                       // at once: the piece is gone and the pay is in
}

static u16 PoolPiece(void)
{
    u16 it;
    do
        it = gTicketPool[Rng_Range(TICKET_POOL_COUNT)];
    while (TICKET_POOL_COUNT > 1 && it == sSpinShown);
    return it;
}

static void DrawOne(void)
{
    if (Tickets() < LIQ_DRAW_COST) {
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Not enough Wish Tickets", TC_RED);
        return;
    }
    if (Inv_FirstFree(ITYPE_CASH) < 0) {
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Cash tab full", TC_RED);
        return;
    }
    sPrize = Liquid_Draw();
    Inv_Take(LIQ_TICKET, LIQ_DRAW_COST);
    sSel = -1;
    sSure = SURE_NONE;
    sDrawn = ITEM_EMPTY;
    sFlash = 0;
    ConfettiOff();
    sSpinShown = PoolPiece();
    sSpinT = 1;
    sSpinNext = 3;
    Sfx_Play(SND_CONFIRM);
}

// the spin lands: the prize goes to the bag, then the flourish
static void Reveal(bool fx)
{
    u16 item = sPrize;
    sSpinT = 0;
    sPrize = ITEM_EMPTY;
    Inv_Add(item, 1);
    sDrawn = item;
    sRise = fx ? 0 : RISE_T;
    char b[88];
    snprintf(b, sizeof b, "Drew %s", gItems[item].name);
    Ui_Toast(b, Text_RarityColor(gItems[item].rarity));
    gInvStamp++;
    Save_Write();
    if (!fx)
        return;
    u8 r = gItems[item].rarity;
    Sfx_Play(r >= RARITY_EPIC ? SND_LEVELUP : r >= RARITY_RARE ? SND_QUEST_DONE : SND_CHEST);
    sFlash = FLASH_T;
    if (r >= RARITY_RARE)
        ConfettiBurst(r >= RARITY_LEGENDARY ? FX_N : r >= RARITY_EPIC ? 24 : 12);
}

// one spin frame: the gap between pieces grows from 2 frames to ~16, the last piece is the prize
static void SpinStep(void)
{
    sSpinT++;
    if (sSpinT < sSpinNext)
        return;
    if (sSpinT >= SPIN_T) {
        Reveal(true);
        Draw();
        return;
    }
    int t = sSpinT, gap = 2 + t * t * 14 / (SPIN_T * SPIN_T);
    sSpinNext = (u8)(t + gap);
    sSpinShown = sSpinNext >= SPIN_T ? sPrize : PoolPiece();
    DrawBox(sSpinShown, false);
    SubGfx_SetCellBig(BOX_CELL, sSpinShown, 0, 0, true);
    DrawBoxIcon();
    Sfx_Play(SND_CURSOR);
}

static void Update(const UiTouch *t)
{
    if (!sOpened)                                       // not built yet (sprites not acquired): nothing to touch
        return;
    if (++sTick % 6 == 0)
        Twinkle();
    if (sTick >= 240)
        sTick = 0;
    if (sSpinT) {                                       // the draw spinning: A or a tap lands it now
        if ((gUiNav & KEY_A) || t->down) {
            Reveal(true);
            Draw();
        } else
            SpinStep();
        return;
    }
    if (sRise < RISE_T) {                               // the prize's pop
        sRise++;
        DrawBoxIcon();
    }
    if (sFlash) {                                       // the flourish; the card comes back whole after it
        Flourish();
        if (!--sFlash)
            DrawCard();
    }
    ConfettiStep();
    if (sInvSeen != gInvStamp)
        Draw();
    u16 nav = gUiNav;
    if (nav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN)) {
        if (!sCount)
            return;
        int i = sSel < 0 ? sPage * GPER : sSel;
        int c = i % GPER;
        if (nav & KEY_LEFT)  i = c % GCOLS ? i - 1 : sPage ? i - GPER + GCOLS - 1 : i;
        if (nav & KEY_RIGHT) i = c % GCOLS < GCOLS - 1 ? i + 1 : i + GPER - GCOLS + 1;
        if (nav & KEY_UP)    i = c >= GCOLS ? i - GCOLS : i;
        if (nav & KEY_DOWN)  i = c < GCOLS ? i + GCOLS : i;
        if (sSel < 0)
            i = sPage * GPER;
        if (i >= sCount)
            i = sCount - 1;
        if (i < 0)
            i = 0;
        sPage = (u8)(i / GPER);
        Pick(i);
        Draw();
        return;
    }
    if (nav & KEY_A) {
        if (sSel >= 0) {
            Sell(false);
            Draw();
        }
        return;
    }
    if (nav & KEY_X) {
        DrawOne();
        Draw();
        return;
    }
    if (!t->down)
        return;
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (Ui_In(t->x, t->y, PG_PREV_X - 4, HEAD_Y - 2, PG_W + 8, 18) && sPage > 0) {
        sPage--;
        Pick(-1);
        Draw();
        return;
    }
    if (Ui_In(t->x, t->y, PG_NEXT_X - 4, HEAD_Y - 2, PG_W + 8, 18) && sPage + 1 < Pages()) {
        sPage++;
        Pick(-1);
        Draw();
        return;
    }
    int c = CellAt(t->x, t->y);
    if (c >= 0) {
        int i = sPage * GPER + c;
        if (i < sCount) {
            Pick(i == sSel ? -1 : i);
            Sfx_Play(SND_CURSOR);
            Draw();
        }
        return;
    }
    u16 shown = sDrawn != ITEM_EMPTY ? sDrawn : Picked();
    if (shown != ITEM_EMPTY && UiTip_Tap(t, shown, BOX_X, BOX_Y, BOX_W, BOX_W, 44))
        return;
    if (sSel >= 0 && Ui_In(t->x, t->y, GRIST_PX, OFFER_Y - 1, OFFER_W, OFFER_H + 2)) {
        Sell(false);
        Draw();
        return;
    }
    if (sSel >= 0 && Ui_In(t->x, t->y, TIX_PX, OFFER_Y - 1, OFFER_W, OFFER_H + 2)) {
        Sell(true);
        Draw();
        return;
    }
    if (Ui_In(t->x, t->y, DRAW_X, BAR_Y - 2, DRAW_W, 20)) {
        DrawOne();
        Draw();
    }
}

const UiPageDef gPageLiquid = { Open, Update, Close, NULL, false, true };   // navKeys: the D-pad walks the pockets
