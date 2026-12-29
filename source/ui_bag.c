// Bag page: MapleStory-style grid, streamlined (one tap = details, drag =
// actions), Fantasy Life look. Tabs EQUIP / USE / ETC / CASH and LIFE, the reagent bag (inventory.h INV_LIFE):
// its stacks only, sorted by group (ore, timber, herbs, fish, crops, trap loot, crafted, monster drops), with a row of
// group chips where the Use tab has the Auto potion's keys. It keeps its own order: no Sort, no rearranging.
// Dragging across pages (ui_drag.h): held at the grid's left / right edge the page turns under the item; it
// drops into any slot there (merge / swap as before). Why it was stuck: the drag was a screen cell (sPress), so the slot
// it came from was whatever that cell showed on the page in view. Now it is the tab's slot (sDragIdx). The trash and the
// merchant take an item only once it has rested on them a moment (the lid open, the merchant leaning in).
// Drag an icon onto the trash can (any map) or the merchant (towns only).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "textfile.h"
#include "collect.h"
#include "companion.h"
#include "inventory.h"
#include "loadout.h"
#include "junk.h"
#include "lootfilter.h"
#include "mob.h"
#include "quest.h"
#include "level.h"
#include "life.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "shop.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_drag.h"
#include "ui_upgrade.h"
#include "ui_slots.h"
#include "fx.h"
#include "gen/assets.h"

#define TAB_Y     42
#define TAB_W     37
#define GRID_X    8
#define GRID_Y    58
#define CELL      30            // round slots (Fantasy Life style) across the whole width, 8 x 3
#define COLS      8
#define ROWS      3
#define ICON_OFS  3             // the big icon's 24 px box centred in its 30 px cell
#define CELLS     (COLS * ROWS)
static int sDetX = 150;         // the detail card pops up over the half of the grid away from the item
#define DETAIL_X  sDetX
#define DETAIL_W  94
static int sBtnY = 139;         // the card's action button row (set when the card is drawn)
#define EQUIP_BTN_Y sBtnY
static int sBindY = 116;        // Use tab: key chips (bind a consumable to Y / X / R / L): card or bottom strip
#define BIND_Y    sBindY
#define AUTO_X    86            // bottom strip, nothing selected (Use tab): the Auto potion's keys
#define BIND_W    16
// L, then the hot-bar's item slots (presets: Y X, and R+Y R+X while R is held; bound in the bar in use)
#define BIND_KEYS 5
static const u8 kBindKey[BIND_KEYS] = { HOTITEM_L, 1, 2, HOTKEY_ROW + 1, HOTKEY_ROW + 2 };
static const char *const kBindName[BIND_KEYS] = { "L", "Y", "X", "RY", "RX" };
#define TRASH_X   6
#define TRASH_Y   158
#define MERCH_X   44
#define MERCH_Y   158
#define DRAG_SLOP 4
// the loot filter's pill, over Back; the card's "mark to sell" row
#define FILT_X    BACK_X
#define FILT_Y    (BACK_Y - 18)
#define FILT_W    BACK_W
#define SORT_W    34
#define SORT_X    (FILT_X - SORT_W - 2)
#define TARGET_DWELL 8              // frames over the trash / the merchant before it takes what's dropped
static int sMarkX, sMarkY = -100;   // the card's $ toggle (mark to sell)
static int sFavX, sFavY = -100;     // the card's star toggle (a favourite: lootfilter.h Fav_*)

// the piece in that bag slot is a favourite (only the Equip tab's gear carries the star)
static bool FavAt(u8 tab, int idx) { return idx >= 0 && Enh_Fav(Inv_Enh(tab, (u8)idx)); }
// the loadout that needs this very piece (loadout.h), -1 none
static int HeldAt(u8 tab, int idx)
{
    return idx >= 0 && tab == ITYPE_EQUIP ? Loadout_Holds(gInv.slot[tab][idx].item, Inv_Enh(tab, (u8)idx)) : -1;
}
static void HeldToast(u8 tab, int idx, const char *what)
{
    char b[64];
    Loadout_HeldText(HeldAt(tab, idx), what, b, sizeof b);
    Sfx_Play(SND_MENU_CLOSE);
    Ui_Toast(b, TC_RED);
}
#define FLY_CELL  (ICON_CELLS - 1)   // spare icon slot for "fly away" animations

enum { ANIM_NONE, ANIM_SNAP, ANIM_TRASH, ANIM_SELL, ANIM_EQUIP, ANIM_USE };

// The trash can and the merchant sit under the text layer (prio 2), so an item card drawn over them hides them
// (the merchant's head covered the card's Equip button when the card opened low on the left).
static void BagProp(u8 ui, int x, int y, bool show)
{
    SubGfx_UiEx((u8)(SOAM_UI_FIRST + ui), ui, x, y, 2, false, show);
}

// the shop's prop: the Gold Sack of Mesos where the merchant's head was (same OAM: SOAM_UI_FIRST is a short
// range, the sprite's own index lies past it)
static void MerchProp(int x, int y, bool show)
{
    SubGfx_UiEx((u8)(SOAM_UI_FIRST + UISPR_MERCHANT), UISPR_MESO_SACK, x, y, 2, false, show);
}


static u8 sTab;
static s8 sSel = -1;
static s8 sPress = -1;              // cell touched this press
static bool sDragging;
static UiDrag sDrag;
static s16 sDragIdx = -1;           // the tab's slot being dragged
static u8 sTarget, sTargetT;        // over the trash (1) / the merchant (2), and for how long
static int sStartX, sStartY, sDragX, sDragY;
static bool sConfirm, sConfirmSell; // the "Discard X?" / "Sell X?" dialog is open

static struct {
    u8 type, t, cell, idx;          // idx: the tab's slot (snap, trash, sell)
    int fx, fy, tx, ty;             // fly from -> to (sprite top-left)
    u16 item, count;
    u32 value;
    bool bulk;                      // ANIM_SELL of every marked stack (the sack's badge)
} sAnim;

// The marked stacks the sack takes in one go: as the shop's Sell marked
// (ui_shop.c BulkTakes): no upgraded gear, something it pays for, and a reagent only from its own tab and not needed
#define BADGE_X   (MERCH_X + 20)
#define BADGE_Y   (MERCH_Y - 6)
#define BADGE_W   16
static u8 sBulkArm;                 // frames left on the badge's "sell?" (the first tap names the total)
static bool BulkTakes(u8 tab, int i);
static int BulkCount(u32 *pay);
static void DrawBadge(void);

// ------------------------------------------------------------------ geometry

static void CellPos(int c, int *x, int *y) { *x = GRID_X + (c % COLS) * CELL; *y = GRID_Y + (c / COLS) * CELL; }

static int CellAt(int px, int py)
{
    if (!Ui_In(px, py, GRID_X, GRID_Y, COLS * CELL, ROWS * CELL))
        return -1;
    return ((py - GRID_Y) / CELL) * COLS + (px - GRID_X) / CELL;
}

// Pages: the grid shows
// CELLS slots at a time, page sPage; cells are screen cells, Base() + cell the bag slot.
static u8 sPage;
// The Life tab's view: its filled slots in group order (one group with a chip on). Rebuilt by BuildView.
static u8 sView[INV_LIFE_CAP], sViewN, sLifeCat;
static bool Life(void) { return sTab == INV_LIFE; }
static int Pages(void)
{
    // the Life
    // tab's All view pages through its whole size, like the other tabs: a bag's 12 new wells show on the last page
    int n = ((Life() ? (sLifeCat ? sViewN : gInv.capacity[INV_LIFE]) : gInv.capacity[sTab]) + CELLS - 1) / CELLS;
    return n < 1 ? 1 : n;
}
static int Base(void) { return sPage * CELLS; }
static const ItemStack sNone = { ITEM_EMPTY, 0 };
static int Idx(int c)                               // screen cell -> the tab's slot (-1: no such slot)
{
    int i = Base() + c;
    if (Life())
        return i < sViewN ? sView[i] : -1;
    return i < gInv.capacity[sTab] ? i : -1;
}
static const ItemStack *Slot(int c)
{
    int i = Idx(c);
    return i >= 0 ? &gInv.slot[sTab][i] : &sNone;
}

