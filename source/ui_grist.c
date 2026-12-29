// Grist page: what your Grist has bought, to look at.
// Lists the Grist skills you have (grist.c; they're in the skill web's centre too) with their icons and
// what they do now, and your Free Market slots. Everything is bought from Bouffon in Oakhaven's carnival (ui_shop.c).
// Only what's unlocked shows:
// a Grist skill once it has a rank, the market's slots once you've bought more than the free ones.
// The inside of Bouffon's cart (tools/pages_art.py
// "wonder_cart"): the wonders lie on cushions, your mounts stand on the two shelves under them, the card on the right
// says what the chosen one does. Until then a list with cut-off names.
//
// Grist mounts you own (bought in the Free Market's Wonder Stable / Seasonal Stall) are listed too, with a
// Ride / Walk button: they have no town, so this is where you get on them.
//
// Opened by tapping the meso / Grist counter in the header (from home and most pages), or by UiGrist_Open().
#include <stdio.h>
#include <string.h>

#include "grist.h"
#include "market.h"
#include "mount.h"
#include "gen/tables.h"
#include "player.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_slots.h"
#include "ui_parts.h"
#include "gen/assets.h"

#define FOOT_Y     174
#define PLACE_X(k) (4 + (k) % 5 * 29)          // a place on the shelves: 29 apart
#define WON_N      6
#define WON_X(k)   (2 + (k) * 25)              // on the cushions: six, 25 apart
#define WON_Y      64
#define MNT_Y(k)   (107 + (k) / 5 * 34)        // on the shelves under them
#define MNT_N      10                          // mounts a page
#define CARD_X     165
#define CARD_W     83
#define RIDE_X     178
#define RIDE_W     56
#define RIDE_Y     152
#define TREE_WON   16                          // tree icon slots 16..21: the wonders (cells 0..9: the mounts, 10: the card's)
#define TREE_CARD  22
#define CELL_CARD  10
#define ROW_MARKET 0xFF                        // sRow[] entry for the market's slots
#define ROW_MOUNT  0x80                        // sRow[] entry: ROW_MOUNT | gMounts index (a Grist mount you own)

void ScrollPlate(int x, int y, int w, const char *s, bool on, u8 col);     // ui_enhance.c

static u8 sRow[GU_COUNT + 1 + MOUNT_COUNT];   // what each row shows: a GristUpgradeId, ROW_MARKET or ROW_MOUNT | m
static u8 sRows;
static u8 sWon;                                 // of them wonders (the first ones)
static u8 sSel;

void UiGrist_Open(void) { Ui_PushPage(&gPageGrist); }

static void BuildRows(void)
{
    sRows = 0;
    for (int u = 0; u < GU_COUNT; u++)
        if (gGristRank[u])
            sRow[sRows++] = (u8)u;
    if (gMarket.slots > MARKET_BASE_SLOTS)
        sRow[sRows++] = ROW_MARKET;
    sWon = sRows;
    for (int m = 0; m < MOUNT_COUNT && m < 0x7F; m++)
        if (gMounts[m].grist && Mount_Owned(m))
            sRow[sRows++] = (u8)(ROW_MOUNT | m);
}

static bool IsMount(u8 r) { return r != ROW_MARKET && (r & ROW_MOUNT); }

static u16 DeedItem(u8 r)                           // the item whose icon stands for a mount row
{
    u32 h = gMounts[r & 0x7F].deed;
    for (int i = 0; h && i < ITEM_COUNT; i++)
        if (gItemHash[i] == h)
            return (u16)i;
    return ITEM_NONE;
}

static const char *RowName(u8 r)
{
    return r == ROW_MARKET ? "Market Slots" : IsMount(r) ? gMounts[r & 0x7F].name : gGristUpgrades[r].name;
}
static u16 RowIcon(u8 r) { return r == ROW_MARKET ? UI_ICON_HUB_MARKET : gGristUpgrades[r].icon; }

static int Page(void) { return sSel >= sWon ? (sSel - sWon) / MNT_N : 0; }
static int Pages(void) { return sRows > sWon ? (sRows - sWon + MNT_N - 1) / MNT_N : 1; }

