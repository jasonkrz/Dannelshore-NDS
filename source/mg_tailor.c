// Tailoring minigames.
// Tailoring recipes used Chop (the kitchen knife), Pry apart (the mortar and pestle) and Stitch (a swinging
// needle); minigame.c Mg_StartRecipe swaps those for these three when the recipe is Tailoring:
//
//   cut     - trace the chalked pattern on the hide with a swivel knife. Every bit of the outline you cover counts;
//             cutting off the line leaves a red gash and costs neatness. Twists: Curves, Points.
//   sew     - a ring closes on each stitch hole of the seam in turn: tap the hole as it lands. The thread runs
//             hole to hole, gold where the stitch was perfect. Twists: Quick, Curved seam.
//   stretch - the hide lies in a frame by its four leg tabs: drag a tab out toward its hook and let go while the
//             tension sits in the green band to lace it. Too far and it tears. Twists: Thin hide, Stiff hide.
//
// Layout (right-handed, the stylus hides the right): meters on the left, the hide on the right.
// The hide is four overlapping quarter sprites (tools/tailor_art.py hide_top / hide_bot, mirrored on the right);
// stretch pulls a quarter out from the middle, so the hide grows. Frame 0 leather, 1 linen (gMgCloth).
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "sfx.h"
#include "gen/mg_sfx.h"
#include "fixed.h"
#include "life.h"
#include "minigame.h"
#include "subgfx.h"
#include "text.h"
#include "gen/assets.h"

bool gMgCloth;                      // the recipe works cloth (linen look), else leather

static u16 sT;

#define HX 158                      // the hide's middle
#define HY 130
static int sHov = 12;               // half the quarters' overlap at rest (pulled further they'd part): Stretch starts
                                    // with a smaller hide (18) so it grows into its frame
#define OAM_HIDE MG_OAM_FIRST       // 4 quarters: 0 top left, 1 top right, 2 bottom left, 3 bottom right
#define OAM_TOOL (MG_OAM_FIRST + 4)
#define G_LEFT 0                    // gauges: the left meter, the time bar
#define G_TIME 1
#define TIME_X 8                    // the time bar (bar kit wood_h64) under the left meter
#define TIME_Y 171
#define METER_X 12                  // the left meter's frame (bar kit power_wood, 16 x 74)
#define METER_Y 70

static s8 sPull[4];                 // px each corner is pulled out from the middle (along both axes)

static int QSx(int q) { return q & 1 ? 1 : -1; }
static int QSy(int q) { return q & 2 ? 1 : -1; }
// Each side of the hide stands out as far as the harder pulled of its two corners, so a pulled corner stretches the
// whole hide toward it and the outline stays clean (a quarter moving alone left a step in the edge)
static int SideX(int q) { int a = sPull[q], b = sPull[q ^ 2]; return a > b ? a : b; }
static int SideY(int q) { int a = sPull[q], b = sPull[q ^ 1]; return a > b ? a : b; }
static int sJx;                     // the hide's shudder (a bad cut, a tear), px
static int QX(int q) { return (QSx(q) < 0 ? HX - 64 + sHov - SideX(q) : HX - sHov + SideX(q)) + sJx; }
static int QY(int q) { return QSy(q) < 0 ? HY - 64 + sHov - SideY(q) : HY - sHov + SideY(q); }
// the lace hole in a quarter's leg tab (tailor_art.py: canvas (11, 15) in the top-left quarter)
static int HoleX(int q) { return QSx(q) < 0 ? QX(q) + 11 : QX(q) + 63 - 11; }
static int HoleY(int q) { return QSy(q) < 0 ? QY(q) + 15 : QY(q) + 63 - 15; }

// The play area's text in the light-on-dark ink (chalk white, a black cut, gold thread); from y 72, under the flash
// chip's rows (Mg_Flash sets those itself). The scene's rows go back to parchment ink at the next game (Strips).
static void InkLight(void)
{
    Text_SetRectDark(40 / 8, 72 / 8, 32 - 40 / 8, 24 - 72 / 8, true);
}

static void HideDraw(void)
{
    SubGfx_UiFrame(UISPR_HIDE_TOP, gMgCloth ? 1 : 0);
    SubGfx_UiFrame(UISPR_HIDE_BOT, gMgCloth ? 1 : 0);
    for (int q = 0; q < 4; q++)
        SubGfx_UiEx(OAM_HIDE + q, QSy(q) < 0 ? UISPR_HIDE_TOP : UISPR_HIDE_BOT, QX(q), QY(q), 2, QSx(q) > 0, true);
}

static void ToolDraw(u8 ui, int tipX, int tipY, bool show)     // tip at (1, 30) of the 32x32 cell
{
    SubGfx_UiEx(OAM_TOOL, ui, tipX - 1, tipY - 30, 0, false, show);
}

