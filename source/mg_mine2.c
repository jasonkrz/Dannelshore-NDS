// Mining's other games.
// Each gather at a vein rolls one of three games (Mg_MinePick, never the same twice in a row):
//   Mine      - the classic: strike the glints before they fade (mg_gather.c)
//   Excavate  - scrub rubble off an ore buried in a heap (Pokemon Underground). The scrub's speed is the choice: a fast
//               scrub clears quickly, but over the ore's last layer it cracks the ore. A slow scrub never cracks it.
//   Fracture  - a light runs along the seam of the rock from point to point: keep the stylus on it. The pick
//               strikes each point that was reached; two seams split the rock. (no memorising)
// Both score 0..100 like Mine (minigame.c SES_MINE turns it into ore, EXP and finds). The pickaxe's knobs (life.h):
//   Excavate: LTK_GLINT raises the speed a scrub can reach before it cracks the ore; LTK_HITS multiplies the wear.
//   Fracture: LTK_GLINT slows the light; LTK_HITS counts the stretch traced that many times.
// Art: the mine backdrop; Fracture reuses the boulder, the pick and the glint (tools/life_art.py); Excavate's heap is
// drawn on the text layer over the ore's big icon (a sprite under the text: scrubbing the rubble away shows it).
#include <stdio.h>
#include <string.h>

#include "sfx.h"
#include "testmode.h"
#include "gen/mg_sfx.h"
#include "fixed.h"
#include "life.h"
#include "minigame.h"
#include "subgfx.h"
#include "text.h"
#include "gen/assets.h"

static u16 sT;
static u8 sEnd;                     // 0 playing, 1 done (the beat before the result counts up from 3), 2 out of time
static char sNote[40];

const MgGame *Mg_MinePick(void)
{
    static const MgGame *const k[3] = { &gMgMine, &gMgExcavate, &gMgFracture };
    static s8 sLast = -1;
    int i = (int)Rng_Range(3);
    if (i == sLast)
        i = (i + 1 + (int)Rng_Range(2)) % 3;
    sLast = (s8)i;
    return k[i];
}

// The pause on the finished rock before the result (Mine's: ~24 frames), then the score
static int EndBeat(int score)
{
    if (sEnd == 1 || (sEnd >= 3 && sEnd < 24)) {
        sEnd = sEnd == 1 ? 3 : (u8)(sEnd + 1);
        return -1;
    }
    return clamp_s32(score, 0, 100);
}

// ================================================================== excavate
// The heap: a ragged oval of 8 px cells on the text layer, each with its rubble (wear points; a layer is EX_LAYER).
// The tone darkens with depth: dark earth, brown, grey, then pale dust, then clear. The ore's big icon (24 px = 3x3
// cells) lies under it; its cells show an orange fleck through the rubble. A crack, once the cell is clear, is a dark
// zigzag over the ore.

#define EX_COLS 18
#define EX_ROWS 10
#define EX_CELL 8
#define EX_X0 56
#define EX_Y0 72                    // under the status flash (y 58..71)
#define EX_LAYER 60
#define EX_BRUSH 10                 // the stylus scrubs cells whose centre is this close (px)
#define EX_TIME 600
#define EX_ORE_CELL 2               // icon cell for the buried ore (1: the footer's)

static u16 sHp[EX_ROWS][EX_COLS];
static u8 sDrawn[EX_ROWS][EX_COLS]; // the tone drawn (0xFF: not yet), +16 once its crack is drawn
static bool sIn[EX_ROWS][EX_COLS];
static u8 sOreC, sOreR;             // the ore's 3x3 cells start here
static u8 sCracked;                 // ore cells cracked
static u16 sCrackBits;              // ... which: bit (row * 3 + col) of the 3x3
static int sPx, sPy, sScrubT, sFlecks;
static bool sWas;                   // the stylus was down last frame

static const u8 kDust[4] = { TC_MUTED, TC_CHIP_EDGE, TC_CELL, TC_MUTED };

