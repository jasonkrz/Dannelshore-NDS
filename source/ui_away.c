// "While you were away" (offline progress report), shown once after loading a save.
// A camp at night (tools/camp_art.py): the hero by the fire, the numbers on a sheet, what auto-hunt picked up
// laid out on the blanket; nothing picked up: their own supper there, a town's lights behind. Knocked out: they lie by the fire.
#include <stdio.h>
#include <string.h>

#include "offline.h"
#include "croft.h"
#include "level.h"
#include "player.h"
#include "ui_slots.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "gen/assets.h"

#define SH_X    134                     // the sheet
#define SH_Y    62
#define SH_W    118
#define ROW     10
#define HERO_X  83
#define DOWN_X  78                      // lying: the feet end by the tent, the head by the fire
#define FOOT    149
#define FIRE_X  113
#define FIRE_Y  143                     // the flames' foot
#define LOOT_X  8
#define LOOT_Y  155
#define BAR_Y   175
#define OK_W    56
#define LOOT_N  7                       // finds on the blanket at once, as large as they are drawn; more: < 1/2 >
#define LOOT_W  34

static bool sOpen, sCursor;             // sCursor: an arrow was pressed, A means what it is on
static u16 sTick;
static u8 sLoot;                        // the blanket's page
static int sY;                          // the sheet's next row

bool Offline_PageOpen(void) { return sOpen; }

