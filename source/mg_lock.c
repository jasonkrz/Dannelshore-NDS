// Lockpicking's Pins. A Locked Coffer's lock in
// cross-section: 3 to 5 spring-loaded pin stacks, a copper key pin under a steel driver, the shear line between the
// brass housing and the plug. Touch a pin's channel and drag up: the pick (it follows the stylus and tilts) lifts the
// stack with momentum, the spring above it squeezes. Let go while the gap between the two pins sits in the band at
// the shear line (beige, green once set): the driver catches above it with a click and a glint, the key pin drops back, the plug turns a
// hair (and the face beside it a few degrees). Let go anywhere else and the stack snaps back down, the lock jolts.
// Every pin set: the plug turns over (the face a quarter turn), then the score: clean sets against snaps and time.
// The session (minigame.c SES_LOCK) opens the coffer at 40+.
// Twists: Rusted (a rusty driver sticks the first time it sets: push it again), Spool (a waisted driver drops back
// unless the next pin sets within ~2 s).
// The lock's shape (gMgLockPins, gMgLockBand) comes from the coffer against Lockpicking (minigame.c LockSetup); the
// skeleton key widens the band (LTK_ZONE) and slows the pins (LTK_PACE). Art: tools/lock_art.py (one palette).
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

int gMgLockPins = 4;
int gMgLockBand = 3;

#define LK_PINS_MAX 5
#define LK_PITCH    32                  // a bay (lock_house / lock_plug) per pin
#define LK_MIDX     108                 // the lock body's middle
#define LK_HY       68                  // the housing's top (lock_house rows 0..31)
#define LK_SL       100                 // the shear line: the plug's top (lock_plug rows 0..31)
#define LK_BORE     70                  // the bore's top in the housing
#define LK_REST     124                 // a key pin's foot at rest (the keyway's top)
#define LK_DRV      20                  // a driver pin's length (tools/lock_art.py DRIVER_LEN)
#define LK_TOP_MIN  72                  // a driver's top at full lift (the spring solid)
#define LK_KEYWAY   127                 // the keyway's middle row (the pick and the wrench)
#define FACE_CX     232
#define FACE_CY     100
#define PICK_TX     29                  // the pick's tip from its sprite's centre (lock_art.py PICK_TIP - (32, 16))
#define PICK_TY     (-3)
#define FIN_T       36                  // frames of the plug turning over at the end
#define GLINT_T     14
#define SPOOL_T     120                 // frames a spool pin waits for the next set (x the key's pace)

#define OAM_PICK    MG_OAM_FIRST
#define OAM_FACE    (MG_OAM_FIRST + 1)
#define OAM_WRENCH  (MG_OAM_FIRST + 2)
#define OAM_CAP     (MG_OAM_FIRST + 3)  // 4: housing L / R, plug L / R
#define OAM_DRV     MG_OAM_X_FIRST      // 5 drivers, then 5 key pins (in front of the bays)
#define OAM_KEY     (MG_OAM_X_FIRST + 5)
#define OAM_HOUSE   (MG_OAM_X_FIRST + 10)
#define OAM_PLUG    (MG_OAM_X_FIRST + 15)
#define MX_PICK     2                   // affine matrices
#define MX_FACE     3

static const u8 kKeyLen[LK_PINS_MAX] = { 6, 9, 12, 15, 18 };     // = lock_art.py KEY_LENS (lock_key0..4)
static const u8 kRust[4] = { TC_LEGEND, TC_LEGEND, TC_WHITE, TC_GOLD };   // rust flakes (TC_WHITE: the dark ink here)
static const u8 kBrass[4] = { TC_GOLD, TC_SHADOW, TC_GOLD, TC_CELL };     // brass dust off a set

typedef struct {
    s32 h, v;                           // the key pin's lift (24.8 px) and its speed
    s32 dy;                             // the driver's top (24.8 px): it rides on the key pin, falls when let go
    u8 key;                             // which key pin (lock_key0..4: its length)
    bool set, rust, rustDone, spool, stuck;
    s16 drawnTop;                       // the spring as last drawn (its driver's top), -1 = redraw
    s8 drawnBand;                       // the band's ink as last drawn, -1 = redraw
} Pin;

