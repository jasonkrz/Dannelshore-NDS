// The scroll case (out of ui_storage.c):
// Scrollkeeper Lutil's shelf, "every scroll filed by the gear it was written for" (tools/scroll_art.py). Twelve holes, one a
// kind of gear, each with how many scrolls you have for it. A hole opens as a table: a row a stat (a row a weapon type for
// the weapons), a column a chance, so each of the 125 kinds is two taps away. Under it the picked scroll: its full name,
// what it adds, where yours are (shelf, bag, vault, satchel). Use takes one into the bag if it has none and opens the
// scroll page over this one (Back returns here); Take 1, Take all, Store and Store all as before (storage.h does it).
// From a scroll satchel (gScrollCaseAway, player.c / dungeon.c): the satchels' scrolls and the bag's, nothing in town.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "enhance.h"
#include "inventory.h"
#include "npc.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "storage.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_scroll.h"
#include "ui_slots.h"
#include "gen/assets.h"

#define HOLES   12
#define HOLE_X(k) (5 + (k) % 4 * 62)
#define HOLE_Y(k) (61 + (k) / 4 * 36)
#define HOLE_W  59
#define HOLE_H  35
#define FOOT_Y  174
#define ROWS    5
#define ROW_H   13
#define ROW_Y   73
#define COL_W   34
#define COLS    4
#define NOTE_Y  141

enum { G_WEAPON, G_HAT, G_TOP, G_BOTTOM, G_GLOVES, G_SHOES, G_CAPE, G_SHIELD, G_ARMOR, G_ACC, G_GEAR, G_SLATE };
static const char *const kHole[HOLES] = { "Weapon", "Hat", "Top", "Bottom", "Gloves", "Shoes", "Cape", "Shield",
                                          "Any armor", "Accessory", "Any gear", "Clean Slate" };

bool gScrollCaseAway;
void UiEnhance_OpenOver(u16 scroll);            // ui_enhance.c
void ScrollFx_Draw(const u8 *f, int k, int x0, int y0);
void ScrollPlate(int x, int y, int w, const char *s, bool on, u8 col);
static u8 *sRolls;                              // rolled scrolls for the holes, 1 / 2 / 4 / 6 / 8 of them (ui/scroll_rolls.bin)
static bool sKeep;                              // off to the scroll page and back: the shelf stays as it was

static s8 sHole = -1;                           // the open hole, -1 = the whole shelf
static u16 sAt[24][COLS];                       // the open hole's table: rows x chances (ITEM_NONE = no such scroll)
static u8 sRowN, sColN, sPct[COLS];
static u8 sCol;
static u8 sFootAt;                              // the D-pad: 0 the table, else 1 + a button
static UiScroll sList = { .x = 5, .y = ROW_Y, .w = 247, .rowH = ROW_H, .rows = ROWS };
static u32 sStampS, sStampI;
static char sNote[40];                          // what just happened, on the picked scroll's paper
static u8 sNoteT, sNoteCol;
static const char *sBd;

static int HoleOf(u16 it)
{
    const ScrollDef *s = gItems[it].use->scroll;
    if (s->restore) return G_SLATE;
    switch (s->slot) {
    case SCROLL_ANY_ARMOR: return G_ARMOR;
    case SCROLL_ANY_ACCESSORY: return G_ACC;
    case SCROLL_ANY_GEAR: return G_GEAR;
    case SLOT_WEAPON: return G_WEAPON;
    case SLOT_CAP: return G_HAT;
    case SLOT_COAT: return G_TOP;
    case SLOT_PANTS: return G_BOTTOM;
    case SLOT_GLOVES: return G_GLOVES;
    case SLOT_SHOES: return G_SHOES;
    case SLOT_CAPE: return G_CAPE;
    case SLOT_SHIELD: return G_SHIELD;
    }
    return G_GEAR;
}

static u32 Held(u16 it) { return gScrollCaseAway ? ScrollSack_Count(it) : ScrollCase_Count(it); }   // on the shelf / in the satchels
static u32 Have(u16 it)                         // everywhere this page reaches
{
    return Inv_Count(it) + ScrollSack_Count(it) + (gScrollCaseAway ? 0 : ScrollCase_Count(it) + Storage_Count(it));
}

