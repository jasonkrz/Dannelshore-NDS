// Minigame session + result screen, and the Cooking / Alchemy step games.
//
// References: Fantasy Life's crafting (a recipe is a few
// timed steps at a workstation, the result quality comes from how well you
// did) and Cooking Mama's stylus actions. Steps:
//   chop  - tap as the knife crosses each mark (two passes)
//   heat  - hold to raise the heat, keep it in the green; too hot burns
//   stir  - draw circles in the pot at a steady speed
//   grind - drag the pestle side to side across the mortar
//   pour  - tap when the needle is inside the target colour (3 pours)
#include "sfx.h"
#include "gearpower.h"
#include "gen/mg_sfx.h"
#include "minigame.h"
#include "node.h"
#include "testmode.h"
#include "pet.h"
#include "rep.h"
#include "errand.h"
#include "mail.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "achieve.h"
#include "asset.h"
#include "guide.h"
#include "fixed.h"
#include "inventory.h"
#include "farm.h"
#include "level.h"
#include "life.h"
#include "croft.h"
#include "music.h"
#include "quest.h"
#include "festival.h"
#include "mob.h"
#include "player.h"
#include "save.h"
#include "subgfx.h"
#include "text.h"
#include "ui_slots.h"
#include "ui_upgrade.h"
#include "eventgame.h"
#include "autohunt.h"
#include "mysterybox.h"
#include "gen/assets.h"

u16 gMgItem = ITEM_NONE;
u8 gMgVariant;
u8 gMgDifficulty = 1;
MobId gMgSpecies;
u8 gMgTrackType;
bool gMgTame;
u8 gMgSkill;
int gMgGather = -1;
bool gMgTwin;
const char *gMgNote;

enum { SES_RECIPE, SES_FISH, SES_TRAP, SES_MINE, SES_WATER,      // SES_MINE = any spot gather (mine / log / herb)
       SES_PUNCH,                                                // the carnival's Punch King (eventgame.c, mg_punch.c)
       SES_CLAW,                                                 // the launch event's UFO Catcher (mg_claw.c)
       SES_MIDWAY,                                               // the Carnival's dart / ring toss (mg_midway.c)
       SES_LOCK, SES_PERFORM };                                               // Lockpicking: a Locked Coffer (mg_lock.c)
enum { PH_READY, PH_PLAY, PH_SCORE, PH_RESULT, PH_HOWTO };

static u8 sKind, sTrap, sPhase;
static u16 sRecipe;
// the recipe's colours (gRecipeTint / gRecipeInTint: light, body, shade); NULL = none (test mode: a red
// potion and a green herb)
static const u16 *sTint, *sInTint;
static const u16 kTestTint[3] = { 0x5EBF, 0x1C9F, 0x0C4F }, kTestInTint[3] = { 0x4BF5, 0x1F09, 0x0DA4 };
static const u16 *Tint(void) { return sTint ? sTint : kTestTint; }
static void HeatPuffColors(bool smoke);
static const u16 *InTint(void) { return sInTint ? sInTint : kTestInTint; }
static u16 MixRgb(u16 a, u16 b, int pm)        // a -> b, pm per mille
{
    int ar = a & 31, ag = a >> 5 & 31, ab = a >> 10 & 31, br = b & 31, bg = b >> 5 & 31, bb = b >> 10 & 31;
    return (u16)((ar + (br - ar) * pm / 1000) | (ag + (bg - ag) * pm / 1000) << 5 | (ab + (bb - ab) * pm / 1000) << 10);
}
static const MgGame *sGames[3];
static u8 sGameCount, sGame;
static u16 sTimer;
static int sScoreSum, sLastScore;
static u8 sStepScore[3], sStepsDone;   // each step's score, for the recipe card's step line
static bool sFailed;                // a fishing/trapping game ended the session early

#define QUIT_X 212
#define QUIT_Y 43
// (feel pass) Quit sat against the play area (y 60 down) and failed the run in one tap, the paid ingredients
// with it: a hold starting a few pixels high on the right edge quit. Now the first tap arms it ("Quit?") for 90 frames
static u8 sQuitArm;
static void QuitPill(void)
{
    Text_Pill(QUIT_X, QUIT_Y, 40, 14, sQuitArm ? TC_RED : TC_CHIP_OFF, sQuitArm ? TC_GOLD : TC_RED);
    Text_DrawCentered(QUIT_X + 20, QUIT_Y + 1, sQuitArm ? "Quit?" : "Quit", TC_WHITE);
}
#define BTN_Y  172

// ------------------------------------------------------------------ backdrops
// Real MapleStory maps re-rendered in the house style (tools/mg_scenes.py), drawn on sub BG3
// (8bpp bitmap, bank C +64 KB like the world map) behind the game: palette banks 1..13 are free
// while a minigame runs; the parchment tile rows of the game area are cleared so it shows.

static int sBg3 = -1, sScene = -1;
static int sSceneBot = 19;          // the first tile row under the scene (the footer strip: meters, counters, buttons)

static void SceneOff(void)
{
    Text_SetRowsDark(MG_TITLE_Y / 8, 24, false);    // (a page's navy strips: parchment ink again)
    if (sBg3 >= 0)
        bgHide(sBg3);
    if (sScene >= 0) {
        sScene = -1;
        Ui_PagePanel();
    }
}

// a backdrop file (MGS1, u16 colours, u16, the colours, 256x128 pixels) as it unpacks: colours to the palette, pixels
// to VRAM in halfwords (the pieces are 512 bytes and the pixels start on an even byte: a pair never splits)
typedef struct { u16 *dst; u32 px; bool ok; } SceneLoad;
static void ScenePiece(void *ctx, const u8 *p, u32 n, u32 at)
{
    SceneLoad *ld = ctx;
    u32 i = 0;
    if (at == 0) {
        if (n < 8 || memcmp(p, "MGS1", 4))
            return;
        u32 cols = p[4] | p[5] << 8;
        ld->px = 8 + cols * 2;
        if (ld->px > n)
            return;
        for (u32 k = 0; k < cols; k++)
            BG_PALETTE_SUB[16 + k] = (u16)(p[8 + 2 * k] | p[9 + 2 * k] << 8);
        ld->ok = true;
        i = ld->px;
    }
    if (!ld->ok)
        return;
    for (; i + 1 < n; i += 2) {
        u32 q = at + i - ld->px;                    // the pixel
        if (q < 256 * 128)
            ld->dst[(256 * 64 + q) / 2] = (u16)(p[i] | p[i + 1] << 8);
    }
}

static void SceneOn(int sc)
{
    if (sc < 0 || !gMgSceneFiles[sc]) {
        SceneOff();
        return;
    }
    if (sc == sScene)
        return;
    if (sBg3 < 0)
        sBg3 = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 4, 0);
    bgHide(sBg3);
    bgSetPriority(sBg3, 2);                         // with the parchment; sprites (prio 2) and text (prio 1) on top
    SceneLoad ld = { .dst = bgGetGfxPtr(sBg3) };
    memset(ld.dst, 0, 256 * 64);                    // rows 0..63: transparent (title + header)
    // (memory) streamed straight into VRAM: the whole 33 KB backdrop in the heap at once didn't fit in a
    // busy town (Busk in Peridot during a festival drew on bare parchment)
    if (!Asset_LzStream(gMgSceneFiles[sc], ScenePiece, &ld) || !ld.ok) {
        SceneOff();
        return;
    }
    // The art's first row shows at MG_SCENE_Y (the hint line went to the Guide, so the scene
    // starts right under the title row; it used to start at y 72). The title rows above and a parchment
    // strip below (y 152..191, where the meters, counters and bars sit) stay on paper so text always reads.
    bgSetScroll(sBg3, 0, 64 - MG_SCENE_Y);
    Ui_PagePanel();                                 // (the last scene may have opened other rows)
    sSceneBot = sc == MGSCENE_REVEAL ? 21 : sc == MGSCENE_MINE || sc == MGSCENE_CLAW ||
                sc == MGSCENE_CLAW_WIN || sc == MGSCENE_CLAW_MISS ? 20 : 19;
    Ui_ClearPanelRows(MG_SCENE_Y / 8, sSceneBot);   // the boulder / the claw machine's base stand down to y 159,
                                                    // the Mystery Box's sunburst to 167
    bgShow(sBg3);
    sScene = sc;
}

void Mg_SceneShow(int sc) { SceneOn(sc); }      // for other pages: the Mystery Box's reveal
void Mg_SceneHide(void) { SceneOff(); }

// the rows above and below a scene in the header's navy, light ink on them
void Mg_NavyStrips(int bottomRow)
{
    Ui_Box(0, MG_TITLE_Y / 8, 32, MG_SCENE_Y / 8 - MG_TITLE_Y / 8, gUi9_ribbon);
    Ui_Box(0, bottomRow, 32, 24 - bottomRow, gUi9_ribbon);
    Text_SetRowsDark(MG_TITLE_Y / 8, MG_SCENE_Y / 8, true);
    Text_SetRowsDark(bottomRow, 24, true);
}

// every game's title row and footer in the
// header's navy, the scene's rows in parchment ink again (a card or panel may have turned some dark)
static void Strips(void)
{
    if (sScene < 0)
        return;
    Text_SetRowsDark(MG_SCENE_Y / 8, sSceneBot, false);
    Mg_NavyStrips(sSceneBot);
}

static int SceneFor(const MgGame *g)
{
    if (g == &gMgPunch || g == &gMgDarts || g == &gMgRings) return MGSCENE_CARNIVAL;
    if (g == &gMgClaw) return MGSCENE_CLAW;
    if (g == &gMgCast || g == &gMgReel) return MGSCENE_LAKE;
    if (g == &gMgMine || g == &gMgExcavate || g == &gMgFracture) return MGSCENE_MINE;
    if (g == &gMgLog || g == &gMgFell || g == &gMgLimb) return MGSCENE_FOREST;
    if (g == &gMgHerb) return MGSCENE_GARDEN;
    if (g == &gMgWater) return MGSCENE_PLOT;
    if (g == &gMgTrack) return MGSCENE_BRUSH;
    if (g == &gMgSnare) return MGSCENE_CLEARING;
    if (g == &gMgPins || g == &gMgTumbler) return MGSCENE_WORKBENCH;    // a coffer on the bench
    if (g == &gMgFacet) return MGSCENE_FORGE;       // the gem on the lap: lamp-lit stone on the dark forge
    if (g == &gMgBusk) return MGSCENE_KITCHEN;      // a tune by the hearth
    switch (gMgSkill) {
    case LIFE_ALCHEMY: return MGSCENE_ALCHEMY;
    case LIFE_BLACKSMITHING: return MGSCENE_FORGE;
    case LIFE_TAILORING: return MGSCENE_LOOM;
    case LIFE_CRAFTING: return MGSCENE_WORKBENCH;
    default: return MGSCENE_KITCHEN;
    }
}

// ------------------------------------------------------------------ helpers

// Status flash (replaces the permanent hint line): a chip centred at the top of the play area,
// over the scene, cleared after FLASH_T frames or when the next one comes. Games keep y MG_FLASH_Y..+13
// free of their own text-layer drawing (sprites under it are fine: the chip is on the text layer).
#define FLASH_H 14
#define FLASH_T 96
static s16 sFlashX, sFlashW;
static u16 sFlashT;

static void FlashTiles(bool dark)   // the chip's tiles take the header's light-on-navy ink
{
    if (sFlashW)
        Text_SetRectDark(sFlashX / 8, MG_FLASH_Y / 8, (sFlashX + sFlashW + 7) / 8 - sFlashX / 8,
                         (MG_FLASH_Y + FLASH_H + 7) / 8 - MG_FLASH_Y / 8, dark);
}

static void FlashClear(void)
{
    if (sFlashW) {
        Text_FillRect(sFlashX, MG_FLASH_Y, sFlashW, FLASH_H, TC_CLEAR);
        FlashTiles(false);
    }
    sFlashW = 0;
    sFlashT = 0;
}

void Mg_Flash(const char *msg, u8 color)
{
    FlashClear();
    int w = Text_Width(msg) + 14;
    if (w > 240)
        w = 240;
    sFlashX = (s16)(128 - w / 2);
    sFlashW = (s16)w;
    FlashTiles(true);
    Text_Pill(sFlashX, MG_FLASH_Y, w, FLASH_H, TC_CHIP_OFF, color);
    Text_DrawFit(sFlashX + 7, MG_FLASH_Y + 1, w - 14, msg, color);
    sFlashT = FLASH_T;
}

// One result language for a graded tap across the games: Perfect in
// gold with the rising chime, Great / Good in white, Poor muted, Miss red (the game's own knock already sounds)
void Mg_Grade(int s)
{
    if (s >= 95) {
        Mg_Flash("Perfect", TC_GOLD);
        Sfx_Mg(MGS_PERFECT);
    } else
        Mg_Flash(s >= 75 ? "Great" : s >= 40 ? "Good" : s > 0 ? "Poor" : "Miss",
                 s >= 40 ? TC_WHITE : s > 0 ? TC_MUTED : TC_RED);
}

static void FlashTick(void)
{
    if (sFlashT && --sFlashT == 0)
        FlashClear();
}

void Mg_Bar(int x, int y, int w, int h, int pct, u8 color)
{
    pct = clamp_s32(pct, 0, 100);
    int f = (w - 2) * pct / 100;
    Text_FillRect(x, y, w, h, TC_CHIP_EDGE);
    Text_FillRect(x + 1, y + 1, w - 2, h - 2, TC_CHIP_OFF);
    if (f > 0)
        Text_FillRect(x + 1, y + 1, f, h - 2, color);
}

u8 Mg_Angle(int dx, int dy)
{
    if (!dx && !dy)
        return 0;
    int ax = abs_s32(dx), ay = abs_s32(dy);
    int a = ax >= ay ? ay * 32 / ax : 64 - ax * 32 / ay;   // 0..64 within the quadrant
    if (dx < 0)
        a = 128 - a;
    if (dy < 0)
        a = 256 - a;
    return (u8)a;
}

static const char *Grade(int s)
{
    if (s >= 95) return "Perfect";
    if (s >= 75) return "Great";
    if (s >= 50) return "Good";
    if (s >= 30) return "Okay";
    if (sKind != SES_RECIPE)
        return "Missed";
    u8 k = gRecipes[sRecipe].skill;
    return k == LIFE_COOKING ? "Burnt..." : k == LIFE_ALCHEMY ? "Fizzled..." : "Botched...";
}

static u8 GradeColor(int s) { return s >= 75 ? TC_GOLD : s >= 50 ? TC_GREEN : s >= 30 ? TC_WHITE : TC_RED; }

static void DrawTitle(void)
{
    const MgGame *g = sGames[sGame];
    char b[40];
    Text_FillRect(0, 40, 256, MG_SCENE_Y - 40, TC_CLEAR);
    bool icon = gMgItem != ITEM_NONE && g != &gMgBusk;   // (Busk's instrument stands on its stage; its
    if (icon)                                       // icon here came up in Busk's sprite colours, a green blob)
        SubGfx_SetCell(0, gMgItem, 6, 41, false);
    else
        SubGfx_HideCell(0);
    int tx = icon ? 26 : 8;                         // (no icon: the title from the edge)
    const char *vn = gMgVariant && g->varNames ? g->varNames[gMgVariant] : NULL;
    if (sGameCount > 1)
        snprintf(b, sizeof b, vn ? "%s \x81 %s  (%u/%u)" : "%s%s  (%u/%u)", g->title, vn ? vn : "", sGame + 1, sGameCount);
    else
        snprintf(b, sizeof b, vn ? "%s \x81 %s" : "%s%s", g->title, vn ? vn : "");
    // left of "Ready..." / the grade (no hint line under it any more: the how-to is on the first-time card and in
    // the Journal's Guide). (beta B56: a scrolling title slid under the icon, "~ind") too long for the
    // room: the small font, cut with "..." if it still doesn't fit
    int tw = QUIT_X - 66 - tx;
    if (Text_Width(b) <= tw) {
        Text_Draw(tx, 42, b, TC_GOLD);
    } else {
        Text_SetSmall(true);
        Text_DrawEllipsis(tx, 45, tw, b, TC_GOLD);
        Text_SetSmall(false);
    }
    sQuitArm = 0;
    QuitPill();
}

// ------------------------------------------------------------------ how-to card (first time only)
// The first time you meet a game, and each of its twists, its how-to shows on a card over the scene;
// "Got it" (or A / B) starts the game. From then on it's in the Journal's Guide tab.

const MgGuide gMgGuide[] = {        // Journal order; bits are saved (append only)
    { &gMgChop,   "Chop",      "Cooking",                         0 },
    { &gMgHammer, "Hammer",    "Smithing \x81 Crafting",           4 },
    { &gMgHeat,   "Heat",      "Cooking",                         8 },
    { &gMgForge,  "Forge",     "Smithing",                        11 },
    { &gMgStir,   "Stir",      "Cooking \x81 Alchemy \x81 Tailoring", 14 },
    { &gMgGrind,  "Grind",     "Alchemy \x81 Smithing",            17 },
    { &gMgPry,    "Pry apart", "Crafting",                        20 },
    { &gMgPour,   "Pour",      "Alchemy",                         23 },
    { &gMgStitch, "Stitch",    "Crafting",                        26 },
    { &gMgCast,   "Cast",      "Fishing",                         29, 43 },   // twists 43, 44
    { &gMgReel,   "Reel",      "Fishing",                         30 },
    { &gMgMine,   "Mine",      "Mining",                          33 },
    { &gMgLog,    "Chop (tree)", "Logging",                       36 },
    { &gMgHerb,   "Pull",      "Herbs",                           39, 45 },   // 45, 46
    { &gMgWater,  "Water",     "Farming",                         40, 47 },   // 47, 48
    { &gMgTrack,  "Track",     "Trapping",                        41, 49 },   // 49, 50
    { &gMgSnare,  "Snare",     "Trapping",                        42, 51 },   // 51, 52
    { &gMgPunch,  "Punch King", "Carnival Fair (Oakhaven)",       53 },       // event minigame
    { &gMgClaw,   "UFO Catcher", "Launch Celebration (towns)",    54 },       // the launch event
    // tailoring's own: cutting, sewing, stretching (mg_tailor.c); with their twists, bits 55..63 (all 64 used)
    { &gMgCut,    "Cut",       "Tailoring",                       55 },
    { &gMgSew,    "Sew",       "Tailoring",                       58 },
    { &gMgStretch, "Stretch",  "Tailoring",                       61 },
    // bits 64..79 are the save's two spare bytes (guide.h): Pins and its twists 64..66
    { &gMgPins,   "Pins",      "Lockpicking",                     64 },
    { &gMgFacet,  "Facet",     "Jewelcrafting",                   67 },       // twists 68, 69
    { &gMgBusk,   "Busk",      "Performance (towns, the Croft)",  70 },       // twists 71, 72
    { &gMgTumbler, "Tumbler",  "Lockpicking",                     73 },       // no twists
    // mining's and logging's other games, no twists (bits 78, 79 are the last spare)
    { &gMgExcavate, "Excavate", "Mining",                         74 },
    { &gMgFracture, "Fracture", "Mining",                         75 },
    { &gMgFell,   "Fell",      "Logging",                         76 },
    { &gMgLimb,   "Limb and Buck", "Logging",                     77 },
};
const int gMgGuideCount = sizeof gMgGuide / sizeof gMgGuide[0];
_Static_assert(sizeof gMgGuide / sizeof gMgGuide[0] <= MG_BEST_MAX, "raise MG_BEST_MAX (and SAVE_VERSION)");

// best scores and the perfect-craft streak (save.h mgBest, craftStreak)
static u8 sBest[MG_BEST_MAX];
static u16 sStreak;

void Mg_SaveOut(u8 best[MG_BEST_MAX], u16 *streak)
{
    memcpy(best, sBest, sizeof sBest);
    *streak = sStreak;
}

void Mg_LoadIn(const u8 best[MG_BEST_MAX], u16 streak)
{
    for (int i = 0; i < MG_BEST_MAX; i++)
        sBest[i] = best[i] > 100 ? 100 : best[i];
    sStreak = streak;
}

static int GuideOf(const MgGame *g)
{
    for (int i = 0; i < gMgGuideCount; i++)
        if (gMgGuide[i].game == g)
            return i;
    return -1;
}

#define HT_X 12
#define HT_Y (MG_SCENE_Y + 2)
#define HT_W 232
#define HT_H (190 - HT_Y)
#define HT_OK_W 64
static bool sHowArmed;              // the stylus went down while the card was up (it closes on release)

static bool HowToNeeded(void)
{
    int gi = GuideOf(sGames[sGame]);
    if (gi < 0)
        return false;
    return !Guide_MgSeen(gMgGuide[gi].bit) || (gMgVariant && !Guide_MgSeen(Mg_GuideBit(&gMgGuide[gi], gMgVariant)));
}

static int WrapCount(const char *s, int w, int max)  // the lines Text_DrawWrappedN would draw
{
    int n = 0;
    while (s && *s && n < max) {
        s = Text_WrapSkip(s, w, 1);
        n++;
    }
    return n;
}

