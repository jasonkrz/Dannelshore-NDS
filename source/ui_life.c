// Life page: every life skill with its level, then per skill
// what you can do here. Recipe skills (Cooking, Alchemy, Blacksmithing,
// Tailoring, Crafting) need a town workstation or a kit; Fishing / Mining /
// Trapping need the zone's gathering spots. Start runs the minigame below
// while the top screen keeps playing.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "enhance.h"
#include "gearlevel.h"
#include "level.h"
#include "life.h"
#include "lootfilter.h"
#include "farm.h"
#include "minigame.h"
#include "mysterybox.h"
#include "save.h"
#include "sfx.h"
#include "node.h"
#include "quick.h"
#include "storage.h"
#include "pet.h"
#include "inventory.h"
#include "player.h"
#include "subgfx.h"
#include "text.h"
#include "textfile.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_scroll.h"
#include "ui_slots.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define HEAD_Y   42
#define LIST_X   4
#define LIST_Y   66
#define LIST_W   120
// rows
// of 24 px with the big icons: the name on its own line, what it is under it (level, gear slot, an upgrade); hold a
// row for its tooltip. The detail opens on what a recipe makes (big icon, tap: tooltip) and its stats against yours.
#define ROW_H    34
#define ROWS     3
#define NAME_X   (LIST_X + 31)         // (the 24 px icon is a 32 px sprite: it reaches LIST_X + 29)
#define DET_X    128
#define BAR_Y    172
#define START_X  66
#define START_W  41
#define ALL_X    110                // "Make 12": every batch the bag pays for, one play
#define ALL_W    78
// Auto make (quick.h Quick_CraftStart): an icon button beside Make all, once the recipe's output was made
#define AUTO_X   170
#define AUTO_W   22
#define ALL_WA   (AUTO_X - 4 - ALL_X)       // Make all's width with the Auto button beside it
#define GATH_X   100                // the other skills' one button
#define QUICK_X  28                 //  and the quick gather beside it (quick.h)
#define QUICK_W  66
#define GATH_W   (ALL_X + ALL_W - GATH_X)

#define CELL_HEAD 0
#define CELL_ROW0 1
#define CELL_DET  8
#define CELL_ING0 9

static s8 sSkill = -1;          // -1 = skill grid
#define LIST_MAX 192
static u16 sList[LIST_MAX];
static u16 sCount;
// the list drags and has a bar, as every other list
static UiScroll sLs = { .x = LIST_X, .y = LIST_Y, .w = LIST_W, .rowH = ROW_H, .rows = ROWS };
#define sTop (sLs.top)
#define sSel (sLs.sel)
static int RowW(void) { return UiScroll_Needed(&sLs) ? UiScroll_RowW(&sLs) : LIST_W; }
static bool sReady;             // recipe skills: list only what you can make now ("Ready" chip)
static UiHold sHold;            // a held list row: its tooltip
// each recipe skill's filter, for the session
// (the Filter pill in the header opens its page). Nothing ticked in a row = that row doesn't matter.
typedef struct {
    u16 stats;                  // bits into kFStat: what it makes has all of them
    u16 slots;                  // bits into kFSlot: gear for one of them
    u8 types;                   // bits into kFType
    u8 range;                   // lootfilter.h: gear within 10 x range levels of you
    bool mine, up;              // gear your class can wear; gear that beats what you wear
} LifeFilter;
static LifeFilter sFilter[LIFE_COUNT];
static bool sFiltPage;          // the filter's page is open
#define FILT_X   3
#define FILT_W   29
#define FPILL_X  34                 // Filter, beside All / Ready
#define FPILL_W  29
static int sSeed;               // farming: crop picked for an empty plot (gCrops index)
static u16 sTick;
static bool sWasHere;           // the page was open on a node skill while you stood on its spot
static const char *kPetLbl4;      // "Send out" / "Call back"

static bool IsGather(u8 g) { return g == LGAME_FISH || g == LGAME_MINE || g == LGAME_LOG || g == LGAME_HERB; }

// ---- farming helpers
static int SpotHere(void) { return Farm_SpotHere(); }

// waits of hours or days: "2d 5h", "3h 20m", "40m" (minutes rounded up)
static void FmtWait(char *b, size_t n, const char *pre, u32 secs)
{
    u32 m = (secs + 59) / 60;
    if (m >= 1440)
        snprintf(b, n, "%s%lud %luh", pre, (unsigned long)(m / 1440), (unsigned long)(m % 1440) / 60);
    else if (m >= 60)
        snprintf(b, n, "%s%luh %lum", pre, (unsigned long)(m / 60), (unsigned long)(m % 60));
    else
        snprintf(b, n, "%s%lum", pre, (unsigned long)m);
}

static void FmtGrow(char *b, size_t n, u8 lv, u16 minutes)
{
    if (minutes >= 1440 && minutes % 1440 == 0)
        snprintf(b, n, "Lv %u  grows %ud", lv, minutes / 1440);
    else if (minutes >= 60 && minutes % 60 == 0)
        snprintf(b, n, "Lv %u  grows %uh", lv, minutes / 60);
    else if (minutes >= 60)
        snprintf(b, n, "Lv %u  grows %uh %um", lv, minutes / 60, minutes % 60);
    else
        snprintf(b, n, "Lv %u  grows %um", lv, minutes);
}

static void NextSeed(int dir)       // cycle through seeds you own
{
    for (int n = 0; n < CROP_COUNT; n++) {
        sSeed = (sSeed + dir + CROP_COUNT) % CROP_COUNT;
        if (Inv_Count(gCrops[sSeed].seed))
            return;
    }
}

static void FixSeed(void)
{
    if (sSeed < 0 || sSeed >= CROP_COUNT || !Inv_Count(gCrops[sSeed].seed)) {
        sSeed = 0;
        if (!Inv_Count(gCrops[0].seed))
            NextSeed(1);
    }
}

static const char *const kStation[] = { "hearth", "alchemy table", "forge", "loom", "workbench" };
static const char *const kNodeHere[] = { "Ore veins here", "Timber here", "Herbs here", "Fishing spots here",
                                         "A creature trail here", "Farm plots here" };
static const char *const kNodeAway[] = { "Not at an ore vein", "Not at the timber", "Not at an herb patch",
                                         "Not at a fishing spot", "Not at the trail", "Not at a farm plot" };
static const char *const kNodeNone[] = { "No ore veins here", "No timber here", "No herbs here", "No fishing spots here",
                                         "No creature trails here", "No farm plots here" };
static const char *const kNodeGone[] = { "No ore out here today", "No timber here today", "No herbs here today",
                                         "No fish biting today", "No trails here today", "No farm plots here" };   // (they move daily)
// why a skill's node isn't here. Training has none (node 0xFF): its "no node" is no pet out
// (life.c Life_Where); the arrays above were read past their end and drew garbage.
static const char *NodeMissing(const LifeSkillDef *s)
{
    if (s->node >= sizeof kNodeNone / sizeof kNodeNone[0])
        return "No pet out";
    return ((gLevel.info->nodes >> s->node) & 1) ? kNodeGone[s->node] : kNodeNone[s->node];
}
static const char *const kStepName[STEP_FACET + 1] = { "Chop", "Heat", "Stir", "Grind", "Pour", "Hammer", "Forge", "Stitch", "Pry",
                                                      "Facet" };   // (sized by the enum: keep one name per LifeStep)

static void HideCells(void)
{
    for (int c = 0; c < ICON_CELLS; c++)
        SubGfx_HideCell(c);
    SubGfx_TreeIconsFree();                         // Training's Pet House
}

// an icon's pixels go straight to VRAM, the text waits for the next vblank: another tab's or view's icons stood
// beside the old names. A new view draws its text with the icons hidden, and the icons one frame later (Update)
static bool sIconsLater;

static void Icon(u8 cell, u16 item, int x, int y)
{
    if (sIconsLater) SubGfx_HideCell(cell);
    else SubGfx_SetCell(cell, item, x, y, false);
}

static void IconBig(u8 cell, u16 item, int x, int y, u8 prio, bool dim)
{
    if (sIconsLater) SubGfx_HideCell(cell);
    else SubGfx_SetCellBigEx(cell, item, x, y, prio, dim);
}

static void Bench(bool wall);
enum { P_BUTTON = 100 };                            // one skill: what the D-pad's Left / Right stop on, A presses
static struct { s16 x, y, w; } sStop[8];
static u8 sStops, sStopAt;

static void Stop(int x, int y, int w)
{
    if (sStops < 8)
        sStop[sStops++] = (typeof(sStop[0])){ (s16)x, (s16)y, (s16)w };
}

static void StopRing(void)                          // the one A presses
{
    if (sStopAt >= sStops)
        sStopAt = 0;
    if (!sStops)
        return;
    int x = sStop[sStopAt].x, y = sStop[sStopAt].y, w = sStop[sStopAt].w;
    Text_FillRect(x + 2, y + 13, w - 4, 1, TC_WHITE);
}

static void Button(int x, int w, const char *label, bool on, bool accent)
{
    (void)accent;
    Part_Button(x, BAR_Y, w, label, on, 0);
    Stop(x, BAR_Y, w);
}

// ------------------------------------------------------------------ the workshop wall
// each skill's own tool hangs from the
// rail (tools/journal_art.py), as large as it is drawn, its level and the way to the next under it; a tool you don't have is
// its shadow. A tap opens the skill, as before; the sheet below is about the one the D-pad is on, else the first that can
// be done here. Gathering / Crafting / Field stay.
enum { PT_GATHER, PT_CRAFT, PT_FIELD, PT_COUNT };
static const char *const kPTab[PT_COUNT] = { "Gathering", "Crafting", "Field" };
static const u8 kPTabX[PT_COUNT] = { 3, 67, 127 }, kPTabW[PT_COUNT] = { 62, 58, 38 };
enum { W_TAB, W_SKILL, W_PETS, W_FARM, W_BACK };
static u8 sPTab;
static bool sPTabSet;
static s8 sCards[16];
static int sCardN;
static s8 sWall = -1;                   // the skill on the sheet
// the order they hang in (content/life.json indices); skills not named here follow in content order
static const s8 kPOrder[] = { 6, 8, 9, 5, 7, 10, 0, 1, 2, 3, 4, 11, 12 };

static u8 SkillTab(int i)
{
    u8 g = gLifeSkills[i].game;
    if (g == LGAME_STEPS)
        return PT_CRAFT;
    if (g == LGAME_FISH || g == LGAME_TRAP || g == LGAME_MINE || g == LGAME_LOG || g == LGAME_HERB || g == LGAME_FARM)
        return PT_GATHER;
    return PT_FIELD;
}

static bool SkillHere(int i)
{
    return gLifeSkills[i].game != LGAME_NONE && Life_Where((u8)i) == LWHERE_OK;
}

static int TabCards(u8 tab, s8 *out)
{
    int n = 0;
    bool seen[64] = { false };
    for (unsigned k = 0; k < sizeof kPOrder; k++) {
        int i = kPOrder[k];
        if (i < LIFE_COUNT && i < 64) {
            seen[i] = true;
            if (SkillTab(i) == tab && n < 16)
                out[n++] = (s8)i;
        }
    }
    for (int i = 0; i < LIFE_COUNT && i < 64; i++)
        if (!seen[i] && SkillTab(i) == tab && n < 16)
            out[n++] = (s8)i;
    return n;
}

static bool TabHere(u8 tab)
{
    s8 c[16];
    int n = TabCards(tab, c);
    for (int k = 0; k < n; k++)
        if (SkillHere(c[k]))
            return true;
    return false;
}

static const char *WallStatus(int i, u8 *col)       // one result, short
{
    const LifeSkillDef *s = &gLifeSkills[i];
    *col = TC_MUTED;
    if (s->game == LGAME_NONE)
        return "Soon";
    switch (Life_Where((u8)i)) {
    case LWHERE_OK:
        *col = TC_GREEN;
        return s->station != 0xFF && Life_UsingKit((u8)i) ? "Ready, with your kit" : "Ready here";
    case LWHERE_NO_STATION: return s->game == LGAME_PERFORM ? "No crowd here" : "No station here";
    case LWHERE_NO_NODE:    return s->node == 0xFF ? "No pet out" : "No spots here";
    case LWHERE_AWAY:       *col = TC_RARE;  return "Spot on this map";
    case LWHERE_CHASED:     *col = PC_WAX;   return "Being chased";
    case LWHERE_NO_TOOL:    *col = PC_WAX;   return "No tool";
    default:                return "Soon";
    }
}

