// The storage pages (storage.h). Three of them:
//
// an iron cabinet, your side of it stitched leather (tools/vault_art.py), behind a round door that
// opens in full the first time after the game starts and in short after that.
// The vault (a storage keeper): the Bag's 8 x 3 grid of full-size icons, one side at a time (Vault / Bag). Kind tabs
// (All, Equip, Use, Life, Etc, Cash) and a < 1/N > pager on both sides; the Vault side shows its free slots. Tap a slot:
// picked (its name on top, an amount bar at the bottom: - / +, 1, Half, All, then Take / Store). Tap the picked slot
// again: the same Take / Store. Hold: the tooltip. Nothing picked: Sort and the next slots for meso (Vault), Add to
// stacks and Store all (Bag, the tab shown; things marked to sell stay). What was wrong before: 16 px icons in 22 px
// drawers with the count over them, "E U Et C" tabs on the bag only, no way to see one kind of thing in the vault, whole
// stacks only, nothing for a lot at once, no order, one-way page chips, no rarity or can-wear marks, and the first tap
// moved the thing.
//
// Dragging (ui_drag.c): under All, the vault's slots rearrange like the Bag's, the page turning at the sides;
// in the chest too (and its satchel: across to the chest and back). In the vault an item dropped on the other side's tab
// is stored / taken whole.
//
// The Croft chest: the same account storage, opened at home as a wooden chest: the chest's slots in an iron-bound
// frame over a strip of your satchel, both in view; a tap moves the whole stack across, hold shows its tooltip.
//
// The scroll case (the Scrollkeeper): a list of every scroll you have, in the bag, the vault or the case.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "gearlevel.h"
#include "inventory.h"
#include "lootfilter.h"
#include "npc.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "storage.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_drag.h"
#include "ui_parts.h"
#include "ui_scroll.h"
#include "ui_upgrade.h"
#include "ui_slots.h"
#include "gen/assets.h"

#define CELL     30
#define COLS     8
#define GRID_X   8
#define ICON_OFS 3
#define PG_PREV_X 194
#define PG_NEXT_X 238
#define PG_W      12

static u32 sStamp, sInvSeen;
static UiHold sHold;
static UiDrag sDrag;                                // an item lifted off its slot (a press that slid)
#define REF_NONE 0xFFFF
static u16 sDragRef = REF_NONE;

// ------------------------------------------------------------------ shared: what a grid shows

#define REF_VAULT 0x8000                            // | vault slot; else bag tab << 8 | slot
#define VIEW_MAX INV_SLOTS_ALL

static u16 sView[VIEW_MAX];                         // the stacks shown, in order (the vault's free slots too under All)
static u16 sViewN;

static const ItemStack *RefStack(u16 r)
{
    static const ItemStack kNone = { ITEM_EMPTY, 0 };
    if (r == REF_NONE)
        return &kNone;
    return r & REF_VAULT ? &gStorage.slot[r & 0xFF] : &gInv.slot[r >> 8][r & 0xFF];
}

static const ItemEnh *RefEnh(u16 r)
{
    if (r & REF_VAULT)
        return &gStorage.enh[r & 0xFF];
    return Inv_Enh((u8)(r >> 8), (u8)(r & 0xFF));
}

// kind: a bag tab, or INV_TABS = all
static void ViewVault(u8 kind)
{
    sViewN = 0;
    for (int i = 0; i < Storage_Cap(); i++) {
        u16 it = gStorage.slot[i].item;
        if (kind == INV_TABS || (it != ITEM_EMPTY && Inv_TabOf(it) == kind))
            sView[sViewN++] = (u16)(REF_VAULT | i);
    }
}

static void ViewBag(u8 kind)
{
    sViewN = 0;
    for (int p = 0; p < INV_TABS; p++) {
        u8 t = Inv_TabAt(p);
        if (kind != INV_TABS && kind != t)
            continue;
        for (int i = 0; i < gInv.capacity[t]; i++)
            if (gInv.slot[t][i].item != ITEM_EMPTY)
                sView[sViewN++] = (u16)(t << 8 | i);
    }
}

static void Frame(int x, int y, int w, int h, u8 c)
{
    Text_FillRect(x, y, w, 1, c);
    Text_FillRect(x, y + h - 1, w, 1, c);
    Text_FillRect(x, y, 1, h, c);
    Text_FillRect(x + w - 1, y, 1, h, c);
}

// what sits on an icon: can-wear mark, the $ mark, the count
static void DrawMarks(const ItemStack *s, const ItemEnh *e, int x, int y)
{
    if (s->item == ITEM_EMPTY)
        return;
    if (gItems[s->item].type == ITYPE_EQUIP)
        UiUpgrade_Badge(x + CELL - 8, y + 2, s->item, e);
    if (SellMark_Is(s->item))
        Text_DrawOutlinedRight(x + 9, y + 1, "$", TC_SHADOW, TC_GOLD);
    if (Enh_Fav(e))                                 // a favourite: the Bag's gold star, bottom left
        UiSlot_FavMark(x + 4, y + CELL - 9);
    if (s->count > 1) {
        char n[8];
        snprintf(n, sizeof n, "%u", s->count);
        Text_DrawOutlinedRight(x + CELL - 3, y + CELL - 11, n, TC_SHADOW, TC_WHITE);
    }
}

static void DrawPager(int y, int page, int pages)
{
    char b[16];
    bool prev = page > 0, next = page + 1 < pages;
    Text_FillRect(PG_PREV_X, y, 256 - PG_PREV_X - 4, 14, TC_CLEAR);
    if (pages <= 1)
        return;
    Text_Pill(PG_PREV_X, y, PG_W, 14, TC_CHIP_OFF, prev ? TC_CHIP_EDGE : TC_CLEAR);
    Text_DrawCentered(PG_PREV_X + PG_W / 2, y + 1, "<", prev ? TC_GOLD : TC_MUTED);
    snprintf(b, sizeof b, "%d/%d", page + 1, pages);
    Text_DrawCentered((PG_PREV_X + PG_W + PG_NEXT_X) / 2, y + 1, b, TC_MUTED);
    Text_Pill(PG_NEXT_X, y, PG_W, 14, TC_CHIP_OFF, next ? TC_CHIP_EDGE : TC_CLEAR);
    Text_DrawCentered(PG_NEXT_X + PG_W / 2, y + 1, ">", next ? TC_GOLD : TC_MUTED);
}

