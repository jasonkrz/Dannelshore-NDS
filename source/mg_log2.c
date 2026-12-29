// Logging's other games.
// Each gather at a timber spot rolls one of three (Mg_LogPick, never
// the same twice in a row):
//   Chop (tree)    - the classic notch-and-power swing (mg_gather.c)
//   Fell           - plan the fall. A felling plan from above, inked on a card over the forest: the stump, the tree's
//                    crown leaning to one side, trees / a cabin / a cart / boulders around it and one clear lane (green
//                    dotted). Drag from the stump to aim the face notch, let go to cut it; tap the stump for the back
//                    cut and it falls: along the notch, plus its lean, plus the wind blowing at that moment (the gauge
//                    at the top right, changing every couple of seconds). In the lane: 70..100 by how near its middle;
//                    clear of everything but off the lane: 50; on an obstacle: 25.
//   Limb and Buck  - the felled trunk rolls past from the right (Fruit Ninja). Swipe fast across branches to lop them,
//                    and across the chalk marks on the trunk to buck it. Knots, a bird's nest and branches tied with a
//                    red ribbon are mistakes. Score = clean cuts against those there were, less 15 a mistake.
// Both score 0..100 like Chop (minigame.c SES_MINE). The axe's knobs (life.h):
//   Fell: LTK_NOTCH widens the lane; LTK_CUT steadies the fall (the wind pushes it less).
//   Limb: LTK_NOTCH widens what a swipe catches; LTK_CUT counts each clean cut for more.
// Art: the forest backdrop; (drawn sprites like Mine and Chop, not simple shapes) the trees, the cabin,
// the cart, the log and its branches are sprites (tools/logging_art.py, UISPR_LG_*); the plan card, the wind and the
// aiming lines stay on the text layer.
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

static u16 sT;
static u8 sEnd;                     // 0 playing, 1 done (the beat before the result counts up from 3)
static char sNote[48];

const MgGame *Mg_LogPick(void)
{
    static const MgGame *const k[3] = { &gMgLog, &gMgFell, &gMgLimb };
    static s8 sLast = -1;
    int i = (int)Rng_Range(3);
    if (i == sLast)
        i = (i + 1 + (int)Rng_Range(2)) % 3;
    sLast = (s8)i;
    return k[i];
}

static int EndBeat(int score)
{
    if (sEnd == 1 || (sEnd >= 3 && sEnd < 24)) {
        sEnd = sEnd == 1 ? 3 : (u8)(sEnd + 1);
        return -1;
    }
    return clamp_s32(score, 0, 100);
}

// ---- drawing on the text layer
static void Line(int x0, int y0, int x1, int y1, int th, u8 c)
{
    int dx = x1 - x0, dy = y1 - y0;
    int n = abs_s32(dx) > abs_s32(dy) ? abs_s32(dx) : abs_s32(dy);
    for (int i = 0; i <= n; i++) {
        int x = n ? x0 + dx * i / n : x0, y = n ? y0 + dy * i / n : y0;
        Text_FillRect(x - th / 2, y - th / 2, th, th, c);
    }
}

// ---- the sprites: handed out front to back each time the scene is drawn (a lower OAM id is in front)
static int sOam, sOamWas;
static void OamStart(void) { sOam = 0; }
static int OamId(int i) { return i < MG_OAM_LAST - MG_OAM_FIRST + 1 ? MG_OAM_FIRST + i : MG_OAM_X_FIRST + i - (MG_OAM_LAST - MG_OAM_FIRST + 1); }
#define LG_OAMS (MG_OAM_LAST - MG_OAM_FIRST + 1 + MG_OAM_X_LAST - MG_OAM_X_FIRST + 1)
static void Put(u8 ui, int x, int y, u8 prio, bool flip)        // its top left corner at x, y
{
    if (sOam < LG_OAMS)
        SubGfx_UiEx((u8)OamId(sOam++), ui, x, y, prio, flip, true);
}
static void PutSpin(u8 ui, int cx, int cy, u8 matrix, int deg, int scale, u8 prio)
{
    if (sOam < LG_OAMS)
        SubGfx_UiSpin((u8)OamId(sOam++), ui, cx, cy, matrix, deg, scale, prio, true);
}
static void OamDone(void)                           // what the last drawing used and this one didn't: off
{
    for (int i = sOam; i < sOamWas; i++)
        SubGfx_UiEx((u8)OamId(i), 0, 0, 0, 0, false, false);
    sOamWas = sOam;
}

