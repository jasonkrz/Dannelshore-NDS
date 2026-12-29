// The Journal's Find tab: type an item's name,
// see everything that gives it (sources.c: monsters, shops, stalls, crafting and its book, quests, chests, gathering ...) and
// open the map on its ground.
// in the Journal's open book (ui_book.h): the field and what it found, or the last items looked for, on
// the left leaf; the picked one with its sources on the right. The keyboard's button says how many it would find.
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "collect.h"
#include "drops.h"
#include "inventory.h"
#include "mob.h"
#include "mount.h"
#include "player.h"
#include "sources.h"
#include "subgfx.h"
#include "text.h"
#include "ui_book.h"
#include "ui_find.h"
#include "ui_keys.h"
#include "ui_slots.h"
#include "world.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define KEYS_Y    65
#define MATCH_MAX 512
#define SRC_MAX   96
#define TRAIL_MAX 4
#define LAST_MAX  5
#define ICON_CELL 4                     // 4..8 the list's icons; 0 the picked one, large
enum { F_FIELD = BK_FIND, F_SRC, F_SRCLEAF };

static bool sOpen, sTyping, sFound;     // sFound: the list is a search's, else the last ones looked for
static UiKeys sKeys;
static char sQuery[25];
static u16 sMatch[MATCH_MAX], sMatchN, sTotal;
static u16 sLast[LAST_MAX];             // looked for last, the newest first, until the DS is switched off
static u8 sLastN;
static Source sSrc[SRC_MAX];
static u16 sSrcN, sSrcAt, sItem = ITEM_NONE;
static u16 sTrail[TRAIL_MAX];           // the items a recipe book's tap came from (Back goes back through them)
static u8 sTrailN;
static UiScroll sList = { .x = LIST_X, .y = 90, .w = LIST_W, .rowH = 16, .rows = 5 };

// a town's mount has no item: it stands as ITEM_COUNT + its gMounts index, its source its Mount Store
#define IS_MOUNT(id) ((id) >= ITEM_COUNT && (id) != ITEM_NONE)
static const char *Name(u16 id) { return IS_MOUNT(id) ? gMounts[id - ITEM_COUNT].name : gItems[id].name; }

static bool Contains(const char *hay, const char *needle, int n)
{
    for (const char *p = hay; *p; p++)
        if (!strncasecmp(p, needle, n))
            return true;
    return false;
}

static int Search(bool keep)            // how many there are; keep: into sMatch
{
    int n = (int)strlen(sQuery), all = 0;
    while (n && sQuery[n - 1] == ' ')
        n--;
    if (keep)
        sMatchN = 0;
    for (int id = 0; n >= 2 && id < ITEM_COUNT + MOUNT_COUNT; id++) {
        const char *nm = id < ITEM_COUNT ? gItems[id].name : gMounts[id - ITEM_COUNT].deed ? NULL : gMounts[id - ITEM_COUNT].name;
        if (!nm || !nm[0] || !Contains(nm, sQuery, n))
            continue;
        all++;
        if (keep && sMatchN < MATCH_MAX)
            sMatch[sMatchN++] = (u16)id;
    }
    return all;
}

static u16 RowItem(int i) { return sFound ? sMatch[i] : sLast[i]; }

static void SetItem(u16 item)
{
    sItem = item;
    sSrcAt = sSrcN = 0;
    if (item == ITEM_NONE)
        return;
    if (IS_MOUNT(item)) {
        sSrc[0] = (Source){ SRC_MOUNT, (u16)(item - ITEM_COUNT), 0 };
        sSrcN = 1;
    } else
        sSrcN = (u16)Sources_Of(item, sSrc, SRC_MAX);
}

static void ListOf(bool found)
{
    sFound = found;
    sList.count = found ? sMatchN : sLastN;
    sList.top = sList.sel = 0;
    sTrailN = 0;
    SetItem(sList.count ? RowItem(0) : ITEM_NONE);
}

static void Remember(void)              // the picked one was looked for
{
    if (sItem == ITEM_NONE || !sFound)
        return;
    int at = 0;
    while (at < sLastN && sLast[at] != sItem)
        at++;
    if (at == sLastN)
        at = sLastN < LAST_MAX ? sLastN++ : LAST_MAX - 1;
    for (; at > 0; at--)
        sLast[at] = sLast[at - 1];
    sLast[0] = sItem;
}