static int PagerTap(const UiTouch *t, int y)
{
    return Ui_In(t->x, t->y, PG_PREV_X - 4, y - 2, PG_W + 10, 18) ? -1
         : Ui_In(t->x, t->y, PG_NEXT_X - 6, y - 2, PG_W + 10, 18) ? 1 : 0;
}

static void Btn(int x, int y, int w, const char *s, u8 edge, u8 ink)
{
    Text_Pill(x, y, w, 16, TC_CHIP_OFF, edge);
    Text_DrawCentered(x + w / 2, y + 2, s, ink);
}

static bool In(const UiTouch *t, int x, int y, int w) { return Ui_In(t->x, t->y, x, y - 2, w, 20); }

static void Refuse(const char *why)
{
    Sfx_Play(SND_MENU_CLOSE);
    Ui_ToastNow(why, TC_RED);
}

static void Stacks(int n)                           // what a bulk store took
{
    char b[40];
    if (Storage_Used() >= Storage_Cap())            // why the rest, or all of it, is still in the bag
        snprintf(b, sizeof b, n ? "Stored %d, the vault is full" : "The vault is full", n);
    else
        snprintf(b, sizeof b, !n ? "Nothing stored" : n == 1 ? "Stored 1 stack" : "Stored %d stacks", n);
    Sfx_Play(n ? SND_PICKUP : SND_MENU_CLOSE);
    Ui_ToastNow(b, n ? TC_GREEN : TC_RED);
}

static void Say(const char *verb, u16 item, u32 n, u8 ink)
{
    char b[88];
    Sfx_Play(SND_PICKUP);
    if (n > 1)
        snprintf(b, sizeof b, "%s %s x%lu", verb, gItems[item].name, (unsigned long)n);
    else
        snprintf(b, sizeof b, "%s %s", verb, gItems[item].name);
    Ui_ToastNow(b, ink);
}

// UiHold_Step, and whether the press slid off into a drag (*slid)
static int Press(const UiTouch *t, bool *slid)
{
    bool was = sHold.on;
    int r = UiHold_Step(&sHold, t);
    *slid = was && r == UIHOLD_NONE && !sHold.on && t->held;
    return r;
}

// -1 / +1: turn the page now; 0: go on; 2: let go here; 3: what was lifted is gone
static int DragStep(const UiTouch *t, int page, int pages)
{
    if (RefStack(sDragRef)->item != sDrag.item)
        return 3;
    if (t->held && !t->up)
        return UiDrag_Step(&sDrag, t, page, pages);
    return 2;
}

static void DragEnd(void)
{
    UiDrag_End(&sDrag);
    sDragRef = REF_NONE;
}

static int ClampX(int x) { return x < GRID_X ? GRID_X : x >= GRID_X + COLS * CELL ? GRID_X + COLS * CELL - 1 : x; }

static bool Stale(void) { return sStamp != gStorageStamp || sInvSeen != gInvStamp; }
static void Fresh(void)
{
    sStamp = gStorageStamp;
    sInvSeen = gInvStamp;
}

// ------------------------------------------------------------------ the vault

#define V_ROWS   3
#define V_PER    (COLS * V_ROWS)
#define SIDE_Y   42
#define SIDE_VX  4
#define SIDE_VW  84
#define SIDE_BX  90
#define SIDE_BW  40
#define KIND_Y   61
#define V_GRID_Y 78
#define V_PG_X0  196                                // the pager, on the beam
#define V_PG_X1  238
#define BAR_Y    173
#define BACK_X   197
#define BACK_W   56
#define SORT_X   4                                  // nothing picked: Sort, the next slots | Add to stacks, Store all, Sort
#define SORT_W2  40
#define MORE_X   48
#define MORE_W   126
#define ADD_X    4
#define ADD_W2   88
#define ALL_X    96
#define ALL_W    58
#define BSORT_X  158
#define BSORT_W  36
#define QM_X     4                                  // picked: - n + | 1 Half All | Take
#define QN_X     21
#define QN_W     33
#define QP_X     56
#define QB_W     15
#define Q1_X     75
#define Q1_W     16
#define QH_X     94
#define QH_W     30
#define QA_X     127
#define QA_W     26
#define ACT_X    156
#define ACT_W    38

static const s16 kKindX[INV_TABS + 1] = { 6, 30, 62, 94, 126, 158 };   // (room for the tab glyphs)
static const u8 kKindW[INV_TABS + 1] = { 22, 30, 30, 30, 30, 30 };
static bool sBagSide;
static u8 sKindPos;                                 // 0 All, 1.. the Bag's tab order
static u8 sVPage;
static u16 sPick = REF_NONE, sPickItem, sQty;
enum { SURE_SLOTS = 1, SURE_ALL };                  // UiSure: more slots (the price), Store all
static s8 sQtyHold;
static u16 sQtyT;

static u8 Kind(void) { return sKindPos ? Inv_TabAt(sKindPos - 1) : INV_TABS; }
static int Locked(void) { return !sBagSide && Kind() == INV_TABS && Storage_ExpandCost() ? STORAGE_STEP : 0; }   // boxes shown shut
static int VPages(void) { int n = (sViewN + Locked() + V_PER - 1) / V_PER; return n < 1 ? 1 : n; }

static void BuildVault(void)
{
    if (sBagSide)
        ViewBag(Kind());
    else
        ViewVault(Kind());
    if (sVPage >= VPages())
        sVPage = (u8)(VPages() - 1);
    const ItemStack *s = RefStack(sPick);           // the picked stack moved or went
    if (sPick != REF_NONE && (s->item != sPickItem || !s->count))
        sPick = REF_NONE;
    if (sPick != REF_NONE && sQty > s->count)
        sQty = s->count;
}

static u16 VRef(int c)
{
    int i = sVPage * V_PER + c;
    return i < sViewN ? sView[i] : REF_NONE;
}

static void VCellXY(int c, int *x, int *y)
{
    *x = GRID_X + c % COLS * CELL;
    *y = V_GRID_Y + c / COLS * CELL;
}

#define LOCK_ART 544                                // 16 colours + 32 x 32 at 4 bits
static u8 *sLockArt;                                // a shut box: its shutter and padlock; the bare wall

static bool VLocked(int c) { int i = sVPage * V_PER + c; return i >= sViewN && i < sViewN + Locked(); }

// ... and past those the plain wall (not yours and not for sale yet): the second picture of the same file
static bool VWall(int c) { return !sBagSide && Kind() == INV_TABS && sVPage * V_PER + c >= sViewN + Locked(); }