static void Duration(char *b, int n, u32 s)
{
    if (s >= 3600 && s % 3600 < 60)
        snprintf(b, n, "%luh", (unsigned long)(s / 3600));
    else if (s >= 3600)
        snprintf(b, n, "%luh %02lum", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
    else
        snprintf(b, n, "%lum", (unsigned long)(s / 60));
}

// ---- the sheet: a row each, its number on the right
typedef struct { const char *k; char v[18]; u8 col; } Line;
static Line sLine[10];
static int sLines;
static bool sTight;                     // more than six rows: the small font, the level beside the EXP

static void Add(const char *k, const char *sign, u32 v, u8 col)
{
    char n[16];
    if (sLines >= (int)(sizeof sLine / sizeof sLine[0]))
        return;
    Ui_FormatThousands(n, sizeof n, v);
    Line *l = &sLine[sLines++];
    l->k = k;
    l->col = col;
    snprintf(l->v, sizeof l->v, "%s%s", sign, n);
}

static void Say(const char *k, const char *v, u8 col)
{
    if (sLines >= (int)(sizeof sLine / sizeof sLine[0]))
        return;
    sLine[sLines].k = k;
    sLine[sLines].col = col;
    snprintf(sLine[sLines++].v, sizeof sLine[0].v, "%s", v);
}

static void Build(void)
{
    sLines = 0;
    if (gAway.rested)                                   // logged off in a town or at the Croft (croft.c)
        Add("Rested EXP", "+", gCroftMore.rested, TC_GREEN);
    if (gAway.hunt == AWAY_HUNTED) {
        Add("Kills", "", gAway.kills, PC_INK);
        Add("EXP", "+", gAway.exp, PC_INK);
        if (gAway.levels)
            Add("Level", "+", gAway.levels, TC_GREEN);
        Add("Meso", "+", gAway.meso, PC_INK);
        if (gAway.potions)
            Add("HP potions", "-", gAway.potions, PC_INK);
        if (gAway.shinies)
            Add("Shinies", "", gAway.shinies, TC_GREEN);
        if (gAway.ko)
            Say("Knocked out", "", PC_WAX);
    } else if (gAway.hunt == AWAY_NO_RATE) {
        Say("Kills/h here", "none yet", TC_MUTED);
    } else if (!gAway.rested) {
        Say("Auto-hunt", gAway.hunt == AWAY_TOWN ? "in town" : "off", TC_MUTED);
    }
    if (gAway.sold) {
        static char k[24];
        snprintf(k, sizeof k, "Market: %u sold", gAway.sold);
        Add(k, "+", gAway.soldMeso, TC_GREEN);
    }
}

static void Fit(void)
{
    static char k[24];
    sTight = sLines > 6;
    for (int i = 1; sTight && i < sLines; i++)
        if (!strcmp(sLine[i].k, "Level")) {
            snprintf(k, sizeof k, "EXP, level %s", sLine[i].v);
            sLine[i - 1].k = k;
            memmove(&sLine[i], &sLine[i + 1], (sLines - i - 1) * sizeof sLine[0]);
            sLines--;
            break;
        }
}

static const char *Where(void)
{
    if (gAway.hunt == AWAY_HUNTED)
        return gLevels[gAway.level].name;
    if (gAway.rested)
        return Croft_RestsInTown() ? "Rested in town" : "Rested at your Croft";
    return gLevel.info ? gLevel.info->name : "Camp";
}

static void DrawSheet(void)
{
    char b[64];
    bool pace = gAway.hunt == AWAY_HUNTED;
    int row = sTight ? 7 : ROW, h = 19 + sLines * row + (pace ? 9 : 0) + (pace && gAway.lid ? 8 : 0), cx = SH_X + SH_W / 2;
    Part_Paper(SH_X, SH_Y, SH_W, h);
    Text_FillRect(SH_X + 3, SH_Y + 2, SH_W - 6, h - 5, PC_PAPER);      // (no fibres between the words)
    Text_SetFlat(true);
    const char *at = Where();
    bool small = Text_Width(at) > SH_W - 8;
    Text_SetSmall(small);
    Text_DrawCentered(cx, SH_Y + (small ? 5 : 2), at, PC_INK);
    Text_SetSmall(false);
    Text_FillRect(SH_X + 4, SH_Y + 15, SH_W - 8, 1, PC_FOLD);
    sY = SH_Y + 17;
    for (int i = 0; i < sLines; i++, sY += row) {
        const Line *l = &sLine[i];
        Part_Small(SH_X + 5, sY + (sTight ? 0 : 2), l->k, l->v[0] ? TC_MUTED : l->col);
        Text_SetSmall(sTight);
        Text_DrawRight(SH_X + SH_W - 5, sTight ? sY : sY - 1, l->v, l->col);
        Text_SetSmall(false);
    }
    if (pace) {                                         // how the time counted
        snprintf(b, sizeof b, gAway.estimated ? "%lu%% of about %lu kills/h" : "%lu%% of %lu kills/h", (unsigned long)gAway.pct,
                 (unsigned long)gAway.rate);
        Part_SmallR(SH_X + SH_W - 5, sY + 2, b, TC_MUTED);
        if (gAway.lid) {                                // (1.0.10) the lid shut on the running game
            snprintf(b, sizeof b, "Lid shut: +%u%% EXP", (unsigned)(OFFLINE_LID_EXP_PCT - 100));
            Part_SmallR(SH_X + SH_W - 5, sY + 10, b, TC_MUTED);
        }
    }
    Text_SetFlat(false);
}

// ---- the blanket
static void LootAt(int i, int *x, int *y, int *w)
{
    *w = LOOT_W;
    *x = LOOT_X - 1 + (i - sLoot * LOOT_N) * LOOT_W;    // (another page's: off the blanket)
    *y = LOOT_Y;
}

static void DrawLoot(void)
{
    const DropTally *L = &gAway.loot;
    char b[40];
    for (int c = 0; c < LOOT_N; c++)
        SubGfx_HideCell((u8)c);
    for (int i = sLoot * LOOT_N; i < L->count && i < (sLoot + 1) * LOOT_N; i++) {
        int x, y, w;
        LootAt(i, &x, &y, &w);
        SubGfx_SetCellFit((u8)(i - sLoot * LOOT_N), L->item[i], x + 16, y + 4, 32);     // as drawn; they lie before the hero
        if (L->n[i] > 1) {
            snprintf(b, sizeof b, "%u", L->n[i]);
            Text_SetSmall(true);
            Text_DrawRight(x + w - 1, y + 12, b, TC_WHITE);
            Text_SetSmall(false);
        }
        Focus_Add(x, y - 12, w, 30);
    }
    if (L->count > LOOT_N) {
        snprintf(b, sizeof b, "%d/%d", sLoot + 1, (L->count + LOOT_N - 1) / LOOT_N);
        for (int k = 0; k < 2; k++) {
            Part_Button(138 + k * 38, BAR_Y, 14, k ? ">" : "<", true, 0);
            Focus_Add(138 + k * 38, BAR_Y, 14, 15);
        }
        Text_DrawCentered(164, BAR_Y + 1, b, PC_PAPER);
    }
    if (L->other || L->lost) {
        if (L->lost)
            snprintf(b, sizeof b, "Bag full: %u left behind", L->lost);
        else
            snprintf(b, sizeof b, "+%u more", L->other);
        Text_SetSmall(true);
        Text_Draw(10, 181, b, L->lost ? TC_RED : PC_FOLD);
        Text_SetSmall(false);
    }
}

// ---- the fire: rows of flame, widest low down, swaying as they rise; sparks above
static void Fire(int t)
{
    static const u8 kW[24] = { 7, 8, 9, 9, 9, 8, 8, 8, 7, 7, 6, 6, 5, 5, 4, 4, 3, 3, 2, 2, 2, 1, 1, 1 };
    static const s8 kSway[8] = { 0, 1, 1, 0, 0, -1, -1, 0 };
    int f = t / 5;
    Text_FillRect(FIRE_X - 11, FIRE_Y - 40, 23, 41, TC_CLEAR);
    int top = 21 + (f * 5 & 3);
    for (int r = 0; r < top && r < 24; r++) {
        int s = r < 4 ? 0 : kSway[(r / 2 + f) & 7] * (r > 14 ? 2 : 1), w = kW[r] - ((r * 7 + f * 3) % 5 == 0), y = FIRE_Y - r;
        Text_FillRect(FIRE_X + s - w, y, 2 * w + 1, 1, TC_RED);
        if (w > 1) Text_FillRect(FIRE_X + s - w + 1, y, 2 * w - 1, 1, TC_LEGEND);
        if (r < 17 && w > 3) Text_FillRect(FIRE_X + s - w + 3, y, 2 * w - 5, 1, TC_GOLD);
        if (r < 10 && w > 5) Text_FillRect(FIRE_X + s - w + 5, y, 2 * w - 9, 1, TC_WHITE);
    }
    for (int k = 0; k < 4; k++) {
        int up = (f * 2 + k * 9) % 34;
        if (up > 14)
            Text_FillRect(FIRE_X + ((k * 5 + f) % 13) - 6, FIRE_Y - 6 - up, 1, 1, up > 26 ? TC_RED : TC_GOLD);
    }
}

static void Hero(void)
{
    if (gAway.hunt == AWAY_HUNTED && gAway.ko)
        SubGfx_HeroPose(DOWN_X, FOOT, PANIM_PRONE, 0, false);
    else if (Player_PoseAnim(PANIM_SIT) == PANIM_SIT)
        SubGfx_HeroPose(HERO_X, FOOT, PANIM_SIT, 0, false);
    else                                                // (something worn has no sitting art)
        SubGfx_HeroPose(HERO_X, FOOT, PANIM_STAND, sTick / 24, false);
}

static void Draw(void)
{
    char b[36], t[14], u[14];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Focus_Begin();
    Text_Draw(8, 43, "While you were away", TC_GOLD);
    Duration(t, sizeof t, gAway.secs);
    Duration(u, sizeof u, gAway.counted);
    if (gAway.secs > gAway.counted)
        snprintf(b, sizeof b, "%s of %s", u, t);        // counted of away
    else
        snprintf(b, sizeof b, "%s", t);
    Text_DrawRight(249, 43, b, TC_WHITE);
    DrawSheet();
    DrawLoot();
    Part_Button(UI_BACKP_X, BAR_Y, OK_W, "OK", true, TC_GREEN);
    Focus_Add(UI_BACKP_X, BAR_Y, OK_W, 15);
    Fire(sTick);
    Focus_Draw();
}

static void Open(void)
{
    sOpen = true;
    sCursor = false;
    sTick = 0;
    SubGfx_Acquire();
    SubGfx_UseBig();
    sLoot = 0;
    Ui_PagePanel();
    Part_Swap();
    Ui_Backdrop(gAway.loot.count ? "camp" : "camp_rest");
    Text_SetPostLook();
    Focus_Reset();
    Build();
    Fit();
    Hero();
    Draw();
}

static void Close(void)
{
    sOpen = false;
    SubGfx_Preview(0, 0, false);
    Text_SetShop(false);
    SubGfx_Release();
}

static void Update(const UiTouch *t)
{
    UiTouch press = *t;
    if (gUiKeysDown & (KEY_START | KEY_B)) {
        Ui_Back();
        return;
    }
    if (++sTick % 5 == 0)
        Fire(sTick);
    if (sTick % 24 == 0)
        Hero();
    int f = FOCUS_NONE;
    if ((gUiNav & KEY_A) && !sCursor) {              // A before any arrow: OK
        Ui_Back();
        return;
    }
    if (gUiNav)
        f = Focus_Nav(gUiNav, &press);
    if (f == FOCUS_MOVED) {
        sCursor = true;
        Draw();
        return;
    }
    if (f == FOCUS_PRESS)
        t = &press;
    if (!t->down)
        return;
    for (int i = 0; i < gAway.loot.count; i++) {        // a find: its tooltip
        int x, y, w;
        LootAt(i, &x, &y, &w);
        if (i / LOOT_N == sLoot && UiTip_Tap(t, gAway.loot.item[i], x, y - 10, w, 26, 60))
            return;
    }
    if (gAway.loot.count > LOOT_N && Ui_In(t->x, t->y, 134, BAR_Y - 2, 60, 20)) {
        int n = (gAway.loot.count + LOOT_N - 1) / LOOT_N;
        sLoot = (u8)((sLoot + (t->x < 164 ? n - 1 : 1)) % n);
        Draw();
        return;
    }
    if (Ui_In(t->x, t->y, UI_BACKP_X, BAR_Y - 2, OK_W, 20))
        Ui_Back();
}

extern const UiPageDef gPageAway;

void Offline_ShowReport(void)
{
    const DropTally *L = &gAway.loot;
    bool quiet = gAway.hunt == AWAY_NOT_HUNTING && !L->count && !L->other && !L->lost && !gAway.sold && !gAway.ko;
    if (quiet && gAway.rested) {
        char r[16], b[48];
        Ui_FormatThousands(r, sizeof r, gCroftMore.rested);
        snprintf(b, sizeof b, Croft_RestsInTown() ? "Rested in town: +%s EXP" : "Rested at your Croft: +%s EXP", r);
        Ui_Toast(b, TC_GREEN);
        return;
    }
    Ui_SwitchPage(&gPageAway);
}

const UiPageDef gPageAway = { Open, Update, Close, NULL, false, true };   // navKeys: A / B as START