static bool ExOre(int c, int r) { return c >= sOreC && c < sOreC + 3 && r >= sOreR && r < sOreR + 3; }
static int ExOreBit(int c, int r) { return (r - sOreR) * 3 + (c - sOreC); }

static int ExTone(int hp)
{
    if (hp <= 0)
        return TC_CLEAR;
    int l = (hp + EX_LAYER - 1) / EX_LAYER;
    return l >= 4 ? TC_WHITE : l == 3 ? TC_CHIP_EDGE : l == 2 ? TC_MUTED : TC_CELL;
}

static void ExDrawCell(int c, int r)
{
    int x = EX_X0 + c * EX_CELL, y = EX_Y0 + r * EX_CELL;
    int tone = ExTone(sHp[r][c]);
    bool crack = tone == TC_CLEAR && ExOre(c, r) && (sCrackBits >> ExOreBit(c, r) & 1);
    u8 key = (u8)(tone | (crack ? 16 : 0));
    if (sDrawn[r][c] == key)
        return;
    sDrawn[r][c] = key;
    Text_FillRect(x, y, EX_CELL, EX_CELL, (u8)tone);
    if (tone != TC_CLEAR) {                         // two specks of grit (a fixed pattern per cell), the ore's fleck
        u32 h = (u32)(c * 7 + r * 13 + c * r);
        u8 speck = tone == TC_CELL ? TC_MUTED : TC_SHADOW;
        Text_FillRect(x + (int)(h % 6) + 1, y + (int)(h / 3 % 6) + 1, 1, 1, speck);
        Text_FillRect(x + (int)(h / 5 % 6) + 1, y + (int)(h / 7 % 6) + 1, 1, 1, speck);
        if (ExOre(c, r))
            Text_FillRect(x + 3 + (int)(h % 2), y + 3, 2, 2, TC_LEGEND);
    } else if (crack) {                             // a zigzag across the clear ore cell
        for (int i = 0; i < EX_CELL; i++)
            Text_FillRect(x + i, y + 2 + ((i >> 1) & 1) * 3 - (i == 0), 1, 1, TC_WHITE);
    }
}

static void ExcavateBegin(void)
{
    sT = 0;
    sEnd = 0;
    sWas = false;
    sScrubT = 0;
    sFlecks = 0;
    sCrackBits = 0;
    sCracked = 0;
    int layers = 2 + gMgDifficulty / 2;             // 2..4 layers of rubble
    for (int r = 0; r < EX_ROWS; r++)
        for (int c = 0; c < EX_COLS; c++) {
            // a ragged oval: inside the ellipse (half sizes 72 x 40 px), the edge nibbled at random
            int u = c * EX_CELL + 4 - EX_COLS * EX_CELL / 2, v = r * EX_CELL + 4 - EX_ROWS * EX_CELL / 2;
            s32 e = (s32)u * u * 1600 + (s32)v * v * 5184;     // (40^2, 72^2)
            s32 lim = (s32)5184 * 1600 / 100 * (int)(88 + Rng_Range(13));
            sIn[r][c] = e <= lim;
            sHp[r][c] = sIn[r][c] ? (u16)(layers * EX_LAYER - (int)Rng_Range(EX_LAYER / 2)) : 0;
            sDrawn[r][c] = 0xFF;
        }
    for (int tries = 0; tries < 40; tries++) {      // the ore: 3x3 cells all inside the heap, a cell from its rim
        int c = 1 + (int)Rng_Range(EX_COLS - 5), r = 1 + (int)Rng_Range(EX_ROWS - 4);
        bool ok = true;
        for (int dr = -1; dr <= 3 && ok; dr++)
            for (int dc = -1; dc <= 3 && ok; dc++)
                ok = sIn[r + dr][c + dc];
        sOreC = (u8)c;
        sOreR = (u8)r;
        if (ok)
            break;
    }
    for (int r = sOreR; r < sOreR + 3; r++)         // (never left clear by the ragged edge)
        for (int c = sOreC; c < sOreC + 3; c++)
            if (!sIn[r][c]) {
                sIn[r][c] = true;
                sHp[r][c] = (u16)(layers * EX_LAYER);
            }
    Mg_ChipsReset(EX_X0 - 8, EX_X0 + EX_COLS * EX_CELL + 8, EX_Y0 + EX_ROWS * EX_CELL);
    Text_FillRect(EX_X0, EX_Y0, EX_COLS * EX_CELL, EX_ROWS * EX_CELL, TC_CLEAR);
    for (int r = 0; r < EX_ROWS; r++)
        for (int c = 0; c < EX_COLS; c++)
            ExDrawCell(c, r);
    if (gMgItem != ITEM_NONE) {
        SubGfx_UseBig();                            // (the 32 px icons, as the UFO Catcher's prize: no-op once loaded)
        SubGfx_SetCellBig(EX_ORE_CELL, gMgItem, EX_X0 + sOreC * EX_CELL, EX_Y0 + sOreR * EX_CELL, false);
        SubGfx_SetCell(1, gMgItem, 120, 166, false);
    }
}