static void DrawHowTo(void)
{
    const MgGame *g = sGames[sGame];
    int gi = GuideOf(g);
    bool newGame = gi >= 0 && !Guide_MgSeen(gMgGuide[gi].bit);
    char b[48];
    int x = HT_X + 10, w = HT_W - 20, y = HT_Y + 4;
    // (de-slop: no "How to play: / New twist:" framing, just the game and its rules)
    // the header names the game, and the twist when there is one ("Chop \x81 Rush")
    bool twist = gMgVariant && g->varHints;
    const char *vn = twist && g->varNames ? g->varNames[gMgVariant] : NULL;
    // the card fits its words (a twist alone was two lines on a card for ten): navy, gold edge
    int nHint = newGame ? WrapCount(g->hint, w, twist ? 5 : 8) : 0;
    int nTwist = twist ? WrapCount(g->varHints[gMgVariant], w, newGame ? 3 : 5) : 0;
    int h = 4 + TEXT_LINE_H + 3 + (nHint ? nHint * TEXT_LINE_H + 3 : 0) + nTwist * TEXT_LINE_H + 8 + 16 + 6;
    h = clamp_s32(h, 64, HT_H);
    int okY = HT_Y + h - 21;
    Text_SetRectDark(HT_X / 8, HT_Y / 8, (HT_X + HT_W + 7) / 8 - HT_X / 8, (HT_Y + h + 7) / 8 - HT_Y / 8, true);
    Text_Pill(HT_X, HT_Y, HT_W, h, TC_CHIP_OFF, TC_GOLD);
    if (vn && *vn)
        snprintf(b, sizeof b, "%s \x81 %s", g->title, vn);
    else
        snprintf(b, sizeof b, "%s", g->title);
    Text_DrawCentered(128, y, b, TC_GOLD);
    y += TEXT_LINE_H + 3;
    // a game met before shows only its twist (its how-to is in the Journal's Guide)
    if (newGame)
        y += TEXT_LINE_H * Text_DrawWrappedN(x, y, w, g->hint, TC_WHITE, twist ? 5 : 8) + 3;
    if (twist)
        Text_DrawWrappedN(x, y, w, g->varHints[gMgVariant], TC_WHITE, newGame ? 3 : 5);
    Text_Pill(HT_X + HT_W - 10 - HT_OK_W, okY, HT_OK_W, 16, TC_CHIP_ON, TC_GOLD);
    Text_DrawCentered(HT_X + HT_W - 10 - HT_OK_W / 2, okY + 2, "Got it", TC_GOLD);
}

static void HowToDone(void)
{
    int gi = GuideOf(sGames[sGame]);
    if (gi >= 0) {
        Guide_MgMark(gMgGuide[gi].bit);
        if (gMgVariant)
            Guide_MgMark(Mg_GuideBit(&gMgGuide[gi], gMgVariant));
        Save_RequestSoon();
    }
    Guide_SetInlineCard(false);
}

// Roll the next game's variant: any but the one this game had last time (per game).
static s8 sForceVariant = -1;                       // test mode mg=<name>:<twist>

static void RollVariant(const MgGame *g)
{
    static const MgGame *sWho[24];                  // every game with twists (20 so far) keeps its own slot
    static u8 sLast[24], sNext;
    gMgVariant = 0;
    if (g->varCount < 2)
        return;
    if (sForceVariant >= 0 && sForceVariant < g->varCount) {
        gMgVariant = (u8)sForceVariant;
        return;
    }
    int slot = -1;
    for (int i = 0; i < 24; i++)
        if (sWho[i] == g) slot = i;
    u8 v = (u8)Rng_Range(g->varCount);
    if (slot >= 0 && v == sLast[slot])
        v = (u8)((v + 1 + Rng_Range(g->varCount - 1)) % g->varCount);
    if (slot < 0) {
        slot = sNext;
        sNext = (u8)((sNext + 1) % 24);
        sWho[slot] = g;
    }
    sLast[slot] = v;
    gMgVariant = v;
}

static void HideProps(void)
{
    for (int c = 1; c < ICON_CELLS; c++)
        SubGfx_HideCell(c);
    SubGfx_Specimen(0, 0, 0, false, false);
    for (int i = MG_OAM_FIRST; i <= MG_OAM_LAST; i++)
        SubGfx_UiEx(i, 0, 0, 0, 0, false, false);
    REG_DISPCNT_SUB &= ~(DISPLAY_WIN0_ON | DISPLAY_WIN1_ON);   // a game's window / brighten effect (Chop's notch glow)
    REG_BLDCNT_SUB = 0;
    for (int i = MG_OAM_X_FIRST; i <= MG_OAM_X_LAST; i++)
        SubGfx_UiEx(i, 0, 0, 0, 0, false, false);
    SubGfx_GaugeCloseAll();                         // the bar kit's gauges (VRAM + OAM)
}

// Window 1 = the title row right of the item icon, without sprites: a prop that swings or rises (the pick,
// the axe, the glove) never draws over the title / Quit (open art bug). Outside: everything.
static void ClipTitle(void)
{
    Ui_SubWindow(1, (u16)(24 << 8), (u16)((MG_TITLE_Y << 8) | MG_SCENE_Y));   // x 24..255 (x2 < x1: right edge)
    REG_WININ_SUB = (u16)((REG_WININ_SUB & 0x00FF) | (0x2F << 8));     // every BG + effects, no sprites
    REG_WINOUT_SUB = 0x3F;
    REG_DISPCNT_SUB |= DISPLAY_WIN1_ON;
}

static void StartGame(void)
{
    Guide_SetInlineCard(false);
    ClipTitle();
    Text_FillRect(0, MG_SCENE_Y, 256, 192 - MG_SCENE_Y, TC_CLEAR);
    Text_Flush();                                   // the how-to card off the screen first: it flashed in
    Strips();                                       // the parchment's colours while the game's art loaded
    sGames[sGame]->begin();
    sPhase = PH_READY;
    sTimer = sGame ? 26 : 40;                       // (a recipe's next step comes quicker)
    Text_FillRect(QUIT_X - 64, 43, 60, 12, TC_CLEAR);
    Text_DrawRight(QUIT_X - 6, 43, "Ready...", TC_WHITE);
}

static void BeginGame(void)
{
    Text_InkRestore();                              // a potion's ink back to the theme's
    HeatPuffColors(false);                          // ... and the steam's (Heat's smoke)
    RollVariant(sGames[sGame]);
    FlashClear();
    Text_FillRect(0, MG_SCENE_Y, 256, 192 - MG_SCENE_Y, TC_CLEAR);
    Text_Flush();                                   // gone before the rows change ink: see StartGame
    HideProps();
    SubGfx_UiUnloadProps();                         // the last game's props leave VRAM; this one's load as drawn
    SceneOn(SceneFor(sGames[sGame]));
    Strips();
    DrawTitle();
    if (HowToNeeded()) {                            // first time: the how-to card, then the game
        sPhase = PH_HOWTO;
        sHowArmed = false;
        Guide_SetInlineCard(true);
        DrawHowTo();
        return;
    }
    StartGame();
}

// ------------------------------------------------------------------ session start

static void StartSession(u8 kind)
{
    sKind = kind;
    sGame = 0;
    sScoreSum = 0; sStepsDone = 0;
    sFailed = false;
    gMgNote = NULL;
    sPhase = PH_READY;
    Ui_PushPage(&gPageMinigame);
}

static const MgGame *const kStep[] = { &gMgChop, &gMgHeat, &gMgStir, &gMgGrind, &gMgPour, &gMgHammer, &gMgForge, &gMgStitch, &gMgPry,
                                       &gMgFacet };   // Jewelcrafting's Facet (mg_jewel.c)

static u16 sBatch = 1;              // Make all: batches this play makes

#define MAKE_ALL_MAX 99

u16 Mg_RecipeMax(u16 r)
{
    const RecipeDef *d = &gRecipes[r];
    u32 n = Life_RecipeBatches(r);
    if (n > MAKE_ALL_MAX)
        n = MAKE_ALL_MAX;
    if (Inv_TabOf(d->out) == ITYPE_EQUIP) {     // each piece needs its own slot: never "Bag full! ... lost"
        u32 free = (u32)gInv.capacity[ITYPE_EQUIP] - Inv_Used(ITYPE_EQUIP), per = (u32)d->yieldMax + 2;
        if (Life_ToolKnob(d->skill, LTK_LEGEND) == LEG_WRENCH)
            per = ((u32)d->yieldMax + 1) * 2 + 1;   // Tinker's Last Wrench: a perfect craft makes twice as many
        if (n > free / per)
            n = free / per;
    }
    return (u16)n;
}

// a piece of gear needs a free Equip slot to land in, its bonuses with it
bool Mg_RecipeRoom(u16 r)
{
    return Inv_TabOf(gRecipes[r].out) != ITYPE_EQUIP || Inv_Used(ITYPE_EQUIP) < gInv.capacity[ITYPE_EQUIP];
}

void Mg_StartRecipeN(u16 r, u16 n)
{
    if (n < 1 || n > Mg_RecipeMax(r))
        return;
    for (u16 i = 1; i < n; i++)                 // all but one paid here, the last by Mg_StartRecipe
        Life_RecipePay(r);
    Mg_StartRecipe(r);
    sBatch = n;
}

// a recipe's band against the craft's level: 2 above it, 1 near it, 0 mastered (10+ levels over)
int Mg_RecipeBand(u16 r)
{
    const RecipeDef *d = &gRecipes[r];
    int sk = gLife.level[d->skill];
    return d->lv > sk ? 2 : sk >= d->lv + 10 ? 0 : 1;
}

// spread over recipe levels 1..50 (was 1 + lv/4, which hit 5 at lv 16 for 56% of recipes); one step
// harder above the craft's level, one easier once mastered
u8 Mg_RecipeDifficulty(u16 r)
{
    int band = Mg_RecipeBand(r);
    return (u8)clamp_s32(1 + gRecipes[r].lv / 12 + (band == 2) - (band == 0), 1, 5);
}

void Mg_StartRecipe(u16 r)
{
    const RecipeDef *d = &gRecipes[r];
    sBatch = 1;
    if (!Life_RecipePay(r))
        return;
    sRecipe = r;
    sTint = gRecipeTint[r];
    sInTint = gRecipeInTint[r];
    if (d->skill == LIFE_JEWELCRAFTING) {           // Facet's stone: the jewel cut, or the one being set
        const u16 *t = gRecipeTint[r];
        for (int i = 0; i < d->inCount; i++)
            for (int q = 0; q < RECIPE_COUNT; q++)
                if (gRecipes[q].skill == LIFE_JEWELCRAFTING && gRecipes[q].out == gRecipeIn[d->inFirst + i].item &&
                    gRecipes[q].inCount)
                    t = gRecipeTint[q];
        gMgJewelRgb[0] = (u8)((t[1] & 31) << 3);
        gMgJewelRgb[1] = (u8)((t[1] >> 5 & 31) << 3);
        gMgJewelRgb[2] = (u8)((t[1] >> 10 & 31) << 3);
    }
    sGameCount = 0;
    for (int i = 0; i < 3 && d->steps[i] != STEP_NONE; i++) {
        const MgGame *g = kStep[d->steps[i]];
        if (d->skill == LIFE_TAILORING)             // tailoring's own games for the shared steps: the hide
            g = g == &gMgChop ? &gMgCut : g == &gMgPry ? &gMgStretch : g == &gMgStitch ? &gMgSew : g;   // is cut,
        sGames[sGameCount++] = g;                   // stretched and sewn (no kitchen knife, no pestle)
    }
    gMgItem = gRecipeIn[d->inFirst].item;
    gMgCloth = false;                               // linen for cloth work, leather otherwise (mg_tailor.c)
    for (int i = 0; i < d->inCount; i++) {
        const char *n = gItems[gRecipeIn[d->inFirst + i].item].name;
        if (strstr(n, "Hide") || strstr(n, "Leather") || strstr(n, "Fur") || strstr(n, "Pelt") || strstr(n, "Skin")) {
            gMgCloth = false;
            break;
        }
        if (strstr(n, "Cloth") || strstr(n, "Silk") || strstr(n, "Wool") || strstr(n, "Thread") || strstr(n, "Linen")
            || strstr(n, "Cotton") || strstr(n, "Petal"))
            gMgCloth = true;
    }
    gMgSkill = d->skill;
    gMgDifficulty = Mg_RecipeDifficulty(r);
    Save_RequestSoon();
    StartSession(SES_RECIPE);
}

void Mg_StartFish(void)
{
    gMgSkill = LIFE_FISHING;
    sGames[0] = &gMgCast;
    sGames[1] = &gMgReel;
    sGameCount = 2;
    gMgGather = -1;
    gMgItem = ITEM_NONE;
    gMgDifficulty = 1;
    StartSession(SES_FISH);
}

static u8 sGatherSkill = LIFE_MINING;
static int sFarmSpot, sFarmPlot;
static bool sBonus;                 // the second result line is a bonus (seed), not a failure
static bool sMgExtra;               // minigame_bonus gave one more of the result item

static void MineSetup(void)
{
    sGames[0] = sGatherSkill == LIFE_LOGGING ? Mg_LogPick() : sGatherSkill == LIFE_HERBS ? &gMgHerb : Mg_MinePick();
    sGameCount = 1;
    gMgGather = Life_PickGather(sGatherSkill);
    gMgItem = gMgGather >= 0 ? gGather[gMgGather].item : ITEM_NONE;
    gMgDifficulty = gMgGather >= 0 ? gGather[gMgGather].difficulty : 1;
}

void Mg_StartGather(u8 skill)
{
    sGatherSkill = skill;
    MineSetup();
    StartSession(SES_MINE);
}

void Mg_StartMine(void) { Mg_StartGather(LIFE_MINING); }

void Mg_StartWater(int spot, int plot)
{
    sFarmSpot = spot;
    sFarmPlot = plot;
    sGames[0] = &gMgWater;
    sGameCount = 1;
    gMgItem = ITEM_NONE;
    gMgDifficulty = 1;
    StartSession(SES_WATER);
}

// The Punch King (event minigames): one punch; the punch was counted by EventGame_StartPunch.
void Mg_StartPunch(void)
{
    sGames[0] = &gMgPunch;
    sGameCount = 1;
    gMgItem = ITEM_NONE;
    gMgDifficulty = 1;
    gMgPunchReading = 0;
    StartSession(SES_PUNCH);
}

// Test mode's mg=<name> (testmode.h): that game alone, at difficulty 1, nothing paid or made
void Mg_TestOpen(const char *spec)                   // "<name>" or "<name>:<twist>"
{
    char name[16];
    snprintf(name, sizeof name, "%s", spec);
    char *colon = strchr(name, ':');
    sForceVariant = -1;
    if (colon) {
        *colon = 0;
        sForceVariant = (s8)atoi(colon + 1);
    }
    if (!strcasecmp(name, "busk")) {                // "busk:<song>": that song, from its start
        int song = colon ? sForceVariant : 0;
        sForceVariant = -1;
        Mg_StartPerform(song);
        return;
    }
    for (int i = 0; i < gMgGuideCount; i++)
        if (!strcasecmp(gMgGuide[i].name, name)) {
            const MgGame *g = gMgGuide[i].game;
            sGames[0] = g;
            sGameCount = 1;
            gMgItem = 1;                            // some item (Logging wants timber, fishing shows its catch)
            gMgSkill = g == &gMgForge || g == &gMgHammer ? LIFE_BLACKSMITHING : g == &gMgPour || g == &gMgGrind
                     ? LIFE_ALCHEMY : g == &gMgCut || g == &gMgSew || g == &gMgStretch ? LIFE_TAILORING : LIFE_COOKING;
            if (strstr(spec, "alchemy"))            // "stir:0:alchemy": the step at the alchemy table
                gMgSkill = LIFE_ALCHEMY;
            if (g == &gMgPins || g == &gMgTumbler) {                    // a tier 2 lock: four pins, the base band
                gMgSkill = LIFE_LOCKPICKING;
                gMgLockPins = 4;
                gMgLockBand = 3;
            }
            sTint = sInTint = NULL;
            gMgCloth = g == &gMgSew;                // the test shows both looks
            gMgDifficulty = 1;
            gMgPunchReading = 0;
            StartSession(SES_PUNCH);
            return;
        }
    // the midway booths aren't Guide games (its 64 bits are full): by name, no ticket taken
    if (!strcasecmp(name, "dart toss") || !strcasecmp(name, "ring toss"))
        Mg_StartMidway(!strcasecmp(name, "ring toss"));
}

// The launch event's UFO Catcher: one UFO Token a try.
void Mg_StartClaw(void)
{
    if (!Inv_Take(gClawToken, 1)) {
        Ui_Toast("No UFO Tokens", TC_MUTED);
        return;
    }
    sGames[0] = &gMgClaw;
    sGameCount = 1;
    gMgItem = gClawToken;
    gMgDifficulty = 1;
    gMgClawCapsule = -1;
    Save_RequestSoon();
    StartSession(SES_CLAW);
}

// the midway booths too: "Tap (or A) to throw" (mg_midway.c) never saw A, it went to the hero.
// and the Punch King
// and the crafting games, where the hero is safe standing still: a town or the Croft. Out in the field (a crafting kit) he
// keeps his buttons and the game its stylus, unless auto-hunt plays him
static bool CraftKeys(void)
{
    return sKind == SES_RECIPE && (gAutoHunt.enabled || (gLevel.info && gLevel.info->town) || Croft_IsHome());
}

bool Mg_NavKeys(void)
{
    return (sKind == SES_CLAW || sKind == SES_MIDWAY || sKind == SES_PUNCH || CraftKeys()) &&
           Ui_CurrentPage() == &gPageMinigame;
}
bool Mg_EventGame(void) { return (sKind == SES_CLAW || sKind == SES_PUNCH || sKind == SES_MIDWAY) && Ui_CurrentPage() == &gPageMinigame; }

// the Carnival's dart / ring toss: one play a ticket (paid by EventGame_StartMidway)
static u8 sMidGame;
static u16 sMidTickets;
static bool sMidBest;
void Mg_StartMidway(int game)
{
    sMidGame = (u8)(game ? 1 : 0);
    sGames[0] = game ? &gMgRings : &gMgDarts;
    sGameCount = 1;
    gMgItem = ITEM_NONE;
    gMgDifficulty = 1;
    gMgMidwayReading = 0;
    StartSession(SES_MIDWAY);
}

// Lockpicking (mysterybox.c checked the level, the key and the bag). The lock's shape from the coffer's tier
// against the hero's Lockpicking: 3 / 4 / 5 pins (one fewer 15 levels over the coffer's), the set band +-3 px, +1 for
// each 10 levels over (at most +-6); the key widens it and slows the springs (mg_lock.c LockBegin)
static u16 sCoffer;
static bool sLockOpened;
#define LOCK_OPEN_AT 40             // the score that opens a coffer
#define LOCK_TUMBLER_IN 3           // 1 lock in 3 is a Tumbler

static void LockSetup(void)                         // each try rolls its game
{
    sGames[0] = Rng_Range(LOCK_TUMBLER_IN) ? &gMgPins : &gMgTumbler;
    int tier = Coffer_Tier(sCoffer), over = gLife.level[LIFE_LOCKPICKING] - Coffer_Level(sCoffer);
    if (over < 0)
        over = 0;
    gMgLockPins = clamp_s32(2 + tier - (over >= 15), 3, 5);
    gMgLockBand = clamp_s32(3 + over / 10, 3, 6);
    gMgDifficulty = (u8)clamp_s32(tier, 1, 5);
    gMgItem = sCoffer;
    gMgSkill = LIFE_LOCKPICKING;
}

void Mg_StartLock(u16 coffer)
{
    sCoffer = coffer;
    sLockOpened = false;
    sGameCount = 1;
    LockSetup();
    StartSession(SES_LOCK);
}

// Performance: a song for a crowd (a town) or the pets and Hopper (the Croft)
static bool sPerfBuff;
static u32 sPerfTips;

void Mg_StartPerform(int song)
{
    gMgSong = song;
    sGames[0] = &gMgBusk;
    sGameCount = 1;
    gMgSkill = LIFE_PERFORMANCE;
    gMgItem = Life_ToolOn(LIFE_PERFORMANCE);
    gMgDifficulty = (u8)clamp_s32(1 + Perform_SongLv(song) / 10, 1, 5);
    sPerfBuff = false;
    sPerfTips = 0;
    StartSession(SES_PERFORM);
}

void Mg_StartTrap(u8 t)
{
    if (!Life_TrapBaitOk(t) || Life_TrapWait(t))
        return;
    Life_TrapPayBait(t);
    sTrap = t;
    sGames[0] = &gMgTrack;
    sGames[1] = &gMgSnare;
    sGameCount = 2;
    gMgSpecies = gTraps[t].species;
    gMgTrackType = gTrapTrack[t];
    gMgTame = Pet_CanTame(t);
    gMgItem = gTrapItems[gTraps[t].baitFirst].item;
    gMgDifficulty = (u8)clamp_s32(1 + gTraps[t].lv / 4, 1, 5);
    Save_RequestSoon();
    StartSession(SES_TRAP);
}

// ------------------------------------------------------------------ result