static Pin sPin[LK_PINS_MAX];
static int sN, sBand, sPace, sLeft;     // pins, band half-height (px), the key's pace (%), the bays' left edge
static int sT, sLimit, sAct, sDownY, sH0, sSetN, sSnaps, sScore, sDone, sJolt, sGlintT, sGlintPin;
static int sSpoolPin, sSpoolT, sPlugX, sFaceDeg, sFaceWant;
static s32 sPickX;                      // 24.8
static int sFootT;

static int Cx(int i) { return sLeft + i * LK_PITCH + LK_PITCH / 2; }
static int KeyLen(const Pin *p) { return kKeyLen[p->key]; }
static int SetLift(const Pin *p) { return LK_REST - KeyLen(p) - LK_SL; }          // the lift that puts the gap on the line
static int MaxLift(const Pin *p) { return LK_REST - KeyLen(p) - LK_DRV - LK_TOP_MIN; }
static int KeyTop(const Pin *p) { return LK_REST - KeyLen(p) - (p->h >> 8); }     // = the gap

// screen offset of cell offset (dx, dy) turned `deg` counterclockwise (the OAM affine's sense)
static void Turn(int dx, int dy, int deg, int *ox, int *oy)
{
    s32 c = cosLerp(degreesToAngle(deg)), s = sinLerp(degreesToAngle(deg));
    *ox = (int)((dx * c + dy * s) >> 12);
    *oy = (int)((-dx * s + dy * c) >> 12);
}

static bool InBand(const Pin *p) { return abs_s32(SetLift(p) - ((p->h + 128) >> 8)) <= sBand; }

// ---- drawing

static void DrawSpring(int i)
{
    Pin *p = &sPin[i];
    int top = p->dy >> 8;
    if (top == p->drawnTop)
        return;
    p->drawnTop = (s16)top;
    int cx = Cx(i) + (sJolt ? ((sJolt & 2) ? 1 : -1) : 0);
    Text_FillRect(Cx(i) - 5, LK_BORE, 11, LK_SL - LK_BORE, TC_CLEAR);
    int len = top - 1 - LK_BORE;
    if (len < 1)
        len = 1;
    Text_FillRect(cx - 3, LK_BORE, 7, 1, TC_EPIC);                 // its seat
    const int segs = 8;                                             // four coils, packed tighter as it squeezes
    int px = cx - 3, py = LK_BORE + 1;
    for (int s = 1; s <= segs; s++) {
        int nx = (s & 1) ? cx + 3 : cx - 3, ny = LK_BORE + 1 + len * s / segs;
        Text_Line(px, py, nx, ny, TC_EPIC);
        px = nx;
        py = ny;
    }
}

static void DrawBand(int i)
{
    Pin *p = &sPin[i];

    s8 ink = p->set ? TC_GREEN : (i == sAct && InBand(p)) ? TC_SHADOW : p->stuck ? TC_LEGEND : TC_GOLD;
    if (ink == p->drawnBand)
        return;
    p->drawnBand = ink;
    int x = Cx(i) - 9, y = LK_SL - sBand, h = 2 * sBand + 1;
    Text_FillRect(x, LK_SL - 7, 2, 15, TC_CLEAR);
    Text_FillRect(x + 16, LK_SL - 7, 2, 15, TC_CLEAR);
    Text_FillRect(x, y, 2, h, (u8)ink);
    Text_FillRect(x + 16, y, 2, h, (u8)ink);
}

static void Redraw(void)                    // after a glint: springs and bands it may have rubbed out
{
    for (int i = 0; i < sN; i++) {
        sPin[i].drawnTop = -1;
        sPin[i].drawnBand = -1;
    }
}