static void DrawVCell(int c)
{
    int x, y;
    VCellXY(c, &x, &y);
    u16 r = VRef(c);
    const ItemStack *s = RefStack(r);
    bool lifted = r != REF_NONE && r == sDragRef, have = s->item != ITEM_EMPTY && !lifted;
    Text_FillRect(x, y, CELL, CELL, TC_CLEAR);
    if (VLocked(c)) {
        SubGfx_SetCellArt((u8)c, sLockArt, x - 1, y - 1);
        Focus_Add(x, y, CELL, CELL);
        return;
    }
    if (VWall(c)) {
        SubGfx_SetCellArt((u8)c, sLockArt ? sLockArt + LOCK_ART : NULL, x - 1, y - 1);
        return;
    }
    SubGfx_SetCellBig((u8)c, have ? s->item : ITEM_NONE, x + ICON_OFS, y + ICON_OFS, false);
    if (!have)
        return;
    Focus_Add(x, y, CELL, CELL);
    u8 rar = gItems[s->item].rarity;
    if (r == sPick) {                               // gold, white, gold: no rarity has it, and it is three px deep
        Frame(x, y, CELL, CELL, TC_GOLD);
        Frame(x + 1, y + 1, CELL - 2, CELL - 2, TC_WHITE);
        Frame(x + 2, y + 2, CELL - 4, CELL - 4, TC_GOLD);
    } else
        Frame(x + 1, y + 1, CELL - 2, CELL - 2, rar ? Part_Rarity(rar, false) : PC_FOLD);
    DrawMarks(s, RefEnh(r), x, y);
}

static void Tab(int x, int y, int w, const char *label, int cat, bool on)      // paper = the one on; cat: an item kind's label
{
    Part_Plate(x, y, w, 14, on ? PC_PAPER : y == SIDE_Y ? PC_WOOD : PC_DARK, on ? TC_GOLD : PC_BRASS);
    Text_SetFlat(on);
    if (cat >= 0)
        Ui_DrawCatLabel(x + w / 2, y + 1, w - 2, cat, on ? PC_INK : PC_FOLD);
    else
        Text_DrawCentered(x + w / 2, y + 1, label, on ? PC_INK : PC_FOLD);
    Text_SetFlat(false);
    Focus_Add(x, y, w, 14);
}

static u32 VaultCount(u16 item)
{
    u32 n = 0;
    for (int i = 0; i < Storage_Cap(); i++)
        if (gStorage.slot[i].item == item)
            n += gStorage.slot[i].count;
    return n;
}

// the picked thing's slip, over the kinds: its name, and what it is or how much of it there is
static void DrawSlip(void)
{
    char b[64], n[16], m[16];
    const ItemData *it = &gItems[sPickItem];
    const ItemEnh *e = RefEnh(sPick);
    Part_Paper(4, KIND_Y - 1, 247, 15);
    int right = 246;
    Text_SetFlat(true);
    if (it->type == ITYPE_EQUIP) {
        if (it->reqLevel) {
            snprintf(b, sizeof b, "Lv %u", it->reqLevel);
            Part_SmallR(right, KIND_Y + 4, b, gPlayer.level >= it->reqLevel ? TC_MUTED : TC_RED);
            Text_SetSmall(true);
            right -= Text_Width(b) + 8;
            Text_SetSmall(false);
        }
        if (it->ilvl) {
            snprintf(b, sizeof b, "Item level %d", Gear_Level(sPickItem, e));
            Part_SmallR(right, KIND_Y + 4, b, TC_MUTED);
        } else
            b[0] = 0;
    } else {
        u32 bag = Inv_Count(sPickItem), vault = VaultCount(sPickItem);
        Ui_FormatThousands(n, sizeof n, sBagSide ? bag : vault);
        Ui_FormatThousands(m, sizeof m, sBagSide ? vault : bag);
        snprintf(b, sizeof b, "%s here   %s in the %s", n, m, sBagSide ? "vault" : "bag");
        Part_SmallR(right, KIND_Y + 4, b, TC_MUTED);
    }
    Text_SetSmall(true);
    right -= Text_Width(b) + 6;
    Text_SetSmall(false);
    Enh_Name(b, sizeof b, sPickItem, e);
    Text_DrawFit(9, KIND_Y + 1, right - 9, b, Part_Rarity(it->rarity, true));
    Text_SetFlat(false);
}

