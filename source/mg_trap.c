// Trapping minigames: track a unique creature, then snare it.
//
//   track - a patch of leaf piles. The first prints are shown; each pair
//           points toward the next. Tap the pile where the trail continues.
//           Wrong taps rustle (3 rustles and it bolts); the scent fades with
//           time. Higher Trapping level = fewer prints with no clear lean.
//   snare - the creature wanders past your snare. Tap when it steps on it.
//           Three tries; each miss makes it warier and faster.
// Each has two twists: Track - Spot, Scent; Snare - Tension, Knot (see their sections).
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

// ================================================================== track
// The art: every cell of the brush starts under a pile of leaves (tracking-leaves.png);
// brushing the right one aside shows the creature's prints (tracks.jpg, picked by life.json trap "track"),
// turned toward where the trail goes next. A print with no clear lean is faint and faces the way it came.

#define TK_COLS 7
#define TK_ROWS 4
#define TK_CW   30
#define TK_CH   20
#define TK_X    23
#define TK_Y    72
#define NOISE_X 140                 // (right-handed, the stylus hides the right) the noise count and the
                                    // scent bar (H64, was H120) kept off the screen's right
#define TK_MAXLEN 14
enum { TD_UP, TD_RIGHT, TD_DOWN };

static u8 sPathC[TK_MAXLEN], sPathR[TK_MAXLEN], sHintOk[TK_MAXLEN];
static u8 sLen, sShown, sNoise;
static bool sOpen[TK_COLS][TK_ROWS];
static int sScent;
static u8 sNoiseMax;            // rustles before it bolts: 3, +1 every 5 Trapping levels, max 8

// Brushing a pile aside: a burst of single leaves (cut from tracking-leaves.png) flies
// off in random directions, spinning and shrinking away. Up to 8 at once, in the games' prop OAM slots,
// each with its own affine matrix.
#define LF_N 8
typedef struct { s32 x, y, vx, vy; s16 ang, spin; u8 life, ui; } Leaf;
static Leaf sLeaf[LF_N];
static u8 sLeafN = LF_N;        // Spot: 4 (the bushes take the other prop slots)

static void LeafBurst(int cx, int cy)
{
    static const u8 kUi[3] = { UISPR_LEAF_Y, UISPR_LEAF_G, UISPR_LEAF_R };
    int n = 4 + (int)Rng_Range(2);
    for (int i = 0; i < sLeafN && n > 0; i++) {
        Leaf *l = &sLeaf[i];
        if (l->life)
            continue;
        int a = (int)Rng_Range(360);
        int sp = 300 + (int)Rng_Range(420);                 // 1.2..2.8 px / frame
        l->x = cx << 8; l->y = cy << 8;
        l->vx = (cosLerp(degreesToAngle(a)) * sp) >> 12;
        l->vy = ((sinLerp(degreesToAngle(a)) * sp) >> 12) - 160;   // a little lift
        l->ang = (s16)Rng_Range(360);
        l->spin = (s16)((Rng_Range(2) ? 1 : -1) * (8 + (int)Rng_Range(14)));
        l->life = (u8)(22 + Rng_Range(10));
        l->ui = kUi[Rng_Range(3)];
        n--;
    }
}

static void LeafUpdate(void)
{
    for (int i = 0; i < sLeafN; i++) {
        Leaf *l = &sLeaf[i];
        u8 oam = (u8)(MG_OAM_FIRST + i);
        if (!l->life) {
            SubGfx_UiSpin(oam, UISPR_LEAF_Y, 0, 0, (u8)(2 + i), 0, 0, 1, false);
            continue;
        }
        l->life--;
        l->x += l->vx; l->y += l->vy;
        l->vx = l->vx * 15 / 16;                            // air drag, then they flutter down
        l->vy = l->vy * 15 / 16 + 10;
        l->ang = (s16)((l->ang + l->spin + 360) % 360);
        int scale = l->life >= 12 ? 256 : 96 + l->life * 160 / 12;
        SubGfx_UiSpin(oam, l->ui, l->x >> 8, l->y >> 8, (u8)(2 + i), l->ang, scale, 1, true);
    }
}

static void Leaves(int c, int r, bool show)
{
    if (!show)
        LeafBurst(TK_X + c * TK_CW + TK_CW / 2, TK_Y + r * TK_CH);
    // bottom rows in front (lower OAM id wins); the pile rises 10 px above its cell
    u8 oam = (u8)(MG_OAM_X_FIRST + (TK_ROWS - 1 - r) * TK_COLS + c);
    SubGfx_UiEx(oam, UISPR_LEAVES, TK_X + c * TK_CW - 1, TK_Y + r * TK_CH - 10, 2, ((c * 5 + r * 3) % 3) == 0, show);
}

// Opened cells: a patch of the farm plot's dirt (farming-node-icon), with the creature's
// prints pressed in on the trail, bare where you guessed wrong. One sprite in the slot the cell's leaves used,
// under the text layer (the den ring) and behind the leaf piles of the row below.
static void Patch(int c, int r, u8 ui, bool faint)
{
    u8 oam = (u8)(MG_OAM_X_FIRST + (TK_ROWS - 1 - r) * TK_COLS + c);
    int x = TK_X + c * TK_CW - 1, y = TK_Y + r * TK_CH - 6;
    bool flip = ui != UISPR_PRINT_RIGHT && ((c * 3 + r) & 1);           // vary the dirt; never turn prints around
    if (faint)
        SubGfx_UiFaded(oam, ui, x, y, 2, true);
    else
        SubGfx_UiEx(oam, ui, x, y, 2, flip, true);
}

static int StepDir(int i)       // the heading from print i to print i + 1
{
    return sPathC[i + 1] > sPathC[i] ? TD_RIGHT : sPathR[i + 1] < sPathR[i] ? TD_UP : TD_DOWN;
}