static int SegDist2(int px, int py, int ax, int ay, int bx, int by)   // squared distance, point to segment
{
    int vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    int l2 = vx * vx + vy * vy, k = wx * vx + wy * vy;
    if (l2 == 0 || k <= 0)
        return wx * wx + wy * wy;
    if (k >= l2)
        return (px - bx) * (px - bx) + (py - by) * (py - by);
    int cx = ax + vx * k / l2, cy = ay + vy * k / l2;
    return (px - cx) * (px - cx) + (py - cy) * (py - cy);
}

// ================================================================== fell
// Angles: binary, 256 a turn, 0 = straight up the card, + = clockwise (right), as far as +-60 either way.

#define FL_X0 24                    // the plan card
#define FL_Y0 74                    // (under the status flash, y 58..71)
#define FL_W 208
#define FL_H 76
#define FL_SX 128                   // the stump
#define FL_SY 142
#define FL_LEN 60                   // the tree, stump to crown tip
#define FL_STUMP 9                  // a tap this close to the stump is the back cut
#define FL_MAXA 60
#define FL_FALL_T 36
#define FL_TIME 900
#define FL_OBJ_MAX 8
enum { FO_TREE, FO_CABIN, FO_CART, FO_BOULDER };
enum { FP_AIM, FP_BACK, FP_FALL, FP_DONE };
typedef struct { s8 a; u8 r, kind, cr; } FellObj;
static FellObj sObj[FL_OBJ_MAX];
static int sObjN, sLane, sLaneW, sLean, sWind, sWindMax, sWindT, sAim, sFallA, sFallT, sScore;
static u8 sFPhase;
static bool sAiming, sNotched, sDirty;
static const u8 kLeaves[4] = { TC_UNCOMMON, TC_GREEN, TC_CHIP_EDGE, TC_UNCOMMON };
static const u8 kSawdust[4] = { TC_CELL, TC_CHIP_EDGE, TC_SHADOW, TC_CELL };

static int AX(int a, int r) { return FL_SX + ((sinLerp((a * 128) & 32767) * r) >> 12); }
static int AY(int a, int r) { return FL_SY - ((cosLerp((a * 128) & 32767) * r) >> 12); }

static void FellObjDraw(const FellObj *o)
{
    static const u8 k[4] = { UISPR_LG_TREE, UISPR_LG_CABIN, UISPR_LG_CART, UISPR_LG_ROCK };
    Put(k[o->kind], AX(o->a, o->r) - 16, AY(o->a, o->r) - 16, 1, o->kind == FO_TREE && (o->r & 1));
}

static void FellWind(void)                          // top right: a dot when calm, else an arrow, longer when stronger
{
    int x = FL_X0 + FL_W - 32, y = FL_Y0 + 18;
    Text_Draw(x, FL_Y0 + 3, "Wind", TC_WHITE);
    if (!sWind) {
        Text_FillRect(x + 11, y - 1, 3, 3, TC_MUTED);
        return;
    }
    int len = 6 + 5 * abs_s32(sWind), dir = sWind > 0 ? 1 : -1;
    int x0 = x + 12 - dir * len / 2, x1 = x + 12 + dir * len / 2;
    Line(x0, y, x1, y, 1, TC_BLUE);
    for (int k = 1; k <= 3; k++) {                  // the head
        Text_FillRect(x1 - dir * k, y - k, 1, 1, TC_BLUE);
        Text_FillRect(x1 - dir * k, y + k, 1, 1, TC_BLUE);
    }
    for (int k = 0; k < abs_s32(sWind); k++)        // a streak per strength
        Text_FillRect(x0 + dir * (2 + 3 * k), y - 3 + ((k & 1) ? 6 : 0), 3, 1, TC_BLUE);
}