static void BuildView(void)                         // keeps the picked item picked (its cell may have moved)
{
    if (!Life())
        return;
    u16 sel = sSel >= 0 ? Slot(sSel)->item : ITEM_EMPTY;
    const ItemStack *s = gInv.slot[INV_LIFE];
    sViewN = 0;
    for (int i = 0; i < gInv.capacity[INV_LIFE]; i++) {
        if (s[i].item == ITEM_EMPTY || (sLifeCat && Inv_LifeCat(s[i].item) != sLifeCat))
            continue;
        int at = sViewN++;
        while (at > 0 && Inv_LifeCmp(s[sView[at - 1]].item, s[i].item) > 0) {
            sView[at] = sView[at - 1];
            at--;
        }
        sView[at] = (u8)i;
    }
    if (sPage >= Pages())
        sPage = (u8)(Pages() - 1);
    if (sSel >= 0) {
        int old = sSel;
        sSel = -1;
        for (int c = 0; c < CELLS; c++)
            if (sel != ITEM_EMPTY && Slot(c)->item == sel && (sSel < 0 || c == old))
                sSel = (s8)c;
    }
}

// the Life tab's group chips, in the gap between the merchant and Filter
#define LCHIP_X   82
#define LCHIP_Y   157
#define LCHIP_W   25
#define LCHIP_H   15
#define LCHIP_COLS 5
static const char *const kLifeCat[LCAT_COUNT] = { "All", "Ore", "Wood", "Herbs", "Fish", "Crops", "Traps", "Made", "Drops" };
static void LifeChipXY(int k, int *x, int *y)
{
    *x = LCHIP_X + k % LCHIP_COLS * (LCHIP_W + 1);
    *y = LCHIP_Y + k / LCHIP_COLS * (LCHIP_H + 1);
}

