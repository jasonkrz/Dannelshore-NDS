// The Punch King (event minigames; MapleStory's punching machine, eventgame.h): the carnival machine
// on the left (MapleStory's Monster Punch King, UISPR_PUNCH_MACHINE), its three-digit lamp readout beside it.
//  1. Wind up: the power gauge (bar kit power_wood) fills and drains, faster each pass. Tap (or A) to lock it; the
//     band at the top is full power.
//  2. Strike: a needle crosses the strip under the machine (bar kit pour_wood); tap when it's between the gold marks.
//     The harder you wound up, the faster it goes.
// The glove (MapleStory's Power Punch icon) flies into the bag, the machine rocks and the readout counts up to
// the reading: power x (40% + 60% of the aim), 0-999 (a little luck either way). Score = reading / 10.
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

#define MACH_X   176                // the machine sprite (64x64): its bag hangs at about (MACH_X + 16, MACH_Y + 40).
                                    // (right-handed, the stylus hides the right) the gauge and the board on
                                    // the left, the machine on the right; the glove flies across to it
#define MACH_Y   76
#define LED_X    40                 // the readout: three 7-segment digits on a dark plate
#define LED_Y    88                 // (the plate's top, LED_Y - 6, on a tile row: its rect takes the dark palette)
#define LED_DW   18
#define LED_DH   28
#define PW_X     8                  // the power gauge's frame (bar kit power_wood, 16 x 74)
#define PW_Y     70
#define PW_FULL  90
#define ST_X     20                 // the strike strip (pour_wood: 216 wide), its well's left edge
#define ST_Y     158
#define G_POWER  0
#define G_STRIKE 1
#define OAM_MACH  MG_OAM_FIRST
#define OAM_GLOVE (MG_OAM_FIRST + 1)

enum { PP_POWER, PP_STRIKE, PP_HIT, PP_COUNT, PP_DONE };
static u8 sPhase;
static u16 sT, sPT;
static s32 sPow;                    // power gauge, per mille (24.8 would be overkill: whole per mille)
static s32 sPDir, sPSpeed;
static int sPower, sAim, sReading, sShown;
static s32 sNeedle, sNSpeed;        // strike needle, per mille x 16
static int sMarkLo, sMarkHi;
static int sAnim;