static void Print(int i)
{
    int c = sPathC[i], r = sPathR[i];
    sOpen[c][r] = true;
    Leaves(c, r, false);
    static const u8 kSpr[3] = { UISPR_PRINT_UP, UISPR_PRINT_RIGHT, UISPR_PRINT_DOWN };
    bool clue = i + 1 < sLen && sHintOk[i];
    int dir;
    if (clue)
        dir = StepDir(i);
    else {                                          // smudged: tells you nothing (any way it could have gone)
        u8 opts[3], n = 0;
        if (r > 0) opts[n++] = TD_UP;
        if (c < TK_COLS - 1) opts[n++] = TD_RIGHT;
        if (r < TK_ROWS - 1) opts[n++] = TD_DOWN;
        dir = n ? opts[Rng_Range(n)] : TD_RIGHT;
    }
    Patch(c, r, kSpr[dir], !clue && i + 1 < sLen);
    if (i == sLen - 1)
        Text_Ring(TK_X + c * TK_CW + TK_CW / 2, TK_Y + r * TK_CH + TK_CH / 2, 9, TC_GOLD);   // the den
}

static void MakeTrail(void)
{
    u8 c = 0, r = (u8)Rng_Range(TK_ROWS);
    bool used[TK_COLS][TK_ROWS];
    memset(used, 0, sizeof used);
    sLen = 0;
    int clue = 40 + gLife.level[LIFE_TRAPPING] * 2;   // % of prints that read clearly
    while (sLen < TK_MAXLEN) {
        sPathC[sLen] = c; sPathR[sLen] = r;
        sHintOk[sLen] = (int)Rng_Range(100) < (clue > 85 ? 85 : clue);
        used[c][r] = true;
        sLen++;
        if (c == TK_COLS - 1)
            break;
        // step: right, or up/down if free (never back)
        u8 opts[3], n = 0;
        opts[n++] = 0;
        if (r > 0 && !used[c][r - 1]) opts[n++] = 1;
        if (r < TK_ROWS - 1 && !used[c][r + 1]) opts[n++] = 2;
        u8 o = opts[Rng_Range(n)];
        if (Rng_Range(100) < 25) o = 0;            // it wanders: more turns to read
        if (o == 0) c++; else if (o == 1) r--; else r++;
    }
    if (sPathC[sLen - 1] != TK_COLS - 1) {          // ran out of length: finish straight east
        while (sPathC[sLen - 1] < TK_COLS - 1 && sLen < TK_MAXLEN) {
            sPathC[sLen] = sPathC[sLen - 1] + 1; sPathR[sLen] = sPathR[sLen - 1]; sHintOk[sLen] = 1;
            sLen++;
        }
    }
}

static void TrailBegin(void)
{
    sT = 0;
    sShown = 1;
    sNoise = 0;
    sNoiseMax = (u8)(3 + (gLife.level[LIFE_TRAPPING] - 1) / 5);
    if (sNoiseMax > 8)
        sNoiseMax = 8;
    memset(sLeaf, 0, sizeof sLeaf);
    sScent = 1100 - gMgDifficulty * 80;
    memset(sOpen, 0, sizeof sOpen);
    for (int d = 0; d < 3; d++) {                   // this creature's prints; smudged ones half sunk into the dirt
        u8 ui = (u8)(UISPR_PRINT_UP + d);
        SubGfx_UiFrame(ui, gMgTrackType);
        SubGfx_UiFade(ui, 13, RGB15(13, 7, 3), 60);     // ink only (hw 13..15)
    }
    MakeTrail();
    for (int c = 0; c < TK_COLS; c++)
        for (int r = 0; r < TK_ROWS; r++)
            Leaves(c, r, true);
    // 28 red / yellow / green piles read as a wall of noise: the piles one autumn tone (after their first draw:
    // the colours load with it), so the prints and the bright leaves flying off a brushed pile stand out
    SubGfx_UiTint(UISPR_LEAVES, RGB15(17, 12, 5), 78);
    Print(0);
    Text_Draw(TK_X, 166, "Scent", TC_MUTED);
    SubGfx_GaugeOpen(0, BAR_WOOD_H64, TK_X + 40, 167);     // the bar kit
}

static int TrailUpdate(const UiTouch *t)
{
    sT++;
    LeafUpdate();
    sScent--;
    if ((sT & 7) == 0) {
        SubGfx_GaugeFill(0, sScent * 1000 / (1100 - gMgDifficulty * 80), BTONE_ORANGE);
        char b[16];
        snprintf(b, sizeof b, "Noise %u/%u", sNoise, sNoiseMax);
        Text_FillRect(NOISE_X, 166, 60, 12, TC_CLEAR);
        Text_Draw(NOISE_X, 166, b, sNoise ? TC_RED : TC_MUTED);
    }
    if (sScent <= 0) {
        gMgNote = "The trail went cold.";
        Sfx_Mg(MGS_SCURRY);
        return 0;
    }
    if (!t->down || !Ui_In(t->x, t->y, TK_X, TK_Y, TK_COLS * TK_CW, TK_ROWS * TK_CH))
        return -1;
    int c = (t->x - TK_X) / TK_CW, r = (t->y - TK_Y) / TK_CH;
    if (sOpen[c][r])
        return -1;                                  // already brushed aside
    Sfx_Mg(MGS_LEAVES);                             // the leaves brushed aside
    if (sPathC[sShown] == c && sPathR[sShown] == r) {
        Print(sShown++);
        if (sShown >= sLen)
            return clamp_s32(100 - sNoise * 60 / sNoiseMax, 0, 100);
        return -1;
    }
    sNoise++;                                       // wrong pile: the leaves rustle, nothing underneath
    Sfx_Mg(MGS_TWIG);
    sOpen[c][r] = true;
    Leaves(c, r, false);
    Patch(c, r, UISPR_DIRT, false);
    if (sNoise >= sNoiseMax) {
        gMgNote = "It heard you and bolted.";
        Sfx_Mg(MGS_SCURRY);
        return 0;
    }
    return -1;
}

// ---- Track twists
//   Spot  - four bushes (MapleStory farm bushes, tools/life_art.py). The creature hides in one and now and then
//           peeks out over it; others just rustle in the wind. Tap the bush while it's peeking: three sightings
//           and you know where it beds down. Taps on an empty bush make noise.
//   Scent - the brush with no trail to see. Hold the stylus on the piles and sniff: the warmth gauge rises the
//           nearer the den you are (sniffing uses the scent up faster). Tap the pile you think hides it; a
//           wrong pile makes noise but shows prints pointing toward the den.
// Both keep the plain game's scent clock and noise limit, and score the same way (noise costs points).
enum { TKV_TRAIL, TKV_SPOT, TKV_SCENT };
static int TrackScore(void) { return clamp_s32(100 - sNoise * 60 / sNoiseMax, 0, 100); }

