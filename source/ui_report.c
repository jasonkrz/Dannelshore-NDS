// Report a bug (docs/BUG_REPORT.md; the pictures: tools/report_art.py): the watch-house. What it is about (six
// cubbies, the picture on the cork board), which item, the words on a sheet, everything in the packet with its size, the
// packet on its way, its number on a stub, and the shelf of those that wait. The report itself: report.c.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "asset.h"
#include "inventory.h"
#include "player.h"
#include "patch.h"
#include "report.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "wardrobe.h"

enum { V_KIND, V_ITEM, V_WORDS, V_LIST, V_SEND, V_STUB, V_SHELF };
enum { H_BACK, H_KIND, H_NEXT, H_SHELF, H_TAB, H_PICK, H_PAGE, H_KEY, H_SEND, H_WORDS, H_SIDE, H_DROP, H_ALL };
#define BAR_Y  174
#define ICONS  "ui/bd_report_icons.bin"
#define ICON_SIZE 544
#define PICKS  8
static const char *const kBd[] = { "report_wall", "report_tray", "report_words", "report_list", "report_send", "report_stub", "report_shelf" };

static u8 sView, sKind = RKINDS;
static char sWords[REP_WORDS + 1];              // kept until a report has them (another page and back)
static RepItem sItem = { RITEM_NONE, 0, ITEM_NONE };
static u8 sTab, sPage, sPages;
static RepItem sPick[PICKS];
static u8 sPicks;
static bool sLower, sNoCard, sAll;
static bool sSide[2];                           // the top and bottom pictures are in it
static s8 sPacked;                              // 0 at it, 1 done, -1 not
static u8 sNums;                                // numbers got this time
static char sNum[REP_WAITING][12];
static char sLine[64];                          // why it waits
static u32 sShown, sTick;
static const char *sBd;
static u8 *sArt;                                // the six pictures (3 KB)
static bool sFromKind;                          // the shelf was opened from the first page
static void Go(int view);

// ------------------------------------------------------------------ parts of the pictures

static void KindIcon(u8 cell, int kind, int x, int y)
{
    if (!sArt)
        sArt = Asset_Load(ICONS, NULL);
    SubGfx_SetCellArt(cell, sArt ? sArt + kind * ICON_SIZE : NULL, x, y);
}

static bool Photo(int k, int screen, int x, int y, int w, int h, bool dim)
{
    u16 *px = malloc(REP_THUMB_W * REP_THUMB_H * 2);
    bool ok = px && Report_Thumb(screen, px);
    if (ok && dim)
        for (int i = 0; i < REP_THUMB_W * REP_THUMB_H; i++) {      // switched off: grey, half gone into the wood
            u16 q = px[i];
            int l = ((q & 31) * 3 + (q >> 5 & 31) * 6 + (q >> 10 & 31)) / 10;
            px[i] = RGB15(5 + l / 3, 3 + l / 3, 2 + l / 3);
        }
    ok = SubGfx_Photo(k, ok ? px : NULL, REP_THUMB_W, REP_THUMB_H, x, y, w, h);
    free(px);
    return ok;
}

static void Clear(void)                         // every sprite this page shows
{
    for (u8 c = 0; c < PICKS + 1; c++)
        SubGfx_HideCell(c);
    SubGfx_Photo(0, NULL, 0, 0, 0, 0, 0, 0);
    SubGfx_Photo(1, NULL, 0, 0, 0, 0, 0, 0);
}

static void Title(const char *s, const char *right)
{
    Text_Draw(6, 44, s, TC_GOLD);
    if (right)
        Part_SmallR(250, 48, right, PC_FOLD);
}

static void Kb(char *b, int n, u32 bytes)
{
    if (bytes)
        snprintf(b, (size_t)n, "%lu KB", (unsigned long)((bytes + 1023) / 1024));
    else
        b[0] = 0;
}

