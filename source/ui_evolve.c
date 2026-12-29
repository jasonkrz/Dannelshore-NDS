// The Mob class's Evolve page (evolve.c). (on the mock-up: "I like all 4 a lot!") a moonlit
// glade: the hero's form on the left stone, the form looked at on the right one (a shadow until its level is reached), a plate
// over each with its level and bonuses. Below, the three paths and the shelf with the picked path's four forms: a tap on
// a path or a form looks at it. Choose takes the path looked at (its price over the button once a path was taken).
// Facts only (no advice text in the UI).
#include <stdio.h>

#include "evolve.h"
#include "player.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

#define PLATE_Y  43       // the plates, stones and shelf are painted (tools/page_places_2026_12_27.py "glade")
#define LEFT_X   4
#define LEFT_W   118
#define RIGHT_X  128
#define RIGHT_W  123
#define FOOT_Y   118
#define LEFT_CX  62
#define RIGHT_CX 184
#define TAB_Y    128
#define TAB_W    58
#define TAB_P    62
#define SHELF_Y  146
#define SLOT_P   46
#define TALL     48       // the rows between a plate and its stone: a taller form is drawn smaller
#define ACT_X    196
#define ACT_Y    152
#define ACT_W    56
#define SHADE    RGB15(4, 3, 8)

static u8 sPath;          // the path looked at, 1..EVOLVE_PATHS
static s8 sLook;          // the form on the right stone (gEvolve), -1: none
static u16 sT;

static int StageOf(u8 path, int k)      // the path's k-th form, by level
{
    for (int i = 0; i < EVOLVE_COUNT; i++)
        if (gEvolve[i].path == path && k-- == 0)
            return i;
    return -1;
}

// what the right stone shows first: the next form on the path looked at; on another path than the hero's, the form it
// gives at this level
static int Target(void)
{
    int nx = -1;
    if (gPlayer.level < EVOLVE_BRANCH_LV && (nx = Evolve_NextStage(0)) >= 0 && !gEvolve[nx].path)
        return nx;
    if (gPlayer.mobPath == sPath)
        return Evolve_NextStage(0);
    for (int k = 0, i; (i = StageOf(sPath, k)) >= 0; k++)
        if (nx < 0 || gEvolve[i].level <= gPlayer.level)
            nx = i;
    return nx;
}

static void Bonus(char *b, size_t n, int st)
{
    size_t o = 0;
    b[0] = 0;
    for (u8 m = 0; m < gEvolve[st].modCount && o < n; m++) {
        const SkillMod *md = &gEvolve[st].mods[m];
        o += snprintf(b + o, n - o, "%s%s +%d%s", m ? "  " : "", gStatLabel[md->stat], md->lo, Stat_IsPct(md->stat) ? "%" : "");
    }
    if (gEvolve[st].skill != 0xFFFF && o < n)
        snprintf(b + o, n - o, "  %s +%u%%", gSkills[gEvolve[st].skill].name, gEvolve[st].skillPct);
}

static void Plate(int x, int w, int st, u8 ink)
{
    char b[128];
    snprintf(b, sizeof b, "Lv %u", gEvolve[st].level);
    int lw = Text_Width(b);
    Text_DrawRight(x + w - 6, PLATE_Y + 2, b, gEvolve[st].level <= gPlayer.level ? TC_WHITE : TC_GOLD);
    Text_DrawFit(x + 6, PLATE_Y + 2, w - 18 - lw, gMobNames[gEvolve[st].form], ink);
    Bonus(b, sizeof b, st);
    Text_SetSmall(true);
    Text_DrawFit(x + 6, PLATE_Y + 14, w - 12, b, TC_WHITE);
    Text_SetSmall(false);
}

static void Figure(int side, int cx)
{
    int h = 64 - SubGfx_DuelTop(side), s = h > TALL ? TALL * 256 / h : 256;
    SubGfx_Duel(side, ANIM_STAND, sT / 11, cx, FOOT_Y, s, true, true);
}

static bool CanChoose(void) { return gPlayer.level >= EVOLVE_BRANCH_LV && gPlayer.mobPath != sPath; }