static void DrawLock(void)
{
    int jx = sJolt ? ((sJolt & 2) ? 1 : -1) : 0;
    for (int i = 0; i < sN; i++) {
        Pin *p = &sPin[i];
        int x = sLeft + i * LK_PITCH + jx;
        SubGfx_UiEx(OAM_HOUSE + i, UISPR_LOCK_HOUSE, x, LK_HY, 2, false, true);
        SubGfx_UiEx(OAM_PLUG + i, UISPR_LOCK_PLUG, x + sPlugX, LK_SL, 2, false, true);
        int kx = Cx(i) - 8 + jx + sPlugX;                            // the key pin rides in the plug
        SubGfx_UiEx(OAM_KEY + i, UISPR_LOCK_KEY0 + p->key, kx, KeyTop(p), 2, false, true);
        u8 drv = p->rust ? UISPR_LOCK_RUST : p->spool ? UISPR_LOCK_SPOOL : UISPR_LOCK_DRIVER;
        SubGfx_UiEx(OAM_DRV + i, drv, Cx(i) - 8 + jx, p->dy >> 8, 2, false, true);
    }
    for (int i = sN; i < LK_PINS_MAX; i++) {
        SubGfx_UiEx(OAM_HOUSE + i, UISPR_LOCK_HOUSE, 0, 0, 2, false, false);
        SubGfx_UiEx(OAM_PLUG + i, UISPR_LOCK_PLUG, 0, 0, 2, false, false);
        SubGfx_UiEx(OAM_KEY + i, UISPR_LOCK_KEY0, 0, 0, 2, false, false);
        SubGfx_UiEx(OAM_DRV + i, UISPR_LOCK_DRIVER, 0, 0, 2, false, false);
    }
    int r = sLeft + sN * LK_PITCH + jx;
    SubGfx_UiEx(OAM_CAP, UISPR_LOCK_CAPT, sLeft - 16 + jx, LK_HY, 2, false, true);
    SubGfx_UiEx(OAM_CAP + 1, UISPR_LOCK_CAPT, r, LK_HY, 2, true, true);
    SubGfx_UiEx(OAM_CAP + 2, UISPR_LOCK_CAPB, sLeft - 16 + jx + sPlugX, LK_SL, 2, false, true);
    SubGfx_UiEx(OAM_CAP + 3, UISPR_LOCK_CAPB, r + sPlugX, LK_SL, 2, true, true);
    SubGfx_UiEx(OAM_WRENCH, UISPR_LOCK_WRENCH, sLeft - 30 + jx, LK_KEYWAY - 8, 1, false, true);
    // the face beside it: a few degrees a set pin, a quarter turn at the end (clockwise)
    sFaceDeg += (sFaceWant - sFaceDeg) / 3 + (sFaceWant < sFaceDeg ? -1 : sFaceWant > sFaceDeg ? 1 : 0) *
                (sFaceWant != sFaceDeg);
    SubGfx_UiSpin(OAM_FACE, UISPR_LOCK_FACE, FACE_CX + jx, FACE_CY, MX_FACE, -sFaceDeg, 256, 2, true);
    for (int i = 0; i < sN; i++) {
        DrawSpring(i);
        DrawBand(i);
    }
}

// the pick: its tip under the pin being pushed (else the nearest one, at rest), tilted up by the lift
static void DrawPick(int targetX, int tipY)
{
    sPickX += ((targetX << 8) - sPickX) / 3;
    int tx = sPickX >> 8;
    int lift = LK_REST + 2 - tipY;
    int deg = lift * 6 / 5;
    if (deg < 0)
        deg = 0;
    int ox, oy;
    Turn(PICK_TX, PICK_TY, deg, &ox, &oy);
    SubGfx_UiSpin(OAM_PICK, UISPR_LOCK_PICK, tx - ox, tipY - oy, MX_PICK, deg, 256, 1, true);
}

static void DrawFoot(void)
{
    char b[24];
    Text_FillRect(8, 164, 240, 12, TC_CLEAR);
    snprintf(b, sizeof b, "Set %d/%d", sSetN, sN);
    Text_Draw(12, 164, b, sSetN == sN ? TC_GOLD : TC_WHITE);
    int left = (sLimit - sT + 59) / 60;
    snprintf(b, sizeof b, "%ds", left < 0 ? 0 : left);
    Text_DrawRight(244, 164, b, left <= 5 ? TC_RED : TC_WHITE);
}

