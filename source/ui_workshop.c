// Tinkerer Workshop: spend Scrap Plates on the gadget tier (0..GADGET_TIER_MAX). Each tier gives turrets more
// damage, duration and HP (skill.c Skill_GadgetTier). Opened from the Skills page.
// A bench in the furnace works
// (tools/pages_art.py "gadget_bench"): the game's own turret on it (construct.h, so a redrawn one shows here by itself), a cog a
// tier (gold = built), a blueprint with old > new and the scrap. Costs and effects as before.
#include <stdio.h>

#include "construct.h"
#include "fx.h"
#include "inventory.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "skill.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_slots.h"
#include "gen/assets.h"

#define FOOT_Y  174
#define UP_W    96
#define VIEW_X  4                               // the bench's view
#define VIEW_Y  59
#define VIEW_W  150
#define VIEW_H  78
#define COG_X(k) (6 + (k) * 29)
#define COG_Y   141
#define BP_X    165                             // the blueprint's text
#define BP_R    246
#define TURRET  0                               // big cells 0..3
#define C_SCRAP 28
#define SPARK_T 28

void ScrollPlate(int x, int y, int w, const char *s, bool on, u8 col);     // ui_enhance.c

// a built tier's cog, over the backdrop's dark one (tools/pages_art.py gold_cog, drawn by ScrollFx_Draw)
void ScrollFx_Draw(const u8 *f, int k, int x0, int y0);
static const u8 kCog[] = {
    83, 70, 88, 49, 1, 0, 0, 0, 12, 0, 0, 0, 28, 28, 0, 0, 0, 192, 19, 74, 0, 192, 33, 43, 19, 0,
    112, 35, 32, 42, 43, 19, 42, 32, 40, 0, 96, 19, 33, 19, 42, 43, 51, 26, 40, 35, 24, 0, 80, 19, 81, 27,
    19, 74, 99, 24, 0, 80, 19, 65, 115, 42, 51, 26, 24, 0, 96, 19, 33, 147, 26, 24, 19, 26, 24, 0, 96, 26,
    17, 83, 26, 40, 51, 40, 26, 24, 0, 80, 42, 27, 51, 42, 48, 40, 19, 26, 24, 26, 24, 25, 0, 48, 19, 17,
    26, 27, 67, 26, 80, 24, 58, 40, 25, 24, 25, 0, 48, 26, 17, 43, 26, 35, 26, 112, 24, 42, 72, 25, 0, 48,
    26, 43, 19, 26, 35, 24, 112, 25, 42, 72, 25, 0, 48, 26, 27, 35, 26, 35, 24, 112, 25, 42, 25, 56, 31, 0,
    48, 26, 19, 26, 19, 26, 51, 24, 80, 25, 56, 25, 24, 41, 31, 0, 80, 42, 19, 26, 35, 40, 48, 41, 40, 25,
    24, 25, 31, 0, 96, 24, 19, 42, 35, 26, 24, 41, 26, 40, 41, 24, 31, 0, 96, 24, 35, 40, 106, 24, 41, 24,
    25, 31, 0, 80, 24, 67, 40, 42, 56, 41, 24, 57, 31, 0, 80, 24, 51, 58, 56, 41, 40, 73, 31, 0, 96, 24,
    19, 26, 56, 26, 72, 25, 47, 41, 18, 0, 112, 40, 32, 41, 56, 25, 31, 32, 47, 0, 192, 72, 25, 0, 192, 57,
    47, 0, 0, 0,
};

static u8 sSpark;                               // frames left of the sparks over the new tier

static bool Can(void)
{
    u8 tier = Skill_GadgetTier();
    return tier < GADGET_TIER_MAX && Inv_Count(ITEM_SCRAP_PLATE) >= Skill_GadgetTierCost(tier);
}

