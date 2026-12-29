// The Carnival's midway booths (plan 2.4: "the Carnival's dart toss and ring toss"), beside the Punch
// King in Oakhaven: a carnival ticket a play (eventgame.c EventGame_StartMidway), the reading 0-999 counts for the
// Carnival's game task like a punch does (festival.c Festival_GameReading), and pays tickets back (eventgame.c).
//
// Dart Toss: five balloons bob over the booth; the sight drifts over them. Tap (or A) to throw: the dart flies
//            to where the sight was. A balloon within reach pops, closer to its middle scores more. Three darts.
// Ring Toss: a row of five bottles, one marked. The needle runs back and forth under them; tap to throw the ring
//            where it points. Inside the gold marks rings the marked bottle. Three rings, the marks narrow each time.
// the props are catalog art (tools/midway_art.py): balloons, a kunai for the dart, a halo for the ring,
// glass bottles; hits pop a "+N" where they land, a ringer drops down the neck, a miss clatters onto the shelf.
#include <stdio.h>
#include <string.h>

#include "sfx.h"
#include "gen/mg_sfx.h"
#include "eventgame.h"
#include "fixed.h"
#include "minigame.h"
#include "subgfx.h"
#include "text.h"
#include "gen/assets.h"

int gMgMidwayReading;

// a "+N" that floats up from a hit for POP_T frames (text layer)
#define POP_T 30
static int sPopX, sPopY, sPopT, sPopN;
static u8 sPopC;

static void PopClear(void)
{
    if (sPopT > 0)                  // a glyph cell and its 1 px shadow: 11 rows left the digits' feet
        Text_FillRect(sPopX - 24, sPopY - 1 - (POP_T - sPopT) / 2, 48, FONT_CELL_H + 2, TC_CLEAR);
}

static void PopStart(int x, int y, int n, u8 c)
{
    PopClear();
    sPopX = x; sPopY = y; sPopN = n; sPopC = c; sPopT = POP_T;
}

static void PopStep(void)
{
    if (sPopT <= 0)
        return;
    PopClear();
    if (--sPopT <= 0)
        return;
    char b[12];
    snprintf(b, sizeof b, "+%d", sPopN);
    Text_DrawCentered(sPopX, sPopY - (POP_T - sPopT) / 2, b, sPopC);
}

#define TRIES 3
#define PER_TRY 333                 // a perfect throw; three make 999

// ------------------------------------------------------------------ Dart Toss

#define BALLOONS   5
#define OAM_BAL    MG_OAM_FIRST                 // 5 balloons
#define OAM_SIGHT  (MG_OAM_FIRST + 5)
#define OAM_DART   (MG_OAM_FIRST + 6)
#define OAM_POOF   (MG_OAM_FIRST + 7)
#define BAL_REACH  13                           // px from a balloon's middle that still pops it
#define BAL_CX     16                           // a balloon's middle in its 32x32 cell
#define BAL_CY     12
#define DART_TX    22                           // the kunai's point in its 32x32 cell

enum { DT_AIM, DT_FLY, DT_HIT, DT_DONE };
static u8 sPh, sTry, sPopped;
static u16 sT;
static int sAimX, sAimY, sDartY, sAnim, sTotal, sPoofX, sPoofY;

static int Tri(int t, int period)               // a triangle wave, -1000..1000
{
    int p = t % period;
    int h = period / 2;
    return p < h ? -1000 + 2000 * p / h : 1000 - 2000 * (p - h) / h;
}

static void BalloonPos(int i, int *x, int *y)   // top-left of its 32x32 cell
{
    *x = 20 + i * 44;
    *y = (i & 1 ? 104 : 76) + Tri(sT + i * 23, 90) * 4 / 1000;
}

static void SightPos(int *x, int *y)            // the sight's middle
{
    int sp = sTry;                              // each dart, a quicker sight
    *x = 128 + Tri(sT * (5 + sp), 600) * 96 / 1000;
    *y = 102 + Tri(sT * (3 + sp) + 77, 380) * 30 / 1000;
}

static void DrawBalloons(void)
{
    for (int i = 0; i < BALLOONS; i++) {
        int x, y;
        BalloonPos(i, &x, &y);
        static const u8 kKind[BALLOONS] = { UISPR_BALLOON_HEART, UISPR_BALLOON_BEAN, UISPR_BALLOON_TEDDY,
                                            UISPR_BALLOON_HEART, UISPR_BALLOON_BEAN };
        SubGfx_UiEx(OAM_BAL + i, kKind[i], x, y, 1, i == 3, !(sPopped & (1u << i)));
    }
}