// ---- the game

static void PinsBegin(void)
{
    sT = 0;
    sN = clamp_s32(gMgLockPins, 3, LK_PINS_MAX);
    sPace = clamp_s32(Life_ToolKnob(LIFE_LOCKPICKING, LTK_PACE), 50, 200);   // the key (life.h): slower pins
    sBand = clamp_s32(gMgLockBand * Life_ToolKnob(LIFE_LOCKPICKING, LTK_ZONE) / 100, 2, 8);   // ... a wider band
    sLeft = LK_MIDX - sN * LK_PITCH / 2;
    sLimit = (10 + 5 * sN) * 60 * sPace / 100;
    sAct = -1;
    sSetN = sSnaps = sScore = sDone = sJolt = sGlintT = sPlugX = sFaceDeg = sFaceWant = 0;
    sSpoolPin = -1;
    sGlintPin = 0;
    sFootT = 0;
    u8 order[LK_PINS_MAX] = { 0, 1, 2, 3, 4 };                     // each pin a different key pin length
    for (int i = LK_PINS_MAX - 1; i > 0; i--) {
        int j = (int)Rng_Range(i + 1);
        u8 k = order[i]; order[i] = order[j]; order[j] = k;
    }
    memset(sPin, 0, sizeof sPin);
    for (int i = 0; i < sN; i++) {
        Pin *p = &sPin[i];
        p->key = order[i];
        p->dy = (KeyTop(p) - LK_DRV) << 8;
        p->drawnTop = -1;
        p->drawnBand = -1;
    }
    int twists = sN >= 5 ? 2 : 1;                                   // Rusted / Spool: one pin, two in a five-pin lock
    for (int k = 0; k < twists && gMgVariant; k++) {
        int i = (int)Rng_Range(sN);
        for (int g = 0; g < sN && (sPin[i].rust || sPin[i].spool); g++)
            i = (i + 1) % sN;
        if (gMgVariant == 1)
            sPin[i].rust = true;
        else
            sPin[i].spool = true;
    }
    sPickX = Cx(0) << 8;
    Text_InkOverride(TC_EPIC, RGB15(25, 26, 28));                  // the springs' steel
    Mg_ChipsReset(sLeft - 16, sLeft + sN * LK_PITCH + 16, 150);
    DrawLock();
    DrawPick(Cx(0), LK_REST + 2);
    DrawFoot();
}

static void SetPin(int i)
{
    Pin *p = &sPin[i];
    p->set = true;
    p->stuck = false;
    p->v = 0;
    sSetN++;
    Sfx_Mg(MGS_LOCK);
    if (sGlintT)
        Mg_Glint(Cx(sGlintPin), LK_SL, 0);
    sGlintT = GLINT_T;
    sGlintPin = i;
    sPlugX = sSetN;                                                 // the plug turns a hair under the line
    sFaceWant = sSetN * 9;
    Mg_Chips(Cx(i), LK_SL, 3, true, kBrass);
    if (sSpoolPin >= 0 && sSpoolPin != i)
        sSpoolPin = -1;                                             // the next one set in time: the spool holds
    if (p->spool && sSetN < sN) {
        sSpoolPin = i;
        sSpoolT = SPOOL_T * sPace / 100;
    }
    Mg_Flash("Set", TC_GREEN);
    if (sSetN == sN) {
        int over = sT - sN * 150;
        sScore = clamp_s32(100 - 10 * sSnaps - (over > 0 ? over / 30 : 0), 0, 100);
        sDone = FIN_T;
        sFaceWant = 90;
        sSpoolPin = -1;
    }
}

static void Snap(int i)
{
    Pin *p = &sPin[i];
    p->v = -(6 << 8);                                               // the spring throws it down
    sSnaps++;
    sJolt = 8;
    Sfx_Mg(MGS_DULL);
    Mg_Flash("Snapped", TC_RED);
}