static void TrackClock(int maxScent, int y)
{
    SubGfx_GaugeFill(0, sScent * 1000 / maxScent, BTONE_ORANGE);
    char b[16];
    snprintf(b, sizeof b, "Noise %u/%u", sNoise, sNoiseMax);
    Text_FillRect(NOISE_X, y, 60, 12, TC_CLEAR);
    Text_Draw(NOISE_X, y, b, sNoise ? TC_RED : TC_MUTED);
}

// ---- Spot
#define SP_N 4
#define SP_Y 112                    // bush tops (64x32 each, side by side)
#define SP_BOT (SP_Y + 32)
#define SP_NEED 3
#define SP_LO 48                    // the creature's rise (its 64x64 box top = SP_BOT - rise): hidden ..
#define SP_HI 82                    // .. peeking over the bush
#define OAM_BUSH (MG_OAM_FIRST + 4) // 4: in front of the creature (SOAM_SPECIMEN); leaves fly in 1..4
enum { SPP_HIDE, SPP_UP, SPP_PEEK, SPP_DOWN };
static u8 sSpIn, sSpSeen, sSpPhase, sSpLook[SP_N];
static int sSpT, sSpRise, sSpGap;
static u8 sSpShake[SP_N];
static int sSpGlowX, sSpGlowY, sSpGlowT;    // the "spotted" glint, erased after a moment

static void SpotBushes(void)
{
    for (int i = 0; i < SP_N; i++) {
        int sh = sSpShake[i] ? ((sSpShake[i] >> 1) & 1 ? 1 : -1) : 0;
        SubGfx_UiEx((u8)(OAM_BUSH + i), (u8)(UISPR_BUSH1 + sSpLook[i]), i * 64 + sh, SP_Y + (sSpShake[i] & 2 ? 1 : 0),
                    2, (i & 1) != 0, true);
        if (sSpShake[i])
            sSpShake[i]--;
    }
}

static void SpotRustle(int b)
{
    sSpShake[b] = 14;
    LeafBurst(b * 64 + 22 + (int)Rng_Range(20), SP_Y + 6);
}

static void SpotCreature(void)
{
    bool show = sSpRise > SP_LO;
    SubGfx_Specimen(gMgSpecies, sSpIn * 64, SP_BOT - sSpRise, false, show);
}

static void SpotMove(void)                  // it slips off to another bush (which rustles)
{
    u8 b = (u8)Rng_Range(SP_N - 1);
    sSpIn = (u8)(b >= sSpIn ? b + 1 : b);
    SpotRustle(sSpIn);
}

static void SpotBegin(void)
{
    sLeafN = 4;
    for (int i = 0; i < SP_N; i++) {
        sSpLook[i] = (u8)(i & 1);
        sSpShake[i] = 0;
    }
    sSpIn = (u8)Rng_Range(SP_N);
    sSpSeen = 0;
    sSpPhase = SPP_HIDE;
    sSpRise = SP_LO;
    sSpGap = 50;
    sSpGlowT = 0;
    // window 0 = the strip under the bushes: no sprites there, so the creature's box (below its peeking head)
    // never shows under a bush (the bushes cover the rest)
    Ui_SubWindow(0, (u16)(0 << 8 | 255), (u16)((SP_BOT << 8) | 160));
    REG_WININ_SUB = (u16)((REG_WININ_SUB & 0xFF00) | 0x2F);
    REG_WINOUT_SUB = 0x3F;
    REG_DISPCNT_SUB |= DISPLAY_WIN0_ON;
    SpotBushes();
    SpotCreature();
    Text_Draw(TK_X, 166, "Scent", TC_MUTED);
    SubGfx_GaugeOpen(0, BAR_WOOD_H64, TK_X + 40, 167);
    Text_Draw(TK_X, 179, "Seen 0/3", TC_MUTED);
}

static int SpotUpdate(const UiTouch *t)
{
    switch (sSpPhase) {
    case SPP_HIDE:
        if (--sSpGap <= 0) {
            if (Rng_Range(100) < 60) {              // it peeks
                sSpPhase = SPP_UP;
            } else {                                // the wind in another bush
                u8 b = (u8)Rng_Range(SP_N - 1);
                SpotRustle(b >= sSpIn ? b + 1 : b);
                sSpGap = 25 + (int)Rng_Range(35);
            }
        }
        break;
    case SPP_UP:
        sSpRise += 4;
        if (sSpRise >= SP_HI) {
            sSpRise = SP_HI;
            sSpPhase = SPP_PEEK;
            sSpT = 50 - gMgDifficulty * 5;          // ~0.75 s up at difficulty 1, ~0.4 s at 5
        }
        break;
    case SPP_PEEK:
        if (--sSpT <= 0)
            sSpPhase = SPP_DOWN;
        break;
    case SPP_DOWN:
        sSpRise -= 4;
        if (sSpRise <= SP_LO) {
            sSpRise = SP_LO;
            sSpPhase = SPP_HIDE;
            sSpGap = 30 + (int)Rng_Range(40);
            if (Rng_Range(2))
                SpotMove();
        }
        break;
    }
    if (t->down && t->y >= SP_Y - 34 && t->y < SP_BOT + 6) {
        int b = t->x / 64;
        if (b == sSpIn && sSpRise > SP_LO + 4) {    // caught it peeking (tall ones show early: any glimpse counts)
            sSpSeen++;
            Sfx_Mg(MGS_PEEK);                       // spotted
            if (sSpGlowT)
                Mg_Sparkle(sSpGlowX, sSpGlowY, 0, TC_CLEAR);
            sSpGlowX = b * 64 + 32;
            sSpGlowY = SP_BOT - sSpRise + 30;
            sSpGlowT = 24;
            Mg_Sparkle(sSpGlowX, sSpGlowY, 4, TC_GOLD);
            char m[24];
            snprintf(m, sizeof m, "Spotted! %u/%u", sSpSeen, SP_NEED);
            Mg_Flash(m, TC_GOLD);
            snprintf(m, sizeof m, "Seen %u/%u", sSpSeen, SP_NEED);
            Text_FillRect(TK_X, 179, 70, 12, TC_CLEAR);
            Text_Draw(TK_X, 179, m, TC_GREEN);
            if (sSpSeen >= SP_NEED) {
                gMgNote = NULL;
                return TrackScore();
            }
            sSpRise = SP_LO;                        // it ducks and slips away
            sSpPhase = SPP_HIDE;
            sSpGap = 40 + (int)Rng_Range(30);
            SpotMove();
        } else {
            sNoise++;
            SpotRustle(b);
            Sfx_Mg(MGS_RUSTLE);
            if (sNoise >= sNoiseMax) {
                gMgNote = "It heard you and bolted.";
                Sfx_Mg(MGS_SCURRY);
                return 0;
            }
            Mg_Flash("Rustle... nothing there", TC_RED);
        }
    }
    if (sSpGlowT && --sSpGlowT == 0)
        Mg_Sparkle(sSpGlowX, sSpGlowY, 0, TC_CLEAR);
    SpotBushes();
    SpotCreature();
    return -1;
}