static u16 ToolShown(int i, bool *have)             // the skill's tool: the one in use, else the plainest there is
{
    u16 t = Life_ToolOn(i);
    *have = t && t != ITEM_NONE && Life_ToolReady(i);
    if (t && t != ITEM_NONE)
        return t;
    static u16 plain[LIFE_COUNT];                   // (item + 1, looked up once)
    if (!plain[i]) {
        plain[i] = (u16)(gLifeSkills[i].icon + 1);
        u32 low = 0xFFFFFFFF;
        for (int k = 0; k < ITEM_COUNT; k++)
            if (Life_ToolSkill((u16)k) == i && gItems[k].price < low) {
                low = gItems[k].price;
                plain[i] = (u16)(k + 1);
            }
    }
    return (u16)(plain[i] - 1);
}

static void Bench(bool wall)                         // its look and its backdrop, or the bench's
{
    static const char *const kBd[2] = { "life_bench", "life_tools" };
    Text_SetPostLook();
    if (!wall) {                                    // light words on the dark trays
        Text_SetInk(TC_MUTED, RGB15(22, 18, 13));
        Text_SetInk(TC_GREEN, RGB15(15, 25, 9));
        Text_SetInk(TC_BLUE, RGB15(16, 22, 31));
        Text_SetInk(TC_RARE, RGB15(16, 22, 31));
        Text_SetInk(TC_EPIC, RGB15(25, 17, 31));
        Text_SetInk(TC_UNCOMMON, RGB15(18, 28, 12));
    }
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    HideCells();
    Part_Swap();
    Ui_Backdrop(kBd[wall]);
}

static void DrawSkill(void);

static void DrawSheet(int i)
{
    char b[48], n[16], m[16];
    const LifeSkillDef *s = &gLifeSkills[i];
    u8 lv = gLife.level[i], col;
    const int x = 6, y = 139, w = 243;
    Part_Paper(x, y, w, 31);
    Text_FillRect(x + 2, y + 2, w - 4, 27, PC_PAPER);
    Text_SetFlat(true);
    int tx = Text_Draw(x + 6, y + 1, s->name, PC_INK);
    Text_SetSmall(true);
    Text_Draw(tx + 6, y + 4, Life_RankName(lv), TC_MUTED);
    if (lv >= LIFE_MAX_LEVEL)
        snprintf(b, sizeof b, "The highest level");
    else {
        Ui_FormatThousands(n, sizeof n, gLife.exp[i]);
        Ui_FormatThousands(m, sizeof m, Life_ExpToNext(lv));
        snprintf(b, sizeof b, "%s / %s", n, m);
    }
    Text_DrawRight(x + w - 6, y + 4, b, TC_MUTED);
    Text_FillRect(x + 5, y + 14, w - 10, 1, PC_FOLD);
    const char *st = WallStatus(i, &col);
    Text_Draw(x + 6, y + 18, st, col);
    if (s->game == LGAME_STEPS) {                   // what the bag pays for
        int can = 0, all = 0;
        for (int r = 0; r < RECIPE_COUNT; r++)
            if (gRecipes[r].skill == i && Life_RecipeAllowed((u16)r) && Life_RecipeKnown((u16)r)) {
                all++;
                can += lv >= gRecipes[r].lv && Life_RecipeBatches((u16)r) > 0;
            }
        snprintf(b, sizeof b, "Can be made now  %d of %d", can, all);
        Text_DrawRight(x + w - 6, y + 18, b, can ? TC_GREEN : TC_MUTED);
    } else if (Life_ToolReady(i) && Life_ToolOn(i) != ITEM_NONE && Life_ToolOn(i))
        Text_DrawRight(x + w - 6, y + 18, gItems[Life_ToolOn(i)].name, TC_MUTED);
    Text_SetSmall(false);
    Text_SetFlat(false);
    Hot_Add(x, y, w, 31, W_SKILL, i);
}

static void DrawGrid(void)
{
    char b[16];
    if (!sPTabSet) {                                // first open: the tab where something can be done here
        sPTabSet = true;
        for (u8 t = 0; t < PT_COUNT; t++)
            if (TabHere(t)) { sPTab = t; break; }
    }
    Hot_Begin();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    HideCells();
    for (int t = 0; t < PT_COUNT; t++) {
        Hot_Tab(kPTabX[t], kPTabW[t], kPTab[t], t == sPTab, W_TAB, t);
        if (t != sPTab && TabHere((u8)t))           // something in it can be done here
            Text_FillRect(kPTabX[t] + kPTabW[t] - 5, 44, 3, 3, TC_GOLD);
    }
    int total = 0;
    for (int i = 0; i < LIFE_COUNT; i++)
        total += gLife.level[i];
    snprintf(b, sizeof b, "%d", total);
    Text_DrawRight(251, 43, b, TC_WHITE);
    Part_SmallR(251 - Text_Width(b) - 4, 46, "Total", PC_FOLD);

    sCardN = TabCards(sPTab, sCards);
    bool in = false;
    for (int k = 0; k < sCardN; k++)
        in |= sCards[k] == sWall;
    if (!in) {                                      // the sheet: the first that can be done here
        sWall = sCardN ? sCards[0] : -1;
        for (int k = sCardN - 1; k >= 0; k--)
            if (SkillHere(sCards[k]))
                sWall = sCards[k];
    }
    int w = sCardN ? 248 / sCardN : 248;
    w = w > 72 ? 72 : w;
    for (int k = 0; k < sCardN; k++) {
        int i = sCards[k], cx = 128 + (2 * k - sCardN + 1) * w / 2;
        bool have, here = SkillHere(i);
        u16 tool = ToolShown(i, &have);
        u8 lv = gLife.level[i];
        Text_FillRect(cx - 1, 68, 2, 5, PC_DARK);   // its peg
        Text_FillRect(cx - 1, 68, 1, 5, TC_GOLD);
        if (!sIconsLater) {
            SubGfx_SetCellFit((u8)k, tool, cx, 89, 32);
            if (!have)
                SubGfx_CellShadow((u8)k, RGB15(5, 3, 2));
        }
        if (i == sWall) {                           // the one on the sheet: brass corners
            for (int q = 0; q < 4; q++) {
                int qx = q & 1 ? cx + w / 2 - 6 : cx - w / 2 + 1, qy = q & 2 ? 131 : 70;
                Text_FillRect(qx, q & 2 ? qy + 4 : qy, 5, 1, TC_GOLD);
                Text_FillRect(q & 1 ? qx + 4 : qx, qy, 1, 5, TC_GOLD);
            }
        }
        snprintf(b, sizeof b, "%u", lv);
        int bw = Text_Width(b) + 8;                 // its level on a small plate, brass where it can be done here
        Part_Plate(cx - bw / 2, 107, bw, 13, here ? PC_BRASS : PC_WOOD, here ? TC_GOLD : PC_BRASS);
        Text_DrawCentered(cx, 107, b, TC_WHITE);
        u32 need = lv < LIFE_MAX_LEVEL ? Life_ExpToNext(lv) : 0;
        int fill = need ? (int)((u64)gLife.exp[i] * 28 / need) : 28;
        Text_FillRect(cx - 15, 121, 30, 4, PC_DARK);
        Text_FillRect(cx - 14, 122, 28, 2, PC_WOOD);
        Text_FillRect(cx - 14, 122, fill > 28 ? 28 : fill, 2, lv >= LIFE_MAX_LEVEL ? TC_GOLD : TC_UNCOMMON);
        Hot_Add(cx - w / 2 + 1, 68, w - 2, 69, W_SKILL, i);
        if (gLifeSkills[i].game == LGAME_CARE) {    // the pets' house beside it: the collection
            if (!sIconsLater)
                SubGfx_TreeIconPx(28, UI_ICON_CARE_HOME, cx + 14, 70, TREE_TONE_NORMAL, 1, 24, true);
            Hot_Add(cx + 13, 69, 26, 26, W_PETS, 0);
        }
    }
    Text_SetSmall(true);                            // the names after the plates, from the right: a long one moves its neighbour along
    for (int k = sCardN - 1, right = 253; k >= 0; k--) {
        int cx = 128 + (2 * k - sCardN + 1) * w / 2, nw = Text_Width(gLifeSkills[sCards[k]].name);
        int x = cx - nw / 2;
        x = x + nw > right ? right - nw : x < 3 ? 3 : x;
        right = x - 5;                              // the one before it ends here at the latest
        Text_Draw(x, 128, gLifeSkills[sCards[k]].name, sCards[k] == sWall ? TC_GOLD : TC_WHITE);
    }
    Text_SetSmall(false);
    if (sWall >= 0)
        DrawSheet(sWall);
    bool farm = false;
    for (int k = 0; k < sCardN; k++)
        farm |= gLifeSkills[sCards[k]].game == LGAME_FARM;
    if (farm) {                                     // every farm plot at once (ui_farm.c)
        if (!sIconsLater)
            SubGfx_TreeIconPx(28, UI_ICON_FARM_PLOTS, 6, 169, TREE_TONE_NORMAL, 1, 22, true);
        Hot_Button(30, 173, 80, "All plots", true, 0, W_FARM, 0);
    }
    Hot_Button(UI_BACKP_X, 173, UI_BACKP_W, "Back", true, TC_RED, W_BACK, 0);
    Focus_Draw();
}

static void WallAct(const UiHot *h)
{
    int i = h->arg;
    switch (h->kind) {
    case W_BACK:
        Ui_Back();
        return;
    case W_TAB:
        if (i == sPTab)
            return;
        sPTab = (u8)i;
        sIconsLater = true;
        Sfx_Play(SND_CURSOR);
        DrawGrid();
        return;
    case W_FARM:
        UiFarm_Open();
        return;
    case W_PETS:
        UiCroft_OpenPets();
        return;
    case W_SKILL:
        sWall = (s8)i;
        // the care scene; with a comb (else the detail says what's needed)
        if (gLifeSkills[i].game == LGAME_CARE && Life_Where((u8)i) == LWHERE_OK) {
            Ui_PushPage(&gPagePetCare);
            return;
        }
        sSkill = (s8)i;
        sTop = sSel = 0;
        Focus_Reset();
        sStopAt = gLifeSkills[i].game == LGAME_STEPS ? 2 : 0;    // A: Make
        Bench(false);
        sIconsLater = true;
        DrawSkill();
    }
}

static void WallUpdate(const UiTouch *t)
{
    UiTouch press = *t;
    if (gUiNav) {
        press.down = false;
        int f = Focus_Nav(gUiNav, &press);
        if (f == FOCUS_MOVED) {
            int x, y;
            Focus_Where(&x, &y);
            const UiHot *h = Hot_At(x, y);
            if (h && h->kind == W_SKILL)
                sWall = (s8)h->arg;
            DrawGrid();
            return;
        }
    }
    if (!press.down)
        return;
    const UiHot *h = Hot_At(press.x, press.y);
    if (h) {
        UiHot k = *h;
        WallAct(&k);
    }
}

// ------------------------------------------------------------------ one skill

// Gear this class can wear (TipBody's rule)
static bool GearMine(u16 item)
{
    const ItemData *it = &gItems[item];
    if (gPlayer.classId == CLASS_HOMESTEADER)
        return true;
    if (it->reqClassMask && !((it->reqClassMask >> gPlayer.classId) & 1))
        return false;
    return it->weaponType == WEAPON_NONE || gClasses[gPlayer.classId].noWeapons ||
           (gWeaponTypes[it->weaponType].classMask & BIT(gPlayer.classId));
}

// gear this class can wear that beats what's worn in its slot
static bool GearUp(u16 item)
{
    return item != ITEM_NONE && gItems[item].type == ITYPE_EQUIP && GearMine(item) &&
           (gPlayer.equip[Player_SlotFor(item)] == ITEM_NONE || Gear_Gain(item, NULL, false) >= GEAR_EVEN);
}