static bool sCanAgain;
static u8 sResT;                    // frames the result card has been up
#define RES_KEYS 60                 // ... before A / Left / Right count on it (a last mashed press pays for nothing)
static u32 sStreakExp;              // the perfect streak's part of sExpGain
static u16 sOutItem, sOutCount, sFailItem, sFailCount;
static u32 sExpGain;
static bool sLevelUp;
static int sCraftPlus;              // craft_success points added to a recipe score
static int sStars = -1;             // quality stars of a food / potion batch (0..3), -1 = not a starred item
static int sPopT = -1;              // the result card's item pop-in frame (-1 = none)
static s32 sResX;                   // where the hero stood when the result came up (walking off closes it)
static const LevelInfo *sResMap;
static ItemEnh sCrafted;            // best crafted bonus roll of this batch (gear recipes)
static int CraftSign(int x, int y)   // the piece just made against what is worn: the arrow and the item levels
{
    GearCmp g;
    return Gear_Compare(sOutItem, &sCrafted, &g) && g.dir ? UiUpgrade_Sign(x + 5, y, &g) : x;
}

static void Give(u16 item, u16 n)
{
    if (item != ITEM_NONE && n)
        Mail_Overflow(item, Inv_Add(item, n), MSRC_CRAFT);     // no room: mailed
}

// the Punch King's result (eventgame.c pays it)
static int sPunchMark;
static u32 sPunchMeso;
static u16 sPunchPrize, sPunchPrizeN, sPunchGrist;
static bool sPunchBest;

#define STREAK_PCT 4
#define STREAK_MAX 20

static void Resolve(void)
{
    if (sKind == SES_CLAW) {                        // the capsule's prize, straight into the bag (else by mail)
        sOutItem = ITEM_NONE;
        sOutCount = 0;
        if (!sFailed && gMgClawCapsule >= 0) {         // (paid by mg_claw.c when it reached the chute)
            sOutItem = gMgClawPrize;
            sOutCount = gMgClawPrizeN;
        }
        sCanAgain = Inv_Count(gClawToken) > 0;
        Save_RequestSoon();
        return;
    }
    if (sKind == SES_MIDWAY) {                      // tickets back, by the reading (eventgame.c)
        int reading = sFailed ? 0 : gMgMidwayReading;
        sMidTickets = EventGame_MidwayResult(sMidGame, reading, &sMidBest);
        sLastScore = reading;
        sCanAgain = EventGame_MidwayTickets() > 0;
        Save_RequestSoon();
        return;
    }
    if (sKind == SES_PUNCH) {                       // no life skill: the machine's prizes instead
        int reading = sFailed ? 0 : gMgPunchReading;
        sPunchMark = EventGame_PunchResult(reading, &sPunchMeso, &sPunchPrize, &sPunchPrizeN, &sPunchGrist, &sPunchBest);
        sLastScore = reading;
        sCanAgain = EventGame_PunchesLeft() > 0;
        Save_RequestSoon();
        return;
    }
    int score = sGameCount ? sScoreSum / sGameCount : 0;
    u8 skill = LIFE_COOKING;
    sOutItem = sFailItem = ITEM_NONE;
    sBonus = false;
    sOutCount = sFailCount = 0;
    sExpGain = 0;
    u16 times = 1;                                  // the plays this result stands for (Make N: N)
    if (sKind == SES_RECIPE) {
        const RecipeDef *d = &gRecipes[sRecipe];
        skill = d->skill;
        sOutItem = d->out;
        // craft_success (Tailor): steadier hands -> counts as a higher score
        int cs = (int)clamp_s32(gPlayer.stats.v[STAT_CRAFT_SUCCESS], 0, 60);
        int eff = score + cs > 100 ? 100 : score + cs;
        sCraftPlus = eff - score;
        score = eff;
        int leg = Life_ToolKnob(skill, LTK_LEGEND);    // (fork CE) the crafting legendaries (life.h)
        if (leg == LEG_STARFALL && score >= 80)
            score = 100;
        if (leg == LEG_WEEPING && score < 40)
            score = 40;
#ifdef DEBUG_CRAFT
        score = 100;                                // test build: perfect crafts
#endif
        sOutCount = (u16)(d->yieldMin + ((d->yieldMax - d->yieldMin) * score + 50) / 100 + (score >= 95));
        if (score < 40 && d->fail != d->out) {
            sFailItem = d->fail;
            sFailCount = 1;
        }
        sExpGain = (u32)d->exp * (40 + score * 6 / 10) / 100;
        if (sBatch > 1) {                           // Make all: the one score, every batch
            sOutCount = (u16)(sOutCount * sBatch);
            sFailCount = (u16)(sFailCount * sBatch);
            sExpGain *= sBatch;
            times = sBatch;
        }
        sBatch = 1;
        if (leg == LEG_WRENCH && score >= 95)
            sOutCount *= 2;
        if (leg == LEG_MOONTHREAD && sOutCount) {
            time_t now = time(NULL);
            struct tm *tm = localtime(&now);
            if (tm && (tm->tm_hour >= 20 || tm->tm_hour < 6))
                sOutCount++;
        }
        sStars = gItems[sOutItem].starFirst != ITEM_NONE ? 0 : -1;
        sCanAgain = Life_RecipeBatches(sRecipe) > 0;    // (gear also needs a free Equip slot: Mg_RecipeRoom, below)
        // food / potions: quality stars from the score (+ half of craft_quality); the whole batch
        if (score >= 40 && gItems[sOutItem].starFirst != ITEM_NONE) {
            int sq = score + (int)clamp_s32(gPlayer.stats.v[STAT_CRAFT_QUALITY], 0, 60) / 2;
            int stars = sq >= 95 ? 3 : sq >= 85 ? 2 : sq >= 70 ? 1 : 0;
            if (leg == LEG_HEARTH && Rng_Range(10) == 0)
                stars = 3;                          // (fork CE) Hearthmother's Pan: Inspired
            sStars = stars;
            if (stars)
                sOutItem = (u16)(gItems[sOutItem].starFirst + stars - 1);
        }
    } else if (sKind == SES_FISH) {
        skill = LIFE_FISHING;
        score = sFailed ? 0 : sLastScore;
        if (!sFailed && gMgGather >= 0) {
            const GatherDef *f = &gGather[gMgGather];
            sOutItem = f->item;
            sOutCount = 1 + (score >= 95);
            if (gMgTwin)
                sOutCount *= 2;                     // (fork CC) Tidewife's Rod: the second fish
            sExpGain = 8 + 6u * f->difficulty;
            if (score >= 95)
                sExpGain += sExpGain / 2;
        } else {
            sExpGain = 2;
        }
        sCanAgain = Life_Where(LIFE_FISHING) == LWHERE_OK;
    } else if (sKind == SES_MINE) {
        skill = sGatherSkill;
        score = sFailed ? 0 : sLastScore;
        bool herbs = skill == LIFE_HERBS;
        u16 n = herbs ? (u16)(gMgHerbPulled + (score >= 95)) : (u16)(score > 0 ? 1 + score / 40 : 0);
        if (herbs && !n && Life_ToolKnob(LIFE_HERBS, LTK_LEGEND) == LEG_THORNLESS)
            n = 1;                                  // (fork CE) Thornless Gloves: a broken pull still gives one herb
        if (gMgGather >= 0 && n) {
            sOutItem = gGather[gMgGather].item;
            sOutCount = n;
            sExpGain = (u32)(6 + 5 * gGather[gMgGather].difficulty) * (50 + score) / 100;
        } else {
            sExpGain = 2;
        }
        // herb picking sometimes turns up seeds you can grow (Farming)
        if (herbs && n && (int)Rng_Range(100) < SEED_CHANCE_PCT) {
            int pick = -1;                          // weighted: kitchen seeds often, rare ones seldom
            u32 seen = 0;
            for (int c = 0; c < CROP_COUNT; c++)
                if (gCrops[c].herbWeight && gCrops[c].lv <= gLife.level[LIFE_FARMING] + 2) {
                    seen += gCrops[c].herbWeight;
                    if (Rng_Range(seen) < gCrops[c].herbWeight)
                        pick = c;
                }
            if (pick >= 0) {
                sFailItem = gCrops[pick].seed;
                sFailCount = 1;
                sBonus = true;
            }
        }
        sCanAgain = Life_Where(skill) == LWHERE_OK;
    } else if (sKind == SES_LOCK) {                 // the coffer opens at 40+, else it stays in the bag
        static const u16 kExp[4] = { 0, 150, 400, 800 };   // a coffer is rare (1 in 400 kills): each pick pays well
        skill = LIFE_LOCKPICKING;
        score = sFailed ? 0 : sLastScore;
        int tier = Coffer_Tier(sCoffer), lv = Coffer_Level(sCoffer);
        sLockOpened = score >= LOCK_OPEN_AT && Coffer_Open(sCoffer);
        if (sLockOpened) {
            sExpGain = (u32)kExp[tier] * (50 + score) / 150;
            if (gLife.level[skill] >= lv + 20)
                sExpGain /= 2;                      // a lock far under your level teaches less
        } else {
            sExpGain = kExp[tier] / 10;
        }
        sCanAgain = !sLockOpened && Inv_Count(sCoffer) && gLife.level[skill] >= lv &&
                    Life_Where(LIFE_LOCKPICKING) == LWHERE_OK;
    } else if (sKind == SES_PERFORM) {              // tips, EXP, and the song's buff for a good one
        skill = LIFE_PERFORMANCE;
        score = sFailed ? 0 : sLastScore;
        int lv = Perform_SongLv(gMgSong);
        sExpGain = (u32)(30 + 6 * lv) * (50 + score) / 150;
        if (gLife.level[skill] >= lv + 20)
            sExpGain /= 2;
        sPerfTips = score >= 20 ? (u32)(40 + 12 * lv) * score / 100 : 0;
        if (Croft_IsHome())
            sPerfTips /= 2;                         // the Croft's audience: the pets and Hopper
        bool lark = Life_ToolKnob(LIFE_PERFORMANCE, LTK_LEGEND) == LEG_LARK;   // (the Lark's Lyre: the crowd sings along)
        if (lark)
            sPerfTips *= 2;                         // (before paying; the card showed double, the purse got half)
        gPlayer.meso += sPerfTips;
        sPerfBuff = score >= 60;
        if (sPerfBuff)
            Life_StartBuffFor(Perform_SongBuff(gMgSong), lark ? 30 * 60 : 0);
        Quest_OnSong(gMgSong, gLevel.info ? (int)(gLevel.info - gLevels) : -1, score);
        Festival_OnSong(score);            // the Minstrels' Fair's task
        sCanAgain = Life_Where(skill) == LWHERE_OK;
    } else if (sKind == SES_WATER) {
        skill = LIFE_FARMING;
        score = sFailed ? 0 : sLastScore;
        if (score >= 30)                            // a poor watering doesn't use up your one watering
            Farm_Water(sFarmSpot, sFarmPlot, score);
        sExpGain = 4 + (u32)score / 10;
        if (score >= 30)
            gMgNote = score >= 70 ? "Well watered: it will grow faster and yield more." : "Watered. It will grow a little faster.";
        sCanAgain = false;
    } else {
        skill = LIFE_TRAPPING;
        score = sFailed ? 0 : 100;
        sCanAgain = false;
        if (!sFailed) {
            const TrapDef *t = &gTraps[sTrap];
            Life_TrapCaught(sTrap);
            sExpGain = (20 + 3u * t->lv) * (120u + t->cooldownMin) / 120;   // longer waits pay more
            if (Mobs_SpawnLured(t->species, sTrap))
                gMgNote = "It wanders onto the map.";
            else {
                Life_GiveTrapLoot(sTrap);
                gMgNote = "No room for it here: its materials are yours.";
            }
        } else {
            sExpGain = 3;
        }
    }
    // each perfect craft in a row after the first adds 4 %
    // of the craft's EXP, 20 % at most (six in a row); anything less than perfect starts it over. A batch is one craft.
    sStreakExp = 0;
    if (sKind == SES_RECIPE) {
        sStreak = !sFailed && score >= 95 ? (u16)(sStreak < 999 ? sStreak + 1 : 999) : 0;
        if (sStreak > 1) {
            int pct = clamp_s32((sStreak - 1) * STREAK_PCT, 0, STREAK_MAX);
            sStreakExp = (sExpGain * (u32)pct + 99) / 100;
            sExpGain += sStreakExp;
        }
    }
    // minigame_bonus (Homesteader etc.): +% life EXP, and that % chance of one extra result item
    s32 mb = clamp_s32(gPlayer.stats.v[STAT_MINIGAME_BONUS], 0, 400);
    sMgExtra = false;
    if (mb) {
        sExpGain = sExpGain * (u32)(100 + mb) / 100;
        if (sOutItem != ITEM_NONE && sOutCount && (s32)Rng_Range(100) < mb) {
            sOutCount++;
            sMgExtra = true;
        }
    }
    // gear powers: Extra Helping (a dish), Full Basket (anything gathered)
    int more = sKind == SES_RECIPE ? (gMgSkill == LIFE_COOKING ? PWX_DISH : -1) :
               gMgSkill == LIFE_MINING || gMgSkill == LIFE_LOGGING || gMgSkill == LIFE_HERBS || gMgSkill == LIFE_FISHING ||
               gMgSkill == LIFE_FARMING ? PWX_GATHER : -1;
    if (more >= 0 && !sMgExtra && sOutItem != ITEM_NONE && sOutCount && Pw_Chance(more)) {
        sOutCount++;
        sMgExtra = true;
    }
    memset(&sCrafted, 0, sizeof sCrafted);
    if (sKind == SES_RECIPE && sOutItem != ITEM_NONE && Inv_TabOf(sOutItem) == ITYPE_EQUIP) {
        // crafted gear rolls bonus stats: better score + craft_quality -> more of them
        int q = (int)clamp_s32(gPlayer.stats.v[STAT_CRAFT_QUALITY], 0, 60);
#ifdef DEBUG_CRAFT
        q = 40;
#endif
        for (u16 k = 0; k < sOutCount; k++) {
            ItemEnh e;
            memset(&e, 0, sizeof e);
            Enh_CraftRoll(sOutItem, score, q, &e, Rng_Range);
            if (Enh_Bonuses(&e) > Enh_Bonuses(&sCrafted))
                sCrafted = e;
            Feat_Max(FEAT_MASTERWORK, (u32)Enh_Bonuses(&e));
            if (Inv_AddEquip(sOutItem, &e) < 0) {
                Mail_Overflow(sOutItem, (u16)(sOutCount - k), MSRC_CRAFT);   // mailed, plain (was lost)
                break;
            }
        }
    } else {
        Give(sOutItem, sOutCount);
    }
    Give(sFailItem, sFailCount);
    if (sKind == SES_RECIPE && !Mg_RecipeRoom(sRecipe))
        sCanAgain = false;
    if (sKind == SES_RECIPE && sOutCount) {
        Feat_Add(FEAT_CRAFTED, sOutCount);
        Life_MarkMade(sRecipe);                     // the Life page's Auto make opens for it
    }
    else if ((sKind == SES_FISH || sKind == SES_MINE) && sOutCount)
        Feat_Add(FEAT_GATHERED, 1);
    sLevelUp = Life_AddExp(skill, sExpGain);
    if (!sFailed) {
        // a batch of N counts as
        // N sessions for the daily, the town's standing, an errand and quest goals
        for (u16 k = 0; k < times; k++) {
            Daily_OnLife();
            Errand_OnLife();
            Quest_OnLife(skill);
        }
        Rep_Add(Rep_Here(), (u32)REP_LIFE * times);
        if (skill == LIFE_MINING)
            Boss_OnMine();                  // dig too deep and something digs back (Peridot Quarry)
        if (sKind == SES_MINE && gLifeSkills[skill].node != 0xFF && Node_Gathered(gLifeSkills[skill].node)) {
            static const char *const kSpent[3] = { "The vein is spent", "The timber is spent", "The patch is picked clean" };
            Ui_Toast(kSpent[gLifeSkills[skill].node < 3 ? gLifeSkills[skill].node : 0], TC_MUTED);
            sCanAgain = false;              // nothing left here to gather again
        }
    }
    sLastScore = score;
    Save_RequestSoon();
}

#define RC_X    16              // the result card
#define RC_W    224
#define RC_Y    44
#define RC_H    124
#define RC_BX   28              // bars
#define RC_BW   200
#define POP_N   12
#define POP_CY  78
#define RES_R   (RC_X + RC_W - 8)   // text's right edge on the card
#define RES_FOOT 21             // the footer strip under the card (the buttons)

// (the polish pass: "plain parchment" results) every result on a navy card over the game's own scene,
// dimmed, the title and footer strips navy. No scene art: the parchment, the card still navy.
static void ResultFrame(void)
{
    int g = sGameCount ? (sGame < sGameCount ? sGame : sGameCount - 1) : 0;
    SceneOn(sKind == SES_CLAW ? MGSCENE_CLAW : sGameCount ? SceneFor(sGames[g]) : -1);
    if (sScene >= 0) {
        Ui_ClearPanelRows(MG_SCENE_Y / 8, RES_FOOT);
        Text_SetRowsDark(MG_SCENE_Y / 8, RES_FOOT, false);
        Mg_NavyStrips(RES_FOOT);
        REG_BLDCNT_SUB = BLEND_FADE_BLACK | BLEND_SRC_BG3;    // the scene steps back behind the card
        REG_BLDY_SUB = 7;
    }
    Text_SetRectDark(RC_X / 8, RC_Y / 8, RC_W / 8, (RC_Y + RC_H + 7) / 8 - RC_Y / 8, true);
}