// ---- (the fishing reel's feel) shared: a tool that leans as it moves, flecks, a shudder, glints
#define MX_TOOL 2
static const u8 kShave[4] = { TC_CHIP_EDGE, TC_LEGEND, TC_GOLD, TC_CHIP_EDGE };   // leather / linen shavings
static const u8 kGash[4] = { TC_RED, TC_RED, TC_CHIP_EDGE, TC_RED };
static int sShud, sGlX = -1, sGlY, sGlT;
static void (*sGlRedraw)(void);     // a glint clears a 13x13 patch of the text layer: the game redraws its lines

// the tool turned `deg` (counterclockwise) about its cell's middle, its tip kept at (tipX, tipY)
static void ToolLean(u8 ui, int tipX, int tipY, int deg)
{
    s32 c = cosLerp(degreesToAngle(deg)), s = sinLerp(degreesToAngle(deg));
    int dx = 1 - 16, dy = 30 - 16;
    int ox = (int)((dx * c + dy * s) >> 12), oy = (int)((-dx * s + dy * c) >> 12);
    SubGfx_UiSpin(OAM_TOOL, ui, tipX - ox, tipY - oy, MX_TOOL, deg, 256, 0, true);
}

static void Glint(int x, int y, int frames)
{
    if (sGlX >= 0)
        Mg_Sparkle(sGlX, sGlY, 0, TC_CLEAR);
    sGlX = x;
    sGlY = y;
    sGlT = frames;
    Mg_Sparkle(x, y, 3, TC_GOLD);
}

static void FeelTick(void)          // every frame: flecks, the glint's time, the shudder
{
    Mg_ChipsTick();
    if (sGlX >= 0 && --sGlT <= 0) {
        Mg_Sparkle(sGlX, sGlY, 0, TC_CLEAR);
        sGlX = -1;
        if (sGlRedraw)
            sGlRedraw();
    }
    if (sShud) {
        sShud--;
        sJx = sShud ? ((sShud & 2) ? 1 : -1) : 0;
        HideDraw();
    }
}

static void FeelBegin(void (*redraw)(void))
{
    sShud = sJx = 0;
    sGlX = -1;
    sGlRedraw = redraw;
    Mg_ChipsReset(40, 255, 176);
}

static void TimeOpen(void)
{
    SubGfx_GaugeOpen(G_TIME, BAR_WOOD_H64, TIME_X, TIME_Y);
}

