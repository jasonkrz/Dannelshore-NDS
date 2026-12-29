// Jewelcrafting's "Facet" (the
// fishing reel's feel: one prop that answers the stylus every frame).
//
// A gem turns on the lap under a grinding wheel. Hold the stylus down to lower the wheel onto the gem: the facet
// passing under it is ground. Grinding the marked (pulsing) facet cuts it, and the wheel's drag slows the gem, so a
// steady hold keeps the facet under it longer; grinding any other facet scratches the stone. The lap's speed drifts
// and now and then turns back, like a fish on the line. Every facet is lit by where it faces the lamp as the gem turns
// (each has its own palette slot, tools/jewel_art.py), so cut facets flash as they come round.
//
// Twists: Flawed (one facet has a flaw: grinding it cracks the stone, leave it be), Brilliant (the lap turns faster).
#include <nds.h>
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

u8 gMgJewelRgb[3] = { 150, 110, 230 };   // the stone's colour (the session sets it from the jewel's icon)

enum { FAV_PLAIN, FAV_FLAWED, FAV_BRILLIANT };

#define GX 150                      // the gem's middle
#define GY 128
#define OAM_WHEEL MG_OAM_FIRST      // (lower ids draw on top: the wheel over the gem)
#define OAM_GEM (MG_OAM_FIRST + 1)
#define MX_GEM 2
#define MX_WHEEL 3
#define GEM_FACET 2                 // hw palette slots (tools/jewel_art.py: index + 1)
#define GEM_TABLE 10
#define GEM_SHINE 11
#define GEM_EDGE 12
#define CONTACT_Y (GY - 27)         // the top of the girdle, where the wheel bites
#define G_LEFT 0
#define G_TIME 1
#define METER_X 12
#define METER_Y 70
#define TIME_X 8
#define TIME_Y 171
#define FA_DONE_T 44
#define LAMP_DEG 315                // the lamp, up and to the left (clockwise from up)

static u16 sT;
static s32 sA, sSpin, sSpinTo;      // the gem's turn and the lap's speed, degrees x 256 (clockwise)
static int sSpinT;                  // frames to the lap's next change of pace
static u8 sState[8];                // 0 rough, 1 cut, 2 flawed (Flawed: leave it)
static int sTarget, sProg, sNeed, sCut, sHeld, sScr, sFacetScr, sScore[8], sTime, sLeft, sDone, sFinal;
static int sJit, sWheelA, sWheelY, sCracks, sGlX = -1, sGlY, sGlT;
// a wrong face only scratches after the wheel has sat on it a moment (sOff frames, GRACE: 21 at level 1, 9
// at 5), and the face just cut doesn't scratch at all until the wheel lifts (it used to scratch the frame it was cut,
// the stylus still down)
static int sOff;
static bool sLiftDue;
#define GRACE (24 - gMgDifficulty * 3)
static const u8 kSpark[4] = { TC_GOLD, TC_WHITE, TC_GOLD, TC_LEGEND };
static const u8 kDust[4] = { TC_EPIC, TC_EPIC, TC_WHITE, TC_EPIC };
static const u8 kScratch[4] = { TC_RED, TC_MUTED, TC_RED, TC_WHITE };

static u16 Rgb(int r, int g, int b)
{
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return RGB15(r >> 3, g >> 3, b >> 3);
}

static int Deg(void) { return (int)((sA >> 8) % 360 + 360) % 360; }

// the facet under the wheel (facet k sits k*45 clockwise from up in the art; the art turned A clockwise puts the
// facet at angle A on top), and how far the wheel is from its middle
static int FacetUp(int *loc)
{
    int a = Deg();
    int k = ((a + 22) / 45) % 8;
    int l = a - k * 45;
    if (l > 180) l -= 360;
    if (loc) *loc = l;
    return k;
}

static void Glint(int x, int y, int frames)
{
    if (sGlX >= 0)
        Mg_Sparkle(sGlX, sGlY, 0, TC_CLEAR);
    sGlX = x;
    sGlY = y;
    sGlT = frames;
    if (x >= 0)
        Mg_Sparkle(x, y, 3, TC_GOLD);
}

static void Counter(void)
{
    char b[16];
    snprintf(b, sizeof b, "%d/%d", sCut, sNeed);
    Text_FillRect(8, 157, 88, 12, TC_CLEAR);        // under the strip's gold edge, as in Tailoring
    Text_Draw(Text_Draw(8, 157, "Facets", TC_MUTED) + 4, 157, b, sCut >= sNeed ? TC_GOLD : TC_WHITE);
}