static void DrawMidwayResult(void)
{
    char b[48];
    int r = sLastScore;
    Text_Pill(RC_X, RC_Y, RC_W, RC_H, TC_CHIP_OFF, sFailed || r < 300 ? TC_CHIP_EDGE : TC_GOLD);
    Text_DrawCentered(128, 48, sMidGame ? "Ring Toss" : "Dart Toss", TC_GOLD);
    snprintf(b, sizeof b, "%d points", r);
    Text_DrawCentered(128, 62, b, TC_WHITE);
    if (sMidBest)
        Text_DrawCentered(128, 76, "A new best!", TC_GOLD);
    else {
        snprintf(b, sizeof b, "Your best: %u", EventGame_MidwayBest(sMidGame));
        Text_DrawCentered(128, 76, b, TC_MUTED);
    }
    if (sMidTickets) {
        SubGfx_SetCell(1, ITEM_CARNIVAL_TICKET, 64, 92, false);
        UiTip_Spot(ITEM_CARNIVAL_TICKET, 62, 90, 20, 20);
        snprintf(b, sizeof b, "%ux %s", sMidTickets, gItems[ITEM_CARNIVAL_TICKET].name);
        Text_DrawFit(84, 94, RES_R - 84, b, Text_RarityColor(gItems[ITEM_CARNIVAL_TICKET].rarity));
    } else
        Text_DrawCentered(128, 94, "No prize", TC_MUTED);
    int won = EventGame_MidwayWonToday();           // the booths' daily prize cap
    snprintf(b, sizeof b, "Prizes today: %d of %d", won, MIDWAY_WON_DAY);
    Text_DrawCentered(128, 118, b, won >= MIDWAY_WON_DAY ? TC_GOLD : TC_MUTED);
    int left = EventGame_MidwayTickets();
    snprintf(b, sizeof b, "%s: %d", gItems[ITEM_CARNIVAL_TICKET].name, left);
    Text_DrawCentered(128, 154, b, left ? TC_WHITE : TC_MUTED);
    if (sCanAgain) {
        Text_Pill(60, BTN_Y, 64, 16, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(92, BTN_Y + 2, "Again", TC_GOLD);
    }
    Text_Pill(132, BTN_Y, 64, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(164, BTN_Y + 2, "Back", TC_WHITE);
}

static void DrawPunchResult(void)
{
    char b[48];
    int r = sLastScore;
    Text_Pill(RC_X, RC_Y, RC_W, RC_H, TC_CHIP_OFF, sFailed || r < 300 ? TC_CHIP_EDGE : TC_GOLD);
    Text_DrawCentered(128, 48, sFailed ? "You walked away..." : r >= 900 ? "LEGENDARY PUNCH!" : r >= 700 ? "Mighty!" :
                      r >= 500 ? "Strong!" : r >= 300 ? "Not bad!" : "A gentle tap...", sFailed || r < 300 ? TC_RED : TC_GOLD);
    snprintf(b, sizeof b, "Reading %d", r);
    Text_DrawCentered(128, 62, b, TC_WHITE);
    if (sPunchBest)
        Text_DrawCentered(128, 76, "A new best!", TC_GOLD);
    else {
        snprintf(b, sizeof b, "Your best: %u", gEventGame.punchBest);
        Text_DrawCentered(128, 76, b, TC_MUTED);
    }
    int y = 94;
    if (sPunchMeso) {
        snprintf(b, sizeof b, "+%lu meso", (unsigned long)sPunchMeso);
        Text_DrawCentered(128, y, b, TC_GOLD);
        y += 14;
    }
    if (sPunchMark >= 0) {
        snprintf(b, sizeof b, "Over %u for the first time! Prize:", EventGame_PunchMark(sPunchMark));
        Text_SetSmall(Text_Width(b) > RC_W - 16);
        Text_DrawCentered(128, y, b, TC_GREEN);
        Text_SetSmall(false);
        y += 16;
        if (sPunchPrize != ITEM_NONE) {
            SubGfx_SetCell(1, sPunchPrize, 64, y - 2, false);
            UiTip_Spot(sPunchPrize, 62, y - 4, 20, 20);
            snprintf(b, sizeof b, "%ux %s", sPunchPrizeN, gItems[sPunchPrize].name);
            Text_DrawFit(84, y, RES_R - 84, b, Text_RarityColor(gItems[sPunchPrize].rarity));
            y += 18;
        }
        if (sPunchGrist) {
            snprintf(b, sizeof b, "+%u Grist", sPunchGrist);
            Text_DrawCentered(128, y, b, TC_EPIC);
            y += 14;
        }
    }
    int left = EventGame_PunchesLeft();
    snprintf(b, sizeof b, left ? "Punches left today: %d" : "No punches left today.", left);
    Text_DrawCentered(128, 154, b, left ? TC_WHITE : TC_MUTED);
    if (sCanAgain) {
        Text_Pill(60, BTN_Y, 64, 16, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(92, BTN_Y + 2, "Punch!", TC_GOLD);
    }
    Text_Pill(132, BTN_Y, 64, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(164, BTN_Y + 2, "Back", TC_WHITE);
}

// ------------------------------------------------------------------ the craft result card
// (beta B58: "plain parchment, mostly empty") a card: the made item pops in, its quality stars, the
// score against the grade marks, the rank's progress. Back (or B) closes it, and so does walking away.

static void PopHide(void)
{
    sPopT = -1;
    SubGfx_DragEx(1, 0, 0, 0, 0, false);
}

static void PopStep(void)       // 0 -> 2.5x -> 2x (the 16 px icon at double size)
{
    if (sPopT < 0 || sPopT > POP_N)
        return;
    int t = sPopT++;
    int s = t < 7 ? 32 + (640 - 32) * t / 7 : 640 - (640 - 512) * (t - 7) / (POP_N - 7);
    SubGfx_DragEx(1, 128, POP_CY, s, 0, true);
}

// The card's foot: the skill EXP gained, its rank (gold on a level up) and the rank's progress bar (y .. y + 17)
static void ExpRow(u8 skill, int y)
{
    char b[48], r[32];
    u8 lv = gLife.level[skill];
    snprintf(r, sizeof r, "Lv %u %s", lv, Life_RankName(lv));
    snprintf(b, sizeof b, "+%lu %s EXP", (unsigned long)sExpGain, gLifeSkills[skill].name);
    if (Text_Width(b) + Text_Width(r) + 6 > RC_BW)     // "+312 Smithing EXP" ran into the rank
        snprintf(b, sizeof b, "+%lu EXP", (unsigned long)sExpGain);
    Text_Draw(RC_BX, y, b, TC_GREEN);
    Text_DrawRight(RC_BX + RC_BW, y, r, sLevelUp ? TC_GOLD : TC_MUTED);
    u32 need = Life_ExpToNext(lv);
    Mg_Bar(RC_BX, y + 12, RC_BW, 5, lv >= LIFE_MAX_LEVEL || !need ? 100 : (int)(gLife.exp[skill] * 100 / need), TC_GREEN);
}

// "Chop 92  Heat 61  Pour 88", right-aligned in [x0, x1]; the scores alone when the names don't fit
static void StepLine(int x0, int x1, int y)
{
    char b[8];
    Text_SetSmall(true);
    for (int names = 1; names >= 0; names--) {
        int w = 0;
        for (int i = 0; i < sStepsDone; i++) {
            snprintf(b, sizeof b, "%u", sStepScore[i]);
            w += (i ? 6 : 0) + Text_Width(b) + (names ? Text_Width(sGames[i]->title) + 3 : 0);
        }
        if (w > x1 - x0 && names)
            continue;
        int x = x1 - w;
        for (int i = 0; i < sStepsDone; i++) {
            if (i)
                x += 6;
            if (names)
                x = Text_Draw(x, y + 2, sGames[i]->title, TC_MUTED) + 3;
            snprintf(b, sizeof b, "%u", sStepScore[i]);
            x = Text_Draw(x, y + 2, b, GradeColor(sStepScore[i]));
        }
        break;
    }
    Text_SetSmall(false);
}

static void DrawRecipeResult(void)
{
    char b[48];
    int score = sLastScore;
    u8 skill = gRecipes[sRecipe].skill;
    Text_Pill(RC_X, RC_Y, RC_W, RC_H, TC_CHIP_OFF, TC_GOLD);
    if (sStreakExp) {                               // "Perfect x3" and what the streak added
        snprintf(b, sizeof b, "%s x%u", Grade(score), sStreak);
        Text_DrawCentered(128, RC_Y + 3, b, GradeColor(score));
        snprintf(b, sizeof b, "+%lu EXP", (unsigned long)sStreakExp);
        Text_SetSmall(true);
        Text_DrawRight(RC_X + RC_W - 10, RC_Y + 5, b, TC_GREEN);
        Text_SetSmall(false);
    } else
        Text_DrawCentered(128, RC_Y + 3, Grade(score), GradeColor(score));
    int y = POP_CY + 20;
    if (sOutItem != ITEM_NONE && sOutCount) {
        SubGfx_SetCell(1, sOutItem, 0, 0, false);  // loads the icon; the pop draws it
        UiTip_Spot(sOutItem, 128 - 18, POP_CY - 18, 36, 36);
        SubGfx_HideCell(1);
        sPopT = 0;
        PopStep();
        snprintf(b, sizeof b, "%ux %s", sOutCount, gItems[sOutItem].name);
        if (sMgExtra)
            strcat(b, " (+1)");
        Text_SetSmall(Text_Width(b) > RC_W - 16);
        Text_DrawCentered(128, y, b, Text_RarityColor(gItems[sOutItem].rarity));
        Text_SetSmall(false);
    }
    y += 13;
    if (sFailItem != ITEM_NONE && sFailCount) {     // a botched batch's leftover
        snprintf(b, sizeof b, "%ux %s", sFailCount, gItems[sFailItem].name);
        Text_DrawCentered(128, y, b, TC_MUTED);
    } else if (sStars >= 0) {                       // quality: three stars, the earned ones gold
        for (int i = 0; i < 3; i++)
            Text_Draw(128 - 15 + i * 10, y, "\x82", i < sStars ? TC_GOLD : TC_CHIP_EDGE);
    } else if (Inv_TabOf(sOutItem) == ITYPE_EQUIP && sOutItem != ITEM_NONE) {   // crafted gear: its bonus stats
        if (Enh_QualityName(&sCrafted)) {
            int n = 0;
            b[0] = 0;
            for (int k = 0; k < ENH_BONUS && sCrafted.bv[k]; k++, n++) {
                char p[32];
                char l[28];
                Enh_BonusLabel(&sCrafted, k, l, sizeof l);
                snprintf(p, sizeof p, "%s%s", k ? ", " : "", l);
                strncat(b, p, sizeof b - strlen(b) - 1);
            }
            int x = Text_Draw(RC_X + 10, y, Enh_QualityName(&sCrafted), Enh_QualityColor(&sCrafted));
            x = CraftSign(x, y + 1);
            if (n) {
                Text_SetSmall(true);
                Text_DrawEllipsis(x + 6, y + 3, RC_X + RC_W - 10 - x - 6, b, TC_GREEN);
                Text_SetSmall(false);
            }
        } else {
            Text_DrawCentered(128, y, "No bonus stats", TC_MUTED);
            CraftSign(128 + Text_Width("No bonus stats") / 2, y + 1);
        }
    }
    y += 14;
    if (sCraftPlus)
        snprintf(b, sizeof b, "Score %d (+%d craft)", score - sCraftPlus, sCraftPlus);
    else
        snprintf(b, sizeof b, "Score %d", score);
    int sx = Text_Draw(RC_BX, y, b, TC_MUTED);
    if (sStepsDone > 1)                             // each step's score, in its grade's colour
        StepLine(sx + 8, RC_BX + RC_BW, y);
    else if (sStepsDone == 1 && GuideOf(sGames[0]) >= 0) {      // one game: its best
        snprintf(b, sizeof b, "Best %d", sBest[GuideOf(sGames[0])]);
        Text_DrawRight(RC_BX + RC_BW, y, b, TC_MUTED);
    }
    y += 12;
    Mg_Bar(RC_BX, y, RC_BW, 6, score, GradeColor(score));
    static const u8 kMarks[] = { 30, 50, 75, 95 };  // the grade marks: Okay, Good, Great, Perfect
    for (int i = 0; i < 4; i++)
        Text_FillRect(RC_BX + 1 + (RC_BW - 2) * kMarks[i] / 100, y - 2, 1, 10, TC_CHIP_EDGE);
    y += 10;
    ExpRow(skill, y);
    if (sCanAgain) {
        Text_Pill(60, BTN_Y, 64, 16, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(92, BTN_Y + 2, "Again", TC_GOLD);
    }
    Text_Pill(132, BTN_Y, 64, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(164, BTN_Y + 2, "Back", TC_WHITE);
}

static void DrawClawResult(void)
{
    char b[48];
    bool won = gMgClawCapsule >= 0 && sOutItem != ITEM_NONE;
    Text_Pill(RC_X, RC_Y, RC_W, RC_H, TC_CHIP_OFF, won ? TC_GOLD : TC_CHIP_EDGE);
    if (won) {
        static const u8 kInk[4] = { TC_WHITE, TC_RARE, TC_EPIC, TC_LEGEND };
        const char *nm = gClawCapsules[gMgClawCapsule].name;
        int w = Text_Width(nm);
        Text_DrawCentered(128 + 10, RC_Y + 3, nm, kInk[gMgClawCapsule & 3]);
        SubGfx_UiEx(MG_OAM_FIRST, UISPR_CAPSULE_WHITE + gMgClawCapsule, 128 + 10 - w / 2 - 20, RC_Y + 2, 0, false, true);
        SubGfx_SetCell(1, sOutItem, 0, 0, false);  // loads the icon; the pop draws it
        UiTip_Spot(sOutItem, 128 - 18, POP_CY - 18, 36, 36);
        SubGfx_HideCell(1);
        sPopT = 0;
        PopStep();
        if (sOutCount > 1)
            snprintf(b, sizeof b, "%ux %s", sOutCount, gItems[sOutItem].name);
        else
            snprintf(b, sizeof b, "%s", gItems[sOutItem].name);
        Text_SetSmall(Text_Width(b) > RC_W - 16);
        Text_DrawCentered(128, POP_CY + 20, b, Text_RarityColor(gItems[sOutItem].rarity));
        Text_SetSmall(false);
        if (gItems[sOutItem].type == ITYPE_CASH)
            Text_DrawCentered(128, POP_CY + 33, "Cosmetic", TC_MUTED);
    } else {
        Text_DrawCentered(128, RC_Y + 3, "Nothing caught...", TC_RED);
        Text_DrawCentered(128, POP_CY, "The claw came back empty.", TC_MUTED);
    }
    snprintf(b, sizeof b, "UFO Tokens: %lu", (unsigned long)Inv_Count(gClawToken));
    Text_DrawCentered(128, RC_Y + RC_H - 16, b, TC_WHITE);
    if (sCanAgain) {
        Text_Pill(60, BTN_Y, 64, 16, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(92, BTN_Y + 2, "Try again", TC_GOLD);
    }
    Text_Pill(132, BTN_Y, 64, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(164, BTN_Y + 2, "Back", TC_WHITE);
}

static void DrawResult(void)
{
    char b[48];
    int score = sLastScore;
    u8 skill = sKind == SES_RECIPE ? gRecipes[sRecipe].skill : sKind == SES_FISH ? LIFE_FISHING
             : sKind == SES_MINE ? sGatherSkill : sKind == SES_WATER ? LIFE_FARMING
             : sKind == SES_LOCK ? LIFE_LOCKPICKING : sKind == SES_PERFORM ? LIFE_PERFORMANCE : LIFE_TRAPPING;
    FlashClear();
    Guide_SetInlineCard(false);
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    SubGfx_HideCell(0);
    HideProps();
    PopHide();
    ResultFrame();                                  // a card over the game's scene
    UiTip_ClearSpots();                             // the prizes below: tap one for its tooltip
    sResX = FX_INT(gPlayer.body.x);
    sResMap = gLevel.info;
    if (sKind == SES_PUNCH) {
        DrawPunchResult();
        return;
    }
    if (sKind == SES_MIDWAY) {
        DrawMidwayResult();
        return;
    }
    if (sKind == SES_CLAW) {
        DrawClawResult();
        return;
    }
    if (sKind == SES_RECIPE) {
        DrawRecipeResult();
        return;
    }
    const char *head = sKind == SES_FISH ? (sOutCount ? "Caught" : "It got away")
                     : sKind == SES_MINE ? (sOutCount ? Grade(score) : sGatherSkill == LIFE_MINING ? "Nothing found" :
                                            sGatherSkill == LIFE_LOGGING ? "It didn't fall" : "Nothing came up")
                     : sKind == SES_WATER ? (score >= 30 ? "Watered" : "Too dry")
                     : sKind == SES_TRAP ? (sFailed ? "It escaped" : "Snared")
                     : sKind == SES_LOCK ? (sLockOpened ? "Opened" : "Still locked")
                     : Grade(score);
    bool good = sOutCount || (sKind == SES_TRAP && !sFailed) || (sKind == SES_WATER && score >= 30) ||
                (sKind == SES_LOCK && sLockOpened) || (sKind == SES_PERFORM && score >= 60);
    Text_Pill(RC_X, RC_Y, RC_W, RC_H, TC_CHIP_OFF, good ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(128, 48, head, sKind == SES_RECIPE ? GradeColor(score) : good ? TC_GOLD : TC_RED);
    if (sKind == SES_RECIPE && sCraftPlus) {
        snprintf(b, sizeof b, "Score %d (+%d craft)", score - sCraftPlus, sCraftPlus);
        Text_DrawCentered(128, 62, b, TC_MUTED);
    } else if (sKind == SES_RECIPE || sKind == SES_MINE || sKind == SES_WATER || sKind == SES_LOCK || sKind == SES_PERFORM) {
        int best = sGameCount ? GuideOf(sGames[0]) : -1;    // and the game's best
        if (best >= 0 && sBest[best])
            snprintf(b, sizeof b, "Score %d   Best %d", score, sBest[best]);
        else
            snprintf(b, sizeof b, "Score %d", score);
        Text_DrawCentered(128, 62, b, TC_MUTED);
    }
    int y = 80;
    if (sKind == SES_LOCK && sCoffer != ITEM_NONE) {    // the coffer: opened (its prize comes next), or what's left
        SubGfx_SetCell(1, sCoffer, 64, y - 2, false);
        UiTip_Spot(sCoffer, 62, y - 4, 20, 20);
        if (sLockOpened)
            snprintf(b, sizeof b, "%s", gItems[sCoffer].name);
        else
            snprintf(b, sizeof b, "%s x%lu", gItems[sCoffer].name, (unsigned long)Inv_Count(sCoffer));
        Text_DrawFit(84, y, RES_R - 84, b, Text_RarityColor(gItems[sCoffer].rarity));
        y += 20;
    }
    if (sKind == SES_PERFORM) {                     // the tips and the buff
        snprintf(b, sizeof b, sPerfTips ? "Tips +%lu meso" : "No tips", (unsigned long)sPerfTips);
        Text_DrawCentered(128, y, b, sPerfTips ? TC_GOLD : TC_MUTED);
        y += 16;
        u16 bf = Perform_SongBuff(gMgSong);
        if (sPerfBuff) {
            SubGfx_SetCell(1, bf, 40, y - 2, false);
            UiTip_Spot(bf, 38, y - 4, 20, 20);
            snprintf(b, sizeof b, "%s (%d min)", gItems[bf].name,
                     Life_ToolKnob(LIFE_PERFORMANCE, LTK_LEGEND) == LEG_LARK ? 30 : 10);
            Text_SetSmall(Text_Width(b) > RES_R - 60);
            Text_DrawFit(60, y + (Text_LineH() < TEXT_LINE_H ? 2 : 0), RES_R - 60, b, TC_GREEN);
            Text_SetSmall(false);
            y += 20;
        }
    }
    if (sOutItem != ITEM_NONE && sOutCount) {
        SubGfx_SetCell(1, sOutItem, 64, y - 2, false);
        UiTip_Spot(sOutItem, 62, y - 4, 20, 20);
        snprintf(b, sizeof b, "%ux %s", sOutCount, gItems[sOutItem].name);
        // the "(+1 bonus)" tag must fit on the panel (it lost its bracket at the edge): short form when it
        // doesn't, and a long name scrolls in what's left
        const char *bonus = !sMgExtra ? NULL : 84 + Text_Width(b) + 4 + Text_Width("(+1 bonus)") <= RES_R ? "(+1 bonus)" : "(+1)";
        int ex = Text_DrawFit(84, y, RES_R - 84 - (bonus ? Text_Width(bonus) + 4 : 0), b, Text_RarityColor(gItems[sOutItem].rarity));
        if (bonus)
            Text_Draw(ex + 4, y, bonus, TC_GREEN);
        y += 20;
        if (sKind == SES_RECIPE && Inv_TabOf(sOutItem) == ITYPE_EQUIP) {   // crafted bonus stats
            int x = 84;
            if (Enh_QualityName(&sCrafted)) {
                x = Text_Draw(x, y - 6, Enh_QualityName(&sCrafted), Enh_QualityColor(&sCrafted));
                for (int k = 0; k < ENH_BONUS && sCrafted.bv[k]; k++) {
                    char l[28];
                    Enh_BonusLabel(&sCrafted, k, l, sizeof l);
                    snprintf(b, sizeof b, "%s%s", k ? ", " : ": ", l);
                    if (x + Text_Width(b) > RES_R) { y += 11; x = 84; snprintf(b, sizeof b, "%s", l); }
                    x = Text_Draw(x, y - 6, b, TC_GREEN);
                }
            } else {
                x = Text_Draw(x, y - 6, "No bonus stats", TC_MUTED);
            }
            CraftSign(x, y - 5);
            y += 10;
        }
    }
    if (sFailItem != ITEM_NONE && sFailCount) {
        SubGfx_SetCell(2, sFailItem, 64, y - 2, false);
        UiTip_Spot(sFailItem, 62, y - 4, 20, 20);
        snprintf(b, sizeof b, sBonus ? "+%u %s (found)" : "%ux %s", sFailCount, gItems[sFailItem].name);
        Text_DrawFit(84, y, RES_R - 84, b, sBonus ? TC_GREEN : TC_MUTED);
        y += 20;
    }
    int nx = RC_X + 10, nw = RC_W - 20;
    if (sKind == SES_TRAP && !sFailed) {
        SubGfx_Specimen(gMgSpecies, 18, 70, false, true);
        Text_DrawFit(88, y, RES_R - 88, gMobNames[gMgSpecies], TC_GOLD);
        y += 14;
        nx = 88; nw = RES_R - 88;
    }
    if (gMgNote) {
        Text_DrawWrapped(nx, y, nw, gMgNote, TC_WHITE);
        y += 24;
    }
    ExpRow(skill, RC_Y + RC_H - 26);                // the same foot as the craft card
    if (sLevelUp && y <= RC_Y + RC_H - 40)          // (the rank above turns gold either way)
        Text_DrawCentered(128, RC_Y + RC_H - 40, "Level up!", TC_GOLD);
    if (sCanAgain) {
        Text_Pill(60, BTN_Y, 64, 16, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(92, BTN_Y + 2, sKind == SES_FISH ? "Cast again" : sKind == SES_MINE ? (sGatherSkill == LIFE_MINING ? "Mine again" : sGatherSkill == LIFE_LOGGING ? "Chop again" : "Pick again") : sKind == SES_LOCK ? "Pick again" : sKind == SES_PERFORM ? "Encore" : "Again", TC_GOLD);
    }
    Text_Pill(132, BTN_Y, 64, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(164, BTN_Y + 2, "Back", TC_WHITE);
}

static void EndSession(void)
{
    sPhase = PH_RESULT;
    sResT = 0;
    Resolve();
    Text_InkRestore();
    if (sKind == SES_PERFORM)
        Music_Hold(false);                          // a Quit too: the zone's song under the result card
    DrawResult();
}

// the page was shut from outside in mid-game (the hero fell, a scene began): what the play cost comes back
static void Refund(void)
{
    if (sKind == SES_RECIPE) {
        const RecipeDef *d = &gRecipes[sRecipe];
        for (int i = 0; i < d->inCount; i++)
            Give(gRecipeIn[d->inFirst + i].item, (u16)(gRecipeIn[d->inFirst + i].count * sBatch));
        sBatch = 1;
    } else if (sKind == SES_TRAP) {
        const TrapDef *d = &gTraps[sTrap];
        for (int i = 0; i < d->baitCount; i++)
            Give(gTrapItems[d->baitFirst + i].item, gTrapItems[d->baitFirst + i].count);
    } else if (sKind == SES_MIDWAY) {
        Give(ITEM_CARNIVAL_TICKET, 1);
    } else {
        return;
    }
    Save_RequestSoon();
}

// ------------------------------------------------------------------ page

static void Open(void)
{
    Ui_PagePanel();
    SubGfx_Acquire();
    Sfx_MgLoad(true);                               // the games' sounds, while the page is up (sfx.c)
    if (sPhase == PH_RESULT || sGame >= sGameCount) {   // came back to a finished session: just its result
        Text_InkRestore();
    DrawResult();
        return;
    }
    BeginGame();
}

static void Close(void)
{
    if (sPhase != PH_RESULT) {
        Refund();
        sPhase = PH_RESULT;                         // (once)
    }
    Text_InkRestore();
    HeatPuffColors(false);
    Music_Hold(false);                              // Busk rests the zone's song: back on, a Quit included
    SceneOff();
    REG_DISPCNT_SUB &= ~(DISPLAY_WIN0_ON | DISPLAY_WIN1_ON);
    REG_BLDCNT_SUB = 0;
    Guide_SetInlineCard(false);
    sFlashW = 0;
    sFlashT = 0;
    SubGfx_Specimen(0, 0, 0, false, false);
    PopHide();
    SubGfx_GaugeCloseAll();
    SubGfx_Release();
    Sfx_MgLoad(false);
}

// the stylus the pressed buttons stand for in a
// recipe's games; any touch of the real one takes over at once. A press counts from its own edge, so the A that closed
// the how-to card or ended the last step does nothing in the next.
static u16 sKeysWas = 0xFFFF;
static const UiTouch *KeyTouch(const UiTouch *t, UiTouch *v)
{
    u16 k = (u16)(keysHeld() & (KEY_A | KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN)), down = k & ~sKeysWas;
    static bool sAHeld;                             // A went down in this game
    if (down & KEY_A)
        sAHeld = true;
    bool aUp = sAHeld && !(k & KEY_A);
    if (aUp)
        sAHeld = false;
    if (sKeysWas == 0xFFFF)
        sAHeld = aUp = false;
    sKeysWas = k;
    if (!CraftKeys() || t->held || t->down || t->up)
        return t;
    if (!sAHeld)
        k &= ~KEY_A;
    *v = *t;
    if (sGames[sGame]->keys) {
        sGames[sGame]->keys(v, k, down);
        return v;
    }
    v->down = down & KEY_A;
    v->held = k & KEY_A;
    v->up = aUp;
    v->x = 128;
    v->y = 116;
    return v;
}

// a step's end against the game's best (a life skill's own play: the event games keep theirs)
static u8 sBestWas;                 // the best before this step, for the result card
static void BestScore(int s)
{
    int gi = GuideOf(sGames[sGame]);
    if (gi < 0 || sKind == SES_PUNCH || sKind == SES_CLAW || sKind == SES_MIDWAY)
        return;
    sBestWas = sBest[gi];
    if (s <= sBest[gi] || s <= 0)
        return;
    sBest[gi] = (u8)clamp_s32(s, 0, 100);
    if (sBestWas) {
        char b[32];
        snprintf(b, sizeof b, "New best: %d", s);
        Mg_Flash(b, TC_GOLD);
    }
}

static void Update(const UiTouch *t)
{
    SubGfx_GaugeFlush();                            // last frame's gauge changes (the bar kit)
    if (sPhase == PH_RESULT) {
        PopStep();
        if (sResT < 255)
            sResT++;
        // a craft's card: the hero stands still for the buttons, so Left / Right leaves it as walking off did
        if (sKind == SES_RECIPE && sResT > RES_KEYS && !gAutoHunt.enabled && (gUiNav & (KEY_LEFT | KEY_RIGHT))) {
            Ui_PopPage();
            return;
        }
        // Back: B, or the hero walked off / left the map (it stayed up around town, beta B58)
        if ((gUiNav & KEY_B) || gLevel.info != sResMap || abs_s32(FX_INT(gPlayer.body.x) - sResX) > 48) {
            Ui_PopPage();
            return;
        }
        if (UiTip_TapSpots(t, 40))                  // a prize: its tooltip
            return;
        bool againKey = Mg_NavKeys() && (gUiNav & KEY_A) &&         // (the event games, a craft: A goes again)
                        (sKind != SES_RECIPE || sResT > RES_KEYS);  // (the game's last press doesn't pay for another)
        if (!t->down && !againKey)
            return;
        if (sCanAgain && (againKey || Ui_In(t->x, t->y, 60, BTN_Y - 2, 64, 20))) {
            PopHide();
            if (sKind == SES_RECIPE) {
                u16 r = sRecipe;
                if (Mg_RecipeRoom(r) && Life_RecipePay(r)) {
                    gMgDifficulty = Mg_RecipeDifficulty(r);     // (a level gained since)
                    sGame = 0; sScoreSum = 0; sStepsDone = 0; sFailed = false; gMgNote = NULL;
                    gMgItem = gRecipeIn[gRecipes[r].inFirst].item;
                    BeginGame();
                }
            } else if (sKind == SES_MINE) {
                sGame = 0; sScoreSum = 0; sStepsDone = 0; sFailed = false; gMgNote = NULL;
                MineSetup();            // a fresh vein
                BeginGame();
            } else if (sKind == SES_FISH) {
                sGame = 0; sScoreSum = 0; sStepsDone = 0; sFailed = false; gMgNote = NULL; gMgGather = -1; gMgItem = ITEM_NONE;
                BeginGame();
            } else if (sKind == SES_PERFORM && Life_Where(LIFE_PERFORMANCE) == LWHERE_OK) {   // again
                sGame = 0; sScoreSum = 0; sStepsDone = 0; sFailed = false; gMgNote = NULL; sPerfBuff = false; sPerfTips = 0;
                BeginGame();
            } else if (sKind == SES_LOCK && Inv_Count(sCoffer)) {     // the same coffer, another try
                sGame = 0; sScoreSum = 0; sStepsDone = 0; sFailed = false; gMgNote = NULL; sLockOpened = false;
                LockSetup();
                BeginGame();
            } else if (sKind == SES_PUNCH && EventGame_UsePunch()) {     // another of today's punches
                sGame = 0; sScoreSum = 0; sStepsDone = 0; sFailed = false; gMgNote = NULL; gMgPunchReading = 0;
                BeginGame();
            } else if (sKind == SES_MIDWAY && EventGame_UseMidwayTicket()) {   // another ticket
                sGame = 0; sScoreSum = 0; sStepsDone = 0; sFailed = false; gMgNote = NULL; gMgMidwayReading = 0;
                BeginGame();
            } else if (sKind == SES_CLAW && Inv_Take(gClawToken, 1)) {   // another token
                sGame = 0; sScoreSum = 0; sStepsDone = 0; sFailed = false; gMgNote = NULL; gMgClawCapsule = -1;
                Save_RequestSoon();
                BeginGame();
            }
            return;
        }
        if (Ui_In(t->x, t->y, 132, BTN_Y - 2, 64, 20))
            Ui_PopPage();
        return;
    }
    if (t->down && Ui_In(t->x, t->y, QUIT_X, QUIT_Y - 2, 40, 18) && sKind == SES_CLAW) {
        // (beta B5 / B6) the claw: Quit leaves the machine; a token whose claw never went down comes back
        if (sPhase == PH_HOWTO || Mg_ClawUndropped())
            Inv_Add(gClawToken, 1);
        Mg_ClawLeave();
        Save_RequestSoon();
        Ui_PopPage();
        return;
    }
    if (sQuitArm && --sQuitArm == 0)
        QuitPill();
    // B is the Quit pill too, wherever it reaches the page (auto-hunt on, the event games); the claw reads its own
    bool quit = (t->down && Ui_In(t->x, t->y, QUIT_X, QUIT_Y - 2, 40, 18)) ||
                ((gUiNav & KEY_B) && sPhase != PH_HOWTO && sKind != SES_CLAW);
    if (quit && !sQuitArm) {
        sQuitArm = 90;
        QuitPill();
        return;
    }
    if (quit) {                                     // quit: counts as a failed run
        sQuitArm = 0;
        if (sPhase == PH_HOWTO && !sGame && (sKind == SES_RECIPE || sKind == SES_TRAP || sKind == SES_MIDWAY)) {
            Ui_PopPage();                           // left at the rules, nothing played: Close gives it back
            return;
        }
        if (sPhase == PH_SCORE && sGame + 1 >= sGameCount) {     // the last game is over: its result stands
            sGame++;
            EndSession();
            return;
        }
        sFailed = true;
        sScoreSum = 0; sStepsDone = 0;
        EndSession();
        return;
    }
    if (sPhase == PH_HOWTO) {                       // the how-to card: closes on release (no tap-through) or A / B
        if (t->down)
            sHowArmed = true;
        if ((t->up && sHowArmed) || (gUiNav & (KEY_A | KEY_B))) {
            HowToDone();
            StartGame();
        }
        return;
    }
    FlashTick();
    if (sPhase == PH_READY) {
        if (--sTimer == 0) {
            sPhase = PH_PLAY;
            sKeysWas = 0xFFFF;
            Text_FillRect(QUIT_X - 64, 43, 60, 12, TC_CLEAR);
            Text_DrawRight(QUIT_X - 6, 43, "Go!", TC_GREEN);
        }
        return;
    }
    if (sPhase == PH_SCORE) {
        if ((t->down || (sKind == SES_RECIPE && (gUiNav & KEY_A))) && sTimer < 30)                 // a tap moves on
            sTimer = 1;
        if (--sTimer == 0) {
            if (++sGame >= sGameCount || sFailed)
                EndSession();
            else
                BeginGame();
        }
        return;
    }
    UiTouch v;
    int s = sGames[sGame]->update(KeyTouch(t, &v));
    if (gTest.mgWin && sKind != SES_CLAW && sKind != SES_PUNCH && sKind != SES_MIDWAY && s < 0)
        s = 100;                                    // test mode: every life minigame step perfect at once
    if (s < 0)
        return;
    sLastScore = s;
    sScoreSum += s;
    if (sGame < 3)
        sStepScore[sGame] = (u8)s, sStepsDone = (u8)(sGame + 1);
    // each game's end, by its score (the games' own moments sound as they happen)
    Sfx_Mg(s >= 95 ? MGS_PERFECT : s >= 75 ? MGS_GREAT : s >= 40 ? MGS_GOOD : MGS_MISS);
    if (sKind != SES_RECIPE && sKind != SES_MINE && sKind != SES_WATER && s == 0)
        sFailed = true;
    BestScore(s);
    sPhase = PH_SCORE;
    sTimer = 50;
    Text_FillRect(QUIT_X - 64, 43, 60, 12, TC_CLEAR);
    if (sKind == SES_RECIPE)
        Text_DrawRight(QUIT_X - 6, 43, Grade(s), GradeColor(s));
}

const UiPageDef gPageMinigame = { Open, Update, Close, NULL, true };

// ================================================================== step games

static u16 sT;                      // frames since the game began

// ---------------------------------------------------------------- chop

// Board = three 64x32 sprites behind the text canvas (cut marks draw on it);
// the knife sprite rides in front and drops onto the board when you tap.
#define CH_X0 32
#define CH_X1 224
#define CH_SY 100                   // board sprite top
#define CH_Y  (CH_SY + 6)           // board face (marks)
#define CH_H  17
#define CH_LINES 6                  // up to 6 marks (Fine: 6, else 4)
enum { CHV_STEADY, CHV_RUSH, CHV_WOBBLE, CHV_FINE };
static u8 sChopN;
#define OAM_BOARD MG_OAM_FIRST      // 3 sprites
#define OAM_KNIFE (MG_OAM_FIRST + 3)

static s16 sLine[CH_LINES];
static s8 sLineScore[CH_LINES];     // -1 pending
static s32 sKnife;                  // 24.8
static s8 sDir;
static u8 sPass, sChopAnim;
static int sChopSum;

static u8 LineColor(int i)
{
    int s = sLineScore[i];
    return s < 0 ? TC_WHITE : s >= 90 ? TC_GOLD : s >= 50 ? TC_GREEN : s > 0 ? TC_MUTED : TC_RED;
}

static void ChopDrawLine(int i)
{
    for (int y = CH_Y + 1; y < CH_Y + CH_H - 1; y += 4)
        Text_FillRect(sLine[i], y, 2, 2, LineColor(i));
}

static void ChopNewPass(void)
{
    Text_FillRect(CH_X0, CH_Y, CH_X1 - CH_X0, CH_H, TC_CLEAR);
    sChopN = gMgVariant == CHV_FINE ? 6 : 4;
    int gap = gMgVariant == CHV_FINE ? 26 : 42;
    for (int i = 0; i < CH_LINES; i++)
        sLineScore[i] = i < sChopN ? -1 : 0;
    for (int i = 0; i < sChopN; i++) {
        sLine[i] = (s16)(CH_X0 + 24 + i * gap + Rng_Range(gMgVariant == CHV_FINE ? 6 : 12));
        ChopDrawLine(i);
    }
    sKnife = FX_FROM(sDir > 0 ? CH_X0 + 2 : CH_X1 - 3);
    // the ingredient sits on the board between the marks
    for (int i = 0; i < 3; i++)
        SubGfx_SetCell(1 + i, gMgItem, sLine[i] + 13, CH_Y - 1, false);
}

// The knife / sledge hammer (the art; sledge): pre-rotated swing poses from tools/life_art.py,
// streamed one at a time. A tap plays the swing: smear -> impact (board jolts) -> overshoot / rebound ->
// lift back to the resting pose, so it reads as a real arm chop, not a sprite sliding down.
// Cell points of the striking end in the impact pose: knife tip (32, 57), hammer face (28, 57).
typedef struct { s8 frame, dy; } SwingStep;
static const SwingStep kKnifeSwing[] = { {2, 4}, {3, 8}, {4, 8}, {3, 8}, {3, 8}, {3, 7}, {1, 5}, {1, 3}, {0, 1} };
static const SwingStep kHammerSwing[] = { {2, -1}, {3, 0}, {4, 1}, {4, 1}, {4, 0}, {5, 0}, {5, 0}, {4, 0},
                                          {3, -1}, {2, -1}, {1, -1}, {1, -1} };
static u8 sHammer;                  // this run is the smithing hammer (else the kitchen knife)

static void ChopDrawKnife(int x)
{
    const SwingStep *seq = sHammer ? kHammerSwing : kKnifeSwing;
    int n = sHammer ? (int)(sizeof kHammerSwing / sizeof *kHammerSwing) : (int)(sizeof kKnifeSwing / sizeof *kKnifeSwing);
    int frame = 0, dy = 0;
    if (sChopAnim > 0 && n - sChopAnim >= 0) {
        frame = seq[n - sChopAnim].frame;
        dy = seq[n - sChopAnim].dy;
    } else
        dy = ((sT >> 3) & 3) == 0 ? -1 : 0;         // idle: a small breath in the arm
    bool flip = sDir < 0;
    u8 ui = sHammer ? UISPR_HAMMER : UISPR_KNIFE;
    SubGfx_UiFrame(ui, frame);
    int hx = sHammer ? (flip ? 35 : 28) : (flip ? 31 : 32);
    int y = sHammer ? CH_Y + 3 - 57 + dy : CH_Y + 5 - 57 - 8 + dy;     // knife rests 8 px above the cut
    SubGfx_UiEx(OAM_KNIFE, ui, x - hx, y, 0, flip, true);
    // the board jolts on the impact frames
    int imp = sHammer ? 2 : 1;                      // step where the tool lands
    int jolt = sChopAnim > 0 && (n - sChopAnim == imp || n - sChopAnim == imp + 1) ? 1 : 0;
    SubGfx_UiEx(OAM_BOARD, UISPR_BOARD_END, CH_X0, CH_SY + jolt, 2, false, true);
    SubGfx_UiEx(OAM_BOARD + 1, UISPR_BOARD_MID, CH_X0 + 64, CH_SY + jolt, 2, false, true);
    SubGfx_UiEx(OAM_BOARD + 2, UISPR_BOARD_END, CH_X0 + 128, CH_SY + jolt, 2, true, true);
}

// (the fishing reel's feel) a cut throws bits of the ingredient (its colour), a hammer blow throws sparks;
// dead centre glints over the mark
static const u8 kChopBits[4] = { TC_EPIC, TC_EPIC, TC_SHADOW, TC_EPIC };
static const u8 kChopSparks[4] = { TC_LEGEND, TC_GOLD, TC_SHADOW, TC_LEGEND };
static int sChGlX = -1, sChGlT;
static int sChopWork = 100;         // the tool's Chopping / Hammering specialty (life.h): wider marks

static void ChopBegin(void)
{
    sT = 0;
    sChGlX = -1;
    Text_InkOverride(TC_EPIC, InTint()[1]);
    Mg_ChipsReset(CH_X0 - 10, CH_X1 + 10, CH_Y + CH_H + 24);
    sPass = 0;
    sDir = 1;
    sChopSum = 0;
    sChopAnim = 0;
    sHammer = sGames[sGame] == &gMgHammer;
    sChopWork = clamp_s32(Life_ToolWork(gMgSkill, sHammer ? LW_HAMMER : LW_CHOP), 100, 100 + LW_MAX_PCT);
    SubGfx_UiEx(OAM_BOARD, UISPR_BOARD_END, CH_X0, CH_SY, 2, false, true);
    SubGfx_UiEx(OAM_BOARD + 1, UISPR_BOARD_MID, CH_X0 + 64, CH_SY, 2, false, true);
    SubGfx_UiEx(OAM_BOARD + 2, UISPR_BOARD_END, CH_X0 + 128, CH_SY, 2, true, true);
    ChopNewPass();
    ChopDrawKnife(FX_INT(sKnife));
}

static int ChopUpdate(const UiTouch *t)
{
    int pct = 100;                              // knife speed for this variant
    int prog = sDir > 0 ? FX_INT(sKnife) - CH_X0 : CH_X1 - FX_INT(sKnife);   // 0..192 across the board
    if (gMgVariant == CHV_RUSH)
        pct = 75 + prog * 90 / (CH_X1 - CH_X0);                 // slow start, fast finish
    else if (gMgVariant == CHV_WOBBLE) {
        int tri = (sT * 5) & 255;
        pct = 60 + (tri < 128 ? tri : 255 - tri) * 80 / 128;   // eases between slow and fast
    } else if (gMgVariant == CHV_FINE)
        pct = 80;
    sT++;
    Mg_ChipsTick();
    if (sChGlX >= 0 && --sChGlT <= 0) {
        Mg_Glint(sChGlX, CH_Y - 7, 0);
        sChGlX = -1;
    }
    // (feel pass) d5 moved 2.7 px a frame (4.45 on Rush) past a +-3 px gold: 1-2 frames. Now 2.2 and +-4
    sKnife += sDir * (FX_ONE * (12 + 2 * gMgDifficulty) / 10) * pct / 100;
    int x = FX_INT(sKnife);
    if (sChopAnim)
        sChopAnim--;
    for (int i = 0; i < CH_LINES; i++)
        if (sLineScore[i] < 0 && (sDir > 0 ? x > sLine[i] + 14 : x < sLine[i] - 14)) {
            sLineScore[i] = 0;
            ChopDrawLine(i);
        }
    if (t->down && t->y >= MG_AREA_Y) {
        sChopAnim = sHammer ? (u8)(sizeof kHammerSwing / sizeof *kHammerSwing)
                            : (u8)(sizeof kKnifeSwing / sizeof *kKnifeSwing);
        int best = -1, bd = 99;
        for (int i = 0; i < CH_LINES; i++) {
            int d = abs_s32(x - sLine[i]);
            if (sLineScore[i] < 0 && d < bd) { bd = d; best = i; }
        }
        int bw = best >= 0 ? bd * 100 / sChopWork : 99;     // the specialty widens every mark's grades
        if (best >= 0 && bw <= 20) {
            sLineScore[best] = (s8)(bw <= 4 ? 100 : bw <= 8 ? 75 : bw <= 12 ? 45 : 15);
            Mg_Grade(sLineScore[best]);
            ChopDrawLine(best);
            if (bw <= 12)
                Mg_Chips(sLine[best], CH_Y + 4, 2 + (bw <= 4), true, sHammer ? kChopSparks : kChopBits);
            if (bw <= 4) {                          // dead centre: a glint over the mark
                if (sChGlX >= 0)
                    Mg_Glint(sChGlX, CH_Y - 7, 0);
                sChGlX = sLine[best];
                sChGlT = 12;
                Mg_Glint(sChGlX, CH_Y - 7, 2);
            }
        } else
            Mg_Grade(0);
        // the knife on the board / the hammer on the metal; off the marks, a dull knock
        Sfx_Mg(best >= 0 && bw <= 12 ? (sHammer ? MGS_CLANG : MGS_KNIFE) : MGS_DULL);
    }
    bool done = sDir > 0 ? x >= CH_X1 - 3 : x <= CH_X0 + 2;
    if (!done) {
        ChopDrawKnife(x);
        return -1;
    }
    for (int i = 0; i < sChopN; i++)
        sChopSum += sLineScore[i] < 0 ? 0 : sLineScore[i];
    if (++sPass >= 2)
        return sChopSum / (2 * sChopN);
    sDir = (s8)-sDir;
    ChopNewPass();
    return -1;
}

static const char *const kChopV[] = { "", "Rush", "Wobble", "Fine dice" };
static const char *const kChopH[] = { "", "The knife picks up speed as it goes.", "The knife speeds up and slows down, so watch it closely.", "The marks are packed close together, but the knife moves slower." };
static const char *const kHamV[] = { "", "Rush", "Wobble", "Fine work" };
static const char *const kHamH[] = { "", "The hammer picks up speed as it goes.", "The hammer speeds up and slows down, so watch it closely.", "The marks are packed close together, but the hammer moves slower." };
const MgGame gMgChop = { "Chop", "Tap (or A) as the knife passes over each white mark. Hit one dead centre and it turns gold!", ChopBegin, ChopUpdate, 4, kChopV, kChopH };
const MgGame gMgHammer = { "Hammer", "Tap (or A) as the hammer passes over each white mark. Hit one dead centre and it turns gold!", ChopBegin, ChopUpdate, 4, kHamV, kHamH };

// ---------------------------------------------------------------- heat

#define HT_GX 24                     // (right-handed, the stylus hides the right: meters on the left)
#define HT_GY 72
#define HT_ROW_X 44                  // the Done / Burn rows
#define HT_GH 92
#define HT_LO 550
#define HT_HI 760
#define HT_BURN 860

static int sHeat, sDone, sBurn, sLo = HT_LO, sHi = HT_HI, sGust;
enum { HTV_STEADY, HTV_DRIFT, HTV_GUSTY };
// (the fishing reel's feel) the fire has momentum (stoking builds it, letting go it coasts down); in the
// green the pot steams (UISPR_POOF puffs, affine, growing as they rise) and the forge throws sparks with each pump;
// too hot, the pot rattles and dark smoke rolls off it; done, a last burst of steam / sparks and a glint.
#define HT_PUFFS 4
#define OAM_PUFF MG_OAM_X_FIRST             // .. + HT_PUFFS - 1
#define MX_PUFF  4                          // affine matrices 4..7
#define HT_DONE_T 30
static int sHeatV, sHtShake, sHtDone, sHtScore, sSmokeT;
static struct { s32 x, y; s16 vx; u8 age, life; } sPuff[HT_PUFFS];
static const u8 kSpark[4] = { TC_LEGEND, TC_GOLD, TC_SHADOW, TC_LEGEND };   // the ink's orange, amber, cream
static const u16 kPoofLight[4] = { RGB15(30, 30, 31), RGB15(23, 24, 27), RGB15(15, 16, 20), RGB15(15, 16, 20) };
static const u16 kPoofSmoke[4] = { RGB15(12, 12, 13), RGB15(8, 8, 9), RGB15(4, 4, 5), RGB15(3, 3, 4) };

// (make_icons poof_sprite's colours + its rim; the poof is a resident sprite, so its own colours come back by hand)
static void HeatPuffColors(bool smoke)
{
    for (int k = 0; k < 4; k++)
        SubGfx_UiColor(UISPR_POOF, 1 + k, smoke ? kPoofSmoke[k] : kPoofLight[k]);
}

static void HeatPuff(int x, int y)
{
    for (int i = 0; i < HT_PUFFS; i++)
        if (!sPuff[i].life) {
            sPuff[i].x = x << 8;
            sPuff[i].y = y << 8;
            sPuff[i].vx = (s16)((int)Rng_Range(97) - 48);
            sPuff[i].age = 0;
            sPuff[i].life = (u8)(34 + Rng_Range(10));
            return;
        }
}

static void HeatPuffsTick(void)
{
    for (int i = 0; i < HT_PUFFS; i++) {
        if (!sPuff[i].life) {
            SubGfx_UiSpin(OAM_PUFF + i, UISPR_POOF, 0, 0, (u8)(MX_PUFF + i), 0, 256, 2, false);
            continue;
        }
        sPuff[i].x += sPuff[i].vx;
        sPuff[i].y -= 150;                          // rising, ~0.6 px a frame
        int a = sPuff[i].age++;
        SubGfx_UiSpin(OAM_PUFF + i, UISPR_POOF, sPuff[i].x >> 8, sPuff[i].y >> 8, (u8)(MX_PUFF + i), a * 3,
                      140 + a * 5, 2, (sPuff[i].y >> 8) > MG_SCENE_Y + 4);
        if (a >= sPuff[i].life)
            sPuff[i].life = 0;
    }
}

// The thermometer (bar kit): a glass tube whose liquid rises with the heat, orange while it's too
// cool, green in the band, red when it burns. The band and the burn zone tint the glass above the liquid
// and are marked beside the tube (they stay readable when the liquid covers them).
#define G_HEAT 0
#define G_DONE 1
#define G_BURN 2

static u8 SkillBar(u8 wood, u8 stone, u8 tube)    // the frame that fits the station
{
    return gMgSkill == LIFE_ALCHEMY ? tube : gMgSkill == LIFE_BLACKSMITHING || gMgSkill == LIFE_CRAFTING ? stone : wood;
}

static void HeatDrawGauge(void)
{
    SubGfx_GaugeSeg(G_HEAT, 0, sLo, sHi, BTONE_ZGREEN);
    SubGfx_GaugeSeg(G_HEAT, 1, HT_BURN, 1000, BTONE_ZRED);
    u8 liq = sHeat >= HT_BURN ? BTONE_RED : sHeat >= sLo && sHeat <= sHi ? BTONE_GREEN : BTONE_ORANGE;
    SubGfx_GaugeSeg(G_HEAT, 2, 0, sHeat, liq);
    SubGfx_GaugeSide(G_HEAT, 0, sLo, sHi, BTONE_GREEN);
    SubGfx_GaugeSide(G_HEAT, 1, HT_BURN, 1000, BTONE_RED);
}

// Fire (the growth strip): the flame grows with the heat, flickering between neighbouring
// sizes. Cooking / alchemy: three flames under the pot (the middle one mirrored). Forge: one in the forge's
// mouth, and the bellows beside it squeeze while you hold.
#define OAM_FIRE    (MG_OAM_FIRST + 1)     // 3
#define OAM_BELLOWS (MG_OAM_FIRST + 4)
static u8 sHeatPot, sBellow;

static void HeatDrawFlames(bool hold)
{
    int n = SubGfx_UiFrames(UISPR_FIRE);
    int f = 1 + sHeat * (n - 3) / 1000 + (int)Rng_Range(2);
    SubGfx_UiFrame(UISPR_FIRE, f);
    if (sHeatPot) {
        int jx = sHtShake ? ((sT & 4) ? 1 : -1) : 0;    // (drawn every 4th frame)
        SubGfx_UiEx(MG_OAM_FIRST, UISPR_POT_SIDE, 86 + jx, 76 + (sHtShake && (sT & 8) ? 1 : 0), 2, false, true);
        for (int i = 0; i < 3; i++)
            SubGfx_UiEx(OAM_FIRE + i, UISPR_FIRE, 86 + i * 16, 122, 2, i == 1, true);
    } else {
        SubGfx_UiEx(OAM_FIRE, UISPR_FIRE, 134, 121, 2, false, true);
        static const u8 kPump[4] = { 0, 1, 2, 1 };
        sBellow = hold ? (u8)(sBellow + 1) : 0;
        SubGfx_UiFrame(UISPR_BELLOWS, hold ? kPump[sBellow & 3] : 0);
        SubGfx_UiEx(OAM_BELLOWS, UISPR_BELLOWS, 78, 124, 2, false, true);
    }
}

// the recipe skill's tool (life.h): a wider green, faster progress in it. No tool = unchanged.
static int ToolPace(int v)
{
    int p = Life_ToolKnob(gMgSkill, LTK_PACE);
    return p == 100 ? v : v * p / 100;
}

static int ToolStrokes(int n)                   // (fork CA) work speed: fewer strokes to grind / pry
{
    int p = Life_ToolKnob(gMgSkill, LTK_PACE);
    return p == 100 ? n : (n * 100 + p - 1) / p;
}

static void HeatToolZone(void)
{
    // and the Heat / Forging specialty (life.h LifeWork) on top of the zone knob
    int w = Life_ToolWork(gMgSkill, sGames[sGame] == &gMgForge ? LW_FORGE : LW_HEAT);
    int z = Life_ToolKnob(gMgSkill, LTK_ZONE) * clamp_s32(w, 100, 100 + LW_MAX_PCT) / 100;
    if (z == 100)
        return;
    z = clamp_s32(z, 50, 200);
    int mid = (sLo + sHi) / 2, half = (sHi - sLo) * z / 200;
    sLo = mid - half;
    sHi = mid + half;
    if (sHi > HT_BURN - 20)
        sHi = HT_BURN - 20;
}

static void HeatBegin(void)
{
    sT = 0;
    sHeat = 200;
    sDone = sBurn = sGust = 0;
    sHeatV = sHtShake = sHtDone = sSmokeT = 0;
    memset(sPuff, 0, sizeof sPuff);
    Mg_ChipsReset(60, 255, 150);                    // sparks stay off the Done / Burn rows
    sLo = HT_LO;
    sHi = HT_HI;
    HeatToolZone();
    sHeatPot = gMgSkill == LIFE_COOKING || gMgSkill == LIFE_ALCHEMY;
    sBellow = 0;
    if (sHeatPot) {
        // the front-view pot: empty with the ingredient in it; cooking fills it halfway done
        SubGfx_UiFrame(UISPR_POT_SIDE, 0);
        SubGfx_UiEx(MG_OAM_FIRST, UISPR_POT_SIDE, 86, 76, 2, false, true);   // pot over the fire
        SubGfx_SetCell(1, gMgItem, 110, 80, false);
    } else {
        SubGfx_SetCell(1, gMgItem, 142, 136, false);           // the ore sits in the forge's mouth, in the fire
    }
    HeatDrawFlames(false);
    Text_Draw(HT_ROW_X, 155, "Done", TC_GREEN);          // right of the thermometer, which is on the left
    Text_Draw(HT_ROW_X, 169, "Burn", TC_RED);
    SubGfx_GaugeOpen(G_HEAT, BAR_HEAT_TUBE, HT_GX - 9, HT_GY - 10);
    u8 bar = SkillBar(BAR_WOOD_H160, BAR_STONE_H160, BAR_TUBE_H160);
    SubGfx_GaugeOpen(G_DONE, bar, HT_ROW_X + 32, 157);
    SubGfx_GaugeOpen(G_BURN, bar, HT_ROW_X + 32, 171);
    HeatDrawGauge();
}

static int HeatUpdate(const UiTouch *t)
{
    sT++;
    Mg_ChipsTick();
    HeatPuffsTick();
    if (sHtDone) {                                  // done: the last burst, a glint, then the score
        int f = HT_DONE_T - sHtDone;
        if (f == 0) {
            HeatPuffColors(false);
            for (int i = 0; i < 3; i++)
                sHeatPot ? HeatPuff(104 + i * 12, 78) : (void)0;
        }
        if (!sHeatPot && f < 12 && (f & 1) == 0)
            Mg_Chips(146, 132, 3, true, kSpark);
        Mg_Glint(sHeatPot ? 128 : 150, sHeatPot ? 84 : 128, sHtDone > 3 ? 1 + (f % 8 < 4 ? f % 8 : 8 - f % 8) : 0);
        if (--sHtDone == 0) {
            HeatPuffColors(false);
            return sHtScore;
        }
        return -1;
    }
    bool hold = t->held && t->y >= MG_AREA_Y;
    if (hold)
        Sfx_Mg(MGS_BELLOWS);                        // stoking / the bellows, a puff at a time
    // the fire's momentum: stoking builds it up, letting go it coasts down (x16)
    int want = hold ? (12 + gMgDifficulty * 2) * 16 : -9 * 16;
    sHeatV += (want - sHeatV) / 5;
    sHeat = clamp_s32(sHeat + sHeatV / 16, 0, 1000);
    if (sHeat == 0 || sHeat == 1000)
        sHeatV = 0;
    if (gMgVariant == HTV_DRIFT) {                  // the green band slides up and down
        int tri = (sT / 2) & 255;
        int off = ((tri < 128 ? tri : 255 - tri) - 64) * 2;     // -128..126
        sLo = clamp_s32(HT_LO + off, 300, HT_BURN - 230);
        sHi = sLo + (HT_HI - HT_LO);
        HeatToolZone();
    } else if (gMgVariant == HTV_GUSTY && sT > 60 && Rng_Range(110) == 0) {
        sHeat = clamp_s32(sHeat - 220, 0, 1000);    // a gust: stoke it back up
        sGust = 30;
        Sfx_Mg(MGS_CAST);                           // the gust: a whoosh
        Mg_Flash("A gust!", TC_RED);      // (a result, not a tip)
    }
    if (sGust)
        sGust--;
    if (sHeat >= sLo && sHeat <= sHi) {
        sDone += ToolPace(6);
        Sfx_Mg(sHeatPot ? MGS_BUBBLE : MGS_FIRE);  // the pot bubbles / the coals crackle, in the green
        if (sHeatPot && !sSmokeT && (sT % 14) == 0)
            HeatPuff(100 + (int)Rng_Range(40), 80);     // steam off the pot
        if (!sHeatPot && hold && (sT % 6) == 0)
            Mg_Chips(146, 132, 2, true, kSpark);        // each pump throws sparks off the coals
    }
    if (sHeat >= HT_BURN) {
        sBurn += 7 + gMgDifficulty;
        Sfx_Mg(MGS_SIZZLE);                         // too hot
        sHtShake = 8;
        if (!sSmokeT)
            HeatPuffColors(true);
        sSmokeT = 40;
        if ((sT % 7) == 0)
            HeatPuff(sHeatPot ? 100 + (int)Rng_Range(40) : 140, sHeatPot ? 80 : 118);   // dark smoke rolls off
        if (!sHeatPot && (sT & 3) == 0)
            Mg_Chips(146, 132, 3, true, kSpark);
    } else if (sHtShake)
        sHtShake--;
    if (sSmokeT && --sSmokeT == 0)
        HeatPuffColors(false);
    HeatDrawGauge();
    if ((sT & 3) == 0)
        HeatDrawFlames(hold);
    if (sHeatPot && gMgSkill == LIFE_COOKING && sDone >= 500) {
        SubGfx_UiFrame(UISPR_POT_SIDE, 1);         // it's become a stew
        SubGfx_HideCell(1);
    }
    SubGfx_GaugeFill(G_DONE, sDone, BTONE_GREEN);
    SubGfx_GaugeFill(G_BURN, sBurn, BTONE_RED);
    if (sDone >= 1000 || sBurn >= 1000 || sT >= 600) {
        int score = clamp_s32(sDone / 10 - sBurn / 12, 0, 100);
        if (sDone < 1000) {
            HeatPuffColors(false);
            return score;
        }
        sHtScore = score;
        sHtDone = HT_DONE_T;
        sHtShake = 0;
        HeatDrawFlames(false);
    }
    return -1;
}

static const char *const kHeatV[] = { "", "Drifting", "Gusty" };
static const char *const kHeatH[] = { "", "The green band drifts up and down, so follow it.", "Gusts of wind cool the fire when you least expect it." };
const MgGame gMgHeat = { "Heat", "Hold (or A) to stoke the fire and let go to cool it down. Keep the heat in the green until the dish is cooked. If it hits red, it burns!", HeatBegin, HeatUpdate, 3, kHeatV, kHeatH };
const MgGame gMgForge = { "Forge", "Hold (or A) to pump the bellows and let go to cool the fire. Keep the heat in the green until the metal glows. If it hits red, the metal is ruined!", HeatBegin, HeatUpdate, 3, kHeatV, kHeatH };

// ---------------------------------------------------------------- stir

#define ST_CX 172                    // (the pot on the right, where the stylus is; the meters left)
#define ST_PX 4                      // the speed / stirred / spilled card
#define ST_CY 118
#define ST_R  26

static int sSpeed, sStir, sSpill;
static u8 sLastAng;
static bool sHadTouch;
enum { STV_STEADY, STV_REVERSE, STV_SLOWFAST };
static int sStLo, sStHi, sStSpill;
static s8 sStWant;                  // Reverse: 1 / -1 = which way counts (0 = either)
static bool sSpillShown;

// The wooden spoon (generated art): its bowl at the stylus, the handle toward you, leaning
// out the way you are from the middle of the pot (five pre-rotated frames). Let go and it rests in the pot.
// (the fishing reel's feel) the pot
// answers the stirring: a whirlpool (UISPR_BREW_SWIRL, affine) turns with the spoon at its speed, bubbles rise and
// burst while the speed is right, too fast and it slops over the rim (flecks) and the pot rattles; the dish done, the
// whirl winds down and it glints. At the alchemy table (tools/alchemy_art.py): the cauldron and a glass rod, the brew
// turning from murk to the potion's own colour as it's stirred, the runes on the rim glowing with a good pace.
#define OAM_SPOON  MG_OAM_FIRST             // in front of everything
#define OAM_SWIRL  (MG_OAM_FIRST + 1)
#define OAM_BUBBLE (MG_OAM_FIRST + 2)       // .. + ST_BUBBLES - 1
#define ST_BUBBLES 4
#define OAM_POT    MG_OAM_LAST              // behind
#define MX_SWIRL   2                        // affine matrix (no other game is up)
#define ST_DONE_T  40                       // the finish: frames of the whirl winding down
static int sSwAng, sSwV, sShake, sStDone, sStScore;
static s8 sStDir = 1;
static struct { s16 x, y; u8 age; } sBub[ST_BUBBLES];
static const u8 kSlop[4] = { TC_EPIC, TC_EPIC, TC_SHADOW, TC_EPIC };   // TC_EPIC = the brew (Text_InkOverride)
static const u16 kStew[3] = { 0x3F7E, 0x1EBB, 0x0D4F };              // a cooking pot's broth (light, body, shade)

static bool StirAlchemy(void) { return gMgSkill == LIFE_ALCHEMY; }

static void StirDrawPot(void)
{
    int jx = sShake ? ((sT & 2) ? 1 : -1) : 0, jy = sShake && (sT & 4) ? 1 : 0;
    SubGfx_UiEx(OAM_POT, StirAlchemy() ? UISPR_CAULDRON_TOP : UISPR_POT_TOP, ST_CX - 32 + jx, ST_CY - 32 + jy, 2, false, true);
}

static void StirDrawSpoon(int x, int y)
{
    int dx = x - ST_CX;
    int f = 2 + (dx + (dx < 0 ? -7 : 7)) / 14;
    u8 spr = StirAlchemy() ? UISPR_STIR_ROD : UISPR_SPOON;
    SubGfx_UiFrame(spr, clamp_s32(f, 0, 4));
    SubGfx_UiEx(OAM_SPOON, spr, x - SPOON_BOWL_X, y - SPOON_BOWL_Y, 2, false, true);
}

// the brew's tones (alchemy): murk -> the potion's, by how far it's stirred; flash = toward white (the finish)
static void StirBrewColors(int flash)
{
    static const u16 kMurk[5] = { 0x3E72, 0x29CD, 0x216A, 0x1907, 0x0C84 };
    const u16 *t = StirAlchemy() ? Tint() : kStew;
    u16 want[5] = { t[0], t[1], MixRgb(t[1], t[2], 500), t[2], MixRgb(t[2], 0, 450) };
    int pm = StirAlchemy() ? clamp_s32(sStir, 0, 1000) : 1000;
    u16 c[5];
    for (int k = 0; k < 5; k++)
        c[k] = MixRgb(MixRgb(kMurk[k], want[k], pm), 0x7FFF, flash);
    if (StirAlchemy()) {
        for (int k = 0; k < 5; k++)
            SubGfx_UiColor(UISPR_CAULDRON_TOP, CAULDRON_LIQ + k, c[k]);
        int glow = 500 + (sSpeed >= sStLo && sSpeed <= sStHi ? 400 : 0) + ((sT >> 2) & 7) * 12;
        SubGfx_UiColor(UISPR_CAULDRON_TOP, CAULDRON_RUNE, MixRgb(0x1062, 0x6BAE, clamp_s32(glow, 0, 1000)));
    }
    SubGfx_UiColor(UISPR_BREW_SWIRL, BREW_LIGHT, MixRgb(c[0], 0x7FFF, 300));
    SubGfx_UiColor(UISPR_BREW_SWIRL, BREW_BODY, c[0]);
    Text_InkOverride(TC_EPIC, c[1]);
}

static void StirBubbles(bool brewing)
{
    for (int i = 0; i < ST_BUBBLES; i++) {
        if (!sBub[i].age && brewing && Rng_Range(sSpeed > (sStLo + sStHi) / 2 ? 9 : 16) == 0) {
            int r = 4 + (int)Rng_Range(13), a = (int)Rng_Range(256);
            sBub[i].x = (s16)(ST_CX + r * cosLerp(a << 7) / 4096);
            sBub[i].y = (s16)(ST_CY + r * sinLerp(a << 7) / 4096);
            sBub[i].age = 1;
            break;                                  // one a frame at most
        }
    }
    for (int i = 0; i < ST_BUBBLES; i++) {
        if (!sBub[i].age) {
            SubGfx_UiEx(OAM_BUBBLE + i, UISPR_BREW_BUBBLE, 0, 0, 2, false, false);
            continue;
        }
        int f = sBub[i].age < 8 ? 0 : sBub[i].age < 18 ? 1 : sBub[i].age < 22 ? 2 : 3;
        // each bubble its own frame: the frames share one sprite, so a bubble shows the frame last streamed. All
        // bubbles share their frame's look, so draw the newest's frame (they rise and burst a few frames apart).
        SubGfx_UiFrame(UISPR_BREW_BUBBLE, f);
        SubGfx_UiEx(OAM_BUBBLE + i, UISPR_BREW_BUBBLE, sBub[i].x - 7, sBub[i].y - 8, 2, false, true);
        if (sBub[i].age == 18)
            Sfx_Mg(MGS_POP);
        if (++sBub[i].age > 26)
            sBub[i].age = 0;
    }
}

static void StirToolZone(void)                 // the tool's wider green, kept short of the spill line
{
    int z = Life_ToolKnob(gMgSkill, LTK_ZONE) * clamp_s32(Life_ToolWork(gMgSkill, LW_STIR), 100, 100 + LW_MAX_PCT) / 100;
    if (z == 100)                                   // (and the Stirring specialty)
        return;
    int hi = sStLo + (sStHi - sStLo) * z / 100;
    sStHi = hi < sStSpill - 5 ? hi : sStSpill - 5;
}

static int sStKeyV, sStKeyA;        // the spoon by buttons (StirKeys): its speed, its angle

static void StirBegin(void)
{
    sT = 0;
    sSpeed = sStir = sSpill = 0;
    sHadTouch = false;
    sSpillShown = false;
    sSwAng = sSwV = sShake = sStDone = 0;
    sStDir = 1;
    sStKeyV = sStKeyA = 0;
    memset(sBub, 0, sizeof sBub);
    sStLo = 40; sStHi = 110; sStSpill = 150;
    sStWant = gMgVariant == STV_REVERSE ? 1 : 0;
    if (gMgVariant == STV_SLOWFAST) { sStLo = 20; sStHi = 70; sStSpill = 120; }
    StirToolZone();
    StirDrawPot();
    StirDrawSpoon(ST_CX + 12, ST_CY + 4);
    SubGfx_UiEx(OAM_SWIRL, UISPR_BREW_SWIRL, 256, 192, 2, false, true);    // loaded (off screen) so the recolour
    SubGfx_UiEx(OAM_BUBBLE, UISPR_BREW_BUBBLE, 256, 192, 2, false, true);  // sticks: colours load with a sprite
    StirBrewColors(0);
    Mg_ChipsReset(96, 255, 176);                    // slops stay off the meters' card
    Text_SetRectDark(ST_PX / 8, 76 / 8, 11, 13, true);  // navy like the footer it runs into
    Text_Pill(ST_PX, 76, 86, 98, TC_CHIP_OFF, TC_CHIP_EDGE);     // card behind the speed gauge
    Text_Draw(ST_PX + 8, 80, "Speed", TC_WHITE);
    Text_Draw(ST_PX + 8, 118, "Stirred", TC_WHITE);
    Text_Draw(ST_PX + 8, 144, "Spilled", TC_WHITE);
    // the bar kit: speed = a needle over the green / red bands; stirred + spilled = fills
    SubGfx_GaugeOpen(0, SkillBar(BAR_WOOD_H76, BAR_WOOD_H76, BAR_TUBE_H76), ST_PX + 5, 94);
    SubGfx_GaugeOpen(1, SkillBar(BAR_WOOD_H72S, BAR_WOOD_H72S, BAR_TUBE_H72S), ST_PX + 7, 131);
    SubGfx_GaugeOpen(2, SkillBar(BAR_WOOD_H72S, BAR_WOOD_H72S, BAR_TUBE_H72S), ST_PX + 7, 157);
}

#define ST_LO 40
#define ST_HI 110
#define ST_SPILL 150

// the whirlpool: turns the way the spoon goes, at its pace; hidden when the pot is still
static void StirSwirl(void)
{
    int want = sStDone ? 0 : sSpeed * sStDir / 6;
    sSwV += (want - sSwV) / 6 + (want > sSwV) - (want < sSwV);
    sSwAng = (sSwAng + sSwV + 3600) % 360;
    bool show = abs_s32(sSwV) >= 2 || (sStDone && sStDone > 6);
    int scale = 256 + (sStDone ? (ST_DONE_T - sStDone) : 0);
    SubGfx_UiSpin(OAM_SWIRL, UISPR_BREW_SWIRL, ST_CX + (sShake && (sT & 2) ? 1 : 0), ST_CY, MX_SWIRL, sSwAng, scale, 2, show);
}

static int StirUpdate(const UiTouch *t)
{
    sT++;
    if (sStDone) {                                  // the finish: the whirl winds down, the brew glints
        int f = ST_DONE_T - sStDone;
        StirBrewColors(f < 8 ? f * 90 : clamp_s32(720 - (f - 8) * 30, 0, 720));
        StirSwirl();
        StirBubbles(false);
        static const s8 kGlint[3][2] = { { -10, -8 }, { 9, -3 }, { -2, 10 } };
        int g = f / 6 % 3, sz = 2 + (f % 6 < 3 ? f % 6 : 6 - f % 6);
        Mg_Glint(ST_CX + kGlint[(g + 2) % 3][0], ST_CY + kGlint[(g + 2) % 3][1], 0);
        Mg_Glint(ST_CX + kGlint[g][0], ST_CY + kGlint[g][1], sStDone > 3 ? sz : 0);
        Mg_ChipsTick();
        if (--sStDone == 0) {
            for (int k = 0; k < 3; k++)
                Mg_Glint(ST_CX + kGlint[k][0], ST_CY + kGlint[k][1], 0);
            return sStScore;
        }
        return -1;
    }
    int dx = t->x - ST_CX, dy = t->y - ST_CY;
    int d2 = dx * dx + dy * dy;
    bool in = t->held && d2 >= 6 * 6 && d2 <= (ST_R + 16) * (ST_R + 16);
    if (in) {
        u8 a = Mg_Angle(dx, dy);
        if (sHadTouch) {
            int da = (s8)(a - sLastAng);
            if (sStWant && da * sStWant < 0)
                da = 0;                             // the wrong way doesn't stir
            if (da)
                sStDir = da > 0 ? 1 : -1;
            sSpeed = (sSpeed * 7 + abs_s32(da) * 16) / 8;
        }
        sLastAng = a;
        sHadTouch = true;
    } else {
        sHadTouch = false;
        sSpeed = sSpeed * 7 / 8;
    }
    if (sStir >= 500 && gMgVariant == STV_REVERSE && sStWant > 0) {
        sStWant = -1;
        Mg_Flash("Now stir the other way!", TC_GOLD);
    }
    if (sStir >= 500 && gMgVariant == STV_SLOWFAST && sStLo == 20) {
        sStLo = 70; sStHi = 140; sStSpill = 175;
        StirToolZone();
        Mg_Flash("Faster now!", TC_GOLD);
    }
    if (in && sSpeed >= sStLo / 2)
        Sfx_Mg(MGS_STIR);                           // the spoon going round
    bool brewing = sSpeed >= sStLo && sSpeed <= sStHi;
    if (brewing) {
        sStir += ToolPace(7);
        Sfx_Mg(MGS_BUBBLE);
    }
    if (sSpeed > sStSpill) {
        sSpill += 6 + gMgDifficulty;
        Sfx_Mg(MGS_SPILL);
        sShake = 6;
        if ((sT & 3) == 0) {                        // it slops over the rim, flung the way it's going
            int a = (int)Rng_Range(256);
            Mg_Chips(ST_CX + 27 * cosLerp(a << 7) / 4096, ST_CY + 22 * sinLerp(a << 7) / 4096, 2, true, kSlop);
        }
    } else if (sShake)
        sShake--;
    Mg_ChipsTick();
    StirDrawPot();
    StirSwirl();
    StirBubbles(brewing);
    if ((sT & 3) == 0)
        StirBrewColors(0);
    if (in)
        StirDrawSpoon(t->x, t->y);
    else if (!t->held)
        StirDrawSpoon(ST_CX + 12, ST_CY + 4);      // let go: it rests in the pot
    if ((sT & 1) == 0) {
        // speed gauge (0..200 -> per mille): green band, red spill end, the needle
        SubGfx_GaugeSeg(0, 0, sStLo * 5, sStHi * 5, BTONE_ZGREEN);
        SubGfx_GaugeSeg(0, 1, sStSpill * 5, 1000, BTONE_ZRED);
        SubGfx_GaugeNeedle(0, clamp_s32(sSpeed, 0, 199) * 5);
        SubGfx_GaugeFill(1, sStir, BTONE_GREEN);
        SubGfx_GaugeFill(2, sSpill, BTONE_RED);
        if (sSpill && !sSpillShown) {
            sSpillShown = true;
            Text_Draw(ST_PX + 8, 144, "Spilled", TC_RED);
        }
    }
    if (sStir >= 1000 || sSpill >= 1000 || sT >= 540) {
        int score = clamp_s32(sStir / 10 - sSpill / 15, 0, 100);
        if (sStir < 1000)
            return score;                           // spilled out / out of time: no flourish
        sStScore = score;
        sStDone = ST_DONE_T;
        sShake = 0;
        StirDrawSpoon(ST_CX + 12, ST_CY + 4);
        SubGfx_GaugeFill(1, 1000, BTONE_GREEN);
    }
    return -1;
}

// Left / Right: the spoon goes round on its own, gathering speed that way while held and slowing when let
// go, so the needle is kept in the green as Heat's is
static void StirKeys(UiTouch *v, u16 held, u16 down)
{
    (void)down;
    int dir = held & KEY_RIGHT ? 1 : held & KEY_LEFT ? -1 : 0;
    if (dir)
        sStKeyV = clamp_s32(sStKeyV + dir * (dir * sStKeyV < 0 ? 8 : 3), -200, 200);
    else
        sStKeyV -= sStKeyV > 0 ? (sStKeyV < 4 ? sStKeyV : 4) : (sStKeyV > -4 ? sStKeyV : -4);
    v->held = dir || sStKeyV;
    sStKeyA += sStKeyV;                             // 1/16 of a binary degree
    int a = ((sStKeyA >> 4) & 255) << 7;
    v->x = ST_CX + 22 * cosLerp(a) / 4096;
    v->y = ST_CY + 22 * sinLerp(a) / 4096;
}

static const char *const kStirV[] = { "", "Reverse", "Slow, then fast" };
static const char *const kStirH[] = { "", "Stir clockwise, then switch direction when you're told.", "Start with slow circles, then speed up when you're told." };
const MgGame gMgStir = { "Stir", "Draw circles around the pot (or hold Left / Right) and keep the needle in the green. Too slow mixes nothing, and too fast spills it everywhere!", StirBegin, StirUpdate, 3, kStirV, kStirH, StirKeys };

// ---------------------------------------------------------------- grind

#define GR_X 40
#define GR_W 176
#define GR_Y 112
#define GR_H 44

static int sStrokes, sTarget, sPestle, sGrEdge, sGrTime;
static s8 sSide;
enum { GRV_STEADY, GRV_WIDE, GRV_BURST };

// The mortar and pestle: the bowl sits on the scene, the pestle grinds inside it
// following the stylus (leaning against the far wall as it sweeps), powder heaps up in the bowl as you
// grind, and two small arrows show how far to sweep.
#define MO_X 96                     // mortar sprite (64x64)
#define MO_Y 98
#define MO_GRIND_Y (MO_Y + 16)      // the floor of the bowl, where the pestle's end sits
#define MO_REACH 18                 // the pestle's travel either side of the middle
#define OAM_PESTLE MG_OAM_FIRST
#define OAM_POWDER (MG_OAM_FIRST + 1)   // the powder heap (generated art): in the bowl, behind the pestle
#define OAM_MORTAR (MG_OAM_FIRST + 2)
// (the fishing reel's feel) each stroke jolts the bowl and throws crushed bits of the ingredient (its own
// colour, gRecipeInTint), the heap takes that colour too, and the last stroke puffs the powder up with a glint.
#define GR_DONE_T 24
static int sJolt, sGrDone, sGrScore;
static const u8 kCrumb[4] = { TC_EPIC, TC_EPIC, TC_SHADOW, TC_EPIC };   // TC_EPIC = the ingredient (Text_InkOverride)

// (the fishing reel's feel) Pry apart's own prop (it borrowed the mortar): a wooden box (the coffer's
// chest, cut in two, claw_art.chest_parts) with a bar in its seam that rocks with the stroke; each stroke creaks the
// lid up a little and throws splinters; the last pops it off and away.
#define PR_CX 128
#define PR_BODY_Y 96                // the body sprite's top (64x64: the box is its rows 16..48)
#define PR_SEAM (PR_BODY_Y + 16)
#define MX_PRLID 2
#define MX_PRBAR 3
static const u8 kSplinter[4] = { TC_CHIP_EDGE, TC_GOLD, TC_LEGEND, TC_CHIP_EDGE };
static bool PryProp(void) { return sGames[sGame] == &gMgPry; }
static int sPrLidX, sPrLidY, sPrLidVx, sPrLidVy, sPrLidDeg;

static void PryDraw(int barDeg, bool popping)
{
    int lift = sStrokes * 9 / (sTarget ? sTarget : 1);
    SubGfx_UiEx(OAM_MORTAR, UISPR_CHEST_BODY, PR_CX - 32 + (sJolt > 2 ? 1 : 0), PR_BODY_Y, 2, false, true);
    if (!popping)
        SubGfx_UiSpin(OAM_POWDER, UISPR_CHEST_LID, PR_CX + (sJolt & 2 ? 1 : 0), PR_SEAM - 14 - lift, MX_PRLID,
                      -lift / 2, 256, 1, true);
    SubGfx_UiSpin(OAM_PESTLE, UISPR_LOCK_WRENCH, PR_CX - 30, PR_SEAM - 2 - lift / 2, MX_PRBAR, barDeg, 256, 0, !popping);
    SubGfx_UiTint(UISPR_CHEST_BODY, 0, 0);          // (the coffer reveal may have tinted the chest)
    for (int i = 0; i < 3; i++) {                                   // sweep markers
        Text_FillRect(GR_X + 40 - i, 150 - i, 1, 1 + 2 * i, TC_GOLD);
        Text_FillRect(GR_X + GR_W - 40 + i, 150 - i, 1, 1 + 2 * i, TC_GOLD);
    }
}

static void GrindDrawBowl(void)
{
    if (PryProp())
        return;
    SubGfx_UiEx(OAM_MORTAR, UISPR_MORTAR, MO_X, MO_Y + (sJolt > 2), 2, false, true);
    for (int i = 0; i < 3; i++) {                                   // sweep markers
        Text_FillRect(GR_X + 40 - i, 132 - i, 1, 1 + 2 * i, TC_GOLD);
        Text_FillRect(GR_X + GR_W - 40 + i, 132 - i, 1, 1 + 2 * i, TC_GOLD);
    }
    // the heap grows in three sizes (frames) as the strokes add up; none before the first
    int st = sStrokes * 3 / (sTarget ? sTarget : 1);
    SubGfx_UiFrame(UISPR_POWDER, st > 2 ? 2 : st);
    SubGfx_UiEx(OAM_POWDER, UISPR_POWDER, 128 - POWDER_FOOT_X, MO_GRIND_Y + 5 - POWDER_FOOT_Y + (sJolt > 2), 2, false,
                sStrokes > 0);
    if (sStrokes == 1)
        SubGfx_UiTint(UISPR_POWDER, InTint()[1], 75);   // (its colours loaded with its first draw)
}

static void GrindDrawPestle(int touchX, bool held)
{
    if (PryProp()) {                                // the bar rocks with the stroke
        int off = held ? (touchX - 128) * 25 / (GR_W / 2) : 0;
        PryDraw(clamp_s32(off, -25, 25), false);
        return;
    }
    int off = held ? (touchX - 128) * MO_REACH / (GR_W / 2) : -6;          // resting: leaning in the bowl
    off = clamp_s32(off, -MO_REACH, MO_REACH);
    int frame = off < -5 ? 2 : off > 5 ? 0 : 1;                             // the top leans away from the wall it grinds
    SubGfx_UiFrame(UISPR_PESTLE, frame);
    SubGfx_UiEx(OAM_PESTLE, UISPR_PESTLE, 128 + off - 32, MO_GRIND_Y - 62, 2, false, true);
}

static int sGrKeyX;                 // the pestle by buttons (GrindKeys), -1 = not used

static void GrindBegin(void)
{
    sGrKeyX = -1;
    sT = 0;
    sStrokes = 0;
    sTarget = 12 + gMgDifficulty * 2;
    sGrEdge = 50;
    sGrTime = 420;
    if (gMgVariant == GRV_WIDE) { sGrEdge = 26; sTarget -= 3; }          // reach the very ends
    if (gMgVariant == GRV_BURST) { sGrTime = 210; sTarget = sTarget / 2 + 2; }
    sTarget = ToolStrokes(sTarget);                 // the recipe skill's tool: fewer strokes
    {                                               // the Grinding / Prying specialty: fewer still, never
        int w = clamp_s32(Life_ToolWork(gMgSkill, PryProp() ? LW_PRY : LW_GRIND), 100, 100 + LW_MAX_PCT);   // under 4
        if (w > 100)
            sTarget = clamp_s32((sTarget * 100 + w - 1) / w, sTarget < 4 ? sTarget : 4, sTarget);
    }
    sSide = 0;
    sPestle = -1;
    sJolt = sGrDone = 0;
    Text_InkOverride(TC_EPIC, InTint()[1]);
    Mg_ChipsReset(MO_X - 20, MO_X + 84, MO_Y + 50);
    GrindDrawBowl();
    GrindDrawPestle(128, false);
    SubGfx_SetCell(1, gMgItem, MO_X - 40, MO_Y + 40, false);
    if (PryProp())
        SubGfx_HideCell(1);                         // (the box is the thing taken apart)
}

static int GrindUpdate(const UiTouch *t)
{
    char b[16];
    sT++;
    Mg_ChipsTick();
    if (sJolt) {
        sJolt--;
        GrindDrawBowl();
    }
    if (sGrDone && PryProp()) {                     // the lid pops off and away, splinters, a glint in the box
        int f = GR_DONE_T - sGrDone;
        if (f == 0) {
            sPrLidX = PR_CX << 8;
            sPrLidY = (PR_SEAM - 22) << 8;
            sPrLidVx = Rng_Range(2) ? 1100 : -1100;
            sPrLidVy = -2300;                           // (up and off the screen inside GR_DONE_T)
            sPrLidDeg = 0;
            Mg_Chips(PR_CX, PR_SEAM, 8, true, kSplinter);
        }
        sPrLidVy += 190;
        sPrLidX += sPrLidVx;
        sPrLidY += sPrLidVy;
        sPrLidDeg += sPrLidVx > 0 ? -14 : 14;
        PryDraw(0, true);
        SubGfx_UiSpin(OAM_POWDER, UISPR_CHEST_LID, sPrLidX >> 8, sPrLidY >> 8, MX_PRLID, sPrLidDeg, 256, 1,
                      (sPrLidY >> 8) < 200);
        Mg_Glint(PR_CX + 6, PR_SEAM + 2, sGrDone > 3 && f > 8 ? 1 + (f % 8 < 4 ? f % 8 : 8 - f % 8) : 0);
        if (--sGrDone == 0) {
            SubGfx_UiSpin(OAM_POWDER, UISPR_CHEST_LID, 0, 0, MX_PRLID, 0, 0, 1, false);
            return sGrScore;
        }
        return -1;
    }
    if (sGrDone) {                                  // the last stroke: the powder puffs up, a glint
        int f = GR_DONE_T - sGrDone;
        if (f % 4 == 0 && f < 12)
            Mg_Chips(128 + (int)Rng_Range(17) - 8, MO_GRIND_Y + 2, 3, true, kCrumb);
        Mg_Glint(140, MO_GRIND_Y - 4, sGrDone > 3 ? 1 + (f % 8 < 4 ? f % 8 : 8 - f % 8) : 0);
        if (--sGrDone == 0)
            return sGrScore;
        return -1;
    }
    bool in = t->held && t->y >= MG_AREA_Y && t->y < 170;
    if (in) {
        s8 side = t->x < GR_X + sGrEdge ? -1 : t->x > GR_X + GR_W - sGrEdge ? 1 : 0;
        if (side && side != sSide) {
            if (sSide) {
                sStrokes++;
                Sfx_Mg(sGames[sGame] == &gMgPry ? MGS_CREAK : MGS_GRIND);   // the pestle scrapes / the wood creaks
                sJolt = 4;                          // the bowl jolts, bits fly off the pestle's end
                if (PryProp())
                    Mg_Chips(PR_CX - 26, PR_SEAM - 2, 2 + (sStrokes & 1), true, kSplinter);   // splinters at the bar
                else
                    Mg_Chips(128 + side * 10, MO_GRIND_Y, 2 + (sStrokes & 1), true, kCrumb);
            }
            sSide = side;
            GrindDrawBowl();
        }
    }
    sPestle = in ? clamp_s32(t->x, GR_X + 6, GR_X + GR_W - 6) : -1;
    GrindDrawPestle(sPestle, in);
    if ((sT & 7) == 0) {
        int left = (sGrTime - sT) / 60;
        snprintf(b, sizeof b, "%d/%d  %ds", sStrokes, sTarget, left < 0 ? 0 : left);
        Text_FillRect(80, 164, 100, 12, TC_CLEAR);
        Text_DrawCentered(128, 164, b, left < 3 && sGrTime > 300 && sStrokes < sTarget ? TC_RED : TC_WHITE);
    }
    if (sStrokes >= sTarget && sGames[sGame] == &gMgPry)
        Sfx_Mg(MGS_LOOSE);                          // it comes apart
    if (sStrokes >= sTarget) {                      // done: the flourish, then the score
        sGrScore = 100;
        sGrDone = GR_DONE_T;
        GrindDrawPestle(128, false);
        return -1;
    }
    if (sT >= sGrTime)
        return clamp_s32(sStrokes * 100 / sTarget, 0, 100);
    return -1;
}

// Left / Right: the pestle slides to that end
static void GrindKeys(UiTouch *v, u16 held, u16 down)
{
    if (down & (KEY_LEFT | KEY_RIGHT) && sGrKeyX < 0)
        sGrKeyX = 128;
    if (sGrKeyX < 0)
        return;
    if (held & KEY_LEFT)
        sGrKeyX = sGrKeyX - 14 < GR_X + 6 ? GR_X + 6 : sGrKeyX - 14;
    else if (held & KEY_RIGHT)
        sGrKeyX = sGrKeyX + 14 > GR_X + GR_W - 6 ? GR_X + GR_W - 6 : sGrKeyX + 14;
    v->held = true;                                 // (it stays where it was let go)
    v->x = sGrKeyX;
    v->y = 120;
}

static const char *const kGrindV[] = { "", "Full sweep", "Burst" };
static const char *const kGrindH[] = { "", "A stroke only counts if you reach both ends.", "You get half the time, but fewer strokes to make." };
const MgGame gMgGrind = { "Grind", "Drag the pestle (or press Left and Right) back and forth past the gold arrows. Every full sweep counts as a stroke, so finish them all before time runs out!", GrindBegin, GrindUpdate, 3, kGrindV, kGrindH, GrindKeys };
const MgGame gMgPry = { "Pry apart", "Drag (or press Left and Right) back and forth past the gold arrows to work it loose. Finish every stroke before time runs out!", GrindBegin, GrindUpdate, 3, kGrindV, kGrindH, GrindKeys };

// ---------------------------------------------------------------- pour

#define PO_X 24
#define PO_W 208
#define PO_Y 92
#define PO_H 16

static int sNeedle, sTgt, sTgtW, sPours, sPourSum, sPourN;
static s8 sPDir, sTgtDir;
enum { POV_STEADY, POV_MOVING, POV_SHRINK };

// The strip (bar kit): a deep wooden well (a glass tube at the alchemy table) holding five bands
// of colour; gold brackets above and below mark the target span, the needle is drawn on the gauge too.
// Strip x (PO_X .. PO_X + PO_W, where the logic runs) maps to the gauge's well per mille.
static const u8 kPourTone[5] = { BTONE_WATER, BTONE_BLUE, BTONE_PURPLE, BTONE_RED, BTONE_ORANGE };
#define PO_PM(x) (((x) - PO_X) * 1000 / PO_W)

static void PourStrip(void)
{
    for (int i = 0; i < 5; i++)
        SubGfx_GaugeSeg(0, (u8)i, i * 200, (i + 1) * 200, kPourTone[i]);
    SubGfx_GaugeMarks(0, PO_PM(sTgt - sTgtW / 2), PO_PM(sTgt + sTgtW / 2 + 1));
}

static void PourNewTarget(void)
{
    sTgtW = 22 - gMgDifficulty * 2;
    if (gMgVariant == POV_SHRINK)
        sTgtW = clamp_s32(sTgtW + 8 - sPours * 5, 10, 40);    // roomy first, tight last (10 at the least,
                                                               // at 6 the 80 and 100 bands were one)
    int z = Life_ToolKnob(gMgSkill, LTK_ZONE);      // the tool's wider gold marks
    // and the Pouring specialty (Sewing for Stitch, the same needle game away from the loom)
    z = z * clamp_s32(Life_ToolWork(gMgSkill, sGames[sGame] == &gMgStitch ? LW_SEW : LW_POUR), 100, 100 + LW_MAX_PCT) / 100;
    if (z != 100)
        sTgtW = clamp_s32(sTgtW * z / 100, 6, 60);
    sTgtDir = Rng_Range(2) ? 1 : -1;
    sTgt = PO_X + 20 + (int)Rng_Range(PO_W - 40);
    PourStrip();
}

// The flask (generated art): an empty round-bottom flask whose bulb is see-through (cut out in
// tools/life_art.py). It is a priority-0 sprite, above the text layer; the liquid is drawn on the text layer
// in the bulb's exact rows (FLASK_IN_*), so it shows through the glass in any colour, and the glass's shine
// stays on top of it.
// (the fishing reel's feel) the flask slides under the gold marks and a tap pours: drops fall from the
// needle, into the flask when the pour is good (the liquid rises, in the potion's own colour), past it onto the
// table when it isn't (a splash). The flask rocks as each pour lands; full, it glints before the score.
#define OAM_FLASK MG_OAM_FIRST
#define FL_X 112                    // flask sprite (32x64; the glass is its bottom 48 rows)
#define FL_Y 118                    // under the strip's gold marks
#define FL_MOUTH (FL_Y + 18)        // where a drop goes in
#define PO_DROPS 4
#define PO_END_T 36
static const u8 kFlaskX0[FLASK_IN_ROWS] = FLASK_IN_X0S, kFlaskX1[FLASK_IN_ROWS] = FLASK_IN_X1S;
static int sFlX, sFlDrawn = -1, sFill, sFillWant, sWob, sPoEnd, sPoScore;
static int sSpkX = -1, sSpkY, sSpkT;               // the one glint up (text layer), erased before the next
static const s8 kFlaskGlint[3][2] = { { -5, 14 }, { 37, 26 }, { 16, 4 } };   // beside the glass, off the liquid

static void PourGlint(int x, int y, int size)       // size 0 = just erase the last
{
    if (sSpkX >= 0)
        Mg_Glint(sSpkX, sSpkY, 0);
    sSpkX = size ? x : -1;
    sSpkY = y;
    if (size)
        Mg_Glint(x, y, size);
}
static struct { s32 x, y, vx, vy; s16 dx, dy; bool on, in; } sDrop[PO_DROPS];
static const u8 kSplash4[4] = { TC_EPIC, TC_EPIC, TC_SHADOW, TC_EPIC };

static bool PourFlask(void) { return gMgSkill == LIFE_ALCHEMY; }

static int FlaskWant(void) { return clamp_s32(sTgt - 16, PO_X, PO_X + PO_W - 32); }

static void PourDrawFlask(void)
{
    int x = sFlX + (sWob ? ((sWob >> 1) & 1 ? 1 : -1) : 0);
    SubGfx_UiEx(OAM_FLASK, UISPR_FLASK, x, FL_Y, 0, false, true);
    if (sFlDrawn >= 0 && sFlDrawn != x)                  // moved: the liquid leaves its old place
        Text_FillRect(sFlDrawn, FL_Y + FLASK_IN_Y0, 32, FLASK_IN_ROWS, TC_CLEAR);
    u8 c = sPourSum / (sPours ? sPours : 1) >= 60 ? TC_EPIC : TC_MUTED;
    for (int r = 0; r < FLASK_IN_ROWS; r++)
        Text_FillRect(x + kFlaskX0[r], FL_Y + FLASK_IN_Y0 + r, kFlaskX1[r] - kFlaskX0[r] + 1, 1,
                      r >= FLASK_IN_ROWS - sFill ? (r == FLASK_IN_ROWS - sFill ? TC_WHITE : c) : TC_CLEAR);
    sFlDrawn = x;
}

static void PourSpawnDrops(int x, bool in)
{
    for (int i = 0; i < PO_DROPS; i++)              // the last pour's, if still falling: off the canvas
        if (sDrop[i].on && sDrop[i].dx >= 0)
            Text_FillRect(sDrop[i].dx, sDrop[i].dy, 2, 2, TC_CLEAR);
    int endX = in ? sFlX + 16 : x + (x < sFlX + 16 ? -6 : 6);    // a bad pour falls past the mouth
    for (int i = 0; i < PO_DROPS; i++) {
        sDrop[i].x = (x + (int)Rng_Range(3) - 1) << 8;
        sDrop[i].y = (PO_Y + PO_H + 2 - i * 5) << 8;           // a short stream, one after another
        sDrop[i].vx = ((endX - x) << 8) / 16;
        sDrop[i].vy = 256;
        sDrop[i].dx = -1;
        sDrop[i].on = true;
        sDrop[i].in = in;
    }
}

static bool PourDrops(void)                     // true = some still falling
{
    bool any = false;
    for (int i = 0; i < PO_DROPS; i++) {
        if (sDrop[i].dx >= 0)
            Text_FillRect(sDrop[i].dx, sDrop[i].dy, 2, 2, TC_CLEAR);
        sDrop[i].dx = -1;
        if (!sDrop[i].on)
            continue;
        sDrop[i].x += sDrop[i].vx;
        sDrop[i].vy += 40;
        sDrop[i].y += sDrop[i].vy;
        int x = sDrop[i].x >> 8, y = sDrop[i].y >> 8;
        if (sDrop[i].in && y >= FL_MOUTH) {             // into the flask
            sDrop[i].on = false;
            if (i == PO_DROPS - 1) {
                sWob = 8;
                if (sFill < sFillWant)
                    sFill++;
            }
            continue;
        }
        if (!sDrop[i].in && y >= FL_Y + 58) {           // onto the table
            sDrop[i].on = false;
            Mg_Chips(x, FL_Y + 57, 2, true, kSplash4);
            if (i == PO_DROPS - 1)
                Sfx_Mg(MGS_SPILL);
            continue;
        }
        if (y > PO_Y + PO_H) {
            Text_FillRect(x, y, 2, 2, TC_EPIC);
            sDrop[i].dx = (s16)x;
            sDrop[i].dy = (s16)y;
        }
        any = true;
    }
    return any;
}

// (the fishing reel's feel) Stitch's own prop (it was the bare strip): a leather strip under the strip with
// its seam; each tap drives the needle down through the leather where the needle stood and leaves the stitch there,
// cream and straight when neat, red and crooked when not; done, a glint runs along the stitches before the score.
#define ST_Y0 126                   // the leather (text layer, a custom brown ink)
#define ST_H 22
#define ST_SEAM (ST_Y0 + ST_H / 2)
#define ST_END_T 30
#define OAM_STNEEDLE MG_OAM_FIRST
static bool StitchProp(void) { return sGames[sGame] == &gMgStitch && !PourFlask(); }
static s16 sStX[8];
static u8 sStQ[8], sStN;
static int sNdT, sNdX, sStEnd, sStScore, sStGl = -1;

static void StitchLeather(void)
{
    Text_FillRect(PO_X - 2, ST_Y0, PO_W + 4, ST_H, TC_EPIC);
    Text_FillRect(PO_X - 2, ST_Y0, PO_W + 4, 1, TC_CHIP_EDGE);
    Text_FillRect(PO_X - 2, ST_Y0 + ST_H - 1, PO_W + 4, 1, TC_CHIP_EDGE);
    for (int x = PO_X + 2; x < PO_X + PO_W - 2; x += 6)             // the seam's line, pricked
        Text_FillRect(x, ST_SEAM, 3, 1, TC_CHIP_EDGE);
    for (int i = 0; i < sStN; i++) {                                // the stitches so far
        int x = sStX[i];
        if (sStQ[i] >= 45) {
            Text_Line(x - 3, ST_SEAM - 4, x + 3, ST_SEAM + 4, TC_SHADOW);
            Text_Line(x + 3, ST_SEAM - 4, x - 3, ST_SEAM + 4, TC_SHADOW);
            Text_FillRect(x, ST_SEAM, 1, 1, TC_CELL);
        } else {
            Text_Line(x - 4, ST_SEAM - 5, x + 2, ST_SEAM + 3, TC_RED);
            Text_Line(x + 4, ST_SEAM - 2, x - 1, ST_SEAM + 5, TC_RED);
        }
    }
}

static void StitchNeedle(void)
{
    if (sNdT <= 0) {                                                // resting over the leather's left end
        SubGfx_UiEx(OAM_STNEEDLE, UISPR_NEEDLE, PO_X - 10, ST_Y0 - 30, 0, false, true);
        return;
    }
    int f = 12 - sNdT;                                              // down through it, and back up
    int dy = f < 5 ? f * 4 : (12 - f) * 3;
    SubGfx_UiEx(OAM_STNEEDLE, UISPR_NEEDLE, sNdX - 1, ST_SEAM - 30 + dy - 10, 0, false, true);
}

static void PourBegin(void)
{
    sT = 0;
    sPours = sPourSum = 0;
    sPourN = gMgVariant == POV_SHRINK ? 4 : 3;
    sNeedle = FX_FROM(PO_X + 2);
    sPDir = 1;
    sTgt = -100;
    sFill = sFillWant = sWob = sPoEnd = 0;
    sFlDrawn = sSpkX = -1;
    sSpkT = 0;
    memset(sDrop, 0, sizeof sDrop);
    int bfx, bfy, wx, wy, ww, wh;
    u8 art = gMgSkill == LIFE_ALCHEMY ? BAR_POUR_TUBE : BAR_POUR_WOOD;
    SubGfx_GaugeBox(art, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(0, art, PO_X + PO_W / 2 - (wx + ww / 2), PO_Y + PO_H / 2 - (wy + wh / 2));   // well centred on the strip
    PourNewTarget();
    SubGfx_GaugeNeedle(0, 0);
    if (PourFlask()) {                              // the potion flask only at the alchemy table
        Text_InkOverride(TC_EPIC, Tint()[1]);
        Mg_ChipsReset(0, 255, FL_Y + 60);
        sFlX = FlaskWant();
        PourDrawFlask();
    }
    if (StitchProp()) {
        sStN = 0;
        sNdT = sStEnd = 0;
        sStGl = -1;
        Text_InkOverride(TC_EPIC, RGB15(17, 10, 5));               // the leather's brown
        Mg_ChipsReset(0, 255, ST_Y0 + ST_H + 20);
        StitchLeather();
        StitchNeedle();
    }
}

static int PourUpdate(const UiTouch *t)
{
    sT++;
    if (StitchProp()) {
        Mg_ChipsUndraw();                           // (the leather may be redrawn below; the flecks go on after)
        if (sNdT > 0) {
            sNdT--;
            StitchNeedle();
            if (sNdT == 6)                                          // through: the stitch shows
                StitchLeather();
        }
        Mg_ChipsTick();
        if (sStEnd) {                                               // done: a glint along the stitches
            int f = ST_END_T - sStEnd;
            int k = f / 5;
            if (f % 5 == 0) {
                if (sStGl >= 0) {                                   // (the erase cuts through the leather: redraw it)
                    Mg_Glint(sStGl, ST_SEAM - 6, 0);
                    StitchLeather();
                }
                sStGl = -1;
                if (k < sStN && sStQ[k] >= 45) {
                    sStGl = sStX[k];
                    Mg_Glint(sStGl, ST_SEAM - 6, 2);
                }
            }
            if (--sStEnd == 0) {
                if (sStGl >= 0)
                    Mg_Glint(sStGl, ST_SEAM - 6, 0);
                StitchLeather();
                return sStScore;
            }
            return -1;
        }
        if (sNdT == 0 && sPours >= sPourN && !sStEnd) {
            sStScore = sPourSum / sPourN;
            sStEnd = ST_END_T;
            return -1;
        }
        if (sPours >= sPourN)
            return -1;
    }
    if (PourFlask()) {
        if (sFlX != FlaskWant())                    // it slides under the marks
            sFlX += (FlaskWant() - sFlX) / 4 + (FlaskWant() > sFlX ? 1 : -1);
        Mg_ChipsUndraw();                           // (a splash put back a drop it had covered: red specks stayed)
        bool falling = PourDrops();
        Mg_ChipsTick();
        if (sWob)
            sWob--;
        if (sSpkT && --sSpkT == 0)
            PourGlint(0, 0, 0);
        if (sFill < sFillWant && !falling && (sT & 1))
            sFill++;
        if (sPoEnd) {                               // full: it glints, then the score
            int f = PO_END_T - sPoEnd;
            Text_InkOverride(TC_EPIC, MixRgb(Tint()[1], Tint()[0], f < 18 ? f * 55 : (PO_END_T - f) * 55));
            const s8 *g = kFlaskGlint[(f / 6) % 3];
            PourDrawFlask();
            PourGlint(sFlX + g[0], FL_Y + g[1], sPoEnd > 4 ? 2 + (f % 6 < 3 ? f % 6 : 6 - f % 6) : 0);
            if (--sPoEnd == 0)
                return sPoScore;
            return -1;
        }
        PourDrawFlask();
        if (sPours >= sPourN) {                     // the last drops still in the air
            if (!falling && sFill >= sFillWant) {
                sPoScore = sPourSum / sPourN;
                if (sPoScore < 40)
                    return sPoScore;                // a poor brew: no flourish
                sPoEnd = PO_END_T;
            }
            return -1;
        }
    }
    sNeedle += sPDir * (FX_ONE * (20 + 4 * gMgDifficulty) / 10);   // d5 4.5 -> 4.0 px a frame
    int x = FX_INT(sNeedle);
    if (x >= PO_X + PO_W - 2) { sPDir = -1; x = PO_X + PO_W - 2; sNeedle = FX_FROM(x); }
    if (x <= PO_X + 1) { sPDir = 1; x = PO_X + 1; sNeedle = FX_FROM(x); }
    if (gMgVariant == POV_MOVING && (sT & 3) == 0) {    // the gold marks drift along the strip
        sTgt += sTgtDir;
        if (sTgt < PO_X + 20 || sTgt > PO_X + PO_W - 20)
            sTgtDir = (s8)-sTgtDir;
        PourStrip();
    }
    SubGfx_GaugeNeedle(0, PO_PM(x));
    if (t->down && t->y >= MG_AREA_Y) {
        int d = abs_s32(x - sTgt);
        int s = d <= 3 ? 100 : d <= sTgtW / 2 ? 80 : d <= sTgtW ? 45 : d <= sTgtW * 2 ? 15 : 0;
        sPourSum += s;
        sPours++;
        Sfx_Mg(sGames[sGame] == &gMgStitch ? MGS_STITCH : MGS_POUR);   // the needle through / a glug
        if (!s)
            Sfx_Mg(MGS_DULL);
        Mg_Grade(s);                                // the plain Pour graded by sound only
        if (StitchProp()) {                         // the needle through the leather where it stood
            if (sStN < 8) {
                sStX[sStN] = (s16)x;
                sStQ[sStN++] = (u8)s;
            }
            sNdX = x;
            sNdT = 12;
            if (s >= 80)
                Mg_Chips(x, ST_SEAM, 2, true, (const u8[4]){ TC_SHADOW, TC_CELL, TC_SHADOW, TC_CHIP_EDGE });
            else if (!s)
                Mg_Chips(x, ST_SEAM, 3, true, (const u8[4]){ TC_RED, TC_RED, TC_CHIP_EDGE, TC_RED });
            if (sPours >= sPourN)
                return -1;                          // the end waits for the needle (above)
            PourNewTarget();
            return -1;
        }
        if (PourFlask()) {                          // the potion flask only at the alchemy table
            PourSpawnDrops(x, s >= 45);
            if (s >= 45)
                sFillWant = sPours * FLASK_IN_ROWS / sPourN;
            if (s == 100) {                         // dead on: a glint at the mouth
                PourGlint(FlaskWant() + 16, FL_MOUTH - 12, 3);
                sSpkT = 12;
            }
            if (sPours >= sPourN)
                return -1;                          // the end waits for the drops (above)
        } else if (sPours >= sPourN)
            return sPourSum / sPourN;
        PourNewTarget();
    }
    return -1;
}

static const char *const kPourV[] = { "", "Moving mark", "Shrinking" };
static const char *const kPourH[] = { "", "The gold marks shift around, so keep an eye on them.", "There's an extra round, and the gap gets smaller each time." };
static const char *const kStitchV[] = { "", "Moving seam", "Fine stitches" };
const MgGame gMgPour = { "Pour", "Tap (or A) when the needle swings between the gold marks. The closer to the middle, the better the pour!", PourBegin, PourUpdate, 3, kPourV, kPourH };
const MgGame gMgStitch = { "Stitch", "Tap (or A) when the needle swings between the gold marks. The closer to the middle, the neater the stitch!", PourBegin, PourUpdate, 3, kStitchV, kPourH };

#ifdef MG_TOUR
// The minigame tour (polish pass; ./build.sh EXTRA_CFLAGS=-DMG_TOUR): L + R + START opens the next
// minigame (gathering, farming, trapping, the event games, then a recipe for each craft step), nothing paid, so
// melonDS screenshots can reach every game and result card without walking to its station.
void MgTour_Next(void)
{
    static int sStep;
    Ui_GoHome();
    int k = sStep++;
    switch (k) {
    case 0: Mg_StartFish(); return;
    case 1: Mg_StartGather(LIFE_MINING); return;
    case 2: Mg_StartGather(LIFE_LOGGING); return;
    case 3: Mg_StartGather(LIFE_HERBS); return;
    case 4: Mg_StartWater(0, 0); return;
    case 5:
        sTrap = 0;
        sGames[0] = &gMgTrack;
        sGames[1] = &gMgSnare;
        sGameCount = 2;
        gMgSpecies = gTraps[0].species;
        gMgTrackType = gTrapTrack[0];
        gMgTame = false;
        gMgItem = gTrapItems[gTraps[0].baitFirst].item;
        gMgDifficulty = 1;
        StartSession(SES_TRAP);
        return;
    case 6: Mg_StartPunch(); return;
    case 7: Inv_Add(gClawToken, 1); Mg_StartClaw(); return;
    default: break;
    }
    int st = k - 8;                                 // a recipe whose first step is each step game in turn
    if (st >= (int)(sizeof kStep / sizeof kStep[0])) {
        sStep = 0;
        return;
    }
    for (int r = 0; r < RECIPE_COUNT; r++) {
        const RecipeDef *d = &gRecipes[r];
        if (d->steps[0] != st && d->steps[1] != st && d->steps[2] != st)
            continue;
        sRecipe = (u16)r;
        sGameCount = 1;
        sGames[0] = kStep[st];
        for (int i = 0; i < 3 && d->steps[i] != STEP_NONE; i++)
            if (d->steps[i] != st)
                sGames[sGameCount++] = kStep[d->steps[i]];
        gMgItem = gRecipeIn[d->inFirst].item;
        gMgSkill = d->skill;
        gMgDifficulty = 1;
        StartSession(SES_RECIPE);
        return;
    }
}
#endif