static void MeterOpen(void)
{
    int bfx, bfy, wx, wy, ww, wh;
    SubGfx_GaugeBox(BAR_POWER_WOOD, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(G_LEFT, BAR_POWER_WOOD, METER_X - bfx, METER_Y - bfy);
}

static void Counter(const char *label, int n, int of, u8 color)    // "Stitches 3/8" under the meter
{
    char b[24];
    snprintf(b, sizeof b, "%d/%d", n, of);
    Text_FillRect(8, 157, 73, 12, TC_CLEAR);        // one line, under the strip's gold edge: it cut the label
    Text_Draw(Text_Draw(8, 157, label, TC_MUTED) + 4, 157, b, color);
}

// ================================================================== cut

#define CUT_NP 96                   // points around the pattern
enum { CUV_PANEL, CUV_CURVES, CUV_POINTS };
static s16 sPx[CUT_NP], sPy[CUT_NP];
static u8 sVis[CUT_NP];
static int sVisN, sSamples, sGood, sPrevX, sPrevY, sCutTime, sCutLeft;
static bool sHasPrev;
static int sKnA, sCutDone, sCutScore;
static int sCutTol2;                // the neat distance from the chalk line, squared (the Cutting specialty)
#define CUT_DONE_T 30
static const s8 kCutGlint[4][2] = { { -46, -40 }, { 46, -36 }, { 44, 40 }, { -44, 38 } };   // the hide's corners, off the pattern

static void CutShape(void)
{
    for (int i = 0; i < CUT_NP; i++) {
        float th = (float)i * 6.2831853f / CUT_NP, c = cosf(th), s = sinf(th), x, y;
        if (gMgVariant == CUV_CURVES) {                 // a lobed glove-back shape
            float r = 22.0f + 5.5f * sinf(3.0f * th + 0.5f);
            x = r * c * 1.3f;
            y = r * s;
        } else if (gMgVariant == CUV_POINTS) {          // a star of eight points
            float t = th * 8.0f / 6.2831853f;
            t -= (float)(int)t;
            float tri = t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f;
            float r = 21.0f + 8.0f * tri;
            x = r * c * 1.2f;
            y = r * s;
        } else {                                        // a pouch panel: a rounded rectangle
            float ac = fabsf(c), as = fabsf(s);
            float r = 1.0f / powf(powf(ac / 33.0f, 4.0f) + powf(as / 27.0f, 4.0f), 0.25f);
            x = r * c;
            y = r * s;
        }
        sPx[i] = (s16)(HX + (int)(x + (x < 0 ? -0.5f : 0.5f)));
        sPy[i] = (s16)(HY + (int)(y + (y < 0 ? -0.5f : 0.5f)));
    }
}

static void CutGuide(void)
{
    for (int i = 0; i < CUT_NP; i++)
        if (!sVis[i] && i % 3 != 2)
            Text_FillRect(sPx[i], sPy[i], 1, 1, TC_WHITE);    // the chalk line, dashed
}

static void CutBegin(void)
{
    sT = 0;
    memset(sPull, 0, sizeof sPull);
    memset(sVis, 0, sizeof sVis);
    sVisN = sSamples = sGood = 0;
    sHasPrev = false;
    sHov = 12;
    sCutTime = sCutLeft = 660 - gMgDifficulty * 50 - (gMgVariant != CUV_PANEL ? 0 : 60);
    InkLight();
    HideDraw();
    CutShape();
    CutGuide();
    MeterOpen();
    TimeOpen();
    Counter("Cut", 0, 100, TC_WHITE);
    sKnA = sCutDone = 0;
    // (feel pass) within 6 px at d1 down to 4 at d5 (it was 4 at every level; the star's tips are 8 deep);
    // the tool's Cutting specialty (life.h LifeWork) widens it: +25% = 7.5 px at d1
    int tol10 = (6 - gMgDifficulty / 2) * clamp_s32(Life_ToolWork(LIFE_TAILORING, LW_CUT), 100, 100 + LW_MAX_PCT) / 10;
    sCutTol2 = tol10 * tol10 / 100;
    FeelBegin(NULL);
    ToolLean(UISPR_CUTTER, HX + 52, HY + 40, 0);
}

static void CutSample(int x, int y)
{
    int best = 1 << 30;
    for (int i = 0; i < CUT_NP; i++) {
        int dx = x - sPx[i], dy = y - sPy[i], d = dx * dx + dy * dy;
        if (d < best)
            best = d;
        if (d <= 49 && !sVis[i]) {                      // within 7 px: that bit of the outline is cut
            sVis[i] = 1;
            sVisN++;
        }
    }
    sSamples++;
    sGood += best <= sCutTol2;                          // close to the line: neat (CutBegin)
}

static int CutScore(void)
{
    int cov = sVisN * 100 / CUT_NP;
    int acc = sSamples ? sGood * 100 / sSamples : 0;
    return cov * (40 + 60 * acc / 100) / 100;
}

static int CutUpdate(const UiTouch *t)
{
    sT++;
    FeelTick();
    if (sCutDone) {                                 // cut out: the piece lifts free, glints round the hide
        int f = CUT_DONE_T - sCutDone;
        int pop = f < 4 ? f : f < 10 ? 4 - (f - 4) * 2 / 3 : 0;
        if (sPull[0] != pop) {
            for (int q = 0; q < 4; q++)
                sPull[q] = (s8)pop;
            HideDraw();
        }
        if (f % 7 == 0 && f / 7 < 4)
            Glint(HX + kCutGlint[f / 7][0], HY + kCutGlint[f / 7][1], 6);
        if (--sCutDone == 0)
            return sCutScore;
        return -1;
    }
    bool held = t->held && t->y >= MG_AREA_Y && t->x >= 40;
    if (held) {
        int x = t->x, y = t->y;
        if (sHasPrev) {
            int dx = x - sPrevX, dy = y - sPrevY;
            int n = (abs_s32(dx) > abs_s32(dy) ? abs_s32(dx) : abs_s32(dy)) / 2;
            int g0 = sGood, s0 = sSamples;
            for (int k = 1; k <= n; k++)
                CutSample(sPrevX + dx * k / n, sPrevY + dy * k / n);
            if (n > 0) {
                bool neat = (sGood - g0) * 2 >= (sSamples - s0);
                Text_Line(sPrevX, sPrevY, x, y, neat ? TC_CHIP_EDGE : TC_RED);
                if ((sT & 7) == 0)
                    Sfx_Mg(MGS_SNIP);
                if (neat && (sT & 3) == 0)
                    Mg_Chips(x, y, 1, true, kShave);    // a curl of hide off the blade
                if (!neat) {                            // off the line: a gash, the hide shudders
                    if (!sShud && (sT & 15) == 0)
                        Sfx_Mg(MGS_DULL);
                    sShud = 6;
                    if ((sT & 3) == 0)
                        Mg_Chips(x, y, 1, true, kGash);
                }
            }
            int want = clamp_s32(dx * 6, -26, 26);      // the knife leans into the stroke
            sKnA += (want - sKnA) / 3;
        } else
            CutSample(x, y);
        if (!sHasPrev || abs_s32(x - sPrevX) >= 2 || abs_s32(y - sPrevY) >= 2) {
            sPrevX = x;                                 // (a slow stroke, 1 px a frame, was never cut)
            sPrevY = y;
        }
        sHasPrev = true;
        ToolLean(UISPR_CUTTER, x, y, sKnA);
    } else {
        sHasPrev = false;
        if (sKnA) {
            sKnA = sKnA * 3 / 4;
            ToolLean(UISPR_CUTTER, sPrevX, sPrevY, sKnA);
        }
    }
    if ((sT & 3) == 0) {
        SubGfx_GaugeFill(G_LEFT, sVisN * 1000 / CUT_NP, sVisN >= CUT_NP - 2 ? BTONE_GREEN : BTONE_GOLD);
        SubGfx_GaugeFill(G_TIME, sCutLeft * 1000 / sCutTime, BTONE_ORANGE);
        int acc = sSamples ? sGood * 100 / sSamples : 100;
        char b[16];
        snprintf(b, sizeof b, "%d%%", acc);
        Text_FillRect(8, 157, 73, 12, TC_CLEAR);
        Text_Draw(Text_Draw(8, 157, "Neat", TC_MUTED) + 4, 157, b, acc >= 90 ? TC_GOLD : acc >= 60 ? TC_WHITE : TC_RED);
    }
    if (sVisN >= CUT_NP - 2) {
        Sfx_Mg(MGS_SNIP);
        sCutScore = CutScore();
        sCutDone = CUT_DONE_T;
        sShud = sJx = 0;
        return -1;
    }
    if (--sCutLeft <= 0) {
        gMgNote = "The pattern wasn't finished.";
        return CutScore();
    }
    return -1;
}

// the D-pad moves the knife, from the pattern's right side or where it last cut
static void CutKeys(UiTouch *v, u16 held, u16 down)
{
    (void)down;
    static int kx, ky;                                  // 1/16 px
    int dx = (held & KEY_RIGHT ? 1 : 0) - (held & KEY_LEFT ? 1 : 0), dy = (held & KEY_DOWN ? 1 : 0) - (held & KEY_UP ? 1 : 0);
    if (!sSamples) {
        kx = sPx[0] << 4;
        ky = sPy[0] << 4;
    } else if (abs_s32((kx >> 4) - sPrevX) > 3 || abs_s32((ky >> 4) - sPrevY) > 3) {   // the stylus moved it on
        kx = sPrevX << 4;
        ky = sPrevY << 4;
    }
    int sp = dx && dy ? 14 : 20;
    kx = clamp_s32(kx + dx * sp, 44 << 4, 250 << 4);
    ky = clamp_s32(ky + dy * sp, (MG_AREA_Y + 2) << 4, 174 << 4);
    v->held = dx || dy;
    v->x = kx >> 4;
    v->y = ky >> 4;
}

static const char *const kCutV[] = { "", "Curves", "Points" };
static const char *const kCutH[] = { "", "The pattern curves in and out.", "The pattern is a star: turn sharply at every point." };
const MgGame gMgCut = { "Cut", "Trace the chalk line around the pattern with the knife (or the D-pad). Cover the whole outline before time runs out, and stay on the line for a neat cut!", CutBegin, CutUpdate, 3, kCutV, kCutH, CutKeys };

// ================================================================== sew

#define SEW_MAX 10
#define SEW_R0 20                   // the ring starts this wide...
#define SEW_HIT 3                   // ... and lands on the hole at this radius
enum { SWV_PLAIN, SWV_QUICK, SWV_CURVED };
static s16 sHx[SEW_MAX], sHy[SEW_MAX];
static s8 sHoleScore[SEW_MAX];      // -1 not sewn yet
static int sHoles, sCur, sRingT, sRingLen, sGap, sDip, sRingR;
static int sTug, sSewDone;
#define SEW_DONE_T 28

static u8 StitchColor(int s)
{
    return s >= 100 ? TC_GOLD : s >= 75 ? TC_WHITE : s > 0 ? TC_MUTED : TC_RED;
}

static void SewSeam(void)            // the seam the stitches close: two panels meeting along the middle
{
    if (gMgVariant == SWV_CURVED)
        for (int x = HX - 38; x <= HX + 36; x += 2)
            Text_FillRect(x, HY + 18 - (x - HX) * (x - HX) / 70, 2, 1, TC_MUTED);
    else
        Text_FillRect(HX - 38, HY, 76, 1, TC_MUTED);
}

static void SewRedraw(void)
{
    SewSeam();
    Text_Line(sHx[0] - 8, sHy[0], sHx[0] - 3, sHy[0], TC_CHIP_EDGE);    // the seam's start: the thread's tail
    for (int i = 0; i < sHoles; i++) {
        if (i > 0 && sHoleScore[i] >= 0) {
            u8 c = StitchColor(sHoleScore[i]);
            if (sHoleScore[i] == 0)                     // a missed hole: the thread wanders off it
                Text_Line(sHx[i - 1], sHy[i - 1], sHx[i] + 3, sHy[i] + 4, c);
            else {
                Text_Line(sHx[i - 1], sHy[i - 1], sHx[i], sHy[i], c);
                Text_Line(sHx[i - 1], sHy[i - 1] + 1, sHx[i], sHy[i] + 1, c);
            }
        }
        Text_FillRect(sHx[i] - 1, sHy[i] - 1, 2, 2, TC_CHIP_EDGE);    // the awl hole
    }
}

static void SewRing(int r)
{
    if (sRingR > 0)
        Text_Ring(sHx[sCur], sHy[sCur], sRingR, TC_CLEAR);
    sRingR = r;
    if (r > 0)
        Text_Ring(sHx[sCur], sHy[sCur], r, r <= SEW_HIT + 3 ? TC_GOLD : TC_WHITE);
}

static void SewBegin(void)
{
    sT = 0;
    memset(sPull, 0, sizeof sPull);
    sHoles = gMgVariant == SWV_QUICK ? 10 : 8;
    int span = 70;                                  // (84 put the end holes off the cloth)
    for (int i = 0; i < sHoles; i++) {
        int dx = -span / 2 + i * span / (sHoles - 1);
        sHx[i] = (s16)(HX + dx);
        if (gMgVariant == SWV_CURVED)
            sHy[i] = (s16)(HY + 18 - dx * dx / 70 + (i & 1 ? 5 : -5));
        else
            sHy[i] = (s16)(HY + (i & 1 ? 6 : -6));     // a zigzag saddle stitch across the seam
        sHoleScore[i] = -1;
    }
    sHoleScore[0] = 100;                                // the knot: the thread starts in the first hole
    sCur = 1;
    sRingLen = (gMgVariant == SWV_QUICK ? 34 : 46) - gMgDifficulty * 3;
    // the tool's Sewing specialty (life.h LifeWork): the rings close slower
    sRingLen = sRingLen * clamp_s32(Life_ToolWork(LIFE_TAILORING, LW_SEW), 100, 100 + LW_MAX_PCT) / 100;
    sRingT = 0;
    sRingR = 0;
    sGap = 20;
    sDip = 0;
    sHov = 12;
    InkLight();
    HideDraw();
    SewRedraw();
    MeterOpen();
    Counter("Stitches", 0, sHoles - 1, TC_WHITE);
    ToolDraw(UISPR_NEEDLE, sHx[0], sHy[0], true);
    sTug = sSewDone = 0;
    FeelBegin(SewRedraw);
}

static void SewScore(int s)
{
    sHoleScore[sCur] = (s8)s;
    SewRing(0);
    Sfx_Mg(s > 0 ? MGS_STITCH : MGS_MISS);
    if (s >= 100) {
        Mg_Flash("Perfect stitch", TC_GOLD);
        Glint(sHx[sCur], sHy[sCur] - 11, 10);
    }
    if (s >= 75)
        sTug = 8;                                       // the thread pulls the seam tight
    if (s == 0) {
        Mg_Chips(sHx[sCur], sHy[sCur], 3, true, kGash);
        sShud = 6;
    }
    sCur++;
    sGap = 10;
    sRingT = 0;
    sDip = s > 0 ? 6 : 0;
    SewRedraw();
    int done = sCur - 1;
    SubGfx_GaugeFill(G_LEFT, done * 1000 / (sHoles - 1), BTONE_GOLD);
    Counter("Stitches", done, sHoles - 1, TC_WHITE);
}

static int SewUpdate(const UiTouch *t)
{
    sT++;
    FeelTick();
    if (sTug) {                                     // the quarters draw in a pixel and settle
        sTug--;
        int in = sTug > 4 ? -1 : 0;
        if (sPull[0] != in) {
            for (int q = 0; q < 4; q++)
                sPull[q] = (s8)in;
            HideDraw();
        }
    }
    if (sCur >= sHoles) {
        if (!sSewDone)
            sSewDone = SEW_DONE_T;
        int f = SEW_DONE_T - sSewDone;                  // done: a glint runs along the seam
        int k = 1 + f * (sHoles - 1) / SEW_DONE_T;
        if (f % 4 == 0 && k < sHoles)
            Glint(sHx[k], sHy[k] - 11, 4);
        if (--sSewDone > 0)
            return -1;
        int sum = 0;
        for (int i = 1; i < sHoles; i++)
            sum += sHoleScore[i];
        return sum / (sHoles - 1);
    }
    int px = sHx[sCur - 1], py = sHy[sCur - 1];         // the needle waits in the last hole, dips on a stitch
    if (sDip > 0)
        sDip--;
    ToolDraw(UISPR_NEEDLE, px - (sDip > 3 ? 2 : 0), py + (sDip > 3 ? 3 : 0), true);
    if (sGap > 0) {
        sGap--;
        return -1;
    }
    sRingT++;
    int r = SEW_R0 - (SEW_R0 - SEW_HIT) * sRingT / sRingLen;   // lands on SEW_HIT at sRingLen, closes after
    if (r < 0) {
        SewScore(0);
        return -1;
    }
    if (r != sRingR) {
        SewRing(r);
        SewRedraw();
    }
    if (t->down && t->y >= MG_AREA_Y) {
        int dx = t->x - sHx[sCur], dy = t->y - sHy[sCur];
        if (dx * dx + dy * dy <= 16 * 16) {
            int off = abs_s32(r - SEW_HIT);
            SewScore(off <= 1 ? 100 : off <= 3 ? 75 : off <= 6 ? 45 : 15);
        }
    }
    return -1;
}

static void SewKeys(UiTouch *v, u16 held, u16 down)     // A taps the hole the ring closes on
{
    (void)held;
    v->down = (down & KEY_A) && sCur < sHoles;
    if (v->down) {
        v->x = sHx[sCur];
        v->y = sHy[sCur];
    }
}

static const char *const kSewV[] = { "", "Quick", "Curved seam" };
static const char *const kSewH[] = { "", "More stitches, and the rings close faster.", "The seam curves, so the holes rise and fall." };
const MgGame gMgSew = { "Sew", "A ring closes on each stitch hole along the seam. Tap the hole (or A) just as the ring lands on it. Gold thread means a perfect stitch!", SewBegin, SewUpdate, 3, kSewV, kSewH, SewKeys };

// ================================================================== stretch

#define ST_TEAR 16                  // px of pull that tears the tab (tension 1000)
// (feel pass) the tear took 16 px of stylus, so tension had 17 steps and a d5 band was 2 px wide (thin hide:
// 1 px), and the lift's own 1-2 px drift decided the stitch. The stylus now pulls 36 px to the tear (the hide is still
// drawn on the 16 px scale), and a let-go is judged on the tension 3 frames before the lift
#define ST_PULL 36
#define ST_VIS 10                   // the hide is drawn stretched 2/3 of the pull, no further (it stays in its frame)
#define FR_X0 (HX - 76)             // the stretching frame
#define FR_X1 (HX + 76)
#define FR_Y0 (HY - 58)
#define FR_Y1 (HY + 60)
enum { SRV_PLAIN, SRV_THIN, SRV_STIFF };
static int sTenHist[4];             // the held tab's tension, the last 4 frames (by sT & 3)
static u8 sLaced[4];                // 0 loose, 1 laced, 2 torn
static int sTension[4], sBandLo[4], sBandHi[4], sGrab, sGrabX, sGrabY, sLaceScore[4], sStrTime, sStrLeft, sCordX[4], sCordY[4];
static int sSnap[4], sStrDone, sStrScore;      // a laced corner springs back past its rest and settles
#define STR_DONE_T 28

static int HookX(int q) { return QSx(q) < 0 ? FR_X0 + 5 : FR_X1 - 6; }
static int HookY(int q) { return QSy(q) < 0 ? FR_Y0 + 5 : FR_Y1 - 6; }

static void FrameDraw(void)
{
    Text_FillRect(FR_X0, FR_Y0, FR_X1 - FR_X0, 4, TC_LEGEND);
    Text_FillRect(FR_X0, FR_Y1 - 4, FR_X1 - FR_X0, 4, TC_LEGEND);
    Text_FillRect(FR_X0, FR_Y0, 4, FR_Y1 - FR_Y0, TC_LEGEND);
    Text_FillRect(FR_X1 - 4, FR_Y0, 4, FR_Y1 - FR_Y0, TC_LEGEND);
    Text_FillRect(FR_X0, FR_Y0, FR_X1 - FR_X0, 1, TC_CHIP_EDGE);
    Text_FillRect(FR_X0, FR_Y1 - 1, FR_X1 - FR_X0, 1, TC_CHIP_EDGE);
    Text_FillRect(FR_X0, FR_Y0, 1, FR_Y1 - FR_Y0, TC_CHIP_EDGE);
    Text_FillRect(FR_X1 - 1, FR_Y0, 1, FR_Y1 - FR_Y0, TC_CHIP_EDGE);
    for (int q = 0; q < 4; q++)                         // the hooks: gold pegs in the frame's corners
        Text_FillRect(HookX(q) - 1, HookY(q) - 1, 3, 3, TC_GOLD);
}

static int sKeyQ = -1;              // the corner the buttons work (StretchKeys), -1 = not used
static void MarkDraw(int q, u8 c)   // a box round its hook
{
    int x = HookX(q) - 4, y = HookY(q) - 4;
    Text_FillRect(x, y, 9, 1, c);
    Text_FillRect(x, y + 8, 9, 1, c);
    Text_FillRect(x, y, 1, 9, c);
    Text_FillRect(x + 8, y, 1, 9, c);
}

static void CordDraw(int q)
{
    if (sCordX[q] >= 0) {
        Text_Line(sCordX[q], sCordY[q], HookX(q), HookY(q), TC_CLEAR);
        Text_Line(sCordX[q] + 1, sCordY[q], HookX(q) + 1, HookY(q), TC_CLEAR);
    }
    int x = HoleX(q), y = HoleY(q);
    u8 c = sLaced[q] == 1 ? (sLaceScore[q] >= 90 ? TC_GOLD : TC_WHITE) : sLaced[q] == 2 ? TC_RED : TC_MUTED;
    Text_Line(x, y, HookX(q), HookY(q), c);
    if (sLaced[q] == 1)
        Text_Line(x + 1, y, HookX(q) + 1, HookY(q), c);
    sCordX[q] = x;
    sCordY[q] = y;
    FrameDraw();
    if (sKeyQ >= 0)
        MarkDraw(sKeyQ, TC_WHITE);
}

static void StretchRedraw(void)
{
    FrameDraw();
    for (int q = 0; q < 4; q++)
        CordDraw(q);
}

static void StretchBand(int q)
{
    SubGfx_GaugeSide(G_LEFT, 0, sBandLo[q], sBandHi[q], BTONE_GREEN);
    SubGfx_GaugeSide(G_LEFT, 1, 880, 1000, BTONE_RED);
}

static void StretchBegin(void)
{
    sT = 0;
    memset(sPull, 0, sizeof sPull);
    memset(sLaced, 0, sizeof sLaced);
    memset(sTension, 0, sizeof sTension);
    memset(sLaceScore, 0, sizeof sLaceScore);
    sGrab = sKeyQ = -1;
    for (int q = 0; q < 4; q++) {
        int c = gMgVariant == SRV_STIFF ? 420 + (int)Rng_Range(360) : 640;
        int hw = (gMgVariant == SRV_THIN ? 60 : 100) - gMgDifficulty * 6;
        hw = hw * Life_ToolKnob(LIFE_TAILORING, LTK_ZONE) / 100;     // the shears' wider band
        hw = hw * clamp_s32(Life_ToolWork(LIFE_TAILORING, LW_STRETCH), 100, 100 + LW_MAX_PCT) / 100;   // Stretching
        if (c + hw > 860)
            hw = 860 - c;
        sBandLo[q] = c - hw;
        sBandHi[q] = c + hw;
        sCordX[q] = -1;
    }
    sStrTime = sStrLeft = 900 - gMgDifficulty * 60;
    sHov = 18;
    InkLight();
    HideDraw();
    FrameDraw();
    for (int q = 0; q < 4; q++)
        CordDraw(q);
    MeterOpen();
    StretchBand(0);
    TimeOpen();
    Counter("Laced", 0, 4, TC_WHITE);
    memset(sSnap, 0, sizeof sSnap);
    sStrDone = 0;
    FeelBegin(StretchRedraw);
}

static void StretchSet(int q, int pull)
{
    int vis = pull * 2 / 3;
    if (vis > ST_VIS)
        vis = ST_VIS + ((sT >> 1) & 1);                 // past what the hide can show: it trembles
    if (vis != sPull[q]) {
        sPull[q] = (s8)vis;
        HideDraw();
        for (int k = 0; k < 4; k++)                     // every hole may have moved with its side
            CordDraw(k);
    }
}

static int StretchDone(void)
{
    int n = 0, sum = 0;
    for (int q = 0; q < 4; q++) {
        n += sLaced[q] != 0;
        sum += sLaceScore[q];
    }
    return n == 4 ? sum / 4 : -1;
}

static int StretchUpdate(const UiTouch *t)
{
    sT++;
    FeelTick();
    for (int q = 0; q < 4; q++)                     // a laced corner: past its rest and back, settling
        if (sSnap[q]) {
            sSnap[q]--;
            static const s8 kSpring[10] = { 0, 1, 0, -1, -1, 1, 2, 3, 4, 5 };
            int base = sLaced[q] == 1 ? 6 : 0;
            StretchSet(q, clamp_s32(base + kSpring[sSnap[q] < 10 ? sSnap[q] : 9], 0, ST_TEAR));
        }
    if (sStrDone) {                                 // all laced: a glint at each hook in turn
        int f = STR_DONE_T - sStrDone;
        if (f % 7 == 0 && f / 7 < 4)
            Glint(HookX(f / 7), HookY(f / 7), 6);
        if (--sStrDone == 0)
            return sStrScore;
        return -1;
    }
    if (t->down && t->y >= MG_AREA_Y && sGrab < 0) {
        int best = -1, bd = 18 * 18;
        for (int q = 0; q < 4; q++) {
            if (sLaced[q])
                continue;
            int dx = t->x - HoleX(q), dy = t->y - HoleY(q), d = dx * dx + dy * dy;
            if (d < bd) { bd = d; best = q; }
        }
        if (best >= 0) {
            sGrab = best;
            memset(sTenHist, 0, sizeof sTenHist);
            sGrabX = t->x;
            sGrabY = t->y;
            StretchBand(best);
            Sfx_Mg(MGS_GRAB);
        }
    }
    if (sGrab >= 0) {
        int q = sGrab;
        if (t->held) {
            int d = ((t->x - sGrabX) * QSx(q) + (t->y - sGrabY) * QSy(q)) * 181 >> 8;   // along the diagonal
            if (gMgVariant == SRV_STIFF)
                d = d * 3 / 4;                          // a stiff hide gives less for the same pull
            int pull = clamp_s32(d, 0, ST_PULL);
            sTension[q] = pull * 1000 / ST_PULL;
            sTenHist[sT & 3] = sTension[q];
            StretchSet(q, pull * ST_TEAR / ST_PULL);
            int pm = sTension[q];
            SubGfx_GaugeFill(G_LEFT, pm, pm >= 880 ? BTONE_RED : pm >= sBandLo[q] && pm <= sBandHi[q] ? BTONE_GREEN : BTONE_GOLD);
            if (pull >= ST_PULL) {                      // torn
                Sfx_Mg(MGS_SNAP);
                Mg_Flash("Torn!", TC_RED);
                Mg_Chips(HoleX(q), HoleY(q), 5, true, kGash);
                sShud = 10;
                sLaced[q] = 2;
                sLaceScore[q] = 0;
                sGrab = -1;
                StretchSet(q, 4);
                SubGfx_GaugeFill(G_LEFT, 0, BTONE_GOLD);
            } else if ((sT & 15) == 0 && pull > 2)
                Sfx_Mg(MGS_CREAK);
        } else {                                        // let go: laced if it's in the band, else it springs back
            int pm = sTenHist[(sT - 3) & 3];            // (the tension before the lift's drift)
            sTension[q] = pm;
            if (pm >= sBandLo[q] && pm <= sBandHi[q]) {
                int c = (sBandLo[q] + sBandHi[q]) / 2, hw = (sBandHi[q] - sBandLo[q]) / 2;
                sLaced[q] = 1;
                sLaceScore[q] = 100 - abs_s32(pm - c) * 30 / (hw ? hw : 1);
                if (sLaceScore[q] >= 90)
                    sLaceScore[q] = 100;
                Sfx_Mg(sLaceScore[q] >= 100 ? MGS_PERFECT : MGS_LOCK);
                sSnap[q] = 10;
                if (sLaceScore[q] >= 100)
                    Glint(HookX(q), HookY(q), 10);
            } else if (pm > sBandHi[q]) {
                sLaced[q] = 1;
                sLaceScore[q] = 50;
                Sfx_Mg(MGS_LOCK);
                Mg_Flash("Too tight", TC_RED);
            } else {
                Sfx_Mg(MGS_DULL);
                Mg_Flash("Slack", TC_WHITE);
                StretchSet(q, 0);
            }
            CordDraw(q);
            sGrab = -1;
            SubGfx_GaugeFill(G_LEFT, 0, BTONE_GOLD);
            int n = 0;
            for (int k = 0; k < 4; k++)
                n += sLaced[k] != 0;
            Counter("Laced", n, 4, TC_WHITE);
        }
    }
    if ((sT & 3) == 0)
        SubGfx_GaugeFill(G_TIME, sStrLeft * 1000 / sStrTime, BTONE_ORANGE);
    int s = StretchDone();
    if (s >= 0) {
        sStrScore = s;
        sStrDone = STR_DONE_T;
        return -1;
    }
    if (--sStrLeft <= 0) {
        gMgNote = "The hide was left slack.";
        int sum = 0;
        for (int q = 0; q < 4; q++)
            sum += sLaceScore[q];
        return sum / 4;
    }
    return -1;
}

// the D-pad picks a corner, A held pulls it steadily, let go laces it
static void StretchKeys(UiTouch *v, u16 held, u16 down)
{
    static int pull;                                    // 1/16 px along each axis
    if (sStrDone)
        return;
    if (sGrab < 0 && (down || sKeyQ >= 0)) {
        int q = sKeyQ < 0 ? 0 : sKeyQ;
        if (down & KEY_LEFT)  q &= ~1;
        if (down & KEY_RIGHT) q |= 1;
        if (down & KEY_UP)    q &= ~2;
        if (down & KEY_DOWN)  q |= 2;
        if (sLaced[q] && !(down & ~KEY_A))
            for (int k = 0; k < 4; k++)                 // that corner is done: the next loose one
                if (!sLaced[k]) {
                    q = k;
                    break;
                }
        if (q != sKeyQ) {
            if (sKeyQ >= 0)
                MarkDraw(sKeyQ, TC_CLEAR);
            sKeyQ = q;
            StretchBand(q);
            StretchRedraw();
        }
    }
    if (sKeyQ < 0)
        return;
    if ((down & KEY_A) && sGrab < 0 && !sLaced[sKeyQ]) {
        pull = 0;
        v->down = v->held = true;
        v->x = HoleX(sKeyQ);
        v->y = HoleY(sKeyQ);
    } else if ((held & KEY_A) && sGrab >= 0) {
        pull += 6;
        v->held = true;
        v->x = sGrabX + QSx(sGrab) * (pull >> 4);
        v->y = sGrabY + QSy(sGrab) * (pull >> 4);
    }
}

static const char *const kStretchV[] = { "", "Thin hide", "Stiff hide" };
static const char *const kStretchH[] = { "", "The green band is narrow: go gently.", "Each corner wants a different pull, and the hide gives less as you drag." };
const MgGame gMgStretch = { "Stretch", "Drag each corner of the hide toward its hook (or pick one with the D-pad and hold A) and let go in the green band. Pull too hard and it tears!", StretchBegin, StretchUpdate, 3, kStretchV, kStretchH, StretchKeys };