// ---- Scent
static u8 sDenC, sDenR;
static int sWarm, sTapT, sTapX, sTapY;

static void ScentClue(int c, int r)          // a wrong pile: prints in the dirt, heading for the den
{
    int dc = sDenC - c, dr = sDenR - r;
    u8 oam = (u8)(MG_OAM_X_FIRST + (TK_ROWS - 1 - r) * TK_COLS + c);
    int x = TK_X + c * TK_CW - 1, y = TK_Y + r * TK_CH - 6;
    if (abs_s32(dc) >= abs_s32(dr))
        SubGfx_UiEx(oam, UISPR_PRINT_RIGHT, x, y, 2, dc < 0, true);   // left = the right-hand prints, mirrored
    else
        SubGfx_UiEx(oam, dr < 0 ? UISPR_PRINT_UP : UISPR_PRINT_DOWN, x, y, 2, false, true);
}

static void ScentBegin(void)
{
    sDenC = (u8)(3 + Rng_Range(TK_COLS - 3));
    sDenR = (u8)Rng_Range(TK_ROWS);
    sWarm = 0;
    sTapT = -1;
    for (int c = 0; c < TK_COLS; c++)
        for (int r = 0; r < TK_ROWS; r++)
            Leaves(c, r, true);
    Text_Draw(TK_X, 156, "Warm", TC_MUTED);
    SubGfx_GaugeOpen(1, BAR_WATER_TUBE, TK_X + 40, 152);
    SubGfx_GaugeSeg(1, 0, 550, 820, BTONE_ZGOLD);
    SubGfx_GaugeSeg(1, 1, 820, 1000, BTONE_ZRED);
    Text_Draw(TK_X, 176, "Scent", TC_MUTED);
    SubGfx_GaugeOpen(0, BAR_WOOD_H64, TK_X + 40, 177);
}

static int ScentUpdate(const UiTouch *t)
{
    bool over = t->held && Ui_In(t->x, t->y, TK_X, TK_Y, TK_COLS * TK_CW, TK_ROWS * TK_CH);
    int want = 0;
    if (over) {
        int c = (t->x - TK_X) / TK_CW, r = (t->y - TK_Y) / TK_CH;
        int dc = c - sDenC, dr = r - sDenR, d2 = dc * dc + dr * dr;
        want = d2 == 0 ? 960 : d2 <= 1 ? 760 : d2 <= 2 ? 620 : d2 <= 4 ? 460 : d2 <= 8 ? 300 : d2 <= 13 ? 170 : 60;
        want += (int)Rng_Range(61) - 30;
        sScent--;                                   // sniffing hard uses the scent up faster
        Sfx_Mg(MGS_SNIFF);
    }
    sWarm += (want - sWarm) / (over ? 5 : 8);
    if ((sT & 1) == 0)
        SubGfx_GaugeNeedle(1, clamp_s32(sWarm, 0, 1000));
    if (t->down) {
        sTapT = 0;
        sTapX = t->x;
        sTapY = t->y;
    } else if (sTapT >= 0 && t->held) {
        sTapT++;
        if (abs_s32(t->x - sTapX) + abs_s32(t->y - sTapY) > 8)
            sTapT = 99;                             // it's a sniff, not a tap
    }
    if (!t->up || sTapT < 0 || sTapT > 8)           // 8 frames, was 14: a short sniff dug the pile
        return -1;
    sTapT = -1;
    if (!Ui_In(sTapX, sTapY, TK_X, TK_Y, TK_COLS * TK_CW, TK_ROWS * TK_CH))
        return -1;
    int c = (sTapX - TK_X) / TK_CW, r = (sTapY - TK_Y) / TK_CH;
    if (sOpen[c][r])
        return -1;
    sOpen[c][r] = true;
    Leaves(c, r, false);
    Sfx_Mg(MGS_LEAVES);
    if (c == sDenC && r == sDenR) {                 // the den: its prints, the gold ring
        Patch(c, r, UISPR_PRINT_UP, false);
        Text_Ring(TK_X + c * TK_CW + TK_CW / 2, TK_Y + r * TK_CH + TK_CH / 2, 9, TC_GOLD);
        Mg_Flash("Found its den!", TC_GOLD);
        return TrackScore();
    }
    sNoise++;
    Sfx_Mg(MGS_TWIG);
    ScentClue(c, r);
    if (sNoise >= sNoiseMax) {
        gMgNote = "It heard you and bolted.";
        Sfx_Mg(MGS_SCURRY);
        return 0;
    }
    return -1;
}