static u16 Pick(void) { return sHole >= 0 && sRowN ? sAt[sList.sel][sCol] : ITEM_NONE; }

static void Note(const char *s, u8 col)
{
    snprintf(sNote, sizeof sNote, "%s", s);
    sNoteCol = col;
    sNoteT = 150;
}

// ------------------------------------------------------------------ the table

static bool SameRow(u16 a, u16 b)               // one row: the same gear, weapon type and stat
{
    const ScrollDef *x = gItems[a].use->scroll, *y = gItems[b].use->scroll;
    return x->slot == y->slot && x->weaponType == y->weaponType && x->restore == y->restore &&
           (x->restore || (x->modCount && y->modCount && x->mods[0].stat == y->mods[0].stat));
}

static void BuildTable(void)
{
    sRowN = sColN = 0;
    memset(sAt, 0xFF, sizeof sAt);
    for (int pass = 0; pass < 2; pass++)        // the chances first (high to low), then the rows
        for (int it = 0; it < ITEM_COUNT; it++) {
            if (!Scroll_Is((u16)it) || HoleOf((u16)it) != sHole)
                continue;
            u8 p = gItems[it].use->scroll->success;
            int c = 0;
            while (c < sColN && sPct[c] > p)
                c++;
            if (!pass) {
                if ((c < sColN && sPct[c] == p) || sColN == COLS)
                    continue;
                for (int k = sColN++; k > c; k--)
                    sPct[k] = sPct[k - 1];
                sPct[c] = p;
                continue;
            }
            if (c >= sColN || sPct[c] != p)
                continue;
            int r = 0;
            for (; r < sRowN; r++) {
                u16 any = ITEM_NONE;
                for (int k = 0; k < sColN && any == ITEM_NONE; k++)
                    any = sAt[r][k];
                if (SameRow(any, (u16)it))
                    break;
            }
            if (r == 24)
                continue;
            if (r == sRowN)
                sRowN++;
            sAt[r][c] = (u16)it;
        }
    sList.count = sRowN;
    UiScroll_Clamp(&sList);
}

static void FirstHeld(void)                     // the cursor starts on a scroll you have
{
    sList.top = sList.sel = 0;
    sCol = 0;
    for (int r = 0; r < sRowN; r++)
        for (int c = 0; c < sColN; c++)
            if (sAt[r][c] != ITEM_NONE && Have(sAt[r][c])) {
                sCol = (u8)c;
                UiScroll_Show(&sList, r);
                return;
            }
    while (sCol + 1 < sColN && sRowN && sAt[0][sCol] == ITEM_NONE)
        sCol++;
}

static void RowName(char *b, int n, int r)      // "One-Handed Sword Scroll: ATT 60%": the weapon, or the stat
{
    u16 it = ITEM_NONE;
    for (int c = 0; c < sColN && it == ITEM_NONE; c++)
        it = sAt[r][c];
    const ScrollDef *s = gItems[it].use->scroll;
    const char *nm = gItems[it].name, *cut = strstr(nm, " Scroll"), *col = strstr(nm, ": ");
    if (s->restore)
        snprintf(b, n, "Clean Slate");
    else if (s->slot == SLOT_WEAPON && s->weaponType != 0xFF && cut)
        snprintf(b, n, "%.*s", (int)(cut - nm), nm);
    else {
        snprintf(b, n, "%s", col ? col + 2 : nm);
        char *sp = strrchr(b, ' ');             // without its chance
        if (sp && strchr(sp, '%'))
            *sp = 0;
    }
}

// ------------------------------------------------------------------ drawing

static int ColX(int c) { return 241 - (sColN - c) * COL_W; }