static void LedDigit(int x, int y, int d, u8 on, u8 off)
{
    // segments a..g: top, top-right, bottom-right, bottom, bottom-left, top-left, middle
    static const u8 kSeg[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
    u8 m = d < 0 ? 0 : kSeg[d % 10];
    int w = LED_DW - 4, h = (LED_DH - 4) / 2, t = 3;
    struct { int x, y, w, h; } s[7] = {
        { x + 2, y, w, t }, { x + LED_DW - t, y + 1, t, h }, { x + LED_DW - t, y + h + 2, t, h },
        { x + 2, y + LED_DH - t, w, t }, { x, y + h + 2, t, h }, { x, y + 1, t, h }, { x + 2, y + h, w, t } };
    for (int i = 0; i < 7; i++)
        Text_FillRect(s[i].x, s[i].y, s[i].w, s[i].h, (m >> i) & 1 ? on : off);
}

// the lamp plate: the digits, and under them the power / aim / best lines.
// it was meant dark but the parchment ink had turned its
// colour tan, the unlit segments the same as the plate: now a scoreboard in the dark ink (Text_SetRectDark), a black
// screen in a gold bezel with a dark rim and rounded corners, the unlit segments a dim ghost, a gold rule over the stats.
#define PLATE_X (LED_X - 6)
#define PLATE_Y (LED_Y - 6)
#define PLATE_W 108                 // the digits (78 px) on the left, room for "Power 100   Aim 100"
#define PLATE_H (LED_DH + 12 + 28)
#define STATS_Y (LED_Y + LED_DH + 6)

static void Plate(void)
{
    Text_SetRectDark(PLATE_X / 8, PLATE_Y / 8, (PLATE_X + PLATE_W + 7) / 8 - PLATE_X / 8,
                     (PLATE_Y + PLATE_H + 7) / 8 - PLATE_Y / 8, true);
    Text_FillRect(PLATE_X, PLATE_Y, PLATE_W, PLATE_H, TC_SHADOW);                  // the rim
    Text_FillRect(PLATE_X + 1, PLATE_Y + 1, PLATE_W - 2, PLATE_H - 2, TC_GOLD);   // the bezel
    Text_FillRect(PLATE_X + 3, PLATE_Y + 3, PLATE_W - 6, PLATE_H - 6, TC_CHIP_EDGE);   // the screen
    Text_FillRect(PLATE_X + 2, PLATE_Y + 2, PLATE_W - 4, 1, TC_CHIP_OFF);         // its inner shadow, top
    Text_FillRect(PLATE_X + 2, PLATE_Y + 2, 1, PLATE_H - 4, TC_CHIP_OFF);         // and left
    static const s8 kCorner[4][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    for (int k = 0; k < 4; k++) {                                                   // rounded corners
        int x = kCorner[k][0] ? PLATE_X + PLATE_W - 1 : PLATE_X, y = kCorner[k][1] ? PLATE_Y + PLATE_H - 1 : PLATE_Y;
        int dx = kCorner[k][0] ? -1 : 1, dy = kCorner[k][1] ? -1 : 1;
        Text_FillRect(x, y, 1, 1, TC_CLEAR);
        Text_FillRect(x + dx, y, 1, 1, TC_SHADOW);
        Text_FillRect(x, y + dy, 1, 1, TC_SHADOW);
        Text_FillRect(x + dx, y + dy, 1, 1, TC_SHADOW);
    }
    Text_FillRect(PLATE_X + 6, STATS_Y - 3, PLATE_W - 12, 1, TC_GOLD);           // the rule over the stats
}

static void DrawLed(int v, bool lit)
{
    Text_FillRect(LED_X + 12, LED_Y - 2, 3 * (LED_DW + 6), LED_DH + 4, TC_CHIP_EDGE);
    for (int k = 0; k < 3; k++) {
        int d = k == 0 ? v / 100 : k == 1 ? v / 10 % 10 : v % 10;
        bool lead = (k == 0 && v < 100) || (k == 1 && v < 10);
        LedDigit(LED_X + 15 + k * (LED_DW + 6), LED_Y, lead ? -1 : d, lit ? TC_RED : TC_MUTED, TC_CHIP_OFF);
    }
}

static void DrawStats(void)
{
    char b[32];
    Text_FillRect(PLATE_X + 3, STATS_Y - 1, PLATE_W - 6, PLATE_Y + PLATE_H - 3 - (STATS_Y - 1), TC_CHIP_EDGE);
    snprintf(b, sizeof b, "Power %d", sPhase == PP_POWER ? (int)(sPow / 10) : sPower);
    Text_Draw(LED_X - 1, STATS_Y, b, sPhase == PP_POWER ? TC_WHITE : TC_GOLD);
    if (sPhase >= PP_HIT) {
        snprintf(b, sizeof b, "Aim %d", sAim);
        Text_DrawRight(PLATE_X + PLATE_W - 5, STATS_Y, b, sAim >= 85 ? TC_GOLD : sAim > 0 ? TC_WHITE : TC_RED);
    }
    bool beat = sPhase == PP_DONE && (u32)sReading > gEventGame.punchBest;   // (saved as the session ends)
    snprintf(b, sizeof b, "Best %u", (unsigned)(beat ? (u32)sReading : gEventGame.punchBest));
    Text_Draw(LED_X - 1, STATS_Y + 12, b, beat ? TC_GOLD : TC_MUTED);
}

static void DrawMachine(int shake)
{
    SubGfx_UiEx(OAM_MACH, UISPR_PUNCH_MACHINE, MACH_X + shake, MACH_Y, 2, false, true);
}

static void PunchBegin(void)
{
    sPhase = PP_POWER;
    sT = sPT = 0;
    sPow = 0;
    sPDir = 1;
    sPSpeed = 22 + 4 * gMgDifficulty;
    sPower = sAim = sReading = sShown = 0;
    sAnim = 0;
    int bfx, bfy, wx, wy, ww, wh;
    SubGfx_GaugeBox(BAR_POWER_WOOD, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(G_POWER, BAR_POWER_WOOD, PW_X - bfx, PW_Y - bfy);
    SubGfx_GaugeSide(G_POWER, 0, PW_FULL * 10, 1000, BTONE_GREEN);
    SubGfx_GaugeFill(G_POWER, 0, BTONE_GOLD);
    SubGfx_GaugeBox(BAR_POUR_WOOD, &bfx, &bfy, &wx, &wy, &ww, &wh);
    SubGfx_GaugeOpen(G_STRIKE, BAR_POUR_WOOD, ST_X - wx, ST_Y - wy);
    int c = 350 + (int)Rng_Range(300);              // the sweet spot moves a little each punch
    sMarkLo = c - 55;
    sMarkHi = c + 55;
    SubGfx_GaugeSeg(G_STRIKE, 0, sMarkLo, sMarkHi, BTONE_ZGOLD);
    SubGfx_GaugeMarks(G_STRIKE, sMarkLo, sMarkHi);
    SubGfx_GaugeNeedle(G_STRIKE, -1);
    DrawMachine(0);
    SubGfx_UiEx(OAM_GLOVE, UISPR_PUNCH_GLOVE, 0, 0, 0, false, false);
    Plate();
    DrawLed(0, false);
    DrawStats();
    Mg_Flash("Wind up", TC_WHITE);
}

static int PunchUpdate(const UiTouch *t)
{
    bool tap = (t->down && t->y >= MG_AREA_Y) || (gUiNav & KEY_A);
    sT++;
    switch (sPhase) {
    case PP_POWER:
        sPow += sPDir * sPSpeed;
        if (sPow >= 1000) { sPow = 1000; sPDir = -1; sPSpeed += 3; }
        if (sPow <= 0) { sPow = 0; sPDir = 1; sPSpeed += 3; }
        SubGfx_GaugeFill(G_POWER, sPow, sPow >= PW_FULL * 10 ? BTONE_GREEN : BTONE_GOLD);
        if ((sT & 3) == 0)
            DrawStats();
        if (tap) {
            sPower = (int)(sPow / 10);
            sPhase = PP_STRIKE;
            sPT = 0;
            Sfx_Mg(MGS_LOCK);                       // the power locked in
            sNeedle = 0;
            sNSpeed = 16 * (12 + sPower / 12 + 2 * gMgDifficulty);   // a full wind-up makes a fast strike
            Mg_Flash(sPower >= PW_FULL ? "Full power!" : "Power locked", sPower >= PW_FULL ? TC_GOLD : TC_WHITE);
            DrawStats();
        }
        return -1;
    case PP_STRIKE: {
        sNeedle += sNSpeed;
        int pos = (int)(sNeedle / 16);
        SubGfx_GaugeNeedle(G_STRIKE, pos > 1000 ? 1000 : pos);
        if (tap || pos > 1000) {
            int c = (sMarkLo + sMarkHi) / 2, d = abs_s32(pos - c);
            sAim = pos > 1000 && !tap ? 0 : (int)clamp_s32(100 - d * 100 / 380, 0, 100);
            if (d <= (sMarkHi - sMarkLo) / 2 && sAim < 85)
                sAim = 85;                          // anywhere between the marks is a clean hit
            int r = sPower * (40 + 60 * sAim / 100) * PUNCH_MAX / 10000 + (int)Rng_Range(31) - 15;
            if (!sAim)
                r = sPower * 2;                     // a whiff only glances off the bag
            sReading = (int)clamp_s32(r, 0, PUNCH_MAX);
            sPhase = PP_HIT;
            sAnim = 0;
            Sfx_Mg(MGS_CAST);                       // the swing
            DrawStats();
            Mg_Flash(!sAim ? "Whiff" : sAim >= 85 ? "Square on the bag!" : "Glancing blow",
                     !sAim ? TC_RED : sAim >= 85 ? TC_GOLD : TC_WHITE);
        }
        return -1;
    }
    case PP_HIT: {                                  // the glove flies in, the machine rocks
        sAnim++;
        int gx = -32 + sAnim * 12, gy = MACH_Y + 16;     // the glove's centre comes to rest on the bag
        int hitX = MACH_X + 4;
        if (gx >= hitX) {
            if (-32 + (sAnim - 1) * 12 < hitX)          // it reached the bag this frame
                Sfx_Mg(sAim ? MGS_PUNCH : MGS_DULL);    // the glove meets the bag
            gx = hitX;
            if (sAnim > 30) {
                SubGfx_UiEx(OAM_GLOVE, UISPR_PUNCH_GLOVE, 0, 0, 0, false, false);
                sPhase = PP_COUNT;
                sAnim = 0;
                return -1;
            }
        }
        int shake = gx >= hitX && sAnim < 26 ? ((sAnim >> 1) & 1 ? 2 : -2) * (sReading > 600 ? 2 : 1) : 0;
        SubGfx_UiEx(OAM_GLOVE, UISPR_PUNCH_GLOVE, gx, gy, 0, false, gx < hitX || sAnim < 22);
        DrawMachine(shake);
        return -1;
    }
    case PP_COUNT: {                                // the readout climbs to the reading
        sAnim++;
        if (sAnim == 1)
            Sfx_Mg(MGS_METER);
        int step = sReading / 30 + 1;
        sShown = sShown + step > sReading ? sReading : sShown + step;
        DrawLed(sShown, true);
        if (sShown >= sReading) {
            sPhase = PP_DONE;
            sAnim = 0;
            if (sReading > gEventGame.punchBest) {
                Sfx_Mg(MGS_PRIZE);
                Mg_Flash("New best!", TC_GOLD);
                DrawStats();
            }
        }
        return -1;
    }
    default:
        if (++sAnim < 50) {                         // the reading stays up a moment
            DrawLed(sShown, (sAnim >> 3) & 1);
            return -1;
        }
        DrawLed(sShown, true);
        gMgPunchReading = sReading;
        return sReading / 10 > 0 ? sReading / 10 : 1;   // (0 would end the session as a failure)
    }
}

int gMgPunchReading;

const MgGame gMgPunch = {
    "Punch King",
    "Tap to lock in your power as the gauge fills. Green means full power! Then tap when the needle is "
    "between the gold marks. More power makes the needle faster. Your power and aim together make the "
    "reading, up to 999.",
    PunchBegin, PunchUpdate, 0, NULL, NULL,
};