static void DartsBegin(void)
{
    sPh = DT_AIM;
    sTry = sPopped = 0;
    sT = 0;
    sTotal = sAnim = 0;
    sPopT = 0;
    gMgMidwayReading = 0;
    DrawBalloons();
    SubGfx_UiEx(OAM_DART, UISPR_DART, 0, 0, 0, false, false);
    SubGfx_UiEx(OAM_POOF, UISPR_POOF, 0, 0, 0, false, false);
    SubGfx_UiFrame(UISPR_GLINT, 1);
    Mg_Flash("Dart 1 of 3", TC_WHITE);
}

static int DartsUpdate(const UiTouch *t)
{
    bool tap = (t->down && t->y >= MG_AREA_Y) || (gUiNav & KEY_A);
    char b[32];
    sT++;
    DrawBalloons();
    PopStep();
    int sx, sy;
    SightPos(&sx, &sy);
    switch (sPh) {
    case DT_AIM:
        SubGfx_UiEx(OAM_SIGHT, UISPR_GLINT, sx - GLINT_C, sy - GLINT_C, 0, false, true);
        if (tap) {
            sAimX = sx;
            sAimY = sy;
            sDartY = 196;
            sPh = DT_FLY;
            Sfx_Mg(MGS_CAST);
        }
        return -1;
    case DT_FLY:
        SubGfx_UiEx(OAM_SIGHT, UISPR_GLINT, sAimX - GLINT_C, sAimY - GLINT_C, 0, false, true);
        sDartY -= 12;
        if (sDartY <= sAimY) {
            sDartY = sAimY;
            int best = -1, bd = 999;
            for (int i = 0; i < BALLOONS; i++) {
                if (sPopped & (1u << i))
                    continue;
                int x, y;
                BalloonPos(i, &x, &y);
                int d = abs_s32(x + BAL_CX - sAimX) + abs_s32(y + BAL_CY - sAimY);
                if (d < bd) { bd = d; best = i; }
            }
            int pts = 0;
            if (best >= 0 && bd <= BAL_REACH) {
                pts = PER_TRY - bd * 13;
                sPopped |= (u8)(1u << best);
                BalloonPos(best, &sPoofX, &sPoofY);
                sPoofX += BAL_CX - 8;
                sPoofY += BAL_CY - 8;
                SubGfx_UiEx(OAM_POOF, UISPR_POOF, sPoofX, sPoofY, 0, false, true);
                Sfx_Mg(MGS_POP);
                if (bd <= 3)
                    Sfx_Mg(MGS_PERFECT);
                PopStart(sPoofX + 8, sPoofY - 6, pts, bd <= 3 ? TC_GOLD : TC_WHITE);
                Mg_Flash(bd <= 3 ? "Dead centre!" : "Pop!", bd <= 3 ? TC_GOLD : TC_WHITE);
            } else {
                Sfx_Mg(MGS_MISS);
                Mg_Flash("Missed", TC_RED);
            }
            sTotal += pts;
            sPh = DT_HIT;
            sAnim = 0;
        }
        SubGfx_UiEx(OAM_DART, UISPR_DART, sAimX - DART_TX, sDartY, 0, false, true);
        return -1;
    case DT_HIT:
        if (++sAnim == 14)
            SubGfx_UiEx(OAM_POOF, UISPR_POOF, 0, 0, 0, false, false);
        if (sAnim < 36)
            return -1;
        SubGfx_UiEx(OAM_DART, UISPR_DART, 0, 0, 0, false, false);
        if (++sTry < TRIES) {
            sPh = DT_AIM;
            snprintf(b, sizeof b, "Dart %d of %d", sTry + 1, TRIES);
            Mg_Flash(b, TC_WHITE);
            return -1;
        }
        sPh = DT_DONE;
        sAnim = 0;
        PopClear();
        sPopT = 0;
        SubGfx_UiEx(OAM_SIGHT, UISPR_GLINT, 0, 0, 0, false, false);
        snprintf(b, sizeof b, "%d points", sTotal);
        Mg_Flash(b, sTotal >= 600 ? TC_GOLD : TC_WHITE);
        return -1;
    default:
        if (++sAnim < 40)
            return -1;
        gMgMidwayReading = sTotal > 999 ? 999 : sTotal;
        return gMgMidwayReading / 10 > 0 ? gMgMidwayReading / 10 : 1;
    }
}

