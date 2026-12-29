// Gathering minigames: fishing (cast + reel), mining, logging, herbs, watering (each with twists).
//
// Fishing (Fantasy Life's angler tug + Stardew Valley's catch bar):
//   cast - tap the water, wait. Small nibbles are fakes; tap only on the big
//          dip with the "!" (tap early and the fish swims off; recast free).
//   reel - hold the stylus to lift the green bar, let go and it sinks. Keep
//          the fish inside it until the catch meter fills. Harder fish dart.
// Mining (whack-a-crack): cracks in the rock glow one after another; strike
// them before they fade. Misses on dull rock don't count.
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

// Rock chips / wood splinters / soil clods / water drops: a few 2 px flecks thrown from an impact that arc and drop. Drawn on the
// text layer (x, y in 1/256 px).
#define LG_CHIPS 10
typedef struct { s32 x, y, vx, vy; s16 dx, dy; u8 life, col, vert, under[6]; } Chip;   // under: the art it covers
static Chip sChip[LG_CHIPS];
static s16 sChipX0, sChipX1, sChipY1;      // chips die outside x0..x1 or below y1

static void ChipsSpawn(int x, int y, int n, bool bothWays, const u8 *cols)
{
    for (int i = 0; i < LG_CHIPS && n > 0; i++) {
        Chip *c = &sChip[i];
        if (c->life)
            continue;
        c->x = x << 8;
        c->y = (y - 2 + (int)Rng_Range(5)) << 8;
        c->vx = 200 + (int)Rng_Range(360);         // 0.8..2.2 px / frame
        if (bothWays && Rng_Range(2))
            c->vx = -c->vx;
        c->vy = -520 + (int)Rng_Range(440);        // mostly up
        c->life = (u8)(12 + Rng_Range(8));
        c->col = cols[Rng_Range(4)];
        c->vert = (u8)Rng_Range(2);
        c->dx = -1;
        n--;
    }
}

// a fleck is 3 x 2 (2 x 3 tumbling: 2 x 1 read as dust on the DS) and puts back the art it covered (a mark,
// a seam, a cut line) when it moves on, instead of rubbing it out: all are taken off (last drawn first), then drawn
static void ChipsUndraw(void)
{
    for (int i = LG_CHIPS - 1; i >= 0; i--) {
        Chip *c = &sChip[i];
        if (c->dx < 0)
            continue;
        int w = c->vert ? 2 : 3, h = c->vert ? 3 : 2, k = 0;
        for (int yy = 0; yy < h; yy++)
            for (int xx = 0; xx < w; xx++)
                Text_FillRect(c->dx + xx, c->dy + yy, 1, 1, c->under[k++]);
        c->dx = -1;
    }
}

static bool ChipsUpdate(void)
{
    bool flying = false;
    ChipsUndraw();
    for (int i = 0; i < LG_CHIPS; i++) {
        Chip *c = &sChip[i];
        if (!c->life)
            continue;
        c->life--;
        c->x += c->vx;
        c->y += c->vy;
        c->vy += 48;                                // gravity
        int x = c->x >> 8, y = c->y >> 8;
        if (!c->life || x < sChipX0 || x > sChipX1 || y > sChipY1 || y < MG_AREA_Y) {
            c->life = 0;
            continue;
        }
        if ((c->life & 3) == 0)
            c->vert ^= 1;                           // tumbling
        int w = c->vert ? 2 : 3, h = c->vert ? 3 : 2, k = 0;
        for (int yy = 0; yy < h; yy++)
            for (int xx = 0; xx < w; xx++)
                c->under[k++] = Text_Peek(x + xx, y + yy);
        Text_FillRect(x, y, w, h, c->col);
        c->dx = (s16)x;
        c->dy = (s16)y;
        flying = true;
    }
    return flying;
}

// A four-point sparkle on the text layer (size 0 erases it).
static void Sparkle(int x, int y, int size, u8 c)
{
    Text_FillRect(x - 6, y - 6, 13, 13, TC_CLEAR);
    if (size <= 0)
        return;
    Text_FillRect(x - size, y, 2 * size + 1, 1, c);
    Text_FillRect(x, y - size, 1, 2 * size + 1, c);
    if (size >= 4) {
        Text_FillRect(x - 2, y - 2, 1, 1, c);
        Text_FillRect(x + 2, y - 2, 1, 1, c);
        Text_FillRect(x - 2, y + 2, 1, 1, c);
        Text_FillRect(x + 2, y + 2, 1, 1, c);
    }
    Text_FillRect(x - 1, y - 1, 3, 3, TC_WHITE);
}

void Mg_Sparkle(int x, int y, int size, u8 c) { Sparkle(x, y, size, c); }

// a light glint over a scene: the parchment ink's cream tones (TC_WHITE is its dark ink there)
void Mg_Glint(int x, int y, int size)
{
    Sparkle(x, y, size, TC_SHADOW);
    if (size > 0)
        Text_FillRect(x - 1, y - 1, 3, 3, TC_CELL);
}

// the flecks for the recipe step games (minigame.c): splashes, crushed bits
void Mg_ChipsReset(int x0, int x1, int y1)
{
    memset(sChip, 0, sizeof sChip);
    for (int i = 0; i < LG_CHIPS; i++)
        sChip[i].dx = -1;                           // (nothing drawn yet: nothing to put back)
    sChipX0 = (s16)x0; sChipX1 = (s16)x1; sChipY1 = (s16)y1;
}
void Mg_Chips(int x, int y, int n, bool bothWays, const u8 cols[4]) { ChipsSpawn(x, y, n, bothWays, cols); }
bool Mg_ChipsTick(void) { return ChipsUpdate(); }
void Mg_ChipsUndraw(void) { ChipsUndraw(); }


// ================================================================== cast
// Twists:
//   Ripple - a fish rises somewhere on the lake. Hold to swing the rod back: the power gauge rises and falls,
//            a marker on the water shows where the cast will land (stylus x, power = how far out). Let go to
//            cast; the bobber flies out from the rod's tip. On the ripple, a fish bites fast; near it, as usual;
//            far off, nothing comes (cast again, free).
//   Shadow - a fish's shadow swims under the surface. Cast a little ahead of it: it turns, comes over, nibbles
//            and bites. Too close and the splash spooks it; behind it or off its line, it swims on. Wait for the
//            bite as usual (tapping while it nibbles scares it off).
// Every twist ends the same way as the plain cast (the "!" bite, tap), so a caught fish is worth the same.

#define W_X0 8
#define W_X1 248
#define W_Y0 74
#define W_Y1 156

enum { CAST_AIM, CAST_WAIT, CAST_BITE, CAST_CHARGE, CAST_FLY, CAST_COME };
enum { CSV_PLAIN, CSV_RIPPLE, CSV_SHADOW };
static u8 sState;
static int sBx, sBy, sWait, sNib, sBite, sDip, sDrawnDip;
static bool sBobber;
static const u8 kSplash[] = { TC_CHIP_OFF, TC_RARE, TC_CHIP_ON, TC_CHIP_OFF };   // (TC_WHITE is the dark ink)

static void WaterArea(int x, int y, int w, int h)
{
    Text_FillRect(x, y, w, h, TC_CLEAR);            // the lake backdrop shows through
}

// The bobber (generated art, tools/life_art.py): a 16x16 sprite under the text layer whose
// row BOBBER_WL_ROW sits on the water at the cast point (sBy). Its frames are the float cut off at the
// surface and sunk a little more each time (float, nibble, the big dip), so a dip shows less of it rather
// than sliding the whole float down; frame 3 is the whole float, flying. Ripple marks either side and the
// "!" are on the text layer.
#define OAM_BOBBER MG_OAM_FIRST
#define OAM_FISH   (MG_OAM_FIRST + 1)  // Shadow: the fish under the water
#define OAM_CROD   (MG_OAM_FIRST + 2)  // Ripple: the rod at the bottom left
#define OAM_BUBBLE (MG_OAM_FIRST + 3)  // the close-up bubble over the float
#define BOBBER_FLY 3

// The close-up:
// a comic bubble over the float looks under the water (tools/fish_bubble.py): the hook alone, then a fish swims up,
// noses it and nibbles on the fake nibbles, and chomps it on the bite (the bubble shakes). Its tail of dots points
// down at the float; it sits right of the float, or mirrored to the left near the right shore.
enum { BB_HOOK, BB_COME, BB_NOSE, BB_NIBBLE, BB_CHOMP, BB_CHOMP2 };
static int sBubFrame = -1, sArrive = -1;

static void BiteBubble(bool show)
{
    if (!show) {
        SubGfx_UiEx(OAM_BUBBLE, UISPR_BITE_BUBBLE, 0, 0, 2, false, false);
        sBubFrame = -1;
        sArrive = -1;
        return;
    }
    int f;
    if (sState == CAST_BITE)
        f = (sT >> 2) & 1 ? BB_CHOMP2 : BB_CHOMP;
    else {
        if (sArrive < 0 && (sWait <= 40 || sNib <= 24))
            sArrive = 0;                                // the fish turns up before its first nibble
        f = sArrive < 0 ? BB_HOOK : sArrive < 24 ? BB_COME : sDip == 2 ? BB_NIBBLE : BB_NOSE;
        if (sArrive >= 0)
            sArrive++;
    }
    if (f != sBubFrame) {
        SubGfx_UiFrame(UISPR_BITE_BUBBLE, f);
        sBubFrame = f;
    }
    bool left = sBx > 176;                              // near the right shore: mirrored, left of the float
    int x = left ? sBx - 6 - 57 : sBx;
    int y = sBy - 75;
    if (y < MG_SCENE_Y + 2)
        y = MG_SCENE_Y + 2;
    if (f == BB_CHOMP2)
        x += left ? -1 : 1;
    SubGfx_UiEx(OAM_BUBBLE, UISPR_BITE_BUBBLE, x, y, 2, left, true);
}

static void DrawBobber(bool show)
{
    int top = sBy - 26 < MG_FLASH_Y + 14 ? MG_FLASH_Y + 14 : sBy - 26;      // never into the status flash
    WaterArea(sBx - 12, top, 25, sBy + 1 - top);   // erase ("!" + ripples)
    if (!show) {
        SubGfx_UiEx(OAM_BOBBER, UISPR_BOBBER, 0, 0, 2, false, false);
        BiteBubble(false);
        return;
    }
    SubGfx_UiFrame(UISPR_BOBBER, sDip >= 5 ? 2 : sDip ? 1 : 0);
    SubGfx_UiEx(OAM_BOBBER, UISPR_BOBBER, sBx - 8, sBy - BOBBER_WL_ROW, 2, false, true);
    int w = sDip >= 5 ? 5 : sDip ? 4 : 2 + ((sT >> 4) & 1);    // the rings spread when it dips
    Text_FillRect(sBx - 6 - w, sBy, w, 1, TC_CHIP_ON);
    Text_FillRect(sBx + 7, sBy, w, 1, TC_CHIP_ON);
    if (sState == CAST_BITE)
        Text_Draw(sBx - 2, top, "!", TC_GOLD);
    sDrawnDip = sDip;
}

// A flat ring on the water (rx = 2 ry: the lake is seen at a slant), 1 px dots on the text layer.
static void WaterRing(int cx, int cy, int rx, u8 c)
{
    if (rx <= 0)
        return;
    int ry = rx / 2 > 0 ? rx / 2 : 1;
    for (int i = 0; i < 40; i++) {
        int a = i * 32768 / 40;
        int x = cx + ((cosLerp(a) * rx) >> 12), y = cy + ((sinLerp(a) * ry) >> 12);
        if (y > MG_FLASH_Y + 14 && y < W_Y1 && x > W_X0 && x < W_X1)
            Text_FillRect(x, y, 1, 1, c);
    }
}

static void StartWait(int wait, int nib)
{
    sWait = wait;
    sNib = nib;
    sDip = 0;
    sState = CAST_WAIT;
    sArrive = -1;
    sBobber = true;
    DrawBobber(true);
    Sfx_Mg(MGS_BOBBER);                             // the float lands: a plop
}

static void Bite(void)
{
    gMgGather = Life_PickGather(LIFE_FISHING);
    if (gMgGather < 0)
        return;
    gMgDifficulty = gGather[gMgGather].difficulty;
    gMgItem = gGather[gMgGather].item;
    sBite = 38 - gMgDifficulty * 3;
    sDip = 5;
    sState = CAST_BITE;
    DrawBobber(true);
    Sfx_Mg(MGS_BITE);
    Mg_Flash("A bite!", TC_GOLD);
}

// ---- Ripple: the target, the aim marker, the power gauge, the flight
#define CR_RX0 112                  // ripples rise right of the rod
#define CR_RX1 214
#define CR_FAR 96                   // landing rows: full power .. none
#define CR_NEAR 148
#define CR_GX 10                    // the power gauge (bar kit power_wood): (right-handed, the stylus
                                    // hides the right) on the left, the rod beside it
#define CR_GY 74
#define CR_FLY 18                   // frames in the air
#define RD_X0 30                    // the rod (64x64, butt at the bottom left) while casting
#define RD_Y0 100
static int sRipX, sRipY, sRipR, sPow, sPowDir, sAimX, sAimY, sFlyT, sFromX, sFromY, sLineX, sLineY;