static void FellDraw(void)
{
    Text_Pill(FL_X0, FL_Y0, FL_W, FL_H, TC_CHIP_OFF, TC_CHIP_EDGE);
    for (int r = 14; r <= FL_LEN + 4; r += 3) {     // the lane's edges, dotted green
        Text_FillRect(AX(sLane - sLaneW, r), AY(sLane - sLaneW, r), 1, 1, TC_GREEN);
        Text_FillRect(AX(sLane + sLaneW, r), AY(sLane + sLaneW, r), 1, 1, TC_GREEN);
    }
    FellWind();
    OamStart();
    bool falling = sFPhase == FP_FALL || sFPhase == FP_DONE;
    int p = sFallT > FL_FALL_T ? FL_FALL_T : sFallT;
    int l = falling ? (sinLerp(p * 8192 / FL_FALL_T) * FL_LEN) >> 12 : 0;
    int deg = -sFallA * 360 / 256;                 // (UiSpin turns counterclockwise)
    if (falling) {                                  // going down: its crown over all, the trunk lengthening behind it
        int cl = l - 6 < 0 ? 0 : l - 6;
        PutSpin(UISPR_LG_CROWN, AX(sFallA, cl), AY(sFallA, cl) - (l < 6 ? 6 : 0), 2, l < 6 ? 0 : deg, 256, 1);
        Put(UISPR_LG_STUMP, FL_SX - 16, FL_SY - 16, 1, false);
    } else {
        if (sAiming || sNotched)                    // the notch's line
            for (int r = 12; r <= FL_LEN; r += 4)
                Text_FillRect(AX(sAim, r), AY(sAim, r), 2, 1, sNotched ? TC_WHITE : TC_MUTED);
        // the standing tree, leaning the way it will pull, over its butt (tap here for the back cut)
        PutSpin(UISPR_LG_CROWN, FL_SX + sLean * 2 / 3, FL_SY - 12, 2, -sLean * 3, 256, 1);
        Put(UISPR_LG_STUMP, FL_SX - 16, FL_SY - 16, 1, false);
        if (sNotched)                               // the notch, where the axe bit
            Text_FillRect(AX(sAim, 11) - 1, AY(sAim, 11) - 1, 3, 3, TC_WHITE);
    }
    bool down = sFPhase == FP_DONE;                 // (landed: the trunk lies on what it hit)
    if (down)
        PutSpin(UISPR_LG_STEM, AX(sFallA, FL_LEN / 2), AY(sFallA, FL_LEN / 2), 3, deg, 240, 1);
    u8 ord[FL_OBJ_MAX];                             // the nearer (lower) things in front
    for (int i = 0; i < sObjN; i++) {
        int k = i;
        for (; k > 0 && AY(sObj[ord[k - 1]].a, sObj[ord[k - 1]].r) < AY(sObj[i].a, sObj[i].r); k--)
            ord[k] = ord[k - 1];
        ord[k] = (u8)i;
    }
    if (falling && !down && l > 10)
        PutSpin(UISPR_LG_STEM, AX(sFallA, l / 2), AY(sFallA, l / 2), 3, deg, 240 * l / FL_LEN, 1);
    for (int i = 0; i < sObjN; i++)
        FellObjDraw(&sObj[ord[i]]);
    OamDone();
}

static void FellBegin(void)
{
    sT = 0;
    sEnd = 0;
    sFPhase = FP_AIM;
    sOamWas = LG_OAMS;
    sAiming = sNotched = false;
    sFallT = 0;
    sScore = 0;
    sAim = 0;
    sLaneW = (9 - gMgDifficulty) * Life_ToolKnob(LIFE_LOGGING, LTK_NOTCH) / 100;   // the axe (life.h)
    if (sLaneW < 3)
        sLaneW = 3;
    sLane = (int)Rng_Range(81) - 40;
    sLean = (Rng_Range(2) ? 1 : -1) * (3 + (int)Rng_Range(4 + 2 * gMgDifficulty));
    sWindMax = 1 + gMgDifficulty / 2;
    sWind = 0;
    sWindT = 60 + (int)Rng_Range(60);
    sObjN = 0;
    bool cabin = false, cart = false;
    for (int slot = -56, i = 0; slot <= 56 && sObjN < FL_OBJ_MAX; slot += 16, i++) {
        FellObj o;
        o.a = (s8)(slot + (int)Rng_Range(7) - 3);
        o.r = (u8)((i & 1) ? 44 + Rng_Range(11) : 32 + Rng_Range(11));
        u32 k = Rng_Range(8);
        o.kind = !cabin && k == 0 ? FO_CABIN : !cart && k == 1 ? FO_CART : k <= 3 ? FO_BOULDER : FO_TREE;
        cabin |= o.kind == FO_CABIN;
        cart |= o.kind == FO_CART;
        o.cr = o.kind == FO_CABIN ? 10 : o.kind == FO_CART ? 8 : o.kind == FO_BOULDER ? 6 : 7;
        int half = o.cr * 41 / o.r + 2;             // its half-width as an angle
        if (abs_s32(o.a - sLane) < sLaneW + half + 2)
            continue;                               // the lane stays clear
        sObj[sObjN++] = o;
    }
    Mg_ChipsReset(FL_X0, FL_X0 + FL_W, FL_Y0 + FL_H);
    if (gMgItem != ITEM_NONE)
        SubGfx_SetCell(1, gMgItem, 228, 154, false);
    sDirty = true;
}