static void DrawTop(const char *title, u32 n, bool arrows)
{
    char b[24], f[16];
    Text_FillRect(0, 40, 256, 19, TC_CLEAR);
    int k = arrows || gScrollCaseAway ? -1 : Npc_Keeper(NPC_OPENS_SCROLLS);
    SubGfx_NpcFace(k, 4, 31, k >= 0);
    Ui_FormatThousands(f, sizeof f, n);
    if (arrows) {
        Text_DrawCentered(128, 43, title, TC_WHITE);
        Part_SmallR(234, 47, f, PC_FOLD);
        return;
    }
    Text_Draw(k >= 0 ? 40 : 8, 43, k >= 0 ? gNpcs[k].name : title, TC_WHITE);
    if (gScrollCaseAway)
        snprintf(b, sizeof b, "%s / %lu", f, (unsigned long)ScrollSack_Cap());
    else
        snprintf(b, sizeof b, n == 1 ? "%s scroll" : "%s scrolls", f);
    Part_SmallR(250, 47, b, PC_FOLD);
}

static u32 AnyToStore(void)
{
    for (int i = 0; i < gInv.capacity[ITYPE_USE]; i++) {
        u16 it = gInv.slot[ITYPE_USE][i].item;
        if (it != ITEM_EMPTY && Scroll_Is(it) && (!gScrollCaseAway || ScrollSack_Room(it)))
            return 1;
    }
    for (int i = 0; i < Storage_Cap() && !gScrollCaseAway; i++)
        if (gStorage.slot[i].item != ITEM_EMPTY && Scroll_Is(gStorage.slot[i].item))
            return 1;
    return gScrollCaseAway ? 0 : ScrollSack_Total();
}

static void DrawShelf(void)
{
    char b[12];
    u32 n[HOLES] = { 0 };
    for (int it = 0; it < ITEM_COUNT; it++)
        if (Scroll_Is((u16)it))
            n[HoleOf((u16)it)] += Have((u16)it);
    DrawTop("Scroll Satchel", gScrollCaseAway ? ScrollSack_Total() : ScrollCase_Total(), false);
    for (int k = 0; k < HOLES; k++) {
        int x = HOLE_X(k), y = HOLE_Y(k);
        if (!n[k])
            Part_Dith(x, y, HOLE_W, 25, PC_DARK, 2);
        else
            ScrollFx_Draw(sRolls, (n[k] > 3) + (n[k] > 12) + (n[k] > 40) + (n[k] > 150), x + 31, y);
        Ui_FormatShort(b, sizeof b, n[k]);
        Text_SetFlat(true);
        Part_Small(x + 3, y + 27, kHole[k], n[k] ? PC_INK : TC_MUTED);
        Part_SmallR(x + HOLE_W - 2, y + 27, b, n[k] ? PC_INK : TC_MUTED);
        Text_SetFlat(false);
        Focus_Add(x, y, HOLE_W, HOLE_H);
    }
    ScrollPlate(4, FOOT_Y, 74, "Store all", AnyToStore() != 0, 0);
    Focus_Add(4, FOOT_Y, 74, 15);
    if (sNoteT)
        Text_DrawEllipsis(84, FOOT_Y + 2, 108, sNote, sNoteCol == PC_WAX ? TC_RED : TC_GOLD);
    ScrollPlate(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, 0);
    Focus_Add(UI_BACKP_X, FOOT_Y, UI_BACKP_W, 15);
    Focus_Draw();
}

static void DrawRows(void)
{
    char b[24];
    Text_FillRect(2, 61, 252, ROW_Y + ROWS * ROW_H - 60, TC_CLEAR);
    for (int c = 0; c < sColN; c++) {                       // the chances, once
        snprintf(b, sizeof b, "%u%%", sPct[c]);
        Part_SmallR(ColX(c) + COL_W - 5, 64, b, TC_GOLD);
    }
    for (int r = 0; r < ROWS && sList.top + r < sList.count; r++) {
        int i = sList.top + r, y = UiScroll_RowY(&sList, r);
        bool any = false;
        for (int c = 0; c < sColN; c++) {
            u16 it = sAt[i][c];
            if (it == ITEM_NONE)
                continue;
            u32 n = Have(it);
            bool on = i == sList.sel && c == sCol;
            any |= n > 0;
            if (on)
                Text_Pill(ColX(c) + 1, y - 1, COL_W - 2, 13, PC_PAPER, TC_GOLD);
            Ui_FormatShort(b, sizeof b, n);
            Text_SetFlat(on);
            Text_DrawRight(ColX(c) + COL_W - 5, y, b, on ? PC_INK : n ? TC_WHITE : TC_MUTED);
            Text_SetFlat(false);
        }
        RowName(b, sizeof b, i);
        bool tight = Text_Width(b) > ColX(0) - 12;
        Text_SetSmall(tight);
        Text_DrawEllipsis(9, y + (tight ? 3 : 0), ColX(0) - 10, b, any ? TC_WHITE : TC_MUTED);
        Text_SetSmall(false);
    }
    UiScroll_DrawBar(&sList);
}