// ---- the recipe filter (LifeFilter)
#define FSTATS 16
static const struct { const char *name; u8 stat[3]; } kFStat[FSTATS] = {       // (0xFF: none)
    { "STR", { STAT_STR, 0xFF, 0xFF } }, { "DEX", { STAT_DEX, 0xFF, 0xFF } },
    { "INT", { STAT_INT, 0xFF, 0xFF } }, { "LUK", { STAT_LUK, 0xFF, 0xFF } },
    { "ATT", { STAT_WATK, STAT_ATTACK_POWER, 0xFF } }, { "M.ATT", { STAT_MATK, 0xFF, 0xFF } },
    { "DEF", { STAT_WDEF, 0xFF, 0xFF } }, { "M.DEF", { STAT_MDEF, 0xFF, 0xFF } },
    { "HP", { STAT_MAX_HP, STAT_HP_REGEN, 0xFF } }, { "MP", { STAT_MAX_MP, STAT_MP_REGEN, 0xFF } },
    { "ACC", { STAT_ACC, 0xFF, 0xFF } }, { "AVOID", { STAT_EVA, 0xFF, 0xFF } },
    { "Crit", { STAT_CRIT_RATE, STAT_CRIT_DMG, 0xFF } }, { "Craft", { STAT_CRAFT_SUCCESS, STAT_CRAFT_QUALITY, 0xFF } },
    { "Speed", { STAT_SPEED, STAT_JUMP, 0xFF } }, { "Loot", { STAT_DROP_RATE, STAT_MESO_RATE, STAT_EXP_RATE } },
};
enum { FS_HP = 8, FS_MP = 9 };
#define FSLOTS 10
static const char *const kFSlot[FSLOTS] = { "Weapon", "Hat", "Top", "Bottom", "Shield", "Gloves", "Shoes", "Cape", "Belt", "Jewelry" };
static const char *const kFType[3] = { "Gear", "Use", "Materials" };

static int SlotBit(u8 slot)
{
    switch (slot) {
    case SLOT_WEAPON: return 0;
    case SLOT_CAP:    return 1;
    case SLOT_COAT:   return 2;
    case SLOT_PANTS:  return 3;
    case SLOT_SHIELD: return 4;
    case SLOT_GLOVES: return 5;
    case SLOT_SHOES:  return 6;
    case SLOT_CAPE:   return 7;
    case SLOT_BELT:   return 8;
    default:          return 9;         // rings, pendants, earrings, medals, shoulders, face and eye pieces
    }
}

static bool HasStat(u16 item, int f)
{
    const ItemData *d = &gItems[item];
    for (int k = 0; k < 3 && kFStat[f].stat[k] != 0xFF; k++) {
        for (int m = 0; m < d->modCount; m++)
            if (d->mods[m].stat == kFStat[f].stat[k] && d->mods[m].value > 0)
                return true;
        for (int m = 0; d->use->scroll && m < d->use->scroll->modCount; m++)     // a scroll's
            if (d->use->scroll->mods[m].stat == kFStat[f].stat[k] && d->use->scroll->mods[m].value > 0)
                return true;
        for (int b = 0; b < 2; b++)                         // a meal's / tonic's buff
            if (d->use->buffSec && d->use->buffStat[b] == kFStat[f].stat[k] && d->use->buffAmt[b] > 0)
                return true;
    }
    return (f == FS_HP && (d->use->useHp > 0 || d->use->useHpPct)) || (f == FS_MP && (d->use->useMp > 0 || d->use->useMpPct));
}

static bool FilterAny(void)
{
    const LifeFilter *f = &sFilter[sSkill];
    return f->stats || f->slots || f->types || f->range || f->mine || f->up;
}

static bool FilterKeeps(u16 item)
{
    const LifeFilter *f = &sFilter[sSkill];
    const ItemData *d = &gItems[item];
    bool gear = d->type == ITYPE_EQUIP || d->type == ITYPE_CASH;
    if (f->types && !((f->types >> (gear ? 0 : d->type == ITYPE_USE ? 1 : 2)) & 1))
        return false;
    if (f->slots && !(gear && ((f->slots >> SlotBit(d->slot)) & 1)))
        return false;
    if (f->range && gear && abs((int)d->reqLevel - (int)gPlayer.level) > 10 * f->range)
        return false;
    if (f->mine && gear && !GearMine(item))
        return false;
    if (f->up && !GearUp(item))
        return false;
    for (int k = 0; k < FSTATS; k++)
        if (((f->stats >> k) & 1) && !HasStat(item, k))
            return false;
    return true;
}

// the song list's order: by level, then by name (as Life_RecipeCmp)
static int SongCmp(int a, int b)
{
    int d = Perform_SongLv(a) - Perform_SongLv(b);
    return d ? d : strcmp(Perform_SongName(a), Perform_SongName(b));
}

static void BuildList(void)
{
    const LifeSkillDef *s = &gLifeSkills[sSkill];
    sCount = 0;
    if (s->game == LGAME_STEPS) {
        // by level (Life_RecipeCmp); learned recipes you don't know yet show too, dimmed
        for (int r = 0; r < RECIPE_COUNT && sCount < LIST_MAX; r++) {
            if (gRecipes[r].skill != sSkill || !Life_RecipeAllowed(r))
                continue;
            if (!FilterKeeps(gRecipes[r].out))
                continue;
            if (sReady && !(Life_RecipeKnown(r) && gLife.level[sSkill] >= gRecipes[r].lv && Life_RecipeBatches(r)))
                continue;
            int j = sCount++;
            while (j > 0 && Life_RecipeCmp(sList[j - 1], (u16)r) > 0) {
                sList[j] = sList[j - 1];
                j--;
            }
            sList[j] = (u16)r;
        }
    } else if (s->game == LGAME_FARM) {
        if (SpotHere() >= 0)
            for (int p = 0; p < FARM_BED; p++)
                sList[sCount++] = (u16)p;
        FixSeed();
    } else if (s->game == LGAME_FISH || s->game == LGAME_MINE || s->game == LGAME_LOG || s->game == LGAME_HERB) {
        for (int g = 0; g < GATHER_COUNT && sCount < LIST_MAX; g++)
            if (gGather[g].skill == sSkill && Life_GatherHere(g))
                sList[sCount++] = (u16)g;
    } else if (s->game == LGAME_PERFORM) {         // the songs, by level
        // sorted here: the table keeps the order songs were added (the save's learned bits index it)
        for (int i = 0; i < Perform_SongCount() && sCount < LIST_MAX; i++) {
            int j = sCount++;
            while (j > 0 && SongCmp(sList[j - 1], i) > 0) {
                sList[j] = sList[j - 1];
                j--;
            }
            sList[j] = (u16)i;
        }
    } else if (s->game == LGAME_LOCK) {            // the three coffers, by level
        for (int t = 1; t <= 3; t++)
            if (Coffer_OfTier(t) != ITEM_NONE)
                sList[sCount++] = Coffer_OfTier(t);
    } else if (s->game == LGAME_TRAP) {
        for (int t = 0; t < TRAP_COUNT && sCount < LIST_MAX; t++)
            if (Life_TrapHere(t) || (Pet_Allowed() && Pet_Tamed(t)))     // Hunters: tamed pets from anywhere
                sList[sCount++] = (u16)t;
    }
    sLs.count = sCount;
    if (sSel >= sCount)
        sSel = 0;
    UiScroll_Clamp(&sLs);
}

static u16 RowItem(int i)
{
    u8 g = gLifeSkills[sSkill].game;
    u16 k = sList[i];
    if (g == LGAME_STEPS) return Life_RecipeKnown(k) ? gRecipes[k].out : gRecipes[k].book;
    if (g == LGAME_TRAP) return gTrapItems[gTraps[k].lootFirst].item;
    if (g == LGAME_LOCK) return k;                  // a coffer
    if (g == LGAME_PERFORM) return Perform_SongKnown(k) ? Perform_SongBuff(k) : Perform_SongSheet(k);   // a song
    if (g == LGAME_FARM) {
        int crop; u32 left; u8 pct;
        Farm_State(SpotHere(), k, &crop, &left, &pct);
        return crop >= 0 ? gCrops[crop].crop : ITEM_NONE;
    }
    return gGather[k].item;
}

static const char *RowName(int i)
{
    if (gLifeSkills[sSkill].game == LGAME_PERFORM)
        return Perform_SongName(sList[i]);
    if (gLifeSkills[sSkill].game == LGAME_TRAP) {
        static char b[32];
        int t = sList[i];
        snprintf(b, sizeof b, "%s%s", gMobNames[gTraps[t].species],
                 Pet_Active() == t ? " (out)" : Pet_Tamed(t) ? " (pet)" : Pet_CanTame(t) ? " !" : "");
        return b;
    }
    if (gLifeSkills[sSkill].game == LGAME_FARM) {
        static char b[32];
        int crop; u32 left; u8 pct;
        u8 st = Farm_State(SpotHere(), sList[i], &crop, &left, &pct);
        if (st == PLOT_EMPTY)
            snprintf(b, sizeof b, "Plot %d: empty", i + 1);
        else
            snprintf(b, sizeof b, "%s%s", gItems[gCrops[crop].crop].name, st == PLOT_RIPE ? " !" : "");
        return b;
    }
    if (gLifeSkills[sSkill].game == LGAME_STEPS) {
        const RecipeDef *r = &gRecipes[sList[i]];
        for (int j = 0; j < sCount; j++) {
            const RecipeDef *o = &gRecipes[sList[j]];
            if (j == i || o->out != r->out)
                continue;
            for (int a = 0; a < r->inCount; a++) {          // first input the twin doesn't use
                u16 it = gRecipeIn[r->inFirst + a].item;
                bool shared = false;
                for (int b = 0; b < o->inCount && !shared; b++)
                    shared = gRecipeIn[o->inFirst + b].item == it;
                if (!shared) {
                    static char b[96];
                    snprintf(b, sizeof b, "%s \x81 %s", gItems[r->out].name, gItems[it].name);
                    return b;
                }
            }
        }
    }
    if (gLifeSkills[sSkill].game == LGAME_STEPS)
        return gItems[gRecipes[sList[i]].out].name;    // a recipe not learned yet shows its book's icon
    return gItems[RowItem(i)].name;
}

static u8 RowLv(int i)
{
    u8 g = gLifeSkills[sSkill].game;
    u16 k = sList[i];
    if (g == LGAME_FARM)
        return 0;
    if (g == LGAME_LOCK)
        return (u8)Coffer_Level(k);
    if (g == LGAME_PERFORM)
        return (u8)Perform_SongLv(k);
    return g == LGAME_STEPS ? gRecipes[k].lv : g == LGAME_TRAP ? gTraps[k].lv : gGather[k].lv;
}

// Hunter pet action for the selected creature: 0 none, 1 tame, 2 take along, 3 send home,
// 4 send out onto this floor / call back (the active pet; Start does the same)
static int PetAction(void)
{
    if (gLifeSkills[sSkill].game != LGAME_TRAP || !sCount || !Pet_Allowed())
        return 0;
    int t = sList[sSel];
    if (Pet_Active() == t) return gLevel.info && gLevel.info->town ? 3 : 4;
    if (Pet_Tamed(t))      return 2;
    if (Pet_CanTame(t))    return 1;
    return 0;
}

static bool CanStart(void)
{
    if (PetAction())
        return PetAction() != 2 || (gLevel.info && gLevel.info->town);
    if (Life_Where(sSkill) != LWHERE_OK)
        return false;
    u8 g = gLifeSkills[sSkill].game;
    if (IsGather(g))
        return true;                    // the pool picks what you find
    if (g == LGAME_FARM) {
        if (!sCount)
            return false;
        int crop; u32 left; u8 pct;
        u8 st = Farm_State(SpotHere(), sList[sSel], &crop, &left, &pct);
        if (st == PLOT_RIPE)
            return true;
        if (st == PLOT_GROWING) {
            for (int i = 0; i < FARM_MAX_PLOTS; i++)
                if (gFarm[i].crop && gFarm[i].zone == gLevel.info->zone && gFarm[i].spot == SpotHere() &&
                    gFarm[i].plot == sList[sSel])
                    return !gFarm[i].watered;
            return false;
        }
        return sSeed >= 0 && Inv_Count(gCrops[sSeed].seed) && gLife.level[LIFE_FARMING] >= gCrops[sSeed].lv;
    }
    if (!sCount)
        return false;
    u16 k = sList[sSel];
    if (gLife.level[sSkill] < RowLv(sSel))
        return false;
    if (g == LGAME_STEPS)
        return Life_RecipeKnown(k) && Life_RecipeBatches(k) > 0 && Mg_RecipeRoom(k);
    if (g == LGAME_TRAP)
        return Life_TrapBaitOk((u8)k) && !Life_TrapWait((u8)k);
    if (g == LGAME_LOCK)
        return Inv_Count(k) > 0;
    if (g == LGAME_PERFORM)                         // (unlearned with its sheet in the bag: Learn)
        return Perform_SongKnown(k) ? gLife.level[sSkill] >= Perform_SongLv(k) : Inv_Count(Perform_SongSheet(k)) > 0;
    return false;
}