static int ExOreLeft(void)
{
    int n = 0;
    for (int r = sOreR; r < sOreR + 3; r++)
        for (int c = sOreC; c < sOreC + 3; c++)
            n += sHp[r][c] > 0;
    return n;
}

static int ExcavateUpdate(const UiTouch *t)
{
    char b[24];
    sT++;
    if (gMgItem == ITEM_NONE) {
        gMgNote = "No ore you can work here yet.";
        return 0;
    }
    Mg_ChipsUndraw();
    bool held = t->held && !sEnd && t->y >= MG_AREA_Y;
    if (held) {
        if (!sWas || t->down) {
            sPx = t->x;
            sPy = t->y;
        }
        int dx = abs_s32(t->x - sPx), dy = abs_s32(t->y - sPy);
        int d = (dx > dy ? dx + dy / 2 : dy + dx / 2);  // ~ the distance moved this frame
        if (d > 24)
            d = 24;                                     // (a jump, not a scrub)
        sPx = t->x;
        sPy = t->y;
        if (d > 0) {
            // fast: over 5 px a frame (the pickaxe's GLINT raises it); clears twice as quickly, cracks the ore
            bool fast = d * 1000 > 50 * Life_ToolKnob(LIFE_MINING, LTK_GLINT);
            int wear = (fast ? d * 2 : d) * Life_ToolKnob(LIFE_MINING, LTK_HITS);
            bool scrubbed = false, cracked = false;
            int c0 = (t->x - EX_X0 - EX_BRUSH) / EX_CELL, c1 = (t->x - EX_X0 + EX_BRUSH) / EX_CELL;
            int r0 = (t->y - EX_Y0 - EX_BRUSH) / EX_CELL, r1 = (t->y - EX_Y0 + EX_BRUSH) / EX_CELL;
            for (int r = r0 < 0 ? 0 : r0; r <= r1 && r < EX_ROWS; r++)
                for (int c = c0 < 0 ? 0 : c0; c <= c1 && c < EX_COLS; c++) {
                    if (!sHp[r][c])
                        continue;
                    int cx = EX_X0 + c * EX_CELL + 4 - t->x, cy = EX_Y0 + r * EX_CELL + 4 - t->y;
                    if (cx * cx + cy * cy > EX_BRUSH * EX_BRUSH)
                        continue;
                    if (fast && ExOre(c, r) && sHp[r][c] <= EX_LAYER + wear && !(sCrackBits >> ExOreBit(c, r) & 1)) {
                        sCrackBits |= (u16)(1u << ExOreBit(c, r));     // into the last layer, scrubbed hard: it cracks
                        sCracked++;
                        cracked = true;
                    }
                    sHp[r][c] = sHp[r][c] > wear ? (u16)(sHp[r][c] - wear) : 0;
                    scrubbed = true;
                    if (!sHp[r][c] && ExOre(c, r) && !ExOreLeft()) {
                        sEnd = 1;                       // the whole ore is out
                        snprintf(sNote, sizeof sNote, sCracked ? "The ore is out, cracked." : "The ore comes out whole!");
                        gMgNote = sNote;
                        Sfx_Mg(MGS_POP);
                    }
                }
            if (cracked) {
                Mg_Flash("Cracked", TC_RED);
                Sfx_Mg(MGS_SNAP);
            }
            if (scrubbed) {
                if (++sScrubT >= (fast ? 6 : 10)) {     // the brush's rasp, quicker when fast
                    sScrubT = 0;
                    Sfx_Mg(fast ? MGS_GRIND : MGS_BRUSH);
                }
                if ((++sFlecks & 3) == 0)
                    Mg_Chips(t->x, t->y, fast ? 2 : 1, true, kDust);
            }
        }
    }
    sWas = t->held;
    for (int r = 0; r < EX_ROWS; r++)
        for (int c = 0; c < EX_COLS; c++)
            if (sIn[r][c])
                ExDrawCell(c, r);
    bool flying = Mg_ChipsTick();
    if (!sEnd && sT >= EX_TIME) {
        sEnd = 2;
        gMgNote = NULL;
    }
    if ((sT & 7) == 0) {
        int left = (EX_TIME - sT) / 60;
        snprintf(b, sizeof b, "%d/9  %ds", 9 - ExOreLeft(), left < 0 ? 0 : left);
        Text_FillRect(150, 166, 90, 12, TC_CLEAR);
        Text_Draw(150, 166, b, left < 3 && !sEnd ? TC_RED : TC_WHITE);
    }
    if (!sEnd || flying)
        return -1;
    // whole: 100, less 9 a cracked cell; out of time: the share of the ore uncovered (to 70), less the cracks
    int score = sEnd == 2 ? (9 - ExOreLeft()) * 70 / 9 - 9 * sCracked : 100 - 9 * sCracked;
    if (sEnd == 2)
        return clamp_s32(score, 0, 100);
    return EndBeat(score < 25 ? 25 : score);
}

