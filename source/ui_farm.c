// Every farm plot in the world:
// the page is everybody's, harvesting, planting and watering from
// afar is the Scrying Orb's (grist.h GU_SCRYING_ORB, Bouffon). At a plot nothing changes (ui_life.c).
// Three beds of a painted garden (tools/farm_page_art_2026_12_27.py) are on show at once, a sign beside each says where it is;
// the crop stands in its soil and grows with the time. The sheet under them is about the plot you picked.
// The work is farm.c / quick.c's own: the same crops, seeds and EXP as standing there. Watering is the quick pour (score 30);
// a full one is still the game at the plot. A plot whose harvest has no room in the bag stays ripe.
// Not in dungeons, boss arenas or a boss's fight: the page can be looked at there, the orb is dark.
#include <stdio.h>
#include <string.h>

#include "bossfight.h"
#include "farm.h"
#include "grist.h"
#include "inventory.h"
#include "level.h"
#include "life.h"
#include "player.h"
#include "quick.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define ROWS       3
#define ROW_Y(r)   (58 + (r) * 26)
#define SIGN_X     4
#define SIGN_W     82
#define PLOT_X(p)  (91 + (p) * 54)
#define PLOT_W     52
#define PLOT_H     22
#define SHEET_Y    138
#define ACT_X      188
#define FOOT_Y     174
#define CELL_SHEET (ROWS * FARM_BED)

void ScrollPlate(int x, int y, int w, const char *s, bool on, u8 col);     // ui_enhance.c

enum { H_PLOT, H_LEAF, H_ACT, H_SEED, H_ALL, H_REPLANT, H_BACK };

static FarmBed sBed[FARM_BEDS_MAX];             // the maps with one bed, then the ones with more: those fill a page each
static u8 sBeds, sPage, sSel, sPlot, sTick;     // sSel: sBed index of the picked plot
static s8 sSeed = -1;                           // the seed chosen for an empty plot

static u16 ZoneOf(int b) { return gLevels[sBed[b].level].zone; }
static int Pages(void) { return (sBeds + ROWS - 1) / ROWS; }

static u8 StateOf(int b, int p, int *crop, u32 *left, u8 *pct)
{
    return Farm_StateAt(ZoneOf(b), sBed[b].spot, p, crop, left, pct);
}

static bool sFull;                              // the last harvest left some in the ground

static bool Orb(void) { return gGristRank[GU_SCRYING_ORB] > 0; }

static const char *Busy(void)                   // why nothing can be done from here, NULL: it can
{
    const LevelInfo *in = gLevel.info;
    if (in && in->dungeon != 0xFF)
        return "In a dungeon";
    if (in && in->kind == ZKIND_BOSS)
        return "In a boss arena";
    return BossFight_Current() >= 0 ? "In a boss fight" : NULL;
}

static bool SeedOk(int c)
{
    return c >= 0 && c < CROP_COUNT && gLife.level[LIFE_FARMING] >= gCrops[c].lv && Inv_Count(gCrops[c].seed);
}

static int BestSeed(void)
{
    int best = -1;
    for (int c = 0; c < CROP_COUNT; c++)
        if (SeedOk(c) && (best < 0 || gCrops[c].lv > gCrops[best].lv))
            best = c;
    return best;
}

static void NextSeed(int dir)
{
    for (int n = 0, c = sSeed < 0 ? 0 : sSeed; n < CROP_COUNT; n++) {
        c = (c + dir + CROP_COUNT) % CROP_COUNT;
        if (SeedOk(c)) {
            sSeed = (s8)c;
            return;
        }
    }
}

static void BuildBeds(void)
{
    FarmBed all[FARM_BEDS_MAX];
    int n = Farm_Beds(all, FARM_BEDS_MAX);
    sBeds = 0;
    for (int many = 0; many < 2; many++)
        for (int i = 0; i < n; i++) {
            bool more = all[i].nth || (i + 1 < n && all[i + 1].level == all[i].level);
            if (more == (many == 1))
                sBed[sBeds++] = all[i];
        }
}