static void Mark(int x, int y)                  // the chosen place
{
    Text_FillRect(x, y, 29, 2, TC_GOLD);
    Text_FillRect(x, y + 27, 29, 2, TC_GOLD);
    Text_FillRect(x, y, 2, 29, TC_GOLD);
    Text_FillRect(x + 27, y, 2, 29, TC_GOLD);
}

static void DrawCard(void)
{
    char b[48];
    bool mount = sRows && IsMount(sRow[sSel]);
    SubGfx_TreeIconPx(TREE_CARD, 0, 0, 0, 0, 1, 24, false);
    if (!mount)
        SubGfx_HideCell(CELL_CARD);
    Text_SetFlat(true);
    if (!sRows) {
        Text_DrawWrappedN(CARD_X, 100, CARD_W, "No wonders unlocked", TC_MUTED, 3);
        Text_SetFlat(false);
        return;
    }
    u8 row = sRow[sSel];
    int y = 71;
    if (mount) {
        const MountDef *m = &gMounts[row & 0x7F];
        SubGfx_SetCellBigEx(CELL_CARD, DeedItem(row), CARD_X + 29, 70, 2, false);
        y = 101;
        y += 11 * Text_DrawWrappedN(CARD_X, y, CARD_W, m->name, PC_INK, 2) + 3;
        snprintf(b, sizeof b, "Speed +%u%%", m->speed);
        Part_Small(CARD_X, y, b, TC_GREEN);
        snprintf(b, sizeof b, "Absorbs %u%% of", m->guard);        // mount.c Mount_TakeHit: the mount's share of a hit on you
        Part_Small(CARD_X, y + 8, b, PC_INK);
        Part_Small(CARD_X, y + 16, "each hit", PC_INK);
        Text_SetFlat(false);
        Part_Button(RIDE_X, RIDE_Y, RIDE_W, Mount_Active() == (row & 0x7F) ? "Walk" : "Ride", true, 0);
        Focus_Add(RIDE_X, RIDE_Y, RIDE_W, 15);
        return;
    }
    y += 10 * Text_DrawWrappedN(CARD_X, y, CARD_W, RowName(row), PC_INK, 2) + 2;
    int rank, most;
    const char *desc = "Listings your Free Market shop holds.";
    if (row == ROW_MARKET) {
        rank = gMarket.slots;
        most = MARKET_LISTINGS;
        snprintf(b, sizeof b, "%d of %d", rank, most);
    } else {
        rank = gGristRank[row];
        most = gGristUpgrades[row].maxRank;
        desc = gGristUpgrades[row].desc;
        snprintf(b, sizeof b, "Rank %d of %d", rank, most);
    }
    Part_Small(CARD_X, y, b, TC_MUTED);
    y += 9;
    for (int k = 0; k < most && most <= 6; k++)
        Text_FillRect(CARD_X + k * 13, y, 11, 4, k < rank ? PC_BRASS : PC_FOLD);
    y += most <= 6 ? 9 : 3;
    Text_SetSmall(strlen(desc) > 52);
    y += (strlen(desc) > 52 ? 9 : 11) * Text_DrawWrappedN(CARD_X, y, CARD_W, desc, PC_INK, 6) + 3;
    Text_SetSmall(false);
    if (row != ROW_MARKET) {
        Grist_EffectText(row, (u8)rank, b, sizeof b);
        Text_DrawFit(CARD_X, y < 154 ? y : 154, CARD_W, b, TC_GREEN);
    }
    Text_SetFlat(false);
}