const MgGame gMgExcavate = { "Excavate", "Scrub the rubble with the stylus to dig out the buried ore. A fast scrub clears "
    "quicker but cracks the ore under its last layer. A slow scrub leaves it whole.", ExcavateBegin, ExcavateUpdate, 0, NULL, NULL };

// ================================================================== fracture
// The boulder and pick of Mine. A seam runs through some of its points. The light waits at the first one for the
// stylus, then runs; what is traced shows in gold, and at each point reached the pick swings in and rings its note.
// Tracing 65 % of the two seams splits the rock.

#define FR_X 64                     // the boulder's 96x96 cell (as Mine)
#define FR_Y 64
#define FR_PICK_X 172
#define FR_PICK_Y 81
#define OAM_FPICK MG_OAM_FIRST
#define OAM_FROCK (MG_OAM_FIRST + 1)
#define OAM_FGLINT MG_OAM_X_FIRST
#define FR_GLINT_CELL 3
#define FR_ROUNDS 2
#define FR_REACH 13                 // how far off the light the stylus may be
#define FR_SPLIT 130                // of the two seams' 200
enum { FGL_FADE, FGL_TWINKLE_A, FGL_TWINKLE_B, FGL_FLASH };
enum { FR_WAIT, FR_RUN, FR_PAUSE };
static const u8 kFSpotX[ROCK_SPOTS] = ROCK_SPOT_XS, kFSpotY[ROCK_SPOTS] = ROCK_SPOT_YS;
static const u8 kFRock[4][3] = { { UISPR_ROCK_TL, 0, 0 }, { UISPR_ROCK_TR, 64, 0 },
                                 { UISPR_ROCK_BL, 0, 64 }, { UISPR_ROCK_BR, 64, 64 } };