static void Stamp(char *b, int n, u32 when)     // "27 Dec, 21:52"
{
    static const char *const kMon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    time_t t = (time_t)when;
    struct tm *lt = localtime(&t);
    snprintf(b, (size_t)n, "%d %s, %02d:%02d", lt ? lt->tm_mday : 0, lt ? kMon[lt->tm_mon % 12] : "", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0);
}

// ------------------------------------------------------------------ what it is about

static void DrawKind(bool fresh)
{
    char b[32];
    int n = Report_Waiting();
    Title("Report a bug", NULL);
    if (n) {
        snprintf(b, sizeof b, Report_HasServer() ? "%d waiting to send" : "%d saved", n);
        Hot_Small(170, 44, 80, b, true, 0, H_SHELF, 0);
    }
    for (int i = 0; i < RKINDS; i++) {
        int x = 7 + i % 3 * 51, y = 68 + i / 3 * 48;
        bool on = i == sKind;
        if (fresh)
            KindIcon((u8)i, i, x + 8, y + 1);
        Part_Plate(x, y + 34, 47, 11, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_SetFlat(on);
        Part_SmallC(x + 24, y + 37, gRepKind[i], on ? PC_INK : TC_WHITE);
        Text_SetFlat(false);
        if (on) {
            Text_FillRect(x - 1, y - 1, 49, 1, TC_GOLD);
            Text_FillRect(x - 1, y, 1, 34, TC_GOLD);
            Text_FillRect(x + 47, y, 1, 34, TC_GOLD);
        }
        Hot_Add(x, y, 47, 45, H_KIND, i);
    }
    static bool shot;
    if (fresh)
        shot = Photo(0, 0, 177, 80, 64, 48, false);
    Text_SetFlat(true);
    if (shot) {
        char at[12];
        Report_TakenAt(at, sizeof at);
        snprintf(b, sizeof b, "Taken %s", at);
        Part_SmallC(209, 131, b, PC_INK);
    } else
        Part_SmallC(209, 101, Patch_Root()[0] ? "No picture" : "No SD card", PC_FOLD);
    Part_SmallC(209, 146, "New picture:", PC_INK);
    Part_SmallC(209, 153, "L + R + Start", PC_INK);
    Text_SetFlat(false);
    Hot_Button(4, BAR_Y, 62, "Next", sKind < RKINDS && !sNoCard, 0, H_NEXT, 0);
}

// ------------------------------------------------------------------ which item

static const ItemEnh *EnhOf(const RepItem *r)
{
    return r->where == RITEM_WORN ? &gPlayer.equipEnh[r->slot] : r->where == RITEM_BAG ? &gInv.enh[r->slot]
           : r->where == RITEM_WARDROBE ? Wardrobe_Enh(r->item) : NULL;
}

static bool Same(const RepItem *a, const RepItem *b) { return a->where == b->where && a->slot == b->slot && a->item == b->item; }

static void Offer(int *n, RepItem r)            // the n-th thing of the tab: shown if it is on this page
{
    if (*n / PICKS == sPage)
        sPick[*n % PICKS] = r;
    ++*n;
}

static int sKeptN;
static void OfferKept(u16 item)
{
    if (Wardrobe_Storable(item))
        Offer(&sKeptN, (RepItem){ RITEM_WARDROBE, 0, item });
}

static void Picks(void)
{
    int n = 0;
    if (sTab == 0) {
        for (u8 s = 0; s < SLOT_COUNT; s++) {
            if (gPlayer.equip[s] < ITEM_COUNT)
                Offer(&n, (RepItem){ RITEM_WORN, s, gPlayer.equip[s] });
            if (gPlayer.cosmetic[s] < ITEM_COUNT)
                Offer(&n, (RepItem){ RITEM_LOOK, s, gPlayer.cosmetic[s] });
        }
    } else if (sTab == 1) {
        for (u8 s = 0; s < gInv.capacity[ITYPE_EQUIP]; s++)
            if (gInv.slot[ITYPE_EQUIP][s].item < ITEM_COUNT)
                Offer(&n, (RepItem){ RITEM_BAG, s, gInv.slot[ITYPE_EQUIP][s].item });
    } else {
        sKeptN = 0;
        Wardrobe_Each(OfferKept);
        n = sKeptN;
    }
    sPages = (u8)((n + PICKS - 1) / PICKS);
    if (sPages && sPage >= sPages) {
        sPage = (u8)(sPages - 1);
        Picks();
        return;
    }
    int left = n - sPage * PICKS;
    sPicks = (u8)(left < 0 ? 0 : left > PICKS ? PICKS : left);
}

static void ItemLine(int *y, const char *a, const char *b)
{
    if (*y > 145)
        return;
    Part_Small(151, *y, a, PC_FOLD);
    Part_SmallR(247, *y, b, PC_INK);
    *y += 9;
}

static void DrawItem(bool fresh)
{
    static const char *const kT[3] = { "Worn", "Bag", "Wardrobe" };
    static const u8 kX[3] = { 5, 48, 85 }, kW[3] = { 40, 34, 55 };
    static const char *const kWhere[] = { "Worn", "Look", "Bag", "Wardrobe" };
    Title("Which item", NULL);
    if (fresh)
        Picks();
    for (int i = 0; i < 3; i++) {
        bool on = i == sTab;
        Part_Plate(kX[i], 63, kW[i], 13, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_SetFlat(on);
        Part_SmallC(kX[i] + kW[i] / 2, 67, kT[i], on ? PC_INK : TC_WHITE);
        Text_SetFlat(false);
        Hot_Add(kX[i], 63, kW[i], 13, H_TAB, i);
    }
    for (int i = 0; i < PICKS; i++) {
        int x = 22 + i % 4 * 33, y = 99 + i / 4 * 35;
        if (i >= sPicks) {
            SubGfx_HideCell((u8)i);
            continue;
        }
        if (fresh)
            SubGfx_SetCellFit((u8)i, sPick[i].item, x, y, 28);
        if (Same(&sPick[i], &sItem)) {
            Text_Ring(x, y, 15, TC_GOLD);
            Text_Ring(x, y, 14, PC_BRASS);
        }
        Hot_Add(x - 15, y - 15, 31, 31, H_PICK, i);
    }
    if (!sPicks)
        Part_SmallC(72, 114, sTab == 2 ? "Nothing in the Wardrobe" : "Nothing here", PC_FOLD);
    Hot_Leaves(52, 153, sPage, sPages, H_PAGE);
    bool on = sItem.item < ITEM_COUNT;
    if (on) {
        const ItemData *d = &gItems[sItem.item];
        const ItemEnh *e = EnhOf(&sItem);
        char b[40];
        int y = 109;
        SubGfx_SetCellFit(PICKS, sItem.item, 168, 84, 32);
        Text_SetFlat(true);
        bool wide = false;                      // a word wider than the column: the small font, not a cut word
        for (const char *p = d->name, *q; *p; p = *q ? q + 1 : q) {
            char w[24];
            for (q = p; *q && *q != ' '; q++) ;
            snprintf(w, sizeof w, "%.*s", (int)(q - p), p);
            wide |= Text_Width(w) > 60;
        }
        Text_SetSmall(wide);
        Text_DrawWrappedN(190, 65, 60, d->name, Part_Rarity(d->rarity, true), 3);
        Text_SetSmall(false);
        Text_FillRect(150, 105, 98, 1, PC_FOLD);
        snprintf(b, sizeof b, "Lv %u", d->reqLevel);
        ItemLine(&y, d->slot < SLOT_COUNT ? gSlotInfo[d->slot].name : "", b);
        if (e && e->ok) {
            snprintf(b, sizeof b, "+%u", e->ok);
            ItemLine(&y, "Scrolls", b);
        }
        for (int k = 0; e && k < ENH_BONUS; k++)
            if (e->bv[k]) {
                char t[8];
                Enh_BonusLabel(e, k, b, sizeof b);
                snprintf(t, sizeof t, "T%d", Enh_Tier(e, k));
                ItemLine(&y, b, t);
            }
        if (sItem.where == RITEM_WORN)
            ItemLine(&y, "Look", gPlayer.cosmetic[sItem.slot] < ITEM_COUNT ? "Another" : "Own");
        Part_Small(151, 155, kWhere[sItem.where & 3], TC_GREEN);
        Text_SetFlat(false);
    } else {
        SubGfx_HideCell(PICKS);
        Text_SetFlat(true);
        Part_Small(151, 109, "No item chosen", PC_FOLD);
        Text_SetFlat(false);
    }
    Hot_Button(4, BAR_Y, 62, "Next", on, 0, H_NEXT, 0);
}

// ------------------------------------------------------------------ the words

static const char kKeys[] = "abcdefghijk" "lmnopqrstuv" "wxyz.,!?'-:" "0123456789&";
#define KEY_CASE  44
#define KEY_SPACE 45
#define KEY_DEL   46

static void DrawText3(void)                     // the sheet's three lines, wrapped as they will be read
{
    char b[24], line[REP_WORDS + 2];
    Text_FillRect(4, 44, 246, 47, TC_CLEAR);
    Text_SetFlat(true);
    Part_Small(8, 47, gRepKind[sKind], PC_WAX);
    snprintf(b, sizeof b, "%u/%u", (unsigned)strlen(sWords), REP_WORDS);
    Part_SmallR(247, 47, b, PC_FOLD);
    snprintf(line, sizeof line, "%s_", sWords);
    const char *p = line, *q = line;
    int rows = 0;
    while (*q && rows < 40) {                   // the last three lines
        q = Text_WrapSkip(q, 238, 1);
        rows++;
    }
    if (rows > 3)
        p = Text_WrapSkip(line, 238, rows - 3);
    for (int i = 0; i < 3 && *p; i++)
        p = Text_DrawLines(9, 55 + i * 12, 238, p, PC_INK, 1);
    Text_SetFlat(false);
}

static void DrawKeys(void)
{
    static const char *const kFn[3] = { "aA", "Space", "Del" };
    static const u8 kX[3] = { 8, 50, 114 }, kW[3] = { 40, 62, 38 };
    for (int i = 0; i < 44; i++) {
        int x = 18 + i % 11 * 20, y = 94 + i / 11 * 18;
        char c[2] = { kKeys[i], 0 };
        if (!sLower && c[0] >= 'a' && c[0] <= 'z')
            c[0] -= 32;
        Part_Plate(x, y, 18, 15, PC_WOOD, PC_BRASS);
        Text_DrawCentered(x + 9, y + 1, c, TC_WHITE);
        Hot_Add(x, y, 18, 15, H_KEY, i);
    }
    for (int i = 0; i < 3; i++) {
        Part_Plate(kX[i], 170, kW[i], 15, PC_WOOD, PC_BRASS);
        Text_DrawCentered(kX[i] + kW[i] / 2, 171, kFn[i], TC_WHITE);
        Hot_Add(kX[i], 170, kW[i], 15, H_KEY, KEY_CASE + i);
    }
    Hot_Button(155, 170, 40, "Back", true, TC_RED, H_BACK, 0);
    Hot_Button(206, 170, 40, "Next", sWords[0] != 0, 0, H_NEXT, 0);
}

static bool Key(int k)                          // true: the keys look different now
{
    size_t n = strlen(sWords);
    bool was = sLower, had = n != 0;
    if (k == KEY_CASE)
        sLower = !sLower;
    else if (k == KEY_DEL) {
        if (n)
            sWords[n - 1] = 0;
        if (n <= 1)
            sLower = false;
    } else if (n < REP_WORDS && (k != KEY_SPACE || (n && sWords[n - 1] != ' '))) {
        char c = k == KEY_SPACE ? ' ' : kKeys[k];
        if (c >= 'a' && c <= 'z')
            c = sLower ? c : (char)(c - 32);
        sWords[n] = c;
        sWords[n + 1] = 0;
        sLower = !(n && (sWords[n - 1] == '.' || sWords[n - 1] == '!' || sWords[n - 1] == '?') && c == ' ');
    }
    return was != sLower || had != (sWords[0] != 0);
}

// ------------------------------------------------------------------ everything in it

static u32 Bytes(void)
{
    u32 n = 200;
    for (int p = 0; p < RPART_COUNT; p++)
        if (!(((p == RPART_TOP || p == RPART_PHOTO) && !sSide[0]) || (p == RPART_BOTTOM && !sSide[1]) || (p == RPART_CAP && !sSide[0] && !sSide[1])))
            n += Report_PartBytes(p);
    return n;
}

static void DrawList(bool fresh)
{
    static const char *const kName[7] = { "Your words", "Pictures", "This hero's save", "Map, monsters, state", "Songs and sounds", "Game file checks",
                                          "The game's log" };
    static const char *const kSide[2] = { "Top", "Bottom" };
    char b[32];
    Kb(b, sizeof b, sPacked > 0 ? Bytes() : 0);
    Title("Your report", sPacked > 0 ? b : NULL);
    Text_SetFlat(true);
    for (int i = 0; i < 7; i++) {
        u32 n = i == 1 ? (sSide[0] ? Report_PartBytes(RPART_TOP) + Report_PartBytes(RPART_PHOTO) : 0) + (sSide[1] ? Report_PartBytes(RPART_BOTTOM) : 0)
              : i == 2 ? Report_PartBytes(RPART_SAVE) : i == 3 ? Report_PartBytes(RPART_STATE) : i == 4 ? Report_PartBytes(RPART_SOUND)
              : i == 5 ? Report_PartBytes(RPART_FILES) : i == 6 ? Report_PartBytes(RPART_LOG) : 0;
        Part_Small(9, 68 + i * 10, kName[i], PC_INK);
        if (i == 0)
            snprintf(b, sizeof b, "%u character%s", (unsigned)strlen(sWords), strlen(sWords) == 1 ? "" : "s");
        else if (i == 1 && !sSide[0] && !sSide[1])
            snprintf(b, sizeof b, "None");
        else if (n)
            Kb(b, sizeof b, n);
        else
            snprintf(b, sizeof b, "%s", sPacked ? "-" : "...");
        Part_SmallR(153, 68 + i * 10, b, PC_FOLD);
    }
    Part_Small(9, 143, "Never sent: Wi-Fi settings, the", PC_WAX);
    Part_Small(9, 151, "console's name, other heroes' saves", PC_WAX);
    Text_SetFlat(false);
    for (int i = 0; i < 2; i++) {
        bool have = i ? Report_HasBottom() : Report_HasTop();
        int y = 66 + i * 50;
        if (fresh)
            have = have && Photo(i, i, 169, y + 3, 50, 38, !sSide[i]);
        Part_SmallC(238, y + 12, kSide[i], TC_WHITE);
        if (have) {
            Part_Plate(226, y + 21, 24, 14, sSide[i] ? PC_BRASS : PC_WOOD, sSide[i] ? TC_GOLD : PC_BRASS);
            Text_DrawCentered(238, y + 22, sSide[i] ? "On" : "Off", sSide[i] ? TC_WHITE : PC_FOLD);
            Hot_Add(166, y, 84, 44, H_SIDE, i);
        } else
            Part_SmallC(194, y + 19, "Not taken", PC_FOLD);
    }
    Hot_Button(4, BAR_Y, 62, Report_HasServer() ? "Send" : "Save", sPacked > 0, 0, H_SEND, 0);
    Hot_Button(69, BAR_Y, 62, "Words", true, 0, H_WORDS, 0);
}

// ------------------------------------------------------------------ on its way, sent, waiting

static void DrawSend(void)
{
    u32 done, all;
    char b[40];
    Report_SendProgress(&done, &all);
    if (sAll && Report_Waiting() + sNums > 1)
        snprintf(b, sizeof b, "Report %d of %d", sNums + 1, Report_Waiting() + sNums);
    Title("Sending", sAll && Report_Waiting() + sNums > 1 ? b : NULL);
    Text_FillRect(40, 142, 177, 20, TC_CLEAR);
    if (all) {
        int w = (int)(173 * (done / 256) / (all / 256 + 1));
        Text_FillRect(42, 144, w, 4, PC_BRASS);
        Text_FillRect(42, 144, w, 1, TC_GOLD);
    }
    snprintf(b, sizeof b, "%lu of %lu KB", (unsigned long)(done / 1024), (unsigned long)((all + 1023) / 1024));
    Part_SmallC(128, 154, b, TC_WHITE);
    sShown = done;
}

static void Spaced(char *o, const char *n)      // "7KQ2MD" -> "7KQ 2MD"
{
    size_t k = strlen(n) / 2;
    snprintf(o, 16, "%.*s %s", (int)k, n, n + k);
}

static RepHead sSent;                           // what the stub says of it
static void DrawStub(void)
{
    char b[64], n[16];
    if (!sNums)
        return;
    Text_SetFlat(true);
    snprintf(b, sizeof b, sNums > 1 ? "%d reports sent" : "Report sent", sNums);
    Text_DrawCentered(128, 75, b, TC_GREEN);
    if (sNums == 1) {
        Spaced(n, sNum[0]);
        Part_Big(128, 90, n, PC_INK);
        snprintf(b, sizeof b, "%s, %s", gRepKind[sSent.kind % RKINDS], sSent.map);
        Part_SmallC(128, 122, b, PC_FOLD);
        Stamp(b, sizeof b, sSent.when);
        Part_SmallC(128, 131, b, PC_FOLD);
    } else
        for (int i = 0; i < sNums; i++) {
            Spaced(n, sNum[i]);
            Text_DrawCentered(128, 92 + i * 14, n, PC_INK);
        }
    Text_SetFlat(false);
}

static void DrawShelf(bool fresh)
{
    RepHead h;
    char b[48], k[16];
    int n = Report_Waiting();
    snprintf(b, sizeof b, "%d of %d", n, REP_WAITING);
    Title(Report_HasServer() ? "Waiting to send" : "Saved reports", b);
    if (sLine[0])
        Part_SmallC(128, 65, sLine, TC_WHITE);
    for (int i = 0; i < REP_WAITING; i++) {
        int y = 80 + i * 30;
        if (!Report_Get(i, &h)) {
            SubGfx_HideCell((u8)i);
            continue;
        }
        if (fresh)
            KindIcon((u8)i, h.kind % RKINDS, 10, y - 5);
        Text_FillRect(44, y, 178, 21, PC_PAPER);
        Part_Grain(44, y, 178, 21, false);
        Text_FillRect(44, y + 21, 178, 1, PC_DARK);
        Text_SetFlat(true);
        Text_Draw(48, y, gRepKind[h.kind % RKINDS], PC_INK);
        Stamp(b, sizeof b, h.when);
        Kb(k, sizeof k, h.bytes);
        Part_SmallR(218, y + 4, b, PC_FOLD);
        Part_SmallR(218, y + 13, k, PC_FOLD);
        h.words[34] = 0;
        Part_Small(48, y + 13, h.words, PC_FOLD);
        Text_SetFlat(false);
        if (UiSure_On(0xB0600 + (u32)i))
            Hot_Small(222, y + 3, 28, "Sure?", true, TC_RED, H_DROP, i);
        else {
            Part_Plate(228, y + 3, 16, 14, PC_WOOD, TC_RED);
            Text_DrawCentered(236, y + 4, "x", TC_WHITE);
            Hot_Add(228, y + 3, 16, 14, H_DROP, i);
        }
    }
    if (n && Report_HasServer())
        Hot_Button(4, BAR_Y, 62, "Send all", true, 0, H_ALL, 0);
}

// ------------------------------------------------------------------ the page

static void Draw(bool fresh)
{
    Hot_Begin();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    if (sBd != kBd[sView]) {
        Clear();
        Part_Swap();
        Ui_Backdrop(kBd[sView]);
        sBd = kBd[sView];
        fresh = true;
    }
    switch (sView) {
    case V_KIND:  DrawKind(fresh); break;
    case V_ITEM:  DrawItem(fresh); break;
    case V_WORDS: DrawText3(); DrawKeys(); break;
    case V_LIST:  DrawList(fresh); break;
    case V_SEND:  DrawSend(); break;
    case V_STUB:  DrawStub(); break;
    case V_SHELF: DrawShelf(fresh); break;
    }
    if (sView != V_WORDS)
        Hot_Button(UI_BACKP_X, BAR_Y, UI_BACKP_W, sView == V_SEND ? "Stop" : sView == V_STUB ? "Done" : "Back", true,
                   sView == V_STUB ? 0 : TC_RED, H_BACK, 0);
    Focus_Draw();
}

static void Go(int view)
{
    sView = (u8)view;
    sTick = 0;
    UiSure_Clear();
    Focus_Reset();
    if (view == V_LIST && sPacked <= 0) {
        sPacked = 0;
        if (!Report_PackStart())
            sPacked = -1;
    }
    Draw(true);
}

static void StartSend(void)                     // the first on the shelf
{
    Report_Get(0, &sSent);
    if (Report_SendStart(0)) {
        Go(V_SEND);
        return;
    }
    snprintf(sLine, sizeof sLine, "%s", Report_SendLine());
    Go(V_SHELF);
}

static void Open(void)
{
    SubGfx_Acquire();
    SubGfx_UseBig();
    Ui_PagePanel();
    Part_Swap();
    Text_SetPostLook();
    sBd = NULL;
    sView = V_KIND;
    sPacked = -1;
    sNoCard = false;
    sAll = sFromKind = false;
    sNums = 0;
    sLine[0] = 0;
    if (!Report_Fresh()) {                      // no L + R + Start: the world as it stands, Options has the bottom screen
        sNoCard = !Report_Take(false);
        if (sNoCard && Patch_Root()[0])
            Ui_ToastNow("Couldn't write to the SD card", TC_RED);
    }
    sSide[0] = Report_HasTop();
    sSide[1] = Report_HasBottom();
    Focus_Reset();
    Draw(true);
}

static void Close(void)
{
    Report_SendStop();
    Report_PackStop();
    Clear();
    free(sArt);
    sArt = NULL;
    Text_SetShop(false);
    SubGfx_Release();
}

static bool Back(void)
{
    switch (sView) {
    case V_ITEM:  Go(V_KIND); return true;
    case V_WORDS: Go(sKind == RKIND_ITEM ? V_ITEM : V_KIND); return true;
    case V_LIST:  Report_PackStop(); if (!sPacked) sPacked = -1; Go(V_WORDS); return true;
    case V_SEND:
        Report_SendStop();
        snprintf(sLine, sizeof sLine, "Stopped. Saved on the SD card.");
        Go(V_SHELF);
        return true;
    case V_SHELF:
        if (!sFromKind)
            return false;
        Go(V_KIND);
        return true;
    default: return false;
    }
}

static void SaveIt(void)
{
    sFromKind = false;
    int n = Report_Waiting();
    if (n == REP_WAITING) {
        snprintf(sLine, sizeof sLine, "%d reports are kept at a time.", REP_WAITING);
        sPacked = -1;
        sFromKind = true;
        Go(V_SHELF);
        return;
    }
    n = Report_Save(sKind, sWords, &sItem, sSide[0], sSide[1]);
    if (n < 0) {
        Ui_Toast("Couldn't write to the SD card", TC_RED);
        return;
    }
    sWords[0] = 0;
    sLower = false;
    sKind = RKINDS;
    sItem.item = ITEM_NONE;
    sNums = 0;
    if (Report_HasServer()) {
        sAll = true;                            // (those that waited go with it)
        StartSend();
    } else {
        snprintf(sLine, sizeof sLine, "Saved on the SD card.");
        Go(V_SHELF);
    }
}

static void Press(const UiHot *h)
{
    switch (h->kind) {
    case H_BACK:
        Sfx_Play(SND_MENU_CLOSE);
        if (!Back())
            Ui_Back();
        return;
    case H_KIND:
        Sfx_Play(SND_CURSOR);
        sKind = (u8)h->arg;
        Draw(false);
        return;
    case H_NEXT:
        if (sView == V_KIND ? sKind == RKINDS || sNoCard : sView == V_ITEM ? sItem.item >= ITEM_COUNT : !sWords[0])
            return;
        Sfx_Play(SND_CONFIRM);
        Go(sView == V_KIND ? (sKind == RKIND_ITEM ? V_ITEM : V_WORDS) : sView == V_ITEM ? V_WORDS : V_LIST);
        return;
    case H_SHELF:
        Sfx_Play(SND_CONFIRM);
        sLine[0] = 0;
        sFromKind = true;
        Go(V_SHELF);
        return;
    case H_TAB:
        if (h->arg == sTab)
            return;
        sTab = (u8)h->arg;
        sPage = 0;
        break;
    case H_PAGE:
        if ((int)sPage + h->arg < 0 || sPage + h->arg >= sPages)
            return;
        sPage = (u8)(sPage + h->arg);
        break;
    case H_PICK:
        sItem = sPick[h->arg];
        Sfx_Play(SND_CURSOR);
        Draw(false);
        return;
    case H_KEY:
        Sfx_Play(SND_CURSOR);
        if (Key(h->arg))
            Draw(false);
        else {
            DrawText3();
            Focus_Draw();
        }
        return;
    case H_SIDE:
        sSide[h->arg] = !sSide[h->arg];
        break;
    case H_WORDS:
        Sfx_Play(SND_CURSOR);
        Back();
        return;
    case H_SEND:
        if (sPacked <= 0)
            return;
        Sfx_Play(SND_CONFIRM);
        SaveIt();
        return;
    case H_ALL:
        Sfx_Play(SND_CONFIRM);
        sAll = true;
        sNums = 0;
        StartSend();
        return;
    case H_DROP:
        Sfx_Play(SND_CURSOR);
        if (UiSure_Tap(0xB0600 + (u32)h->arg)) {
            Report_Drop(h->arg);
            sLine[0] = 0;
            Draw(true);
        } else
            Draw(false);
        return;
    }
    Sfx_Play(SND_CURSOR);
    Draw(true);
}

static void Update(const UiTouch *t)
{
    UiTouch press = *t;
    sTick++;
    if (sView == V_LIST && !sPacked) {
        sPacked = (s8)Report_PackTick();
        if (sPacked < 0)
            Ui_Toast("Couldn't write to the SD card", TC_RED);
        if (sPacked || sTick % 20 == 0)
            Draw(false);
    }
    if (sView == V_SEND) {
        u32 done, all;
        int r = Report_SendTick();
        if (r == RSEND_DONE) {
            snprintf(sNum[sNums % REP_WAITING], sizeof sNum[0], "%s", Report_Number());
            if (sNums < REP_WAITING)
                sNums++;
            Sfx_Play(SND_QUEST_DONE);
            if (sAll && Report_Waiting())
                StartSend();
            else
                Go(V_STUB);
            return;
        }
        if (r == RSEND_FAILED) {
            snprintf(sLine, sizeof sLine, "%s. Saved on the SD card.", Report_SendLine());
            Sfx_Play(SND_MENU_CLOSE);
            Go(V_SHELF);
            return;
        }
        Report_SendProgress(&done, &all);
        if (done != sShown)
            DrawSend();
    }
    if (UiSure_Lapsed())
        Draw(false);
    if (gUiNav) {
        int f = Focus_Nav(gUiNav, &press);
        if (f == FOCUS_MOVED) {
            Draw(false);
            return;
        }
        if (f == FOCUS_PRESS)
            t = &press;
    }
    if (!t->down)
        return;
    const UiHot *h = Hot_At(t->x, t->y);
    if (h)
        Press(h);
}

const UiPageDef gPageReport = { Open, Update, Close, Back, false, true };
