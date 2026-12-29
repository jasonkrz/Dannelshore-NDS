// The dungeon entry window:
// walking through a dungeon's entrance (Up at its door; not the endless
// dungeon) opens this page instead of the floor. The dungeon's name and level, then two big buttons: Normal (its own
// levels) and Hard (dungeon.h: tougher, a par time, better chest), greyed with "Clear Normal first" until this hero has
// cleared it once. Hard shows its par and the best Hard clear. A tap (or Left / Right + A) walks in; B / Back stays out.
// The art is placeholder: ui_dungeon_art.c (the weekly chest, ui_vault.c, shares its window and header).
// each button's icon is
// the dungeon's own crest (tools/dungeon_crests.py ui_icons): Normal its gold-rimmed crest, Hard its blood-iron one
// (greyed while locked). The portals went back to the skull.
// (on the mock-up: "I like all 4 a lot!") its door: the boss stands in a torch-lit arch over a plate with its
// name and what it inflicts, Normal and Hard are banners beside it, the heat pact a plate with a row of small flames. The arch, the
// boss's plate and the banners are painted (tools/page_places_2026_12_27.py "doorway"); the heat page keeps its window.
#include <stdio.h>
#include <string.h>

#include "ailment.h"
#include "dungeon.h"
#include "heat.h"
#include "save.h"
#include "game.h"
#include "text.h"
#include "ui_common.h"
#include "ui_dungeon_art.h"
#include "gen/assets.h"
#include "subgfx.h"

#define WIN_X   DART_WIN_X              // (the window and its header: ui_dungeon_art.h, shared with the weekly chest)
#define WIN_Y   DART_WIN_Y
#define WIN_W   DART_WIN_W
#define WIN_H   DART_WIN_H
#define BTN_X   130                     // the banners as painted
#define BTN_Y   62
#define BTN_P   45
#define BTN_W   121
#define BTN_H   40
#define BOSS_CX 65
#define BOSS_Y  157                     // its feet
#define BOSS_W  118                     // its plate: x 6, y 163
#define FLAMES  10

static int sDun = -1;
static u32 sLevel;                      // floor 1's level index
static u8 sSel;                         // 0 Normal, 1 Hard (keys)
// the heat pact (heat.h): a pill in the header opens it in the window; a 2 x 5 grid of the modifiers
// (2 x 7 for the five new ones; the picked one's text moved under the window, beside Back)
static bool sHeat;
static u16 sTick;
static u8 sHk;                          // the modifier picked (keys, and the line under the grid)
#define HPILL_W 54
#define HPILL_X (WIN_X + WIN_W - 6 - HPILL_W)     // (the heat page's; the door's: HDOOR_*)
#define HPILL_Y (WIN_Y + 4)
#define HDOOR_X 130
#define HDOOR_Y 153
#define HDOOR_W 61
#define HCELL_W 116
#define HCELL_H 13
#define HGRID_X (WIN_X + 6)
#define HGRID_Y (WIN_Y + 32)

void UiDungeon_Ask(int d, u32 level)
{
    extern const UiPageDef gPageDungeon;
    sDun = d;
    sLevel = level;
    sSel = 0;
    sHeat = false;
    Ui_PushPage(&gPageDungeon);
}

bool UiDungeon_Up(void)
{
    extern const UiPageDef gPageDungeon;
    return Ui_CurrentPage() == &gPageDungeon;
}