static void Physics(int i, bool pushed, int target)
{
    Pin *p = &sPin[i];
    if (p->stuck) {
        p->v = 0;
    } else if (pushed) {                    // it chases the pick's height with momentum (the key's pace slows it)
        s32 acc = (((target << 8) - p->h) * 100 / 1000) * 100 / sPace - p->v * 18 / 100;
        p->v += acc;
        p->h += p->v;
    } else {                                // the spring pushes it home: a quick fall and a small bounce
        s32 acc = -(p->h * 22 / 100) - p->v * 20 / 100 - (p->set ? 0 : 40);
        p->v += acc;
        p->h += p->v;
    }
    s32 hi = MaxLift(p) << 8;
    if (p->h > hi) {
        p->h = hi;
        p->v = 0;
    }
    if (p->h < 0) {
        p->h = 0;
        p->v = p->v < -(2 << 8) ? -p->v / 4 : 0;
    }
    // the driver rides on the key pin (pushed up rigidly), held at the line once set, and falls when let down
    s32 want = p->set ? (LK_SL - LK_DRV) << 8 : (KeyTop(p) - LK_DRV) << 8;
    if (p->set || p->dy > want)
        p->dy = want;
    else if (p->dy < want) {
        p->dy += (want - p->dy) / 2 + 256;
        if (p->dy > want)
            p->dy = want;
    }
}

static int PinsUpdate(const UiTouch *t)
{
    sT++;
    if (sJolt)
        sJolt--;
    if (sGlintT) {
        int f = GLINT_T - sGlintT;
        Mg_Glint(Cx(sGlintPin), LK_SL, --sGlintT > 2 ? 1 + (f % 8 < 4 ? f % 8 : 8 - f % 8) : 0);
        if (!sGlintT)
            Redraw();
    }
    Mg_ChipsTick();
    if ((sT & 15) == 0 && !sGlintT)
        Redraw();                                   // the status chip / flecks may have rubbed out a spring or a band
    if (sDone) {                                    // every pin set: the plug turns over, then the score
        int f = FIN_T - sDone;
        sPlugX = sN + (f < 12 ? f / 3 : 4);
        if (f == 2)
            Sfx_Mg(MGS_CREAK);
        for (int i = 0; i < sN; i++)
            Physics(i, false, 0);
        DrawLock();
        DrawPick(sPickX >> 8, LK_REST + 2);
        if (--sDone == 0) {
            Mg_Glint(Cx(sGlintPin), LK_SL, 0);
            return sScore < 1 ? 1 : sScore;
        }
        return -1;
    }
    if (sT >= sLimit) {                             // out of time: not open (the score stays under 40)
        gMgNote = "The lock held.";
        return clamp_s32(sSetN * 30 / sN, 0, 30);
    }
    bool held = t->held && t->y >= MG_AREA_Y;
    if (held && sAct < 0) {                         // the pick goes under the nearest pin not yet set
        int best = -1, bd = 16;
        for (int i = 0; i < sN; i++) {
            int d = abs_s32(t->x - Cx(i));
            if (!sPin[i].set && d < bd) {
                bd = d;
                best = i;
            }
        }
        if (best >= 0) {
            sAct = best;
            sDownY = t->y;
            sH0 = (sPin[best].h + 128) >> 8;
            sPin[best].stuck = false;
        }
    }
    int target = 0;
    if (sAct >= 0 && held) {                        // drag up to lift: 2 px of lift for 3 of the stylus
        target = sH0 + (sDownY - t->y) * 2 / 3 + (sH0 == 0 ? 3 : 0);
        target = clamp_s32(target, 0, MaxLift(&sPin[sAct]) + 3);
    } else if (sAct >= 0) {                         // let go: set, stuck, or snapped back
        Pin *p = &sPin[sAct];
        if ((p->h >> 8) >= 2 || InBand(p)) {
            if (InBand(p) && p->rust && !p->rustDone) {
                p->rustDone = true;
                p->stuck = true;
                p->v = 0;
                Sfx_Mg(MGS_CREAK);
                Mg_Chips(Cx(sAct), LK_SL - 4, 4, true, kRust);
                Mg_Flash("Stuck", TC_LEGEND);
            } else if (InBand(p)) {
                SetPin(sAct);
            } else {
                Snap(sAct);
            }
        }
        sPin[sAct].drawnBand = -1;
        sAct = -1;
    }
    for (int i = 0; i < sN; i++)
        Physics(i, i == sAct && held, i == sAct ? target : 0);
    if (sSpoolPin >= 0 && --sSpoolT <= 0) {         // the spool slipped: that driver falls back
        Pin *p = &sPin[sSpoolPin];
        p->set = false;
        p->drawnBand = -1;
        sSetN--;
        sSnaps++;
        sPlugX = sSetN;
        sFaceWant = sSetN * 9;
        sJolt = 6;
        Sfx_Mg(MGS_DROP);
        Mg_Flash("Dropped", TC_RED);
        sSpoolPin = -1;
    }
    if (sAct >= 0 && held && InBand(&sPin[sAct]) && sPin[sAct].drawnBand != TC_SHADOW)
        sPin[sAct].drawnBand = -1;                  // the band lights while the gap sits in it
    if (sAct >= 0 && held && !InBand(&sPin[sAct]) && sPin[sAct].drawnBand == TC_SHADOW)
        sPin[sAct].drawnBand = -1;
    DrawLock();
    if (sSpoolPin >= 0 && (sSpoolT & 8) && sGlintT == 0) {     // the waiting spool's band blinks orange
        int x = Cx(sSpoolPin) - 9;
        Text_FillRect(x, LK_SL - sBand, 2, 2 * sBand + 1, TC_LEGEND);
        Text_FillRect(x + 16, LK_SL - sBand, 2, 2 * sBand + 1, TC_LEGEND);
        sPin[sSpoolPin].drawnBand = -1;
    }
    // the pick: under the pushed pin, else drifting under the nearest one to the stylus
    int px = sAct >= 0 ? Cx(sAct) : sPickX >> 8;
    if (sAct < 0 && held)
        px = clamp_s32(t->x, Cx(0), Cx(sN - 1));
    int tipY = sAct >= 0 ? LK_REST - (sPin[sAct].h >> 8) : LK_REST + 2;
    DrawPick(px, tipY);
    if (++sFootT >= 8) {
        sFootT = 0;
        DrawFoot();
    }
    return -1;
}