// every facet lit by where it faces the lamp now; rough ones dull, the marked one pulsing, the flawed one dark red
static void Light(void)
{
    const u8 *c = gMgJewelRgb;
    int a = Deg();
    for (int k = 0; k < 8; k++) {
        int face = (k * 45 - a + 720 - LAMP_DEG) % 360;             // 0 = facing the lamp
        s32 b = (cosLerp(degreesToAngle(face)) + 4096) / 2;          // 0..4096
        int lit = 90 + (int)(b * 170 >> 12);                         // 90..260 %
        u16 col;
        if (sState[k] == 1) {
            if (b > 3900)                                            // the lamp's glint off a polished face
                col = Rgb(255, 255, 255);
            else
                col = Rgb(c[0] * lit / 160, c[1] * lit / 160, c[2] * lit / 160);
        } else if (sState[k] == 2) {
            int p = (sT & 16) ? 70 : 50;
            col = Rgb(150 * p / 60, 30, 30);
        } else {
            int g = (c[0] + c[1] + c[2]) / 3;                        // rough: a greyed, frosted stone
            int r = (c[0] + g * 2) / 3, gg = (c[1] + g * 2) / 3, bb = (c[2] + g * 2) / 3;
            int pct = 45 + (int)(b * 30 >> 12);
            if (k == sTarget && sCut < sNeed && !sDone) {
                int pulse = (sT & 31) < 16 ? (sT & 15) : 15 - (sT & 15);    // the one to cut breathes
                pct += pulse * 4 + sProg * 60 / 1000;
                r += (c[0] - r) * sProg / 1000;
                gg += (c[1] - gg) * sProg / 1000;
                bb += (c[2] - bb) * sProg / 1000;
            }
            col = Rgb(r * pct / 100, gg * pct / 100, bb * pct / 100);
        }
        SubGfx_UiColor(UISPR_GEM_TOP, GEM_FACET + k, col);
    }
    SubGfx_UiColor(UISPR_GEM_TOP, GEM_TABLE, Rgb(c[0] * 5 / 4, c[1] * 5 / 4, c[2] * 5 / 4));
    SubGfx_UiColor(UISPR_GEM_TOP, GEM_EDGE, Rgb(c[0] * 2 / 5, c[1] * 2 / 5, c[2] * 2 / 5));
}

// the facet to cut: a gold pip riding the rim beside it (text layer, outside the stone), so it reads at a glance
static int sMkX = -1, sMkY;

static void Marker(void)
{
    if (sMkX >= 0)
        Text_FillRect(sMkX - 3, sMkY - 3, 7, 7, TC_CLEAR);
    sMkX = -1;
    if (sTarget < 0 || sDone || sCut >= sNeed)
        return;
    int th = (sTarget * 45 - Deg() + 720) % 360;                   // clockwise from up, on screen
    s32 sn = sinLerp(degreesToAngle(th)), cs = cosLerp(degreesToAngle(th));
    sMkX = GX + (int)((35 * sn) >> 12);
    sMkY = GY - (int)((35 * cs) >> 12);
    bool lit = (sT & 16) != 0;                                      // a gold stud with a dark rim, blinking white
    Text_FillRect(sMkX - 2, sMkY - 3, 5, 7, TC_SHADOW);
    Text_FillRect(sMkX - 3, sMkY - 2, 7, 5, TC_SHADOW);
    Text_FillRect(sMkX - 2, sMkY - 2, 5, 5, TC_GOLD);
    Text_FillRect(sMkX - 1, sMkY - 1, 2, 2, lit ? TC_WHITE : TC_LEGEND);
}

static void Draw(void)
{
    int jx = sJit ? ((sJit & 2) ? 1 : -1) : 0;
    Marker();
    Mg_ChipsTick();
    SubGfx_UiSpin(OAM_GEM, UISPR_GEM_TOP, GX + jx, GY, MX_GEM, Deg(), 256, 1, true);
    SubGfx_UiSpin(OAM_WHEEL, UISPR_LAP_WHEEL, GX + jx, sWheelY, MX_WHEEL, sWheelA, 256, 1, true);
    Light();
}

static void NextTarget(void)
{
    int n = 0, pick[8];
    for (int k = 0; k < 8; k++)
        if (sState[k] == 0 && k != sTarget)
            pick[n++] = k;
    if (!n)
        for (int k = 0; k < 8; k++)
            if (sState[k] == 0)
                pick[n++] = k;
    sTarget = n ? pick[Rng_Range(n)] : -1;
    sProg = 0;
    sFacetScr = 0;
}