static void TrackBegin(void)
{
    sLeafN = LF_N;
    if (gMgVariant == TKV_TRAIL) {
        TrailBegin();
        return;
    }
    sT = 0;
    sNoise = 0;
    sNoiseMax = (u8)(3 + (gLife.level[LIFE_TRAPPING] - 1) / 5);
    if (sNoiseMax > 8)
        sNoiseMax = 8;
    memset(sLeaf, 0, sizeof sLeaf);
    sScent = 1100 - gMgDifficulty * 80;
    memset(sOpen, 0, sizeof sOpen);
    for (int d = 0; d < 3; d++) {                   // this creature's prints (Scent's clues)
        u8 ui = (u8)(UISPR_PRINT_UP + d);
        SubGfx_UiFrame(ui, gMgTrackType);
    }
    if (gMgVariant == TKV_SPOT)
        SpotBegin();
    else
        ScentBegin();
}

static int TrackUpdate(const UiTouch *t)
{
    if (gMgVariant == TKV_TRAIL)
        return TrailUpdate(t);
    sT++;
    LeafUpdate();
    int maxScent = 1100 - gMgDifficulty * 80;
    sScent--;
    if ((sT & 7) == 0)
        TrackClock(maxScent, gMgVariant == TKV_SCENT ? 176 : 166);
    if (sScent <= 0) {
        gMgNote = "The trail went cold.";
        Sfx_Mg(MGS_SCURRY);
        return 0;
    }
    return gMgVariant == TKV_SPOT ? SpotUpdate(t) : ScentUpdate(t);
}

static const char *const kTrackV[] = { "", "Spot", "Scent" };
static const char *const kTrackH[] = { "", "Tap the bush while the animal is peeking out.", "Hold on a pile to sniff it. The scent gets stronger near the den, so tap the den's pile once you find it." };
const MgGame gMgTrack = { "Track", "Tap leaf piles to clear them. Clear prints point the way to the next pile, but faint ones lead nowhere. Wrong piles make noise, so find the den before the scent fades!", TrackBegin, TrackUpdate,
                          3, kTrackV, kTrackH };

// ================================================================== snare

#define SN_TRAP_X 128
#define SN_Y      84            // specimen box top (64x64, feet on the bottom edge)
#define SN_X0     12
#define SN_X1     180
static int sMinX = SN_X0;      // the creature's left end (the Tension twist: right of its gauge)

static s32 sX, sV;              // 24.8 box left, velocity
static int sPause, sTries, sWary;
static bool sGhost;                                 // (fork CE) Ghostwire Snare: the first miss still catches

// The snare (the art): a deadfall while the creature can only be hunted, the tame trap
// once it's ready to be tamed (gMgTame). It sits behind the creature; it jolts when sprung, and on a catch
// it comes down in front of it.
static int sSprung;

// (the fishing reel's feel) the animal faces the way it walks and steps as it goes, a miss startles it
// (a hop, dust off the snare); a catch rattles the snare with the animal kicking inside and glints, an escape
// runs it off the screen, each before the score
static int sSpecX = -1000, sWalk, sHop, sEndT, sEndScore, sEndX, sGlX = -1, sGlY;
static bool sFaceR;
#define SN_END_T 40
static const u8 kDust[4] = { TC_MUTED, TC_CHIP_EDGE, TC_MUTED, TC_GOLD };

static void SnSpec(int x)           // the walking animal at x
{
    if (sSpecX > -1000 && x != sSpecX) {
        sFaceR = x > sSpecX;
        sWalk += abs_s32(x - sSpecX);
    }
    sSpecX = x;
    int y = SN_Y - ((sWalk / 6) & 1);
    if (sHop > 0) {
        y -= sHop * (12 - sHop) / 8;
        sHop--;
    }
    SubGfx_SpecimenFlip(sFaceR);
    SubGfx_Specimen(gMgSpecies, x, y, false, true);
}

static void SnMiss(void)            // sprung on nothing
{
    Mg_Chips(SN_TRAP_X, SN_Y + 60, 5, true, kDust);
    sHop = 12;
}

static void SnGlint(int x, int y)
{
    if (sGlX >= 0)
        Mg_Sparkle(sGlX, sGlY, 0, TC_CLEAR);
    sGlX = x;
    sGlY = y;
    if (x >= 0)
        Mg_Sparkle(x, y, 3, TC_GOLD);
}

static void DrawSnare(bool caught)
{
    if (caught)
        Sfx_Mg(MGS_TRAP);                           // the snare snaps shut on it
    u8 ui = gMgTame ? UISPR_TRAP_TAME : UISPR_TRAP_HUNT;
    SubGfx_UiEx(MG_OAM_FIRST, ui, SN_TRAP_X - 32, SN_Y + 2 + (sSprung > 0 ? 2 : 0), caught ? 1 : 2, false, true);
}

static void TapBegin(void)
{
    sT = 0;
    sMinX = SN_X0;
    sX = FX_FROM(sMinX);
    sV = FX_ONE * (8 + gMgDifficulty * 2) / 10;
    sPause = 0;
    sTries = 3;
    sWary = 0;
    sGhost = Life_ToolKnob(LIFE_TRAPPING, LTK_LEGEND) == LEG_GHOSTWIRE;
    sSprung = 0;
    DrawSnare(false);
    SubGfx_Specimen(gMgSpecies, sMinX, SN_Y, false, true);
    Text_Draw(8, 168, "Tries", TC_MUTED);
}

static int TapUpdate(const UiTouch *t)
{
    char b[8];
    sT++;
    if (sPause > 0) {
        sPause--;
    } else {
        sX += sV;
        if (FX_INT(sX) >= SN_X1) { sX = FX_FROM(SN_X1); sV = -sV; }
        if (FX_INT(sX) <= sMinX) { sX = FX_FROM(sMinX); sV = -sV; }
        if (Rng_Range(1000) < 12u + sWary * 4u) {   // sniffs around, sometimes turns back
            sPause = 10 + (int)Rng_Range(30);
            if (Rng_Range(2))
                sV = -sV;
        }
    }
    SnSpec(FX_INT(sX));
    if (sSprung > 0 && --sSprung == 0)
        DrawSnare(false);
    if ((sT & 15) == 0) {
        snprintf(b, sizeof b, "%d", sTries);
        Text_FillRect(44, 168, 20, 12, TC_CLEAR);
        Text_Draw(44, 168, b, TC_WHITE);
        DrawSnare(false);
    }
    if (t->down && t->y >= MG_AREA_Y) {
        int cx = FX_INT(sX) + 32;
        sSprung = 8;
        bool ghost = sGhost;
        sGhost = false;
        if (ghost || abs_s32(cx - SN_TRAP_X) <= (12 - gMgDifficulty) * Life_ToolKnob(LIFE_TRAPPING, LTK_WINDOW) / 100) {   // (fork CA) the snare kit
            SubGfx_Specimen(gMgSpecies, SN_TRAP_X - 32, SN_Y, false, true);
            DrawSnare(true);
            return 100;
        }
        DrawSnare(false);
        SnMiss();
        if (--sTries <= 0) {
            gMgNote = "It slipped away.";
            Sfx_Mg(MGS_SCURRY);
            return 0;
        }
        sWary++;
        sV = sV * 5 / 4;
        Sfx_Mg(MGS_SNAP);                           // sprung on nothing
        Mg_Flash("Snap! Missed", TC_RED);
    }
    return -1;
}

