// The Armorer's other work (gearpower.h, docs/GEAR_POWERS.md), beside Reforge and on the same counter
// (ui_smithy.h). Three tabs:
//   Break   the bag's gear in pockets, the ones that teach a power still to learn first and marked New; the card shows what a
//           piece teaches and the Ember Dust in it. Rare or better, or worked on: the button asks once more.
//   Powers  worn gear, then the bag's; the card shows the power on the piece. A, or the button, opens the list of all sixty:
//           the known ones can be set, the others name the piece that teaches them.
//   Raise   what a piece would grow to at the hero's level: its stats and item level, now and then.
// Keys: the D-pad walks the pockets (up from the top row: the tabs), A works, B goes back a step.
#include <stdio.h>
#include <string.h>

#include "gearlevel.h"
#include "gearpower.h"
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
#include "ui_slots.h"
#include "ui_smithy.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define PIECE     PPER                      // the piece's big cell (drawn by the drag sprite)
#define TAB_X(i)  (46 + (i) * 69)
#define TAB_W     66
#define TAB_Y     55
// the list
#define LCOLS     3
#define LROWS     5
#define LPER      (LCOLS * LROWS)
#define LX(c)     (4 + (c) * 84)
#define LW        82
#define LY(r)     (76 + (r) * 13)
#define LH        12
#define DET_Y     143
#define DET_W     214
#define LPREV_X   221
#define LNEXT_X   239

typedef struct { u8 worn, idx; } Target;    // worn: idx = EquipSlot, else bag Equip-tab index
enum { T_BREAK, T_POWERS, T_RAISE, TABS };
static const char *const kTab[TABS] = { "Break", "Powers", "Raise" };
static Target sT[SLOT_COUNT + INV_CAP];
static u8 sCount, sSel, sPage, sTab;
static bool sOpened, sOnTabs, sList;        // sList: the powers' list is open for the piece picked
static u8 sPow;                             // the list's power

static u16 TItem(const Target *t) { return t->worn ? gPlayer.equip[t->idx] : gInv.slot[ITYPE_EQUIP][t->idx].item; }
static ItemEnh *TEnh(const Target *t) { return t->worn ? &gPlayer.equipEnh[t->idx] : &gInv.enh[t->idx]; }
static int Pages(void) { return sCount ? (sCount + PPER - 1) / PPER : 1; }

static bool Shown(const Target *t)
{
    u16 item = TItem(t);
    if (item >= ITEM_COUNT || gItems[item].type != ITYPE_EQUIP || !gItems[item].modCount)
        return false;
    return sTab == T_BREAK ? !t->worn && !Pw_WhyNotBreak(t->idx) : sTab == T_POWERS || Gear_RaiseTo(item, TEnh(t)) > 0;
}

static bool New(u16 item) { int p = Pw_Teaches(item); return p >= 0 && !Pw_Known(p); }

static void Build(void)
{
    sCount = 0;
    for (int s = 0; s < SLOT_COUNT; s++) {
        Target t = { 1, (u8)s };
        if (Shown(&t))
            sT[sCount++] = t;
    }
    for (int pass = 0; pass < 2; pass++)    // (Break: the pieces with a power still to learn first)
        for (int i = 0; i < INV_CAP; i++) {
            Target t = { 0, (u8)i };
            if (gInv.slot[ITYPE_EQUIP][i].item < ITEM_COUNT && (sTab == T_BREAK && New(TItem(&t))) == !pass && Shown(&t))
                sT[sCount++] = t;
        }
    if (sSel >= sCount)
        sSel = sCount ? (u8)(sCount - 1) : 0;
    sPage = (u8)(sSel / PPER);
}

static void Small(int x, int y, int w, const char *s, u8 col)
{
    Text_SetSmall(true);
    Text_DrawFit(x, y, w, s, col);
    Text_SetSmall(false);
}