static void DrawVPager(void)
{
    char b[16];
    int n = VPages();
    Text_FillRect(V_PG_X0, SIDE_Y, V_PG_X1 + 14 - V_PG_X0, 14, TC_CLEAR);
    if (n <= 1)
        return;
    for (int k = 0; k < 2; k++) {
        int x = k ? V_PG_X1 : V_PG_X0;
        bool on = k ? sVPage + 1 < n : sVPage > 0;
        Part_Plate(x, SIDE_Y, 14, 14, PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_DrawCentered(x + 7, SIDE_Y + 1, k ? ">" : "<", on ? TC_WHITE : PC_BRASS);
        if (on)
            Focus_Add(x, SIDE_Y, 14, 14);
    }
    snprintf(b, sizeof b, "%d/%d", sVPage + 1, n);
    Text_DrawCentered((V_PG_X0 + V_PG_X1 + 14) / 2, SIDE_Y + 1, b, PC_FOLD);
}

static int VPagerTap(const UiTouch *t)
{
    return Ui_In(t->x, t->y, V_PG_X0 - 6, SIDE_Y - 2, 26, 18) ? -1 : Ui_In(t->x, t->y, V_PG_X1 - 6, SIDE_Y - 2, 24, 18) ? 1 : 0;
}

static void DrawVTop(void)
{
    char b[24];
    Text_FillRect(0, 40, 256, V_GRID_Y - 40, TC_CLEAR);
    snprintf(b, sizeof b, "Vault %d/%d", Storage_Used(), Storage_Cap());
    Tab(SIDE_VX, SIDE_Y, SIDE_VW, b, -1, !sBagSide);
    if (Storage_Used() >= Storage_Cap()) {          // full: in red
        Text_SetFlat(!sBagSide);
        Text_DrawCentered(SIDE_VX + SIDE_VW / 2, SIDE_Y + 1, b, TC_RED);
        Text_SetFlat(false);
    }
    Tab(SIDE_BX, SIDE_Y, SIDE_BW, "Bag", -1, sBagSide);
    DrawVPager();
    if (sPick != REF_NONE) {
        DrawSlip();
        return;
    }
    for (int k = 0; k <= INV_TABS; k++)
        Tab(kKindX[k], KIND_Y, kKindW[k], "All", k ? Inv_TabAt(k - 1) : -1, k == sKindPos);
}

static void Key(int x, int w, const char *s, bool on, u8 edge)
{
    Part_Button(x, BAR_Y, w, s, on, edge);
    if (on)
        Focus_Add(x, BAR_Y, w, 15);
}

static void DrawVBar(void)
{
    char b[40];
    Text_FillRect(0, BAR_Y - 2, 256, 192 - BAR_Y + 2, TC_CLEAR);
    if (sPick == REF_NONE) {
        if (!sBagSide) {
            Key(SORT_X, SORT_W2, "Sort", true, 0);
            u32 cost = Storage_ExpandCost();
            if (cost) {
                char m[16];
                bool sure = UiSure_On(SURE_SLOTS);
                Ui_FormatThousands(m, sizeof m, cost);
                if (sure)
                    snprintf(b, sizeof b, "Sure?   \x80%s", m);
                else
                    snprintf(b, sizeof b, "+%d slots   \x80%s", STORAGE_STEP, m);
                Key(MORE_X, MORE_W, b, true, gPlayer.meso < cost ? TC_RED : sure ? TC_GREEN : 0);
            }
        } else {
            if (Kind() != ITYPE_EQUIP)
                Key(ADD_X, ADD_W2, "Add to stacks", true, 0);
            if (sKindPos)
                Key(ALL_X, ALL_W, UiSure_On(SURE_ALL) ? "Sure?" : "Store all", true, UiSure_On(SURE_ALL) ? TC_GREEN : 0);
            if (Kind() != INV_LIFE)                 // (the reagent bag is always in order)
                Key(BSORT_X, BSORT_W, "Sort", true, 0);
        }
    } else {
        u16 have = RefStack(sPick)->count;
        if (have > 1) {
            Key(QM_X, QB_W, "-", sQty > 1, 0);
            Part_Plate(QN_X, BAR_Y, QN_W, 15, PC_DARK, PC_BRASS);
            snprintf(b, sizeof b, "%u", sQty);
            Text_DrawCentered(QN_X + QN_W / 2, BAR_Y + 1, b, TC_WHITE);
            Key(QP_X, QB_W, "+", sQty < have, 0);
            Key(Q1_X, Q1_W, "1", true, sQty == 1 ? TC_WHITE : 0);
            Key(QH_X, QH_W, "Half", true, 0);
            Key(QA_X, QA_W, "All", true, sQty == have ? TC_WHITE : 0);
        }
        Key(ACT_X, ACT_W, sBagSide ? "Store" : "Take", true, TC_GREEN);
    }
    Key(BACK_X, BACK_W, "Back", true, TC_RED);
}

static const char *sVBd;                            // the wall on show

static void DrawVault(void)
{
    const char *bd = sBagSide ? "vault_bag" : "vault_iron";
    BuildVault();
    if (sVBd != bd) {                               // the other side: nothing of the old one stays over the new wall
        Text_FillRect(0, 40, 256, 152, TC_CLEAR);
        for (int c = 0; c < V_PER; c++)
            SubGfx_HideCell((u8)c);
        Part_Swap();
        if (Ui_Backdrop(bd))
            sVBd = bd;
        Text_SetPostLook();
    }
    Focus_Begin();
    DrawVTop();
    for (int c = 0; c < V_PER; c++)
        DrawVCell(c);
    if (!sViewN && !Locked())
        Text_DrawCentered(128, V_GRID_Y + 36, "Empty", PC_FOLD);
    DrawVBar();
    Focus_Draw();
    Fresh();
}

static void VMove(void)                             // the picked amount across
{
    u16 item = sPickItem, n;
    if (sBagSide)
        n = Storage_Deposit((u8)(sPick >> 8), (u8)(sPick & 0xFF), sQty);
    else
        n = Storage_Withdraw((u8)(sPick & 0xFF), sQty);
    if (n)
        Say(sBagSide ? "Stored" : "Took", item, n, TC_GREEN);
    else
        Refuse(Save_MoveFailed() ? sBagSide ? "Not stored" : "Not taken out" : sBagSide ? "The vault is full" : "Your bag has no room for it");
    sPick = REF_NONE;
    Save_RequestSoon();
    DrawVault();
}

static void VStoreAll(bool same)
{
    int n = Storage_DepositAll((u8)Kind(), same);   // (INV_TABS: every tab, one move, one write)
    if (!n && Save_MoveFailed())
        Refuse("Not stored");
    else
        Stacks(n);
    Save_RequestSoon();
}

// ---- the round door: the wheel, the bolts, the swing (0.7 s) the first time since the game was started, after that the end of
// the swing alone. A tap or a key goes straight to the page, and does there what it would have done.
#define DOOR_FULL  42
#define DOOR_SHORT 12
#define DOOR_R0    7                                // the text rows in the door's own colours
#define DOOR_R1    24
typedef struct { u8 pal[32]; ShowFrame f[6]; } DoorHead;    // the file from byte 8 on (tools/post_show.py pack_show)
static DoorHead *sLeaf;                                   // "PSH1" (tools/post_show.py pack_show), its frames placed from y 40
static u8 sDoorT;                                   // frames left, 0 = open
static bool sDoorSeen;

static void DoorEnd(void)
{
    if (sLeaf) {
        Text_FillRect(0, DOOR_R0 * 8, 256, (DOOR_R1 - DOOR_R0) * 8, TC_CLEAR);
        Text_Flush();                               // the door goes before its colours do
        Text_SetRowsDark(DOOR_R0, DOOR_R1, false);
    }
    free(sLeaf);
    sLeaf = NULL;
    sDoorT = 0;
}

#define DOOR_PATH "ui/bd_vault_leaf.bin"
typedef struct { ShowFrame a; u32 have; u8 row[128]; } DoorRow;

static void DoorHeadPiece(void *ctx, const u8 *p, u32 n, u32 at)
{
    if (!at && n >= 8 + sizeof(DoorHead) && !memcmp(p, "PSH1", 4))
        memcpy(ctx, p + 8, sizeof(DoorHead));
}

static void DoorPiece(void *ctx, const u8 *p, u32 n, u32 at)    // the picture's rows as they come
{
    DoorRow *b = ctx;
    u32 w = b->a.w >> 1, end = b->a.off + w * b->a.h;
    for (u32 i = at < b->a.off ? b->a.off - at : 0; i < n && at + i < end;) {
        u32 k = (at + i - b->a.off) % w, m = w - k < n - i ? w - k : n - i;
        memcpy(b->row + k, p + i, m);
        i += m;
        if (k + m == w)
            Text_Blit(b->a.x, 40 + b->a.y + (int)((at + i - b->a.off) / w) - 1, b->a.w, 1, b->row);
    }
}

static void DoorDraw(void)
{
    static const u8 kAt[5] = { 34, 27, 20, 12, 6 };         // frames left when the next picture comes
    int f = 0;
    while (f < 5 && sDoorT <= kAt[f])
        f++;
    static int shown;
    if (sDoorT != DOOR_FULL && sDoorT != DOOR_SHORT && f == shown)
        return;
    shown = f;
    Text_FillRect(0, DOOR_R0 * 8, 256, (DOOR_R1 - DOOR_R0) * 8, TC_CLEAR);
    DoorRow b = { sLeaf->f[f], 0, {0} };
    Asset_LzStream(DOOR_PATH, DoorPiece, &b);
    if (f == 3 || (f == 4 && sDoorT == DOOR_SHORT))
        Sfx_Play(SND_CHEST);
}

static void OpenVault(void)
{
    Ui_PagePanel();
    SubGfx_Acquire();
    SubGfx_UseBig();
    sVBd = NULL;
    sBagSide = false;
    sPick = REF_NONE;
    UiSure_Clear();
    Focus_Reset();
    sQtyHold = 0;
    sDrag.on = false;
    sDragRef = REF_NONE;
    sHold.on = false;
    Part_Swap();                                    // the last page's pictures go before their colours do
    sLockArt = Asset_Load("ui/bd_vault_lock.bin", NULL);
    sLeaf = calloc(1, sizeof *sLeaf);
    if (sLeaf)
        Asset_LzStream(DOOR_PATH, DoorHeadPiece, sLeaf);
    if (sLeaf && sLeaf->f[0].w && Ui_Backdrop("vault_hole")) {
        Text_SetPostLook();
        Text_SetWoodPal((const u16 *)sLeaf->pal);
        Text_SetRowsWood(DOOR_R0, DOOR_R1);
        sDoorT = sDoorSeen ? DOOR_SHORT : DOOR_FULL;
        sDoorSeen = true;
        DoorDraw();
        return;
    }
    DoorEnd();                                      // no memory for it: open already
    DrawVault();
}

static void CloseVault(void)                        // however the page ends: Back, a film, a map change, the door still opening
{
    DoorEnd();
    free(sLockArt);
    sLockArt = NULL;
    Text_SetShop(false);
    SubGfx_Release();
    Save_VaultClose();
    Npc_EndTalk();                                  // the talk that opened this page is over
}

static int VCellAt(int px, int py)
{
    if (!Ui_In(px, py, GRID_X, V_GRID_Y, COLS * CELL, V_ROWS * CELL))
        return -1;
    return (py - V_GRID_Y) / CELL * COLS + (px - GRID_X) / CELL;
}

// An item dropped: on the other side's tab it crosses whole; under All, on a vault slot it takes that place
static void VDrop(int px, int py)
{
    u16 r = sDragRef;
    DragEnd();
    sPick = REF_NONE;
    bool bagTab = Ui_In(px, py, SIDE_BX, SIDE_Y - 3, SIDE_BW, 21), vaultTab = Ui_In(px, py, SIDE_VX, SIDE_Y - 3, SIDE_VW, 21);
    if (sBagSide ? vaultTab : bagTab) {
        sPick = r;
        sPickItem = RefStack(r)->item;
        sQty = RefStack(r)->count;
        VMove();
        return;
    }
    int c = VCellAt(ClampX(px), py);
    u16 to = c >= 0 ? VRef(c) : REF_NONE;
    if (!sBagSide && Kind() == INV_TABS && to != REF_NONE && to != r) {
        Storage_Move((u8)(r & 0xFF), (u8)(to & 0xFF));
        Save_RequestSoon();
    }
    DrawVault();
}

static void Qty(int q)
{
    u16 have = RefStack(sPick)->count;
    sQty = (u16)(q < 1 ? 1 : q > have ? have : q);
    Focus_Begin();                                  // (the stops are the same ones, drawn anew)
    DrawVTop();
    for (int c = 0; c < V_PER; c++)
        DrawVCell(c);
    DrawVBar();
    Focus_Draw();
}

static void UpdateVault(const UiTouch *t)
{
    if (sDoorT) {
        if (!t->down && !keysDown() && --sDoorT) {
            DoorDraw();
            return;
        }
        DoorEnd();
        DrawVault();
    }
    UiTouch press;
    if (!t->down && !t->held && !sDrag.on && !sHold.on) {   // the D-pad's cursor
        int f = Focus_Nav(gUiNav, &press);
        if (f == FOCUS_PRESS)
            t = &press;
        else if (f == FOCUS_MOVED) {
            DrawVault();
            return;
        }
    }
    if (UiSure_Lapsed())
        DrawVault();
    if (sDrag.on) {
        bool swaps = !sBagSide && Kind() == INV_TABS;
        int d = DragStep(t, sVPage, swaps ? VPages() : 1);
        if (d == 3) {
            DragEnd();
            DrawVault();
        } else if (d == 2) {
            VDrop(sDrag.x, sDrag.y);
        } else if (d) {
            sVPage = (u8)(sVPage + d);
            DrawVPager();
            for (int c = 0; c < V_PER; c++)
                DrawVCell(c);
        }
        return;
    }
    if (Stale())                                    // (a potion drunk, a drop, meanwhile)
        DrawVault();
    if (sQtyHold) {                                 // - / + held: keeps counting, faster after a while
        if (!t->held || sPick == REF_NONE)
            sQtyHold = 0;
        else if (++sQtyT > 20 && sQtyT % 4 == 0)
            Qty(sQty + sQtyHold * (sQtyT > 180 ? 25 : sQtyT > 90 ? 5 : 1));
        if (sQtyHold)
            return;
    }
    UiTouch rt;
    bool slid;
    switch (Press(t, &slid)) {                      // a slot: tap picks, hold shows its tooltip, a slide lifts it
    case UIHOLD_NONE: {
        int c = slid ? VCellAt(sHold.x, sHold.y) : -1;
        if (c < 0 || RefStack(VRef(c))->item == ITEM_EMPTY)
            break;
        sPick = REF_NONE;
        UiSure_Clear();
        sDragRef = VRef(c);
        UiDrag_Begin(&sDrag, RefStack(sDragRef)->item, V_GRID_Y - 2, V_GRID_Y + V_ROWS * CELL + 2);
        DrawVault();
        return;
    }
    case UIHOLD_WAIT:
        return;
    case UIHOLD_LONG: {
        int c = VCellAt(sHold.x, sHold.y), x, y;
        if (c >= 0 && RefStack(VRef(c))->item != ITEM_EMPTY) {
            VCellXY(c, &x, &y);
            UiTip_ShowEnh(RefStack(VRef(c))->item, RefEnh(VRef(c)), x, y, CELL, 44, -1, 0);
        }
        return;
    }
    case UIHOLD_TAP:
        rt = (UiTouch){ .down = true, .x = sHold.x, .y = sHold.y };
        t = &rt;
        break;
    }
    if (!t->down)
        return;
    if (In(t, BACK_X, BAR_Y, BACK_W)) {
        Ui_Back();
        return;
    }
    if (In(t, SIDE_VX, SIDE_Y, SIDE_VW) || In(t, SIDE_BX, SIDE_Y, SIDE_BW)) {
        bool bag = t->x >= SIDE_BX;
        if (bag != sBagSide) {
            sBagSide = bag;
            sVPage = 0;
            sPick = REF_NONE;
            UiSure_Clear();
            DrawVault();
        }
        return;
    }
    for (int k = 0; k <= INV_TABS && sPick == REF_NONE; k++)
        if (Ui_In(t->x, t->y, kKindX[k], KIND_Y - 2, kKindW[k] + 1, 17)) {
            sKindPos = (u8)k;
            sVPage = 0;
            sPick = REF_NONE;
            UiSure_Clear();
            DrawVault();
            return;
        }
    int pg = VPagerTap(t);
    if (pg) {
        if (sVPage + pg >= 0 && sVPage + pg < VPages()) {
            sVPage = (u8)(sVPage + pg);
            sPick = REF_NONE;
            DrawVault();
        }
        return;
    }
    int c = VCellAt(t->x, t->y);
    if (c >= 0) {
        u16 r = VRef(c);
        if (VLocked(c)) {                           // picks the button below; only a press on that one buys
            sPick = REF_NONE;
            if (gPlayer.meso < Storage_ExpandCost()) {
                Refuse("Not enough meso");
            } else {
                if (!UiSure_On(SURE_SLOTS))
                    UiSure_Tap(SURE_SLOTS);
                Sfx_Play(SND_CURSOR);
            }
            DrawVault();
            return;
        }
        if (RefStack(r)->item == ITEM_EMPTY) {
            sPick = REF_NONE;
            DrawVault();
            return;
        }
        if (UiHold_Begin(&sHold, t))
            return;
        if (r == sPick) {
            VMove();
            return;
        }
        sPick = r;
        sPickItem = RefStack(r)->item;
        sQty = RefStack(r)->count;
        UiSure_Clear();
        DrawVault();
        return;
    }
    if (sPick != REF_NONE) {
        u16 have = RefStack(sPick)->count;
        if (In(t, ACT_X, BAR_Y, ACT_W)) {
            VMove();
        } else if (have > 1 && In(t, QM_X, BAR_Y, QB_W + 2)) {
            sQtyHold = -1;
            sQtyT = 0;
            Qty(sQty - 1);
        } else if (have > 1 && In(t, QP_X - 2, BAR_Y, QB_W + 4)) {
            sQtyHold = 1;
            sQtyT = 0;
            Qty(sQty + 1);
        } else if (have > 1 && In(t, Q1_X, BAR_Y, Q1_W)) {
            Qty(1);
        } else if (have > 1 && In(t, QH_X, BAR_Y, QH_W)) {
            Qty((have + 1) / 2);
        } else if (have > 1 && In(t, QA_X, BAR_Y, QA_W)) {
            Qty(have);
        }
        return;
    }
    if (!sBagSide) {
        u32 cost = Storage_ExpandCost();
        if (cost && In(t, MORE_X, BAR_Y, MORE_W)) {
            if (gPlayer.meso < cost || UiSure_Tap(SURE_SLOTS)) {
                if (gPlayer.meso < cost) {
                    Refuse("Not enough meso");
                } else {
                    if (Storage_Expand()) {
                        Sfx_Play(SND_MESO);
                        char b[40];
                        snprintf(b, sizeof b, "The vault holds %d now", Storage_Cap());
                        Ui_ToastNow(b, TC_GREEN);
                    } else {
                        Refuse("Not bought");
                    }
                    Ui_HeaderDirty();
                    Save_RequestSoon();
                }
            }
            DrawVault();
        } else if (In(t, SORT_X, BAR_Y, SORT_W2)) {
            Storage_Sort();
            sVPage = 0;
            DrawVault();
        }
        return;
    }
    if (Kind() != INV_LIFE && In(t, BSORT_X, BAR_Y, BSORT_W)) {
        UiSure_Clear();
        for (int p = 0; p < INV_TABS; p++)
            if (Kind() == INV_TABS || Kind() == Inv_TabAt(p))
                Inv_Sort(Inv_TabAt(p));
        sVPage = 0;
        Save_RequestSoon();
        DrawVault();
    } else if (Kind() != ITYPE_EQUIP && In(t, ADD_X, BAR_Y, ADD_W2)) {
        UiSure_Clear();
        VStoreAll(true);
        DrawVault();
    } else if (sKindPos && In(t, ALL_X, BAR_Y, ALL_W)) {
        if (UiSure_Tap(SURE_ALL))
            VStoreAll(false);
        DrawVault();
    }
}

static bool BackVault(void)                         // B: lets go of the picked slot first
{
    if (sPick == REF_NONE)
        return false;
    sPick = REF_NONE;
    DrawVault();
    return true;
}

const UiPageDef gPageStorage = { OpenVault, UpdateVault, CloseVault, BackVault, false, true };   // navKeys: the D-pad drives the page

// ------------------------------------------------------------------ the Croft chest

#define C_GRID_Y 62
#define SORT_W   36
#define ADD_W    84
#define C_ROWS   2
#define C_PER    (COLS * C_ROWS)
#define C_TITLE_Y 44
#define C_TAB_Y  128
#define C_TAB_W  37
#define C_BAG_Y  145
#define C_BAR_Y  175
#define C_ADD_X  4
#define C_SORT_X 94
#define C_BSORT_X 134
#define C_BSORT_W 58

static u8 sCPage, sBPage, sCTab = ITYPE_EQUIP;

static int CPages(void) { return (Storage_Cap() + C_PER - 1) / C_PER; }
static int BPages(void) { int n = (sViewN + COLS - 1) / COLS; return n < 1 ? 1 : n; }

static u16 CRef(int c)                              // cells 0..15 the chest, 16..23 the satchel
{
    if (c < C_PER) {
        int i = sCPage * C_PER + c;
        return i < Storage_Cap() ? (u16)(REF_VAULT | i) : REF_NONE;
    }
    int i = sBPage * COLS + c - C_PER;
    return i < sViewN ? sView[i] : REF_NONE;
}

static void CCellXY(int c, int *x, int *y)
{
    *x = GRID_X + c % COLS * CELL;
    *y = c < C_PER ? C_GRID_Y + c / COLS * CELL : C_BAG_Y;
}

static void DrawCCell(int c)
{
    int x, y;
    CCellXY(c, &x, &y);
    u16 r = CRef(c);
    const ItemStack *s = RefStack(r);
    bool have = s->item != ITEM_EMPTY && (r == REF_NONE || r != sDragRef), chest = c < C_PER;
    Text_FillRect(x, y, CELL, CELL, TC_CLEAR);
    if (chest && r != REF_NONE)                     // the chest: square compartments between planks
        Frame(x + 1, y + 1, CELL - 2, CELL - 2, TC_CHIP_EDGE);
    else if (!chest)                                // the satchel: stitched pockets
        UiSlot_Stitch(x + CELL / 2, y + CELL / 2, CELL / 2 - 1, TC_MUTED);
    SubGfx_SetWell((u8)c, x, y, r == REF_NONE && chest ? WELL_HIDE : have ? gItems[s->item].rarity : 0xFF);
    SubGfx_SetCellBig((u8)c, have ? s->item : ITEM_NONE, x + ICON_OFS, y + ICON_OFS, false);
    if (have)
        DrawMarks(s, RefEnh(r), x, y);
}

// The chest's iron: a band round the compartments, studs at the corners, the lock plate on the front edge
static void DrawIron(void)
{
    int x = GRID_X - 5, y = C_GRID_Y - 3, w = COLS * CELL + 10, h = C_ROWS * CELL + 6;
    for (int k = 0; k < 3; k++)
        Frame(x + k, y + k, w - 2 * k, h - 2 * k, k == 1 ? TC_MUTED : TC_CHIP_EDGE);
    for (int k = 0; k < 4; k++) {
        int sx = k & 1 ? x + w - 7 : x, sy = k & 2 ? y + h - 7 : y;
        Text_FillRect(sx, sy, 7, 7, TC_CHIP_EDGE);
        Text_FillRect(sx + 2, sy + 2, 3, 3, TC_GOLD);
    }
    int lx = 128 - 7, ly = y + h - 5;                // (the bag's tabs start at C_TAB_Y, 3 px under the band)
    Text_FillRect(lx, ly, 14, 8, TC_CHIP_EDGE);
    Text_FillRect(lx + 1, ly + 1, 12, 6, TC_GOLD);
    Text_FillRect(128 - 1, ly + 2, 2, 4, TC_CHIP_EDGE);
}

static void DrawChest(void)
{
    char b[40];
    ViewBag(sCTab);
    if (sCPage >= CPages()) sCPage = (u8)(CPages() - 1);
    if (sBPage >= BPages()) sBPage = (u8)(BPages() - 1);
    Text_FillRect(0, C_TITLE_Y - 2, 256, 192 - C_TITLE_Y + 2, TC_CLEAR);
    int x = Text_Draw(8, C_TITLE_Y, "Croft Chest", TC_GOLD);
    snprintf(b, sizeof b, "%d/%d", Storage_Used(), Storage_Cap());
    Text_Draw(x + 8, C_TITLE_Y, b, Storage_Used() >= Storage_Cap() ? TC_RED : TC_MUTED);
    DrawPager(C_TITLE_Y - 1, sCPage, CPages());
    for (int c = 0; c < BIG_CELLS; c++)
        DrawCCell(c);
    DrawIron();
    for (int i = 0; i < INV_TABS; i++) {
        bool on = Inv_TabAt(i) == sCTab;
        Text_Pill(6 + i * C_TAB_W, C_TAB_Y, C_TAB_W - 4, 14, on ? TC_CHIP_ON : TC_CHIP_OFF, TC_CHIP_EDGE);
        Ui_DrawCatLabel(6 + i * C_TAB_W + (C_TAB_W - 4) / 2, C_TAB_Y + 1, C_TAB_W - 6, Inv_TabAt(i), on ? TC_GREEN : TC_MUTED);
    }
    DrawPager(C_TAB_Y, sBPage, BPages());
    if (sCTab != ITYPE_EQUIP)
        Btn(C_ADD_X, C_BAR_Y, ADD_W, "Add to stacks", TC_CHIP_EDGE, TC_WHITE);
    Btn(C_SORT_X, C_BAR_Y, SORT_W, "Sort", TC_CHIP_EDGE, TC_WHITE);
    if (sCTab != INV_LIFE)
        Btn(C_BSORT_X, C_BAR_Y, C_BSORT_W, "Sort bag", TC_CHIP_EDGE, TC_WHITE);
    Btn(UI_BACKP_X, C_BAR_Y, UI_BACKP_W, "Back", TC_RED, TC_WHITE);
    Fresh();
}

static void Oak(bool on)                            // as the Bag's leather (ui_bag.c), in darker oak
{
    static const u16 kOak[3] = { RGB15(16, 10, 4), RGB15(13, 8, 3), RGB15(11, 6, 2) };
    for (int i = 0; i < 3; i++)
        BG_PALETTE_SUB[3 + i] = on ? kOak[i] : gUiPal[3 + i];
    Text_SetShop(on);
    if (on) {
        Text_SetRowsWood(UI_HEADER_H / 8, 24);
        SubGfx_WellColours(BG_PALETTE_SUB[4]);
    } else {
        Text_SetRowsDark(UI_HEADER_H / 8, 24, false);
    }
}

static void OpenChest(void)
{
    SubGfx_Acquire();
    SubGfx_UseBig();
    Oak(true);
    Ui_PagePanel();
    sDrag.on = false;
    sDragRef = REF_NONE;
    sHold.on = false;
    DrawChest();
}

static void CloseChest(void)
{
    Oak(false);
    SubGfx_Release();
    Save_VaultClose();
    Npc_EndTalk();
}

static int CCellAt(int px, int py)
{
    if (Ui_In(px, py, GRID_X, C_GRID_Y, COLS * CELL, C_ROWS * CELL))
        return (py - C_GRID_Y) / CELL * COLS + (px - GRID_X) / CELL;
    if (Ui_In(px, py, GRID_X, C_BAG_Y, COLS * CELL, CELL - 2))
        return C_PER + (px - GRID_X) / CELL;
    return -1;
}

static void CMove(u16 r, int toSlot)                // across, whole; toSlot >= 0: into that chest slot
{
    u16 item = RefStack(r)->item, n;
    if (r & REF_VAULT)
        n = Storage_Withdraw((u8)(r & 0xFF), 0xFFFF);
    else if (toSlot >= 0)
        n = Storage_DepositAt((u8)(r >> 8), (u8)(r & 0xFF), (u8)toSlot);
    else
        n = Storage_Deposit((u8)(r >> 8), (u8)(r & 0xFF), 0xFFFF);
    if (n)
        Say(r & REF_VAULT ? "Took" : "Stored", item, n, TC_GREEN);
    else
        Refuse(Save_MoveFailed() ? r & REF_VAULT ? "Not taken out" : "Not stored" : r & REF_VAULT ? "Your bag has no room for it" : "The chest is full");
    Save_RequestSoon();
    DrawChest();
}

static void CDrop(int px, int py)
{
    u16 r = sDragRef;
    DragEnd();
    int c = CCellAt(ClampX(px), py);
    u16 to = c >= 0 && c < C_PER ? CRef(c) : REF_NONE;
    if (to != REF_NONE && r & REF_VAULT) {          // within the chest
        if (to != r) {
            Storage_Move((u8)(r & 0xFF), (u8)(to & 0xFF));
            Save_RequestSoon();
        }
        DrawChest();
    } else if (to != REF_NONE) {                    // the satchel -> that slot
        CMove(r, to & 0xFF);
    } else if (r & REF_VAULT && py >= C_TAB_Y && py < C_BAR_Y) {   // the chest -> the satchel
        CMove(r, -1);
    } else {
        DrawChest();
    }
}

static void UpdateChest(const UiTouch *t)
{
    if (sDrag.on) {
        int d = DragStep(t, sCPage, CPages());
        if (d == 3) {
            DragEnd();
            DrawChest();
        } else if (d == 2) {
            CDrop(sDrag.x, sDrag.y);
        } else if (d) {
            sCPage = (u8)(sCPage + d);
            DrawPager(C_TITLE_Y - 1, sCPage, CPages());
            for (int c = 0; c < C_PER; c++)
                DrawCCell(c);
            DrawIron();
        }
        return;
    }
    if (Stale())
        DrawChest();
    UiTouch rt;
    bool slid;
    switch (Press(t, &slid)) {                      // a tap moves it across, hold shows its tooltip, a slide lifts it
    case UIHOLD_NONE: {
        int c = slid ? CCellAt(sHold.x, sHold.y) : -1;
        if (c < 0 || RefStack(CRef(c))->item == ITEM_EMPTY)
            break;
        sDragRef = CRef(c);
        UiDrag_Begin(&sDrag, RefStack(sDragRef)->item, C_GRID_Y - 2, C_GRID_Y + C_ROWS * CELL + 2);
        DrawCCell(c);
        if (c < C_PER)
            DrawIron();
        return;
    }
    case UIHOLD_WAIT:
        return;
    case UIHOLD_LONG: {
        int c = CCellAt(sHold.x, sHold.y), x, y;
        if (c >= 0 && RefStack(CRef(c))->item != ITEM_EMPTY) {
            CCellXY(c, &x, &y);
            UiTip_ShowEnh(RefStack(CRef(c))->item, RefEnh(CRef(c)), x, y, CELL, 44, -1, 0);
        }
        return;
    }
    case UIHOLD_TAP:
        rt = (UiTouch){ .down = true, .x = sHold.x, .y = sHold.y };
        t = &rt;
        break;
    }
    if (!t->down)
        return;
    if (In(t, UI_BACKP_X, C_BAR_Y, UI_BACKP_W)) {
        Ui_Back();
        return;
    }
    int pg = PagerTap(t, C_TITLE_Y - 1);
    if (pg) {
        if (sCPage + pg >= 0 && sCPage + pg < CPages()) {
            sCPage = (u8)(sCPage + pg);
            DrawChest();
        }
        return;
    }
    pg = PagerTap(t, C_TAB_Y);
    if (pg) {
        if (sBPage + pg >= 0 && sBPage + pg < BPages()) {
            sBPage = (u8)(sBPage + pg);
            DrawChest();
        }
        return;
    }
    for (int i = 0; i < INV_TABS; i++)
        if (Ui_In(t->x, t->y, 6 + i * C_TAB_W, C_TAB_Y - 1, C_TAB_W - 4, 16)) {
            sCTab = Inv_TabAt(i);
            sBPage = 0;
            DrawChest();
            return;
        }
    if (sCTab != INV_LIFE && In(t, C_BSORT_X, C_BAR_Y, C_BSORT_W)) {
        Inv_Sort(sCTab);
        sBPage = 0;
        Save_RequestSoon();
        DrawChest();
        return;
    }
    if (sCTab != ITYPE_EQUIP && In(t, C_ADD_X, C_BAR_Y, ADD_W)) {
        int n = Storage_DepositAll(sCTab, true);
        if (!n && Save_MoveFailed())
            Refuse("Not stored");
        else
            Stacks(n);
        Save_RequestSoon();
        DrawChest();
        return;
    }
    if (In(t, C_SORT_X, C_BAR_Y, SORT_W)) {
        Storage_Sort();
        sCPage = 0;
        DrawChest();
        return;
    }
    int c = CCellAt(t->x, t->y);
    if (c < 0 || RefStack(CRef(c))->item == ITEM_EMPTY || UiHold_Begin(&sHold, t))
        return;
    CMove(CRef(c), -1);
}

const UiPageDef gPageCroftChest = { OpenChest, UpdateChest, CloseChest, NULL, false };