// ---- Snare twists
//   Tension - the snare's line runs from the trap to your hand. Hold and drag down to pull it taut: the gauge
//             shows the tension, the green band (it drifts) is "set". Your hand trembles. Each time the creature
//             walks over the trap the snare springs if the line is in the green; slack or too tight, it walks
//             on (a try lost). Held in the red too long, the line snaps (a try lost).
//   Knot    - tie the noose before the creature arrives: trace the rope's dotted path (from the green end,
//             round the loop over the trap, to the gold end) with the stylus. Stray off it and the knot slips
//             (start over); the creature reaching the trap first sees the loose rope and backs off (a try).
// Three tries each, like the plain game; a catch is a catch (trapping scores pass / fail).
enum { SNV_TAP, SNV_TENSION, SNV_KNOT };
#define SN_TX0 46                   // (right-handed, the stylus hides the right) the tension gauge is on
                                    // the left: the creature keeps right of it, the stake beside it
#define OAM_STAKE MG_OAM_X_FIRST    // the coil of rope on its stake (behind the creature)
#define STAKE_X 2
#define STAKE_Y (SN_Y + 70 - 64)
#define TRIG_X SN_TRAP_X            // the trap's trigger, where the line ties on
#define TRIG_Y (SN_Y + 46)

static void DrawTries(void)
{
    char b[8];
    snprintf(b, sizeof b, "%d", sTries);
    Text_FillRect(44, 168, 20, 12, TC_CLEAR);
    Text_Draw(44, 168, b, TC_WHITE);
}

// Ghostwire Snare: the first miss still catches; in every twist (was the plain game only)
static int GhostCatch(void)
{
    sGhost = false;
    SubGfx_Specimen(gMgSpecies, SN_TRAP_X - 32, SN_Y, false, true);
    DrawSnare(true);
    return 100;
}

static void TwistMiss(const char *msg)
{
    Sfx_Mg(MGS_SNAP);
    SnMiss();
    sTries--;
    sWary++;
    sV = sV * 5 / 4;
    DrawTries();
    if (sTries > 0)
        Mg_Flash(msg, TC_RED);
}

static void Wander(int x1)                  // the plain game's back-and-forth walk, within sMinX..x1
{
    if (sPause > 0) {
        sPause--;
        return;
    }
    sX += sV;
    if (FX_INT(sX) >= x1) { sX = FX_FROM(x1); sV = -sV; }
    if (FX_INT(sX) <= sMinX) { sX = FX_FROM(sMinX); sV = -sV; }
    if (Rng_Range(1000) < 12u + sWary * 4u) {
        sPause = 10 + (int)Rng_Range(30);
        if (Rng_Range(2))
            sV = -sV;
    }
}

// ---- Tension
#define TN_GX 0                     // the tension gauge (bar kit heat tube), top left
#define TN_GY 62
static int sTen, sTight, sSide, sLineX, sLineY;
static bool sNeedLetGo;

static void TenLine(int x, int y, bool show)
{
    if (sLineX >= 0) {
        Text_Line(TRIG_X, TRIG_Y, sLineX, sLineY, TC_CLEAR);
        Text_Line(TRIG_X + 1, TRIG_Y, sLineX + 1, sLineY, TC_CLEAR);
    }
    sLineX = -1;
    if (!show)
        return;
    Text_Line(TRIG_X + 1, TRIG_Y, x + 1, y, TC_CHIP_EDGE);                 // a 2 px cord: dark, lit gold when taut
    Text_Line(TRIG_X, TRIG_Y, x, y, sTen > 300 ? TC_GOLD : TC_LEGEND);
    sLineX = x;
    sLineY = y;
}

static void TenBand(int *lo, int *hi)
{
    int tri = (sT / 2) & 255;
    int c = 520 + ((tri < 128 ? tri : 255 - tri) - 64) * 2;
    int w = 240 - gMgDifficulty * 20 - sWary * 20;
    if (w < 110) w = 110;
    *lo = c - w / 2;
    *hi = c + w / 2;
}

static void TensionBegin(void)
{
    sTen = sTight = 0;
    sLineX = -1;
    sNeedLetGo = false;
    sSide = -1;
    SubGfx_GaugeOpen(0, BAR_HEAT_TUBE, TN_GX, TN_GY);
}