static void DrawStrip(void)
{
    Smithy_Leather(STRIP_Y, BAND1_Y, 60);
    int k = Npc_Keeper(NPC_OPENS_ARMORY);
    Text_Pill(4, 41, 36, 28, TC_CHIP_ON, TC_LEGEND);
    SubGfx_NpcFace(k, 6, 37, true);
    Text_Draw(46, 41, k < 0 ? "the Armorer" : gNpcs[k].name, TC_GOLD);
    for (int i = 0; i < TABS; i++) {
        bool on = i == sTab;
        Text_Pill(TAB_X(i), TAB_Y, TAB_W, 14, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? sOnTabs ? TC_GOLD : EMBER : TC_CHIP_EDGE);
        Text_DrawCentered(TAB_X(i) + TAB_W / 2, TAB_Y + 1, kTab[i], on ? sOnTabs ? TC_GOLD : TC_WHITE : TC_MUTED);
    }
    Smithy_Strap(BAND1_Y);
}

static void DrawPockets(void)
{
    char b[12];
    bool prev = sPage > 0, next = sPage + 1 < Pages();
    Text_Pill(4, 77, 62, 14, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(35, 78, "Gear", TC_GREEN);
    Text_Pill(PG_PREV_X, 77, PG_W, 14, TC_CHIP_OFF, prev ? TC_CHIP_EDGE : TC_CELL);
    Text_DrawCentered(PG_PREV_X + PG_W / 2, 78, "<", prev ? TC_GOLD : TC_MUTED);
    Text_FillRect(PG_PREV_X + PG_W, 77, PG_NEXT_X - PG_PREV_X - PG_W, 14, TC_CELL);
    snprintf(b, sizeof b, "%d/%d", sPage + 1, Pages());
    Text_SetSmall(true);
    Text_DrawCentered((PG_PREV_X + PG_W + PG_NEXT_X) / 2, 81, b, Pages() > 1 ? TC_WHITE : TC_MUTED);
    Text_SetSmall(false);
    Text_Pill(PG_NEXT_X, 77, PG_W, 14, TC_CHIP_OFF, next ? TC_CHIP_EDGE : TC_CELL);
    Text_DrawCentered(PG_NEXT_X + PG_W / 2, 78, ">", next ? TC_GOLD : TC_MUTED);
    for (int c = 0; c < PPER; c++) {
        int x, y, i = sPage * PPER + c;
        Smithy_PocketPos(c, &x, &y);
        Text_FillRect(x - 2, y - 2, PCELL + 4, PCELL + 4, TC_CELL);
        if (i >= sCount) {
            SubGfx_SetWell((u8)c, x, y, 0xFF);
            SubGfx_HideCell((u8)c);
            UiSlot_Mini(x + PCELL / 2, y + PCELL / 2, PCELL / 2, TC_CHIP_EDGE);
            continue;
        }
        const Target *t = &sT[i];
        u16 item = TItem(t);
        UiSlot_Ring(x - 1, y - 1, PCELL + 2, i == sSel ? EMBER : TC_CHIP_EDGE);
        SubGfx_SetWell((u8)c, x, y, gItems[item].rarity);
        SubGfx_SetCellBigEx((u8)c, item, x + 3, y + 3, 2, false);
        bool set = sTab == T_POWERS && Pw_Of(TEnh(t)) >= 0;
        const char *tag = sTab == T_BREAK ? New(item) ? "New" : NULL : set ? "Set" : t->worn ? "Worn" : NULL;
        if (tag) {
            Text_SetSmall(true);
            int w = Text_Width(tag) + 4;
            Text_FillRect(x + (PCELL - w) / 2, y + 23, w, 8, TC_SHADOW);
            Text_DrawCentered(x + PCELL / 2, y + 24, tag, set || sTab == T_BREAK ? TC_GOLD : TC_GREEN);
            Text_SetSmall(false);
        }
    }
}

// a power as a plate: its name, what it does under it
static void PowerPlate(int x, int y, int w, int h, int p, bool on, const char *right, u8 rcol)
{
    char b[48];
    Smithy_Plate(x, y, w, h, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? EMBER : TC_CHIP_EDGE);
    int rw = 0;
    if (right) {
        Text_SetSmall(true);
        rw = Text_Width(right) + 4;
        Text_DrawRight(x + w - 5, y + 4, right, rcol);
        Text_SetSmall(false);
    }
    Text_DrawFit(x + 5, y, w - 10 - rw, gGearPowers[p].name, TC_GOLD);
    Text_SetSmall(true);
    const char *s = gGearPowers[p].line, *more = Text_WrapSkip(s, w - 10, 1);
    if (*more && h > 26) {                                  // (a long one in two rows)
        snprintf(b, sizeof b, "%.*s", (int)(more - s), s);
        Text_DrawFit(x + 5, y + 13, w - 10, b, TC_WHITE);
        s = more;
        y += 8;
    }
    Text_DrawFit(x + 5, y + 13, w - 10, s, TC_WHITE);
    Text_SetSmall(false);
}

static void DrawCard(void)
{
    char b[48];
    Text_Pill(CARD_X, GOODS_Y, CARD_W, 91, TC_CELL, TC_CHIP_EDGE);
    Smithy_Rivet(CARD_X + 2, 77);
    Smithy_Rivet(CARD_X + CARD_W - 5, 77);
    if (!sCount) {
        SubGfx_DragEx(PIECE, 0, 0, 0, 0, false);
        Smithy_Glow(183, 128, 34, 20, BAND2_Y - 2);
        Smithy_Anvil(184, 122);
        Text_DrawCentered(CARD_X + CARD_W / 2, 90, sTab == T_BREAK ? "No gear to break" : sTab == T_RAISE ? "No gear to raise" : "No gear", TC_MUTED);
        return;
    }
    const Target *t = &sT[sSel];
    const ItemEnh *e = TEnh(t);
    u16 item = TItem(t);
    Smithy_Glow(142, 104, 27, 20, 120);
    Smithy_Anvil(148, 104);
    SubGfx_SetCellBig(PIECE, item, 0, 0, true);             // loaded, hidden: the drag sprite draws it scaled
    SubGfx_DragEx(PIECE, 145, 95, 304, 0, true);
    int y = Smithy_Name(178, 79, 72, item, e), to = sTab == T_RAISE ? Gear_RaiseTo(item, e) : 0;
    ItemEnh then = *e;
    then.up = (u8)to;
    if (y <= 112) {
        if (to)
            snprintf(b, sizeof b, "iLvl %d > %d", Gear_Level(item, e), Gear_Level(item, &then));
        else
            snprintf(b, sizeof b, "Lv %d  iLvl %d", Gear_RaisedLv(item, e), Gear_Level(item, e));
        Small(178, y + 1, 72, b, TC_MUTED);
    }
    y = 121;
    if (sTab == T_BREAK) {
        int p = Pw_Teaches(item), g = gItems[item].bane;
        if (p >= 0) {
            PowerPlate(PLATE_X, y, PLATE_W, g ? 21 : 29, p, !Pw_Known(p), Pw_Known(p) ? "Known" : "New", Pw_Known(p) ? TC_MUTED : TC_GREEN);
            y += g ? 23 : 31;
        }
        if (g) {
            snprintf(b, sizeof b, "+%d%% against %s", PW_BANE_PCT, gSlayPlural[g]);
            Small(PLATE_X + 5, y + 3, PLATE_W - 9, b, TC_GREEN);
            y += 10;
        }
        snprintf(b, sizeof b, "+%d Ember Dust", Pw_Dust(item));
        Small(PLATE_X + 5, y + 3, PLATE_W - 9, b, EMBER);
    } else if (sTab == T_POWERS) {
        int p = Pw_Of(e);
        if (p >= 0 && p < GEAR_POWER_COUNT)
            PowerPlate(PLATE_X, 127, PLATE_W, 30, p, true, !t->worn ? NULL : Pw_Working(t->idx) ? "Worn" : "At rest",
                       Pw_Working(t->idx) ? TC_GREEN : TC_MUTED);
        else {
            Smithy_Plate(PLATE_X, 127, PLATE_W, 30, TC_CHIP_OFF, TC_CHIP_EDGE);
            Text_DrawCentered(PLATE_X + PLATE_W / 2, 136, "No power set", TC_MUTED);
        }
    } else {
        s32 now[GEAR_MODS], up[GEAR_MODS];
        const ItemData *it = &gItems[item];
        Gear_BaseStats(item, e, now);
        Gear_BaseStats(item, &then, up);
        for (int m = 0, n = 0; m < it->modCount && n < 4; m++) {
            if (up[m] == now[m])
                continue;
            int py = y + n++ * 11;
            Text_DrawFit(PLATE_X + 5, py, 60, gStatLabel[it->mods[m].stat], TC_WHITE);
            snprintf(b, sizeof b, "%ld", (long)now[m]);
            Text_DrawRight(PLATE_X + 88, py, b, TC_MUTED);
            Text_Draw(PLATE_X + 92, py, ">", TC_MUTED);
            snprintf(b, sizeof b, "%ld", (long)up[m]);
            Text_DrawRight(PLATE_X + PLATE_W - 5, py, b, TC_GREEN);
        }
    }
}

// ------------------------------------------------------------------ the list of all the powers

static void DrawList(void)
{
    char b[64];
    int page = sPow / LPER, pages = (GEAR_POWER_COUNT + LPER - 1) / LPER, on = Pw_Of(TEnh(&sT[sSel]));
    Smithy_Leather(GOODS_Y, BAND2_Y, 90);
    Text_SetSmall(true);
    for (int i = 0; i < LPER && page * LPER + i < GEAR_POWER_COUNT; i++) {
        int p = page * LPER + i, x = LX(i % LCOLS), y = LY(i / LCOLS);
        bool known = Pw_Known(p), sel = p == sPow;
        Text_Pill(x, y, LW, LH, sel ? TC_CHIP_ON : known ? TC_CHIP_OFF : TC_CELL, sel ? EMBER : TC_CHIP_EDGE);
        Text_DrawFit(x + 5, y + 3, LW - 9, gGearPowers[p].name, p == on ? TC_GOLD : known ? TC_WHITE : TC_MUTED);
    }
    Text_SetSmall(false);
    bool known = Pw_Known(sPow);
    PowerPlate(4, DET_Y, DET_W, 22, sPow, false, known ? sPow == on ? "Set" : "Known" : NULL, sPow == on ? TC_GOLD : TC_GREEN);
    if (!known) {                                           // the piece that teaches it
        const char *by = gItems[gGearPowers[sPow].item].name;
        int w = Text_Width(gGearPowers[sPow].name) + 12, room = DET_W - 5 - w;
        Text_SetSmall(true);
        int bw = Text_Width(by);
        Text_DrawFit(4 + (bw < room ? DET_W - 5 - bw : w), DET_Y + 4, room, by, Text_RarityColor(gItems[gGearPowers[sPow].item].rarity));
        Text_SetSmall(false);
    }
    for (int d = 0; d < 2; d++) {
        bool can = d ? page + 1 < pages : page > 0;
        Text_Pill(d ? LNEXT_X : LPREV_X, DET_Y, 14, 13, TC_CHIP_OFF, can ? TC_CHIP_EDGE : TC_CELL);
        Text_DrawCentered((d ? LNEXT_X : LPREV_X) + 7, DET_Y, d ? ">" : "<", can ? TC_GOLD : TC_MUTED);
    }
    snprintf(b, sizeof b, "%d/%d", page + 1, pages);
    Text_SetSmall(true);
    Text_DrawCentered(237, DET_Y + 15, b, TC_WHITE);
    Text_SetSmall(false);
}

// ------------------------------------------------------------------ the bar

static int Cost(void)
{
    const Target *t = &sT[sSel];
    if (sTab == T_RAISE)
        return Pw_RaiseCost(TItem(t), TEnh(t));
    return sList && Pw_Known(sPow) && Pw_Of(TEnh(t)) != sPow ? Pw_SetCost(TItem(t)) : 0;
}

static bool Can(void)
{
    if (!sCount || (u32)Cost() > gStorage.dust)
        return false;
    const Target *t = &sT[sSel];
    if (!sList)
        return true;
    int on = Pw_Of(TEnh(t));
    return on == sPow || (Pw_Known(sPow) && (!t->worn || on >= 0 || Pw_WornPieces() < PW_WORN));
}

static u32 SureKey(void) { return 0x50570000u | sT[sSel].idx; }

static void DrawBar(void)
{
    char b[24];
    Smithy_Leather(BAR_Y, 192, 40);
    Small(5, 174, 60, "Ember Dust", TC_MUTED);
    Ui_FormatThousands(b, sizeof b, gStorage.dust);
    Text_SetSmall(true);
    Text_DrawRight(107, 174, b, EMBER);
    if (sTab != T_RAISE) {
        bool worn = sTab == T_POWERS && sCount && sT[sSel].worn;
        int n = worn ? Pw_WornPieces() : Pw_KnownCount(), of = worn ? PW_WORN : GEAR_POWER_COUNT;
        Text_Draw(5, 183, worn ? "Powers worn" : "Powers known", TC_MUTED);
        snprintf(b, sizeof b, "%d / %d", n, of);
        Text_DrawRight(107, 183, b, TC_WHITE);
    }
    Text_SetSmall(false);
    if (sCount) {
        bool can = Can();
        int c = Cost();
        const char *s = sTab == T_BREAK ? UiSure_On(SureKey()) ? "Sure?" : "Break down" : sTab == T_RAISE ? "Raise"
                      : !sList ? "Powers" : Pw_Of(TEnh(&sT[sSel])) == sPow ? "Take off" : Pw_Known(sPow) ? "Set power" : "Not known";
        Text_Pill(ACT_X, BAR_Y, ACT_W, 19, can ? TC_CHIP_ON : TC_CHIP_OFF, can ? EMBER : TC_CHIP_EDGE);
        Text_DrawCentered(ACT_X + ACT_W / 2, BAR_Y + (c ? -1 : 3), s, can ? TC_WHITE : TC_MUTED);
        if (c) {
            snprintf(b, sizeof b, "%d dust", c);
            Text_SetSmall(true);
            Text_DrawCentered(ACT_X + ACT_W / 2, 183, b, (u32)c > gStorage.dust ? TC_RED : TC_GOLD);
            Text_SetSmall(false);
        }
    }
    Ui_BackPill();
}

static void Draw(void)
{
    Build();
    if (sList && sCount) {
        for (int c = 0; c < PPER; c++) {
            SubGfx_SetWell((u8)c, 0, 0, 0xFF);
            SubGfx_HideCell((u8)c);
        }
        SubGfx_DragEx(PIECE, 0, 0, 0, 0, false);
        DrawList();
    } else {
        sList = false;
        Smithy_Leather(GOODS_Y, BAND2_Y, 90);
        DrawPockets();
        DrawCard();
    }
    Smithy_Strap(BAND2_Y);
    DrawBar();
}

// ------------------------------------------------------------------ the work

static void Failed(const char *s)                   // the vault or the hero couldn't be written: all as it was
{
    Sfx_Play(SND_MENU_CLOSE);
    Ui_ToastNow(s, TC_RED);
    Player_RecalcStats();
    Draw();
}

static void OpenList(void)
{
    int on = Pw_Of(TEnh(&sT[sSel]));
    sList = true;
    if (on >= 0 && on < GEAR_POWER_COUNT)
        sPow = (u8)on;
    else if (!Pw_Known(sPow))
        for (int p = 0; p < GEAR_POWER_COUNT; p++)
            if (Pw_Known(p)) {
                sPow = (u8)p;
                break;
            }
    Sfx_Play(SND_CURSOR);
    Draw();
}

static void Act(void)
{
    char b[48];
    if (!sCount)
        return;
    const Target t = sT[sSel];
    u16 item = TItem(&t);
    ItemEnh *e = TEnh(&t);
    if (sTab == T_POWERS && !sList) {
        OpenList();
        return;
    }
    if (!Can()) {
        Sfx_Play(SND_MENU_CLOSE);
        return;
    }
    if (sTab == T_BREAK) {
        if (Pw_BreakAsk(t.idx) && !UiSure_Tap(SureKey())) {     // rare or better, or worked on
            Sfx_Play(SND_CURSOR);
            DrawBar();
            return;
        }
        UiSure_Clear();
        int p = Pw_Teaches(item), dust = Pw_Dust(item);
        bool learned;
        if (!Pw_Break(t.idx, &learned)) {
            Failed("Not broken down");
            return;
        }
        if (learned)
            snprintf(b, sizeof b, "Learned: %s", gGearPowers[p].name);
        else
            snprintf(b, sizeof b, "+%d Ember Dust", dust);
        Sfx_Play(learned ? SND_QUEST_DONE : SND_HIT);
        Ui_Toast(b, learned ? TC_GOLD : TC_GREEN);
    } else if (sTab == T_POWERS) {
        bool off = Pw_Of(e) == sPow;
        if (!Pw_Set(item, e, off ? -1 : sPow)) {
            Failed("Not set");
            return;
        }
        snprintf(b, sizeof b, off ? "%s taken off" : "Set: %s", gGearPowers[sPow].name);
        Sfx_Play(SND_CONFIRM);
        Ui_Toast(b, off ? TC_MUTED : TC_GOLD);
        sList = false;
    } else {
        if (!Pw_Raise(item, e)) {
            Failed("Not raised");
            return;
        }
        snprintf(b, sizeof b, "Raised to Lv %d", Gear_RaisedLv(item, e));
        Sfx_Play(SND_QUEST_DONE);
        Ui_Toast(b, TC_GOLD);
    }
    Draw();
}

// ------------------------------------------------------------------ page

static void Open(void)
{
    Ui_PagePanel();
    Text_SetRowsDark(STRIP_Y / 8, 24, false);
    Text_SetSmithLook();
    SubGfx_Acquire();
    SubGfx_UseBig();
    Smithy_Lining(true);
    sSel = sPage = 0;
    sList = sOnTabs = false;
    sOpened = true;
    DrawStrip();
    Draw();
}

static void Close(void)
{
    sOpened = false;
    UiSure_Clear();
    SubGfx_DragEx(PIECE, 0, 0, 0, 0, false);
    Smithy_Lining(false);
    SubGfx_Release();
    Text_SetShop(false);
    Save_VaultClose();                              // (what was broken down leaves the hero's card now)
}

static bool Back(void)                              // B; false = leave the page
{
    if (!sList)
        return false;
    sList = false;
    Sfx_Play(SND_CURSOR);
    Draw();
    return true;
}

static void Tab(int i)
{
    if (i < 0 || i >= TABS || i == sTab)
        return;
    UiSure_Clear();
    sTab = (u8)i;
    sSel = 0;
    sList = false;
    Sfx_Play(SND_CURSOR);
    DrawStrip();
    Draw();
}

static void Pick(int i)
{
    if (i < 0 || i >= sCount || i == sSel)
        return;
    UiSure_Clear();
    sSel = (u8)i;
    sPage = (u8)(i / PPER);
    Sfx_Play(SND_CURSOR);
    DrawPockets();
    DrawCard();
    DrawBar();
}

static void PickPower(int p)
{
    if (p < 0 || p >= GEAR_POWER_COUNT || p == sPow)
        return;
    sPow = (u8)p;
    Sfx_Play(SND_CURSOR);
    DrawList();
    Smithy_Strap(BAND2_Y);
    DrawBar();
}

static void OnTabs(bool on)
{
    sOnTabs = on;
    Sfx_Play(SND_CURSOR);
    DrawStrip();
}

static void DPad(u16 nav)
{
    if (sList) {
        int c = sPow % LCOLS, p = sPow;
        if (nav & KEY_A)
            Act();
        else if (nav & KEY_LEFT)
            PickPower(c ? p - 1 : p >= LPER ? p - LPER + LCOLS - 1 : p);
        else if (nav & KEY_RIGHT) {
            int q = c < LCOLS - 1 ? p + 1 : p + LPER - LCOLS + 1;
            PickPower(q < GEAR_POWER_COUNT ? q : p / LPER < (GEAR_POWER_COUNT - 1) / LPER ? GEAR_POWER_COUNT - 1 : p);
        } else if (nav & KEY_UP)
            PickPower(p - LCOLS);
        else if (nav & KEY_DOWN)
            PickPower(p + LCOLS);
        return;
    }
    if (sOnTabs) {
        if (nav & (KEY_DOWN | KEY_A))
            OnTabs(false);
        else if (nav & (KEY_LEFT | KEY_RIGHT))
            Tab(sTab + (nav & KEY_RIGHT ? 1 : -1));
        return;
    }
    int c = sSel % PPER, i = sSel;
    if (nav & KEY_A)
        Act();
    else if (nav & KEY_UP) {
        if (c >= PCOLS)
            Pick(i - PCOLS);
        else
            OnTabs(true);
    } else if (nav & KEY_LEFT)
        Pick(c % PCOLS ? i - 1 : sPage ? i - PPER + PCOLS - 1 : i);
    else if (nav & KEY_RIGHT) {
        int to = c % PCOLS < PCOLS - 1 ? i + 1 : sPage + 1 < Pages() ? i + PPER - PCOLS + 1 : i;
        Pick(to < sCount ? to : sPage + 1 < Pages() ? sCount - 1 : i);
    } else if (nav & KEY_DOWN && c < PCOLS)
        Pick(i + PCOLS < sCount ? i + PCOLS : sCount - 1 >= sPage * PPER + PCOLS ? sCount - 1 : i);
}

static void Update(const UiTouch *t)
{
    if (!sOpened)                                   // not built yet (the transition's cover): nothing to touch
        return;
    if (UiSure_Lapsed())
        DrawBar();
    if (gUiNav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN | KEY_A)) {
        DPad(gUiNav);
        return;
    }
    if (!t->down)
        return;
    if (Ui_BackHit(t)) {
        if (!Back())
            Ui_PopPage();
        return;
    }
    for (int i = 0; i < TABS; i++)
        if (Ui_In(t->x, t->y, TAB_X(i), TAB_Y - 2, TAB_W, 17)) {
            sOnTabs = false;
            if (i == sTab && sList)
                Back();
            else if (i != sTab)
                Tab(i);
            return;
        }
    if (!sCount)
        return;
    if (Ui_In(t->x, t->y, ACT_X, BAR_Y - 1, ACT_W, 21)) {
        Act();
        return;
    }
    if (sList) {
        int page = sPow / LPER;
        for (int i = 0; i < LPER; i++)
            if (Ui_In(t->x, t->y, LX(i % LCOLS), LY(i / LCOLS), LW + 1, LH + 1)) {
                PickPower(page * LPER + i);
                return;
            }
        if (Ui_In(t->x, t->y, LPREV_X - 2, DET_Y - 1, 17, 22) && page)
            PickPower((page - 1) * LPER);
        else if (Ui_In(t->x, t->y, LNEXT_X, DET_Y - 1, 17, 22) && (page + 1) * LPER < GEAR_POWER_COUNT)
            PickPower((page + 1) * LPER);
        else if (Ui_In(t->x, t->y, 4, DET_Y, DET_W, 22))
            UiTip_Tap(t, gGearPowers[sPow].item, 4, DET_Y, DET_W, 22, 44);
        return;
    }
    for (int d = -1; d <= 1; d += 2)
        if (Ui_In(t->x, t->y, (d < 0 ? PG_PREV_X : PG_NEXT_X) - 2, 75, PG_W + 4, 18) && sPage + d >= 0 && sPage + d < Pages()) {
            Pick((sPage + d) * PPER);
            return;
        }
    for (int c = 0; c < PPER; c++) {
        int x, y;
        Smithy_PocketPos(c, &x, &y);
        if (Ui_In(t->x, t->y, x - 2, y - 2, PCELL + 4, PCELL + 4)) {
            Pick(sPage * PPER + c);
            return;
        }
    }
    if (UiTip_Tap(t, TItem(&sT[sSel]), CARD_X + 2, GOODS_Y + 2, CARD_W - 4, 44, 44))
        return;
    if (sTab == T_POWERS && Ui_In(t->x, t->y, PLATE_X, 122, PLATE_W, 42))
        OpenList();
}

const UiPageDef gPageGearPower = { Open, Update, Close, Back, false, true };   // navKeys: the D-pad drives the page