static void DrawHeader(void)
{
    char b[48];
    const LifeSkillDef *s = &gLifeSkills[sSkill];
    u8 lv = gLife.level[sSkill];
    Text_FillRect(0, 40, 256, LIST_Y - 40, TC_CLEAR);
    bool have;
    u16 tool = ToolShown(sSkill, &have);
    Icon(CELL_HEAD, have ? tool : s->icon, 4, HEAD_Y);
    snprintf(b, sizeof b, "%s  Lv %u %s", s->name, lv, Life_RankName(lv));
    Text_Draw(24, HEAD_Y - 1, b, TC_GOLD);
    // where
    u8 w = Life_Where(sSkill);
    const char *msg = "";
    u8 col = TC_GREEN;
    if (w == LWHERE_NOT_BUILT) {
        msg = "Coming soon"; col = TC_MUTED;
    } else if (w == LWHERE_NO_STATION && s->game == LGAME_PERFORM) {
        msg = "No crowd here"; col = TC_RED;
    } else if (w == LWHERE_NO_STATION) {
        snprintf(b, sizeof b, "Needs a town %s%s", kStation[s->station], s->kit != ITEM_NONE ? " or kit" : "");
        msg = b; col = TC_RED;
    } else if (w == LWHERE_NO_NODE) {                   // Training has no node: no pet out
        msg = NodeMissing(s); col = TC_RED;
    } else if (w == LWHERE_AWAY) {
        msg = kNodeAway[s->node]; col = TC_GOLD;
    } else if (w == LWHERE_CHASED) {
        msg = "Being chased"; col = TC_RED;
    } else if (w == LWHERE_NO_TOOL) {                   // every action needs the skill's tool
        snprintf(b, sizeof b, "Needs a %s", s->tool);
        msg = b; col = TC_RED;
    } else if (s->station != 0xFF) {
        if (Life_UsingKit(sSkill))
            snprintf(b, sizeof b, "Using %s", gItems[s->kit].name);
        else
            snprintf(b, sizeof b, "%c%s here", kStation[s->station][0] - 32, kStation[s->station] + 1);   // (beta B55)
        msg = b;
    } else if (s->node != 0xFF) {
        msg = kNodeHere[s->node];
    }
    Text_SetSmall(true);
    Text_DrawRight(252, HEAD_Y + 9, msg, col);
    int barW = 252 - Text_Width(msg) - 8 - 24;          // the EXP bar gives way to the "where" line
    Text_SetSmall(false);
    if (barW > 96) barW = 96;
    if (barW < 32) barW = 32;
    u32 need = Life_ExpToNext(lv);
    Mg_Bar(24, HEAD_Y + 12, barW, 5, lv >= LIFE_MAX_LEVEL ? 100 : (int)(gLife.exp[sSkill] * 100 / need), TC_GREEN);
}

static void DrawList(void)
{
    char b[96];
    int rw = RowW(), nameW = LIST_X + rw - NAME_X;
    Text_FillRect(LIST_X - 2, LIST_Y - 1, LIST_W + 4, BAR_Y - LIST_Y - 1, TC_CLEAR);   // down to the bar: the home view's cards were left under the list
    bool small = false;
    for (int i = 0; i < sCount && !small; i++)
        small = Text_Width(RowName(i)) > nameW;
    for (int r = 0; r < ROWS; r++) {
        int i = sTop + r, y = LIST_Y + r * ROW_H;
        if (i >= sCount) {
            SubGfx_HideCell(CELL_ROW0 + r);
            continue;
        }
        if (i == sSel)
            Part_Plate(LIST_X - 1, y, rw + 2, ROW_H - 1, PC_WOOD, TC_GOLD);
        IconBig(CELL_ROW0 + r, RowItem(i), LIST_X + 1, y + 4, 1, false);   // over the row's pill
        snprintf(b, sizeof b, "%s", RowName(i));
        bool lvOk = gLife.level[sSkill] >= RowLv(i);
        u8 g = gLifeSkills[sSkill].game;
        bool ready = lvOk && (g != LGAME_STEPS || Life_RecipeBatches(sList[i]) > 0);
        u8 col = !lvOk ? TC_RED : ready ? TC_WHITE : TC_MUTED;
        u16 out = g == LGAME_STEPS ? gRecipes[sList[i]].out : ITEM_NONE;
        bool known = g != LGAME_STEPS || Life_RecipeKnown(sList[i]);
        if (out != ITEM_NONE && known && ready && gItems[out].rarity)
            col = Text_RarityColor(gItems[out].rarity);           // what it makes, in its rarity's colour
        if (g == LGAME_STEPS && gRecipes[sList[i]].book != ITEM_NONE) {     // a learned recipe: its book's
            if (!known)                                                    // rarity colour; one not learned yet: dim
                col = TC_MUTED;
            else if (ready && !gItems[out].rarity)
                col = Text_RarityColor(gItems[gRecipes[sList[i]].book].rarity);
        }
        if (g == LGAME_FARM) {
            int crop; u32 left; u8 pct;
            u8 st = Farm_State(SpotHere(), sList[i], &crop, &left, &pct);
            col = st == PLOT_RIPE ? TC_GOLD : st == PLOT_GROWING ? TC_WHITE : TC_MUTED;
        }
        // the name on the first line: one font for the whole list (the small one when the normal can't fit a name)
        Text_SetSmall(small);
        bool two = small && Text_Width(b) > nameW;
        if (two)
            Text_DrawWrappedN(NAME_X, y + 3, nameW, b, col, 2);
        else
            Text_Draw(NAME_X, y + (small ? 7 : 5), b, col);
        Text_SetSmall(false);
        // under it: the level it needs, and for gear its slot and whether it beats what you wear
        char sub[40] = "";
        if (g != LGAME_FARM)
            snprintf(sub, sizeof sub, "Lv %u", RowLv(i));
        size_t n = strlen(sub);
        if (g == LGAME_STEPS && !known)
            snprintf(sub + n, sizeof sub - n, " \x81 Not learned");
        else if (g == LGAME_LOCK)
            snprintf(sub + n, sizeof sub - n, " \x81 %lu in bag", (unsigned long)Inv_Count(sList[i]));
        else if (g == LGAME_PERFORM && !Perform_SongKnown(sList[i]))
            snprintf(sub + n, sizeof sub - n, " \x81 Not learned");
        else if (out != ITEM_NONE && gItems[out].type == ITYPE_EQUIP)
            snprintf(sub + n, sizeof sub - n, " \x81 %s", gSlotInfo[gItems[out].slot].name);
        Text_SetSmall(true);
        bool up = known && GearUp(out);
        int sx = Text_DrawEllipsis(NAME_X, y + 18, nameW - (up ? Text_Width("Upgrade") + 4 : 0), sub, lvOk ? TC_MUTED : TC_RED);
        if (up)
            Text_Draw(sx + 4, y + 18, "Upgrade", TC_GREEN);
        Text_SetSmall(false);
    }
    if (UiScroll_Needed(&sLs))
        UiScroll_DrawBar(&sLs);
    if (!sCount) {
        u8 g = gLifeSkills[sSkill].game;
        Text_DrawWrapped(LIST_X, LIST_Y + 2, LIST_W, g == LGAME_NONE ? "Not built yet." :
                         g == LGAME_TRAP ? "No creatures to track in this region." :
                         g == LGAME_FARM ? "Stand at a farm plot (towns, Fertile Fields)." :
                         g == LGAME_CARE ? "No pet out." : "Nothing here.", TC_MUTED);
    }
}

// the detail's item icons, so a tap on one opens its tooltip (UiTip)
#define DET_HITS 8
static struct { u16 item; s16 x, y, w, h; } sDetHit[DET_HITS];
static u8 sDetHits;

static void DetCell(u8 cell, u16 item, int x, int y)
{
    Icon(cell, item, x, y);
    if (sDetHits < DET_HITS)
        sDetHit[sDetHits++] = (typeof(sDetHit[0])){ item, (s16)x, (s16)y, (s16)(252 - x + 2), 18 };
}

// (beta B55: "30/3" read as a cut "30/30", names scrolled to "icky Yellow P") a recipe's ingredient:
// the name (small font if long) over how many are in the bag, the amount needed on the right
static int DrawNeed(int y, int cell, u16 item, u32 need, int step)
{
    char b[32], nm[40];
    u32 have = Inv_Count(item);
    DetCell(cell, item, DET_X, y - 1);
    snprintf(b, sizeof b, "x%lu", (unsigned long)need);
    Text_DrawRight(252, y, b, have >= need ? TC_GREEN : TC_RED);
    int w = 252 - DET_X - 18 - Text_Width(b) - 4;
    snprintf(nm, sizeof nm, "%s", gItems[item].name);
    if (Text_Width(nm) <= w) {
        Text_Draw(DET_X + 18, y - 1, nm, TC_WHITE);
    } else {
        Text_SetSmall(true);
        Text_DrawEllipsis(DET_X + 18, y + 1, w, nm, TC_WHITE);
        Text_SetSmall(false);
    }
    snprintf(b, sizeof b, "%lu in bag", (unsigned long)have);
    Text_SetSmall(true);
    Text_Draw(DET_X + 18, y + 10, b, TC_MUTED);
    Text_SetSmall(false);
    return y + step;
}

static int DrawIng(int y, int cell, u16 item, u32 need, bool showHave)
{
    char b[32];
    u32 have = Inv_Count(item);
    DetCell(cell, item, DET_X, y - 2);
    if (showHave)
        snprintf(b, sizeof b, "%lu/%lu", (unsigned long)have, (unsigned long)need);
    else
        snprintf(b, sizeof b, "x%lu", (unsigned long)need);
    Text_DrawRight(252, y, b, !showHave ? TC_WHITE : have >= need ? TC_GREEN : TC_RED);
    char nm[24];
    snprintf(nm, sizeof nm, "%s", gItems[item].name);
    Text_DrawFit(DET_X + 18, y, 252 - DET_X - 18 - Text_Width(b) - 4, nm, TC_WHITE);
    return y + 16;
}

// a recipe's ingredient on one 16 px line: the name (small font if long), "x3" in green when there's
// enough, red when not (beta B55: "30/3" read as a cut "30/30"). "(X)" beside it: the total in the bag;
// green counts the vault too when a keeper or the Croft Chest is on this map (life.c draws from it there)
static int DrawIngRow(int y, int cell, u16 item, u32 need)
{
    char b[24];
    DetCell(cell, item, DET_X, y - 2);
    u32 have = Inv_CountKin(item);
    u32 total = have + (Storage_Here() ? Storage_CountKin(item) : 0);
    snprintf(b, sizeof b, "x%lu (%lu)", (unsigned long)need, (unsigned long)have);
    Text_DrawRight(252, y, b, total >= need ? TC_GREEN : TC_RED);
    int w = 252 - DET_X - 18 - Text_Width(b) - 4;
    if (Text_Width(gItems[item].name) <= w) {
        Text_Draw(DET_X + 18, y, gItems[item].name, TC_WHITE);
    } else {
        Text_SetSmall(true);
        bool two = Text_Width(gItems[item].name) > w;
        Text_DrawWrappedN(DET_X + 18, two ? y - 2 : y + 2, w, gItems[item].name, TC_WHITE, 2);
        Text_SetSmall(false);
    }
    return y + 16;
}