static void Glass(int x, int y, u8 col) // a magnifying glass
{
    Text_Ring(x + 4, y + 4, 4, col);
    Text_Ring(x + 4, y + 4, 3, col);
    for (int k = 0; k < 4; k++)
        Text_FillRect(x + 7 + k, y + 7 + k, 2, 2, col);
}

static u8 Ink(u8 c) { return c == TC_WHITE ? PC_INK : c == TC_BLUE ? TC_RARE : c == TC_GOLD ? PC_WAX : c; }     // light words, on paper

#define SRC_ROWS 3
#define SRC_H    18
static void DrawItem(void)
{
    char b[48], what[48], where[56], note[24];
    const int x = LEAF_X, w = LEAF_W + 2;
    Text_FillRect(x, LEAF_Y, 38, 1, PC_WOOD);           // its frame, the page's paper in it
    Text_FillRect(x, LEAF_Y + 37, 38, 1, PC_WOOD);
    Text_FillRect(x, LEAF_Y, 1, 38, PC_WOOD);
    Text_FillRect(x + 37, LEAF_Y, 1, 38, PC_WOOD);
    int y = LEAF_Y + Book_Title(x + 43, LEAF_Y, w - 43, Name(sItem), PC_INK) + 1;
    if (IS_MOUNT(sItem)) {
        Glass(x + 13, LEAF_Y + 13, PC_FOLD);
        Part_Small(x + 43, y, Mount_Owned(sItem - ITEM_COUNT) ? "Yours" : "Mount", Mount_Owned(sItem - ITEM_COUNT) ? TC_GREEN : TC_MUTED);
    } else {
        SubGfx_SetCellFit(0, sItem, x + 19, LEAF_Y + 19, 32);
        Hot_Add(x, LEAF_Y, 38, 38, BK_ITEM, sItem);
        Text_SetSmall(true);
        int have = (int)Inv_Count(sItem);
        if (have) {
            snprintf(b, sizeof b, "In your bag %d", have);
            Text_DrawEllipsis(x + 43, y, w - 43, b, TC_GREEN);
        } else if (Collect_Has(sItem))
            Text_Draw(x + 43, y, "Found before", TC_GREEN);
        Text_SetSmall(false);
    }
    int pages = (sSrcN + SRC_ROWS - 1) / SRC_ROWS;
    snprintf(b, sizeof b, "%u source%s", sSrcN, sSrcN == 1 ? "" : "s");
    Part_Small(x, 106, sSrcN ? b : "No known source", TC_MUTED);
    Hot_Leaves(x + w - 41, 104, sSrcAt / SRC_ROWS, pages, F_SRCLEAF);
    for (int r = 0; r < SRC_ROWS && sSrcAt + r < sSrcN; r++) {
        const Source *s = &sSrc[sSrcAt + r];
        int ry = 115 + r * SRC_H;
        Source_Text(s, what, sizeof what, where, sizeof where, note, sizeof note);
        Text_FillRect(x, ry - 1, w, 1, PC_FOLD);
        Text_SetSmall(true);
        int nw = note[0] ? Text_Width(note) + 4 : 0;
        Text_DrawEllipsis(x + 1, ry + 1, w - 2 - nw, what, Ink(Source_Ink(s, sItem)));
        if (note[0])
            Text_DrawRight(x + w - 1, ry + 1, note, TC_MUTED);
        Text_DrawEllipsis(x + 1, ry + 9, w - 2, where, Source_Level(s) >= 0 ? TC_RARE : TC_MUTED);
        Text_SetSmall(false);
        if (Source_Follow(s) != ITEM_NONE || Source_Level(s) >= 0)
            Hot_Add(x, ry, w, SRC_H - 2, F_SRC, sSrcAt + r);
    }
}