static const u8 kFSwing[] = { 1, 1, 2, 3, 4, 4, 4, 5, 5, 5 };
#define FSWING ((int)sizeof kFSwing)
#define FSWING_HIT 4
static const u16 kFPitch[ROCK_SPOTS] = { 768, 862, 967, 1024, 1150, 1290, 1449, 1536 };   // a note per point
static const u8 kFStone[] = { TC_MUTED, TC_WHITE, TC_CHIP_EDGE, TC_MUTED };
static const u8 kFOre[] = { TC_GOLD, TC_WHITE, TC_LEGEND, TC_GOLD };

static u8 sSeq[ROCK_SPOTS], sLen, sPos, sRound, sPhase, sStage, sAnim, sShake;
static int sTimer, sAt, sSegOn, sSegAll, sOn, sAll, sProg;   // sAt: 1/256ths of the stretch from sSeq[sPos] on
static int sTrX, sTrY;                                       // where the gold line has got to (-1: broken off)
static s16 sPkX, sPkY;
static s8 sPkSpot;                  // the point this swing struck (-1: bare rock)
static bool sBroken, sTouch;

static int FrX(int i) { return FR_X + kFSpotX[sSeq[i]]; }
static int FrY(int i) { return FR_Y + kFSpotY[sSeq[i]]; }
static int FrLitX(void) { return sPos + 1 < sLen ? FrX(sPos) + (FrX(sPos + 1) - FrX(sPos)) * sAt / 256 : FrX(sPos); }
static int FrLitY(void) { return sPos + 1 < sLen ? FrY(sPos) + (FrY(sPos + 1) - FrY(sPos)) * sAt / 256 : FrY(sPos); }

static void FrGlint(void)
{
    if (sPhase == FR_PAUSE || sEnd) {
        SubGfx_UiEx(OAM_FGLINT, UISPR_GLINT, 0, 0, 1, false, false);
        return;
    }
    SubGfx_UiFrame(UISPR_GLINT, sTouch ? FGL_FLASH : ((sT >> 2) & 1) ? FGL_TWINKLE_B : FGL_TWINKLE_A);
    SubGfx_UiEx(OAM_FGLINT, UISPR_GLINT, FrLitX() - GLINT_C, FrLitY() - GLINT_C, 1, false, true);
}

static void FrDraw(void)
{
    int step = sAnim ? FSWING - sAnim : -1;
    int sh = sShake ? ((sShake & 1) ? 1 : -1) : 0;
    for (int i = 0; i < 4; i++)
        SubGfx_UiEx(OAM_FROCK + i, kFRock[i][0], FR_X + kFRock[i][1] + sh, FR_Y + kFRock[i][2], 2, false, !sBroken);
    SubGfx_UiFrame(UISPR_PICK, step >= 0 ? kFSwing[step] : 0);
    if (step >= 0) {                                // (Mine's clamp: a wind-up never rises into the title row)
        static const u8 kTop[PICK_FRAMES] = PICK_TOP_ROWS;
        int f = kFSwing[step], y = sPkY - PICK_TIP_Y;
        if (y + kTop[f] < MG_TITLE_Y && f != PICK_IMPACT_FRAME)
            y = MG_TITLE_Y - kTop[f];
        SubGfx_UiEx(OAM_FPICK, UISPR_PICK, sPkX - PICK_TIP_X, y, 2, false, true);
    } else
        SubGfx_UiEx(OAM_FPICK, UISPR_PICK, FR_PICK_X, FR_PICK_Y - (((sT >> 4) & 3) == 0), 2, false, true);
}

static void FrStage(int stage)
{
    if (stage > 2)
        stage = 2;
    if (stage == sStage)
        return;
    sStage = (u8)stage;
    for (int i = 0; i < 4; i++)
        SubGfx_UiFrame(kFRock[i][0], stage);
}

