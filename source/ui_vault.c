// The weekly chest page (vault.h). Ways in (also the Vault Chest beside the major towns' boards,
// npc.c NPC_OPENS_VAULT, claim mode as the Ledger's):
//  - the Croft Ledger's Weekly button (ui_croft.c; the Croft's 4 NPC places are taken): claim mode. With a set waiting, its pieces
//    (one per unlocked slot, rolled on first open) stand in a row; tap one for the standard item tooltip (UiTip_Show,
//    as the Bag / shop / Wardrobe), and Take (the bar) keeps the picked one; the rest go.
//  - Journal > Rep > Weekly: this week's progress only (bars per track) and how many pieces wait.
// Text states results: "Dungeons 2/4", "3 pieces waiting". Art is placeholder (ui_dungeon_art.c).
// the dungeon entry window's look: its backdrop, frame, header (icon, title, second line) and a
// framed card where the dungeon has its two buttons; the hand-rolled item card is gone (the tooltip instead).
// a Stakes view: the pieces' level range, the focus (the kind of
// gear they roll as: < Weapon >), and the seven slots with their quality floor and whether they're open. A waiting set
// no longer rolls when the chest opens: its Stakes show first, and Open rolls it in the focus.
#include <stdio.h>
#include <string.h>

#include "inventory.h"
#include "npc.h"
#include "player.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_dungeon_art.h"
#include "ui_upgrade.h"
#include "ui_slots.h"
#include "vault.h"
#include "gen/assets.h"

#define WIN_X    DART_WIN_X             // the window and its header: ui_dungeon_art.h (the dungeon entry window's)
#define WIN_Y    DART_WIN_Y
#define WIN_W    DART_WIN_W
#define WIN_H    DART_WIN_H
#define CARD_X   (WIN_X + 5)            // the body's card (where the dungeon window has its buttons)
#define CARD_Y   DART_BODY_Y
#define CARD_W   (WIN_W - 10)
#define CARD_H   86
#define TRACK_Y  (CARD_Y + 3)
#define TRACK_H  22
#define ROW_Y    (CARD_Y + 8)           // the pieces (claim mode)
#define CELL     30
#define NAME_Y   (ROW_Y + CELL + 8)     // the picked piece's name (a tap: its tooltip again)
#define TIP_TOP  44                     // tooltips go no higher
#define TAB_X    6                      // claim mode: Rewards / Progress
#define TAB_W    66
#define TAKE_X   126                    // the picked piece: Take
#define TAKE_W   64
#define BAR_Y    172
#define KIND_Y   (CARD_Y + 17)          // the kinds ticked: Weapon / Armor / Jewelry
#define KIND_W   60
#define KIND_X(k) (CARD_X + 6 + (k) * (KIND_W + 4))
#define FOC_W    112                    // the favoured piece: < Gloves >
#define FOC_X    (CARD_X + 50)
#define FOC_Y    (CARD_Y + 35)
#define STK_Y    (CARD_Y + 55)          // a row per track: its slots
#define STK_H    10

enum { V_PIECES, V_STAKES, V_PROGRESS };
static bool sClaim;
static u8 sView;
static s8 sSel = -1;
static u8 sCells;                       // slots shown, in order
static u8 sSlotOf[8];

void UiVault_Open(bool claim)
{
    sClaim = claim;
    Ui_PushPage(&gPageVault);
}

static int RowX(void) { return 128 - sCells * CELL / 2; }

static void DrawTracks(int y)
{
    static const char *const kName[VTRACK_COUNT] = { "Dungeons", "World bosses", "Notices" };
    char b[40];
    for (int t = 0; t < VTRACK_COUNT; t++, y += TRACK_H) {
        int n = Vault_Count(t), tiers = Vault_Tiers(t), top = Vault_Goal(t, tiers - 1), next = top;
        for (int k = tiers - 1; k >= 0; k--)
            if (n < Vault_Goal(t, k))
                next = Vault_Goal(t, k);
        snprintf(b, sizeof b, "%s %d/%d", kName[t], n < next ? n : next, next);
        Text_Draw(CARD_X + 6, y, b, n >= top ? TC_GREEN : TC_WHITE);
        // the bar: the track's whole length, a notch at each threshold
        int bx = CARD_X + 6, bw = CARD_W - 12 - 56, by = y + TEXT_LINE_H + 1;
        Text_FillRect(bx, by, bw, 6, TC_CHIP_EDGE);
        Text_FillRect(bx + 1, by + 1, bw - 2, 4, TC_CELL);
        int fill = (int)((n < top ? n : top) * (bw - 2) / top);
        if (fill > 0)
            Text_FillRect(bx + 1, by + 1, fill, 4, TC_GOLD);
        for (int k = 0; k < tiers; k++) {
            int g = Vault_Goal(t, k), nx = bx + 1 + g * (bw - 2) / top;
            Text_FillRect(nx - 1, by - 1, 2, 8, n >= g ? TC_GREEN : TC_WHITE);
        }
        int got = 0;                                    // unlocked slots of this track, as chest marks
        for (int k = 0; k < tiers; k++)
            got += n >= Vault_Goal(t, k);
        snprintf(b, sizeof b, "%d/%d", got, tiers);
        Text_DrawRight(CARD_X + CARD_W - 6, y + 4, b, got ? TC_GOLD : TC_MUTED);
    }
}