static void Draw(void)
{
    static const struct { const char *name; u8 per; } kRow[3] = {
        { "Damage", GADGET_TIER_DMG }, { "Time", GADGET_TIER_TIME }, { "HP", GADGET_TIER_HP },
    };
    char b[40];
    u8 tier = Skill_GadgetTier();
    bool max = tier >= GADGET_TIER_MAX;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Focus_Begin();
    Text_Draw(8, 43, "Workshop", TC_WHITE);
    snprintf(b, sizeof b, "Gadget tier %u of %u", tier, GADGET_TIER_MAX);
    Text_DrawRight(248, 43, b, PC_FOLD);
    for (int k = 0; k < tier && k < GADGET_TIER_MAX; k++)
        ScrollFx_Draw(kCog, 0, COG_X(k), COG_Y - 1);
    SubGfx_Construct2x(TURRET, CST_GUN, 80, 95, sSpark * 2, true);
    Text_DrawCentered((BP_X + BP_R) / 2, 70, "Turrets", TC_WHITE);
    for (int i = 0; i < 3; i++) {
        int y = 86 + i * 13;
        Part_Small(BP_X, y + 3, kRow[i].name, PC_PAPER);
        snprintf(b, sizeof b, "+%u%%", (tier + !max) * kRow[i].per);
        Text_DrawRight(BP_R, y, b, max ? TC_WHITE : TC_GOLD);
        if (!max) {
            int w = Text_Width(b);
            snprintf(b, sizeof b, "%u >", tier * kRow[i].per);
            Text_DrawRight(BP_R - w - 3, y, b, PC_FOLD);
        }
    }
    if (max)
        Part_SmallC((BP_X + BP_R) / 2, 140, "Fully upgraded", TC_GOLD);
    else {
        u32 have = Inv_Count(ITEM_SCRAP_PLATE);
        SubGfx_SetCell(C_SCRAP, ITEM_SCRAP_PLATE, BP_X + 2, 138, false);
        Part_Small(BP_X + 24, 134, "Scrap Plates", PC_PAPER);
        snprintf(b, sizeof b, "%lu / %u", (unsigned long)have, Skill_GadgetTierCost(tier));
        Text_DrawFit(BP_X + 24, 143, BP_R - BP_X - 24, b, Can() ? TC_WHITE : TC_LEGEND);
    }
    if (max)
        SubGfx_HideCell(C_SCRAP);
    ScrollPlate(4, FOOT_Y, UP_W, "Upgrade", Can(), 0);
    ScrollPlate(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, 0);
    Focus_Add(4, FOOT_Y, UP_W, 15);
    Focus_Add(UI_BACKP_X, FOOT_Y, UI_BACKP_W, 15);
    Focus_Draw();
}

static void Spark(void)                         // off the turret, and round the cog that turned gold
{
    static const u8 kCol[3] = { TC_WHITE, TC_GOLD, TC_LEGEND };
    int t = SPARK_T - --sSpark, k = Skill_GadgetTier() - 1;
    u32 n = 7;
    Text_FillRect(VIEW_X, VIEW_Y, VIEW_W, VIEW_H, TC_CLEAR);
    for (int i = 0; i < 34 && sSpark; i++) {
        n = n * 1103515245u + 12345u;
        int vx = (int)(n >> 16 & 63) - 32, vy = -(int)(n >> 22 & 31) - 4;
        int x = 80 + vx * t / 14, y = 100 + vy * t / 12 + t * t / 14;
        if ((i + t) % 5 && x > VIEW_X && x < VIEW_X + VIEW_W - 2 && y > VIEW_Y && y < VIEW_Y + VIEW_H - 2)
            Text_FillRect(x, y, 1 + (i % 4 == 0), 1, kCol[(i + t / 8) % 3]);
    }
    SubGfx_Construct2x(TURRET, CST_GUN, 80, 95, sSpark * 2, true);
    bool on = sSpark && (sSpark / 4 & 1);
    for (int e = 0; e < 2; e++) {
        Text_FillRect(COG_X(k), COG_Y - 1 + e * 27, 28, 1, on ? TC_GOLD : TC_CLEAR);
        Text_FillRect(COG_X(k) + e * 27, COG_Y - 1, 1, 28, on ? TC_GOLD : TC_CLEAR);
    }
}

static void Open(void)
{
    Ui_PagePanel();
    Ui_Backdrop("gadget_bench");
    Text_SetPostLook();
    SubGfx_Acquire();
    SubGfx_UseBig();
    Focus_Reset();
    sSpark = 0;
    Draw();
}

static void Upgrade(void)
{
    u8 tier = Skill_GadgetTier();
    if (tier >= GADGET_TIER_MAX)
        return;
    if (!Inv_Take(ITEM_SCRAP_PLATE, Skill_GadgetTierCost(tier))) {
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Not enough Scrap Plates", TC_RED);
        return;
    }
    Skill_SetGadgetTier((u8)(tier + 1));
    SubGfx_CellShadow(TURRET, 0);               // the turret may have a new look: its picture is read again
    Sfx_Play(SND_QUEST_DONE);
    Save_Write();                                   // (at once: the plates are gone)
    sSpark = SPARK_T;
    Draw();
}

static void Update(const UiTouch *in)
{
    UiTouch t = *in;
    if (sSpark)
        Spark();
    if (Focus_Nav(gUiNav, &t) == FOCUS_MOVED) {
        Draw();
        return;
    }
    if (!t.down)
        return;
    if (Ui_In(t.x, t.y, UI_BACKP_X, FOOT_Y - 3, UI_BACKP_W, 21))
        Ui_Back();
    else if (Ui_In(t.x, t.y, 4, FOOT_Y - 3, UP_W, 21))
        Upgrade();
    else
        UiTip_Tap(&t, ITEM_SCRAP_PLATE, BP_X, 132, BP_R - BP_X, 24, 44);
}

static void Close(void)
{
    SubGfx_Construct2x(TURRET, 0, 0, 0, 0, false);
    SubGfx_HideCell(C_SCRAP);
    Text_SetShop(false);
    SubGfx_Release();
}

const UiPageDef gPageWorkshop = { Open, Update, Close };