void UiFind_Draw(void)
{
    char b[32];
    if (sTyping) {
        int n = Search(false);
        snprintf(b, sizeof b, n > 999 ? "Find" : "Find %d", n);    // (four digits ran over the key; the list says how many)
        sKeys.done = b;
        sKeys.doneOff = !n;
        UiKeys_Draw(&sKeys, KEYS_Y);
        sKeys.done = NULL;
        return;
    }
    Text_FillRect(LIST_X + 1, 63, LIST_W - 2, 16, PC_WOOD);
    Text_FillRect(LIST_X + 2, 64, LIST_W - 4, 14, TC_WHITE);
    Text_FillRect(LIST_X + 2, 64, LIST_W - 4, 1, PC_FOLD);
    Glass(LIST_X + 5, 65, PC_WOOD);
    Text_DrawEllipsis(LIST_X + 20, 65, LIST_W - 24, sFound ? sQuery : "Find an item", sFound ? PC_INK : TC_MUTED);
    Hot_Add(LIST_X + 1, 63, LIST_W - 2, 16, F_FIELD, 0);
    if (!sList.count)
        return;
    snprintf(b, sizeof b, "%u found", sTotal);
    Part_Small(LIST_X + 2, 82, sFound ? b : "Looked for last", TC_MUTED);
    Hot_Leaves(LIST_X + LIST_W - 40, 80, (sList.top + sList.rows - 1) / sList.rows, (sList.count + sList.rows - 1) / sList.rows, BK_LEAF);
    for (int r = 0; r < sList.rows && sList.top + r < sList.count; r++) {
        int i = sList.top + r, y = UiScroll_RowY(&sList, r);
        u16 it = RowItem(i);
        if (i == sList.sel)
            Part_Line(LIST_X, y, LIST_W, sList.rowH, true);
        if (!IS_MOUNT(it))
            SubGfx_SetCell((u8)(ICON_CELL + r), it, LIST_X + 4, y - 1, false);
        Text_SetSmall(true);
        Text_DrawEllipsis(LIST_X + 23, y + 4, LIST_W - 26, Name(it), IS_MOUNT(it) ? TC_RARE : Collect_Has(it) ? TC_GREEN : PC_INK);
        Text_SetSmall(false);
        Hot_Add(LIST_X, y, LIST_W, sList.rowH - 1, BK_ROW, i);
    }
    if (sItem != ITEM_NONE)
        DrawItem();
}

// ------------------------------------------------------------------ page hooks

void UiFind_Open(void)
{
    if (sOpen)
        return;
    sOpen = true;
    sTyping = false;
    ListOf(false);
}

void UiFind_Close(void)
{
    if (sOpen)
        Remember();
    sOpen = sTyping = sFound = false;
    sItem = ITEM_NONE;
}

bool UiFind_Typing(void) { return sTyping; }
UiScroll *UiFind_List(void) { return &sList; }

void UiFind_Picked(void)
{
    Remember();
    sTrailN = 0;
    SetItem(RowItem(sList.sel));
}

void UiFind_Type(const UiTouch *t)
{
    int r = t->down ? UiKeys_Touch(&sKeys, KEYS_Y, t->x, t->y) : UiKeys_Nav(&sKeys, gUiNav);
    if (r == UIKEYS_TYPED)
        UiFind_Draw();
    if (r != UIKEYS_DONE)
        return;
    sTotal = (u16)Search(true);
    if (sMatchN) {
        sTyping = false;
        ListOf(true);
    } else if (gUiNav & KEY_B)          // (B with nothing found: the keys go)
        sTyping = false;
}

bool UiFind_Act(const UiHot *h)
{
    switch (h->kind) {
    case F_FIELD:
        Remember();
        if (!sFound)
            sQuery[0] = 0;
        UiKeys_Open(&sKeys, sQuery, sizeof sQuery - 1, "Find an item");
        sKeys.paper = true;
        sTyping = true;
        return true;
    case F_SRCLEAF: {
        int at = sSrcAt + h->arg * SRC_ROWS, pages = (sSrcN + SRC_ROWS - 1) / SRC_ROWS;
        sSrcAt = (u16)(at < 0 ? (pages - 1) * SRC_ROWS : at >= sSrcN ? 0 : at);
        return true;
    }
    case F_SRC: {
        const Source *s = &sSrc[h->arg];
        u16 to = Source_Follow(s);
        if (to != ITEM_NONE) {          // a recipe book, a seed: where that comes from
            if (sTrailN < TRAIL_MAX)
                sTrail[sTrailN++] = sItem;
            SetItem(to);
            return true;
        }
        if (Source_Level(s) >= 0)
            UiWorldMap_OpenAt(Source_Level(s));
        return false;
    }
    }
    return false;
}

bool UiFind_Back(void)
{
    if (sTrailN) {
        SetItem(sTrail[--sTrailN]);
        return true;
    }
    if (sFound || sTyping) {            // to the last ones looked for
        Remember();
        sTyping = false;
        ListOf(false);
        return true;
    }
    return false;
}