static void Draw(void)
{
    char b[24], n[16];
    BuildRows();
    if (sSel >= sRows)
        sSel = 0;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Focus_Begin();
    Text_Draw(8, 43, "Grist Wonders", TC_WHITE);
    snprintf(b, sizeof b, "%u unlocked", sRows);
    if (sRows)
        Text_DrawRight(248, 43, b, PC_FOLD);
    for (int k = 0; k < WON_N; k++) {
        bool on = k < sWon;
        SubGfx_TreeIconPx((u8)(TREE_WON + k), on ? RowIcon(sRow[k]) : 0, WON_X(k) + 2, WON_Y + 1, TREE_TONE_NORMAL, 2, 24, on);
        if (on)
            Focus_Add(WON_X(k), WON_Y, 27, 29);
        if (on && k == sSel)
            Mark(WON_X(k) - 1, WON_Y);
    }
    int first = sWon + Page() * MNT_N;
    for (int k = 0; k < MNT_N; k++) {
        int i = first + k;
        if (i >= sRows) {
            SubGfx_HideCell((u8)k);
            continue;
        }
        SubGfx_SetCellBigEx((u8)k, DeedItem(sRow[i]), PLACE_X(k) + 3, MNT_Y(k) + 1, 2, false);
        Focus_Add(PLACE_X(k), MNT_Y(k) - 2, 29, 29);
        if (i == sSel)
            Mark(PLACE_X(k), MNT_Y(k) - 2);
        if (Mount_Active() == (sRow[i] & 0x7F))
            Part_SmallC(PLACE_X(k) + 14, MNT_Y(k) + 19, "Riding", TC_GOLD);
    }
    DrawCard();
    Ui_FormatThousands(n, sizeof n, gPlayer.grist);
    snprintf(b, sizeof b, "\x82%s Grist", n);
    Text_DrawFit(10, FOOT_Y + 2, 80, b, TC_GOLD);
    if (Pages() > 1) {                          // (the arrows of the mounts' shelves)
        snprintf(b, sizeof b, "%d / %d", Page() + 1, Pages());
        Text_DrawCentered(145, FOOT_Y + 2, b, TC_WHITE);
        for (int k = 0; k < 2; k++) {
            Part_Button(k ? 172 : 102, FOOT_Y, 16, k ? ">" : "<", true, 0);
            Focus_Add(k ? 172 : 102, FOOT_Y, 16, 15);
        }
    }
    ScrollPlate(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, 0);
    Focus_Add(UI_BACKP_X, FOOT_Y, UI_BACKP_W, 15);
    Focus_Draw();
}

static void Open(void)
{
    SubGfx_Acquire();
    SubGfx_UseBig();
    Ui_PagePanel();
    Ui_Backdrop("wonder_cart");
    Text_SetPostLook();
    Focus_Reset();
    sSel = 0;
    Draw();
}

static void Close(void)
{
    SubGfx_TreeIconsFree();
    for (int c = 0; c <= CELL_CARD; c++)
        SubGfx_HideCell((u8)c);
    SubGfx_Release();
    Text_SetShop(false);
}

static void Turn(int d)
{
    int p = (Page() + Pages() + d) % Pages();
    sSel = (u8)(sWon + p * MNT_N);
    Sfx_Play(SND_CURSOR);
    Draw();
}

static void Update(const UiTouch *in)
{
    UiTouch t = *in;
    if (Focus_Nav(gUiNav, &t) == FOCUS_MOVED) {
        Draw();
        return;
    }
    if (!t.down)
        return;
    if (Ui_In(t.x, t.y, UI_BACKP_X, FOOT_Y - 3, UI_BACKP_W, 21)) {
        Ui_Back();
        return;
    }
    if (Pages() > 1 && Ui_In(t.x, t.y, 98, FOOT_Y - 3, 94, 21)) {
        Turn(t.x < 145 ? -1 : 1);
        return;
    }
    int at = -1;
    for (int k = 0; k < sWon && k < WON_N; k++)
        if (Ui_In(t.x, t.y, WON_X(k) + 1, WON_Y, 25, 33))
            at = k;
    for (int k = 0; k < MNT_N; k++)
        if (sWon + Page() * MNT_N + k < sRows && Ui_In(t.x, t.y, PLACE_X(k), MNT_Y(k) - 4, 29, 33))
            at = sWon + Page() * MNT_N + k;
    if (at >= 0) {
        if (at != sSel)
            Sfx_Play(SND_CURSOR);
        sSel = (u8)at;
        Draw();
        return;
    }
    if (!sRows || !IsMount(sRow[sSel]))
        return;
    u8 m = sRow[sSel] & 0x7F;
    if (Ui_In(t.x, t.y, RIDE_X - 2, RIDE_Y - 2, RIDE_W + 4, 19)) {
        Mount_Ride(Mount_Active() == m ? -1 : m);
        Draw();
        return;
    }
    UiTip_Tap(&t, DeedItem(sRow[sSel]), CARD_X, 66, CARD_W, 56, 44);        // a mount's deed: its tooltip
}

const UiPageDef gPageGrist = { Open, Update, Close };