static void DrawDetail(void)
{
    char b[48];
    Text_FillRect(DET_X - 2, LIST_Y - 1, 256 - DET_X + 2, BAR_Y - LIST_Y - 1, TC_CLEAR);
    for (int c = CELL_DET; c < CELL_ING0 + 4; c++)
        SubGfx_HideCell(c);
    sDetHits = 0;
    const LifeSkillDef *s = &gLifeSkills[sSkill];
    int y = LIST_Y;
    if (s->game == LGAME_NONE || !sCount) {
        Text_DrawWrapped(DET_X, y, 252 - DET_X, s->desc, TC_MUTED);
        return;
    }
    u16 k = sList[sSel];
    u8 lv = RowLv(sSel);
    if (s->game == LGAME_FARM) {
        int crop; u32 left; u8 pct;
        u8 st = Farm_State(SpotHere(), k, &crop, &left, &pct);
        if (st == PLOT_EMPTY) {
            Text_Draw(DET_X, y, "Plant a seed", TC_WHITE);
            y += 14;
            if (sSeed < 0 || !Inv_Count(gCrops[sSeed].seed)) {
                Text_DrawWrapped(DET_X, y, 252 - DET_X, "No seeds yet.", TC_MUTED);
                return;
            }
            const CropDef *c = &gCrops[sSeed];
            Text_Draw(DET_X, y + 2, "<", TC_GOLD);
            Text_DrawRight(252, y + 2, ">", TC_GOLD);
            DetCell(CELL_DET, c->seed, DET_X + 10, y);
            sDetHit[sDetHits - 1].w = 20;           // just the seed: the row's < > cycle the seeds
            snprintf(b, sizeof b, "x%lu", (unsigned long)Inv_Count(c->seed));
            Text_Draw(DET_X + 30, y + 2, b, TC_WHITE);
            y += 20;
            snprintf(b, sizeof b, "%s", gItems[c->crop].name);
            Text_Draw(DET_X, y, b, TC_WHITE);
            y += 12;
            FmtGrow(b, sizeof b, c->lv, c->minutes);
            Text_Draw(DET_X, y, b, gLife.level[LIFE_FARMING] >= c->lv ? TC_MUTED : TC_RED);
            return;
        }
        const CropDef *c = &gCrops[crop];
        DetCell(CELL_DET, c->crop, DET_X, y - 2);
        Text_Draw(DET_X + 18, y, gItems[c->crop].name, TC_WHITE);
        y += 16;
        if (st == PLOT_RIPE) {
            Text_Draw(DET_X, y, "Ready to harvest", TC_GOLD);
            return;
        }
        Mg_Bar(DET_X, y, 120, 6, pct, TC_GREEN);
        y += 10;
        FmtWait(b, sizeof b, "Ready in ", left);
        Text_Draw(DET_X, y, b, TC_WHITE);
        y += 12;
        bool watered = false;
        u8 care = 0;
        for (int i = 0; i < FARM_MAX_PLOTS; i++)
            if (gFarm[i].crop && gFarm[i].zone == gLevel.info->zone && gFarm[i].spot == SpotHere() && gFarm[i].plot == k) {
                watered = gFarm[i].watered;
                care = gFarm[i].care;
            }
        if (watered)
            snprintf(b, sizeof b, "Watered (%u%%)", care);
        Text_DrawWrapped(DET_X, y, 252 - DET_X, watered ? b : "Not watered", watered ? TC_GREEN : TC_MUTED);
        return;
    }
    if (s->game == LGAME_STEPS && !Life_RecipeKnown(k)) {     // a recipe book's: not learned yet
        const RecipeDef *r = &gRecipes[k];
        Text_Draw(DET_X, y, "Not learned", TC_MUTED);
        snprintf(b, sizeof b, "Lv %u", lv);
        Text_DrawRight(252, y, b, gLife.level[sSkill] >= lv ? TC_MUTED : TC_RED);
        y += 14;
        DetCell(CELL_DET, r->book, DET_X, y - 1);
        Text_SetSmall(true);
        Text_DrawEllipsis(DET_X + 18, y + 3, 252 - DET_X - 18, gItems[r->book].name, Text_RarityColor(gItems[r->book].rarity));
        Text_SetSmall(false);
        y += 21;
        for (int i = 0; i < r->inCount && i < 3; i++)
            y = DrawNeed(y, CELL_ING0 + i, gRecipeIn[r->inFirst + i].item, gRecipeIn[r->inFirst + i].count, 18);
        return;
    }
    if (s->game == LGAME_STEPS) {
        const RecipeDef *r = &gRecipes[k];
        u16 out = r->out;
        const ItemData *it = &gItems[out];
        // what it makes: the big icon (tap: its tooltip), the name in its rarity's colour
        IconBig(CELL_DET, out, DET_X, y, 1, false);
        if (sDetHits < DET_HITS)
            sDetHit[sDetHits++] = (typeof(sDetHit[0])){ out, DET_X, (s16)y, (s16)(252 - DET_X + 2), 26 };
        u8 rc = it->rarity ? Text_RarityColor(it->rarity) : TC_WHITE;
        int nw = 252 - DET_X - 28;
        if (Text_Width(it->name) <= nw) {
            Text_Draw(DET_X + 28, y, it->name, rc);
        } else {
            Text_SetSmall(true);
            Text_DrawEllipsis(DET_X + 28, y + 2, nw, it->name, rc);
            Text_SetSmall(false);
        }
        if (r->yieldMin == r->yieldMax)
            snprintf(b, sizeof b, "Makes %u", r->yieldMin);
        else
            snprintf(b, sizeof b, "Makes %u-%u", r->yieldMin, r->yieldMax);
        Text_SetSmall(true);
        Text_Draw(DET_X + 28, y + 13, b, TC_MUTED);
        snprintf(b, sizeof b, "Lv %u", lv);
        Text_DrawRight(252, y + 13, b, gLife.level[sSkill] >= lv ? TC_MUTED : TC_RED);
        {   // the recipe's band: orange above the craft's level, yellow near it, green mastered
            int band = Mg_RecipeBand(k), dx = 252 - Text_Width(b) - 7;
            u8 dc = band == 2 ? TC_LEGEND : band == 1 ? TC_GOLD : TC_GREEN;
            Text_FillRect(dx, y + 16, 4, 2, dc);
            Text_FillRect(dx + 1, y + 15, 2, 4, dc);
        }
        Text_SetSmall(false);
        y += 27;
        int ing = r->inCount < 4 ? r->inCount : 4;
        int room = (BAR_Y - 3) - y - ing * 16;      // what's left over the ingredients, in small lines
        if (it->type == ITYPE_EQUIP && room >= 9) { // gear: its slot and level, then its stats against what you wear
            static u8 st[ENH_MAX_LINES], up[ENH_MAX_LINES], wst[ENH_MAX_LINES], wup[ENH_MAX_LINES];
            static s32 val[ENH_MAX_LINES], wval[ENH_MAX_LINES];
            u8 slot = Player_SlotFor(out);
            u16 worn = gPlayer.equip[slot];
            int n = Enh_ItemStats(out, NULL, st, val, up, ENH_MAX_LINES);
            int wn = worn != ITEM_NONE ? Enh_ItemStats(worn, &gPlayer.equipEnh[slot], wst, wval, wup, ENH_MAX_LINES) : 0;
            Text_SetSmall(true);
            int sx = Text_Draw(DET_X, y, UiCard_GearKind(it), TC_MUTED);   // (a weapon's type)
            if (GearUp(out))
                Text_Draw(sx + 4, y, "Upgrade", TC_GREEN);
            if (it->reqLevel) {
                snprintf(b, sizeof b, "Lv %u", it->reqLevel);
                Text_DrawRight(252, y, b, gPlayer.level >= it->reqLevel ? TC_MUTED : TC_RED);
            }
            y += 9;
            room -= 9;
            for (int i = 0; i < n && room >= 9; i++) {   // "+12 ATT (+4)": the change against what you wear
                snprintf(b, sizeof b, "+%ld%s %s", (long)val[i], Stat_IsPct(st[i]) ? "%" : "", gStatLabel[st[i]]);
                int xx = Text_Draw(DET_X, y, b, TC_WHITE);
                s32 d = val[i];
                for (int j = 0; j < wn; j++)
                    if (wst[j] == st[i])
                        d -= wval[j];
                if (d && worn != ITEM_NONE) {
                    snprintf(b, sizeof b, "(%+ld)", (long)d);
                    Text_Draw(xx + 3, y, b, d > 0 ? TC_GREEN : TC_RED);
                }
                y += 9;
                room -= 9;
            }
            Text_SetSmall(false);
            y += 2;
        } else if (it->type != ITYPE_EQUIP && room >= 11) {   // a potion, a meal: what it does
            char use[48];
            Player_UseText(out, use, sizeof use);
            if (use[0] && strcmp(use, "-")) {
                Text_SetSmall(true);
                Text_DrawEllipsis(DET_X, y, 252 - DET_X, use, TC_GREEN);
                Text_SetSmall(false);
                y += 11;
            }
        }
        for (int i = 0; i < ing; i++)
            y = DrawIngRow(y + 2, CELL_ING0 + i, gRecipeIn[r->inFirst + i].item, gRecipeIn[r->inFirst + i].count) - 2;
        if (y + 9 <= BAR_Y - 3) {
            strcpy(b, "Steps: ");                   // (beta B46: a bare "Chop" over Make read as a stray label)
            for (int i = 0; i < 3 && r->steps[i] != STEP_NONE; i++) {
                if (i) strcat(b, " > ");
                int st = r->steps[i];                   // tailoring plays its own games: named as they are
                strcat(b, r->skill != LIFE_TAILORING ? kStepName[st] : st == STEP_CHOP ? "Cut" : st == STEP_PRY ? "Stretch"
                          : st == STEP_STITCH ? "Sew" : kStepName[st]);
            }
            Text_SetSmall(true);
            Text_DrawFit(DET_X, y + 1, 252 - DET_X, b, TC_MUTED);
            Text_SetSmall(false);
        }
    } else if (s->game == LGAME_PERFORM) {         // a song: its level, its buff, its tempo
        u16 bf = Perform_SongBuff(k);
        DetCell(CELL_DET, bf, DET_X, y - 2);
        Text_DrawFit(DET_X + 18, y, 252 - DET_X - 18, Perform_SongName(k), TC_GOLD);
        y += 16;
        int band = Perform_SongBand(k);                 // a sung song brings the band
        if (band)
            snprintf(b, sizeof b, "Lv %u  %d bpm \x81 %s", lv, Perform_SongBpm(k), band == 2 ? "Sung + band" : "Band");
        else
            snprintf(b, sizeof b, "Lv %u  %d notes  %d bpm", lv, Perform_SongNotes(k), Perform_SongBpm(k));
        Text_SetSmall(true);
        Text_Draw(DET_X, y + 1, b, gLife.level[sSkill] >= lv ? TC_MUTED : TC_RED);
        Text_SetSmall(false);
        y += 14;
        const ItemData *d = &gItems[bf];                 // the buff a good performance gives
        int n = snprintf(b, sizeof b, "Inspired:");   // (one line, the small font when it's long: it ran off the panel)
        for (int i = 0; i < 2 && d->use->buffAmt[i] && d->use->buffStat[i] < STAT_COUNT && n < (int)sizeof b; i++)
            n += snprintf(b + n, sizeof b - n, "%s %s +%d%%", i ? "," : "", gStatLabel[d->use->buffStat[i]], d->use->buffAmt[i]);
        Text_SetSmall(Text_Width(b) > 252 - DET_X);
        Text_DrawFit(DET_X, y + (Text_LineH() < TEXT_LINE_H ? 2 : 0), 252 - DET_X, b, TC_GREEN);
        Text_SetSmall(false);
        y += 14;
        u16 inst = Life_ToolOn(sSkill);
        if (inst && inst != ITEM_NONE) {                // (worn, it is not in the bag; the line never showed)
            DetCell(CELL_ING0, inst, DET_X, y - 2);
            snprintf(b, sizeof b, "%s \x81 %s", gItems[inst].name, Perform_StyleName(inst));   // the style it plays
            Text_DrawFit(DET_X + 22, y, 252 - DET_X - 22, b, TC_WHITE);
            y += 16;
        }
        u16 sh = Perform_SongSheet(k);                  // not learned: its sheet, and how many are in the bag
        if (!Perform_SongKnown(k) && sh != ITEM_NONE) {
            DetCell(CELL_ING0 + 1, sh, DET_X, y - 2);
            snprintf(b, sizeof b, "Sheet Music x%lu", (unsigned long)Inv_Count(sh));
            Text_DrawFit(DET_X + 22, y, 252 - DET_X - 22, b, Inv_Count(sh) ? TC_GOLD : TC_RED);
        }
    } else if (s->game == LGAME_LOCK) {            // a coffer: how many, its level, its card text
        DetCell(CELL_DET, k, DET_X, y - 2);
        Text_DrawFit(DET_X + 18, y, 252 - DET_X - 18, gItems[k].name, Text_RarityColor(gItems[k].rarity));
        y += 16;
        snprintf(b, sizeof b, "Lv %u  %lu in bag", lv, (unsigned long)Inv_Count(k));
        Text_Draw(DET_X, y, b, gLife.level[sSkill] >= lv ? TC_MUTED : TC_RED);
        y += 14;
        u16 pick = Life_ToolOn(sSkill);              // the lockpick
        if (pick && pick != ITEM_NONE) {
            DetCell(CELL_ING0, pick, DET_X, y - 2);
            Text_DrawFit(DET_X + 22, y, 252 - DET_X - 22, gItems[pick].name, TC_WHITE);
            y += 16;
        }
        u16 key = Coffer_KeyFor(k);                  // the key that would open it outright
        if (key != ITEM_NONE) {
            DetCell(CELL_ING0 + 1, key, DET_X, y - 2);
            snprintf(b, sizeof b, "%s x%lu", gItems[key].name, (unsigned long)Inv_Count(key));
            Text_SetSmall(Text_Width(b) > 252 - DET_X - 22);
            Text_DrawFit(DET_X + 22, y + (Text_LineH() < TEXT_LINE_H ? 2 : 0), 252 - DET_X - 22, b, TC_GOLD);
            Text_SetSmall(false);
            y += 16;
        }
        Text_SetSmall(true);                         // (the card text under two tool lines: the small font)
        Text_DrawWrapped(DET_X, y, 252 - DET_X, Item_Desc(k), TC_MUTED);
        Text_SetSmall(false);
    } else if (s->game == LGAME_TRAP) {
        const TrapDef *t = &gTraps[k];
        snprintf(b, sizeof b, "Lv %u  caught %u", lv, gLife.trapCatches[k]);
        Text_Draw(DET_X, y, b, gLife.level[sSkill] >= lv ? TC_MUTED : TC_RED);
        y += 14;
        const PetDef *pd = Pet_Allowed() ? Pet_Def(k) : NULL;
        if (pd && Pet_Tamed(k)) {                   // a tamed pet: its perk instead of bait / loot
            Text_Draw(DET_X, y, Pet_Active() != k ? "Pet: at home" : Pet_Out() ? "Pet: guarding a floor" : "Pet: with you",
                      TC_GREEN);
            y += 12;
            y += 11 * Text_DrawWrapped(DET_X, y, 252 - DET_X, pd->perk, TC_WHITE) + 3;
            snprintf(b, sizeof b, "Attacks for %u%%", pd->attackPct);
            Text_Draw(DET_X, y, b, TC_MUTED);
            return;
        }
        if (pd) {                                   // Hunter: how close it is to taming
            bool lvOk = gLife.level[sSkill] >= lv + PET_LV_OVER;
            if (Pet_CanTame(k))
                snprintf(b, sizeof b, "Ready to tame");
            else
                snprintf(b, sizeof b, "Tame: %u/%u, Lv %u", gLife.trapCatches[k] < PET_CATCHES ? gLife.trapCatches[k] : PET_CATCHES,
                         PET_CATCHES, lv + PET_LV_OVER);
            Text_Draw(DET_X, y, b, Pet_CanTame(k) ? TC_GOLD : lvOk ? TC_MUTED : TC_RED);
            y += 12;
        }
        Text_Draw(DET_X, y, "Bait", TC_MUTED);
        y += 12;
        for (int i = 0; i < t->baitCount && i < 1; i++)
            y = DrawIng(y, CELL_ING0, gTrapItems[t->baitFirst + i].item, gTrapItems[t->baitFirst + i].count, true);
        Text_Draw(DET_X, y, "Loot", TC_MUTED);
        y += 12;
        for (int i = 0; i < t->lootCount && i < (pd ? 1 : 2); i++)
            y = DrawIng(y, CELL_ING0 + 1 + i, gTrapItems[t->lootFirst + i].item, gTrapItems[t->lootFirst + i].count, false);
        u32 wait = Life_TrapWait((u8)k);
        if (wait)
            FmtWait(b, sizeof b, "Back in ", wait);
        else
            snprintf(b, sizeof b, "Ready to track");
        Text_Draw(DET_X, BAR_Y - 13, b, wait ? TC_RED : TC_GREEN);
    } else {
        const GatherDef *g = &gGather[k];
        IconBig(CELL_DET, g->item, DET_X, y, 1, false);
        if (sDetHits < DET_HITS)
            sDetHit[sDetHits++] = (typeof(sDetHit[0])){ g->item, DET_X, (s16)y, (s16)(252 - DET_X + 2), 26 };
        Text_SetSmall(Text_Width(gItems[g->item].name) > 252 - DET_X - 32);
        Text_DrawWrappedN(DET_X + 32, y + 4, 252 - DET_X - 32, gItems[g->item].name, Text_RarityColor(gItems[g->item].rarity), 2);
        Text_SetSmall(false);
        y += 30;
        snprintf(b, sizeof b, "Lv %u  difficulty %u/5", lv, g->difficulty);
        Text_Draw(DET_X, y, b, gLife.level[sSkill] >= lv ? TC_MUTED : TC_RED);
        y += 14;
        Text_DrawWrapped(DET_X, y, 252 - DET_X, s->game == LGAME_FISH ?
                         "What bites is random. Fishing zones hold rarer fish." :
                         s->game == LGAME_HERB ? "What grows is random. Sometimes you find seeds." :
                         s->game == LGAME_LOG ? "What you fell is random. Old forests hold rare timber." :
                         "What you find is random. Mines hold rarer ore.", TC_MUTED);
    }
}