static int sCutPct, sPace;          // the loupe (life.h): a facet cuts faster (zone), the lap turns slower (pace)
static int sMidDeg = 15;            // the facet's middle (cuts best), degrees either side: the Faceting specialty

static int BaseSpin(void)
{
    int base = 512 + gMgDifficulty * 64;                              // 2..3.25 degrees a frame
    if (gMgVariant == FAV_BRILLIANT)
        base = base * 7 / 5;
    return base * 100 / sPace;
}

static void FacetBegin(void)
{
    sT = 0;
    sCutPct = clamp_s32(Life_ToolKnob(LIFE_JEWELCRAFTING, LTK_ZONE), 50, 200);
    sPace = clamp_s32(Life_ToolKnob(LIFE_JEWELCRAFTING, LTK_PACE), 50, 200);
    sMidDeg = clamp_s32(15 * Life_ToolWork(LIFE_JEWELCRAFTING, LW_FACET) / 100, 15, 20);   // (a face is 45: never all of it)
    sA = (s32)Rng_Range(360) << 8;
    int base = BaseSpin();
    sSpin = sSpinTo = base;
    sSpinT = 90;
    memset(sState, 0, sizeof sState);
    sNeed = gMgDifficulty >= 5 ? 8 : gMgDifficulty >= 3 ? 7 : 6;
    if (gMgVariant == FAV_FLAWED) {
        sState[Rng_Range(8)] = 2;
        if (sNeed > 7)
            sNeed = 7;
    }
    sTarget = -1;
    NextTarget();
    sCut = sHeld = sScr = sDone = sJit = sCracks = sOff = 0;
    sLiftDue = false;
    memset(sScore, 0, sizeof sScore);
    sTime = sLeft = 60 * 24 - gMgDifficulty * 60;
    sWheelA = 0;
    sWheelY = CONTACT_Y - 22;
    sGlX = -1;
    sMkX = -1;
    Mg_ChipsReset(40, 255, 176);
    Text_InkOverride(TC_EPIC, Rgb(gMgJewelRgb[0], gMgJewelRgb[1], gMgJewelRgb[2]));
    Text_SetRectDark(40 / 8, 72 / 8, 32 - 40 / 8, 24 - 72 / 8, true);
    int bfx, bfy, wx, wy, ww, wh;
    SubGfx_GaugeBox(BAR_POWER_WOOD, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(G_LEFT, BAR_POWER_WOOD, METER_X - bfx, METER_Y - bfy);
    SubGfx_GaugeOpen(G_TIME, BAR_WOOD_H64, TIME_X, TIME_Y);
    SubGfx_GaugeFill(G_LEFT, 0, BTONE_GOLD);
    SubGfx_GaugeFill(G_TIME, 1000, BTONE_ORANGE);
    Counter();
    Draw();                                                           // (loads both, so the recolours hold)
}

static int Final(void)
{
    int sum = 0;
    for (int i = 0; i < sNeed; i++)
        sum += sScore[i];
    sum = sum / sNeed - sCracks * 25;
    return sum < 0 ? 0 : sum > 100 ? 100 : sum;
}

static int FacetUpdate(const UiTouch *t)
{
    sT++;
    Mg_ChipsUndraw();                               // (Tick runs after the stud is drawn: Draw)
    if (sGlX >= 0 && --sGlT <= 0)
        Glint(-1, 0, 0);
    if (sJit)
        sJit--;
    if (sDone) {                                    // cut: the lap spins it up, the lamp catches facet after facet
        int f = FA_DONE_T - sDone;
        sSpin += 40;
        sA += sSpin;
        sWheelY += sWheelY > CONTACT_Y - 34 ? -1 : 0;
        sWheelA = (sWheelA + 3) % 360;
        if (f % 6 == 0 && f / 6 < 6) {
            static const s8 kAround[6][2] = { { -26, -14 }, { 22, -20 }, { 28, 10 }, { -6, 26 }, { -28, 12 }, { 4, -2 } };
            Glint(GX + kAround[f / 6][0], GY + kAround[f / 6][1], 5);
            if (f / 6 == 5)
                Sfx_Mg(MGS_PRIZE);
        }
        Draw();
        if (--sDone == 0) {
            Glint(-1, 0, 0);
            return sFinal;
        }
        return -1;
    }

    // the lap's pace drifts; now and then it turns back
    if (--sSpinT <= 0) {
        sSpinTo = BaseSpin() * (60 + (int)Rng_Range(80)) / 100;
        if (Rng_Range(4) == 0)
            sSpinTo = -sSpinTo;
        else if (sSpin < 0)
            sSpinTo = -sSpinTo;
        sSpinT = 60 + (int)Rng_Range(90);
    }
    sSpin += (sSpinTo - sSpin) / 12;

    bool held = t->held && t->y >= MG_AREA_Y;
    sHeld = held ? sHeld + 1 : 0;
    if (!held)
        sLiftDue = false, sOff = 0;
    // the wheel drops onto the stone while you hold, lifts when you let go; it spins up as it bites
    int wy = held ? CONTACT_Y - 14 : CONTACT_Y - 22;
    sWheelY += (wy - sWheelY) / 2 + (wy > sWheelY ? 1 : wy < sWheelY ? -1 : 0);
    sWheelA = (sWheelA + (held ? 24 : 4)) % 360;
    if (held)
        sSpin = sSpin * 15 / 16;                    // its drag slows the lap: a steady hold keeps a facet under it
    sA += sSpin;

    if (held && sWheelY >= CONTACT_Y - 15 && sHeld > 2) {
        int loc;
        int k = FacetUp(&loc);
        if (k != sTarget || sState[k] != 0)
            sOff++;
        else
            sOff = 0;
        if (k == sTarget && sState[k] == 0) {
            int al = loc < 0 ? -loc : loc;
            sProg += (al <= sMidDeg ? 70 : 30) * sCutPct / 100;   // the facet's middle cuts best
            if ((sT & 1) == 0)
                Mg_Chips(GX + (sT & 2 ? 3 : -3), CONTACT_Y, 1, true, (sT & 4) ? kDust : kSpark);
            if ((sT & 7) == 0)
                Sfx_Mg(MGS_GRIND);
            if (sProg >= 1000) {                    // cut: the face comes up polished
                sState[k] = 1;
                int s = 100 - sFacetScr * 10;
                sScore[sCut] = s < 30 ? 30 : s;
                sCut++;
                sLiftDue = true;                    // (the wheel still on it: no scratch until it lifts)
                Sfx_Mg(s >= 90 ? MGS_PERFECT : MGS_GOOD);
                if (s >= 90)
                    Mg_Flash("Flawless facet", TC_GOLD);
                Mg_Chips(GX, CONTACT_Y, 6, true, kSpark);
                Glint(GX + 8, CONTACT_Y + 4, 10);
                Counter();
                SubGfx_GaugeFill(G_LEFT, sCut * 1000 / sNeed, sCut >= sNeed ? BTONE_GREEN : BTONE_GOLD);
                if (sCut >= sNeed) {
                    sFinal = Final();
                    sDone = FA_DONE_T;
                    return -1;
                }
                NextTarget();
            }
        } else if (sState[k] == 2 && sOff > GRACE) {   // the flaw: the stone cracks
            sCracks++;
            sState[k] = 1;                          // (ground away: it won't crack twice)
            Sfx_Mg(MGS_CRACK);
            Mg_Flash("Cracked!", TC_RED);
            Mg_Chips(GX, CONTACT_Y, 8, true, kScratch);
            sJit = 14;
        } else if (!sLiftDue && sOff > GRACE) {     // the wrong face, held there: a scratch across it
            // (feel pass) a scratch on landing past the grace, then one each 16 frames still held there
            // (-10 each); it was -3 every frame, so 10 frames over cost 30
            if ((sOff - GRACE - 1) % 16 == 0)
                sScr++, sFacetScr++;
            sJit = 6;
            if ((sT & 3) == 0)
                Mg_Chips(GX, CONTACT_Y, 1, true, kScratch);
            if ((sT & 15) == 0)
                Sfx_Mg(MGS_DULL);
            if (sFacetScr == 1)
                Mg_Flash("Scratched", TC_RED);
        }
    }

    if (--sLeft <= 0) {                             // the lamp's oil: out of time, what's cut is what you get
        sFinal = Final();
        return sFinal;
    }
    if ((sT & 3) == 0)
        SubGfx_GaugeFill(G_TIME, sLeft * 1000 / sTime, BTONE_ORANGE);
    Draw();
    return -1;
}

static const char *const kFacetV[] = { "", "Flawed", "Brilliant" };
static const char *const kFacetH[] = { "", "One facet hides a flaw (dark red). Grinding it cracks the stone.",
                                       "The lap turns faster." };
const MgGame gMgFacet = { "Facet", "Hold (or A) to lower the wheel onto the turning gem. Grind the glowing facet as it passes under the wheel; any other face gets scratched. The wheel's drag slows the gem while you hold.",
                          FacetBegin, FacetUpdate, 3, kFacetV, kFacetH };