static int TensionUpdate(const UiTouch *t)
{
    Wander(SN_X1);
    int lo, hi;
    TenBand(&lo, &hi);
    bool held = t->held && t->y >= MG_AREA_Y && !sNeedLetGo;
    if (!t->held)
        sNeedLetGo = false;
    if (held) {
        int want = clamp_s32((t->y - 72) * 1000 / 100, 0, 1000);
        want += (sinLerp((sT * 700) & 32767) * (40 + sWary * 15)) >> 12;     // a trembling hand
        sTen += (want - sTen) / 3;
        sTen = clamp_s32(sTen, 0, 1000);
    } else {
        sTen = sTen > 50 ? sTen - 50 : 0;           // let go: the line goes slack
    }
    TenLine(t->x, t->y, held);
    // too tight for too long: the line snaps
    sTight = sTen >= 900 ? sTight + 1 : 0;
    if (sTight >= 10) {
        sTen = 0;
        sTight = 0;
        sNeedLetGo = true;
        TenLine(0, 0, false);
        if (sGhost)
            return GhostCatch();
        sSprung = 8;
        TwistMiss("Snap! The line broke");
        if (sTries <= 0) {
            gMgNote = "It slipped away.";
            Sfx_Mg(MGS_SCURRY);
            return 0;
        }
    }
    // the gauge: green "set" band, red snap zone, the tension as the liquid
    SubGfx_GaugeSeg(0, 0, lo, hi, BTONE_ZGREEN);
    SubGfx_GaugeSeg(0, 1, 900, 1000, BTONE_ZRED);
    bool set = sTen >= lo && sTen <= hi;
    SubGfx_GaugeSeg(0, 2, 0, sTen, sTen >= 900 ? BTONE_RED : set ? BTONE_GREEN : BTONE_ORANGE);
    SubGfx_GaugeSide(0, 0, lo, hi, BTONE_GREEN);
    SubGfx_GaugeSide(0, 1, 900, 1000, BTONE_RED);
    // the creature crossing the trap: the moment of truth
    int cx = FX_INT(sX) + 32;
    int side = cx < SN_TRAP_X ? -1 : 1;
    if (side != sSide) {
        sSide = side;
        if (set) {
            SubGfx_Specimen(gMgSpecies, SN_TRAP_X - 32, SN_Y, false, true);
            TenLine(0, 0, false);
            DrawSnare(true);
            return 100;
        }
        if (sGhost) {
            TenLine(0, 0, false);
            return GhostCatch();
        }
        sSprung = 6;
        TwistMiss(sTen < lo ? "Too slack: it walked right over" : "Too tight: it saw the line");
        if (sTries <= 0) {
            gMgNote = "It slipped away.";
            Sfx_Mg(MGS_SCURRY);
            return 0;
        }
    }
    SnSpec(FX_INT(sX));
    if (sSprung > 0 && --sSprung == 0)
        DrawSnare(false);
    else if (set && (sT & 3) == 0) {                // a taut, set line makes the trap quiver
        sSprung = 2;
        DrawSnare(false);
    }
    return -1;
}

// ---- Knot
#define KN_MAX 150
static s16 sKx[KN_MAX], sKy[KN_MAX];
static int sKn, sKk, sKOff, sKTol;
static bool sKTied;
static s32 sCx;                     // 24.8: the creature's box left; it walks in from the right

static void KnotAdd(int x, int y)
{
    if (sKn > 0) {                                  // resample at ~3 px
        int dx = x - sKx[sKn - 1], dy = y - sKy[sKn - 1];
        if (dx * dx + dy * dy < 9)
            return;
    }
    if (sKn < KN_MAX) {
        sKx[sKn] = (s16)x;
        sKy[sKn] = (s16)y;
        sKn++;
    }
}

static void KnotPath(void)
{
    sKn = 0;
    int cx = SN_TRAP_X, cy = SN_Y + 30, rx = 34, ry = 24;
    // the lead-in meets the loop's foot heading on round it (way), so the direction to trace reads at a glance;
    // half the time the whole knot is mirrored (it starts on the right)
    s8 way = Rng_Range(2) ? 1 : -1;
    int sx = way > 0 ? 30 : 226, sy = 150, ex = way > 0 ? 226 : 30, ey = 150;
    for (int i = 0; i <= 40; i++)                   // from the coil down to the loop's foot (a little sag)
        KnotAdd(sx + (cx - sx) * i / 40, sy + (cy + ry - sy) * i / 40 + 6 * i * (40 - i) / 400);
    for (int a = 0; a <= 360 + 12; a += 3)          // once round the trap
        KnotAdd(cx + ((sinLerp(degreesToAngle(a)) * rx * way) >> 12), cy + ((cosLerp(degreesToAngle(a)) * ry) >> 12));
    int lx = sKx[sKn - 1], ly = sKy[sKn - 1];
    for (int i = 0; i <= 40; i++)                   // and off to the tie-off
        KnotAdd(lx + (ex - lx) * i / 40, ly + (ey - ly) * i / 40 + 6 * i * (40 - i) / 400);
}

static void KnotDots(void)
{
    for (int i = 0; i < sKn; i += 2) {              // dark-rimmed dots: they read on any scene
        Text_FillRect(sKx[i] - 2, sKy[i] - 2, 4, 4, TC_WHITE);      // (4 px, near black; brown was lost on rock)
        Text_FillRect(sKx[i] - 1, sKy[i] - 1, 2, 2, TC_CHIP_OFF);
    }
    Text_Ring(sKx[0], sKy[0], 4, TC_GREEN);
    Text_Ring(sKx[sKn - 1], sKy[sKn - 1], 4, TC_GOLD);
}

static void KnotRope(int from, int to)              // the tied rope: a twisted strand over the dots
{
    if (from > 0)
        from--;
    for (int i = from; i < to; i++)                 // a 4 px cord: dark edge, then a twisted gold / amber core
        Text_FillRect(sKx[i] - 2, sKy[i] - 2, 4, 4, TC_WHITE);
    for (int i = from; i < to; i++)
        Text_FillRect(sKx[i] - 1, sKy[i] - 1 + ((i >> 1) & 1), 2, 1 + ((i & 1) ^ 1), (i & 2) ? TC_GOLD : TC_LEGEND);
}

static void KnotClear(void)
{
    for (int i = 0; i < sKk; i++)
        Text_FillRect(sKx[i] - 2, sKy[i] - 2, 4, 4, TC_CLEAR);
    sKk = 0;
    KnotDots();
}

static void KnotBegin(void)
{
    sKTol = 13 - gMgDifficulty;
    sKk = sKOff = 0;
    sKTied = false;
    sCx = FX_FROM(196);
    KnotPath();
    KnotDots();
}