static void Count(int *ripe, int *empty)
{
    *ripe = *empty = 0;
    for (int b = 0; b < sBeds; b++) {
        if (Farm_BedLock(&sBed[b]) != FARM_OPEN)
            continue;
        for (int p = 0; p < FARM_BED; p++) {
            int crop;
            u32 left;
            u8 pct, st = StateOf(b, p, &crop, &left, &pct);
            *ripe += st == PLOT_RIPE;
            *empty += st == PLOT_EMPTY;
        }
    }
}

static void Wait(char *b, size_t n, u32 secs, bool full)
{
    u32 m = (secs + 59) / 60;
    if (m >= 1440)
        snprintf(b, n, full ? "%lud %luh" : "%lud", (unsigned long)(m / 1440), (unsigned long)(m % 1440 / 60));
    else if (m >= 60)
        snprintf(b, n, full ? "%luh %lum" : "%luh", (unsigned long)(m / 60), (unsigned long)(m % 60));
    else
        snprintf(b, n, "%lum", (unsigned long)m);
}

static void Drop(int x, int y)                  // watered
{
    static const u8 kW[6] = { 1, 1, 3, 5, 5, 3 };
    for (int i = 0; i < 6; i++)
        Text_FillRect(x + 2 - kW[i] / 2, y + i, kW[i], 1, PC_WAX);
    Text_FillRect(x + 1, y + 3, 1, 1, TC_WHITE);
}

// ------------------------------------------------------------------ drawing

static void DrawRow(int r)
{
    int b = sPage * ROWS + r, y = ROW_Y(r);
    if (b >= sBeds) {                           // no bed: the ground closes over it
        for (int p = 0; p < FARM_BED; p++)
            SubGfx_HideCell((u8)(r * FARM_BED + p));
        return;
    }
    char t[40];
    u8 lock = Farm_BedLock(&sBed[b]);
    const char *name = gLevels[sBed[b].level].name;
    Part_Plate(SIGN_X, y, SIGN_W, PLOT_H, PC_WOOD, lock ? PC_WOOD : PC_BRASS);
    Text_SetSmall(true);
    bool more = sBed[b].nth || (b + 1 < sBeds && sBed[b + 1].level == sBed[b].level);
    if (more) {
        Text_DrawFit(SIGN_X + 5, y + 3, SIGN_W - 9, name, lock ? PC_FOLD : TC_WHITE);
        snprintf(t, sizeof t, "Bed %d", sBed[b].nth + 1);
        Text_Draw(SIGN_X + 5, y + 12, t, PC_FOLD);
    } else {
        bool two = Text_Width(name) > SIGN_W - 9;
        Text_DrawWrappedN(SIGN_X + 5, y + (two ? 3 : 7), SIGN_W - 9, name, lock ? PC_FOLD : TC_WHITE, 2);
    }
    Text_SetSmall(false);
    if (lock) {
        static const char *const kWhy[] = { "", "Not visited yet", "No Croft yet", "Not built yet" };
        Part_Dith(PLOT_X(0), y, PLOT_X(2) + PLOT_W - PLOT_X(0), PLOT_H, PC_DARK, 3);
        int mid = (PLOT_X(0) + PLOT_X(2) + PLOT_W) / 2, w = Text_Width(kWhy[lock]);
        Text_FillRect(mid - w / 2 - 4, y + 4, w + 8, 14, PC_DARK);
        Text_DrawCentered(mid, y + 5, kWhy[lock], PC_FOLD);
        for (int p = 0; p < FARM_BED; p++)
            SubGfx_HideCell((u8)(r * FARM_BED + p));
        return;
    }
    for (int p = 0; p < FARM_BED; p++) {
        int crop, x = PLOT_X(p);
        u32 left;
        u8 pct, st = StateOf(b, p, &crop, &left, &pct), cell = (u8)(r * FARM_BED + p);
        if (st == PLOT_EMPTY) {
            SubGfx_HideCell(cell);
            Part_SmallC(x + PLOT_W / 2, y + 7, "Empty", PC_FOLD);
        } else {                                // the crop: small when it is young, whole when it is ripe
            int px = st == PLOT_RIPE ? 24 : pct < 35 ? 12 : pct < 70 ? 16 : 20;
            SubGfx_SetCellFit(cell, gCrops[crop].crop, x + 14, y + 22 - px / 2 - (st == PLOT_RIPE ? -1 : 2), px);
            if (st == PLOT_RIPE)
                snprintf(t, sizeof t, "Ripe");
            else
                Wait(t, sizeof t, left, false);
            Part_Small(x + 29, y + 7, t, st == PLOT_RIPE ? TC_GOLD : TC_WHITE);
            if (st == PLOT_GROWING && Farm_Watered(ZoneOf(b), sBed[b].spot, p))
                Drop(x + 45, y + 2);
        }
        if (b == sSel && p == sPlot) {
            Text_FillRect(x, y, PLOT_W, 1, TC_GOLD);
            Text_FillRect(x, y + PLOT_H - 1, PLOT_W, 1, TC_GOLD);
            Text_FillRect(x, y, 1, PLOT_H, TC_GOLD);
            Text_FillRect(x + PLOT_W - 1, y, 1, PLOT_H, TC_GOLD);
        }
        Hot_Add(x, y, PLOT_W, PLOT_H, H_PLOT, b * FARM_BED + p);
    }
}