static void DrawLifeChips(void)
{
    Text_SetSmall(true);
    for (int k = 0; k < LCAT_COUNT; k++) {
        int x, y;
        LifeChipXY(k, &x, &y);
        bool on = k == sLifeCat;
        Text_Pill(x, y, LCHIP_W, LCHIP_H, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(x + LCHIP_W / 2, y + 4, kLifeCat[k], on ? TC_GREEN : TC_MUTED);
    }
    int cx, cy;                                      // how full it is, in the chips' free place
    char buf[16];
    LifeChipXY(LCAT_COUNT, &cx, &cy);
    Text_FillRect(cx, cy, LCHIP_W + 1, LCHIP_H, TC_CLEAR);
    snprintf(buf, sizeof buf, "%u/%u", Inv_Used(INV_LIFE), gInv.capacity[INV_LIFE]);
    Text_DrawRight(cx + LCHIP_W, cy + 4, buf, Inv_Used(INV_LIFE) >= gInv.capacity[INV_LIFE] ? TC_RED : TC_MUTED);
    Text_SetSmall(false);
}

// the page's own Back: a pill bottom right
#define BACK_X    214
#define BACK_Y    172
#define BACK_W    38
#define PG_PREV_X 194
#define PG_NEXT_X 238
#define PG_W      12

static void DrawBackPill(void)
{
    char buf[16];
    int cx = Life() ? BACK_X : BACK_X - 36;          // (clear of the Auto potion keys / the Life chips)
    Text_FillRect(cx, BACK_Y - 1, 254 - cx, 18, TC_CLEAR);
    if (!Life()) {                                   // (Life's is with its chips, DrawLifeChips)
        snprintf(buf, sizeof buf, "%u/%u", Inv_Used(sTab), gInv.capacity[sTab]);     // how full this pocket is
        Text_DrawRight(BACK_X - 4, BACK_Y + 2, buf, Inv_Used(sTab) >= gInv.capacity[sTab] ? TC_RED : TC_MUTED);
    }
    Text_PillBevel(BACK_X, BACK_Y, BACK_W, 16, TC_CHIP_OFF, TC_RED, TC_MUTED, TC_CHIP_OFF, TC_SHADOW);
    Text_DrawCentered(BACK_X + BACK_W / 2, BACK_Y + 2, "Back", TC_WHITE);
    bool on = LootFilter_Any();                      // the loot filter (gold edge: something is being thrown away)
    Text_FillRect(FILT_X, FILT_Y - 1, FILT_W, 17, TC_CLEAR);
    Text_PillBevel(FILT_X, FILT_Y, FILT_W, 16, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE,
                   on ? TC_GOLD : TC_MUTED, TC_CHIP_OFF, TC_SHADOW);
    Text_DrawCentered(FILT_X + FILT_W / 2, FILT_Y + 2, "Filter", on ? TC_GOLD : TC_WHITE);
    Text_FillRect(SORT_X, FILT_Y - 1, SORT_W, LCHIP_Y - FILT_Y + 1, TC_CLEAR);   // (down to the Life chips)
    if (!Life()) {                                   // (the reagent bag is always in order)
        Text_FillRect(SORT_X, FILT_Y - 1, SORT_W, 17, TC_CLEAR);
        Text_PillBevel(SORT_X, FILT_Y, SORT_W, 16, TC_CHIP_OFF, TC_CHIP_EDGE, TC_MUTED, TC_CHIP_OFF, TC_SHADOW);
        Text_DrawCentered(SORT_X + SORT_W / 2, FILT_Y + 2, "Sort", TC_WHITE);
    }
}

// ------------------------------------------------------------------ drawing

static void DrawTabs(void)
{
    Text_FillRect(4, TAB_Y, 248, 14, TC_CLEAR);
    for (int i = 0; i < INV_TABS; i++) {
        bool on = Inv_TabAt(i) == sTab;
        // the open tab stands up with a highlight; the others sit back a pixel
        if (on)
            Text_PillBevel(6 + i * TAB_W, TAB_Y, TAB_W - 4, 14, TC_CHIP_ON, TC_CHIP_EDGE, TC_GOLD, TC_CHIP_OFF,
                           TEXT_NO_SHADOW);
        else
            Text_Pill(6 + i * TAB_W, TAB_Y + 1, TAB_W - 4, 13, TC_CHIP_OFF, TC_CHIP_EDGE);
        Ui_DrawCatLabel(6 + i * TAB_W + (TAB_W - 4) / 2, TAB_Y + (on ? 1 : 2), TAB_W - 6, Inv_TabAt(i),
                        on ? TC_GREEN : TC_MUTED);
    }
    char buf[16];                                    // the pager: < 1/N >
    bool prev = sPage > 0, next = sPage + 1 < Pages();
    Text_Pill(PG_PREV_X, TAB_Y, PG_W, 14, TC_CHIP_OFF, prev ? TC_CHIP_EDGE : TC_CLEAR);
    Text_DrawCentered(PG_PREV_X + PG_W / 2, TAB_Y + 1, "<", prev ? TC_GOLD : TC_MUTED);
    snprintf(buf, sizeof buf, "%u/%d", sPage + 1, Pages());
    Text_DrawCentered((PG_PREV_X + PG_W + PG_NEXT_X) / 2, TAB_Y + 1, buf, TC_MUTED);
    Text_Pill(PG_NEXT_X, TAB_Y, PG_W, 14, TC_CHIP_OFF, next ? TC_CHIP_EDGE : TC_CLEAR);
    Text_DrawCentered(PG_NEXT_X + PG_W / 2, TAB_Y + 1, ">", next ? TC_GOLD : TC_MUTED);
}

static void DrawCell(int c)
{
    int x, y;
    CellPos(c, &x, &y);
    const ItemStack *s = Slot(c);
    bool sel = c == sSel;
    bool gear = s->item != ITEM_EMPTY && gItems[s->item].type == ITYPE_EQUIP;
    // the slot is a well in the parchment (a gradient sprite, tinted by rarity); a gold ring only when selected
    Text_FillRect(x, y, CELL, CELL, TC_CLEAR);
    // no stitched ring, no brass / rarity rim; the well's gradient alone
    if (sel)
        UiSlot_SelRing(x, y, CELL, TC_GOLD);
    u8 well = s->item == ITEM_EMPTY ? 0xFF : gItems[s->item].rarity;
    if (Base() + c >= gInv.capacity[sTab])               // a slot the bag doesn't have yet: no pocket at all
        well = WELL_HIDE;
    SubGfx_SetWell((u8)c, x, y, well);
    bool lifted = sDragging && sDragIdx >= 0 && Idx(c) == sDragIdx;
    SubGfx_SetCellBig(c, s->item == ITEM_EMPTY ? ITEM_NONE : s->item, x + ICON_OFS, y + ICON_OFS, lifted);
    if (gear && !lifted)                             // can you wear it: check / cross in the corner
        UiUpgrade_Badge(x + CELL - 8, y + 2, s->item, Inv_Enh(sTab, (u8)Idx(c)));
    else if (s->item != ITEM_EMPTY && !lifted && Life_ToolEquipped(s->item))   // the tool picked
        UiSlot_Badge(x + CELL - 8, y + 2, true);
    if (s->item != ITEM_EMPTY && !lifted && SellMark_Is(s->item))   // marked to sell: a gold $ in the top-left corner
        Text_DrawOutlinedRight(x + 9, y + 1, "$", TC_SHADOW, TC_GOLD);
    if (s->item != ITEM_EMPTY && !lifted && FavAt(sTab, Idx(c)))   // a favourite: a gold star, bottom left
        UiSlot_FavMark(x + 4, y + CELL - 9);
    if (s->item != ITEM_EMPTY && s->count > 1 && !lifted) {
        char n[8];
        snprintf(n, sizeof n, "%u", s->count);
        Text_DrawOutlinedRight(x + CELL - 3, y + CELL - 11, n, TC_SHADOW, TC_WHITE);   // cream on dark ink
    }
}

// the slots a boss-leather bag added sat on a lighter patch sewn onto the satchel, with a gold seam.
// gone: every slot looks the same, whichever bag gave it.

static void DrawGrid(void)
{
    // its top ran along the tab pills' last row (TAB_Y + 13), so the order
    // of DrawTabs / DrawGrid decided which won: a row lower, the seam and the tabs never share a pixel
    UiSlot_StitchRect(GRID_X - 5, GRID_Y - 2, COLS * CELL + 10, ROWS * CELL + 5, TC_MUTED);   // the pocket seam
    for (int c = 0; c < CELLS; c++)
        DrawCell(c);
}

// ------------------------------------------------------------------ the detail card
// A box sized to its content, anchored beside the tapped slot (right of it, or left when there's no
// room). Laid out top to bottom: name, details, key chips (consumables), then the action button + price.
// It's measured first with a dry run (sDry: nothing drawn, only y advances), then drawn.
static bool sDry;
static int sCardX, sCardY, sCardW, sCardH;     // the open card (touch: taps inside it never reach slots)

static int DT(int x, int y, const char *s, u8 c) { return sDry ? x + Text_Width(s) : Text_Draw(x, y, s, c); }
static void DTR(int rx, int y, const char *s, u8 c) { if (!sDry) Text_DrawRight(rx, y, s, c); }
static void DTC(int cx, int y, const char *s, u8 c) { if (!sDry) Text_DrawCentered(cx, y, s, c); }
static void DTF(int x, int y, int w, const char *s, u8 c) { if (!sDry) Text_DrawFit(x, y, w, s, c); }
static void DTP(int x, int y, int w, int h, u8 f, u8 e) { if (!sDry) Text_Pill(x, y, w, h, f, e); }
static int DTW(int x, int y, int w, const char *s, u8 c, int maxLines)
{
    if (!sDry)
        return Text_DrawWrappedN(x, y, w, s, c, maxLines);
    int n = 0;
    for (const char *p = s; *p && n < maxLines; n++) {
        const char *q = Text_WrapSkip(p, w, 1);
        if (q == p)
            break;
        p = q;
    }
    return n ? n : 1;
}

// An item's description: up to 4 lines in the card font, else the whole text in the small font
// (B3: "Raw materials for Tinkerer turrets, charges and..." was cut at 4 lines). Returns the height used.
static int DescBlock(int x, int y, const char *s, u8 c)
{
    const char *more = Text_WrapSkip(s, DETAIL_W, 4);
    if (!more || !*more)
        return TEXT_LINE_H * DTW(x, y, DETAIL_W, s, c, 4);
    Text_SetSmall(true);
    int n = DTW(x, y, DETAIL_W, s, c, 12);
    Text_SetSmall(false);
    return TEXT_SMALL_LINE_H * n + 2;
}

static void StatLine(int x, int *y, int stat, int v)
{
    char b[24];
    snprintf(b, sizeof b, "%s +%d%s", gStatLabel[stat], v, Stat_IsPct(stat) ? "%" : "");
    DT(x, *y, b, TC_WHITE);
    *y += TEXT_LINE_H;
}

// Equip details: ui_slots.c UiCard_Gear (shared with the Free Market's stall cards).
static int DrawGear(int x, int y, u16 item, const ItemEnh *enh) { return UiCard_Gear(x, y, DETAIL_W, item, enh, !sDry); }

// Key chips L Y X RY RX for a consumable (or ITEM_AUTO); gold = bound there. Label at y, chips below it.
static int DrawBindRow(int x, int y, u16 item, const char *label, u8 labelColor)
{
    DT(x, y, label, labelColor);
    sBindY = y + 12;
    for (int k = 0; k < BIND_KEYS; k++) {
        bool on = gPlayer.hotItem[kBindKey[k]] == item;
        DTP(x + k * (BIND_W + 2), BIND_Y, BIND_W, 14, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
        DTC(x + k * (BIND_W + 2) + BIND_W / 2, BIND_Y + 1, kBindName[k], on ? TC_GOLD : TC_WHITE);
    }
    return BIND_Y + 16;
}

// The card's contents from (x, y). Returns the y after the last row.
static int DetailBody(int x, int y)
{
    const ItemStack *s = Slot(sSel);
    const ItemData *it = &gItems[s->item];
    char b[64];
    const ItemEnh *enh = Inv_Enh(sTab, (u8)Idx(sSel));
    Enh_Name(b, sizeof b, s->item, enh);
    // the whole name, up to 4 lines (qa: 2 lines cut "Circle of Ancient Strength of the Tiger" to
    // "Circle of Ancient...", the part that tells the rings apart); the card is measured, so it grows
    const char *more = Text_WrapSkip(b, DETAIL_W, 2);
    if ((more && *more) || gUiSetTierCap < -1) {   // (beta 16c B6: a crafted prefix made it too long) small type
        Text_SetSmall(true);
        y += TEXT_SMALL_LINE_H * DTW(x, y, DETAIL_W, b, Text_RarityColor(it->rarity), 4) - 1;
        Text_SetSmall(false);
    } else {
        y += TEXT_LINE_H * DTW(x, y, DETAIL_W, b, Text_RarityColor(it->rarity), 4);
    }
    // the tooltip's gold check (ui_slots.c TipLoggedMark), at the rarity line's end
    // the Wardrobe mark: a coat hanger, green once kept there, red while not (ui_slots.c)
    bool logged = Wardrobe_Storable(s->item);
    bool star = enh != NULL;                        // the Equip tab's gear: the favourite star's toggle
    sFavY = -100;
    if (Text_RarityName(it->rarity) || logged || star) {   // the rarity in words, not colour alone
        if (Text_RarityName(it->rarity))
            DT(x, y, Text_RarityName(it->rarity), Text_RarityColor(it->rarity));
        if (logged && !sDry)
            UiSlot_WardrobeMark(x + DETAIL_W - 8, y, s->item);
        if (star) {                                 // left of the coat hanger, at the line's right end
            sFavX = x + DETAIL_W - (logged ? 26 : 13);
            sFavY = y - 1;
            if (!sDry)
                UiSlot_FavChip(sFavX, sFavY, enh->fav);
        }
        y += star ? TEXT_LINE_H + 2 : TEXT_LINE_H;
    }
    const char *act = NULL;
    u8 actFill = TC_CHIP_ON, actEdge = TC_CHIP_EDGE, actInk = TC_GREEN;
    if (Life_ToolSkill(s->item) >= 0) {             // a life skill tool: equipment, gear's card (ui_slots.c)
        Text_SetSmall(true);
        y = UiCard_Tool(x, y, DETAIL_W, s->item, !sDry);
        Text_SetSmall(false);
        // its description too: a tier 1 tool's says where it's sold
        y += DescBlock(x, y + 2, Item_Desc(s->item), TC_MUTED) + 2;
        act = Life_ToolEquipped(s->item) ? "Unequip" : "Equip";
    } else if (it->type == ITYPE_EQUIP || it->type == ITYPE_CASH) {
        Text_SetSmall(true);                    // stats + set in the small font, as on Skills
        y = DrawGear(x, y, s->item, enh);
        y = UiCard_SetLines(x, y, DETAIL_W, s->item, !sDry);   // its set: pieces worn + bonus tiers
        Text_SetSmall(false);
        y += 2;
        bool ok = Player_CanEquip(s->item);
        act = it->type == ITYPE_CASH ? "Wear" : "Equip";
        actFill = ok ? TC_CHIP_ON : TC_CHIP_OFF;
        actInk = ok ? TC_GREEN : TC_MUTED;
    } else if (it->type == ITYPE_USE && it->use->scroll) {
        const ScrollDef *sc = it->use->scroll;
        snprintf(b, sizeof b, "x%u  %u%%", s->count, Enh_Chance(s->item));
        DT(x, y, b, TC_WHITE); y += TEXT_LINE_H;
        snprintf(b, sizeof b, "%s", Enh_ScrollFor(s->item));
        DTF(x, y, DETAIL_W, b, TC_MUTED); y += TEXT_LINE_H;
        for (int i = 0; i < sc->modCount && i < 4; i++)
            StatLine(x, &y, sc->mods[i].stat, sc->mods[i].value);
        act = "Scroll";
        actInk = TC_GOLD;
    } else if (it->type == ITYPE_USE && (it->use->useAmmo || Companion_ByEgg(s->item) >= 0)) {
        // ammunition: skills burn it, nothing to press; nor on an egg: it hatches in a nest
        snprintf(b, sizeof b, "x%u", s->count);
        DT(x, y, b, TC_WHITE); y += TEXT_LINE_H;
        Player_UseText(s->item, b, sizeof b);
        Text_SetSmall(true);
        DTW(x, y, DETAIL_W, b, TC_GREEN, 2);
        y += (Text_Width(b) > DETAIL_W ? 2 : 1) * TEXT_SMALL_LINE_H + 2;
        Text_SetSmall(false);
        y += DescBlock(x, y + 2, Item_Desc(s->item), TC_MUTED) + 2;
    } else if (it->type == ITYPE_USE) {
        snprintf(b, sizeof b, "x%u", s->count);
        DT(x, y, b, TC_WHITE); y += TEXT_LINE_H;
        Player_UseText(s->item, b, sizeof b);       // (beta B12: ran past the card) wrapped
        // one fixed-height row for every consumable: a long effect (a ward's "Blocks Sporesick, Poison,
        // 10m", a dish's stats) goes to the small font on up to 2 lines instead of pushing the key chips and Use down
        if (Text_Width(b) <= DETAIL_W) {
            DT(x, y, b, TC_GREEN);
        } else {
            Text_SetSmall(true);
            DTW(x, y, DETAIL_W, b, TC_GREEN, 2);
            Text_SetSmall(false);
        }
        y += 2 * TEXT_SMALL_LINE_H + 2;
        y = DrawBindRow(x, y, s->item, "Bind to key", TC_MUTED);
        act = "Use";
    } else {
        snprintf(b, sizeof b, "x%u", s->count);
        DT(x, y, b, TC_WHITE); y += TEXT_LINE_H;
        y += DescBlock(x, y + 2, Item_Desc(s->item), TC_MUTED) + 2;
        if (Boss_SummonItemHere(s->item) || Quest_UseItemHere(s->item)) {   // a boss / quest wants it used here
            act = "Use";
            actEdge = TC_RED;
            actInk = TC_RED;
        }
    }
    u32 sale = Junk_Price(s->item);             // a leftover nothing needs sells too (junk.h)
    if (act || sale) {
        sBtnY = y + 2;
        if (act) {
            DTP(x, EQUIP_BTN_Y, 50, 14, actFill, actEdge);
            DTC(x + 25, EQUIP_BTN_Y + 1, act, actInk);
        }
        sMarkY = -100;
        if (sale) {
            // the sell
            // price with a $ toggle before it: gold when the item is marked to sell (first on the shop's Sell page)
            bool m = SellMark_Is(s->item);
            snprintf(b, sizeof b, "%lu", (unsigned long)sale);
            bool small = (act ? 52 : 0) + 16 + Text_Width(b) > DETAIL_W;
            Text_SetSmall(small);
            int pw = Text_Width(b);
            DTR(DETAIL_X + DETAIL_W, EQUIP_BTN_Y + (small ? 4 : 1), b, TC_GOLD);
            Text_SetSmall(false);
            sMarkX = DETAIL_X + DETAIL_W - pw - 3 - 13;
            sMarkY = EQUIP_BTN_Y;
            DTP(sMarkX, sMarkY, 13, 14, m ? TC_CHIP_ON : TC_CHIP_OFF, m ? TC_GOLD : TC_CHIP_EDGE);
            DTC(sMarkX + 7, sMarkY + 1, "$", m ? TC_GOLD : TC_MUTED);
        }
        y = EQUIP_BTN_Y + 14;
    } else {
        sBtnY = -100;                               // no button: nothing to tap
        sMarkY = -100;
    }
    return y;
}

static void DrawDetail(void)
{
    if (sCardW)                                 // wipe the old card: it can reach below the grid
    {
        Text_FillRect(sCardX, sCardY, sCardW, sCardH, TC_CLEAR);
        DrawTabs();                             // a tall card can reach the tab row / Back label
        DrawBackPill();
    }
    DrawGrid();                                 // restores whatever a previous card covered
    Text_FillRect(AUTO_X - 4, 156, BACK_X - 36 - (AUTO_X - 4), 34, TC_CLEAR);   // (up to the pocket count)
    if (Life())
        Text_FillRect(LCHIP_X, LCHIP_Y, BACK_X - LCHIP_X, 192 - LCHIP_Y, TC_CLEAR);
    sCardW = 0;
    DrawBadge();                                // the old card may have covered it; a new one lies over it
    if (sSel < 0 || Slot(sSel)->item == ITEM_EMPTY) {
        if (sTab == ITYPE_USE) {                // the Auto potion: which key drinks what's missing
            sDetX = AUTO_X;
            DrawBindRow(AUTO_X, 160, ITEM_AUTO, "Auto potion key", TC_GOLD);
        }
        if (Life())
            DrawLifeChips();
        return;
    }
    // measure (dry run), then place the card beside the slot and draw it
    sDetX = 0;
    sDry = true;
    int h = DetailBody(0, 0) + 8;
    for (int cap = 2; h > 190 - (TAB_Y + 15) && cap >= -2; cap--) {    // (-2: the name in the small font too)
        gUiSetTierCap = cap;                    // too tall: fewer set-bonus lines (kept for the draw)
        h = DetailBody(0, 0) + 8;
    }
    sDry = false;
    int sx, sy;
    CellPos(sSel, &sx, &sy);
    sCardW = DETAIL_W + 12;
    sCardH = h;
    UiCard_Place(sx, sy, CELL, sCardW, sCardH, TAB_Y + 15, &sCardX, &sCardY);   // never over the tabs
    Text_Pill(sCardX, sCardY, sCardW, sCardH, TC_CHIP_OFF, TC_CHIP_EDGE);
    // no hiding needed: bag icons sit under the text layer (prio 2), so the card covers them
    sDetX = sCardX + 6;
    DetailBody(DETAIL_X, sCardY + 4);
    gUiSetTierCap = 99;
}

static bool BulkTakes(u8 tab, int i)
{
    const ItemStack *st = &gInv.slot[tab][i];
    const ItemEnh *e = Inv_Enh(tab, (u8)i);
    return st->item != ITEM_EMPTY && st->count && SellMark_Is(st->item) && !(e && !Enh_Empty(e)) && !Enh_Fav(e) && HeldAt(tab, i) < 0 &&
           Junk_Price(st->item) > 0 && (tab != INV_LIFE || (Life() && !Junk_Needed(st->item)));   // (no favourite)
}

static int BulkCount(u32 *pay)
{
    int n = 0;
    *pay = 0;
    for (int t = 0; t < INV_TABS; t++)
        for (int i = 0; i < gInv.capacity[t]; i++)
            if (BulkTakes((u8)t, i)) {
                n++;
                *pay += Junk_Price(gInv.slot[t][i].item) * gInv.slot[t][i].count;
            }
    return n;
}

// the sack's badge: how many marked stacks it takes (gold), "$?" while armed; nothing out of town or with none
static void DrawBadge(void)
{
    char b[8];
    u32 pay;
    int n = gLevel.info && gLevel.info->town ? BulkCount(&pay) : 0;
    Text_FillRect(BADGE_X - 1, BADGE_Y - 1, BADGE_W + 2, 13, TC_CLEAR);
    if (!n) {
        sBulkArm = 0;
        return;
    }
    if (sBulkArm)
        snprintf(b, sizeof b, "$?");
    else
        snprintf(b, sizeof b, "%d", n > 99 ? 99 : n);
    Text_Pill(BADGE_X, BADGE_Y, BADGE_W, 11, sBulkArm ? TC_RED : TC_CHIP_ON, TC_GOLD);
    Text_SetSmall(true);
    Text_DrawCentered(BADGE_X + BADGE_W / 2, BADGE_Y + 2, b, sBulkArm ? TC_WHITE : TC_GOLD);
    Text_SetSmall(false);
}

static void DrawBottom(void)
{
    bool town = gLevel.info && gLevel.info->town;
    BagProp(UISPR_TRASH, TRASH_X, TRASH_Y, true);
    BagProp(UISPR_TRASH_LID, TRASH_X, TRASH_Y + 1, true);
    MerchProp(MERCH_X, MERCH_Y, town);
    DrawBackPill();
    DrawBadge();
}

static void Redraw(void)
{
    BuildView();
    DrawTabs();
    DrawGrid();
    DrawBottom();                               // before the card: it lies over the buttons
    DrawDetail();
}

// ------------------------------------------------------------------ animations

static void StartAnim(u8 type, int tx, int ty, u8 dur)
{
    sAnim.type = type;
    sAnim.t = 0;
    sAnim.cell = sPress;
    sAnim.idx = (u8)(sDragIdx < 0 ? 0 : sDragIdx);
    sAnim.fx = sDragX; sAnim.fy = sDragY;
    sAnim.tx = tx; sAnim.ty = ty;
    sAnim.bulk = false;
    (void)dur;
}

static int Lerp(int a, int b, int t, int n) { return a + (b - a) * t / n; }
static int EaseOut(int t, int n) { int u = n - t; return n - u * u / n; }   // 0..n

static s16 sRingX, sRingY, sRingR;                    // the equip burst's ring on screen (r 0 = none)
static void Ring(int cx, int cy, int r)
{
    if (sRingR)
        Text_Ring(sRingX, sRingY, sRingR, TC_CLEAR);
    sRingX = (s16)cx; sRingY = (s16)cy; sRingR = (s16)r;
    if (r)
        Text_Ring(cx, cy, r, TC_GOLD);
}

static void FinishAnim(void)
{
    Ring(0, 0, 0);
    sAnim.type = ANIM_NONE;
    sDragging = false;
    sDragIdx = -1;
    sPress = -1;
    SubGfx_Drag(0, 0, 0, 0, false);
    for (int i = 0; i < 8; i++) SubGfx_UiAt(SOAM_COIN_FIRST + i, UISPR_COIN, 0, 0, false);
    for (int i = 0; i < 4; i++) SubGfx_UiAt(SOAM_POOF_FIRST + i, UISPR_POOF, 0, 0, false);
    DrawBottom();
    Redraw();
}

static void UpdateAnim(void)
{
    int t = ++sAnim.t;
    switch (sAnim.type) {
    case ANIM_SNAP: {                                   // back to its cell
        int e = EaseOut(t, 8);
        SubGfx_DragItem(sAnim.item, Lerp(sAnim.fx, sAnim.tx, e, 8) + 12, Lerp(sAnim.fy, sAnim.ty, e, 8) + 12, 256, true);
        if (t >= 8) FinishAnim();
        break;
    }
    case ANIM_TRASH: {
        // 0-12: fly into the can shrinking, lid up. 12-30: lid slams, can wobbles, poof.
        if (t <= 12) {
            int e = EaseOut(t, 12);
            SubGfx_DragItem(sAnim.item, Lerp(sAnim.fx, sAnim.tx, e, 12) + 12, Lerp(sAnim.fy, sAnim.ty, e, 12) + 12,
                            256 - 200 * t / 12, true);
            BagProp(UISPR_TRASH_LID, TRASH_X + (t > 4 ? -2 : 0), TRASH_Y + 1 - (t < 10 ? 7 : 7 - (t - 10) * 3), true);
            if (t == 12 && gInv.slot[sTab][sAnim.idx].item != sAnim.item) {   // the stack changed under the flight
                sAnim.count = 0;                    // nothing went in: no "Discarded"
                SubGfx_Drag(0, 0, 0, 0, false);
                Redraw();
            } else if (t == 12) {
                Inv_RemoveAt(sTab, sAnim.idx, sAnim.count);
                Boss_OnItem(sAnim.item, false);     // trashed here: some bosses answer to that
                SubGfx_Drag(0, 0, 0, 0, false);
                DrawTabs();                   // (the page's order: tabs, then the grid)
                DrawGrid();
                DrawBackPill();               // and the pocket count now, not when the coins land
                if (Life())
                    DrawLifeChips();
            }
        } else {
            int k = t - 12;
            int wob = (k < 10) ? ((k & 2) ? 1 : -1) : 0;
            BagProp(UISPR_TRASH, TRASH_X + wob, TRASH_Y, true);
            BagProp(UISPR_TRASH_LID, TRASH_X + wob, TRASH_Y + 1, true);
            for (int i = 0; i < 3; i++) {
                bool show = k < 14 && !(k > 10 && (k & 1));
                SubGfx_UiAt(SOAM_POOF_FIRST + i, UISPR_POOF, TRASH_X + 2 + i * 9 - 4, TRASH_Y + 4 - k - i * 2, show);
            }
            if (k >= 18) {
                if (sAnim.count) {
                    Ui_Toast("Discarded", TC_MUTED);
                    Save_RequestSoon();
                }
                FinishAnim();
            }
        }
        break;
    }
    case ANIM_SELL: {
        // 0-12: fly into the merchant. 12-42: coins arc up to the meso counter.
        if (t <= 12 && sAnim.bulk) {                  // every marked stack: the sack hops, then pays
            MerchProp(MERCH_X, MERCH_Y - (t > 4 && t < 10 ? 3 : 0), true);
            if (t == 12) {
                u32 paid = 0;
                for (int tb = 0; tb < INV_TABS; tb++)
                    for (int i = gInv.capacity[tb] - 1; i >= 0; i--)
                        if (BulkTakes((u8)tb, i)) {
                            paid += Junk_Price(gInv.slot[tb][i].item) * gInv.slot[tb][i].count;
                            Inv_RemoveAt((u8)tb, (u8)i, gInv.slot[tb][i].count);
                        }
                gPlayer.meso += paid;
                sAnim.value = paid;
                Sfx_Play(SND_MESO);
                Save_RequestSoon();
                sSel = -1;
                BuildView();
                DrawTabs();
                DrawGrid();
                DrawBackPill();
                if (Life())
                    DrawLifeChips();
                DrawBadge();
            }
        } else if (t <= 12) {
            int e = EaseOut(t, 12);
            SubGfx_DragItem(sAnim.item, Lerp(sAnim.fx, sAnim.tx, e, 12) + 12, Lerp(sAnim.fy, sAnim.ty, e, 12) + 12,
                            256 - 210 * t / 12, true);
            MerchProp(MERCH_X, MERCH_Y - (t > 8 ? 2 : 0), true);
            if (t == 12) {
                // settle against the slot as it is now and pay at once (the coins are only for show): the
                // item and its meso change hands in the same frame, whatever closes the page afterwards
                const ItemStack *st = &gInv.slot[sTab][sAnim.idx];
                u32 paid = 0;
                if (st->item == sAnim.item) {
                    u16 n = st->count < sAnim.count ? st->count : sAnim.count;
                    paid = Junk_Price(sAnim.item) * n;
                    Inv_RemoveAt(sTab, sAnim.idx, n);
                    gPlayer.meso += paid;
                    Sfx_Play(SND_MESO);
                    Save_RequestSoon();
                }
                sAnim.value = paid;
                SubGfx_Drag(0, 0, 0, 0, false);
                DrawTabs();                   // (the page's order: tabs, then the grid)
                DrawGrid();
                DrawBackPill();               // and the pocket count now, not when the coins land
                if (Life())
                    DrawLifeChips();
            }
        } else {
            int k = t - 12;
            MerchProp(MERCH_X, MERCH_Y - ((k / 3) & 1), true);   // happy bob
            int mx = Ui_MesoX() - 4;                  // (the coin sprite's left edge: 8 px wide)
            for (int i = 0; i < 6; i++) {
                int ck = k - i * 3;                   // staggered coins
                bool show = ck >= 0 && ck < 18;
                int x = Lerp(MERCH_X + 12, mx, ck, 18), y = Lerp(MERCH_Y + 4, UI_MESO_Y, ck, 18);
                y -= (ck * (18 - ck)) / 3;            // arc
                SubGfx_UiAt(SOAM_COIN_FIRST + i, UISPR_COIN, x + (i - 3) * 2, y, show);
            }
            if (k == 18 && sAnim.value) {             // first coins land (the meso was paid at the hand-over)
                char b[40];
                if (sAnim.bulk) {
                    char m[20];
                    Ui_FormatThousands(m, sizeof m, sAnim.value);
                    snprintf(b, sizeof b, "Sold %u for \x80 %s", sAnim.count, m);
                } else
                    snprintf(b, sizeof b, "Sold for \x80 %lu", (unsigned long)sAnim.value);
                Ui_Toast(b, TC_GOLD);
                Save_RequestSoon();
            }
            if (k >= 34)
                FinishAnim();
        }
        break;
    }
    case ANIM_EQUIP: {                                // lifts, swells, then spins into the hero
        int cx = sAnim.fx + 12, cy = sAnim.fy + 12;
        int small = sAnim.cell >= BIG_CELLS;          // the 16 px fly cell: draw it bag-sized (x1.5)
        int base = small ? 384 : 256;
        if (t <= 6) {                                 // lift + swell
            SubGfx_DragEx(sAnim.cell, cx, cy - t, base + base * t / 24, 0, true);
        } else {                                      // spin down to nothing, a gold ring bursts from the slot
            int k = t - 6;
            SubGfx_DragEx(sAnim.cell, cx, cy - 6, (base + base / 4) * (10 - k) / 10, k * 36, k < 10);
            // inside the slot (6..14, missing the selection ring's 13): out to 19 it was erased again in
            // clear ink, through the card's edge, the tabs and the pocket seam over a top-row slot
            if (k >= 1 && k <= 5)
                Ring(cx, cy, 4 + k * 2);
            else if (k == 6)
                Ring(0, 0, 0);
            if (k == 1) {                             // the top screen: the hero lights up in the new gear
                s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
                Fx_Spawn(FX_AURA_GOLD, px, py - 4, false);
                Fx_Spawn(FX_SPARKLE, px, py - gPlayer.body.h * 2 / 3, false);
            }
        }
        if (t >= 17) FinishAnim();
        break;
    }
    case ANIM_USE: {                                  // a potion: wobbles (uncorked), then drains away
        int cx = sAnim.fx + 12, cy = sAnim.fy + 12;
        static const s8 kWob[] = { 0, 12, 20, 12, 0, -12, -20, -12, 0, 10, 0 };
        if (t < (int)sizeof kWob)
            SubGfx_DragEx(sAnim.cell, cx, cy - 3, 290, kWob[t], true);
        else {
            int k = t - (int)sizeof kWob;
            SubGfx_DragEx(sAnim.cell, cx, cy - 3 + k, 290 * (8 - k) / 8, 0, k < 8);
        }
        if (t >= (int)sizeof kWob + 8) FinishAnim();
        break;
    }
    }
}

// ------------------------------------------------------------------ actions

static void Cancel(void)                               // the drag ends where it began
{
    UiDrag_End(&sDrag);
    sDragging = false;
    sDragIdx = -1;
    sPress = -1;
    sTarget = sTargetT = 0;
    SubGfx_Drag(0, 0, 0, 0, false);
    Redraw();
}

static u8 TargetAt(int px, int py)
{
    return Ui_In(px, py, TRASH_X, TRASH_Y - 4, 34, 38) ? 1 : Ui_In(px, py, MERCH_X, MERCH_Y - 4, 34, 38) ? 2 : 0;
}

// "Discard X?" / "Sell X for n?" over the grid (the dragged stack stays where it is until it's answered)
static void Ask(bool sell, const ItemStack *s)
{
    char b[80], nm[48], t[24];
    sConfirm = true;
    sConfirmSell = sell;
    sAnim.idx = (u8)sDragIdx;
    SubGfx_Drag(0, 0, 0, 0, false);
    for (int c = 0; c < CELLS; c++) {
        SubGfx_HideCell((u8)c);                       // dialog draws on the text layer
        SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
    }
    Text_FillRect(GRID_X, GRID_Y, COLS * CELL, ROWS * CELL, TC_CLEAR);   // (marks and counts are text)
    Text_Pill(16, 66, 224, 66, TC_CHIP_OFF, TC_CHIP_EDGE);
    Enh_Name(nm, sizeof nm, s->item, Inv_Enh(sTab, (u8)sDragIdx));
    if (s->count > 1)
        snprintf(b, sizeof b, "%s x%u", nm, s->count);
    else
        snprintf(b, sizeof b, "%s", nm);
    u8 col = Text_RarityColor(gItems[s->item].rarity);
    if (Text_Width(b) <= 212)
        Text_DrawCentered(128, 72, b, col);
    else
        Text_DrawWrappedN(22, 70, 212, b, col, 2);
    Ui_FormatThousands(t, sizeof t, sAnim.value);
    if (sell)
        snprintf(b, sizeof b, "Sell for \x80%s?", t);
    else
        snprintf(b, sizeof b, "Discard?");
    Text_DrawCentered(128, 92, b, TC_WHITE);
    Text_Pill(48, 110, 70, 16, TC_CELL, TC_RED);
    Text_DrawCentered(83, 112, sell ? "Sell" : "Discard", TC_RED);
    Text_Pill(138, 110, 70, 16, TC_CHIP_ON, TC_CHIP_EDGE);
    Text_DrawCentered(173, 112, "Keep", TC_GREEN);
}

static void Drop(int px, int py)
{
    const ItemStack *s = &gInv.slot[sTab][sDragIdx];
    if (s->item == ITEM_EMPTY || s->item != sDrag.item) {   // the stack was used up mid-drag (a potion key)
        Cancel();
        return;
    }
    UiDrag_End(&sDrag);
    if (py >= GRID_Y && py < GRID_Y + ROWS * CELL)        // let go on the edge itself: the column beside it
        px = px < GRID_X ? GRID_X : px >= GRID_X + COLS * CELL ? GRID_X + COLS * CELL - 1 : px;
    u8 target = TargetAt(px, py);
    if (target != sTarget || sTargetT < TARGET_DWELL)     // only brushed: not thrown away, not sold
        target = 0;
    sTarget = sTargetT = 0;
    sAnim.item = s->item;
    sAnim.count = s->count;
    if (target == 1 && s->item == ITEM_URIS_DAWN_GLASS) {
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Uri's Dawn-Glass can't be discarded", TC_RED);   // (the story needs it)
    } else if (target == 1 && FavAt(sTab, sDragIdx)) {   // a favourite stays: un-star it first
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Favourite: not discarded", TC_RED);
    } else if (target == 1 && HeldAt(sTab, sDragIdx) >= 0) {
        HeldToast(sTab, sDragIdx, "not discarded");
    } else if (target == 1) {
        if (Inv_Precious(s->item, Inv_Enh(sTab, (u8)sDragIdx))) {
            Ask(false, s);                            // ask first: rare or better, or upgraded
            return;
        }
        StartAnim(ANIM_TRASH, TRASH_X + 8, TRASH_Y + 8, 30);
        return;
    }
    if (target == 2) {
        if (!(gLevel.info && gLevel.info->town)) {
            Sfx_Play(SND_MENU_CLOSE);
            Ui_Toast("Merchants are only in towns", TC_RED);
        } else if (!Junk_Price(s->item)) {
            Sfx_Play(SND_MENU_CLOSE);
            Ui_Toast("This can't be sold", TC_RED);
        } else if (FavAt(sTab, sDragIdx)) {
            Sfx_Play(SND_MENU_CLOSE);
            Ui_Toast("Favourite: not sold", TC_RED);
        } else if (HeldAt(sTab, sDragIdx) >= 0) {
            HeldToast(sTab, sDragIdx, "not sold");
        } else {
            sAnim.value = Junk_Price(s->item) * s->count;
            // marked: it goes without being asked about.
            // An upgraded piece still asks: the mark is on the kind of item, not on that one
            const ItemEnh *e = Inv_Enh(sTab, (u8)sDragIdx);
            bool marked = SellMark_Is(s->item) && !(e && !Enh_Empty(e));
            if (!marked && Inv_Precious(s->item, Inv_Enh(sTab, (u8)sDragIdx))) {
                Ask(true, s);
                return;
            }
            StartAnim(ANIM_SELL, MERCH_X + 8, MERCH_Y + 10, 46);
            return;
        }
    } else {
        int c = CellAt(px, py), to = c >= 0 ? Idx(c) : -1;   // (-1: the last page's end, past the bag's slots)
        u16 onto = to >= 0 && to != sDragIdx && !Life() ? gInv.slot[sTab][to].item : ITEM_EMPTY;
        if (Scroll_Is(s->item) && (onto == ITEM_SCROLL_SATCHEL || onto == ITEM_GILDED_SCROLL_SATCHEL ||
                                   onto == ITEM_SCROLLMASTERS_SATCHEL)) {
            // a scroll let go on a scroll
            // satchel goes into it, as much as it has room for
            u16 item = s->item, n = ScrollSack_Store(item, s->count);
            char b[64];
            if (n)
                snprintf(b, sizeof b, n == 1 ? "%s into the satchel" : "%s x%u into the satchel", gItems[item].name, n);
            Sfx_Play(n ? SND_PICKUP : SND_MENU_CLOSE);
            Ui_Toast(n ? b : "The satchel is full", n ? TC_GREEN : TC_RED);
            sSel = -1;
            Cancel();
            if (n)
                Save_RequestSoon();
            return;
        }
        if (to >= 0 && to != sDragIdx && !Life()) {
            Inv_Move(sTab, (u8)sDragIdx, (u8)to);
            sSel = -1;
            Cancel();                                 // (moved: the drag is over)
            Save_RequestSoon();
            return;
        }
    }
    for (int c = 0; c < CELLS; c++)                   // snap back, when its slot is on this page
        if (Idx(c) == sDragIdx) {
            int cx, cy;
            CellPos(c, &cx, &cy);
            StartAnim(ANIM_SNAP, cx + ICON_OFS, cy + ICON_OFS, 8);
            return;
        }
    Cancel();
}

static void EquipSelected(void)
{
    ItemStack *s = &gInv.slot[sTab][Idx(sSel)];
    const ItemData *it = &gItems[s->item];
    u16 prev;
    ItemEnh prevEnh, *cellEnh = Inv_Enh(sTab, (u8)Idx(sSel));
    ItemEnh mine = cellEnh ? *cellEnh : (ItemEnh){0};
    if (!Player_WearEnh(s->item, &mine, &prev, &prevEnh)) {
        char b[40];
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast(UiCard_WhyNot(s->item, b, sizeof b), TC_RED);
        return;
    }
    Sfx_Play(SND_PICKUP);
    int x, y;
    CellPos(sSel, &x, &y);
    sPress = sSel;
    sDragX = x + ICON_OFS; sDragY = y + ICON_OFS;
    // the old item takes the bag cell (swap), so nothing is ever lost
    *s = prev != ITEM_NONE ? (ItemStack){ prev, 1 } : (ItemStack){ ITEM_EMPTY, 0 };
    if (cellEnh)
        *cellEnh = prev != ITEM_NONE ? prevEnh : (ItemEnh){0};
    gInvStamp++;
    char b[88];
    snprintf(b, sizeof b, "%s %s", it->type == ITYPE_CASH ? "Wearing" : "Equipped", it->name);
    Ui_Toast(b, TC_GREEN);
    Save_RequestSoon();
    StartAnim(ANIM_EQUIP, x + ICON_OFS, -20, 14);
    SubGfx_SetCell(FLY_CELL, (u16)(it - gItems), 0, 0, true);    // pixels only (hidden)
    sAnim.cell = FLY_CELL;
    DrawCell(sSel);
    DrawDetail();
}

// ------------------------------------------------------------------ page interface

// Satchel look: the page panel's parchment ramp (gUiPal 3..5) becomes leather, text rows take the light-on-
// wood palette (Text_SetShop), pockets are shallow wells with stitching, and a stitched seam runs round the grid.
static void Leather(bool on)
{
    static const u16 kLeather[3] = { RGB15(19, 12, 7), RGB15(16, 10, 5), RGB15(14, 8, 4) };
    for (int i = 0; i < 3; i++)
        BG_PALETTE_SUB[3 + i] = on ? kLeather[i] : gUiPal[3 + i];
    Text_SetShop(on);
    if (on) {
        Text_SetRowsWood(TAB_Y / 8, 24);
        SubGfx_WellColours(BG_PALETTE_SUB[4]);      // pockets fade into the leather (no rim)
    } else {
        Text_SetRowsDark(TAB_Y / 8, 24, false);
    }
}

static u32 sSeenStamp;                  // the inventory stamp the grid was last drawn for

static void Open(void)
{
    SubGfx_Acquire();
    SubGfx_UseBig();                    // ~1.3x icons in the bag grid
    Leather(true);                      // the bag is a leather satchel
    Ui_PagePanel();
    sSel = sPress = -1;
    BuildView();
    if (sPage >= Pages())
        sPage = 0;
    sDragging = sConfirm = false;
    sDrag.on = false;
    sDragIdx = -1;
    sTarget = sTargetT = 0;
    sAnim.type = ANIM_NONE;
    sRingR = 0;                         // the text layer was cleared: no ring left to erase
    Redraw();
    sSeenStamp = gInvStamp;             // (perf) drawn for this stamp: the first Update needn't redraw it
}

static void Close(void)
{
    Leather(false);
    SubGfx_Release();
}


static void Update(const UiTouch *t)
{
    if (sSeenStamp != gInvStamp && sAnim.type == ANIM_NONE && !t->held && !sConfirm) {   // (not under the discard dialog)   // used from a key, looted, ...
        sSeenStamp = gInvStamp;
        if (sSel >= 0 && Slot(sSel)->item == ITEM_EMPTY)
            sSel = -1;
        Redraw();
    }
    if (sAnim.type != ANIM_NONE) {
        UpdateAnim();
        return;
    }
    if (sBulkArm && --sBulkArm == 0)
        DrawBadge();
    if (sConfirm) {
        if (!t->down)
            return;
        bool yes = Ui_In(t->x, t->y, 48, 108, 70, 20);
        if (yes || Ui_In(t->x, t->y, 138, 108, 70, 20)) {
            sConfirm = false;
            Text_FillRect(16, 66, 224, 66, TC_CLEAR);
            Redraw();
            if (yes && sConfirmSell)
                StartAnim(ANIM_SELL, MERCH_X + 8, MERCH_Y + 10, 46);
            else if (yes)
                StartAnim(ANIM_TRASH, TRASH_X + 8, TRASH_Y + 8, 30);
            else
                Cancel();
        }
        return;
    }

    if (t->down) {
        bool onCard = sSel >= 0 && sCardW && Ui_In(t->x, t->y, sCardX, sCardY, sCardW, sCardH);
        if (!onCard && Ui_In(t->x, t->y, BACK_X, BACK_Y - 2, BACK_W, 20)) {
            Ui_Back();
            return;
        }
        if (!onCard && !Life() && Ui_In(t->x, t->y, SORT_X, FILT_Y - 1, SORT_W, 17)) {
            Inv_Sort(sTab);
            sPage = 0;
            sSel = -1;
            Redraw();
            Save_RequestSoon();
            return;
        }
        if (!onCard && Ui_In(t->x, t->y, FILT_X, FILT_Y - 1, FILT_W, 17)) {
            Ui_PushPage(&gPageLootFilter);            // (Back there returns here)
            return;
        }
        if (onCard && sSel >= 0 && Slot(sSel)->item != ITEM_EMPTY && Inv_Enh(sTab, (u8)Idx(sSel)) &&
            Ui_In(t->x, t->y, sFavX - 2, sFavY - 2, 17, 17)) {   // the star: this piece a favourite or not
            u16 it = Slot(sSel)->item;
            bool on = Fav_Toggle(Inv_Enh(sTab, (u8)Idx(sSel)), it);
            char b[88];
            snprintf(b, sizeof b, on ? "Favourite: %s" : "Unfavourited: %s", gItems[it].name);
            Ui_Toast(b, on ? TC_GOLD : TC_MUTED);
            Sfx_Play(SND_CURSOR);
            Save_RequestSoon();
            Redraw();
            return;
        }
        if (onCard && sSel >= 0 && Slot(sSel)->item != ITEM_EMPTY && Ui_In(t->x, t->y, sMarkX - 3, sMarkY - 2, 19, 18)) {
            u16 it = Slot(sSel)->item;
            SellMark_Toggle(it);
            if (SellMark_Is(it))
                Fav_ClearKey(it);                     // marked to sell: its copies here are no favourites
            char b[88];
            snprintf(b, sizeof b, SellMark_Is(it) ? "Marked to sell: %s" : "Unmarked: %s", gItems[it].name);
            Ui_Toast(b, SellMark_Is(it) ? TC_GOLD : TC_MUTED);
            Save_RequestSoon();
            Redraw();
            return;
        }
        int pg = !onCard && Ui_In(t->x, t->y, PG_PREV_X - 2, TAB_Y - 2, PG_W + 4, 18) ? -1
               : !onCard && Ui_In(t->x, t->y, PG_NEXT_X - 2, TAB_Y - 2, PG_W + 4, 18) ? 1 : 0;
        if (pg && sPage + pg >= 0 && sPage + pg < Pages()) {
            sPage = (u8)(sPage + pg);
            sSel = -1;
            Redraw();
            return;
        }
        for (int i = 0; i < INV_TABS && !onCard; i++)
            if (Ui_In(t->x, t->y, 6 + i * TAB_W, TAB_Y, TAB_W - 4, 14) && Inv_TabAt(i) != sTab) {
                sTab = Inv_TabAt(i);
                sPage = 0;
                sSel = -1;
                Redraw();
                return;
            }
        if (Life() && (sSel < 0 || Slot(sSel)->item == ITEM_EMPTY))
            for (int k = 0; k < LCAT_COUNT; k++) {
                int cx, cy;
                LifeChipXY(k, &cx, &cy);
                if (Ui_In(t->x, t->y, cx, cy, LCHIP_W + 1, LCHIP_H + 1)) {
                    sLifeCat = sLifeCat == k ? 0 : (u8)k;
                    sPage = 0;
                    sSel = -1;
                    Redraw();
                    return;
                }
            }
        bool autoRow = sTab == ITYPE_USE && (sSel < 0 || Slot(sSel)->item == ITEM_EMPTY);
        if (((sSel >= 0 && Slot(sSel)->item != ITEM_EMPTY && gItems[Slot(sSel)->item].type == ITYPE_USE &&
              !gItems[Slot(sSel)->item].use->scroll && !gItems[Slot(sSel)->item].use->useAmmo &&
              Life_ToolSkill(Slot(sSel)->item) < 0) || autoRow) &&
            Ui_In(t->x, t->y, DETAIL_X, BIND_Y - 1, BIND_KEYS * (BIND_W + 2), 16)) {
            int k = (t->x - DETAIL_X) / (BIND_W + 2);
            u16 item = autoRow ? ITEM_AUTO : Slot(sSel)->item;
            bool on = gPlayer.hotItem[kBindKey[k]] == item;
            Player_BindItem(kBindKey[k], on ? ITEM_NONE : item);
            char b[48];
            snprintf(b, sizeof b, on ? "%s unbound" : "%s: %s", gHotkeySlotName[kBindKey[k]],
                     item == ITEM_AUTO ? "Auto potion" : gItems[item].name);
            Ui_Toast(b, on ? TC_MUTED : TC_GREEN);
            Redraw();
            return;
        }
        if (sSel >= 0 && Slot(sSel)->item != ITEM_EMPTY && Ui_In(t->x, t->y, DETAIL_X, EQUIP_BTN_Y, 50, 14)) {
            u8 type = gItems[Slot(sSel)->item].type;    // (read only for a pocket that still holds something)
            if (Slot(sSel)->item != ITEM_EMPTY && gItems[Slot(sSel)->item].use->scroll)
                UiEnhance_Open(Slot(sSel)->item);
            else if (Slot(sSel)->item != ITEM_EMPTY && (type == ITYPE_EQUIP || type == ITYPE_CASH))
                EquipSelected();
            else if (Slot(sSel)->item != ITEM_EMPTY && Quest_UseItemHere(Slot(sSel)->item)) {
                if (Quest_OnUse(Slot(sSel)->item)) {      // a quest's use goal: the item is spent
                    Inv_RemoveAt(sTab, (u8)Idx(sSel), 1);
                    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);   // and seen to work
                    Fx_Spawn(FX_AURA_GOLD, px, py - 4, false);
                    Fx_Spawn(FX_SPARKLE, px, py - gPlayer.body.h * 2 / 3, false);
                }
                if (Slot(sSel)->item == ITEM_EMPTY)
                    sSel = -1;
                Redraw();
            }
            else if (Slot(sSel)->item != ITEM_EMPTY && Boss_SummonItemHere(Slot(sSel)->item)) {
                if (Boss_OnItem(Slot(sSel)->item, true))   // summoned: the item is spent
                    Inv_RemoveAt(sTab, (u8)Idx(sSel), 1);
                if (Slot(sSel)->item == ITEM_EMPTY)
                    sSel = -1;
                Redraw();
            }
            else if (Slot(sSel)->item != ITEM_EMPTY && type == ITYPE_USE && Player_UseItem(Slot(sSel)->item)) {
                int cx, cy;                             // the bottle wobbles and drains in its slot
                CellPos(sSel, &cx, &cy);
                sDragX = cx + ICON_OFS; sDragY = cy + ICON_OFS;
                sPress = sSel;
                int cell = sSel;
                if (Slot(sSel)->item == ITEM_EMPTY)
                    sSel = -1;
                Redraw();
                StartAnim(ANIM_USE, sDragX, sDragY, 19);
                sAnim.cell = (u8)cell;
            }
            return;
        }
        u32 bpay;
        int bn;
        if (!onCard && Ui_In(t->x, t->y, BADGE_X - 3, BADGE_Y - 3, BADGE_W + 6, 16) && gLevel.info && gLevel.info->town &&
            (bn = BulkCount(&bpay)) > 0) {          // the badge: the first tap names the total, the second sells
            if (!sBulkArm) {
                char b[48], m[20];
                Ui_FormatThousands(m, sizeof m, bpay);
                snprintf(b, sizeof b, "Sell %d marked: \x80 %s", bn, m);
                Ui_Toast(b, TC_GOLD);
                Sfx_Play(SND_CURSOR);
                sBulkArm = 120;
                DrawBadge();
                return;
            }
            sBulkArm = 0;
            sSel = sPress = -1;
            sDragIdx = -1;
            StartAnim(ANIM_SELL, MERCH_X + 8, MERCH_Y + 10, 46);
            sAnim.bulk = true;
            sAnim.count = (u16)bn;
            sAnim.item = ITEM_EMPTY;
            return;
        }
        if (!onCard && Ui_In(t->x, t->y, MERCH_X, MERCH_Y - 4, 34, 38) && gLevel.info && gLevel.info->town) {
            if (Shop_ForLevel(gLevel.info - gLevels) >= 0)
                Ui_PushPage(&gPageShop);             // the town shop (Back returns here)
            else
                Ui_Toast("No shop in this town", TC_MUTED);
            return;
        }
        if (sCardW && Ui_In(t->x, t->y, sCardX, sCardY, sCardW, sCardH))
            return;                                   // on the card, not a button
        int c = CellAt(t->x, t->y);
        if (c < 0 && sSel >= 0) {                     // open space: the card closes
            sSel = sPress = -1;
            DrawDetail();
        } else if (c >= 0) {
            int old = sSel;
            sPress = Slot(c)->item != ITEM_EMPTY ? c : -1;
            sSel = c != old ? sPress : -1;            // the open card's own pocket again: closes (a drag still lifts it)
            sStartX = t->x; sStartY = t->y;
            if (old >= 0) DrawCell(old);
            if (sSel >= 0) DrawCell(sSel);
            DrawDetail();
        }
        return;
    }

    if (t->held && sPress >= 0) {
        if (!sDragging && (abs(t->x - sStartX) > DRAG_SLOP || abs(t->y - sStartY) > DRAG_SLOP)) {
            sDragging = true;
            sDragIdx = (s16)Idx(sPress);
            UiDrag_Begin(&sDrag, Slot(sPress)->item, GRID_Y - 2, GRID_Y + ROWS * CELL + 2);
            sTarget = sTargetT = 0;
            int lift = sPress;
            sSel = -1;                                 // close the card while dragging
            DrawDetail();
            DrawCell(lift);                            // lift: hide the cell icon + count
        }
        if (sDragging) {
            if (sDragIdx < 0 || gInv.slot[sTab][sDragIdx].item != sDrag.item) {   // used up meanwhile (a potion key)
                Cancel();
                return;
            }
            sDragX = t->x - 12;
            sDragY = t->y - 12;
            int turn = UiDrag_Step(&sDrag, t, sPage, Life() ? 1 : Pages());   // held at a side: the page turns
            if (turn) {
                sPage = (u8)(sPage + turn);
                DrawTabs();
                DrawGrid();
            }
            // hover feedback: lid peeks open / merchant leans in (once it would take the item)
            u8 over = TargetAt(t->x, t->y);
            if (over != sTarget)
                sTarget = over, sTargetT = 0;
            else if (over && sTargetT < TARGET_DWELL)
                sTargetT++;
            bool ready = sTargetT >= TARGET_DWELL;
            BagProp(UISPR_TRASH_LID, TRASH_X, TRASH_Y + 1 - (over == 1 ? ready ? 5 : 2 : 0), true);
            MerchProp(MERCH_X, MERCH_Y - (over == 2 && ready ? 3 : 0), gLevel.info && gLevel.info->town);
        }
        return;
    }

    if (t->up && sPress >= 0) {
        if (sDragging)
            Drop(t->x, t->y);
        else
            sPress = -1;
    }
}

static bool Back(void)                      // B: close the card first
{
    if (sDragging || sAnim.type != ANIM_NONE)
        return true;
    if (sSel < 0)
        return false;
    sSel = -1;
    DrawDetail();
    DrawGrid();
    return true;
}

const UiPageDef gPageBag = { Open, Update, Close, Back, false };