// Quick: a gathering spot, a growing plot or a trail (not a pet's button)
static bool QuickShown(void)
{
    u8 g = gLifeSkills[sSkill].game;
    if (Quick_Is((u8)sSkill))
        return true;
    if (g == LGAME_FARM && sCount) {
        int crop; u32 left; u8 pct;
        return Farm_State(SpotHere(), sList[sSel], &crop, &left, &pct) == PLOT_GROWING;
    }
    return g == LGAME_TRAP && sCount && !PetAction();
}

// Farming away from a plot, or at one with nothing to water: every plot at once
static bool HandsShown(void) { return gLifeSkills[sSkill].game == LGAME_FARM && !QuickShown(); }

static bool AutoShown(void)
{
    return gLifeSkills[sSkill].game == LGAME_STEPS && sCount && !PetAction() && Life_RecipeMade(sList[sSel]);
}

// the Auto icon: two arrows chasing round (11 x 11), drawn on the text layer
static void AutoIcon(int x, int y, u8 color)
{
    static const char *const kIcon[11] = {
        "...XXXX....",
        "..X....X.X.",
        ".X......XX.",
        "X.....XXXX.",
        "X..........",
        "X.........X",
        "..........X",
        ".XXXX.....X",
        ".XX......X.",
        ".X.X....X..",
        "....XXXX...",
    };
    for (int j = 0; j < 11; j++)
        for (int i = 0; i < 11; i++)
            if (kIcon[j][i] == 'X')
                Text_FillRect(x + i, y + j, 1, 1, color);
}

static void AutoButton(void)
{
    bool run = Quick_CraftRecipe() >= 0 && Quick_CraftRecipe() == sList[sSel], on = CanStart() || run;
    Part_Plate(AUTO_X, BAR_Y, AUTO_W, 15, run || on ? PC_BRASS : PC_WOOD, run ? TC_GREEN : on ? TC_GOLD : PC_BRASS);
    AutoIcon(AUTO_X + (AUTO_W - 11) / 2, BAR_Y + 2, on || run ? TC_WHITE : TC_MUTED);
    if (run)                                        // how far this batch has come
        Text_FillRect(AUTO_X + 3, BAR_Y + 13, (AUTO_W - 6) * Quick_Pct() / 100, 2, TC_GREEN);
}

// ----
// Make N opens a slider in the bar: drag it (or Left / Right, Up / Down by 10) from 1 to what the bag pays
// for, then Make N starts that many; Back closes it.
#define SLD_X   10
#define SLD_W   112
#define SLD_GO  130                 // the Make n button
#define SLD_GOW 62
static bool sPicking;
static u16 sPickN, sPickMax, sPickRecipe;

static int SldKnob(void) { return SLD_X + (sPickMax > 1 ? (sPickN - 1) * (SLD_W - 8) / (sPickMax - 1) : 0); }

static void DrawSlider(void)
{
    char b[16];
    Text_FillRect(0, BAR_Y - 2, UI_BACKP_X - 2, 20, TC_CLEAR);
    Text_FillRect(SLD_X - 1, BAR_Y + 6, SLD_W + 2, 5, PC_WOOD);
    Text_FillRect(SLD_X, BAR_Y + 7, SLD_W, 3, TC_SHADOW);                  // the track, filled up to the knob
    Text_FillRect(SLD_X, BAR_Y + 7, SldKnob() - SLD_X + 4, 3, TC_GOLD);
    int k = SldKnob();
    Part_Plate(k, BAR_Y, 8, 15, PC_BRASS, TC_GOLD);
    snprintf(b, sizeof b, "Make %u", sPickN);
    Part_Button(SLD_GO, BAR_Y, SLD_GOW, b, true, 0);
}

static void PickOpen(u16 recipe, u16 max)
{
    sPicking = true;
    sPickRecipe = recipe;
    sPickN = sPickMax = max;
    DrawSlider();
}

static void PickSet(int n)
{
    n = clamp_s32(n, 1, sPickMax);
    if (n != sPickN) {
        sPickN = (u16)n;
        DrawSlider();
    }
}

static void Small(int x, int w, const char *str, bool set)  // a small brass button; set: it narrows the list
{
    Text_FillRect(x + 1, BAR_Y + 15, w - 1, 1, PC_DARK);
    Part_Plate(x, BAR_Y, w, 15, set ? PC_BRASS : PC_WOOD, TC_GOLD);
    Part_SmallC(x + w / 2, BAR_Y + 4, str, TC_WHITE);
    Stop(x, BAR_Y, w);
}

static void DrawBar(void)
{
    sPicking = false;                               // (a redraw: the list or the recipe changed)
    Text_FillRect(0, BAR_Y - 2, 256, 20, TC_CLEAR);
    sStops = 0;
    u8 g = gLifeSkills[sSkill].game;
    if (g == LGAME_STEPS)                           // All / Ready
        {
        Small(FILT_X, FILT_W, sReady ? "Ready" : "All", sReady);
        Small(FPILL_X, FPILL_W, "Filter", FilterAny());
    }
    if (g != LGAME_NONE) {
        const char *lbl = g == LGAME_FISH ? "Cast" : g == LGAME_MINE ? "Mine" : g == LGAME_TRAP ? "Track" :
                          g == LGAME_LOG ? "Chop" : g == LGAME_HERB || g == LGAME_LOCK ? "Pick" :
                          g == LGAME_CARE ? "Care" :                // (it said "Make")
                          g == LGAME_PERFORM ? (sCount && !Perform_SongKnown(sList[sSel]) ? "Learn" : "Play") : "Make";
        if (g == LGAME_FARM) {
            int crop; u32 left; u8 pct;
            u8 st = sCount ? Farm_State(SpotHere(), sList[sSel], &crop, &left, &pct) : PLOT_EMPTY;
            lbl = st == PLOT_RIPE ? "Harvest" : st == PLOT_GROWING ? (CanStart() ? "Water" : "Growing") : "Plant";
        }
        static const char *const kPetLbl[5] = { NULL, "Tame", "Take along", "Send home", NULL };
        kPetLbl4 = Pet_Out() ? "Call back" : "Send out";
        if (PetAction())
            lbl = PetAction() == 4 ? kPetLbl4 : kPetLbl[PetAction()];
        if (g == LGAME_STEPS) {
            Button(START_X, START_W, lbl, CanStart(), true);
            u16 n = CanStart() ? Mg_RecipeMax(sList[sSel]) : 0;
            char b[16];
            snprintf(b, sizeof b, "Make %u", n);
            bool au = AutoShown();
            Button(ALL_X, au ? ALL_WA : ALL_W, n > 1 ? b : "Make all", n > 1, true);
            if (au) {
                AutoButton();
                Stop(AUTO_X, BAR_Y, AUTO_W);
            }
        } else {
            Button(GATH_X, GATH_W, lbl, CanStart(), true);
            if (g == LGAME_LOCK) {                  // a skeleton key: open it outright
                u16 key = sCount ? Coffer_KeyFor(sList[sSel]) : ITEM_NONE;
                char kb[16];
                snprintf(kb, sizeof kb, "Key x%lu", key != ITEM_NONE ? (unsigned long)Inv_Count(key) : 0ul);
                Button(QUICK_X, QUICK_W, key != ITEM_NONE ? kb : "Key", key != ITEM_NONE && Inv_Count(sList[sSel]), false);
            } else if (HandsShown()) {
                Button(QUICK_X, QUICK_W, "All plots", true, false);
            } else if (QuickShown()) {
                int sp = Quick_SpeedPct(sSkill);      // faster with the skill's level: "Quick x1.5"
                char q[24];
                if (sp > 100)
                    snprintf(q, sizeof q, "Quick x%d.%d", sp / 100, sp % 100 / 10);
                Button(QUICK_X, QUICK_W, sp > 100 ? q : "Quick", CanStart(), false);
            }
        }
    }
    Part_Button(UI_BACKP_X, BAR_Y, UI_BACKP_W, "Back", true, TC_RED);
    StopRing();
}