static void DrawSheet(void)
{
    char t[48], w[24];
    const int x = 6, y = SHEET_Y;
    Part_Paper(x, y, 243, 31);
    if (Farm_BedLock(&sBed[sSel]) != FARM_OPEN) {
        SubGfx_HideCell(CELL_SHEET);
        Text_SetFlat(true);
        Text_Draw(x + 8, y + 9, "No plots in your care", TC_MUTED);
        Text_SetFlat(false);
        return;
    }
    int crop;
    u32 left;
    u8 pct, st = StateOf(sSel, sPlot, &crop, &left, &pct);
    bool can = !Busy();
    const char *act = "Harvest";
    int tx = x + 34;
    Text_SetFlat(true);
    if (st == PLOT_EMPTY && !Orb()) {
        SubGfx_HideCell(CELL_SHEET);
        act = NULL;
        Text_Draw(x + 8, y + 9, "Empty plot", PC_INK);
    } else if (st == PLOT_EMPTY) {
        if (!SeedOk(sSeed))
            sSeed = (s8)BestSeed();
        act = "Plant";
        if (sSeed < 0) {
            SubGfx_HideCell(CELL_SHEET);
            Text_Draw(x + 8, y + 3, "Empty plot", PC_INK);
            Part_Small(x + 8, y + 18, "No seeds", TC_MUTED);
            can = false;
        } else {
            const CropDef *c = &gCrops[sSeed];
            tx = x + 48;
            SubGfx_SetCellFit(CELL_SHEET, c->seed, x + 32, y + 15, 24);
            Text_DrawFit(tx, y + 3, 162 - tx, gItems[c->seed].name, PC_INK);
            Wait(w, sizeof w, c->minutes * 60u, c->minutes % (c->minutes >= 1440 ? 1440 : 60) != 0);
            snprintf(t, sizeof t, "x%lu  Grows %s", (unsigned long)Inv_Count(c->seed), w);
            Part_Small(tx, y + 18, t, TC_MUTED);
            Text_SetFlat(false);
            Hot_Arrow(x + 3, y + 8, false, H_SEED);
            Hot_Arrow(x + 161, y + 8, true, H_SEED);
            Text_SetFlat(true);
        }
    } else {
        const CropDef *c = &gCrops[crop];
        SubGfx_SetCellFit(CELL_SHEET, c->crop, x + 17, y + 15, 24);
        Text_DrawFit(tx, y + 3, ACT_X - 6 - tx, gItems[c->crop].name, PC_INK);
        if (st == PLOT_RIPE)
            Part_Small(tx, y + 18, "Ripe", TC_GREEN);
        else {
            bool wet = Farm_Watered(ZoneOf(sSel), sBed[sSel].spot, sPlot);
            Wait(w, sizeof w, left, true);
            snprintf(t, sizeof t, "Ripe in %s%s", w, wet ? "  Watered" : "");
            Part_Small(tx, y + 18, t, TC_MUTED);
            act = wet ? NULL : "Water";
        }
    }
    Text_SetFlat(false);
    if (act && Orb())
        Hot_Button(ACT_X, y + 7, 56, act, can, 0, H_ACT, 0);
}