static void RippleDraw(bool show)
{
    WaterRing(sRipX, sRipY, sRipR, TC_CLEAR);
    WaterRing(sRipX, sRipY, sRipR - 6, TC_CLEAR);
    if (!show)
        return;
    sRipR = 4 + (sT / 3) % 10;                      // two rings spreading out from the rising fish
    WaterRing(sRipX, sRipY, sRipR, sRipR > 10 ? TC_CHIP_ON : TC_CHIP_OFF);
    WaterRing(sRipX, sRipY, sRipR - 6, TC_CHIP_OFF);
    Text_FillRect(sRipX - 1, sRipY, 3, 1, TC_CHIP_OFF);
}

static void NewRipple(void)
{
    RippleDraw(false);
    sRipX = CR_RX0 + (int)Rng_Range(CR_RX1 - CR_RX0);
    sRipY = CR_FAR + 8 + (int)Rng_Range(CR_NEAR - CR_FAR - 14);
    sRipR = 0;
}

static void AimMark(int x, int y, u8 c)
{
    Text_FillRect(x - 3, y, 7, 1, c);
    Text_FillRect(x, y - 2, 1, 5, c);
}

static int AimY(void) { return CR_NEAR - sPow * (CR_NEAR - CR_FAR) / 100; }

static void CastLine(bool show)             // the line from the rod tip to the float, once it has landed
{
    if (sLineX < 0)
        return;
    Text_Line(RD_X0 + ROD_TIP_X, RD_Y0 + ROD_TIP_Y, sLineX, sLineY, show ? TC_MUTED : TC_CLEAR);
    if (!show)
        sLineX = -1;
}

// ---- Shadow: the fish under the water
static s32 sFx, sFy;                // 24.8, the shadow's top left (32x16)
static s8 sFDir;                    // -1 swimming left (head left), 1 right
static int sFSpook, sFTurn, sFTy;
static bool sAtFloat;              // it's at the float: nibbling, then the bite

static void FishDraw(void)
{
    SubGfx_UiFrame(UISPR_FISH_SHADOW, (sT >> 3) % 3);
    SubGfx_UiEx(OAM_FISH, UISPR_FISH_SHADOW, FX_INT(sFx), FX_INT(sFy), 2, sFDir > 0, true);
}

static int FishHeadX(void) { return FX_INT(sFx) + (sFDir < 0 ? 4 : 27); }
static int FishCY(void) { return FX_INT(sFy) + 8; }

static void FishSwim(void)
{
    int sp = sFSpook ? FX_ONE * 3 : FX_ONE * (6 + gMgDifficulty) / 10;
    if (sState == CAST_COME) {                      // to the float: its head just short of it
        int tx = sBx - (sFDir < 0 ? -10 : 10) - (sFDir < 0 ? 4 : 27), ty = sBy - 8;
        int dx = tx - FX_INT(sFx), dy = ty - FX_INT(sFy);
        if (abs_s32(dx) > 1) sFx += dx > 0 ? FX_ONE * 7 / 10 : -FX_ONE * 7 / 10;
        if (abs_s32(dy) > 1) sFy += dy > 0 ? FX_ONE / 2 : -FX_ONE / 2;
        return;
    }
    if (sAtFloat)
        return;                                     // nibbling / biting: it stays at the float
    sFx += sFDir * sp;
    if (--sFTurn <= 0) {                            // it meanders: a new depth now and then
        sFTurn = 50 + (int)Rng_Range(70);
        sFTy = CR_FAR - 4 + (int)Rng_Range(CR_NEAR - CR_FAR - 8);
    }
    if (FX_INT(sFy) != sFTy)
        sFy += FX_INT(sFy) < sFTy ? FX_ONE / 4 : -FX_ONE / 4;
    if (FX_INT(sFx) < W_X0 - 4 && sFDir < 0) sFDir = 1;
    if (FX_INT(sFx) > W_X1 - 28 && sFDir > 0) sFDir = -1;
    if (sFSpook)
        sFSpook--;
}

static void CastBegin(void)
{
    sT = 0;
    sState = CAST_AIM;
    sBobber = false;
    sLineX = -1;
    Mg_ChipsReset(W_X0, W_X1, W_Y1);
    WaterArea(W_X0, W_Y0, W_X1 - W_X0, W_Y1 - W_Y0);
    if (gMgVariant == CSV_RIPPLE) {
        SubGfx_UiEx(OAM_CROD, UISPR_ROD, RD_X0, RD_Y0, 2, false, true);
        int bfx, bfy, wx, wy, ww, wh;
        SubGfx_GaugeBox(BAR_POWER_WOOD, &bfx, &bfy, &wx, &wy, &ww, &wh);
        SubGfx_GaugeOpen(0, BAR_POWER_WOOD, CR_GX - bfx, CR_GY - bfy);
        SubGfx_GaugeFill(0, 0, BTONE_GOLD);
        NewRipple();
    } else if (gMgVariant == CSV_SHADOW) {
        sFDir = Rng_Range(2) ? 1 : -1;
        sFx = FX_FROM(sFDir > 0 ? W_X0 : W_X1 - 32);
        sFy = FX_FROM(CR_FAR + (int)Rng_Range(36));
        sFSpook = 0;
        sFTurn = 30;
        sFTy = FX_INT(sFy);
        sAtFloat = false;
        FishDraw();
    }
}

// The plain game's wait + bite (shared by the twists once the float is in).
static int CastWaitBite(const UiTouch *t)
{
    switch (sState) {
    case CAST_WAIT:
        if (t->down && t->y >= MG_AREA_Y) {
            DrawBobber(false);
            CastLine(false);
            sState = CAST_AIM;
            if (gMgVariant == CSV_SHADOW) {
                sFSpook = 50;
                sAtFloat = false;
            }
            Sfx_Mg(MGS_ESCAPE);
            Mg_Flash("Too early: it swam off", TC_RED);
            break;
        }
        if (--sNib <= 0) {                          // fake nibble: a small twitch
            if (sArrive < 0)
                sArrive = 0;                            // the close-up: the fish swims up first
            sDip = sDip ? 0 : 2;
            if (sDip)
                Sfx_Mg(MGS_NIBBLE);
            sNib = sDip ? 6 : 25 + (int)Rng_Range(60);
        }
        if (--sWait <= 0) {
            Bite();
            if (gMgGather < 0) {
                gMgNote = "Nothing seems to bite here.";
                return 0;
            }
            break;
        }
        if (sDip != sDrawnDip || (sT & 15) == 0)
            DrawBobber(true);
        BiteBubble(true);
        break;
    case CAST_BITE:
        BiteBubble(true);
        if (t->down && t->y >= MG_AREA_Y) {
            Sfx_Mg(MGS_HOOK);
            return 100;
        }
        if (--sBite <= 0) {
            DrawBobber(false);
            CastLine(false);
            sState = CAST_AIM;
            gMgGather = -1;
            gMgItem = ITEM_NONE;
            if (gMgVariant == CSV_SHADOW) {
                sFSpook = 50;
                sAtFloat = false;
            }
            if (gMgVariant == CSV_RIPPLE)
                NewRipple();
            Sfx_Mg(MGS_ESCAPE);
            Mg_Flash("It got away", TC_RED);
        }
        break;
    }
    return -1;
}

static bool InLake(const UiTouch *t)
{
    return Ui_In(t->x, t->y, W_X0 + 6, MG_FLASH_Y + 14 + 26, W_X1 - W_X0 - 12, W_Y1 - 4 - (MG_FLASH_Y + 14 + 26));
}

static int CastRipple(const UiTouch *t)
{
    if (sState == CAST_AIM || sState == CAST_CHARGE || ((sT & 1) == 0 && sState != CAST_FLY))
        RippleDraw(sState != CAST_BITE);
    switch (sState) {
    case CAST_AIM:
        if (t->down && t->y >= MG_AREA_Y) {
            sState = CAST_CHARGE;
            sPow = 0;
            sPowDir = 1;
            sAimX = -99;
        }
        break;
    case CAST_CHARGE: {
        if (sAimX > -99)
            AimMark(sAimX, sAimY, TC_CLEAR);
        if (!t->held && sAimX < 0) {                // a tap, not a swing: nothing to cast
            sState = CAST_AIM;
            break;
        }
        if (!t->held) {                             // let go: cast
            SubGfx_GaugeFill(0, 0, BTONE_GOLD);
            sFromX = RD_X0 + ROD_TIP_X;
            sFromY = RD_Y0 + ROD_TIP_Y;
            sBx = sAimX; sBy = sAimY;
            sFlyT = 0;
            sState = CAST_FLY;
            Sfx_Mg(MGS_CAST);
            break;
        }
        sPow += sPowDir * (3 + gMgDifficulty);
        if (sPow >= 100) { sPow = 100; sPowDir = -1; }
        if (sPow <= 0) { sPow = 0; sPowDir = 1; }
        sAimX = clamp_s32(t->x, 24, CR_RX1 + 10);
        sAimY = AimY();
        AimMark(sAimX, sAimY, TC_GOLD);
        SubGfx_GaugeFill(0, sPow * 10, sPow >= 90 ? BTONE_GREEN : BTONE_GOLD);
        break;
    }
    case CAST_FLY: {
        sFlyT++;
        int x = sFromX + (sBx - sFromX) * sFlyT / CR_FLY;
        int y = sFromY + (sBy - sFromY) * sFlyT / CR_FLY - 30 * 4 * sFlyT * (CR_FLY - sFlyT) / (CR_FLY * CR_FLY);
        SubGfx_UiFrame(UISPR_BOBBER, BOBBER_FLY);
        SubGfx_UiEx(OAM_BOBBER, UISPR_BOBBER, x - 8, y - 8, 2, false, true);
        if (sFlyT < CR_FLY)
            break;
        ChipsSpawn(sBx, sBy - 1, 6, true, kSplash);
        sLineX = sBx; sLineY = sBy - 3;
        CastLine(true);
        int dx = sBx - sRipX, dy = (sBy - sRipY) * 2;
        int d2 = dx * dx + dy * dy;
        if (d2 <= 12 * 12) {
            Mg_Flash("Right on the ripple!", TC_GOLD);
            StartWait(20 + (int)Rng_Range(30), 999);    // a fish takes it at once: no fakes
        } else if (d2 <= 28 * 28) {
            StartWait(60 + (int)Rng_Range(120), 25 + (int)Rng_Range(50));
        } else {
            sDip = 0;
            DrawBobber(true);
            sState = CAST_COME;                     // (here: nothing's coming; reel in after a beat)
            Sfx_Mg(MGS_BOBBER);
            sWait = 50;
            Mg_Flash("Nothing there", TC_RED);
        }
        break;
    }
    case CAST_COME:
        if (--sWait <= 0) {
            DrawBobber(false);
            CastLine(false);
            sState = CAST_AIM;
        }
        break;
    default: {
        int r = CastWaitBite(t);
        if (r >= 0)
            return r;
        if (sState == CAST_AIM)                     // missed the bite / too early: the fish rises elsewhere
            NewRipple();
        else if ((sT & 15) == 0)
            CastLine(true);
        break;
    }
    }
    return -1;
}

static int CastShadow(const UiTouch *t)
{
    FishSwim();
    FishDraw();
    if (sState == CAST_AIM || (sState == CAST_WAIT && !sAtFloat && t->down)) {
        if (sState == CAST_WAIT) {                  // recast: reel the float in
            DrawBobber(false);
            sState = CAST_AIM;
        }
        if (!t->down || !InLake(t))
            return -1;
        sBx = t->x; sBy = t->y;
        ChipsSpawn(sBx, sBy - 1, 5, true, kSplash);
        int ahead = (sBx - (FX_INT(sFx) + 16)) * sFDir, dy = sBy - FishCY();
        int hx = sBx - FishHeadX(), d2 = hx * hx + dy * dy * 2;
        if (!sFSpook && d2 < 15 * 15) {             // right on top of it: the splash spooks it
            sFSpook = 60;
            sFDir = (s8)(sBx > FX_INT(sFx) + 16 ? -1 : 1);
            StartWait(9999, 9999);
            Sfx_Mg(MGS_ESCAPE);
            Mg_Flash("Too close: the splash spooked it!", TC_RED);
        } else if (!sFSpook && ahead >= 16 && ahead <= 64 && abs_s32(dy) <= 20) {
            sDip = 0;
            DrawBobber(true);
            sState = CAST_COME;                     // it saw the float: it comes over
            Sfx_Mg(MGS_BOBBER);
            sWait = 0;
        } else {
            StartWait(9999, 9999);                  // it doesn't notice: tap again to recast
        }
        return -1;
    }
    if (sState == CAST_COME) {
        if (t->down && t->y >= MG_AREA_Y) {         // tapped while it came: it's gone
            DrawBobber(false);
            sState = CAST_AIM;
            sFSpook = 50;
            Sfx_Mg(MGS_ESCAPE);
            Mg_Flash("Too early: it swam off", TC_RED);
            return -1;
        }
        int dx = FishHeadX() - sBx, dy = FishCY() - sBy;
        if (abs_s32(dx) <= 11 && abs_s32(dy) <= 3) {   // at the float: nibbles, then the bite
            sState = CAST_WAIT;
            sWait = 30 + (int)Rng_Range(70);
            sNib = 8;
            sDip = 2;
            sAtFloat = true;
            Sfx_Mg(MGS_NIBBLE);
        }
        if ((sT & 15) == 0)
            DrawBobber(true);
        return -1;
    }
    return CastWaitBite(t);
}