static int FrSpeed(void)                           // 1/256 px a frame
{
    int v = (190 + 26 * gMgDifficulty + 40 * sRound) * 100 / Life_ToolKnob(LIFE_MINING, LTK_GLINT);   // the pickaxe (life.h)
    return v > 460 ? 460 : v;
}

static void FrNewRound(void)
{
    sLen = (u8)(5 + gMgDifficulty / 2);
    if (sLen > ROCK_SPOTS)
        sLen = ROCK_SPOTS;
    for (int i = 0; i < ROCK_SPOTS; i++)            // the points in a new order: a seam never comes back to one
        sSeq[i] = (u8)i;
    for (int i = ROCK_SPOTS - 1; i > 0; i--) {
        int j = Rng_Range(i + 1);
        u8 v = sSeq[i];
        sSeq[i] = sSeq[j];
        sSeq[j] = v;
    }
    sPos = 0;
    sAt = sSegOn = sSegAll = sOn = sAll = 0;
    sTrX = -1;
    sPhase = FR_WAIT;
    sTimer = 300;                                   // it runs by itself after 5 s
    Text_FillRect(FR_X, FR_Y, 96, 96, TC_CLEAR);
    for (int i = 0; i + 1 < sLen; i++)
        Text_LineDotted(FrX(i), FrY(i), FrX(i + 1), FrY(i + 1), TC_WHITE, 4);
}

static void FractureBegin(void)
{
    sT = 0;
    sEnd = 0;
    sRound = 0;
    sProg = 0;
    sAnim = sShake = 0;
    sStage = 0;
    sBroken = false;
    sTouch = false;
    Text_SetRectDark(FR_X / 8, FR_Y / 8, 12, 12, true);     // the bright inks over the rock: the seam reads on it
    Mg_ChipsReset(8, 248, 157);
    FrDraw();                                       // (drawn first: loading a sprite writes its file's palette)
    for (int i = 0; i < 4; i++)
        SubGfx_UiFrame(kFRock[i][0], 0);
    if (gMgGather >= 0)
        for (int k = 0; k < 3; k++)
            SubGfx_UiColor(UISPR_ROCK_TL, ROCK_ORE_COL + k, gGatherTint[gMgGather][k]);
    if (gMgItem != ITEM_NONE)
        SubGfx_SetCell(1, gMgItem, 120, 166, false);
    FrNewRound();
    FrGlint();                                      // the star in the ore's tones (as Mine's)
    for (int k = 0; k < 3; k++) {
        static const u16 kGold[3] = { RGB15(31, 29, 17), RGB15(30, 23, 5), RGB15(18, 12, 1) };
        SubGfx_UiColor(UISPR_GLINT, GLINT_ORE_COL + k, gMgGather < 0 ? kGold[k] : gGatherTint[gMgGather][k]);
    }
}

static int FrRoundPct(void)
{
    int on = sOn * Life_ToolKnob(LIFE_MINING, LTK_HITS);   // the pickaxe (life.h)
    return sAll ? clamp_s32(on * 100 / sAll, 0, 100) : 0;
}

static void FrStrike(int spot)                      // the pick swings at a point the stylus came to
{
    sPkSpot = (s8)spot;
    sPkX = (s16)(FR_X + kFSpotX[spot]);
    sPkY = (s16)(FR_Y + kFSpotY[spot]);
    sAnim = (u8)FSWING;
}