static int FellHit(int a)                           // the obstacle a fall at angle a lands on, -1 none
{
    for (int i = 0; i < sObjN; i++) {
        int ox = AX(sObj[i].a, sObj[i].r), oy = AY(sObj[i].a, sObj[i].r), cr = sObj[i].cr;
        int cx = AX(a, FL_LEN - 6) - ox, cy = AY(a, FL_LEN - 6) - oy;
        if (cx * cx + cy * cy <= (cr + 8) * (cr + 8))
            return i;                               // under the crown
        if (SegDist2(ox, oy, AX(a, 10), AY(a, 10), AX(a, FL_LEN), AY(a, FL_LEN)) <= (cr + 2) * (cr + 2))
            return i;                               // under the trunk
    }
    return -1;
}

static int FellUpdate(const UiTouch *t)
{
    char b[24];
    sT++;
    if (gMgItem == ITEM_NONE) {
        gMgNote = "No timber you can work here yet.";
        return 0;
    }
    Mg_ChipsUndraw();
    if (sFPhase == FP_AIM || sFPhase == FP_BACK) {
        if (--sWindT <= 0) {                        // a new gust (or a lull)
            int w = (int)Rng_Range(2 * sWindMax + 1) - sWindMax;
            sWind = w == sWind ? -w : w;
            sWindT = 90 + (int)Rng_Range(60);
            sDirty = true;
        }
        int dx = t->x - FL_SX, dy = t->y - FL_SY;
        bool onStump = dx * dx + dy * dy <= FL_STUMP * FL_STUMP;
        bool inCard = Ui_In(t->x, t->y, FL_X0, FL_Y0, FL_W, FL_H);
        if (t->down && inCard) {
            if (sFPhase == FP_BACK && onStump) {    // the back cut: down it goes
                int wind = sWind * 3 * 100 / Life_ToolKnob(LIFE_LOGGING, LTK_CUT);   // the axe (life.h)
                sFallA = clamp_s32(sAim + sLean + wind, -64, 64);
                sFPhase = FP_FALL;
                sFallT = 0;
                Sfx_Mg(MGS_AXE);
                Mg_Chips(FL_SX, FL_SY, 5, true, kSawdust);
                sDirty = true;
            } else if (!onStump || sFPhase == FP_AIM)   // (the guide's "drag from the stump": a press on it aims)
                sAiming = true;
        }
        if (sAiming) {
            if (t->held) {
                int a = (s8)(u8)(Mg_Angle(dx, dy) - 192);   // 0 = up, + = right
                if (dy > 0)
                    a = dx < 0 ? -FL_MAXA : FL_MAXA;        // (below the stump: the nearest side)
                a = clamp_s32(a, -FL_MAXA, FL_MAXA);
                if (a != sAim) {
                    sAim = a;
                    sDirty = true;
                }
            } else {                                // let go: the notch is cut there
                sAiming = false;
                sNotched = true;
                sFPhase = FP_BACK;
                Sfx_Mg(MGS_AXE);
                Mg_Chips(AX(sAim, 5), AY(sAim, 5), 4, true, kSawdust);
                sDirty = true;
            }
        }
        if (sT >= FL_TIME) {
            sFPhase = FP_DONE;
            sScore = 0;
            sEnd = 2;
            gMgNote = "Out of time: the tree still stands.";    // (the card said nothing)
        }
    } else if (sFPhase == FP_FALL) {
        sFallT++;
        sDirty = true;
        if (sFallT == 6)
            Sfx_Mg(MGS_CREAK);
        if (sFallT >= FL_FALL_T) {                  // down
            sFPhase = FP_DONE;
            Sfx_Mg(MGS_TIMBER);
            Mg_Chips(AX(sFallA, FL_LEN - 6), AY(sFallA, FL_LEN - 6), 8, true, kLeaves);
            int hit = FellHit(sFallA), off = abs_s32(sFallA - sLane);
            static const char *const kOn[4] = { "a tree", "the cabin", "the cart", "a boulder" };
            if (hit >= 0) {
                sScore = 25;
                Sfx_Mg(MGS_THUD);
                snprintf(sNote, sizeof sNote, "It came down on %s.", kOn[sObj[hit].kind]);
                Mg_Flash(sNote, TC_RED);
            } else if (off <= sLaneW) {
                sScore = 100 - off * 30 / sLaneW;
                Mg_Grade(sScore);
                snprintf(sNote, sizeof sNote, "Timber! It fell in the lane.");
            } else {
                sScore = 50;
                Mg_Flash("Wide of the lane", TC_MUTED);
                snprintf(sNote, sizeof sNote, "Timber! It fell wide of the lane.");
            }
            gMgNote = sNote;
            sEnd = 1;
        }
    }
    if (sDirty) {
        FellDraw();
        sDirty = false;
    }
    bool flying = Mg_ChipsTick();
    if ((sT & 7) == 0 && sFPhase < FP_FALL) {
        int left = (FL_TIME - sT) / 60;
        snprintf(b, sizeof b, "%ds", left < 0 ? 0 : left);
        Text_FillRect(150, 168, 60, 12, TC_CLEAR);
        Text_Draw(150, 168, b, left < 3 ? TC_RED : TC_WHITE);
    }
    if (!sEnd || flying)
        return -1;
    if (sEnd == 2)
        return 0;
    return EndBeat(sScore);
}