// why Start is refused: the first thing missing
static const char *Refusal(char *b, int n)
{
    const LifeSkillDef *s = &gLifeSkills[sSkill];
    u16 k = sCount ? sList[sSel] : 0;
    if (PetAction() == 2)
        return "Swap pets in towns";
    if (s->game == LGAME_STEPS && sCount && !Life_RecipeKnown(k))
        return "Not learned";
    if (s->game == LGAME_PERFORM && sCount && !Perform_SongKnown(k))
        return "Not learned";
    switch (Life_Where(sSkill)) {
    case LWHERE_OK:
        break;
    case LWHERE_NOT_BUILT:
        return "Coming soon";
    case LWHERE_NO_STATION:
        if (s->game == LGAME_PERFORM)
            return "No crowd here";
        snprintf(b, n, "Needs a town %s%s", kStation[s->station], s->kit != ITEM_NONE ? " or kit" : "");
        return b;
    case LWHERE_NO_NODE:
        return NodeMissing(s);
    case LWHERE_AWAY:
        return kNodeAway[s->node];
    case LWHERE_NO_TOOL:
        snprintf(b, n, "Needs a %s", s->tool);
        return b;
    default:
        return "Being chased";
    }
    if (s->game == LGAME_FARM) {
        int crop; u32 left; u8 pct;
        if (!sCount)
            return "No farm plots here";
        if (Farm_State(SpotHere(), k, &crop, &left, &pct) == PLOT_GROWING) {
            FmtWait(b, n, "Watered. Ready in ", left);
            return b;
        }
        if (sSeed < 0 || !Inv_Count(gCrops[sSeed].seed))
            return "No seeds";
        snprintf(b, n, "Needs %s Lv %u", s->name, gCrops[sSeed].lv);
        return b;
    }
    if (!sCount)
        return "Nothing here";
    if (gLife.level[sSkill] < RowLv(sSel)) {
        if (s->game == LGAME_LOCK) {
            snprintf(b, n, "Needs Lockpicking %u", RowLv(sSel));
            return b;
        }
        snprintf(b, n, "Needs %s Lv %u", s->name, RowLv(sSel));
        return b;
    }
    if (s->game == LGAME_STEPS) {
        const RecipeDef *r = &gRecipes[k];
        for (int i = 0; i < r->inCount; i++) {
            const ItemStack *in = &gRecipeIn[r->inFirst + i];
            u32 have = Inv_CountKin(in->item) + (Storage_Here() ? Storage_CountKin(in->item) : 0);   // (as Life_RecipePay)
            if (have < in->count) {
                snprintf(b, n, "%s %lu/%u", gItems[in->item].name, (unsigned long)have, in->count);
                return b;
            }
        }
        if (!Mg_RecipeRoom(k))
            return "Equip bag full";
    }
    if (s->game == LGAME_LOCK && !Inv_Count(k))
        return "None in the bag";
    if (s->game == LGAME_TRAP) {
        u32 wait = Life_TrapWait((u8)k);
        if (wait) {
            FmtWait(b, n, "Back in ", wait);
            return b;
        }
        const TrapDef *d = &gTraps[k];
        for (int i = 0; i < d->baitCount; i++) {
            const ItemStack *in = &gTrapItems[d->baitFirst + i];
            if (Inv_Count(in->item) < in->count) {
                snprintf(b, n, "Bait: %s %lu/%u", gItems[in->item].name, (unsigned long)Inv_Count(in->item), in->count);
                return b;
            }
        }
    }
    return "Nothing here";
}

static void DrawSkill(void)
{
    HideCells();
    BuildList();
    DrawHeader();
    DrawList();
    DrawDetail();
    DrawBar();
}

// ------------------------------------------------------------------ the filter's page (the loot filter's look)

#define FL_X    6
#define FC_X    52
#define FROW_H  16
#define FY_STAT 58                      // two rows of eight
#define FY_SLOT (FY_STAT + 2 * FROW_H)  // two rows of five
#define FY_TYPE (FY_SLOT + 2 * FROW_H)
#define FY_LVL  (FY_TYPE + FROW_H)
#define FY_SHOW (FY_LVL + FROW_H)
#define FSTAT_W 25
#define FSLOT_W 40
#define FTYPE_W 67
#define FLVL_W  50
#define FRESET_W 54

static void Chip(int x, int y, int w, const char *str, bool on)
{
    Part_Plate(x, y, w, 14, on ? PC_BRASS : PC_WOOD, on ? TC_GOLD : PC_BRASS);
    Text_DrawCentered(x + w / 2, y + 3, str, on ? TC_WHITE : PC_FOLD);
}

static void DrawFilter(void)
{
    const LifeFilter *f = &sFilter[sSkill];
    char b[32];
    HideCells();
    BuildList();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Part_Paper(2, 54, 251, 114);
    snprintf(b, sizeof b, "%s filter", gLifeSkills[sSkill].name);
    Text_Draw(FL_X, 43, b, TC_GOLD);
    snprintf(b, sizeof b, sCount == 1 ? "%u recipe" : "%u recipes", sCount);
    Text_DrawRight(250, 43, b, sCount ? TC_WHITE : TC_RED);
    Text_SetSmall(true);
    Text_SetFlat(true);
    Text_Draw(FL_X, FY_STAT + 3, "Stats", PC_INK);
    Text_SetFlat(false);
    for (int k = 0; k < FSTATS; k++)
        Chip(FC_X + (k % 8) * FSTAT_W, FY_STAT + (k / 8) * FROW_H, FSTAT_W - 1, kFStat[k].name, (f->stats >> k) & 1);
    Text_SetFlat(true);
    Text_Draw(FL_X, FY_SLOT + 3, "Slot", PC_INK);
    Text_SetFlat(false);
    for (int k = 0; k < FSLOTS; k++)
        Chip(FC_X + (k % 5) * FSLOT_W, FY_SLOT + (k / 5) * FROW_H, FSLOT_W - 1, kFSlot[k], (f->slots >> k) & 1);
    Text_SetFlat(true);
    Text_Draw(FL_X, FY_TYPE + 3, "Type", PC_INK);
    Text_SetFlat(false);
    for (int k = 0; k < 3; k++)
        Chip(FC_X + k * FTYPE_W, FY_TYPE, FTYPE_W - 1, kFType[k], (f->types >> k) & 1);
    Text_SetFlat(true);
    Text_Draw(FL_X, FY_LVL + 3, "Level", PC_INK);
    Text_SetFlat(false);
    for (int k = 0; k < LOOT_RANGES; k++)
        Chip(FC_X + k * FLVL_W, FY_LVL, FLVL_W - 1, LootFilter_RangeName((u8)k), f->range == k);
    Text_SetFlat(true);
    Text_Draw(FL_X, FY_SHOW + 3, "Only", PC_INK);
    Text_SetFlat(false);
    Chip(FC_X, FY_SHOW, FTYPE_W - 1, "My class", f->mine);
    Chip(FC_X + FTYPE_W, FY_SHOW, FTYPE_W - 1, "Upgrades", f->up);
    Chip(FC_X + 2 * FTYPE_W, FY_SHOW, FTYPE_W - 1, "Can make now", sReady);
    Text_SetSmall(false);
    Part_Button(FL_X, BAR_Y, FRESET_W, "Show all", FilterAny() || sReady, 0);
    Part_Button(UI_BACKP_X, BAR_Y, UI_BACKP_W, "Back", true, TC_RED);
}

// the chip of a row of `per` at (FC_X, y), w px apart, `rows` rows: its index, -1 none
static int ChipAt(const UiTouch *t, int y, int rows, int per, int w, int n)
{
    if (t->x < FC_X || t->x >= FC_X + per * w || t->y < y - 1 || t->y >= y - 1 + rows * FROW_H)
        return -1;
    int k = (t->y - y + 1) / FROW_H * per + (t->x - FC_X) / w;
    return k < n ? k : -1;
}

static void CloseFilter(void)
{
    sFiltPage = false;
    Bench(false);
    DrawSkill();
}

static void FilterTouch(const UiTouch *t)
{
    LifeFilter *f = &sFilter[sSkill];
    int k;
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (Ui_In(t->x, t->y, FL_X, BAR_Y - 2, FRESET_W, 20)) {
        *f = (LifeFilter){ 0 };
        sReady = false;
    } else if ((k = ChipAt(t, FY_STAT, 2, 8, FSTAT_W, FSTATS)) >= 0) {
        f->stats ^= (u16)(1 << k);
    } else if ((k = ChipAt(t, FY_SLOT, 2, 5, FSLOT_W, FSLOTS)) >= 0) {
        f->slots ^= (u16)(1 << k);
    } else if ((k = ChipAt(t, FY_TYPE, 1, 3, FTYPE_W, 3)) >= 0) {
        f->types ^= (u8)(1 << k);
    } else if ((k = ChipAt(t, FY_LVL, 1, LOOT_RANGES, FLVL_W, LOOT_RANGES)) >= 0) {
        f->range = (u8)k;
    } else if ((k = ChipAt(t, FY_SHOW, 1, 3, FTYPE_W, 3)) >= 0) {
        if (k == 0)      f->mine = !f->mine;
        else if (k == 1) f->up = !f->up;
        else             sReady = !sReady;
    } else {
        return;
    }
    sTop = sSel = 0;
    DrawFilter();
}

// ------------------------------------------------------------------ page

static void Open(void)
{
    sFiltPage = false;
    sWasHere = sSkill >= 0 && Life_Where((u8)sSkill) == LWHERE_OK;
    SubGfx_Acquire();
    SubGfx_UseBig();                    // 24 px icons in the lists and the recipe's output
    sHold.on = false;
    Focus_Reset();
    Bench(sSkill < 0);
    if (sSkill >= 0)
        DrawSkill();                    // back from a minigame: stay on that skill
    else
        DrawGrid();
}

static void Close(void)
{
    sIconsLater = false;
    Text_SetShop(false);
    SubGfx_TreeIconsFree();
    SubGfx_Release();
}

static void Start(void)
{
    u8 g = gLifeSkills[sSkill].game;
    int pa = PetAction();
    if (pa == 4) {
        Pet_Toggle();
        DrawSkill();
        return;
    }
    if (pa) {
        int t = sList[sSel];
        char b[48];
        if (pa == 1 && Pet_Tame(t))
            snprintf(b, sizeof b, "%s is now your pet", gMobNames[gTraps[t].species]);
        else if (pa == 2 && Pet_SetActive(t))
            snprintf(b, sizeof b, "%s comes along", gMobNames[gTraps[t].species]);
        else if (pa == 3 && Pet_SetActive(-1))
            snprintf(b, sizeof b, "%s went home", gMobNames[gTraps[t].species]);
        else
            snprintf(b, sizeof b, "Couldn't do that here");
        Ui_Toast(b, pa == 3 ? TC_MUTED : TC_GOLD);
        DrawSkill();
        return;
    }
    if (g == LGAME_FISH)
        Mg_StartFish();
    else if (g == LGAME_MINE || g == LGAME_LOG || g == LGAME_HERB)
        Mg_StartGather((u8)sSkill);
    else if (g == LGAME_FARM) {
        int spot = SpotHere(), plot = sList[sSel], crop;
        u32 left; u8 pct;
        u8 st = Farm_State(spot, plot, &crop, &left, &pct);
        char b[88];
        if (st == PLOT_EMPTY) {
            if (Farm_Plant(spot, plot, sSeed)) {
                Sfx_Play(SND_PICKUP);
                snprintf(b, sizeof b, "Planted %s", gItems[gCrops[sSeed].seed].name);
                Ui_Toast(b, TC_GREEN);
                FixSeed();
            } else {
                Ui_Toast("Couldn't plant here", TC_RED);
            }
        } else if (st == PLOT_GROWING) {
            Mg_StartWater(spot, plot);
            return;
        } else {
            u16 item, n, seeds;
            u32 exp;
            if (Farm_Harvest(spot, plot, &item, &n, &seeds, &exp)) {
                bool up = Life_AddExp(LIFE_FARMING, exp);
                Sfx_Play(up ? SND_LEVELUP : SND_QUEST_DONE);
                snprintf(b, sizeof b, up ? "+%u %s  Farming Lv up" : "+%u %s%s", n, gItems[item].name,
                         up ? "" : seeds ? " +seeds" : "");
                Ui_Toast(b, TC_GOLD);
            }
        }
        Save_RequestSoon();
        DrawSkill();
    }
    else if (g == LGAME_STEPS)
        Mg_StartRecipe(sList[sSel]);
    else if (g == LGAME_TRAP)
        Mg_StartTrap((u8)sList[sSel]);
    else if (g == LGAME_LOCK)                       // the coffer's own checks (level, key, room), then Pins
        MysteryBox_Use(sList[sSel]);
    else if (g == LGAME_PERFORM && !Perform_SongKnown(sList[sSel])) {   // its sheet: learn it here
        Perform_LearnSheet(Perform_SongSheet(sList[sSel]));
        DrawSkill();
    } else if (g == LGAME_PERFORM)                  // a song
        Mg_StartPerform(sList[sSel]);
}