static void Draw(void)
{
    char t[40];
    int ripe, empty;
    if (sPage >= Pages())
        sPage = 0;
    Hot_Begin();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    int x = Text_Draw(8, 43, "Farm plots", TC_WHITE);
    Count(&ripe, &empty);
    const char *no = Orb() ? Busy() : NULL;
    snprintf(t, sizeof t, "%d ripe  %d empty", ripe, empty);
    if (!no && sFull)                           // (said at once: a toast waits for the ones before it)
        no = "Bag full";
    Part_Small(x + 10, 46, no ? no : t, no ? TC_RED : ripe ? TC_GOLD : PC_FOLD);
    no = Orb() ? Busy() : NULL;
    Hot_Leaves(208, 45, sPage, Pages(), H_LEAF);
    for (int r = 0; r < ROWS; r++)
        DrawRow(r);
    DrawSheet();
    if (Orb()) {
        Hot_Button(6, 173, 84, "Harvest all", !no && ripe, 0, H_ALL, 0);
        Hot_Button(96, 173, 84, "Replant all", !no && empty && BestSeed() >= 0, 0, H_REPLANT, 0);
    } else {
        Part_Small(10, 178, "Scrying Orb: not owned", TC_GOLD);
    }
    ScrollPlate(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, 0);   // (its plate is painted)
    Hot_Add(UI_BACKP_X, FOOT_Y, UI_BACKP_W, 15, H_BACK, 0);
    Focus_Draw();
}

// ------------------------------------------------------------------ the work

static void PickOnPage(void)                    // the page's first open bed, its first plot
{
    sSel = (u8)(sPage * ROWS);
    sPlot = 0;
    for (int r = ROWS - 1; r >= 0; r--) {
        int b = sPage * ROWS + r;
        if (b < sBeds && Farm_BedLock(&sBed[b]) == FARM_OPEN)
            sSel = (u8)b;
    }
}

static void Kept(const FarmHaul *h)
{
    char t[48];
    sFull = h->kept > 0;
    if (h->kept) {
        snprintf(t, sizeof t, "Bag full: %d left in the ground", h->kept);
        Ui_Toast(t, TC_RED);
    }
}

static void HarvestAll(void)
{
    FarmHaul h = { .item = ITEM_NONE };
    int beds = 0;
    for (int b = 0; b < sBeds; b++)
        if (Farm_BedLock(&sBed[b]) == FARM_OPEN)
            beds += Quick_FarmTake(ZoneOf(b), sBed[b].spot, -1, true, &h) > 0;
    if (beds) {
        u8 lv = gLife.level[LIFE_FARMING];
        Quick_FarmGain(&h, beds);
        Sfx_Play(gLife.level[LIFE_FARMING] > lv ? SND_LEVELUP : SND_QUEST_DONE);
    } else if (!h.kept)
        Ui_Toast("Nothing ripe", TC_MUTED);
    Kept(&h);
}

static void ReplantAll(void)                    // what grew there before, else the seed on the sheet, else the best one
{
    int n = 0, beds = 0, empty = 0;
    u32 done = 0;                               // the beds counted
    for (int i = 0; i < 2 * sBeds; i++) {       // the plots that get their own crop back first, then the seeds that are left
        int b = i % sBeds, here = 0;
        bool own = i < sBeds;
        if (Farm_BedLock(&sBed[b]) != FARM_OPEN)
            continue;
        for (int p = 0; p < FARM_BED; p++) {
            int crop;
            u32 left;
            u8 pct;
            if (StateOf(b, p, &crop, &left, &pct) != PLOT_EMPTY)
                continue;
            empty++;
            int c = Farm_LastCrop(ZoneOf(b), sBed[b].spot, p);
            if (own && !SeedOk(c))
                continue;
            c = SeedOk(c) ? c : SeedOk(sSeed) ? sSeed : BestSeed();
            here += c >= 0 && Farm_PlantAt(ZoneOf(b), sBed[b].spot, p, c);
        }
        n += here;
        if (here && !(done >> b & 1))
            beds++;
        if (here)
            done |= 1u << b;
    }
    if (!n) {
        Ui_Toast(empty ? "No seeds" : "No empty plots", TC_MUTED);
        return;
    }
    char t[40];
    snprintf(t, sizeof t, n == 1 ? "Planted %d plot" : "Planted %d plots", n);
    Ui_Toast(t, TC_GREEN);
    Sfx_Play(SND_PICKUP);
    Quick_FarmPlanted(beds);
}