const MgGame gMgDarts = { "Dart Toss", NULL, DartsBegin, DartsUpdate, 0, NULL, NULL };

// ------------------------------------------------------------------ Ring Toss

#define BOTTLES    5
#define OAM_BOT    MG_OAM_FIRST                 // 5 bottles (32x32)
#define OAM_MARK   (MG_OAM_FIRST + 5)
#define OAM_RING   (MG_OAM_FIRST + 6)
#define BOT_X(i)   (12 + (i) * 48)              // a bottle's left edge
#define BOT_Y      96
#define NECK_DX    8                            // the bottle's neck in its 32x32 cell (the cork, top left)
#define NECK_DY    11                           // where a ringer settles
#define SHELF_Y    (BOT_Y + 32)
#define RING_CX    16                           // the ring's middle in its 32x16 cell
#define RING_CY    8
#define RT_Y       160                          // the throw strip (bar kit pour_wood)
#define G_THROW    0

enum { RT_AIM, RT_FLY, RT_LAND, RT_DONE };
static int sTarget, sNeedle, sNDir, sNSpeed, sLo, sHi, sPos, sRingT, sRingX, sRingY, sRingVy, sRingVx;
static bool sRinger;

static int BottleMille(int i)                   // where on the strip (per mille) bottle i's neck is
{
    return (BOT_X(i) + NECK_DX - 12) * 1000 / 232;
}

static void RingSetup(void)
{
    int prev = sTarget;
    do
        sTarget = (int)Rng_Range(BOTTLES);
    while (sTry && sTarget == prev);
    // wider and slower: the ringer window was 6.1 / 3.8 / 2.3 frames (15-23 per mille a frame inside
    // marks 92 / 72 / 52 wide), the last ring about 38 ms, luck more than aim; now 8.0 / 5.3 / 3.6 frames, under the
    // Dart Toss sight's ~8 / 6.8 / 5.8 frames across a balloon (docs/DEVLOG.md "melonDS verification 3")
    int c = BottleMille(sTarget), half = 48 - sTry * 8;      // the marks narrow each ring
    sLo = c - half;
    sHi = c + half;
    SubGfx_GaugeSeg(G_THROW, 0, sLo, sHi, BTONE_ZGOLD);
    SubGfx_GaugeMarks(G_THROW, sLo, sHi);
    sNeedle = 0;
    sNDir = 1;
    sNSpeed = 10 + sTry * 3 + 2 * gMgDifficulty;            // 12 / 15 / 18 at the midway's difficulty 1
    SubGfx_UiEx(OAM_MARK, UISPR_GLINT, BOT_X(sTarget) + NECK_DX - GLINT_C, BOT_Y - 6 - GLINT_C, 0, false, true);
    SubGfx_UiEx(OAM_RING, UISPR_RING, 0, 0, 0, false, false);
    for (int i = 0; i < BOTTLES; i++)
        SubGfx_UiEx(OAM_BOT + i, UISPR_BOTTLE, BOT_X(i), BOT_Y, 1, false, true);
}