static const char *const kPinsV[] = { "", "Rusted", "Spool" };
static const char *const kPinsH[] = { "",
    "A rusty pin sticks the first time it sets. Push it again to set it.",
    "A waisted pin drops back unless the next pin sets soon after it." };
const MgGame gMgPins = { "Pins", "Touch a pin's channel and drag up to lift it. Let go while the gap between its two halves "
                         "sits in the marked band to set it. Set every pin to open the lock.",
                         PinsBegin, PinsUpdate, 3, kPinsV, kPinsH };

// ------------------------------------------------------------------ Tumbler
// The
// lock from the front. Drag above the keyhole to swing the pick through its half circle; hold below it to turn the
// wrench. The plug turns as far as the pick is near the hidden spot: all the way on it, less the further off. Held
// against a stop the pick shakes and wears; worn through, it snaps. Three picks, the same spot all along.
// The spot's width comes from the same knobs as Pins (gMgLockPins, gMgLockBand, the pick's LTK_ZONE), the pick's wear
// from LTK_PACE.
#define TB_CX      128                  // the keyhole
#define TB_CY      126
#define TB_AIM_MAX 85                   // the pick's swing, degrees either side of straight up
#define TB_OPEN    90                   // the plug's turn that opens it
#define TB_PICKS   3
#define TB_WEAR    75                   // frames a pick lasts against a stop (x the pick's pace)
#define TB_LIMIT   (45 * 60)
#define TB_BREAK_T 36                   // frames between a snapped pick and the next
#define OAM_TB_CORE (MG_OAM_FIRST + 2)
#define OAM_TB_DIAL (MG_OAM_FIRST + 3)
#define MX_WRENCH   4
#define TB_BAR_X    (-28)               // the wrench's foot from its sprite's centre (lock_art.py lock_bar)