const MgGame gMgFell = { "Fell", "Drag from the stump to aim the notch, and let go to cut it. Tap the stump for the back "
    "cut. The tree falls along the notch, pushed by its lean and the wind of that moment. Land it in the green lane.",
    FellBegin, FellUpdate, 0, NULL, NULL };

// ================================================================== limb and buck
// The felled trunk lies across the screen and rolls left past you. Branches stick up and down from it. Swipes are
// fast strokes (4+ px a frame): a slow drag cuts nothing. A swipe across a branch lops it (leaves fly), across a
// chalk mark on the trunk bucks it (a gap opens). Across a knot (the axe rings off it), a nest or a branch tied with
// a red ribbon: a mistake.

#define LB_LY0 104                  // the trunk's top and bottom edges
#define LB_LY1 120
#define LB_BAND_Y 72                // the rows redrawn every frame (whole tile rows: the fast clear)
#define LB_BAND_H 80
#define LB_BR_MAX 16
#define LB_KNOT_MAX 4
#define LB_MARKS 2
#define LB_SWIPE 4                  // px a frame: a swipe
#define LB_TRAIL 4
enum { BK_CLEAN, BK_KEEP, BK_NEST };
typedef struct { s16 off; s8 dx, dy; u8 kind, done; } LbBranch;
typedef struct { s16 off; s8 y; u8 done; } LbKnot;
typedef struct { s16 off; u8 done; } LbMark;
static LbBranch sBr[LB_BR_MAX];
static LbKnot sKn[LB_KNOT_MAX];
static LbMark sMk[LB_MARKS];
static int sBrN, sKnN, sLogLen, sGood, sBad, sClean;
static s32 sLogX, sSpeed;           // the trunk's left end, 1/256 px
static s16 sTrX[LB_TRAIL], sTrY[LB_TRAIL];
static int sTrN, sLx, sLy;
static bool sLHeld;
static const u8 kEggs[4] = { TC_CELL, TC_SHADOW, TC_CHIP_EDGE, TC_CELL };

static int LbX(int off) { return (int)(sLogX >> 8) + off; }
static int LbBaseY(const LbBranch *b) { return b->dy < 0 ? LB_LY0 : LB_LY1; }