static int CastUpdate(const UiTouch *t)
{
    sT++;
    ChipsUpdate();
    if (gMgVariant == CSV_RIPPLE)
        return CastRipple(t);
    if (gMgVariant == CSV_SHADOW)
        return CastShadow(t);
    switch (sState) {
    case CAST_AIM:
        // (the "!" rides 26 px above the float: casts start low enough for it to clear the status flash)
        if (t->down && InLake(t)) {
            sBx = t->x; sBy = t->y;
            StartWait(70 + (int)Rng_Range(170), 25 + (int)Rng_Range(50));
        }
        break;
    default:
        return CastWaitBite(t);
    }
    return -1;
}

static const char *const kCastV[] = { "", "Ripple", "Shadow" };
static const char *const kCastH[] = { "", "Hold to wind up and let go to cast at the marker. Aim for the ripple!", "Cast just ahead of the fish's shadow. Land too close and you'll scare it off." };
const MgGame gMgCast = { "Cast", "Tap the water to cast your line. Ignore the little nibbles and wait for the float to dip under with a \"!\" before you tap. Tap too early and the fish swims off!", CastBegin, CastUpdate, 3, kCastV, kCastH };

// ================================================================== reel

#define RL_X 40                     // the track and the catch meter on the left, the rod on the right
#define RL_W 22
#define RL_Y 72
#define RL_H 112
#define PR_X 14
#define RD_X 150                    // the rod sprite (64x64), mirrored: its tip at the left (RD_X + 63 - ROD_TIP_X)
#define RD_Y 122
#define G_TRACK 0                   // gauges (bar kit)
#define G_METER 1

static s32 sZone, sZoneV;           // 24.8, top of the green bar
static int sZoneH, sFish, sFishT, sFishTimer, sProg, sIn;
static int sReelGain, sReelAcc;      // the rod's catch-meter rate x100 (life.h Life_ToolKnob)

// The rod, the line and the reel.
// Line tension (0..255) follows the fight: holding
// to reel, the fish swimming, the fish outside the green bar. It picks the rod's bow (UISPR_ROD_BEND's frames, bowed
// toward the fish), dips the rod a little, shakes it when the line is near breaking, and pulls the line straight;
// slack, the line droops in a curve. The rod turns up about its butt as the catch meter fills, kicks when the fish
// darts, and on the catch lifts clear before the game ends. The reel spins with the stylus held, slows when let go,
// and runs backwards a little while the fish takes line.
#define OAM_RROD   MG_OAM_FIRST        // two sprites: the rod's top and bottom half
#define OAM_REEL   (MG_OAM_FIRST + 2)
#define MX_REEL    3                // affine matrix (no other game is up)
#define RR_X 146                    // the 64x128 rod's cell
#define RR_Y 62
#define REEL_CX 86                  // the reel (38 px across) beside the track's foot, apart from the rod
#define REEL_CY 167
#define LINE_X (RL_X + RL_W + 6)    // the line goes into the water at the track's edge, at the fish
#define LINE_SEGS 10
#define CATCH_LIFT 24               // frames of the final lift
static const u8 kRodTips[ROD_BEND_N][2] = ROD_BEND_TIPS;
static int sReelTone, sHold;
static const u8 kDrops[4] = { TC_WHITE, TC_MUTED, TC_WHITE, TC_WHITE }, kDropsGold[4] = { TC_GOLD, TC_WHITE, TC_GOLD, TC_LEGEND };
static int sTen, sKick, sReelA, sReelV, sCatch, sCatchScore;
static s16 sLnX[LINE_SEGS + 1], sLnY[LINE_SEGS + 1];
static bool sLnShown;

static void LineErase(void)
{
    if (!sLnShown)
        return;
    for (int i = 0; i < LINE_SEGS; i++)
        Text_Line(sLnX[i], sLnY[i], sLnX[i + 1], sLnY[i + 1], TC_CLEAR);
    sLnShown = false;
}

// the reel's rim: gold, green while the fish is in the bar and the reel winds, red when the line is near breaking
static void ReelTone(int tone)
{
    static const u16 kTone[3][3] = { { RGB15(31, 28, 16), RGB15(28, 21, 6), RGB15(18, 12, 3) },
                                     { RGB15(24, 31, 18), RGB15(11, 25, 9), RGB15(4, 14, 6) },
                                     { RGB15(31, 24, 18), RGB15(30, 9, 6), RGB15(17, 3, 4) } };
    if (tone == sReelTone)
        return;
    sReelTone = tone;
    for (int k = 0; k < 3; k++)
        SubGfx_UiColor(UISPR_REEL, REEL_RIM_COL + k, kTone[tone][k]);
}

static void ReelDraw(bool hold)
{
    // the rod: bow from tension and the fish's tugs, up as the meter fills, a shake near breaking, a pull while winding
    int bend = clamp_s32((sTen * (ROD_BEND_N - 1) + 127) / 255 + sKick / 64, 0, ROD_BEND_N - 1);
    if (sCatch)
        bend = 0;
    sHold += ((hold ? 16 : 0) - sHold) / 4;
    int rx = RR_X + sHold / 8 - sKick / 24;
    int ry = RR_Y + 8 - clamp_s32(sProg, 0, 1000) * 8 / 1000 + sKick / 24 - (sCatch ? (CATCH_LIFT - sCatch) / 3 : 0);
    if (sTen > 200 && !sCatch) {
        rx += (sT & 2) ? 1 : 0;
        ry += (sT & 4) ? 1 : 0;
    }
    SubGfx_UiFrame(UISPR_ROD_BEND_T, bend);
    SubGfx_UiFrame(UISPR_ROD_BEND_B, bend);
    SubGfx_UiEx(OAM_RROD, UISPR_ROD_BEND_T, rx, ry, 2, false, true);
    SubGfx_UiEx(OAM_RROD + 1, UISPR_ROD_BEND_B, rx, ry + 64, 2, false, true);
    int tx = rx + kRodTips[bend][0], ty = ry + kRodTips[bend][1];

    // the line: a curve from the tip to the fish that sags under its own weight when slack, straight when taut
    int ex = LINE_X, ey = sCatch ? sFish - (CATCH_LIFT - sCatch) * 2 : sFish;
    int len = abs_s32(tx - ex) + abs_s32(ty - ey);
    int sag = (255 - sTen) * (len / 4 > 28 ? 28 : len / 4) / 255;
    int cx = (tx + ex) / 2, cy = (ty + ey) / 2 + sag;
    LineErase();
    for (int i = 0; i <= LINE_SEGS; i++) {             // quadratic Bezier tip -> (cx, cy) -> water
        int a = LINE_SEGS - i, b = i, n2 = LINE_SEGS * LINE_SEGS;
        sLnX[i] = (s16)((a * a * tx + 2 * a * b * cx + b * b * ex) / n2);
        sLnY[i] = (s16)((a * a * ty + 2 * a * b * cy + b * b * ey) / n2);
    }
    for (int i = 0; i < LINE_SEGS; i++)
        Text_Line(sLnX[i], sLnY[i], sLnX[i + 1], sLnY[i + 1], sTen > 200 ? TC_WHITE : TC_MUTED);
    sLnShown = true;

    // the reel: winds while held (clockwise), coasts to a stop, slips backwards while the fish takes line
    int want = sCatch ? -30 : hold ? -21 :   // 1.5x quicker
                                                                     (abs_s32(sFishT - sFish) > 8 && sTen > 90 ? 5 : 0);
    sReelV += (want - sReelV) / 4 + (want < sReelV ? -(want != sReelV) : (want != sReelV));
    sReelA = (sReelA + sReelV + 360) % 360;
    int pulse = 244 + abs_s32(sReelV) / 3 + (sKick > 40 ? 5 : 0);      // it swells a little as it winds and at a tug
    SubGfx_UiSpin(OAM_REEL, UISPR_REEL, REEL_CX, REEL_CY, MX_REEL, sReelA, pulse > 256 ? 256 : pulse, 1, true);
    if (sT)
        ReelTone(sCatch ? 0 : sTen > 200 ? 2 : hold && sFish >= FX_INT(sZone) && sFish <= FX_INT(sZone) + sZoneH ? 1 : 0);
}