static int sTbSpot, sTbHalf, sTbFall, sTbWear, sTbWearMax, sTbPicks, sTbBreak, sTbBest, sTbCreak;
static s32 sTbAim, sTbWant, sTbTurn;    // degrees, 24.8
static u8 sTbHold;                      // what this touch holds: 0 nothing, 1 the pick, 2 the wrench

// how far the plug turns with the pick where it is
static int TbStop(void)
{
    int off = abs_s32(((sTbAim + 128) >> 8) - sTbSpot) - sTbHalf;
    return off <= 0 ? TB_OPEN : clamp_s32(TB_OPEN - 12 - off * 74 / sTbFall, 4, TB_OPEN - 12);
}

static void TbDraw(bool strain)
{
    int turn = sTbTurn >> 8, jit = strain ? ((sT >> 1) & 1 ? 2 : -2) : 0, ox, oy;
    // the pick: its tip in the keyhole, its handle out at the aim
    int deg = -90 - (sTbAim >> 8) + jit;
    Turn(PICK_TX, PICK_TY, deg, &ox, &oy);
    SubGfx_UiSpin(OAM_PICK, UISPR_LOCK_PICK, TB_CX - ox, TB_CY - 3 - oy, MX_PICK, deg, 256, 1, !sTbBreak);
    // the wrench: its foot in the slot, swinging down and round (clockwise) with the plug
    int wd = -12 - turn + jit / 2;
    Turn(TB_BAR_X, 0, wd, &ox, &oy);
    SubGfx_UiSpin(OAM_FACE, UISPR_LOCK_BAR, TB_CX - ox, TB_CY + 5 - oy, MX_WRENCH, wd, 256, 1, true);
    SubGfx_UiSpin(OAM_TB_CORE, UISPR_LOCK_CORE, TB_CX, TB_CY, MX_FACE, -turn, 256, 2, true);
    SubGfx_UiEx(OAM_TB_DIAL, UISPR_LOCK_DIAL, TB_CX - 32, TB_CY - 32, 2, false, true);
}

static void TbFoot(void)
{
    char b[24];
    Text_FillRect(8, 164, 64, 22, TC_CLEAR);
    Text_FillRect(208, 164, 40, 12, TC_CLEAR);
    snprintf(b, sizeof b, "Tries %d", sTbPicks);
    Text_Draw(12, 164, b, sTbPicks > 1 ? TC_WHITE : TC_RED);
    int pct = 100 - sTbWear * 100 / sTbWearMax;                     // what's left in this pick
    Mg_Bar(12, 179, 52, 6, pct, pct > 50 ? TC_GREEN : pct > 25 ? TC_LEGEND : TC_RED);
    int left = (TB_LIMIT - sT + 59) / 60;
    snprintf(b, sizeof b, "%ds", left < 0 ? 0 : left);
    Text_DrawRight(244, 164, b, left <= 5 ? TC_RED : TC_WHITE);
}

static void TumblerBegin(void)
{
    int pins = clamp_s32(gMgLockPins, 3, 5);
    sT = sDone = sScore = sGlintT = sFootT = 0;
    sTbHalf = clamp_s32((15 - 2 * pins + clamp_s32(gMgLockBand - 3, 0, 3)) * Life_ToolKnob(LIFE_LOCKPICKING, LTK_ZONE) / 100,
                        4, 16);                                     // +-9 / 7 / 5 degrees, wider with the level and the pick
    sTbFall = 75 - 10 * pins;                                       // 45 / 35 / 25 degrees off it barely turns
    sTbWearMax = TB_WEAR * clamp_s32(Life_ToolKnob(LIFE_LOCKPICKING, LTK_PACE), 50, 200) / 100;
    sTbSpot = (int)Rng_Range(2 * (TB_AIM_MAX - 5) + 1) - (TB_AIM_MAX - 5);
    sTbWear = sTbBreak = sTbBest = sTbCreak = 0;
    sTbPicks = TB_PICKS;
    sTbAim = sTbWant = sTbTurn = 0;
    sTbHold = 0;
    Mg_ChipsReset(TB_CX - 40, TB_CX + 40, 160);
    TbDraw(false);
    TbFoot();
}