static void LimbBegin(void)
{
    sT = 0;
    sEnd = 0;
    sGood = sBad = 0;
    sTrN = 0;
    sLHeld = false;
    int clean = 7 + gMgDifficulty, keep = 1 + gMgDifficulty / 3;
    sBrN = clean + keep + 1;
    if (sBrN > LB_BR_MAX)
        sBrN = LB_BR_MAX;
    sClean = sBrN - keep - 1;
    u8 kinds[LB_BR_MAX];
    for (int i = 0; i < sBrN; i++)
        kinds[i] = i < sClean ? BK_CLEAN : i < sBrN - 1 ? BK_KEEP : BK_NEST;
    for (int i = sBrN - 1; i > 0; i--) {            // shuffled
        int j = (int)Rng_Range((u32)i + 1);
        u8 k = kinds[i]; kinds[i] = kinds[j]; kinds[j] = k;
    }
    for (int i = 0; i < sBrN; i++) {
        LbBranch *b = &sBr[i];
        b->off = (s16)(20 + i * 26 + (int)Rng_Range(9));
        b->kind = kinds[i];
        b->done = 0;
        bool up = b->kind == BK_NEST || Rng_Range(3) != 0;   // (a nest sits on top)
        b->dx = (s8)((int)Rng_Range(13) - 6);
        b->dy = (s8)(up ? -(14 + (int)Rng_Range(9)) : 12 + (int)Rng_Range(7));
    }
    sLogLen = 20 + sBrN * 26 + 16;
    int g1 = sBrN / 3, g2 = sBrN * 2 / 3;           // the chalk marks: in the gaps after branches g1, g2
    sMk[0].off = (s16)(20 + g1 * 26 + 17);
    sMk[1].off = (s16)(20 + g2 * 26 + 17);
    sMk[0].done = sMk[1].done = 0;
    sKnN = 0;
    int want = 2 + gMgDifficulty / 2;
    for (int tries = 0; tries < 30 && sKnN < want && sKnN < LB_KNOT_MAX; tries++) {
        int g = (int)Rng_Range((u32)sBrN - 1);
        bool used = g == g1 || g == g2;
        for (int k = 0; k < sKnN; k++)
            used |= sKn[k].off == 20 + g * 26 + 17;
        if (used)
            continue;
        sKn[sKnN].off = (s16)(20 + g * 26 + 17);
        sKn[sKnN].y = (s8)(LB_LY0 + 5 + (int)Rng_Range(LB_LY1 - LB_LY0 - 9) - LB_LY0);
        sKn[sKnN].done = 0;
        sKnN++;
    }
    sLogX = (s32)(256 + 4) << 8;
    sOamWas = LG_OAMS;
    sSpeed = (s32)(10 + 2 * gMgDifficulty) * 256 / 10;  // 1.2 .. 2.0 px a frame
    Mg_ChipsReset(0, 255, LB_BAND_Y + LB_BAND_H - 1);
    if (gMgItem != ITEM_NONE)
        SubGfx_SetCell(1, gMgItem, 228, 154, false);
}