static void OnePlot(void)
{
    char t[64];
    int crop;
    u32 left;
    u8 pct;
    u16 z = ZoneOf(sSel);
    u8 spot = sBed[sSel].spot;
    switch (StateOf(sSel, sPlot, &crop, &left, &pct)) {
    case PLOT_EMPTY:
        if (!SeedOk(sSeed))
            Ui_Toast("No seeds", TC_MUTED);
        else if (Farm_PlantAt(z, spot, sPlot, sSeed)) {
            snprintf(t, sizeof t, "Planted %s", gItems[gCrops[sSeed].seed].name);
            Ui_Toast(t, TC_GREEN);
            Sfx_Play(SND_PICKUP);
            Quick_FarmPlanted(1);
        }
        break;
    case PLOT_GROWING:
        if (!Farm_Watered(z, spot, sPlot))
            Quick_WaterAt(z, spot, sPlot);
        break;
    default: {
        FarmHaul h = { .item = ITEM_NONE };
        if (Quick_FarmTake(z, spot, sPlot, true, &h)) {
            Quick_FarmGain(&h, 1);
            Sfx_Play(SND_QUEST_DONE);
        }
        Kept(&h);
    }
    }
}

static void Open(void)
{
    SubGfx_Acquire();
    SubGfx_UseBig();
    SubGfx_Over(true);                          // the sheet's seed lies on its paper
    Ui_PagePanel();
    Ui_Backdrop("field_beds");
    Text_SetPostLook();
    Focus_Reset();
    BuildBeds();
    int first = -1, open = -1;                  // the first page with something ripe, else the first with a plot of yours
    for (int b = 0; b < sBeds; b++) {
        if (Farm_BedLock(&sBed[b]) != FARM_OPEN)
            continue;
        if (open < 0)
            open = b;
        for (int p = 0; p < FARM_BED && first < 0; p++) {
            int crop;
            u32 left;
            u8 pct;
            if (StateOf(b, p, &crop, &left, &pct) == PLOT_RIPE)
                first = b;
        }
    }
    sPage = (u8)((first >= 0 ? first : open >= 0 ? open : 0) / ROWS);
    PickOnPage();
    Draw();
}

static void Close(void)
{
    for (int c = 0; c <= CELL_SHEET; c++)
        SubGfx_HideCell((u8)c);
    SubGfx_Over(false);
    SubGfx_Release();
    Text_SetShop(false);
}

static void Update(const UiTouch *in)
{
    UiTouch t = *in;
    if (Focus_Nav(gUiNav, &t) == FOCUS_MOVED) {
        Draw();
        return;
    }
    if (!t.down) {
        if (++sTick >= 120) {                   // the time goes on
            sTick = 0;
            Draw();
        }
        return;
    }
    const UiHot *at = Hot_At(t.x, t.y);
    if (!at)
        return;
    UiHot h = *at;
    sFull = false;
    if ((h.kind == H_ACT || h.kind == H_ALL || h.kind == H_REPLANT) && Busy()) {
        Ui_Toast(Busy(), TC_RED);
        return;
    }
    switch (h.kind) {
    case H_BACK:
        Ui_Back();
        return;
    case H_PLOT:
        sSel = (u8)(h.arg / FARM_BED);
        sPlot = (u8)(h.arg % FARM_BED);
        Sfx_Play(SND_CURSOR);
        break;
    case H_LEAF:
        sPage = (u8)((sPage + Pages() + h.arg) % Pages());
        PickOnPage();
        Sfx_Play(SND_CURSOR);
        break;
    case H_SEED:
        NextSeed(h.arg);
        Sfx_Play(SND_CURSOR);
        break;
    case H_ACT:
        OnePlot();
        break;
    case H_ALL:
        HarvestAll();
        break;
    case H_REPLANT:
        ReplantAll();
        break;
    }
    Draw();
}

const UiPageDef gPageFarm = { Open, Update, Close };

void UiFarm_Open(void) { Ui_PushPage(&gPageFarm); }