static bool Unrolled(void)              // claim mode: a set waits, not rolled yet
{
    const VaultPend *p = sClaim ? Vault_Waiting() : NULL;
    return p && !p->rolled;
}

static void DrawStakes(void)
{
    static const char *const kTrack[VTRACK_COUNT] = { "Dungeons", "World bosses", "Notices" };
    static const u8 kFirst[VTRACK_COUNT] = { 0, 3, 5 };
    char b[48];
    int lo, hi;
    Vault_LevelRange(&lo, &hi);
    // a range, not pieces
    u8 fl = Vault_SlotFloor(0);
    snprintf(b, sizeof b, "%s or better, Lv %d-%d", Text_RarityName(fl) ? Text_RarityName(fl) : "Any", lo, hi);
    Text_Draw(CARD_X + 6, CARD_Y + 3, b, Text_RarityColor(fl));
    // the pills' words in the page's own font (the small one sat lost in full-size pills);
    // the slot table under them stays small
    for (int k = 0; k < VKIND_COUNT; k++) {             // ticks
        bool on = Vault_KindOn(k);
        Text_Pill(KIND_X(k), KIND_Y, KIND_W, 14, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(KIND_X(k) + KIND_W / 2, KIND_Y + 1, Vault_KindName(k), on ? TC_GREEN : TC_MUTED);
    }
    Text_Draw(CARD_X + 8, FOC_Y + 1, "Favor", TC_WHITE);
    Text_Pill(FOC_X, FOC_Y, FOC_W, 14, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_Draw(FOC_X + 4, FOC_Y + 1, "<", TC_GOLD);
    Text_DrawRight(FOC_X + FOC_W - 4, FOC_Y + 1, ">", TC_GOLD);
    Text_DrawCentered(FOC_X + FOC_W / 2, FOC_Y + 1, Vault_FavName(Vault_Fav()), Vault_Fav() ? TC_GREEN : TC_MUTED);
    Text_SetSmall(true);
    const VaultPend *w = Unrolled() ? Vault_Waiting() : NULL;   // a waiting set: its slots; else this week's
    for (int t = 0, y = STK_Y; t < VTRACK_COUNT; t++, y += STK_H) {
        Text_Draw(CARD_X + 8, y, kTrack[t], TC_WHITE);
        int n = Vault_Tiers(t), open = 0;
        for (int k = 0; k < n; k++) {
            int sl = kFirst[t] + k;
            bool on = w ? (w->slots >> sl) & 1 : Vault_SlotOpen(sl);
            open += on;
            snprintf(b, sizeof b, "%u", Vault_Goal(t, k));
            // each slot a small box with its goal in it, edged green once open (the bare
            // numbers read as a table with no headers)
            int sx = CARD_X + 88 + k * 22;
            Text_Pill(sx, y - 1, 19, 9, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GREEN : TC_CHIP_EDGE);
            Text_DrawCentered(sx + 10, y, b, on ? TC_GREEN : TC_MUTED);
        }
        snprintf(b, sizeof b, "%d/%d %s", open, n, w ? "in this chest" : "open");
        Text_DrawRight(CARD_X + CARD_W - 8, y, b, open ? TC_GREEN : TC_MUTED);
    }
    Text_SetSmall(false);
}

static u16 Picked(void)
{
    const VaultPend *p = sClaim ? Vault_Waiting() : NULL;
    return p && sSel >= 0 && sSel < sCells ? p->item[sSlotOf[sSel]] : ITEM_NONE;
}

static void Draw(void)
{
    char b[48];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    DunArt_Frame(WIN_X, WIN_Y, WIN_W, WIN_H);
    const VaultPend *p = sClaim ? Vault_Waiting() : NULL;
    // the Gilded Coffer's icon in the header (the drawn box was a flat orange block); cell 9:
    // the pieces use 0..7
    SubGfx_SetCellBigEx(9, ITEM_GILDED_COFFER, DART_ICON_X - 16, DART_ICON_Y - 15, 1, false);
    Text_Draw(DART_TEXT_X, WIN_Y + 4, "Weekly Chest", TC_GOLD);
    if (!Vault_Active()) {
        Text_Draw(DART_TEXT_X, WIN_Y + 15, "No clock set", TC_MUTED);
    } else {
        u32 s = Vault_SecsToReset();
        snprintf(b, sizeof b, "Resets in %lud %luh", (unsigned long)(s / 86400), (unsigned long)(s % 86400 / 3600));
        Text_Draw(DART_TEXT_X, WIN_Y + 15, b, TC_MUTED);
    }
    DunArt_Card(CARD_X, CARD_Y, CARD_W, CARD_H);
    for (int c = 0; c < 8; c++) {
        SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
        SubGfx_SetCellBig((u8)c, ITEM_NONE, 0, 0, false);
    }
    if (sView == V_PIECES && !(p && p->rolled))
        sView = V_STAKES;
    if (sView == V_PIECES) {
        sCells = 0;
        for (int s2 = 0; s2 < VAULT_SLOTS; s2++)
            if ((p->slots >> s2) & 1)
                sSlotOf[sCells++] = (u8)s2;
        for (int c = 0; c < sCells; c++) {
            int x = RowX() + c * CELL, y = ROW_Y;
            u16 it = p->item[sSlotOf[c]];
            if (it == ITEM_NONE) {
                Text_DrawCentered(x + CELL / 2, y + 8, "-", TC_MUTED);
                continue;
            }
            SubGfx_SetCellBigEx((u8)c, it, x + 3, y + 3, 1, false);   // (over the card's fill)
            Text_Ring(x + CELL / 2, y + CELL / 2, CELL / 2 - 1, c == sSel ? TC_GOLD : Text_RarityColor(gItems[it].rarity));
            if (c == sSel)
                Text_Ring(x + CELL / 2, y + CELL / 2, CELL / 2, TC_GOLD);
            UiUpgrade_Badge(x + CELL / 2 - 4, y + CELL, it, NULL);      // under it: these icons draw over the text
        }
        u16 it = Picked();
        if (it != ITEM_NONE) {                          // the picked piece: its name (its stats are the tooltip's)
            Text_DrawCentered(128, NAME_Y, gItems[it].name, Text_RarityColor(gItems[it].rarity));
        } else {
            sSel = -1;
            snprintf(b, sizeof b, "%d piece%s", sCells, sCells == 1 ? "" : "s");
            Text_DrawCentered(128, NAME_Y, b, TC_WHITE);
        }
        if (Vault_WaitingSets() > 1)
            Text_DrawCentered(128, NAME_Y + TEXT_LINE_H + 2, "1 more set waiting", TC_GOLD);
    } else if (sView == V_STAKES) {
        sSel = -1;
        DrawStakes();
    } else {
        sSel = -1;
        DrawTracks(TRACK_Y);
        const VaultPend *w = Vault_Waiting();
        if (w && !sClaim) {
            int n = 0;
            for (int s2 = 0; s2 < VAULT_SLOTS; s2++)
                n += (w->slots >> s2) & 1;
            snprintf(b, sizeof b, "Waiting at the chest: %d piece%s", n, n == 1 ? "" : "s");
            Text_DrawCentered(128, TRACK_Y + 3 * TRACK_H + 2, b, TC_GOLD);
        } else if (sClaim && !w) {
            Text_DrawCentered(128, TRACK_Y + 3 * TRACK_H + 2, "Nothing waiting", TC_MUTED);
        }
    }
    Text_FillRect(0, BAR_Y - 2, UI_BACKP_X - 2, 20, TC_CLEAR);
    // the view pill names the view it goes to (Stakes / Pieces -> Progress -> back)
    Ui_TabPill(TAB_X, BAR_Y, TAB_W, 16, sView != V_PROGRESS ? "Progress" : p && p->rolled && sClaim ? "Pieces" : "Stakes",
               false);
    const char *act = sView == V_PIECES && Picked() != ITEM_NONE ? "Take" : sView == V_STAKES && Unrolled() ? "Open" : NULL;
    if (act) {                                      // the Wardrobe's action pill (on: green, gold edge)
        Text_Pill(TAKE_X, BAR_Y, TAKE_W, 16, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(TAKE_X + TAKE_W / 2, BAR_Y + 2, act, TC_WHITE);
    }
    Ui_BackPill();
}

static void Open(void)
{
    SubGfx_Acquire();
    SubGfx_UseBig();
    Ui_PagePanel();
    DunArt_Backdrop();                              // the dungeon entry window's scene
    sSel = -1;
    const VaultPend *p = sClaim ? Vault_Waiting() : NULL;
    sView = p && p->rolled ? V_PIECES : V_STAKES;   // a set rolled already: its pieces; else what's at stake
    Draw();
}

static void Close(void)
{
    SubGfx_Release();
    if (sClaim)
        Npc_EndTalk();
}

static void Take(void)
{
    const VaultPend *p = Vault_Waiting();
    if (p && sSel >= 0 && Vault_Take(sSlotOf[sSel])) {
        sSel = -1;
        sView = V_STAKES;                           // a second set waiting: its stakes next (Open rolls it)
    }
    Draw();
}

static void OpenChest(void)                 // roll the waiting set in the focus: its pieces
{
    if (Unrolled() && Vault_Roll()) {
        sView = V_PIECES;
        sSel = -1;
    }
    Draw();
}

static void Update(const UiTouch *t)
{
    const VaultPend *p = sClaim ? Vault_Waiting() : NULL;
    if (gUiNav & KEY_A) {
        if (sView == V_PIECES && Picked() != ITEM_NONE) {
            Take();
            return;
        }
        if (sView == V_STAKES && Unrolled()) {
            OpenChest();
            return;
        }
    }
    if (sView == V_STAKES && (gUiNav & (KEY_LEFT | KEY_RIGHT))) {   // the favoured piece: < >
        Vault_SetFav((u8)((Vault_Fav() + ((gUiNav & KEY_RIGHT) ? 1 : VAULT_FAV_COUNT - 1)) % VAULT_FAV_COUNT));
        Draw();
        return;
    }
    if (!t->down)
        return;
    if (sView == V_STAKES) {
        for (int k = 0; k < VKIND_COUNT; k++)
            if (Ui_In(t->x, t->y, KIND_X(k), KIND_Y - 1, KIND_W, 16)) {
                Vault_ToggleKind(k);
                Draw();
                return;
            }
        if (Ui_In(t->x, t->y, FOC_X, FOC_Y - 1, FOC_W, 16)) {
            bool next = t->x >= FOC_X + FOC_W / 2;
            Vault_SetFav((u8)((Vault_Fav() + (next ? 1 : VAULT_FAV_COUNT - 1)) % VAULT_FAV_COUNT));
            Draw();
            return;
        }
    }
    if (sView == V_STAKES && Unrolled() && Ui_In(t->x, t->y, TAKE_X, BAR_Y - 2, TAKE_W, 20)) {
        OpenChest();
        return;
    }
    if (sView == V_PIECES && p) {
        for (int c = 0; c < sCells; c++) {
            int x = RowX() + c * CELL;
            if (Ui_In(t->x, t->y, x, ROW_Y, CELL, CELL)) {  // a piece: picked, and its tooltip
                u16 it = p->item[sSlotOf[c]];
                if (it != ITEM_NONE) {
                    sSel = (s8)c;
                    Draw();
                    UiTip_Show(it, x, ROW_Y, CELL, TIP_TOP, -1, 0);
                }
                return;
            }
        }
        if (Picked() != ITEM_NONE && UiTip_Tap(t, Picked(), CARD_X, NAME_Y - 2, CARD_W, 14, TIP_TOP))   // its name
            return;
        if (Picked() != ITEM_NONE && Ui_In(t->x, t->y, TAKE_X, BAR_Y - 2, TAKE_W, 20)) {
            Take();
            return;
        }
    }
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (Ui_In(t->x, t->y, TAB_X, BAR_Y - 2, TAB_W, 20)) {
        sView = sView != V_PROGRESS ? V_PROGRESS : p && p->rolled && sClaim ? V_PIECES : V_STAKES;
        Draw();
    }
}

static bool Back(void)
{
    if (sSel >= 0) {
        sSel = -1;
        Draw();
        return true;
    }
    return false;
}

const UiPageDef gPageVault = { Open, Update, Close, Back, false, true };