#define LB_LOG_Y (LB_LY0 - 7)               // the log's 32-row cells: its bark on rows 6..25, over LB_LY0..LY1
static void LimbDraw(void)
{
    Text_FillRect(0, LB_BAND_Y, 256, LB_BAND_H, TC_CLEAR);     // (the swipe's streak and the chips)
    int x0 = LbX(0), x1 = LbX(sLogLen);
    OamStart();                                     // under the text layer (prio 2): the streak and chips over them
    for (int i = 0; i < LB_MARKS; i++) {            // the chalk marks; bucked: the cut face and a dark gap
        int x = LbX(sMk[i].off);
        if (x > -12 && x < 268)
            Put(sMk[i].done ? UISPR_LG_GAP : UISPR_LG_CHALK, x - 8, LB_LOG_Y, 2, false);
    }
    for (int i = 0; i < sKnN; i++) {
        int x = LbX(sKn[i].off);
        if (x > -10 && x < 266)
            Put(UISPR_LG_KNOT, x - 8, LB_LY0 + sKn[i].y - 8, 2, false);
    }
    for (int i = 0; i < sBrN; i++) {                // lopped: a stub
        const LbBranch *b = &sBr[i];
        int x = LbX(b->off);
        if (b->done && x > -10 && x < 266)
            Put(b->dy < 0 ? UISPR_LG_STUB : UISPR_LG_STUB_D, x - 8, b->dy < 0 ? LB_LY0 - 14 : LB_LY1 - 1, 2, false);
    }
    if (x0 > -16 && x0 < 256)
        Put(UISPR_LG_TIP, x0 - 5, LB_LOG_Y, 2, false);
    if (x1 > -4 && x1 < 272)
        Put(UISPR_LG_BUTT, x1 - 14, LB_LOG_Y, 2, false);
    for (int o = 8; o < sLogLen - 8; o += 64) {     // the bark; the last piece ends under the butt
        int x = x0 + (o + 64 > sLogLen - 8 ? sLogLen - 72 : o);
        if (x > -64 && x < 256)
            Put(UISPR_LG_LOG, x, LB_LOG_Y, 2, false);
    }
    for (int i = 0; i < sBrN; i++) {                // the branches behind it, their tips where the swipe counts
        const LbBranch *b = &sBr[i];
        int bx = LbX(b->off), ty = LbBaseY(b) + b->dy;
        if (b->done || bx < -20 || bx > 276)
            continue;
        bool up = b->dy < 0;
        int x = bx + b->dx / 2 - 16;
        if (b->kind == BK_NEST) {
            int y = ty - 13;
            Put(UISPR_LG_NEST, x, y < LB_LY0 - 30 ? LB_LY0 - 30 : y, 2, false);
        } else {
            bool keep = b->kind == BK_KEEP;
            Put(up ? (keep ? UISPR_LG_KEEP : UISPR_LG_BRANCH) : keep ? UISPR_LG_KEEP_D : UISPR_LG_BRANCH_D,
                x, up ? ty - 9 : ty - 22, 2, b->dx < 0);
        }
    }
    OamDone();
}

static void LimbTrail(void)                         // the swipe's last strokes, a pale streak
{
    for (int i = 1; i < sTrN; i++) {                // (only in the redrawn rows; above and below it stayed)
        int y0 = clamp_s32(sTrY[i - 1], LB_BAND_Y, LB_BAND_Y + LB_BAND_H - 1);
        int y1 = clamp_s32(sTrY[i], LB_BAND_Y, LB_BAND_Y + LB_BAND_H - 1);
        if (y0 != y1 || sTrY[i] == y1)
            Line(sTrX[i - 1], y0, sTrX[i], y1, 1, TC_SHADOW);
    }
}

static void LimbSwipe(int x0, int y0, int x1, int y1)
{
    int tol = 1 + 3 * Life_ToolKnob(LIFE_LOGGING, LTK_NOTCH) / 100;   // the axe (life.h): what a swipe catches
    int n = (abs_s32(x1 - x0) > abs_s32(y1 - y0) ? abs_s32(x1 - x0) : abs_s32(y1 - y0)) / 2 + 1;
    for (int s = 0; s <= n; s++) {
        int px = x0 + (x1 - x0) * s / n, py = y0 + (y1 - y0) * s / n;
        for (int i = 0; i < sKnN; i++) {            // a knot: the axe rings off it, the swipe stops
            int dx = px - LbX(sKn[i].off), dy = py - (LB_LY0 + sKn[i].y);
            if (!sKn[i].done && dx * dx + dy * dy <= (3 + tol) * (3 + tol)) {
                sKn[i].done = 1;
                sBad++;
                Mg_Flash("Knot", TC_RED);
                Sfx_Mg(MGS_CLANG);
                return;
            }
        }
        for (int i = 0; i < sBrN; i++) {
            LbBranch *b = &sBr[i];
            if (b->done)
                continue;
            int bx = LbX(b->off), by = LbBaseY(b) + (b->dy < 0 ? -2 : 2);
            if (SegDist2(px, py, bx, by, bx + b->dx, LbBaseY(b) + b->dy) > tol * tol)
                continue;
            b->done = 1;
            if (b->kind == BK_CLEAN) {
                sGood++;
                Sfx_Mg(MGS_AXE);
                Mg_Chips(bx + b->dx, LbBaseY(b) + b->dy, 4, true, kLeaves);
            } else {
                sBad++;
                Sfx_Mg(MGS_SNAP);
                Mg_Flash(b->kind == BK_NEST ? "Nest" : "Marked branch", TC_RED);
                Mg_Chips(bx + b->dx, LbBaseY(b) + b->dy, 4, true, b->kind == BK_NEST ? kEggs : kLeaves);
            }
        }
    }
    for (int i = 0; i < LB_MARKS; i++) {            // a chalk mark: the swipe crosses its line on the trunk
        int mx = LbX(sMk[i].off);
        if (sMk[i].done || mx < (x0 < x1 ? x0 : x1) - tol || mx > (x0 > x1 ? x0 : x1) + tol)
            continue;
        int y = x1 != x0 ? y0 + (y1 - y0) * clamp_s32(mx - x0, -256, 256) / (x1 - x0) : (y0 + y1) / 2;
        int lo = y0 < y1 ? y0 : y1, hi = y0 > y1 ? y0 : y1;
        y = clamp_s32(y, lo, hi);
        if (y < LB_LY0 - 2 || y > LB_LY1 + 2)
            continue;
        sMk[i].done = 1;
        sGood++;
        Sfx_Mg(MGS_AXE);
        Mg_Chips(mx, (LB_LY0 + LB_LY1) / 2, 5, true, kSawdust);
    }
}