static void ReelBegin(void)
{
    sT = 0;
    sZoneH = clamp_s32(30 + gLife.level[LIFE_FISHING] / 2, 30, 48);
    sZoneH = clamp_s32(sZoneH * Life_ToolKnob(LIFE_FISHING, LTK_BAR) / 100, 20, RL_H - 8);   // the rod (life.h)
    sReelGain = 7 * Life_ToolKnob(LIFE_FISHING, LTK_REEL);
    sReelAcc = 0;
    sZone = FX_FROM(RL_Y + RL_H - sZoneH);
    sZoneV = 0;
    sFish = sFishT = RL_Y + RL_H / 2;
    sFishTimer = 0;
    sProg = 300;
    sIn = 0;
    sTen = 60;
    sKick = sReelA = sReelV = sCatch = sCatchScore = 0;
    sHold = 0;
    sReelTone = -1;
    gMgTwin = false;
    sLnShown = false;
    Text_SetRectDark(8, 8, 23, 12, true);           // the bright inks over the water: the line and the drops
    Mg_ChipsReset(RL_X + RL_W + 2, 248, 186);
    // scene: the rod (generated art: 64x64 sprites under the text layer, turned about the butt), the line from its
    // tip on the text layer, the reel beside the track (ReelDraw)
    ReelDraw(false);
    // the bar kit: the track is a deep wooden well of water, its well exactly the logic's
    // RL_Y..RL_Y + RL_H under the fish; the catch meter a glass tube beside it
    int bfx, bfy, wx, wy, ww, wh;
    SubGfx_GaugeBox(BAR_REEL_TRACK, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(G_TRACK, BAR_REEL_TRACK, RL_X + 3 - wx, RL_Y - wy);
    SubGfx_GaugeSeg(G_TRACK, 0, 0, 1000, BTONE_DEEP);
    SubGfx_GaugeBox(BAR_REEL_METER, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(G_METER, BAR_REEL_METER, PR_X + 5 - (wx + ww / 2), RL_Y + RL_H / 2 - (wy + wh / 2));
}

static int ReelUpdate(const UiTouch *t)
{
    sT++;
    Mg_ChipsUndraw();
    if (sCatch) {                                   // the catch: the rod lifts it clear, then the game ends
        ReelDraw(false);
        Mg_ChipsTick();
        if (--sCatch == 0) {
            LineErase();
            Mg_ChipsUndraw();
            return sCatchScore;
        }
        return -1;
    }
    bool hold = t->held && t->y >= MG_AREA_Y;
    sZoneV += hold ? (gMgVariant == 2 ? -80 : -90) : (gMgVariant == 2 ? 105 : 75);   // Heavy: sinks harder
    sZoneV = sZoneV * 15 / 16;
    sZone += sZoneV;
    s32 lo = FX_FROM(RL_Y), hi = FX_FROM(RL_Y + RL_H - sZoneH);
    if (sZone < lo) { sZone = lo; sZoneV = 0; }
    if (sZone > hi) { sZone = hi; sZoneV = 0; }
    // the fish darts between random targets; harder fish move further and faster
    if (--sFishTimer <= 0) {
        int range = 20 + gMgDifficulty * 18;
        sFishT = clamp_s32(sFish + (int)Rng_Range(range * 2 + 1) - range, RL_Y + 6, RL_Y + RL_H - 6);
        sFishTimer = 20 + (int)Rng_Range(70 - gMgDifficulty * 10);
        if (gMgVariant == 1 && Rng_Range(3) == 0) {     // Feisty: a sudden dash to the far end
            sFishT = sFish < RL_Y + RL_H / 2 ? RL_Y + RL_H - 8 : RL_Y + 8;
            sFishTimer = 30;
            Sfx_Mg(MGS_THRASH);
        }
        if (abs_s32(sFishT - sFish) > 24)
        {
            sKick = 16 * 6;                             // a dart tugs the rod tip down and splashes
            Mg_Chips(LINE_X + 3, sFish, 6, true, kDrops);
        }
    }
    sKick = sKick * 7 / 8;
    int step = 1 + gMgDifficulty / 2 + (gMgVariant == 1 && abs_s32(sFishT - sFish) > 40 ? 2 : 0);
    if (sFish < sFishT) sFish += sFish + step > sFishT ? sFishT - sFish : step;
    if (sFish > sFishT) sFish -= sFish - step < sFishT ? sFish - sFishT : step;
    int zt = FX_INT(sZone);
    bool in = sFish >= zt && sFish <= zt + sZoneH;
    static bool sWasIn;
    if (sWasIn && !in) {
        Sfx_Mg(MGS_THRASH);                         // it breaks out of the bar: a splash
        Mg_Chips(LINE_X + 3, sFish, 8, true, kDrops);
    }
    sWasIn = in;
    sIn += in;
    if (in) {                                       // the rod's catch-meter rate (life.h; 7 a frame with no tool)
        sReelAcc += sReelGain;
        sProg += sReelAcc / 100;
        sReelAcc %= 100;
    } else
        sProg -= 3 + gMgDifficulty;
    // line tension: reeling, the fish swimming (harder the further it's going), the fish out of the bar
    int ten = (hold ? 130 : 45) + clamp_s32(abs_s32(sFishT - sFish), 0, 40) * 2 + (in ? 0 : 55);
    ten = clamp_s32(ten, 0, 255);
    sTen += (ten - sTen) / 6 + (ten > sTen ? 1 : ten < sTen ? -1 : 0);
    sTen = clamp_s32(sTen, 0, 255);
    if (sTen > 200 && (sT & 15) == 0)
        Mg_Chips(LINE_X + 3, sFish, 2, true, kDrops);
    ReelDraw(hold);
    Mg_ChipsTick();
    // (a reel sound, the line getting tense) the ratchet clicks each quarter turn of the reel, so it
    // ticks as fast as the reel spins (and slowly while the fish takes line); near breaking, the line sings
    static int sNotch;
    sNotch += abs_s32(sReelV);
    if (sNotch >= 90) {
        sNotch -= 90;
        Sfx_Mg(MGS_REEL);
    }
    if (sTen > 200)
        Sfx_Mg(MGS_TAUT);
    // draw: the green bar on the track (per mille from the bottom), the fish icon over it, the catch meter
    SubGfx_GaugeSeg(G_TRACK, 1, (RL_Y + RL_H - zt - sZoneH) * 1000 / RL_H, (RL_Y + RL_H - zt) * 1000 / RL_H,
                    in ? BTONE_GREEN : BTONE_PALE);
    SubGfx_SetCell(1, gMgItem, RL_X + 3, sFish - 8, false);
    if ((sT & 1) == 0)
        SubGfx_GaugeFill(G_METER, clamp_s32(sProg, 0, 1000), sProg > 700 ? BTONE_GOLD : BTONE_GREEN);
    if (sProg >= 1000) {
        Sfx_Mg(MGS_CATCH);
        sCatchScore = sIn * 100 / sT >= 85 ? 100 : 70;  // (scored here, as before; the lift is only for show)
        gMgTwin = sIn == sT && Life_ToolKnob(LIFE_FISHING, LTK_TWIN);   // (fork CC) Tidewife's Rod: a perfect reel
        if (gMgTwin)
            gMgNote = "Two on the line.";
        sCatch = CATCH_LIFT;
        Mg_Chips(LINE_X + 3, sFish, 12, true, kDropsGold);
        return -1;
    }
    if (sProg <= 0) {
        Sfx_Mg(MGS_ESCAPE);
        gMgNote = "The line went slack.";
        LineErase();
        Mg_ChipsUndraw();
        return 0;
    }
    return -1;
}

static const char *const kReelV[] = { "", "Feisty", "Heavy" };
static const char *const kReelH[] = { "", "This fish likes to make a dash for the far end!", "The green bar sinks faster than usual." };
const MgGame gMgReel = { "Reel", "Hold to raise the green bar and let go to drop it. Keep the fish inside the bar to fill the meter and land your catch!", ReelBegin, ReelUpdate, 3, kReelV, kReelH };

// ================================================================== mine
// Mining: the boulder fills the middle of the screen (96x96 over four sprites,
// tools/life_art.py); its ore flecks take the colour of the ore you found. A glint flashes on the rock
// where a seam shows: tap it before it fades and the pickaxe swings in and bites there, chips fly, the
// rock jolts. The rock cracks as the strikes add up, and splits open on the last one. Taps on dull rock
// swing too but don't count.
// The glint:
// it was a 1 px star in the text layer's parchment ink (dark brown
// on the stone). Now the ore's own icon (cell MR_GLINT_CELL) shows on the seam, on a dark disc with a four-point
// star behind it (UISPR_GLINT, tools/life_art.py glint_frames): white -> the ore's light / body tones (gGatherTint,
// like the flecks), every ray rimmed in near-black. It flashes a ring as it appears, twinkles, then fades: the
// rays go, then the icon shrinks to a small star. A Rich vein glint's star is gold.

#define MR_X 64                     // the boulder's 96x96 cell
#define MR_Y 64                     // (lowered 7 px; the scene reaches y 159 for it, so it still stands in it)
#define MR_PICK_X 172               // where the pickaxe waits, beside the rock
#define MR_PICK_Y 81
#define OAM_PICK MG_OAM_FIRST       // in front of the rock (lower id)
#define OAM_ROCK (MG_OAM_FIRST + 1) // 4
#define OAM_GLINT MG_OAM_X_FIRST    // prio 1 over the rock (prio 2), behind the icon cell (lower OAM id, same prio)
#define MR_GLINT_CELL 3             // the ore icon on the glint (cell 1: the ore in the footer, 2: the split rock's ore)
enum { GLF_FADE, GLF_TWINKLE_A, GLF_TWINKLE_B, GLF_FLASH };   // UISPR_GLINT frames
static const u8 kSpotX[ROCK_SPOTS] = ROCK_SPOT_XS, kSpotY[ROCK_SPOTS] = ROCK_SPOT_YS;
static const u8 kRockPart[4][3] = { { UISPR_ROCK_TL, 0, 0 }, { UISPR_ROCK_TR, 64, 0 },
                                    { UISPR_ROCK_BL, 0, 64 }, { UISPR_ROCK_BR, 64, 64 } };
// the swing: pick frame per step (0 rest, 1 wind-up, 2/3 smear, 4 impact, 5 rebound)
static const u8 kPickSwing[] = { 1, 1, 2, 3, 4, 4, 4, 5, 5, 5 };
#define PICK_STEPS ((int)sizeof kPickSwing)
#define PICK_HIT_STEP 4

static s8 sLit;                     // spot glinting now, -1 none
static int sLitT, sLitT0, sHits, sNeed, sGap;
static bool sRich;                  // Rich vein: this glint counts twice
static u8 sPickAnim, sShake, sStage, sMineEnd;
static s16 sPickX, sPickY;          // where the swing lands (screen)
static bool sPickHit, sBroken;

// The star's colours: the ore's tones (from its icon, like the rock's flecks), or gold on a Rich vein glint.
// Set after the sprite is loaded / its frame uploaded (loading writes the file's palette over the bank).
static void MineGlintTint(void)
{
    static const u16 kGold[3] = { RGB15(31, 29, 17), RGB15(30, 23, 5), RGB15(18, 12, 1) };
    for (int k = 0; k < 3; k++)
        SubGfx_UiColor(UISPR_GLINT, GLINT_ORE_COL + k,
                       sRich || gMgGather < 0 ? kGold[k] : gGatherTint[gMgGather][k]);
}

// Each frame while a spot is lit: a ring flashes out as it appears, the star twinkles (long + rays / long
// diagonals), then over its last frames the rays go and the icon gives way to a small star.
static void MineGlint(void)
{
    if (sLit < 0)
        return;
    int x = MR_X + kSpotX[sLit], y = MR_Y + kSpotY[sLit];
    int age = sLitT0 - sLitT;
    bool icon = sLitT >= 4, star = sLitT >= 8 || sLitT < 4;
    int f = sLitT < 4 ? GLF_FADE : age < 6 ? GLF_FLASH : ((sT >> 2) & 1) ? GLF_TWINKLE_B : GLF_TWINKLE_A;
    if (star) {
        SubGfx_UiFrame(UISPR_GLINT, f);
        if (age == 0)
            MineGlintTint();
    }
    SubGfx_UiEx(OAM_GLINT, UISPR_GLINT, x - GLINT_C, y - GLINT_C, 1, false, star);
    if (icon)
        SubGfx_SetCell(MR_GLINT_CELL, gMgItem, x - 8, y - 8, false);
    else
        SubGfx_HideCell(MR_GLINT_CELL);
}

static void MineGlintOff(void)
{
    SubGfx_UiEx(OAM_GLINT, UISPR_GLINT, 0, 0, 1, false, false);
    SubGfx_HideCell(MR_GLINT_CELL);
    sLit = -1;
}

static void MineDraw(void)
{
    int step = sPickAnim ? PICK_STEPS - sPickAnim : -1;
    int sh = sShake ? ((sShake & 1) ? 1 : -1) : 0;
    for (int i = 0; i < 4; i++)
        SubGfx_UiEx(OAM_ROCK + i, kRockPart[i][0], MR_X + kRockPart[i][1] + sh, MR_Y + kRockPart[i][2], 2, false, !sBroken);
    SubGfx_UiFrame(UISPR_PICK, step >= 0 ? kPickSwing[step] : 0);
    // The pick hangs ~50 px above its point: on a glint high on the rock its wind-up reached the title row
    // and the header (open art bug). The title row hides prop sprites (minigame.c's window 1), and
    // a pose whose top would rise past it is drawn that much lower: only the wind-up / first smear frames of
    // the two top spots, which never touch the rock anyway; the impact pose always lands on the glint.
    if (step >= 0) {
        static const u8 kTop[PICK_FRAMES] = PICK_TOP_ROWS;
        int f = kPickSwing[step], y = sPickY - PICK_TIP_Y;
        if (y + kTop[f] < MG_TITLE_Y && f != PICK_IMPACT_FRAME)
            y = MG_TITLE_Y - kTop[f];
        SubGfx_UiEx(OAM_PICK, UISPR_PICK, sPickX - PICK_TIP_X, y, 2, false, true);
    }
    else                                            // waiting beside the rock: a small breath in the arm
        SubGfx_UiEx(OAM_PICK, UISPR_PICK, MR_PICK_X, MR_PICK_Y - (((sT >> 4) & 3) == 0), 2, false, true);
}

static void MineStage(int stage)
{
    if (stage == sStage)
        return;
    sStage = (u8)stage;
    for (int i = 0; i < 4; i++)
        SubGfx_UiFrame(kRockPart[i][0], stage);
}

static void MineBegin(void)
{
    sT = 0;
    sLit = -1;
    sHits = 0;
    sNeed = 10 + gMgDifficulty * 2 - (gMgVariant == 1 ? 3 : 0);
    sGap = 20;
    sPickAnim = sShake = sMineEnd = 0;
    sStage = 0;
    sBroken = false;
    Mg_ChipsReset(8, 248, 157);
    MineDraw();
    for (int i = 0; i < 4; i++)
        SubGfx_UiFrame(kRockPart[i][0], 0);
    if (gMgGather >= 0)                             // the flecks in the stone take the ore's colour
        for (int k = 0; k < 3; k++)
            SubGfx_UiColor(UISPR_ROCK_TL, ROCK_ORE_COL + k, gGatherTint[gMgGather][k]);
    if (gMgItem != ITEM_NONE)
        SubGfx_SetCell(1, gMgItem, 120, 166, false);
}

static int MineUpdate(const UiTouch *t)
{
    static const u8 kStone[] = { TC_MUTED, TC_WHITE, TC_CHIP_EDGE, TC_MUTED };
    static const u8 kOre[] = { TC_GOLD, TC_WHITE, TC_LEGEND, TC_GOLD };
    char b[24];
    sT++;
    if (gMgItem == ITEM_NONE) {
        gMgNote = "No ore you can work here yet.";
        return 0;
    }
    if (!sMineEnd) {
        if (sLit < 0) {
            if (--sGap <= 0) {
                sLit = (s8)Rng_Range(ROCK_SPOTS);
                // (feel pass) floored: d5 Quick gave 12 frames, under the ~20 a stylus needs to reach a
                // random spot. Now 30 at the least (Quick 24); the pickaxe still stretches it
                int life = (50 - gMgDifficulty * 6) * (gMgVariant == 1 ? 6 : 10) / 10, floor = gMgVariant == 1 ? 24 : 30;
                sLitT = sLitT0 = (life < floor ? floor : life) * Life_ToolKnob(LIFE_MINING, LTK_GLINT) / 100;   // Quick: shorter glints; the pickaxe (life.h)
                sRich = gMgVariant == 2 && Rng_Range(3) == 0;
                MineGlint();
            }
        } else if (--sLitT <= 0) {
            MineGlintOff();
            sGap = 8 + (int)Rng_Range(14);
        } else {
            MineGlint();
        }
        if (t->down && Ui_In(t->x, t->y, MR_X, MR_Y + 8, 96, 90)) {
            sPickHit = sLit >= 0 && abs_s32(t->x - (MR_X + kSpotX[sLit])) <= 14
                                 && abs_s32(t->y - (MR_Y + kSpotY[sLit])) <= 12;
            if (sPickHit) {                         // counted now (the tap is what's timed); the swing shows it
                sPickX = (s16)(MR_X + kSpotX[sLit]);
                sPickY = (s16)(MR_Y + kSpotY[sLit]);
                sHits += (sRich ? 2 : 1) * Life_ToolKnob(LIFE_MINING, LTK_HITS);   // the pickaxe (life.h)
                MineGlintOff();
                sGap = 6 + (int)Rng_Range(10);
                if (sHits >= sNeed)
                    sMineEnd = 1;                   // the strike that splits it
            } else {
                sPickX = (s16)clamp_s32(t->x, MR_X + 10, MR_X + 80);
                sPickY = (s16)clamp_s32(t->y, MR_Y + 18, MR_Y + 88);
            }
            sPickAnim = (u8)PICK_STEPS;
        }
        if (sT >= 600 && !sMineEnd) {
            sMineEnd = 2;                           // out of time
            MineGlintOff();
        }
    }
    if (sPickAnim && PICK_STEPS - sPickAnim == PICK_HIT_STEP) {      // the pick lands
        sShake = sPickHit ? 5 : 2;
        ChipsSpawn(sPickX, sPickY, sPickHit ? 6 : 2, true, sPickHit ? kOre : kStone);
        Sfx_Mg(sPickHit ? MGS_PICK : MGS_THUD);         // a ring on the seam, a dull knock on bare rock
        if (sPickHit)
            MineStage(sHits * 3 / sNeed > 2 ? 2 : sHits * 3 / sNeed);
        if (sMineEnd == 1) {                        // split: the rock falls apart, the ore is left
            sBroken = true;
            ChipsSpawn(MR_X + 48, MR_Y + 56, LG_CHIPS, true, kStone);
            SubGfx_SetCell(2, gMgItem, MR_X + 40, MR_Y + 70, false);
            gMgNote = "The rock splits open!";
            Sfx_Mg(MGS_CRACK);
        }
    }
    bool flying = ChipsUpdate();
    MineDraw();
    if (sPickAnim)
        sPickAnim--;
    if (sShake)
        sShake--;
    if ((sT & 7) == 0) {
        int left = (600 - sT) / 60;
        snprintf(b, sizeof b, "%d/%d  %ds", sHits > sNeed ? sNeed : sHits, sNeed, left < 0 ? 0 : left);
        Text_FillRect(150, 166, 90, 12, TC_CLEAR);
        Text_Draw(150, 166, b, left < 3 && sHits < sNeed ? TC_RED : TC_WHITE);
    }
    if (sMineEnd && !sPickAnim && !flying) {
        if (sMineEnd == 1 || (sMineEnd >= 3 && sMineEnd < 24)) {   // hold a beat on the ore before the result
            sMineEnd = sMineEnd == 1 ? 3 : (u8)(sMineEnd + 1);
            return -1;
        }
        return clamp_s32(sHits * 100 / sNeed, 0, 100);
    }
    return -1;
}

static const char *const kMineV[] = { "", "Quick", "Rich vein" };
static const char *const kMineH[] = { "", "The glints fade faster, but you need fewer hits.", "Gold glints count twice!" };
const MgGame gMgMine = { "Mine", "Tap the glints as they flash on the rock, before they fade away. Hit enough of them in time and the rock splits open! Tapping dull rock does nothing.", MineBegin, MineUpdate, 3, kMineV, kMineH };

// ================================================================== log
// Logging (Fantasy Life woodcutting): the axe hovers beside the trunk, riding up and down, its blade at the
// height it will bite; tap when it is level with the glowing notch to lock the aim, then tap again on
// the power meter. Cut depth = aim (on the notch / near) x power. 8 swings to fell the tree. The art (tools/life_art.py): a stretch of
// pine or birch trunk (picked per chop) as a tall column filling the play area, under the text layer so
// the notch and cuts draw over it; the axe is 96x96 poses over four sprites.

#define LG_TX 64                                // trunk column (32x96): right of the power gauge
#define LG_TY MG_AREA_Y                         // under the hint line (the trunk used to cover its last rows)
#define LG_X0 (LG_TX + kTrunkX0[sTree])         // trunk columns on screen
#define LG_X1 (LG_TX + kTrunkX1[sTree])
#define LG_Y0 (LG_TY + 6)                       // where the axe can aim
#define LG_Y1 (LG_TY + 96 - 6)
#define LG_SWINGS 8
#define OAM_TREE MG_OAM_FIRST                   // 2: top + bottom
#define OAM_AXE  (MG_OAM_FIRST + 2)             // 4: the axe's parts

static const u8 kTrunkX0[TREE_COUNT] = TREE_TRUNK_X0S, kTrunkX1[TREE_COUNT] = TREE_TRUNK_X1S;
static const u8 kAxePart[4][3] = { { UISPR_AXE_TL, 0, 0 }, { UISPR_AXE_TR, 64, 0 },     // sprite, x, y in the cell
                                   { UISPR_AXE_BL, 0, 64 }, { UISPR_AXE_BR, 64, 64 } };

static int sTreeHp, sSwings, sNotch, sHitSum, sUsed;
static s8 sNDir;                    // Moving notch: which way the notch slides
static s32 sMark;
static s8 sMDir;
static u8 sTree, sAxeAnim, sCutQ, sCutPending;
static int sAxeY;                   // the height the swing was aimed at (held while it plays)

// The axe hovers level, blade at the aim height a little off the bark (the rebound pose, pulled back);
// a tap winds it up and swings it in. Steps: axe frame (0 rest, 1 wind-up, 2/3 smear, 4 impact, 5 rebound),
// and how far right of the bite point it sits.
typedef struct { u8 frame, dx; } AxeStep;
static const AxeStep kAxeSwing[] = { {1, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {4, 0}, {4, 0},
                                     {5, 2}, {5, 5}, {5, 8}, {5, 10} };
#define AXE_STEPS ((int)(sizeof kAxeSwing / sizeof *kAxeSwing))
#define AXE_IMPACT 4                // step where the blade lands (the cut appears, the trunk shakes)
#define AXE_HOVER_DX 12

// The notch (no flat brown band): the bark itself lights up. Window 0 covers the notch
// and the hardware brightens the sprites inside it (the trunk), pulsing; outside, nothing changes.
static void LogNotch(bool show)
{
    if (show) {
        Ui_SubWindow(0, (u16)((LG_X0 << 8) | (LG_X1 + 1)), (u16)((sNotch << 8) | (sNotch + 8)));
        REG_WININ_SUB = (u16)((REG_WININ_SUB & 0xFF00) | 0x3F);    // inside: every layer + the colour effect (keep window 1's)
        REG_WINOUT_SUB = 0x1F;                                  // outside: every layer, no effect
        REG_BLDCNT_SUB = BLEND_FADE_WHITE | BLEND_SRC_SPRITE;
        REG_DISPCNT_SUB |= DISPLAY_WIN0_ON;
    } else {
        REG_DISPCNT_SUB &= ~DISPLAY_WIN0_ON;
        REG_BLDCNT_SUB = 0;
    }
}

static void LogNotchPulse(u16 t)
{
    int k = t & 31;
    REG_BLDY_SUB = (u16)(4 + (k < 16 ? k : 31 - k) / 3);       // 4..9 / 16 toward white
}

static void LogMarker(int y, bool show)
{
    for (int c = 0; c < 4; c++)                               // a small tick on the bark edge at the aim height
        Text_FillRect(LG_X1 + 2 + c, y - (3 - c) / 2, 1, 1 + (3 - c) / 2 * 2, show ? TC_WHITE : TC_CLEAR);
}

// Power meter: once the aim is locked, the axe draws back while this fills and drains;
// the second tap sets the swing's power. The band at the top is full power.
#define PM_X 12                     // the gauge's frame (16 x 74, bar kit power_wood): (right-handed,
                                    // the stylus hides the right) on the left, left of the tree
#define PM_Y 72
#define PM_FULL 88                  // pct at or above = full power
#define G_POWER 0                   // gauges
#define G_TREE  1
enum { LP_AIM, LP_POWER };
static u8 sLogPhase;
static int sPow, sPDir, sDrawnPow;

static void LogMeter(int pct)
{
    if (pct == sDrawnPow)
        return;
    sDrawnPow = pct;
    // the bar kit (was a glossy fill sprite in a 1 px text-layer frame): a wooden gauge filling
    // gold, green once it's in the full-power zone, which is marked beside it
    SubGfx_GaugeFill(G_POWER, pct * 10, pct >= PM_FULL ? BTONE_GREEN : BTONE_GOLD);
    SubGfx_GaugeSide(G_POWER, 0, PM_FULL * 10, 1000, BTONE_GREEN);
}

// Splinters (no gash on the bark, "little splinters coming off"): on impact a few wood
// chips fly off the bark toward the axe side, arc and drop (ChipsSpawn / ChipsUpdate, shared with Mine).
static const u8 kWoodChip[] = { TC_CHIP_EDGE, TC_GOLD, TC_LEGEND, TC_CHIP_EDGE };

static void LogDraw(void)
{
    int step = sAxeAnim ? AXE_STEPS - sAxeAnim : -1;
    int frame = step >= 0 ? kAxeSwing[step].frame : sLogPhase == LP_POWER ? 1 : 5;   // charging: drawn back
    int dx = step >= 0 || sLogPhase == LP_POWER ? (step >= 0 ? kAxeSwing[step].dx : 0) : AXE_HOVER_DX;
    int shake = step == AXE_IMPACT || step == AXE_IMPACT + 2 ? -1 : step == AXE_IMPACT + 1 ? 1 : 0;
    SubGfx_UiEx(OAM_TREE, UISPR_TRUNK1_TOP + 2 * sTree, LG_TX + shake, LG_TY, 2, false, true);
    SubGfx_UiEx(OAM_TREE + 1, UISPR_TRUNK1_BOT + 2 * sTree, LG_TX + shake, LG_TY + 64, 2, false, true);
    int locked = step >= 0 || sLogPhase == LP_POWER;
    int x = LG_X1 + 1 - AXE_BITE_X + dx, y = (locked ? sAxeY : FX_INT(sMark)) - AXE_BITE_Y;
    for (int i = 0; i < 4; i++) {
        SubGfx_UiFrame(kAxePart[i][0], frame);
        SubGfx_UiEx(OAM_AXE + i, kAxePart[i][0], x + kAxePart[i][1], y + kAxePart[i][2], 2, false, true);   // under the text: the hint stays readable at the top of the swing
    }
}

static void LogNewNotch(void)
{
    sNotch = LG_Y0 + (int)Rng_Range(LG_Y1 - LG_Y0 - 8);
}

static void LogBegin(void)
{
    sT = 0;
    sTreeHp = 100;
    sSwings = LG_SWINGS;
    sHitSum = sUsed = 0;
    sAxeAnim = sCutPending = 0;
    sLogPhase = LP_AIM;
    sPow = 0;
    sPDir = 1;
    sDrawnPow = -1;
    Mg_ChipsReset(PM_X + 20, 256, 166);
    int bfx, bfy, wx, wy, ww, wh;
    SubGfx_GaugeBox(BAR_POWER_WOOD, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(G_POWER, BAR_POWER_WOOD, PM_X - bfx, PM_Y - bfy);
    SubGfx_GaugeOpen(G_TREE, BAR_WOOD_H64, 8, 171);
    sMark = FX_FROM(LG_Y0);
    sMDir = 1;
    sNDir = 1;
    sTree = (u8)Rng_Range(TREE_COUNT);
    LogNewNotch();
    LogNotch(true);
    LogMeter(0);
    LogDraw();
    if (gMgItem != ITEM_NONE)
        SubGfx_SetCell(1, gMgItem, 228, 150, false);
}

static int LogUpdate(const UiTouch *t)
{
    char b[24];
    sT++;
    LogNotchPulse(sT);
    bool tap = t->down && t->y >= MG_AREA_Y && sSwings > 0 && !sAxeAnim;
    if (sAxeAnim)
        sAxeAnim--;
    if (sLogPhase == LP_AIM && !sAxeAnim) {
        int old = FX_INT(sMark);
        sMark += sMDir * (FX_ONE * (14 + 4 * gMgDifficulty) / 10);
        if (FX_INT(sMark) >= LG_Y1) { sMark = FX_FROM(LG_Y1); sMDir = -1; }
        if (FX_INT(sMark) <= LG_Y0) { sMark = FX_FROM(LG_Y0); sMDir = 1; }
        LogMarker(old, false);
        LogMarker(FX_INT(sMark), true);
        if (gMgVariant == 1 && (sT & 3) == 0) {     // Moving notch: it creeps up and down the trunk
            LogNotch(false);
            sNotch += sNDir;
            if (sNotch < LG_Y0 || sNotch > LG_Y1 - 8)
                sNDir = (s8)-sNDir;
            LogNotch(true);
        }
        if (tap) {                                  // 1st tap: lock the height, judged against the notch now
            int d = abs_s32(FX_INT(sMark) - (sNotch + 4)) * 100 / Life_ToolKnob(LIFE_LOGGING, LTK_NOTCH);   // the axe (life.h)
            sCutQ = (u8)(gMgVariant == 2 ? (d <= 2 ? 100 : d <= 4 ? 60 : d <= 8 ? 25 : 0)    // Gnarled: tighter,
                                         : (d <= 3 ? 100 : d <= 7 ? 60 : d <= 12 ? 25 : 0));  // but deep cuts bite harder
            sAxeY = FX_INT(sMark);
            sLogPhase = LP_POWER;
            Sfx_Mg(MGS_LOCK);                       // the height locked: a tick
            sPow = 0;
            sPDir = 1;
            tap = false;
        }
    }
    if (sLogPhase == LP_POWER) {
        int sp = 3 + gMgDifficulty + (gMgVariant == 2 ? 2 : 0);       // Gnarled: a faster meter
        sPow += sPDir * sp;
        if (sPow >= 100) { sPow = 100; sPDir = -1; }
        if (sPow <= 0) { sPow = 0; sPDir = 1; }
        LogMeter(sPow);
        if (tap) {                                  // 2nd tap: power, and the swing (from the smear: it's drawn back)
            sCutPending = (u8)(sPow >= PM_FULL ? 100 : 40 + sPow * 50 / PM_FULL);   // power multiplier %
            sLogPhase = LP_AIM;
            sAxeAnim = (u8)(AXE_STEPS - 2);
            sSwings--;
            sUsed++;
        }
    }
    if (sCutPending && AXE_STEPS - sAxeAnim >= AXE_IMPACT) {
        int q = sCutQ, mult = sCutPending;
        sCutPending = 0;
        int dmg = (q ? 8 + q * (gMgVariant == 2 ? 32 : 22) / 100 : 3) * mult / 100;
        dmg = dmg * Life_ToolKnob(LIFE_LOGGING, LTK_CUT) / 100;   // the axe (life.h)
        sTreeHp -= dmg > 1 ? dmg : 1;
        int v = q * mult / 100;                      // aim x power
        Sfx_Mg(sTreeHp <= 0 ? MGS_TIMBER : v >= 25 ? MGS_AXE : MGS_DULL);   // the axe bites; the last one fells it
        sHitSum += v;
        LogNotch(false);
        ChipsSpawn(LG_X1 + 1, sAxeY, v >= 60 ? 7 : v >= 25 ? 5 : 3, false, kWoodChip);   // better cuts throw more chips
        LogNewNotch();
        LogNotch(true);
        LogMeter(0);
    }
    bool flying = ChipsUpdate();
    LogDraw();
    if ((sT & 3) == 0) {
        SubGfx_GaugeFill(G_TREE, sTreeHp * 10, BTONE_ORANGE);
        snprintf(b, sizeof b, "Swings %d", sSwings);
        Text_FillRect(78, 168, 56, 12, TC_CLEAR);   // by its bar, off the right where the stylus is
        Text_Draw(78, 168, b, sSwings > 2 ? TC_WHITE : TC_RED);
    }
    if (gMgItem == ITEM_NONE) {
        gMgNote = "No timber you can work here yet.";
        return 0;
    }
    if (sAxeAnim || sCutPending || flying)          // let the swing (and its chips) finish before the result
        return -1;
    if (sTreeHp <= 0) {
        gMgNote = "Timber!";
        return clamp_s32(40 + sHitSum / (sUsed ? sUsed : 1) * 60 / 100, 40, 100);
    }
    if (sSwings <= 0)
        return clamp_s32((100 - sTreeHp) * 40 / 100, 0, 39);
    return -1;
}

static const char *const kLogV[] = { "", "Moving notch", "Gnarled" };
static const char *const kLogH[] = { "", "The notch slides up and down the trunk.", "The notch is smaller and the meter is faster, but good cuts go deeper." };
const MgGame gMgLog = { "Chop", "Tap when the axe lines up with the glowing notch, then tap again when the power meter reaches the line.", LogBegin, LogUpdate, 3, kLogV, kLogH };

// ================================================================== herb
// Herbs (careful pull): press on the plant and drag up slowly. Keep the pull speed in the
// green; too fast and the root snaps. Three plants per patch.
// The plants (tools/life_art.py): each is one 32x64 sprite, root and all, standing
// behind a strip of soil sprites (lower OAM ids, so the soil covers the root) and rising as you pull, so
// the root really comes up out of the ground. A snapped plant swaps to its cut-off top.
// Twists:
//   Loosen - the roots are packed in. Scrub the soil at a plant's foot with the trowel (side to side): the
//            ground cracks and clods fly, and the looser it gets the faster you may pull (the green on the
//            speed gauge grows). Pull it unloosened and only a very slow pull keeps the root.
//   Snip   - five stems: three ripe (bright, they gleam), two not yet (dull). Swipe the shears across a ripe
//            stem at its gold mark: a clean cut keeps the herb, a ragged one spoils it, and cutting an unripe
//            one costs points. Same time, same score per herb as a pull.

#define HB_SOIL 148
#define HB_CARD_X 8                    // the pull-speed card
#define HB_NEED 30                     // px of pull: the root is clear of the soil
#define OAM_HAND MG_OAM_FIRST          // the glove (Snip: the shears), in front of everything
#define OAM_TROWEL (MG_OAM_FIRST + 1)  // Loosen: the trowel, its blade in front of the soil where it digs
#define OAM_SOIL (MG_OAM_FIRST + 2)    // 4 x 64x32, in front of the plants
#define HB_HOVER 96                    // the open glove's palm, waiting over the plant to pull next
#define HB_GRIP 9                      // the fist closes on the stem this far above the soil
#define OAM_HERB MG_OAM_X_FIRST        // 3 (Snip: 5)
#define HB_TIME 840
enum { HBV_PULL, HBV_LOOSEN, HBV_SNIP };
static const s16 kHx[3] = { 92, 152, 212 };   // (right of the speed card, which is on the left now)
#define SNIP_N 5
static const s16 kSnx[SNIP_N] = { 32, 80, 128, 176, 224 };
static int sHerb, sPullP[3], sLastY, sSpd;
static u8 sHState[SNIP_N];             // 0 rooted, 1 pulled / clean cut, 2 snapped / ragged, 3 unripe cut
static u8 sHLook[SNIP_N];
static bool sGrab;
int gMgHerbPulled;

static const u8 kSoilChip[] = { TC_CHIP_EDGE, TC_CHIP_EDGE, TC_MUTED, TC_GOLD };

// The gloved hand (generated art; the grip pose is drawn from the open glove in tools/life_art.py):
// open, it hovers over the plant to pull next, bobbing; pressed, it closes on the stem and rises with it.
static void HerbHand(void)
{
    if (sHerb >= 3) {
        SubGfx_UiEx(OAM_HAND, UISPR_HAND, 0, 0, 2, false, false);
        return;
    }
    int y = sGrab ? HB_SOIL - HB_GRIP - sPullP[sHerb] : HB_HOVER + (((sT >> 4) & 1) ? 2 : 0);
    // open: the glove (fingers down); gripping: the fist seen from the side, wrapped round the stem (its own
    // sprite: the grip curled from the open glove read as a little figure in a hat)
    SubGfx_UiEx(OAM_HAND, sGrab ? UISPR_GRIP : UISPR_HAND, kHx[sHerb] - HAND_AT_X, y - HAND_AT_Y, 2, false, true);
}

static void HerbDraw(int i)
{
    int x = kHx[i], p = sPullP[i];
    u8 ui = (u8)(UISPR_HERB1 + 2 * sHLook[i] + (sHState[i] == 2));
    // snapped: the top comes away in your hand, a little higher than the pull got
    SubGfx_UiEx(OAM_HERB + i, ui, x - 16, HB_SOIL - HERB_SOIL_ROW - p - (sHState[i] == 2 ? 5 : 0), 2, false, true);
}

static void HerbDone(int i)
{
    int x = kHx[i], top = HB_SOIL - HERB_SOIL_ROW - sPullP[i];
    if (sHState[i] == 1) {                                       // whole: it gleams
        Sparkle(x - 12, top + 10, 3, TC_GOLD);
        Sparkle(x + 12, top + 22, 4, TC_GOLD);
        Sparkle(x + 9, HB_SOIL - 12, 3, TC_GOLD);
    } else {                                                     // snapped: the break, at the soil
        Text_FillRect(x - 5, HB_SOIL - 3, 4, 1, TC_RED);
        Text_FillRect(x + 2, HB_SOIL - 3, 4, 1, TC_RED);
        Text_FillRect(x - 3, HB_SOIL - 5, 2, 1, TC_RED);
        Text_FillRect(x + 2, HB_SOIL - 5, 2, 1, TC_RED);
    }
}

#define HB_LO 10                       // smoothed px/frame x16
#define HB_HI (52 - gMgDifficulty * 4)

// ---- Loosen
#define LOOSE_NEED 8                   // scrub strokes to free a root
static u8 sLoose[3];
static int sDigX, sDigLast, sDrawnHi;
static s8 sDigDir, sDigLean;
static bool sDigging;

static int HerbHiBase(void)
{
    if (gMgVariant != HBV_LOOSEN || sHerb >= 3)
        return HB_HI;
    int hi = HB_LO + 4 + (HB_HI + 16 - HB_LO - 4) * sLoose[sHerb] / LOOSE_NEED;
    return hi > 62 ? 62 : hi;
}

static int HerbHi(void)                // the pull speed that snaps the root (Loosen: grows as it loosens)
{
    int hi = HerbHiBase(), z = Life_ToolKnob(LIFE_HERBS, LTK_ZONE);   // the gloves (life.h)
    if (z == 100)
        return hi;
    hi = HB_LO + (hi - HB_LO) * z / 100;
    return hi > 62 ? 62 : hi;
}

static void HerbBands(void)
{
    int hi = HerbHi();
    if (hi == sDrawnHi)
        return;
    sDrawnHi = hi;
    SubGfx_GaugeSeg(0, 0, HB_LO * 1000 / 64, hi * 1000 / 64, BTONE_ZGREEN);
    SubGfx_GaugeSeg(0, 1, hi * 1000 / 64, 1000, BTONE_ZRED);
}

// A crack in the soil at a plant's foot (k-th of LOOSE_NEED, alternating sides, spreading out).
static void LooseCrack(int i, int k)
{
    static const s8 kOff[LOOSE_NEED] = { -5, 6, -10, 11, -15, 16, -20, 21 };
    int x = kHx[i] + kOff[k], s = kOff[k] < 0 ? -1 : 1;
    Text_FillRect(x, HB_SOIL + 1, 2, 2, TC_SHADOW);
    Text_FillRect(x + s, HB_SOIL + 3, 2, 2, TC_SHADOW);
    Text_FillRect(x + s * 2, HB_SOIL + 5, 1, 2 + (k & 1), TC_SHADOW);
    Text_FillRect(x - s, HB_SOIL, 2, 1, TC_GOLD);                   // a lit crumb lifted at the lip
}

static void TrowelDraw(const UiTouch *t)
{
    if (sHerb >= 3) {
        SubGfx_UiEx(OAM_TROWEL, UISPR_TROWEL, 0, 0, 2, false, false);
        return;
    }
    int x, y, f;
    if (sDigging && t->held) {                                     // in your hand, its point where you scrub
        x = t->x;
        y = t->y < HB_SOIL + 4 ? t->y : HB_SOIL + 4;
        f = sDigLean < 0 ? 0 : sDigLean > 0 ? 2 : 1;
    } else {                                                       // stuck in the ground beside the next plant
        x = kHx[sHerb] + 22;
        y = HB_SOIL + 3;
        f = 2;
    }
    SubGfx_UiFrame(UISPR_TROWEL, f);
    SubGfx_UiEx(OAM_TROWEL, UISPR_TROWEL, x - TROWEL_TIP_X, y - TROWEL_TIP_Y, 2, false, true);
}

static void LoosenUpdate(const UiTouch *t)
{
    if (sHerb >= 3)
        return;
    int x = kHx[sHerb];
    if (t->down)
        sDigging = abs_s32(t->x - x) <= 28 && t->y >= HB_SOIL - 4;
    if (sDigging && t->held) {
        int dx = t->x - sDigX;
        if (abs_s32(dx) >= 1) {
            s8 dir = (s8)(dx > 0 ? 1 : -1);
            if (sDigDir && dir != sDigDir && abs_s32(sDigX - sDigLast) >= 6 && sLoose[sHerb] < LOOSE_NEED) {
                LooseCrack(sHerb, sLoose[sHerb]);                  // a stroke: the soil breaks a little more
                Sfx_Mg(MGS_RUSTLE);
                sLoose[sHerb]++;
                ChipsSpawn(sDigX, HB_SOIL + 1, 3, true, kSoilChip);
                if (sLoose[sHerb] == LOOSE_NEED) {
                    Sfx_Mg(MGS_LOOSE);
                    Mg_Flash("Loose!", TC_GREEN);
                }
            }
            if (dir != sDigDir)
                sDigLast = sDigX;
            sDigDir = dir;
            sDigLean = dir;
        }
        sDigX = t->x;
    } else {
        sDigDir = 0;
        sDigLean = 0;
        sDigX = t->x;
        sDigLast = t->x;
    }
    if (t->up)
        sDigging = false;
    TrowelDraw(t);
}

// ---- Snip
static bool sRipe[SNIP_N];
static s16 sCutY[SNIP_N];              // the gold mark (after the cut: where it was cut)
static u8 sSnipAnim[SNIP_N], sSnipGlow[SNIP_N];   // glow: frames left of the "collected" glint
static int sSnipX, sSnipY, sSnipShut, sPenalty;
static bool sSnipTrack;
static s8 sSnipDir;
#define SNIP_TOP (HB_SOIL - 34)        // stems can be cut between here and the soil
#define SNIP_ANIM 18
#define SNIP_YOUNG 170                 // unripe plants' scale (256 = full size), about the cell's middle
#define SNIP_YOUNG_CY (HB_SOIL - (HERB_SOIL_ROW - 32) * SNIP_YOUNG / 256)   // keeps their soil line on the soil

static void SnipMark(int i, u8 c)
{
    int x = kSnx[i], y = sCutY[i];
    Text_FillRect(x - 8, y, 4, 1, c);
    Text_FillRect(x + 5, y, 4, 1, c);
    Text_FillRect(x - 8, y - 1, 1, 3, c);
    Text_FillRect(x + 8, y - 1, 1, 3, c);
}

static void SnipPlant(int i)
{
    u8 ui = (u8)(UISPR_HERB1 + 2 * sHLook[i]);
    int x = kSnx[i] - 16, y = HB_SOIL - HERB_SOIL_ROW;
    u8 oam = (u8)(OAM_HERB + i);
    if (sHState[i] == 0) {
        if (sRipe[i])
            SubGfx_UiEx(oam, ui, x, y, 2, (i & 1) != 0, true);
        else                                                       // not ripe: a young plant, two thirds grown
            SubGfx_UiSpin(oam, ui, kSnx[i], SNIP_YOUNG_CY, 2, 0, SNIP_YOUNG, 2, true);
        return;
    }
    int a = SNIP_ANIM - sSnipAnim[i];                              // frames since the cut
    if (!sSnipAnim[i]) {
        SubGfx_UiEx(oam, ui, 0, 0, 2, false, false);              // collected (or dropped): gone
        return;
    }
    // the cut-off top: a clean one lifts away, a ragged / unripe one slumps; window 0 hides it below the cut
    int dy = sHState[i] == 1 ? -a : a / 2;
    if (sHState[i] == 1 || !sRipe[i] || sHState[i] == 2)
        ui = (u8)(ui + 1);
    if (sRipe[i])
        SubGfx_UiEx(oam, ui, x, y + dy, 2, (i & 1) != 0, true);
    else
        SubGfx_UiSpin(oam, ui, kSnx[i], SNIP_YOUNG_CY + dy, 2, 0, SNIP_YOUNG, 2, true);
    Ui_SubWindow(0, (u16)(((kSnx[i] - 16) << 8) | (kSnx[i] + 16)), (u16)(((sCutY[i] + dy) << 8) | HB_SOIL));
    REG_WININ_SUB = (u16)((REG_WININ_SUB & 0xFF00) | 0x2F);      // inside: backgrounds, no sprites
    REG_WINOUT_SUB = 0x3F;
    REG_DISPCNT_SUB |= DISPLAY_WIN0_ON;
}

static void SnipShears(const UiTouch *t)
{
    if (sHerb >= 3) {
        SubGfx_UiEx(OAM_HAND, UISPR_SHEARS, 0, 0, 2, false, false);
        return;
    }
    if (t->held && t->y >= MG_AREA_Y) {
        sSnipX = t->x;
        sSnipY = t->y;
    }
    bool flip = sSnipDir > 0;                                      // the blades lead the swipe
    SubGfx_UiFrame(UISPR_SHEARS, sSnipShut ? 1 : 0);
    SubGfx_UiEx(OAM_HAND, UISPR_SHEARS, sSnipX - (flip ? 63 - SHEARS_CUT_X : SHEARS_CUT_X), sSnipY - SHEARS_CUT_Y, 2, flip, true);
}

static void SnipCut(int i, int y)
{
    int d = abs_s32(y - sCutY[i]), tol = 5 - gMgDifficulty / 2;
    for (int k = 0; k < SNIP_N; k++)                               // the last cut's piece is done animating
        if (sSnipAnim[k] && k != i) {
            sSnipAnim[k] = 1;
            SnipPlant(k);
            sSnipAnim[k] = 0;
            SnipPlant(k);
        }
    SnipMark(i, TC_CLEAR);
    sCutY[i] = (s16)y;
    sSnipShut = 8;
    sSnipAnim[i] = SNIP_ANIM;
    Text_FillRect(kSnx[i] - 1, y + 1, 2, HB_SOIL - y - 1, TC_GREEN);   // the stub left in the ground
    Text_FillRect(kSnx[i] - 1, y, 2, 1, TC_GOLD);
    Sfx_Mg(MGS_SNIP);                               // the shears close
    if (!sRipe[i]) {
        sHState[i] = 3;
        sPenalty += 25;
        Mg_Flash("It wasn't ripe yet!", TC_RED);
    } else if (d <= tol) {
        sHState[i] = 1;
        gMgHerbPulled++;
        sHerb++;
        Mg_Flash(d <= 1 ? "Clean cut!" : "Cut!", TC_GOLD);
    } else {
        sHState[i] = 2;
        sHerb++;
        Mg_Flash("Ragged: it's spoilt", TC_RED);
    }
}

static void SnipUpdate(const UiTouch *t)
{
    if (sSnipShut)
        sSnipShut--;
    if (t->held && t->y >= MG_AREA_Y) {
        if (sSnipTrack && t->x != sSnipX) {
            int x0 = sSnipX, y0 = sSnipY, x1 = t->x, y1 = t->y;
            sSnipDir = (s8)(x1 > x0 ? 1 : -1);
            if (abs_s32(x1 - x0) >= 2 && sHerb < 3)                 // a swipe, not a crawl
                for (int i = 0; i < SNIP_N; i++) {
                    int sx = kSnx[i];
                    if (sHState[i] || (x0 - sx) * (x1 - sx) > 0)
                        continue;
                    int yc = y0 + (y1 - y0) * (sx - x0) / (x1 - x0);
                    if (yc >= SNIP_TOP && yc <= HB_SOIL - 2) {
                        SnipCut(i, yc);
                        break;
                    }
                }
        }
        sSnipTrack = true;
    } else {
        sSnipTrack = false;
    }
    SnipShears(t);
    bool anim = false;
    for (int i = 0; i < SNIP_N; i++) {
        if (sSnipAnim[i]) {
            anim = true;
            if (--sSnipAnim[i] == 0) {
                if (sHState[i] == 1) {                             // collected: it gleams where it was
                    Sparkle(kSnx[i], sCutY[i] - 14, 4, TC_GOLD);
                    sSnipGlow[i] = 30;
                }
            }
            SnipPlant(i);
        } else if (sSnipGlow[i]) {
            if (--sSnipGlow[i] == 0)
                Sparkle(kSnx[i], sCutY[i] - 14, 0, TC_CLEAR);
        } else if (sHState[i] == 0 && sRipe[i] && ((sT + i * 19) % 64) < 12) {
            int s = ((sT + i * 19) % 64);                          // ripe ones gleam now and then
            Sparkle(kSnx[i] + (i & 1 ? 7 : -7), HB_SOIL - 31, s < 6 ? s / 2 + 1 : 0, TC_GOLD);
        }
    }
    if (!anim)
        REG_DISPCNT_SUB &= ~DISPLAY_WIN0_ON;
}

static void SnipBegin(void)
{
    sPenalty = 0;
    sSnipShut = 0;
    sSnipTrack = false;
    sSnipDir = -1;
    sSnipX = 200;
    sSnipY = 92;
    for (int i = 0; i < SNIP_N; i++) {
        sRipe[i] = false;
        sSnipAnim[i] = sSnipGlow[i] = 0;
    }
    for (int n = 0; n < 3;) {                                      // three ripe of five
        int i = (int)Rng_Range(SNIP_N);
        if (!sRipe[i]) { sRipe[i] = true; n++; }
    }
    for (int i = 0; i < SNIP_N; i++) {
        sHLook[i] = (u8)Rng_Range(HERB_LOOKS);
        sCutY[i] = (s16)(HB_SOIL - 9 - (int)Rng_Range(14));
        SnipPlant(i);
        if (sRipe[i])
            SnipMark(i, TC_GOLD);
    }
}

static void HerbBegin(void)
{
    sT = 0;
    sHerb = 0;
    sGrab = false;
    sSpd = 0;
    gMgHerbPulled = 0;
    memset(sHState, 0, sizeof sHState);
    Mg_ChipsReset(0, 255, HB_SOIL + 6);
    for (int i = 0; i < 4; i++)
        SubGfx_UiEx(OAM_SOIL + i, UISPR_SOIL, i * 64, HB_SOIL, 2, false, true);
    if (gMgItem != ITEM_NONE)
        SubGfx_SetCell(1, gMgItem, 228, 76, false);
    SubGfx_GaugeOpen(1, BAR_WOOD_H160, 24, 171);                   // the patch's time left
    if (gMgVariant == HBV_SNIP) {
        SnipBegin();
        return;
    }
    for (int i = 0; i < 3; i++) {
        sPullP[i] = 0;
        sHLook[i] = (u8)Rng_Range(HERB_LOOKS);
        HerbDraw(i);
    }
    HerbHand();
    // (right-handed, the stylus hides the right) the speed card on the left
    Text_SetRectDark(HB_CARD_X / 8, 92 / 8, 5, 9, true);   // navy like the footer it runs into
    Text_Pill(HB_CARD_X, 92, 34, 68, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_Draw(HB_CARD_X + 4, 95, "Pull", TC_WHITE);
    // the bar kit: pull speed = a needle over the green / red bands; the patch's time left
    SubGfx_GaugeOpen(0, BAR_HERB_SPEED, HB_CARD_X + 7, 108);
    sDrawnHi = -1;
    memset(sLoose, 0, sizeof sLoose);
    sDigging = false;
    sDigDir = sDigLean = 0;
    HerbBands();
    if (gMgVariant == HBV_LOOSEN) {
        UiTouch none;
        memset(&none, 0, sizeof none);
        TrowelDraw(&none);
    }
}


static void HerbNext(void)
{
    HerbDraw(sHerb);
    HerbDone(sHerb);
    sHerb++;
    sGrab = false;
    HerbHand();
}

static int sOver;                      // frames in a row over the snap speed

static int HerbUpdate(const UiTouch *t)
{
    if (gMgItem == ITEM_NONE) {                     // said at once, as the vein and the tree do
        gMgNote = "No herbs you know grow here yet.";
        return 0;
    }
    sT++;
    ChipsUpdate();
    if (gMgVariant == HBV_SNIP)
        SnipUpdate(t);
    else if (sHerb < 3) {
        int x = kHx[sHerb];
        if (gMgVariant == HBV_LOOSEN)
            LoosenUpdate(t);
        int grabY1 = gMgVariant == HBV_LOOSEN ? HB_SOIL - 5 : HB_SOIL + 10;   // Loosen: lower down is the soil
        if (t->down && abs_s32(t->x - x) <= 20 && t->y >= 80 && t->y <= grabY1) {
            sGrab = true;
            sLastY = t->y;
            sSpd = 0;
            sOver = 0;
        }
        if (sGrab && t->held) {
            int dy = sLastY - t->y;                           // up = positive
            sLastY = t->y;
            // (feel pass) one noisy touch sample (a 5 px jump) snapped a d5 root on the spot: a frame's
            // pull counts 6 px at most, and the root snaps after 3 frames over in a row
            int pull = dy > 0 ? (dy > 6 ? 6 : dy) : 0;
            sSpd = (sSpd * 3 + pull * 16) / 4;
            sOver = sSpd > HerbHi() ? sOver + 1 : 0;
            if (sOver >= 3) {
                sOver = 0;
                sHState[sHerb] = 2;                           // too fast: the root snaps
                Sfx_Mg(MGS_SNAP);
                HerbNext();
            } else if (dy > 0) {
                sPullP[sHerb] += dy;
                Sfx_Mg(MGS_RUSTLE);                           // the leaves rustle as it comes up
                if (sPullP[sHerb] >= HB_NEED) {
                    sPullP[sHerb] = HB_NEED;
                    sHState[sHerb] = 1;
                    gMgHerbPulled++;
                    Sfx_Mg(MGS_POP);                          // out whole, root and all
                    HerbNext();
                } else {
                    HerbDraw(sHerb);
                }
            }
        }
        if (t->up)
            sGrab = false;
        HerbHand();
        if (gMgVariant == HBV_LOOSEN) {
            HerbBands();
            if (sHerb >= 3)
                TrowelDraw(t);
        }
    }
    if (gMgVariant != HBV_SNIP) {
        // Near the snap speed the needle trembles and the root creaks,
        // as the Stretch's hide does before it tears
        bool strain = sGrab && sHerb < 3 && sSpd * 4 > HerbHi() * 3;
        int pm = clamp_s32(sSpd, 0, 63) * 1000 / 64 + (strain ? ((sT & 2) ? 50 : -50) : 0);
        SubGfx_GaugeNeedle(0, clamp_s32(pm, 0, 1000));                 // pull-speed gauge
        if (strain && (sT & 7) == 0)
            Sfx_Mg(MGS_CREAK);
    }
    if ((sT & 7) == 0)
        SubGfx_GaugeFill(1, 1000 - sT * 1000 / HB_TIME, BTONE_ORANGE);
    bool busy = false;
    for (int i = 0; i < SNIP_N; i++)
        busy |= gMgVariant == HBV_SNIP && sSnipAnim[i];
    if ((sHerb >= 3 && !busy) || sT >= HB_TIME) {
        int s = 0;
        for (int i = 0; i < SNIP_N; i++)
            s += sHState[i] == 1 ? 100 : sHState[i] == 2 ? 15 : 0;
        REG_DISPCNT_SUB &= ~DISPLAY_WIN0_ON;
        return clamp_s32(s / 3 - (gMgVariant == HBV_SNIP ? sPenalty : 0), 0, 100);
    }
    return -1;
}

static const char *const kHerbV[] = { "", "Loosen", "Snip" };
static const char *const kHerbH[] = { "", "Scrub the soil back and forth to loosen it before you pull.", "Swipe the shears across a ripe stem right at its gold mark." };
const MgGame gMgHerb = { "Pull", "Press a plant under the glove and drag up to pull it, but slowly! Pulling too quickly will snap it at the root.", HerbBegin, HerbUpdate, 3, kHerbV, kHerbH };

// ================================================================== water
// Farming: hold to pour, keep the soil moisture in the green until the plot is soaked.
// Twists:
//   Pump - a hand pump stands at the end of the plot. Work its lever down and up: every full stroke sends a
//          gush of water over the soil. Keep a steady rhythm: too fast floods it, too slow dries it.
//   Rows - three sprouts, each with its own moisture. Move the watering can over one and hold to tip it;
//          keep all three in the green (they soak at a third of the speed each, so the total is the same).

static int sMoist, sSoak, sDrown;
static bool sNoDrown;                               // (fork CE) Reaper's Crescent: watering never drowns the roots
#define WT_PLOT_Y 118                  // the soil line
#define WT_TIME 540
enum { WTV_POUR, WTV_PUMP, WTV_ROWS };
#define OAM_WTOOL MG_OAM_FIRST         // the pump's lever / the watering can
#define OAM_PUMP  (MG_OAM_FIRST + 1)
#define OAM_WSOIL (MG_OAM_FIRST + 2)   // 4 x 64x32 soil, in front of the sprouts' feet (lower ids)
#define OAM_SPROUT MG_OAM_X_FIRST      // 3
static s16 sSprX[3];

// Pump
#define WP_X 178                       // the pump (64x64), its foot sunk a little into the soil
#define WP_Y (WT_PLOT_Y + 6 - 64)
#define WP_MX (WP_X + PUMP_SPOUT_X)    // the spout's mouth
#define WP_MY (WP_Y + PUMP_SPOUT_Y)
#define WP_PX (WP_X + PUMP_PIVOT_X)    // the lever's bolt
#define WP_PY (WP_Y + PUMP_PIVOT_Y)
static int sLever, sGush;              // lever: 0 up .. 1000 pushed down
static bool sArmed, sLeverHeld;

// Rows
#define WR_MY 86                       // the can's spout, over the sprouts
#define WR_LO 520                      // a wider green and a slower drying than the one-gauge game: three to juggle
#define WR_HI 820
#define WR_RED 900
static int sRowM[3], sRowSoak[3], sCanX, sPourT, sStreamX;

// Three sprouts (generated art): one 32x32 sprite, a frame per growth stage, standing in the
// soil (the soil strip's sprites cover their feet). They grow as the soil soaks.
static void WaterSprouts(void)
{
    SubGfx_UiFrame(UISPR_SPROUT, sSoak < 340 ? 0 : sSoak < 680 ? 1 : 2);
    for (int i = 0; i < 3; i++)
        SubGfx_UiEx(OAM_SPROUT + i, UISPR_SPROUT, sSprX[i] - 16, WT_PLOT_Y - SPROUT_SOIL_ROW, 2, false, true);
}

static void PumpDraw(void)
{
    SubGfx_UiEx(OAM_PUMP, UISPR_PUMP, WP_X, WP_Y, 2, false, true);
    SubGfx_UiFrame(UISPR_LEVER, sLever * (LEVER_FRAMES - 1) / 1000);
    SubGfx_UiEx(OAM_WTOOL, UISPR_LEVER, WP_PX - LEVER_PIVOT_X, WP_PY - LEVER_PIVOT_Y, 2, false, true);
}

static void CanDraw(void)
{
    int f = sPourT ? (sPourT < 6 ? 1 : 2) : 0;
    static const s8 kSx[3] = CAN_SPOUT_XS, kSy[3] = CAN_SPOUT_YS;
    SubGfx_UiFrame(UISPR_CAN, f);
    SubGfx_UiEx(OAM_WTOOL, UISPR_CAN, sCanX - kSx[f], WR_MY - kSy[f], 2, false, true);
}

// the watering can (life.h): a wider green on the moisture gauges, kept short of the red
static int sWLo = 550, sWHi = 800, sWRLo = WR_LO, sWRHi = WR_HI;

static void WaterToolZone(void)
{
    int z = Life_ToolKnob(LIFE_FARMING, LTK_ZONE);
    int half = 125 * z / 100, rhalf = 150 * z / 100;
    sWLo = 675 - half;
    sWHi = 675 + half < 860 ? 675 + half : 860;
    sWRLo = 670 - rhalf;
    sWRHi = 670 + rhalf < WR_RED - 20 ? 670 + rhalf : WR_RED - 20;
}

static void WaterBegin(void)
{
    sT = 0;
    WaterToolZone();
    sMoist = 200;
    sSoak = sDrown = 0;
    sNoDrown = Life_ToolKnob(LIFE_FARMING, LTK_LEGEND) == LEG_CRESCENT;
    static const s16 kX[3][3] = { { 84, 128, 172 }, { 56, 100, 144 }, { 48, 128, 208 } };
    for (int i = 0; i < 3; i++)
        sSprX[i] = kX[gMgVariant][i];
    Mg_ChipsReset(0, 255, WT_PLOT_Y + 4);
    // the plot (open art bug: it was a flat brown pill): the farm plot's soil, as in Pull
    for (int i = 0; i < 4; i++)
        SubGfx_UiEx(OAM_WSOIL + i, UISPR_SOIL, i * 64, WT_PLOT_Y, 2, (i & 1) != 0, true);
    WaterSprouts();
    Text_Draw(8, 154, "Soaked", TC_MUTED);          // (2 px down, off the strip's gold edge)
    // the bar kit: how soaked the plot is (wood), the moisture needle over its green / red bands (glass)
    SubGfx_GaugeOpen(0, BAR_WOOD_H160, 60, 156);
    if (gMgVariant == WTV_ROWS) {                   // a small moisture gauge under each sprout
        for (int i = 0; i < 3; i++) {
            sRowM[i] = 200;
            sRowSoak[i] = 0;
            SubGfx_GaugeOpen((u8)(1 + i), BAR_WOOD_H72S, sSprX[i] - 36, 170);
            SubGfx_GaugeSeg((u8)(1 + i), 0, sWRLo, sWRHi, BTONE_ZGREEN);
            SubGfx_GaugeSeg((u8)(1 + i), 1, WR_RED, 1000, BTONE_ZRED);
        }
        sCanX = 128;
        sPourT = 0;
        sStreamX = -1;
        CanDraw();
        return;
    }
    if (gMgVariant == WTV_POUR) {
        sCanX = 128;
        sPourT = 0;
        sStreamX = -1;
        CanDraw();
    }
    Text_Draw(8, 169, "Moisture", TC_MUTED);
    SubGfx_GaugeOpen(1, BAR_WATER_TUBE, 60, 165);
    SubGfx_GaugeSeg(1, 0, sWLo, sWHi, BTONE_ZGREEN);
    SubGfx_GaugeSeg(1, 1, 880, 1000, BTONE_ZRED);
    if (gMgVariant == WTV_PUMP) {
        sLever = 0;
        sGush = 0;
        sArmed = true;
        sLeverHeld = false;
        PumpDraw();
    }
}

// Pump: the lever follows the stylus (grab it anywhere right of the plot); a full stroke down sends a gush.
static void PumpUpdate(const UiTouch *t)
{
    if (t->down)
        sLeverHeld = t->x >= WP_X + 20 && t->y >= MG_AREA_Y && t->y <= WT_PLOT_Y + 30;
    if (!t->held)
        sLeverHeld = false;
    if (sLeverHeld)
        sLever = clamp_s32((t->y - (WP_PY - 14)) * 1000 / 28, 0, 1000);
    else if (sLever > 0)
        sLever = sLever > 70 ? sLever - 70 : 0;     // let go: it springs back up
    if (sLever < 300)
        sArmed = true;
    if (sArmed && sLever > 720) {                   // the downstroke: a gush
        sArmed = false;
        sGush = 10;
        Sfx_Mg(MGS_PUMP);
        Sfx_Mg(MGS_WATER);
        ChipsSpawn(WP_MX - 16, WT_PLOT_Y - 1, 4, true, kSplash);
    }
    if (sGush) {
        sGush--;
        sMoist += 20;                               // 200 a stroke; it dries 240 a second: ~1.2 strokes a second holds it
    }
    sMoist = clamp_s32(sMoist - 4, 0, 1000);
    // the stream: from the mouth, arcing left and down onto the soil
    Text_FillRect(WP_MX - 22, WP_MY - 1, 24, WT_PLOT_Y - WP_MY + 1, TC_CLEAR);
    if (sGush) {                                    // a solid gush (it thins as it ends), drops flying off it
        int w = sGush > 3 ? 3 : 2;
        for (int r = 0; r <= 19; r++)
            Text_FillRect(WP_MX - r, WP_MY + r * r / 13, w, 2, ((r + sT) & 3) ? TC_RARE : TC_CHIP_OFF);
        for (int i = 0; i < 8; i++) {
            int r = (int)Rng_Range(19);
            Text_FillRect(WP_MX - r - (int)Rng_Range(4), WP_MY + r * r / 13 + 2 + (int)Rng_Range(4), 1, 1, TC_CHIP_OFF);
        }
    }
    PumpDraw();
}

static void CanShower(void)                         // the can at sCanX, its shower falling onto the soil while it pours
{
    if (sStreamX >= 0)
        Text_FillRect(sStreamX - 8, WR_MY, 17, WT_PLOT_Y - WR_MY, TC_CLEAR);
    sStreamX = -1;
    if (sPourT >= 6) {                              // the rose's shower, falling onto the soil
        sStreamX = sCanX;
        for (int i = 0; i < 26; i++)                // a shower of drops from the rose, wider as it falls
            {
                int dy = (int)Rng_Range(WT_PLOT_Y - WR_MY - 4), sp = 2 + dy / 6;
                Text_FillRect(sCanX - sp + (int)Rng_Range(2 * sp + 1), WR_MY + 2 + dy, 1, 2, Rng_Range(3) ? TC_RARE : TC_CHIP_OFF);
            }
    }
    CanDraw();
}

static void RowsUpdate(const UiTouch *t)
{
    bool pour = t->held && t->y >= MG_AREA_Y;
    if (pour)
        sCanX = clamp_s32(t->x, 20, 236);
    sPourT = pour ? sPourT + 1 : 0;
    if (sPourT >= 6)
        Sfx_Mg(MGS_WATER);                          // the can pours
    for (int i = 0; i < 3; i++) {
        bool under = sPourT >= 6 && abs_s32(sCanX - sSprX[i]) <= 16;
        sRowM[i] = clamp_s32(sRowM[i] + (under ? 14 : 0) - 2, 0, 1000);
        if (sRowM[i] >= sWRLo && sRowM[i] <= sWRHi) sRowSoak[i] += 7;
        if (sRowM[i] > WR_RED && !sNoDrown) sDrown += 2;
    }
    sSoak = (sRowSoak[0] + sRowSoak[1] + sRowSoak[2]) / 3;
    CanShower();
    if ((sT & 1) == 0)
        for (int i = 0; i < 3; i++)
            SubGfx_GaugeNeedle((u8)(1 + i), sRowM[i]);
}

static int WaterUpdate(const UiTouch *t)
{
    sT++;
    ChipsUpdate();
    if (gMgVariant == WTV_PUMP)
        PumpUpdate(t);
    else if (gMgVariant == WTV_ROWS)
        RowsUpdate(t);
    else {
        bool pour = t->held && t->y >= MG_AREA_Y;
        if (pour)
            Sfx_Mg(MGS_WATER);
        sMoist = clamp_s32(sMoist + (pour ? 11 : -5), 0, 1000);
        if (pour)                                   // the can follows the stylus, as in Rows: it was rain from nowhere
            sCanX = clamp_s32(t->x, 20, 236);
        sPourT = pour ? sPourT + 1 : 0;
        CanShower();
    }
    if (gMgVariant != WTV_ROWS) {
        if (sMoist >= sWLo && sMoist <= sWHi) sSoak += 7;
        if (sMoist > 880 && !sNoDrown) sDrown += 6;
    }
    if ((sT & 7) == 0)
        WaterSprouts();
    if ((sT & 1) == 0) {
        if (gMgVariant != WTV_ROWS)
            SubGfx_GaugeNeedle(1, sMoist);
        SubGfx_GaugeFill(0, sSoak, BTONE_WATER);
    }
    if (sSoak >= 1000 || sT >= WT_TIME) {
        int s = clamp_s32(sSoak / 10 - sDrown / 12, 0, 100);
        if (s < 30)
            gMgNote = sDrown > sSoak / 2 ? "Too much water: the roots got soaked."
                                         : "The soil stayed too dry.";
        return s;
    }
    return -1;
}

static const char *const kWaterV[] = { "", "Pump", "Rows" };
static const char *const kWaterH[] = { "", "Work the lever up and down at a steady pace.", "Hold the can over each sprout and keep every gauge in the green." };
const MgGame gMgWater = { "Water", "Hold to pour and let go to stop. Keep the needle in the green until the soil is soaked through. Too much water drowns the roots!", WaterBegin, WaterUpdate, 3, kWaterV, kWaterH };