static void Time(char *b, size_t n, const char *pre, u32 s)
{
    snprintf(b, n, "%s%lu:%02lu", pre, (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static MobId Boss(void)
{
    const DungeonDef *dd = &gDungeons[sDun];
    return dd->floors ? gLevels[dd->firstLevel + dd->floors - 1].bosses[0].species : MOB_NONE;
}

static void DrawButton(int kind)
{
    char b[40];
    bool hard = kind == DART_HARD, locked = hard && !Dungeon_ClearedNormal(sDun), sel = sSel == (hard ? 1 : 0);
    int bx = BTN_X, y = BTN_Y + (hard ? BTN_P : 0);
    if (locked)
        Text_Pill(bx, y, BTN_W, BTN_H, TC_CELL, sel ? TC_GOLD : TC_MUTED);
    else if (sel) {                                 // a gold edge round the painted banner
        Text_FillRect(bx + 2, y, BTN_W - 4, 2, TC_GOLD);
        Text_FillRect(bx + 2, y + BTN_H - 2, BTN_W - 4, 2, TC_GOLD);
        Text_FillRect(bx, y + 2, 2, BTN_H - 4, TC_GOLD);
        Text_FillRect(bx + BTN_W - 2, y + 2, 2, BTN_H - 4, TC_GOLD);
    }
    // its crest: UI icons in dungeons.json order, Normal then Hard (tools/dungeon_crests.py), one tree-icon slot each
    u16 icon = (u16)(UI_ICON_CREST_BRAMBLE_BURROW + sDun * 2 + (hard ? 1 : 0));
    SubGfx_TreeIconPx(hard ? 1 : 0, icon, bx + 4, y + 4, locked ? TREE_TONE_DIM : TREE_TONE_NORMAL, 0, 32, true);
    int x = bx + 41;
    y += 4;
    Text_Draw(x, y, hard ? "Hard" : "Normal", locked ? TC_MUTED : hard ? TC_RED : TC_GREEN);
    if (hard && !locked) {
        Time(b, sizeof b, "", Dungeon_Par(sDun));
        Text_DrawRight(bx + BTN_W - 6, y, b, TC_GOLD);
    }
    y += 11;
    u8 lo, hi;
    Dungeon_Levels(sDun, hard, &lo, &hi);
    if (lo == hi)
        snprintf(b, sizeof b, "Lv %u", lo);
    else
        snprintf(b, sizeof b, "Lv %u-%u", lo, hi);
    Text_Draw(x, y, b, locked ? TC_MUTED : TC_WHITE);
    y += 11;
    if (locked) {
        Text_SetSmall(true);
        Text_Draw(x, y + 2, "Clear Normal first", TC_MUTED);
        Text_SetSmall(false);
    } else if (!hard && Dungeon_ClearedNormal(sDun))
        Text_Draw(x, y, "Cleared", TC_GREEN);
    else if (hard && Dungeon_HardBest(sDun)) {
        Time(b, sizeof b, "Best ", Dungeon_HardBest(sDun));
        Text_Draw(x, y, b, Dungeon_HardBest(sDun) <= Dungeon_Par(sDun) ? TC_EPIC : TC_WHITE);
    }
}

// (the door icon "looks bad") the header shows the dungeon's own crest (24 px, tree-icon slot 2):
// gold-rimmed on the window, blood-iron on the heat page
static void HeaderCrest(bool hard)
{
    SubGfx_TreeIconPx(2, (u16)(UI_ICON_CREST_BRAMBLE_BURROW + sDun * 2 + (hard ? 1 : 0)), DART_ICON_X - 12, DART_ICON_Y - 12,
                      TREE_TONE_NORMAL, 1, 24, true);
}

static bool HeatOpen(void) { return Dungeon_ClearedNormal(sDun); }

static void HeatPill(void)
{
    char b[16];
    int h = Heat_PactTotal();
    snprintf(b, sizeof b, "Heat %d", h);
    Text_Pill(HPILL_X, HPILL_Y, HPILL_W, 14, sHeat ? TC_CHIP_ON : TC_CHIP_OFF, h ? TC_RED : TC_CHIP_EDGE);
    Text_DrawCentered(HPILL_X + HPILL_W / 2, HPILL_Y + 1, b, h ? TC_RED : TC_WHITE);
}

static void DrawHeat(void)
{
    char b[80];
    SubGfx_TreeIconsFree();                         // (the crests: Draw puts them back)
    SubGfx_Duel(0, ANIM_STAND, 0, 0, 0, 256, false, false);
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    DunArt_Frame(WIN_X, WIN_Y, WIN_W, WIN_H);
    HeaderCrest(true);
    Text_Draw(DART_TEXT_X, WIN_Y + 4, "Heat", TC_RED);
    int h = Heat_PactTotal();
    snprintf(b, sizeof b, "%d / %d  \x81  rare loot +%d%%%s", h, Heat_Max(), HEAT_LOOT_PER * h,
             h >= HEAT_BOOST_AT ? ", better rolls" : "");
    Text_DrawFit(DART_TEXT_X, WIN_Y + 15, HPILL_X - 4 - DART_TEXT_X, b, TC_MUTED);
    HeatPill();
    for (int k = 0; k < HEAT_COUNT; k++) {
        int x = HGRID_X + (k & 1) * (HCELL_W + 4), y = HGRID_Y + (k >> 1) * HCELL_H, r = Heat_Pick(k);
        if (k == sHk)
            Text_Pill(x, y - 1, HCELL_W, HCELL_H + 1, TC_CHIP_ON, TC_GOLD);
        Text_Draw(x + 4, y + 1, gHeat[k].name, r ? TC_RED : k == sHk ? TC_GOLD : TC_WHITE);
        for (int i = 0; i < gHeat[k].ranks; i++)        // a pip a rank, lit when taken
            Text_FillRect(x + HCELL_W - 8 - (gHeat[k].ranks - 1 - i) * 8, y + 4, 5, 5, i < r ? TC_RED : TC_CELL);
    }
    Text_SetSmall(true);
    snprintf(b, sizeof b, "%s (%u heat a rank): %s", gHeat[sHk].name, gHeat[sHk].heat, gHeat[sHk].desc);
    Text_DrawWrappedN(8, WIN_Y + WIN_H + 3, UI_BACKP_X - 14, b, TC_WHITE, 3);
    Text_SetSmall(false);
    Ui_BackPill();
}

static void HeatCycle(int k)
{
    sHk = (u8)k;
    int r = Heat_Pick(k) + 1;
    Heat_SetPick(k, r > gHeat[k].ranks ? 0 : r);
    DrawHeat();
}

// "Inflicts: Poison. Leaves: Thorned" -> "Poison, Thorned"
static void Plain(char *b)
{
    char *w = b;
    for (const char *r = b; *r;) {
        if (!strncmp(r, "Inflicts: ", 10))
            r += 10;
        else if (!strncmp(r, "Leaves: ", 8))
            r += 8;
        else if (!strncmp(r, ". ", 2)) {
            *w++ = ',';
            *w++ = ' ';
            r += 2;
        } else
            *w++ = *r++;
    }
    *w = 0;
}

static void DrawBoss(void)
{
    SubGfx_Duel(0, ANIM_STAND, sTick / 10, BOSS_CX, BOSS_Y, 288, false, !sHeat);
}

static void HeatDoor(void)                          // the door's heat plate, and its flames: ten for the whole pact
{
    char b[24];
    int h = Heat_PactTotal(), top = Heat_Max(), lit = top ? (h * FLAMES + top - 1) / top : 0;
    if (Heat_Best(sDun))
        snprintf(b, sizeof b, "Heat %d/%d", h, Heat_Best(sDun));
    else
        snprintf(b, sizeof b, "Heat %d", h);
    Text_Pill(HDOOR_X, HDOOR_Y, HDOOR_W, 16, TC_CHIP_OFF, h ? TC_RED : TC_CHIP_EDGE);
    Text_DrawCentered(HDOOR_X + HDOOR_W / 2, HDOOR_Y + 2, b, h ? TC_RED : TC_WHITE);
    for (int i = 0; i < FLAMES; i++) {
        int x = HDOOR_X + 1 + i * 6;
        if (i < lit) {
            Text_FillRect(x + 1, 174, 2, 2, TC_RED);
            Text_FillRect(x, 176, 4, 5, i < 4 ? TC_LEGEND : TC_RED);
            Text_FillRect(x + 1, 178, 2, 3, TC_GOLD);
        } else
            Text_FillRect(x, 176, 4, 5, TC_CELL);
    }
}

static void Draw(void)
{
    char b[64];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    snprintf(b, sizeof b, "%u floors", gDungeons[sDun].floors);
    Text_DrawRight(249, 43, b, TC_WHITE);
    Text_DrawFit(7, 43, 236 - Text_Width(b), gDungeons[sDun].name, TC_GOLD);
    DrawButton(DART_NORMAL);
    DrawButton(DART_HARD);
    if (HeatOpen())
        HeatDoor();
    // (boss prep) its boss's facts, on its plate: "Inflicts: Poison. Leaves: Thorned"
    MobId boss = Boss();
    if (boss != MOB_NONE) {
        bool facts = Ailment_BossInfo(boss, b, sizeof b);
        if (facts)
            Plain(b);
        int w = Text_Width(gMobNames[boss]);
        if (w > BOSS_W - 8)
            Text_DrawFit(10, 165, BOSS_W - 8, gMobNames[boss], TC_WHITE);
        else
            Text_DrawCentered(BOSS_CX, facts ? 165 : 170, gMobNames[boss], TC_WHITE);
        if (facts) {
            Text_SetSmall(true);
            if (Text_Width(b) > BOSS_W - 8)
                Text_DrawFit(10, 177, BOSS_W - 8, b, TC_GREEN);
            else
                Text_DrawCentered(BOSS_CX, 177, b, TC_GREEN);
            Text_SetSmall(false);
        }
        DrawBoss();
    }
    Ui_BackPill();
}

static void Place(void) { Ui_BackdropDark("doorway"); }

static void Open(void)
{
    Ui_PagePanel();
    Place();
    SubGfx_Acquire();
    if (Boss() != MOB_NONE)
        SubGfx_DuelOpenMob(0, Boss());
    Draw();
}

static void Enter(bool hard)
{
    if (hard && !Dungeon_ClearedNormal(sDun))
        return;
    int d = sDun;
    u32 level = sLevel;
    Ui_GoHome();
    Dungeon_SetHard(d, hard);
    Game_EnterDungeon(level);
}

static void HeatDone(void)                          // the heat page closed: the door again
{
    sHeat = false;
    Save_RequestSoon();
    SubGfx_TreeIconsFree();                         // (its crest)
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Place();
    Draw();
}

static bool Back(void)                              // B on the heat page leaves only that
{
    if (!sHeat)
        return false;
    HeatDone();
    return true;
}

static void Update(const UiTouch *t)
{
    if (sDun < 0 || sDun >= DUNGEON_COUNT) {
        Ui_Back();
        return;
    }
    if (sHeat) {                                    // the heat pact
        int k = sHk;
        if (gUiNav & (KEY_LEFT | KEY_RIGHT))
            k ^= 1;
        else if (gUiNav & KEY_UP)
            k -= 2;
        else if (gUiNav & KEY_DOWN)
            k += 2;
        if (k != sHk && k >= 0 && k < HEAT_COUNT) {
            sHk = (u8)k;
            DrawHeat();
            return;
        }
        if (gUiNav & KEY_A) {
            HeatCycle(sHk);
            return;
        }
        if (!t->down)
            return;
        if (Ui_BackHit(t) || Ui_In(t->x, t->y, HPILL_X, HPILL_Y, HPILL_W, 14)) {
            HeatDone();
            return;
        }
        for (int c = 0; c < HEAT_COUNT; c++)
            if (Ui_In(t->x, t->y, HGRID_X + (c & 1) * (HCELL_W + 4), HGRID_Y + (c >> 1) * HCELL_H, HCELL_W, HCELL_H)) {
                HeatCycle(c);
                return;
            }
        return;
    }
    sTick++;
    if (Boss() != MOB_NONE)
        DrawBoss();
    if (gUiNav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN)) {
        sSel ^= 1;
        Draw();
        return;
    }
    if (gUiNav & KEY_A) {
        Enter(sSel == 1);
        return;
    }
    if (!t->down)
        return;
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (HeatOpen() && Ui_In(t->x, t->y, HDOOR_X, HDOOR_Y - 2, HDOOR_W, 32)) {
        sHeat = true;
        SubGfx_Duel(0, ANIM_STAND, 0, 0, 0, 256, false, false);
        Text_FillRect(0, 40, 256, 152, TC_CLEAR);
        DunArt_Backdrop();
        DrawHeat();
        return;
    }
    if (Ui_In(t->x, t->y, BTN_X, BTN_Y, BTN_W, BTN_H))
        Enter(false);
    else if (Ui_In(t->x, t->y, BTN_X, BTN_Y + BTN_P, BTN_W, BTN_H))
        Enter(true);
}

static void Close(void)
{
    SubGfx_DuelClose();
    SubGfx_TreeIconsFree();                         // (the crests)
    SubGfx_Release();
}

// navKeys: in manual play the D-pad / A / B drive the window, not the hero (B leaves it: the hero stays at the door)
const UiPageDef gPageDungeon = { Open, Update, Close, Back, false, true };