static void Draw(void)
{
    char b[40];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    int st = Evolve_Stage();
    if (st < 0)
        return;
    Plate(LEFT_X, LEFT_W, st, TC_GREEN);
    if (sLook >= 0) {
        Plate(RIGHT_X, RIGHT_W, sLook, TC_GOLD);
        for (int i = 0; i < 3; i++)                     // the way there: three arrowheads
            for (int c = 0; c < 6; c++)
                Text_FillRect(109 + i * 9 + c, 90 + c, 1, 12 - 2 * c, gEvolve[sLook].level <= gPlayer.level || i < 2 ? TC_GOLD : TC_MUTED);
    } else
        Text_DrawCentered(RIGHT_X + RIGHT_W / 2, PLATE_Y + 8, "Final form", TC_GOLD);
    for (int p = 0; p < EVOLVE_PATHS; p++) {
        bool on = sPath == p + 1, mine = gPlayer.mobPath == p + 1;
        Text_Pill(LEFT_X + p * TAB_P, TAB_Y, TAB_W, 15, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(LEFT_X + p * TAB_P + TAB_W / 2, TAB_Y + 2, gEvolvePaths[p].name, mine ? TC_GREEN : on ? TC_GOLD : TC_WHITE);
    }
    for (int k = 0; k < 4; k++) {
        int i = StageOf(sPath, k), cx = 27 + k * SLOT_P;
        if (i < 0) {
            SubGfx_TreeIcon((u8)k, 0, 0, 0, TREE_TONE_NORMAL, 0, false);
            continue;
        }
        bool got = gPlayer.mobPath == sPath && gEvolve[i].level <= gPlayer.level;
        if (i == sLook)
            Text_Pill(cx - 21, SHELF_Y + 2, 42, 39, TC_CELL, TC_GOLD);
        SubGfx_TreeIconPx((u8)k, (u16)(UI_ICON_FORM_RIBBON_PIG + i), cx - 12, SHELF_Y + 4, got ? TREE_TONE_NORMAL : TREE_TONE_PALE, 0, 24, true);
        snprintf(b, sizeof b, "%u", gEvolve[i].level);
        Text_DrawCentered(cx, SHELF_Y + 28, b, got ? TC_GREEN : i == sLook ? TC_GOLD : TC_WHITE);
    }
    if (CanChoose()) {
        u32 cost = Evolve_ChangeCost();
        bool can = gPlayer.meso >= cost, sure = UiSure_On(sPath);
        if (cost) {
            char n[16];
            Ui_FormatThousands(n, sizeof n, cost);
            Text_DrawCentered(ACT_X + ACT_W / 2, ACT_Y - 13, n, can ? TC_GOLD : TC_RED);
        }
        Text_Pill(ACT_X, ACT_Y, ACT_W, 16, sure ? TC_CHIP_ON : TC_CHIP_OFF, can ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(ACT_X + ACT_W / 2, ACT_Y + 2, sure ? "Sure?" : cost ? "Change" : "Choose", sure ? TC_RED : can ? TC_WHITE : TC_MUTED);
    }
    Ui_BackPill();
}

static void Look(int st)                                // the form on the right stone
{
    sLook = (s8)st;
    SubGfx_Duel(1, ANIM_STAND, 0, 0, 0, 256, false, false);
    if (st >= 0 && SubGfx_DuelOpenMob(1, gEvolve[st].form) > 0) {
        if (gEvolve[st].level > gPlayer.level)
            SubGfx_DuelShade(1, SHADE);
        Figure(1, RIGHT_CX);
    }
}

static void Current(void)
{
    MobId f = Evolve_Form();
    if (f != MOB_NONE && SubGfx_DuelOpenMob(0, f) > 0)
        Figure(0, LEFT_CX);
}

static void Open(void)
{
    Ui_PagePanel();
    Ui_BackdropDark("glade");
    SubGfx_Acquire();
    sPath = gPlayer.mobPath ? gPlayer.mobPath : 1;
    sT = 0;
    Current();
    Look(Target());
    Draw();
}

static void Update(const UiTouch *t)
{
    if (Evolve_Stage() < 0)
        return;
    sT++;
    Figure(0, LEFT_CX);
    if (sLook >= 0)
        Figure(1, RIGHT_CX);
    if (UiSure_Lapsed())
        Draw();
    if (!t->down)
        return;
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (CanChoose() && Ui_In(t->x, t->y, ACT_X, ACT_Y - 2, ACT_W, 19)) {
        if (gPlayer.meso >= Evolve_ChangeCost() && !UiSure_Tap(sPath)) {
            Draw();                                     // the second tap takes it
            return;
        }
        if (Evolve_SetPath(sPath)) {
            char b[48];
            snprintf(b, sizeof b, "Path: %s", gEvolvePaths[sPath - 1].name);
            Ui_Toast(b, TC_GOLD);
            Current();
            Look(Target());
        }
        Draw();
        return;
    }
    bool any = UiSure_Any();
    UiSure_Clear();
    for (int p = 0; p < EVOLVE_PATHS; p++)
        if (Ui_In(t->x, t->y, LEFT_X + p * TAB_P, TAB_Y - 1, TAB_W, 17)) {
            sPath = (u8)(p + 1);
            Look(Target());
            Draw();
            return;
        }
    for (int k = 0; k < 4; k++)
        if (Ui_In(t->x, t->y, 27 + k * SLOT_P - 23, SHELF_Y, SLOT_P, 42) && StageOf(sPath, k) >= 0) {
            Look(StageOf(sPath, k));
            Draw();
            return;
        }
    if (any)
        Draw();
}

static void Close(void)
{
    SubGfx_DuelClose();
    SubGfx_TreeIconsFree();
    SubGfx_Release();
}

const UiPageDef gPageEvolve = { Open, Update, Close };