static int KnotUpdate(const UiTouch *t)
{
    // the creature: in from the right, slowly toward the trap (sniffing now and then)
    int goal = SN_TRAP_X - 32;
    if (sPause > 0)
        sPause--;
    else {
        sCx -= FX_ONE * (4 + gMgDifficulty + sWary) / (sKTied ? 10 : 16);
        if (!sKTied && Rng_Range(1000) < 10)
            sPause = 15 + (int)Rng_Range(25);
    }
    if (FX_INT(sCx) <= goal) {
        if (sKTied) {                               // it walks into the noose
            SubGfx_Specimen(gMgSpecies, goal, SN_Y, false, true);
            DrawSnare(true);
            return 100;
        }
        if (sGhost)
            return GhostCatch();
        TwistMiss("It saw the loose rope and backed off");
        if (sTries <= 0) {
            gMgNote = "It slipped away.";
            Sfx_Mg(MGS_SCURRY);
            return 0;
        }
        sCx = FX_FROM(196);
        KnotClear();
    }
    SnSpec(FX_INT(sCx));
    if (sKTied)
        return -1;
    if (t->held && t->y >= MG_AREA_Y) {
        int best = -1, bd = 1 << 30;
        int j0 = sKk > 2 ? sKk - 2 : 0, j1 = sKk + 8 < sKn ? sKk + 8 : sKn - 1;
        for (int j = j0; j <= j1; j++) {
            int dx = t->x - sKx[j], dy = t->y - sKy[j], d = dx * dx + dy * dy;
            if (d < bd) { bd = d; best = j; }
        }
        if (bd <= sKTol * sKTol) {
            sKOff = 0;
            if (best >= sKk && (sKk > 0 || best <= 3)) {    // it must start at the green end
                KnotRope(sKk, best + 1);
                sKk = best + 1;
            }
        } else if (sKk > 0 && bd > sKTol * sKTol * 3 && ++sKOff > 5) {
            KnotClear();                            // strayed off: the knot slips
            sKOff = 0;
            Mg_Flash("The knot slipped", TC_RED);
        }
        if (sKk >= sKn - 1) {
            sKTied = true;
            Mg_Sparkle(sKx[sKn - 1], sKy[sKn - 1], 4, TC_GOLD);
            Mg_Flash("Tied!", TC_GOLD);
        }
    }
    return -1;
}

static void SnareBegin(void)
{
    sSpecX = -1000;
    sWalk = sHop = sEndT = 0;
    sFaceR = false;
    sGlX = -1;
    SubGfx_SpecimenFlip(false);
    Mg_ChipsReset(0, 255, SN_Y + 66);
    if (gMgVariant == SNV_TAP) {
        TapBegin();
        return;
    }
    sT = 0;
    sMinX = gMgVariant == SNV_TENSION ? SN_TX0 : SN_X0;
    sX = FX_FROM(sMinX);
    sV = FX_ONE * (8 + gMgDifficulty * 2) / 10;
    sPause = 0;
    sTries = 3;
    sWary = 0;
    sGhost = Life_ToolKnob(LIFE_TRAPPING, LTK_LEGEND) == LEG_GHOSTWIRE;
    sSprung = 0;
    DrawSnare(false);
    SubGfx_UiEx(OAM_STAKE, UISPR_STAKE, gMgVariant == SNV_TENSION ? STAKE_X + 22 : STAKE_X, STAKE_Y, 2, false, true);
    Text_Draw(8, 168, "Tries", TC_MUTED);
    DrawTries();
    if (gMgVariant == SNV_TENSION)
        TensionBegin();
    else
        KnotBegin();
    SubGfx_Specimen(gMgSpecies, gMgVariant == SNV_KNOT ? 196 : sMinX, SN_Y, false, true);
}

static int SnareEnd(void)
{
    int f = SN_END_T - sEndT;
    u8 ui = gMgTame ? UISPR_TRAP_TAME : UISPR_TRAP_HUNT;
    if (sEndScore > 0) {                            // caught: it kicks inside, the snare rattles, a glint
        int kick = f < 24 ? ((f >> 1) & 1 ? 1 : -1) * (f < 12 ? 2 : 1) : 0;
        SubGfx_SpecimenFlip(sFaceR);
        SubGfx_Specimen(gMgSpecies, SN_TRAP_X - 32 + kick, SN_Y, false, true);
        SubGfx_UiEx(MG_OAM_FIRST, ui, SN_TRAP_X - 32 - kick / 2, SN_Y + 2 + (f < 6 ? 2 : 0), 1, false, true);
        if (f == 20)
            SnGlint(SN_TRAP_X - 18, SN_Y + 8);
        if (f == 28)
            SnGlint(SN_TRAP_X + 16, SN_Y + 20);
        if (f == 36)
            SnGlint(-1, 0);
    } else {                                        // got away: off at a run, the way it was going
        int dir = sFaceR || sEndX < 60 ? 1 : -1;
        sEndX += dir * 5;
        sFaceR = dir > 0;
        sWalk += 5;
        SubGfx_SpecimenFlip(sFaceR);
        SubGfx_Specimen(gMgSpecies, sEndX, SN_Y - ((sWalk / 4) & 1) * 2, false, sEndX > -64 && sEndX < 256);
        if ((f & 3) == 0 && sEndX > -32 && sEndX < 224)
            Mg_Chips(sEndX + 32, SN_Y + 62, 1, true, kDust);
    }
    if (--sEndT > 0)
        return -1;
    SnGlint(-1, 0);
    SubGfx_SpecimenFlip(false);
    return sEndScore;
}

static int SnareUpdate(const UiTouch *t)
{
    Mg_ChipsTick();
    if (sEndT)
        return SnareEnd();
    int r;
    if (gMgVariant == SNV_TAP)
        r = TapUpdate(t);
    else {
        sT++;
        r = gMgVariant == SNV_TENSION ? TensionUpdate(t) : KnotUpdate(t);
    }
    if (r < 0)
        return -1;
    sEndScore = r;
    sEndT = SN_END_T;
    sEndX = sSpecX > -1000 ? sSpecX : SN_TRAP_X - 32;
    if (r > 0)
        Mg_Chips(SN_TRAP_X, SN_Y + 60, 8, true, kDust);
    return -1;
}

static const char *const kSnareV[] = { "", "Tension", "Knot" };
static const char *const kSnareH[] = { "", "Drag down to pull the line tight, and keep it in the green as the animal steps over.", "Trace the dotted rope from the green end to the gold end before the animal arrives." };
const MgGame gMgSnare = { "Snare", "The animal paces back and forth past your snare. Tap just as it steps onto the trap! Every miss makes it a little faster.", SnareBegin, SnareUpdate, 3, kSnareV, kSnareH };