static void RingsBegin(void)
{
    sPh = RT_AIM;
    sTry = 0;
    sT = 0;
    sTotal = sAnim = 0;
    sTarget = -1;
    sPopT = 0;
    gMgMidwayReading = 0;
    Text_FillRect(4, SHELF_Y, 248, 4, TC_CHIP_EDGE);       // the shelf
    int bfx, bfy, wx, wy, ww, wh;
    SubGfx_GaugeBox(BAR_POUR_WOOD, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(G_THROW, BAR_POUR_WOOD, 20 - wx, RT_Y - wy);
    SubGfx_UiFrame(UISPR_GLINT, 2);
    RingSetup();
    Mg_Flash("Ring 1 of 3", TC_WHITE);
}

static int RingsUpdate(const UiTouch *t)
{
    bool tap = (t->down && t->y >= MG_AREA_Y) || (gUiNav & KEY_A);
    char b[32];
    sT++;
    PopStep();
    if ((sT & 7) == 0)
        SubGfx_UiFrame(UISPR_GLINT, 1 + ((sT >> 3) & 1));
    switch (sPh) {
    case RT_AIM:
        sNeedle += sNDir * sNSpeed;
        if (sNeedle >= 1000) { sNeedle = 1000; sNDir = -1; }
        if (sNeedle <= 0) { sNeedle = 0; sNDir = 1; }
        SubGfx_GaugeNeedle(G_THROW, sNeedle);
        if (tap) {
            sPos = sNeedle;
            sPh = RT_FLY;
            sRingT = 0;
            Sfx_Mg(MGS_CAST);
        }
        return -1;
    case RT_FLY: {                              // an arc from the thrower to the bottle row
        sRingT++;
        int tx = 12 + sPos * 232 / 1000, ty = BOT_Y - 4;
        sRingX = 124 + (tx - 124) * sRingT / 24;
        sRingY = 190 + (ty - 190) * sRingT / 24 - sRingT * (24 - sRingT) / 4;
        SubGfx_UiEx(OAM_RING, UISPR_RING, sRingX - RING_CX, sRingY - RING_CY, 0, false, true);
        if (sRingT < 24)
            return -1;
        int c = (sLo + sHi) / 2, d = abs_s32(sPos - c), pts = 0;
        sRinger = sPos >= sLo && sPos <= sHi;
        if (sRinger) {
            bool dead = d * 4 <= sHi - sLo;
            pts = PER_TRY - d * 135 / (sHi - c > 0 ? sHi - c : 1);     // the middle 333, the marks about 200
            Sfx_Mg(dead ? MGS_PERFECT : MGS_GOOD);
            Mg_Flash(dead ? "Ringer!" : "On the neck", dead ? TC_GOLD : TC_WHITE);
            PopStart(BOT_X(sTarget) + NECK_DX + 4, BOT_Y - 16, pts, dead ? TC_GOLD : TC_WHITE);
            sRingX = BOT_X(sTarget) + NECK_DX;      // it drops down the neck
        } else {
            Sfx_Mg(MGS_DULL);
            Mg_Flash("It bounced off", TC_RED);
            sRingVx = sRingX < 128 ? -2 : 2;        // it glances off and clatters onto the shelf
            sRingVy = -3;
        }
        sTotal += pts;
        sPh = RT_LAND;
        sAnim = 0;
        return -1;
    }
    case RT_LAND:
        if (sRinger) {
            int to = BOT_Y + NECK_DY;
            if (sRingY < to)
                sRingY += 2;
            int wob = sAnim < 12 ? ((sAnim >> 1) & 1 ? 1 : -1) : 0;      // the bottle rocks as it lands
            SubGfx_UiEx(OAM_BOT + sTarget, UISPR_BOTTLE, BOT_X(sTarget) + wob, BOT_Y, 1, false, true);
        } else if (sRingY < SHELF_Y - RING_CY / 2 || sRingVy < 0) {
            sRingX += sRingVx;
            sRingY += sRingVy;
            sRingVy++;
            if (sRingY >= SHELF_Y - RING_CY / 2 && sRingVy > 0) {
                sRingY = SHELF_Y - RING_CY / 2;
                if (sRingVy > 3) {
                    sRingVy = -sRingVy / 2;       // one small bounce
                    Sfx_Mg(MGS_DULL);
                } else
                    sRingVy = 0;
            }
            if (sRingX < 8) sRingX = 8;
            if (sRingX > 248) sRingX = 248;
        }
        SubGfx_UiEx(OAM_RING, UISPR_RING, sRingX - RING_CX, sRingY - RING_CY, 0, false, true);
        if (++sAnim < 40)
            return -1;
        if (++sTry < TRIES) {
            sPh = RT_AIM;
            RingSetup();
            snprintf(b, sizeof b, "Ring %d of %d", sTry + 1, TRIES);
            Mg_Flash(b, TC_WHITE);
            return -1;
        }
        sPh = RT_DONE;
        sAnim = 0;
        PopClear();
        sPopT = 0;
        SubGfx_UiEx(OAM_MARK, UISPR_GLINT, 0, 0, 0, false, false);
        snprintf(b, sizeof b, "%d points", sTotal);
        Mg_Flash(b, sTotal >= 600 ? TC_GOLD : TC_WHITE);
        return -1;
    default:
        if (++sAnim < 40)
            return -1;
        gMgMidwayReading = sTotal > 999 ? 999 : sTotal;
        return gMgMidwayReading / 10 > 0 ? gMgMidwayReading / 10 : 1;
    }
}

const MgGame gMgRings = { "Ring Toss", NULL, RingsBegin, RingsUpdate, 0, NULL, NULL };