static void FrRun(void)                             // one frame of the light
{
    int dx = FrX(sPos + 1) - FrX(sPos), dy = FrY(sPos + 1) - FrY(sPos);
    int len = sqrt32(dx * dx + dy * dy);
    int step = FrSpeed() / (len ? len : 1);
    sAt += step ? step : 1;
    if (sAt > 256)
        sAt = 256;
    sSegAll++;
    sAll++;
    int x = FrLitX(), y = FrLitY();
    if (sTouch) {
        sSegOn++;
        sOn++;
        if (sTrX >= 0) {
            Text_Line(sTrX, sTrY, x, y, TC_GOLD);
            Text_Line(sTrX, sTrY + 1, x, y + 1, TC_GOLD);
        }
        sTrX = x;
        sTrY = y;
    } else
        sTrX = -1;
    if (sAt < 256)
        return;
    sPos++;                                         // a point
    sAt = 0;
    if (sSegOn * 2 >= sSegAll)
        FrStrike(sSeq[sPos]);
    sSegOn = sSegAll = 0;
    if (sPos + 1 >= sLen) {
        int pct = FrRoundPct();
        sProg += pct;
        sOn = sAll = 0;
        Mg_Grade(pct);
        sPhase = FR_PAUSE;
        sTimer = 40;
        sRound++;
        if (sRound >= FR_ROUNDS)
            sEnd = sProg >= FR_SPLIT ? 1 : 2;
        if (sEnd == 1 && !sAnim)
            FrStrike(sSeq[sPos]);                   // the blow that splits it
    }
}

static int FractureUpdate(const UiTouch *t)
{
    char b[24];
    sT++;
    if (gMgItem == ITEM_NONE) {
        gMgNote = "No ore you can work here yet.";
        return 0;
    }
    Mg_ChipsUndraw();
    sTouch = false;
    if (!sEnd && sPhase != FR_PAUSE && (t->down || t->held)) {
        int dx = t->x - FrLitX(), dy = t->y - FrLitY();
        sTouch = dx * dx + dy * dy <= FR_REACH * FR_REACH;
    }
    if (gTest.god && !sEnd && sPhase != FR_PAUSE)
        sTouch = (sT & 127) < 110;                  // test mode god=1: a hand that mostly keeps up
    if (!sEnd) {
        if (sPhase == FR_WAIT) {
            if (sTouch || --sTimer <= 0)
                sPhase = FR_RUN;
        } else if (sPhase == FR_RUN)
            FrRun();
        else if (!sAnim && --sTimer <= 0)
            FrNewRound();
    }
    if (sAnim && FSWING - sAnim == FSWING_HIT) {    // the pick lands
        sShake = 5;
        Mg_Chips(sPkX, sPkY, 6, true, kFOre);
        Sfx_MgPitch(MGS_PICK, kFPitch[sPkSpot]);
        FrStage((sProg + FrRoundPct() * sPos / sLen) * 3 / 200);
        if (sEnd == 1) {                            // split
            sBroken = true;
            Text_FillRect(FR_X, FR_Y + 8, 96, 88, TC_CLEAR);        // (its top row is the flash label's)
            Mg_Chips(FR_X + 48, FR_Y + 56, 10, true, kFStone);
            SubGfx_SetCell(2, gMgItem, FR_X + 40, FR_Y + 70, false);
            gMgNote = "The rock splits open!";
            Sfx_Mg(MGS_CRACK);
        }
    }
    FrGlint();
    bool flying = Mg_ChipsTick();
    FrDraw();
    if (sAnim)
        sAnim--;
    if (sShake)
        sShake--;
    if ((sT & 7) == 0) {
        int pct = sPhase == FR_PAUSE || sEnd ? sProg / sRound : FrRoundPct();
        snprintf(b, sizeof b, "Seam %d/%d  %d%%", sPhase == FR_PAUSE || sEnd ? sRound : sRound + 1, FR_ROUNDS, pct);
        Text_FillRect(150, 166, 100, 12, TC_CLEAR);
        Text_Draw(150, 166, b, TC_WHITE);
    }
    if (!sEnd || sAnim || flying)
        return -1;
    if (sEnd == 2)
        return clamp_s32(sProg / 2, 0, 100);
    return EndBeat(clamp_s32(sProg / 2 + 5, 70, 100));   // split
}

const MgGame gMgFracture = { "Fracture", "A light runs along the seam in the rock. Keep the stylus on it. The pick "
    "strikes each point you reach.", FractureBegin, FractureUpdate, 0, NULL, NULL };