static int TumblerUpdate(const UiTouch *t)
{
    static const u8 kSteel[4] = { TC_WHITE, TC_MUTED, TC_WHITE, TC_GOLD };
    sT++;
    Mg_ChipsTick();
    if (sDone) {                                    // it turned all the way: a glint, then the score
        int f = FIN_T - sDone;
        Mg_Glint(TB_CX, TB_CY - 3, sDone > 2 ? 1 + (f % 8 < 4 ? f % 8 : 8 - f % 8) : 0);
        TbDraw(false);
        return --sDone ? -1 : sScore;
    }
    if (sT >= TB_LIMIT || (!sTbPicks && !sTbBreak)) {               // not open (the score stays under 40)
        gMgNote = sTbPicks ? "The lock held." : "The last pick snapped.";
        return clamp_s32(sTbBest * 30 / TB_OPEN, 0, 30);
    }
    if (sTbBreak)
        sTbBreak--;
    bool held = t->held && t->y >= MG_AREA_Y;
    if (!held)
        sTbHold = 0;
    else if (!sTbHold && !sTbBreak)
        sTbHold = t->y < TB_CY + 8 ? 1 : 2;
    if (sTbHold == 1 && sTbTurn < (6 << 8)) {       // the pick follows the stylus round the keyhole
        int dx = t->x - TB_CX, dy = TB_CY - t->y;                   // dy up
        if (dx * dx + dy * dy >= 100) {
            int a = 64 - Mg_Angle(dx, dy);                           // binary degrees clockwise from straight up
            if (dy <= 0)
                a = dx < 0 ? -64 : 64;
            sTbWant = clamp_s32(a * 360, -TB_AIM_MAX * 256, TB_AIM_MAX * 256);    // 360/256 degrees, 24.8
        }
    }
    sTbAim += (sTbWant - sTbAim) / 3;
    bool strain = false;
    if (sTbHold == 2 && !sTbBreak) {
        s32 stop = TbStop() << 8;
        sTbTurn += 3 << 8;
        if (++sTbCreak % 14 == 1)
            Sfx_Mg(MGS_CREAK);
        if (sTbTurn >= stop) {
            sTbTurn = stop;
            strain = stop < (TB_OPEN << 8);
        }
        if ((sTbTurn >> 8) > sTbBest)
            sTbBest = sTbTurn >> 8;
        if (sTbTurn >= (TB_OPEN << 8)) {
            Sfx_Mg(MGS_LOCK);
            Mg_Flash("Open", TC_GREEN);
            Mg_Chips(TB_CX, TB_CY, 4, true, kBrass);
            int over = sT - 10 * 60;
            sScore = clamp_s32(100 - 15 * (TB_PICKS - sTbPicks) - (over > 0 ? over / 60 : 0), 45, 100);
            sDone = FIN_T;
        }
    } else {                                        // let go: the plug springs back
        sTbCreak = 0;
        sTbTurn = sTbTurn > (8 << 8) ? sTbTurn - (8 << 8) : 0;
    }
    if (strain && ++sTbWear >= sTbWearMax) {        // worn through
        strain = false;
        sTbPicks--;
        sTbWear = 0;
        sTbBreak = TB_BREAK_T;
        sTbHold = 0;
        Sfx_Mg(MGS_SNAP);
        Mg_Flash("Snapped", TC_RED);
        Mg_Chips(TB_CX, TB_CY - 12, 5, true, kSteel);
    }
    TbDraw(strain);
    if (++sFootT >= 8) {
        sFootT = 0;
        TbFoot();
    }
    return -1;
}

const MgGame gMgTumbler = { "Tumbler", "Drag above the keyhole to swing the pick. Hold below it to turn the lock: it turns "
                            "further the closer the pick is to the right spot. A pick held against a stop wears out and snaps.",
                            TumblerBegin, TumblerUpdate, 0, NULL, NULL };