static int LimbUpdate(const UiTouch *t)
{
    char b[24];
    sT++;
    if (gMgItem == ITEM_NONE) {
        gMgNote = "No timber you can work here yet.";
        return 0;
    }
    Mg_ChipsUndraw();
    if (!sEnd) {
        sLogX -= sSpeed;
        if (t->held && t->y >= MG_AREA_Y) {
            if (!sLHeld || t->down) {
                sLx = t->x;
                sLy = t->y;
                sTrN = 0;
            }
            int d = abs_s32(t->x - sLx) > abs_s32(t->y - sLy) ? abs_s32(t->x - sLx) : abs_s32(t->y - sLy);
            if (d >= LB_SWIPE && d < 80)
                LimbSwipe(sLx, sLy, t->x, t->y);
            if (sTrN == LB_TRAIL) {
                memmove(sTrX, sTrX + 1, sizeof sTrX[0] * (LB_TRAIL - 1));
                memmove(sTrY, sTrY + 1, sizeof sTrY[0] * (LB_TRAIL - 1));
                sTrN--;
            }
            sTrX[sTrN] = (s16)t->x;
            sTrY[sTrN] = (s16)t->y;
            sTrN++;
            sLx = t->x;
            sLy = t->y;
            sLHeld = true;
        } else {
            sLHeld = false;
            if (sTrN)
                sTrN--;                             // the streak fades out
            if (sTrN && sTrN < LB_TRAIL) {
                memmove(sTrX, sTrX + 1, sizeof sTrX[0] * (LB_TRAIL - 1));
                memmove(sTrY, sTrY + 1, sizeof sTrY[0] * (LB_TRAIL - 1));
            }
        }
        if (LbX(sLogLen) < -4) {                    // gone by
            sEnd = 1;
            int all = sClean + LB_MARKS;
            if (sGood >= all && !sBad)
                snprintf(sNote, sizeof sNote, "Limbed and bucked clean!");
            else
                snprintf(sNote, sizeof sNote, "%d of %d clean cuts, %d mistake%s.", sGood, all, sBad, sBad == 1 ? "" : "s");
            gMgNote = sNote;
            sTrN = 0;
        }
    }
    LimbDraw();
    LimbTrail();
    bool flying = Mg_ChipsTick();
    if ((sT & 7) == 0) {
        snprintf(b, sizeof b, "Cuts %d/%d", sGood, sClean + LB_MARKS);
        Text_FillRect(92, 168, 60, 12, TC_CLEAR);
        Text_Draw(92, 168, b, TC_WHITE);
    }
    if (!sEnd || flying)
        return -1;
    // clean cuts against those there were (the axe's CUT counts each for more), less 15 a mistake
    int score = sGood * Life_ToolKnob(LIFE_LOGGING, LTK_CUT) / (sClean + LB_MARKS) - 15 * sBad;
    return EndBeat(score);
}

const MgGame gMgLimb = { "Limb and Buck", "The felled trunk rolls past. Swipe fast across branches to cut them off, and "
    "across the chalk marks to cut the trunk. Leave the knots, the nest and the branches tied with red.",
    LimbBegin, LimbUpdate, 0, NULL, NULL };