static void Update(const UiTouch *t0)
{
    UiTouch press = *t0;
    const UiTouch *t = &press;
    if (sSkill >= 0 && !sFiltPage && !sPicking && sStops && !press.down && !press.held) {
        if (gUiNav & (KEY_LEFT | KEY_RIGHT)) {
            sStopAt = (u8)((sStopAt + (gUiNav & KEY_RIGHT ? 1 : sStops - 1)) % sStops);
            DrawBar();
        } else if ((gUiNav & KEY_A) && sStopAt < sStops) {
            press.down = true;
            press.x = sStop[sStopAt].x + sStop[sStopAt].w / 2;
            press.y = sStop[sStopAt].y + 7;
        }
    }
    if (sIconsLater) {                              // the new view's text is on the screen: its icons
        sIconsLater = false;
        if (sSkill < 0)
            DrawGrid();
        else if (!sFiltPage)
            DrawSkill();
    }
    // walked off the gathering spot: back to the main screen
    if (sSkill >= 0 && gLifeSkills[sSkill].node != 0xFF) {
        u8 w = Life_Where((u8)sSkill);
        if (w == LWHERE_OK)
            sWasHere = true;
        else if (w == LWHERE_AWAY && sWasHere) {
            sWasHere = false;
            sSkill = -1;
            Ui_GoHome();
            return;
        }
    }
    if (sFiltPage) {
        if (t->down)
            FilterTouch(t);
        return;
    }
    if (sSkill < 0) {
        WallUpdate(t);
        return;
    }
    if (sPicking) {                                 // the Make n slider
        if (sSkill < 0 || !sCount || sList[sSel] != sPickRecipe) {
            sPicking = false;
        } else {
            u16 nav = gUiNav;
            if (nav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN)) {
                PickSet(sPickN + (nav & KEY_RIGHT ? 1 : nav & KEY_LEFT ? -1 : nav & KEY_UP ? 10 : -10));
                return;
            }
            if (t->held && Ui_In(t->x, t->y, SLD_X - 6, BAR_Y - 4, SLD_W + 12, 24)) {
                PickSet(1 + ((t->x - SLD_X - 4) * (sPickMax - 1) + (SLD_W - 8) / 2) / (SLD_W - 8));
                return;
            }
            bool go = (t->down && Ui_In(t->x, t->y, SLD_GO, BAR_Y - 2, SLD_GOW, 20)) || (nav & KEY_A);
            if (go) {
                u16 n = Mg_RecipeMax(sPickRecipe);
                sPicking = false;
                if (n >= 1)
                    Mg_StartRecipeN(sPickRecipe, sPickN < n ? sPickN : n);
                return;
            }
            if ((t->down && Ui_BackHit(t)) || (nav & KEY_B)) {
                DrawBar();                          // (closes it)
                return;
            }
            if (t->down && t->y >= BAR_Y - 4)
                return;
        }
    }
    // the header's level and
    // EXP bar follow every make / gather / catch while the page is open (held back while a tooltip covers it)
    if (sSkill >= 0) {
        static int sHeadSkill = -1;
        static u32 sHeadExp;
        static u8 sHeadLv;
        u32 e = gLife.exp[sSkill];
        u8 lv = gLife.level[sSkill];
        if (sHeadSkill != sSkill) {
            sHeadSkill = sSkill;
            sHeadExp = e;
            sHeadLv = lv;
        } else if ((e != sHeadExp || lv != sHeadLv) && !UiTip_Up() && !UiTip_NoteUp()) {
            sHeadExp = e;
            sHeadLv = lv;
            DrawHeader();
        }
    }
    // Auto make: the button's progress, and the list's counts after each batch
    static int sAutoWas = -1;
    if (sSkill >= 0 && gLifeSkills[sSkill].game == LGAME_STEPS && !sFiltPage && (Quick_CraftRecipe() >= 0 || sAutoWas >= 0)) {
        static u16 sAutoBatches;
        int now = Quick_CraftRecipe();
        u16 nb = now >= 0 ? Mg_RecipeMax((u16)now) : 0;
        if (now != sAutoWas || nb != sAutoBatches) {
            sAutoWas = now;
            sAutoBatches = nb;
            DrawList();
            DrawDetail();
            DrawBar();
        } else if ((++sTick & 7) == 0 && AutoShown()) {
            AutoButton();
        }
    }
    // farming: crops keep growing while the page is open
    if (sSkill >= 0 && gLifeSkills[sSkill].game == LGAME_FARM && ++sTick >= 60) {
        sTick = 0;
        DrawList();
        DrawDetail();
        DrawBar();
    }
    if (sSkill >= 0) {
        if (UiHold_Step(&sHold, t) == UIHOLD_LONG) {    // a held list row: its tooltip
            int r = (sHold.y - LIST_Y) / ROW_H, i = sTop + r;
            u16 item = i < sCount ? RowItem(i) : ITEM_NONE;
            sLs.mode = 0;                               // (letting go picks nothing)
            if (item != ITEM_NONE)
                UiTip_Show(item, LIST_X + 1, LIST_Y + r * ROW_H, CELL_ROW0 + r, 44, -1, 0);
            return;
        }
        u16 old = sSel;
        int r = UiScroll_Touch(&sLs, t);
        if (r == UI_SCROLL_NONE)
            r = UiScroll_Nav(&sLs, gUiNav);             // menu mode: Up / Down
        else
            sHold.on = false;
        if (r == UI_SCROLL_MOVED) {
            DrawList();
            return;
        }
        if (r == UI_SCROLL_PICKED) {
            if (t->up && sSel == old && t->x < NAME_X) {     // the selected row's icon: its tooltip
                UiTouch rt = { .down = true, .x = t->x, .y = t->y };
                UiTip_Tap(&rt, RowItem(sSel), LIST_X - 2, LIST_Y + (sSel - sTop) * ROW_H, NAME_X - LIST_X + 2, ROW_H, 44);
            } else if (sSel != old) {
                DrawList();
                DrawDetail();
                DrawBar();
            }
            return;
        }
        if (t->down && Ui_In(t->x, t->y, LIST_X - 2, LIST_Y, RowW() + 2, ROWS * ROW_H)) {
            if (sTop + (t->y - LIST_Y) / ROW_H < sCount) {
                sHold.replaying = false;
                UiHold_Begin(&sHold, t);                // held: its tooltip
            }
            return;
        }
    }
    if (!t->down)
        return;
    for (int i = 0; sSkill >= 0 && i < sDetHits; i++)     // an item in the detail: its tooltip
        if (UiTip_Tap(t, sDetHit[i].item, sDetHit[i].x - 2, sDetHit[i].y - 1, sDetHit[i].w, sDetHit[i].h, 44))
            return;
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (gLifeSkills[sSkill].game == LGAME_STEPS && Ui_In(t->x, t->y, FPILL_X, BAR_Y - 2, FPILL_W, 20)) {
        sFiltPage = true;                           // the recipe filter
        sHold.on = false;
        Text_SetPostLook();
        DrawFilter();
        return;
    }
    if (AutoShown() && Ui_In(t->x, t->y, AUTO_X, BAR_Y - 2, AUTO_W, 20)) {   // Auto make: on / off
        char b[64];
        if (Quick_CraftRecipe() >= 0)
            Quick_CraftStop();
        else if (!CanStart())
            Ui_Toast(Refusal(b, sizeof b), TC_RED);
        else
            Quick_CraftStart(sList[sSel]);
        DrawBar();
        return;
    }
    if (gLifeSkills[sSkill].game == LGAME_STEPS && Ui_In(t->x, t->y, ALL_X, BAR_Y - 2, AutoShown() ? ALL_WA : ALL_W, 20)) {
        u16 n = CanStart() ? Mg_RecipeMax(sList[sSel]) : 0;
        if (n > 1)
            PickOpen(sList[sSel], n);           // how many: the slider
        else if (!n) {                          // (the button did nothing, unsaid)
            char b[64];
            Ui_Toast(Refusal(b, sizeof b), TC_RED);
        }
        return;
    }
    bool steps = gLifeSkills[sSkill].game == LGAME_STEPS;
    if (Ui_In(t->x, t->y, steps ? START_X : GATH_X, BAR_Y - 2, steps ? START_W : GATH_W, 20)) {
        char b[64];
        if (CanStart())
            Start();
        else
            Ui_Toast(Refusal(b, sizeof b), TC_RED);
        return;
    }
    if (gLifeSkills[sSkill].game == LGAME_STEPS && Ui_In(t->x, t->y, FILT_X, BAR_Y - 2, FILT_W, 20)) {
        sReady = !sReady;                           // All / Ready
        sTop = sSel = 0;
        DrawSkill();
        return;
    }
    if (gLifeSkills[sSkill].game == LGAME_LOCK && sCount && Ui_In(t->x, t->y, QUICK_X, BAR_Y - 2, QUICK_W, 20)) {
        u16 c = sList[sSel];                        // the key: no game, the reveal comes next
        if (!Inv_Count(c))
            Ui_Toast("None in the bag", TC_RED);
        else if (Coffer_KeyFor(c) == ITEM_NONE)
            Ui_Toast("No key for it", TC_RED);
        else if (Coffer_KeyOpen(c))
            DrawSkill();
        return;
    }
    if (HandsShown() && Ui_In(t->x, t->y, QUICK_X, BAR_Y - 2, QUICK_W, 20)) {
        UiFarm_Open();
        return;
    }
    if (!steps && QuickShown() && Ui_In(t->x, t->y, QUICK_X, BAR_Y - 2, QUICK_W, 20)) {
        char b[64];
        u8 g = gLifeSkills[sSkill].game;
        if (!CanStart()) {
            Ui_Toast(Refusal(b, sizeof b), TC_RED);
        } else if (g == LGAME_FARM || g == LGAME_TRAP) {
            if (g == LGAME_FARM)
                Quick_Water(SpotHere(), sList[sSel]);
            else
                Quick_Trap((u8)sList[sSel]);
            DrawSkill();
        } else {
            Quick_Start((u8)sSkill);
        }
        return;
    }
    // farming: < > cycle the seed for an empty plot
    if (gLifeSkills[sSkill].game == LGAME_FARM && sCount && Ui_In(t->x, t->y, DET_X - 2, LIST_Y + 10, 256 - DET_X, 24)) {
        NextSeed(t->x < (DET_X + 252) / 2 ? -1 : 1);
        DrawDetail();
        DrawBar();
        return;
    }
}

static bool Back(void)                              // B and Back: out of the filter, then to the skills, then the page
{
    if (sFiltPage) {
        CloseFilter();
        return true;
    }
    if (sSkill < 0)
        return false;
    sSkill = -1;
    sHold.on = false;
    Bench(true);
    sIconsLater = true;
    DrawGrid();
    return true;
}

const UiPageDef gPageLife = { Open, Update, Close, Back };

void UiLife_OpenSkill(int skill)
{
    sSkill = (s8)skill;
    sTop = sSel = 0;
    Ui_SwitchPage(&gPageLife);
}