static const char *const kBtn[4] = { "Use", "Take 1", "Take all", "Store" };
static const s16 kBtnX[4] = { 4, 40, 89, 149 };
static const u8 kBtnW[4] = { 33, 46, 57, 44 };

static bool BtnOn(int k, u16 it)
{
    if (it == ITEM_NONE)
        return false;
    switch (k) {
    case 0: return Inv_Count(it) || Held(it);
    case 1:
    case 2: return Held(it) > 0;
    }
    return gScrollCaseAway ? Inv_Count(it) && ScrollSack_Room(it) : Inv_Count(it) + Storage_Count(it) + ScrollSack_Count(it) > 0;
}

static void DrawPicked(void)
{
    char b[64];
    u16 it = Pick();
    Text_FillRect(2, NOTE_Y - 1, 252, 192 - NOTE_Y + 1, TC_CLEAR);
    Text_SetFlat(true);
    if (it != ITEM_NONE) {
        const ScrollDef *s = gItems[it].use->scroll;
        if (sNoteT)
            Text_DrawEllipsis(9, NOTE_Y + 2, 236, sNote, sNoteCol);
        else {
            Text_DrawEllipsis(9, NOTE_Y + 1, 206, gItems[it].name, Part_Rarity(gItems[it].rarity, true));
            snprintf(b, sizeof b, "%d%%", Enh_Chance(it));
            Text_DrawRight(245, NOTE_Y + 2, b, PC_INK);
        }
        int at = 0;
        b[0] = 0;
        if (s->restore)
            at = snprintf(b, sizeof b, "Restores 1 failed slot");
        for (int i = 0; i < s->modCount && at < (int)sizeof b; i++)
            at += snprintf(b + at, sizeof b - at, "%s%+d%s %s", i ? "  " : "", s->mods[i].value,
                           Stat_IsPct(s->mods[i].stat) ? "%" : "", gStatLabel[s->mods[i].stat]);
        Part_Small(9, NOTE_Y + 13, b, TC_GREEN);
        if (gScrollCaseAway)
            snprintf(b, sizeof b, "Satchel %lu   Bag %lu", (unsigned long)ScrollSack_Count(it), (unsigned long)Inv_Count(it));
        else {
            at = snprintf(b, sizeof b, "Shelf %lu   Bag %lu", (unsigned long)ScrollCase_Count(it), (unsigned long)Inv_Count(it));
            if (Storage_Count(it))
                at += snprintf(b + at, sizeof b - at, "   Vault %lu", (unsigned long)Storage_Count(it));
            if (ScrollSack_Count(it))
                snprintf(b + at, sizeof b - at, "   Satchel %lu", (unsigned long)ScrollSack_Count(it));
        }
        Part_Small(9, NOTE_Y + 20, b, PC_INK);
    }
    Text_SetFlat(false);
    for (int k = 0; k < 4; k++)
        ScrollPlate(kBtnX[k], FOOT_Y, kBtnW[k], kBtn[k], BtnOn(k, it), sFootAt == 1 + k ? TC_GOLD : 0);
    ScrollPlate(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, sFootAt == 5 ? TC_GOLD : 0);
}

static void Draw(void)
{
    const char *bd = sHole < 0 ? "scroll_shelf" : "scroll_drawer";
    sStampS = gStorageStamp;
    sStampI = gInvStamp;
    Focus_Begin();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    if (sBd != bd) {
        Ui_Backdrop(bd);
        sBd = bd;
        Text_SetPostLook();
    }
    if (sHole < 0) {
        DrawShelf();
        return;
    }
    u32 n = 0;
    for (int r = 0; r < sRowN; r++)
        for (int c = 0; c < sColN; c++)
            if (sAt[r][c] != ITEM_NONE)
                n += Have(sAt[r][c]);
    DrawTop(kHole[sHole], n, true);
    DrawRows();
    DrawPicked();
}

// ------------------------------------------------------------------ page

static void Go(int hole)
{
    sHole = (s8)hole;
    sFootAt = 0;
    sNoteT = 0;
    if (hole >= 0) {
        BuildTable();
        FirstHeld();
    }
    Sfx_Play(SND_CURSOR);
    Draw();
}

static void Open(void)
{
    Ui_PagePanel();
    sBd = NULL;
    sRolls = Asset_Load("ui/scroll_rolls.bin", NULL);
    SubGfx_Acquire();
    if (!sKeep) {
        sHole = -1;
        Focus_Reset();
    }
    sKeep = false;
    sFootAt = sNoteT = 0;
    if (sHole >= 0)
        BuildTable();
    Draw();
}

static void Close(void)
{
    free(sRolls);
    sRolls = NULL;
    SubGfx_NpcFace(-1, 0, 0, false);
    Text_SetShop(false);
    SubGfx_Release();
    if (sKeep)                                  // the scroll page opens over this one: the visit goes on
        return;
    gScrollCaseAway = false;
    Save_VaultClose();
    Npc_EndTalk();
}

static bool Back(void)
{
    if (sHole < 0)
        return false;
    int was = sHole;
    Focus_To(HOLE_X(was) + HOLE_W / 2, HOLE_Y(was) + HOLE_H / 2);
    Go(-1);
    return true;
}

static void Did(const char *verb, u32 n)
{
    char b[40];
    snprintf(b, sizeof b, "%s %lu", verb, (unsigned long)n);
    Note(b, TC_GREEN);
    Sfx_Play(SND_PICKUP);
    Save_RequestSoon();
}

static void Refuse(const char *why)
{
    Note(why, PC_WAX);
    Sfx_Play(SND_MENU_CLOSE);
}

static void StoreAll(void)
{
    u32 n = gScrollCaseAway ? ScrollSack_StoreAll() : ScrollCase_StoreAll();
    if (n)
        Did("Stored", n);
    else
        Refuse(!gScrollCaseAway && Save_MoveFailed() ? "Not stored" :
               gScrollCaseAway && ScrollSack_Total() >= ScrollSack_Cap() ? "The satchel is full" : "Nothing to store");
    Draw();
}

static u32 Take(u16 it, u16 n) { return gScrollCaseAway ? ScrollSack_Take(it, n) : ScrollCase_Take(it, n); }

static void Press(int k)
{
    u16 it = Pick();
    u32 n;
    if (it == ITEM_NONE)
        return;
    if (k == 3) {
        n = gScrollCaseAway ? ScrollSack_Store(it, 9999) : ScrollCase_Store(it, 9999);
        if (n)
            Did("Stored", n);
        else
            Refuse(!gScrollCaseAway && Save_MoveFailed() ? "Not stored" :
                   gScrollCaseAway && Inv_Count(it) ? "The satchel is full" : "None to store");
    } else if (k == 0 && Inv_Count(it)) {
        sKeep = true;
        UiEnhance_OpenOver(it);
        return;
    } else if (!Held(it))
        Refuse(gScrollCaseAway ? "None in the satchel" : "None on the shelf");
    else if (!(n = Take(it, k == 2 ? 9999 : 1)))
        Refuse(!gScrollCaseAway && Save_MoveFailed() ? "Not taken out" : "Your bag is full");
    else {
        Did("Took", n);
        if (k == 0) {
            sKeep = true;
            UiEnhance_OpenOver(it);
            return;
        }
    }
    Draw();
}

static bool MoveCol(int d)                      // to the row's next scroll that way
{
    for (int c = sCol + d; c >= 0 && c < sColN; c += d)
        if (sAt[sList.sel][c] != ITEM_NONE) {
            sCol = (u8)c;
            return true;
        }
    return false;
}

static void FixCol(void)                        // the row has no scroll of that chance: its nearest
{
    if (sAt[sList.sel][sCol] == ITEM_NONE && !MoveCol(1))
        MoveCol(-1);
}

static bool TableNav(u16 nav)
{
    if (!(nav & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A)))
        return false;
    if (sFootAt) {
        if (nav & KEY_A) {
            if (sFootAt == 5) Ui_Back();
            else Press(sFootAt - 1);
            return true;
        }
        if (nav & KEY_UP) sFootAt = 0;
        else if ((nav & KEY_LEFT) && sFootAt > 1) sFootAt--;
        else if ((nav & KEY_RIGHT) && sFootAt < 5) sFootAt++;
    } else if ((nav & KEY_A) || ((nav & KEY_DOWN) && sList.sel + 1 >= sList.count))
        sFootAt = 1;
    else if (nav & (KEY_LEFT | KEY_RIGHT))
        MoveCol(nav & KEY_LEFT ? -1 : 1);
    else {
        UiScroll_Nav(&sList, nav);
        FixCol();
    }
    sNoteT = 0;
    Sfx_Play(SND_CURSOR);
    DrawRows();
    DrawPicked();
    return true;
}

static void Update(const UiTouch *in)
{
    UiTouch press = *in;
    const UiTouch *t = &press;
    if (sStampS != gStorageStamp || sStampI != gInvStamp)
        Draw();
    if (sNoteT && --sNoteT == 0) {
        if (sHole < 0) Draw();
        else DrawPicked();
    }
    if (sHole < 0) {                            // the shelf
        if (Focus_Nav(gUiNav, &press) == FOCUS_MOVED) {
            Draw();
            return;
        }
        if (!t->down)
            return;
        for (int k = 0; k < HOLES; k++)
            if (Ui_In(t->x, t->y, HOLE_X(k) - 1, HOLE_Y(k) - 1, HOLE_W + 2, HOLE_H + 2)) {
                Go(k);
                return;
            }
        if (Ui_In(t->x, t->y, 4, FOOT_Y - 3, 74, 21))
            StoreAll();
        else if (Ui_In(t->x, t->y, UI_BACKP_X, FOOT_Y - 3, UI_BACKP_W, 21))
            Ui_Back();
        return;
    }
    if (TableNav(gUiNav))
        return;
    int x = t->x;
    switch (UiScroll_Touch(&sList, t)) {
    case UI_SCROLL_MOVED:
        DrawRows();
        return;
    case UI_SCROLL_PICKED:
        if (x >= ColX(0) && x < ColX(sColN) && sAt[sList.sel][(x - ColX(0)) / COL_W] != ITEM_NONE)
            sCol = (u8)((x - ColX(0)) / COL_W);
        FixCol();
        sFootAt = sNoteT = 0;
        Sfx_Play(SND_CURSOR);
        DrawRows();
        DrawPicked();
        return;
    }
    if (!t->down)
        return;
    if (Ui_In(t->x, t->y, 0, 40, 20, 19)) { Go((sHole + HOLES - 1) % HOLES); return; }
    if (Ui_In(t->x, t->y, 236, 40, 20, 19)) { Go((sHole + 1) % HOLES); return; }
    if (Ui_In(t->x, t->y, UI_BACKP_X, FOOT_Y - 3, UI_BACKP_W, 21)) { Ui_Back(); return; }
    for (int k = 0; k < 4; k++)
        if (Ui_In(t->x, t->y, kBtnX[k], FOOT_Y - 3, kBtnW[k] + 2, 21)) {
            Press(k);
            return;
        }
    u16 it = Pick();
    if (it != ITEM_NONE)
        UiTip_Tap(t, it, 4, NOTE_Y, 246, 24, 44);
}

const UiPageDef gPageScrollCase = { Open, Update, Close, Back, false };
