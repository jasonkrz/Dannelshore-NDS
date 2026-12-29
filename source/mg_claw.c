// The UFO Catcher's claw machine (the launch event; MapleStory's UFO Catcher, mob 9410012, stands in
// Peridot, Leighwraldi and Cresthill while the Launch Celebration runs). One UFO Token a try (minigame.c pays it).
// The cabinet is a minigame scene (tools/claw_art.py: the glass, the rail, a plush bed, the clear prize chute on the
// left); the claw (UISPR_CLAW, open / half / closed) hangs from its trolley on a cable drawn on the text layer, the
// capsules (UISPR_CAPSULE_*) lie in a heap on the bed, coloured by content/prize_machines.json (white / blue /
// purple / gold: share of the heap, grip, prizes).
//  1. Aim (10 s): the D-pad or the stylus moves the claw along the rail; A or Drop lets it go (time up: it drops).
//  2. It drops onto the highest capsule under its prongs (or the bed) and closes. Whether it holds: the capsule's
//     grip, less 4 a pixel off centre, plus 8 for each miss in a row. A capsule that won't hold wobbles and slips.
// the claw hangs on its
// cable like a pendulum: it trails behind as the trolley moves and rocks when it stops, and it drops where its prongs
// are, so a drop mid-swing lands off the mark; the grips went down (prize_machines.json).
//  3. It rises, rides back to the chute and opens: a capsule that reached the chute is the prize (score 100).
#include <stdio.h>
#include <string.h>

#include "sfx.h"
#include "gen/mg_sfx.h"
#include "fixed.h"
#include "inventory.h"
#include "mail.h"
#include "save.h"
#include "ui_common.h"
#include "ui_slots.h"
#include "minigame.h"
#include "subgfx.h"
#include "text.h"
#include "gen/assets.h"

// the cabinet (tools/claw_art.py, screen px)
#define GLASS_X0  22
#define GLASS_X1  234
#define RAIL_Y    70
#define FLOOR_Y   150
#define CHUTE_X0  24
#define CHUTE_X1  56
#define CHUTE_TOP 120
#define HOME_X    ((CHUTE_X0 + CHUTE_X1) / 2)   // the claw starts and ends over the chute
#define MAX_X     (GLASS_X1 - 16)
#define PARK_Y    (RAIL_Y + 6)          // the claw sprite's top when it hangs at the rail
#define TIP_DY    29                    // its prong tips below its top
#define BOT_Y     (FLOOR_Y - 15)        // a capsule's top on the bed / on the bottom row
#define TOP_Y     (BOT_Y - 12)          // ... sitting in the gap above two
#define PILE_X0   62                    // the heap, clear of the chute
#define AIM_T     600                   // 10 s to aim
#define BAR_Y     165
#define DROP_X    184
#define DROP_W    56

#define OAM_CLAW  MG_OAM_FIRST
#define CAPS      13
#define OAM_CAP   MG_OAM_X_FIRST        // capsules: MG_OAM_X_FIRST.. (+CAPS)

#if CLAW_CAPSULES != 4
#error "prize_machines.json claw: four capsule colours (UISPR_CAPSULE_WHITE..GOLD)"
#endif

enum { CS_REST, CS_HELD, CS_FALL, CS_CHUTE, CS_GONE };
typedef struct {
    s16 x, y;                           // sprite top-left (drawn)
    s32 vy;                             // 24.8 px / frame
    u8 kind, state, bounce;
    s32 px, py, vx;                     // falling: the ball's centre and sideways speed, 24.8
    u8 still;                           // frames it has hardly moved (settles at 10)
} Cap;
#define BALL_R 7                        // a capsule is a 14 px ball
static void StartFall(int i, s32 vx);

enum { CP_AIM, CP_DROP, CP_CLOSE, CP_LIFT, CP_CARRY, CP_OPEN, CP_DONE, CP_POPUP };
// after a try: a card over the glass, "You win!" with the
// prize or "Nothing caught...", Play again (A: a token) / Back (B). Out of tokens: the session's result screen.
#define FOOT_Y   170                     // the buttons on the navy strip under the machine
#define PLAY_X   104
#define PLAY_W   88
#define BACK_X   198
#define BACK_W   50
#define POP_X 36
#define POP_Y 72
#define POP_W 184
#define POP_H 80
#define POP_BTN_Y (POP_Y + POP_H - 22)
static Cap sCap[CAPS];
static u8 sPhase;
static int sT, sPT;
static int sX, sY;                     // the trolley's x; the claw's hub top y (its sprite top when hanging straight)
static int sDrawnX = -1, sDrawnY;       // the trolley + cable as last drawn
static int sCabX0 = 999, sCabX1 = -1;   // ... the cable's x span as last drawn (it slants when the claw swings)
static s32 sAng, sVel;                  // the swing: degrees x 256 (+ = the prongs out to the right)
static int sDx;                         // the trolley's move this frame (the swing's push)
static int sTarget, sHeld;              // capsule under the claw / in it (-1 none)
static int sSlip;                       // frames until it slips (-1 = it holds)
static int sMiss;                       // tries in a row with nothing (more grip next time)
int gMgClawCapsule = -1;                // the capsule colour won this try (-1 none)
u16 gMgClawPrize = ITEM_NONE, gMgClawPrizeN;   // ... its prize, paid here (minigame.c shows it on the result screen)
static u8 sPrio;                        // 0: the claw and capsules over the text layer; 2: under it (the popup's up)

static u8 RollKind(void)
{
    u32 total = 0;
    for (int k = 0; k < CLAW_CAPSULES; k++)
        total += gClawCapsules[k].weight;
    u32 r = Rng_Range(total);
    for (int k = 0; k < CLAW_CAPSULES; k++) {
        if (r < gClawCapsules[k].weight)
            return (u8)k;
        r -= gClawCapsules[k].weight;
    }
    return 0;
}

static void DrawCap(int i)
{
    const Cap *c = &sCap[i];
    bool show = c->state != CS_GONE;
    SubGfx_UiEx(OAM_CAP + i, UISPR_CAPSULE_WHITE + c->kind, c->x, c->y, sPrio, false, show);
}

// the swing: a damped spring toward "trailing the trolley" (pendulum-ish), ~0.6 s a rock, settles in ~2 s
static void Swing(void)
{
    s32 target = -sDx * 7 * 256;                    // moving right: the claw lags to the left
    sVel += (target - sAng) * 3 / 100;
    sVel -= sVel * 4 / 100;
    sAng += sVel;
    if (sAng > 22 * 256) { sAng = 22 * 256; sVel = 0; }
    if (sAng < -22 * 256) { sAng = -22 * 256; sVel = 0; }
}

static s32 SinA(void) { return sinLerp(degreesToAngle(sAng / 256)); }   // 4.12
static s32 CosA(void) { return cosLerp(degreesToAngle(sAng / 256)); }

// where a point d px down the claw's axis (from its hub top) is
static void Along(int d, int *x, int *y)
{
    int len = sY - (RAIL_Y + 5);                    // the cable
    *x = sX + (int)((len + d) * SinA() / 4096);
    *y = RAIL_Y + 5 + (int)((len + d) * CosA() / 4096);
}

static int TipX(void)
{
    int x, y;
    Along(TIP_DY, &x, &y);
    return x;
}

static void DrawRig(int frame)          // the trolley on the rail, the cable, the claw
{
    if (sDrawnX >= 0) {
        int x0 = sDrawnX - 7 < sCabX0 - 1 ? sDrawnX - 7 : sCabX0 - 1;
        int x1 = sDrawnX + 7 > sCabX1 + 2 ? sDrawnX + 7 : sCabX1 + 2;
        Text_FillRect(x0, RAIL_Y - 1, x1 - x0, sDrawnY - RAIL_Y + 2, TC_CLEAR);
    }
    Text_FillRect(sX - 6, RAIL_Y - 1, 12, 6, TC_CHIP_EDGE);          // trolley
    Text_FillRect(sX - 5, RAIL_Y, 10, 1, TC_MUTED);
    int hx, hy;
    Along(0, &hx, &hy);                             // the hub's top: the cable's end
    sCabX0 = 999;
    sCabX1 = -1;
    for (int y = RAIL_Y + 5; y <= hy; y++) {        // the cable, slanting with the swing
        int x = sX + (hy > RAIL_Y + 5 ? (hx - sX) * (y - RAIL_Y - 5) / (hy - RAIL_Y - 5) : 0);
        Text_FillRect(x - 1, y, 2, 1, TC_MUTED);
        Text_FillRect(x + 1, y, 1, 1, TC_SHADOW);
        if (x - 1 < sCabX0) sCabX0 = x - 1;
        if (x + 1 > sCabX1) sCabX1 = x + 1;
    }
    sDrawnX = sX;
    sDrawnY = hy + 1;
    int cx, cy;
    Along(16, &cx, &cy);                            // the sprite's centre, 16 px down its axis
    SubGfx_UiFrame(UISPR_CLAW, frame);
    SubGfx_UiSpin(OAM_CLAW, UISPR_CLAW, cx, cy, 2, sAng / 256, 256, sPrio, true);
}

static void DrawFooter(void)
{
    char b[32];
    Text_FillRect(0, 161, 256, 31, TC_CLEAR);
    if (sPhase == CP_POPUP) {                       // after a try: Play again / Back on the navy strip
        snprintf(b, sizeof b, "UFO Tokens: %lu", (unsigned long)Inv_Count(gClawToken));
        Text_Draw(10, FOOT_Y + 1, b, TC_WHITE);
        if (Inv_Count(gClawToken)) {
            Text_Pill(PLAY_X, FOOT_Y - 1, PLAY_W, 17, TC_CHIP_ON, TC_GOLD);
            Text_DrawCentered(PLAY_X + PLAY_W / 2, FOOT_Y + 1, "Play again", TC_GOLD);
        }
        Text_Pill(BACK_X, FOOT_Y - 1, BACK_W, 17, TC_CHIP_OFF, TC_CHIP_EDGE);
        Text_DrawCentered(BACK_X + BACK_W / 2, FOOT_Y + 1, "Back", TC_WHITE);
        return;
    }
    if (sPhase == CP_AIM) {
        int left = AIM_T - sPT;
        Mg_Bar(16, BAR_Y, 156, 7, left * 100 / AIM_T, left < 180 ? TC_RED : TC_GOLD);
        Text_Pill(DROP_X, BAR_Y - 2, DROP_W, 18, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(DROP_X + DROP_W / 2, BAR_Y, "Drop!", TC_WHITE);
    }
    snprintf(b, sizeof b, "UFO Tokens: %lu", (unsigned long)Inv_Count(gClawToken));
    Text_Draw(16, BAR_Y + 10, b, TC_WHITE);
}

// the heap stays from try to try (until the game is switched off): a capsule that slipped lies where it
// fell, and only a capsule won is replaced, a new one dropping in from above
static bool sPile;                      // the heap is set up
static u8 sPileN;                       // capsules in it (sCap[0 .. sPileN))

static void NewPile(void)
{
    // the heap: a bottom row along the bed, a few in the gaps above it
    int n = 0;
    for (int x = PILE_X0; x + 16 <= GLASS_X1 - 2 && n < CAPS - 4; x += 17, n++) {
        sCap[n] = (Cap){ (s16)(x + (int)Rng_Range(3) - 1), BOT_Y, 0, RollKind(), CS_REST, 0 };
    }
    int bottom = n;
    for (int k = 0; k < 4 && n < CAPS; k++) {
        int g = (int)Rng_Range((u32)(bottom - 1));
        bool used = false;
        for (int j = bottom; j < n; j++)
            if (abs_s32(sCap[j].x - (sCap[g].x + 8)) < 16) used = true;
        if (used)
            continue;
        sCap[n++] = (Cap){ (s16)(sCap[g].x + 8), TOP_Y, 0, RollKind(), CS_REST, 0 };
    }
    for (int j = n; j < CAPS; j++)
        sCap[j].state = CS_GONE;
    bool gold = false;                                  // now and then a gold one sits on top, in reach
    for (int j = 0; j < n; j++)
        gold |= sCap[j].kind == CLAW_CAPSULES - 1;
    if (!gold && n > bottom && Rng_Range(100) < 40)
        sCap[bottom + (int)Rng_Range((u32)(n - bottom))].kind = CLAW_CAPSULES - 1;
    sPileN = (u8)n;
}

static void Refill(void)
{
    for (int i = 0; i < sPileN; i++) {
        Cap *c = &sCap[i];
        if (c->state == CS_FALL || c->state == CS_HELD) {   // left mid-air (quit mid-try): it falls and settles
            StartFall(i, 0);
        } else if (c->state == CS_CHUTE || c->state == CS_GONE) {   // won: a new one drops in, clear of the others
            int x = PILE_X0;
            for (int tries = 0; tries < 24; tries++) {
                x = PILE_X0 + (int)Rng_Range((u32)(GLASS_X1 - 18 - PILE_X0));
                bool clash = false;
                for (int j = 0; j < sPileN; j++)
                    if (j != i && sCap[j].state == CS_REST && sCap[j].y == TOP_Y && abs_s32(sCap[j].x - x) < 15)
                        clash = true;
                if (!clash)
                    break;
            }
            *c = (Cap){ (s16)x, (s16)(PARK_Y + 34), 0, RollKind(), CS_FALL, 0, 0, 0, 0, 0 };
            StartFall(i, (s32)Rng_Range(160) - 80);
        }
    }
}

static void ClawBegin(void)
{
    if (!sPile) {
        NewPile();
        sPile = true;
    } else {
        Refill();
    }
    for (int j = 0; j < CAPS; j++)
        DrawCap(j);
    sPhase = CP_AIM;
    sT = sPT = 0;
    sX = HOME_X;
    sY = PARK_Y;
    sDrawnX = -1;
    sAng = sVel = 0;
    sDx = 0;
    sTarget = sHeld = -1;
    sSlip = -1;
    gMgClawCapsule = -1;
    gMgClawPrize = ITEM_NONE;
    gMgClawPrizeN = 0;
    sPrio = 0;
    Mg_NavyStrips(20);                              // the title and the footer in navy, like the header
    DrawRig(0);
    DrawFooter();
}

static int TargetUnder(void)            // the highest resting capsule under the claw's prongs (where it swung to)
{
    int best = -1, tx = TipX();
    for (int i = 0; i < CAPS; i++)
        if (sCap[i].state == CS_REST && abs_s32(sCap[i].x + 8 - tx) <= 10 && (best < 0 || sCap[i].y < sCap[best].y))
            best = i;
    return best;
}

static void StartFall(int i, s32 vx)    // from where it is drawn, with a little sideways push
{
    Cap *c = &sCap[i];
    c->px = (c->x + 8) << 8;
    c->py = (c->y + 8) << 8;
    c->vx = vx;
    c->vy = 0;
    c->still = 0;
    c->bounce = 0;
    c->state = CS_FALL;
}

static s32 ISqrt(s32 v)
{
    s32 r = 0;
    for (s32 b = 1 << 30; b; b >>= 2) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else {
            r >>= 1;
        }
    }
    return r;
}

// a falling capsule is a ball: gravity, a bounce off the bed and the glass, and pushed out of every resting
// capsule it touches (losing most of its speed into it), so one landing on another's top rolls off into a gap
static void Fall(int i)
{
    Cap *c = &sCap[i];
    if (c->state == CS_CHUTE) {
        c->vy += 96;
        c->y += (s16)(c->vy >> 8);
        if (c->y > CHUTE_TOP - 6)
            c->state = CS_GONE;          // into the chute's mouth
        DrawCap(i);
        return;
    }
    s32 ox = c->px, oy = c->py;
    c->vy += 60;                         // gravity, 24.8
    c->vx = c->vx * 31 / 32;
    c->px += c->vx;
    c->py += c->vy;
    s32 floorC = (FLOOR_Y - 1 - BALL_R) << 8, xl = (PILE_X0 + BALL_R) << 8, xr = (GLASS_X1 - 3 - BALL_R) << 8;
    if (c->py > floorC) {
        c->py = floorC;
        c->vy = c->vy > 200 ? -c->vy / 4 : 0;
        c->vx = c->vx * 3 / 4;
    }
    if (c->px < xl) { c->px = xl; c->vx = -c->vx / 2; }
    if (c->px > xr) { c->px = xr; c->vx = -c->vx / 2; }
    for (int j = 0; j < CAPS; j++) {
        if (j == i || sCap[j].state != CS_REST)
            continue;
        s32 ex = (c->px - ((sCap[j].x + 8) << 8)) >> 4, ey = (c->py - ((sCap[j].y + 8) << 8)) >> 4;   // 1/16 px
        s32 d = ISqrt(ex * ex + ey * ey), touch = 2 * BALL_R * 16;
        if (d >= touch)
            continue;
        if (d < 4) {                     // right on top: a nudge to one side
            ex = Rng_Range(2) ? 8 : -8;
            ey = -16;
            d = ISqrt(ex * ex + ey * ey);
        }
        s32 push = touch - d;
        c->px += (ex * push / d) << 4;
        c->py += (ey * push / d) << 4;
        s32 vn = (c->vx * ex + c->vy * ey) / d;   // into the other one: taken off (and a little back)
        if (vn < 0) {
            c->vx -= vn * 13 / 10 * ex / d;
            c->vy -= vn * 13 / 10 * ey / d;
        }
        if (abs_s32(ex) < 6 * 16 && ey < 0)       // sitting near its top: rolls off downhill
            c->vx += ex >= 0 ? 40 : -40;
    }
    c->still = abs_s32(c->px - ox) < 48 && abs_s32(c->py - oy) < 48 ? c->still + 1 : 0;
    c->x = (s16)((c->px >> 8) - 8);
    c->y = (s16)((c->py >> 8) - 8);
    if (c->still >= 10) {                // settled
        c->vx = c->vy = 0;
        c->state = CS_REST;
    }
    DrawCap(i);
}

static u16 RollPrize(int cap, u16 *n)       // one weighted row of the capsule's prizes
{
    const ClawCapsule *c = &gClawCapsules[cap];
    u32 total = 0;
    for (int i = 0; i < c->prizeCount; i++)
        total += gClawPrizes[c->prizeFirst + i].w;
    u32 r = Rng_Range(total ? total : 1);
    for (int i = 0; i < c->prizeCount; i++) {
        const PrizeRow *p = &gClawPrizes[c->prizeFirst + i];
        if (r < p->w) {
            *n = p->n;
            return p->item;
        }
        r -= p->w;
    }
    *n = 0;
    return ITEM_NONE;
}

static void Pay(void)                   // the capsule's prize, straight into the bag (else by mail)
{
    gMgClawPrize = RollPrize(gMgClawCapsule, &gMgClawPrizeN);
    if (gMgClawPrize != ITEM_NONE && gMgClawPrizeN)
        Mail_Overflow(gMgClawPrize, Inv_Add(gMgClawPrize, gMgClawPrizeN), MSRC_PRIZE);
    Save_RequestSoon();
}

// the card: a gold frame round a dark panel; a win pops its prize
// in at 2x beside its name and capsule, and confetti bursts over the machine
#define PRIZE_CX 90                     // the painted halo (claw_art.py HALO)
#define PRIZE_CY 94
#define CONF_N   19                     // OAM MG_OAM_X_FIRST + CAPS .. (the capsules' neighbours, to 119)
#define OAM_CONF (OAM_CAP + CAPS)
#define OAM_POPCAP (MG_OAM_FIRST + 2)
typedef struct { s32 x, y, vx, vy; u8 kind, life, flip; } Conf;   // 24.8
static Conf sConf[CONF_N];

static void ConfettiOff(void)
{
    for (int i = 0; i < CONF_N; i++) {
        sConf[i].life = 0;
        SubGfx_UiEx(OAM_CONF + i, UISPR_CONFETTI_0, 0, 0, 0, false, false);
    }
}

static void ConfettiStep(void)
{
    for (int i = 0; i < CONF_N; i++) {
        Conf *c = &sConf[i];
        if (!c->life)
            continue;
        c->life--;
        c->vy += 22;
        if (c->vy > 300)
            c->vy = 300;
        c->vx = c->vx * 15 / 16 + ((c->life >> 3) & 1 ? 24 : -24);
        c->x += c->vx;
        c->y += c->vy;
        if ((c->life & 7) == 0)
            c->flip ^= 1;
        int x = c->x >> 8, y = c->y >> 8;
        bool show = c->life && y >= MG_SCENE_Y && y < 190;
        SubGfx_UiEx(OAM_CONF + i, UISPR_CONFETTI_0 + c->kind, x, y, 0, c->flip, show);
    }
}

static int sPopT;

#define CARD_X0  64                     // the card painted into MGSCENE_CLAW_WIN / _MISS (tools/claw_art.py CARD)
#define CARD_Y0  66
#define CARD_X1  216
#define CARD_Y1  120
#define RIB_CX   140                     // the ribbon's middle (claw_art.py RIBBON)
#define RIB_Y    61

static void Popup(void)
{
    char b[48];
    bool won = gMgClawCapsule >= 0 && gMgClawPrize != ITEM_NONE;
    Mg_SceneShow(won ? MGSCENE_CLAW_WIN : MGSCENE_CLAW_MISS);  // the cabinet with the card in its glass
    Mg_NavyStrips(20);
    // the card's rows take the header's light ink
    Text_SetRowsDark(MG_SCENE_Y / 8, CARD_Y1 / 8 + 1, true);
    for (int j = 0; j < CAPS; j++)
        DrawCap(j);
    DrawRig(0);
    Text_FillRect(CARD_X0 - 22, RIB_Y - 3, CARD_X1 - CARD_X0 + 44, CARD_Y1 - RIB_Y + 6, TC_CLEAR);
    UiTip_ClearSpots();
    if (won) {
        static const u8 kInk[4] = { TC_WHITE, TC_RARE, TC_EPIC, TC_LEGEND };
        SubGfx_UseBig();                            // MapleStory's own 32 px icon, at 1x: crisp
        SubGfx_SetCellBig(1, gMgClawPrize, 0, 0, true);
        UiTip_Spot(gMgClawPrize, PRIZE_CX - 18, PRIZE_CY - 18, 36, 36);   // tap the prize: its tooltip
        if (gMgClawPrizeN > 1)
            snprintf(b, sizeof b, "%ux %s", gMgClawPrizeN, gItems[gMgClawPrize].name);
        else
            snprintf(b, sizeof b, "%s", gItems[gMgClawPrize].name);
        int tx = PRIZE_CX + 26, tw = CARD_X1 - 8 - tx;
        Text_SetSmall(Text_Width(b) > tw);
        Text_DrawEllipsis(tx, PRIZE_CY - 15, tw, b, Text_RarityColor(gItems[gMgClawPrize].rarity));
        Text_SetSmall(false);
        SubGfx_UiEx(OAM_POPCAP, UISPR_CAPSULE_WHITE + gMgClawCapsule, tx, PRIZE_CY - 2, 0, false, true);
        Text_Draw(tx + 18, PRIZE_CY + 1, gClawCapsules[gMgClawCapsule].name, kInk[gMgClawCapsule & 3]);
        for (int i = 0; i < CONF_N; i++) {          // a burst from the prize
            Conf *c = &sConf[i];
            c->x = (PRIZE_CX - 4) << 8;
            c->y = (PRIZE_CY - 4) << 8;
            c->vx = (s32)Rng_Range(1400) - 500;
            c->vy = -(s32)(350 + Rng_Range(650));
            c->kind = (u8)(i % 6);
            c->life = (u8)(60 + Rng_Range(40));
            c->flip = (u8)Rng_Range(2);
        }
    } else {
        Text_SetSmall(true);
        Text_DrawCentered(RIB_CX, 85, "The claw came back empty.", TC_WHITE);
        Text_SetSmall(false);
        snprintf(b, sizeof b, "UFO Tokens left: %lu", (unsigned long)Inv_Count(gClawToken));
        Text_DrawCentered(RIB_CX, 98, b, TC_GOLD);
    }
    DrawFooter();
    sPopT = 0;
}

// the ribbon's words, every frame (the status chip's clear would wipe them); "You win!" flashes gold / white a couple
// of seconds, then stays gold
static void RibbonText(int p)
{
    bool won = gMgClawCapsule >= 0 && gMgClawPrize != ITEM_NONE;
    if (p > 130 && (p & 15))
        return;
    Text_FillRect(RIB_CX - 52, RIB_Y - 1, 104, 13, TC_CLEAR);
    if (won)
        Text_DrawCentered(RIB_CX, RIB_Y, "You win!", p < 120 && ((p >> 3) & 1) ? TC_WHITE : TC_GOLD);
    else
        Text_DrawCentered(RIB_CX, RIB_Y, "Nothing caught", TC_WHITE);
}

static void PopupTick(void)                     // the prize grows in (0 -> 2.5x -> 2x), the confetti falls
{
    int p = sPopT++;
    RibbonText(p);
    if (gMgClawCapsule >= 0 && gMgClawPrize != ITEM_NONE && p <= 14) {
        int s = p < 8 ? 16 + (320 - 16) * p / 8 : 320 - (320 - 256) * (p - 8) / 6;   // 0 -> 1.25x -> 1x
        SubGfx_DragEx(1, PRIZE_CX, PRIZE_CY, s, 0, true);
    }
    ConfettiStep();
}

static void PopupOff(void)
{
    SubGfx_DragEx(1, 0, 0, 0, 0, false);
    SubGfx_UiEx(OAM_POPCAP, UISPR_CAPSULE_WHITE, 0, 0, 0, false, false);
    ConfettiOff();
    Text_FillRect(CARD_X0 - 22, RIB_Y - 3, CARD_X1 - CARD_X0 + 44, CARD_Y1 - RIB_Y + 6, TC_CLEAR);
    Text_SetRowsDark(MG_SCENE_Y / 8, CARD_Y1 / 8 + 1, false);
    Mg_SceneShow(MGSCENE_CLAW);
    Mg_NavyStrips(20);
}

static int ClawUpdate(const UiTouch *t)
{
    sT++;
    sPT++;
    sDx = 0;
    for (int i = 0; i < CAPS; i++)
        if (sCap[i].state == CS_FALL || sCap[i].state == CS_CHUTE)
            Fall(i);
    switch (sPhase) {
    case CP_AIM: {
        u32 held = keysHeld();
        int dx = (held & KEY_RIGHT) ? 2 : (held & KEY_LEFT) ? -2 : 0;
        if (t->held && t->y >= MG_AREA_Y && t->y < 160) {          // the stylus: the claw follows it
            int d = t->x - sX;
            dx = d > 2 ? 2 : d < -2 ? -2 : d;
        }
        int was = sX;
        sX = (int)clamp_s32(sX + dx, HOME_X, MAX_X);
        sDx = sX - was;
        if (sDx)
            Sfx_Mg(MGS_WHIRR);                      // the trolley's motor
        Swing();
        DrawRig(0);
        if ((sPT & 15) == 0)
            DrawFooter();
        bool drop = (gUiNav & KEY_A) || (t->down && Ui_In(t->x, t->y, DROP_X, BAR_Y - 4, DROP_W, 22));
        if (drop || sPT >= AIM_T) {
            sPhase = CP_DROP;
            sPT = 0;
            Sfx_Mg(MGS_DROP);
            sTarget = TargetUnder();
            DrawFooter();
        }
        return -1;
    }
    case CP_DROP: {
        int stop = sTarget >= 0 ? sCap[sTarget].y + 5 : FLOOR_Y - 3;   // the tips reach round the capsule / the bed
        sY += 2;
        Swing();                                    // (it keeps rocking on the way down)
        int tx, ty;
        Along(TIP_DY, &tx, &ty);
        if (ty >= stop) {
            sY -= ty - stop;
            sPhase = CP_CLOSE;
            sPT = 0;
            Sfx_Mg(MGS_GRAB);                       // the prongs close
        }
        DrawRig(0);
        return -1;
    }
    case CP_CLOSE:
        Swing();
        DrawRig(sPT < 6 ? 0 : sPT < 12 ? 1 : 2);
        if (sPT >= 18) {
            sHeld = -1;
            sSlip = -1;
            if (sTarget >= 0) {
                Cap *c = &sCap[sTarget];
                int off = abs_s32(c->x + 8 - TipX());
                int grip = (int)clamp_s32(gClawCapsules[c->kind].grip + 8 * sMiss - off * 4, 5, 95);
                sHeld = sTarget;
                c->state = CS_HELD;
                if ((int)Rng_Range(100) >= grip)
                    sSlip = 12 + (int)Rng_Range(40);    // it won't hold: it slips on the way up / across
            }
            sPhase = CP_LIFT;
            sPT = 0;
            Sfx_Mg(MGS_WHIRR);
        }
        return -1;
    case CP_LIFT:
    case CP_CARRY: {
        if (sPhase == CP_LIFT) {
            sY -= 2;
            if (sY <= PARK_Y) {
                sY = PARK_Y;
                sPhase = CP_CARRY;
                sPT = 0;
            }
        } else {
            sX -= 2;
            sDx = -2;
            if (sX <= HOME_X) {
                sX = HOME_X;
                sPhase = CP_OPEN;
                sPT = 0;
            }
        }
        Swing();
        DrawRig(2);
        if (sHeld >= 0) {
            Cap *c = &sCap[sHeld];
            int wob = sSlip >= 0 && sSlip < 24 ? ((sT >> 1) & 1 ? 1 : -1) : 0;   // a loose grip wobbles
            int px, py;
            Along(24, &px, &py);                    // between the prongs
            c->x = (s16)(px - 8 + wob);
            c->y = (s16)(py - 7);
            DrawCap(sHeld);
            if (sSlip >= 0 && --sSlip == 0) {
                StartFall(sHeld, sVel / 16);
                sHeld = -1;
                DrawRig(1);
                Sfx_Mg(MGS_DULL);
                Mg_Flash("It slipped!", TC_RED);
            }
        }
        return -1;
    }
    case CP_OPEN:
        Swing();
        DrawRig(sPT < 6 ? 1 : 0);
        if (sPT == 6 && sHeld >= 0) {                   // over the chute: the capsule drops in
            sCap[sHeld].state = CS_CHUTE;
            sCap[sHeld].vy = 0;
            gMgClawCapsule = sCap[sHeld].kind;
            sHeld = -1;
            sMiss = 0;
            Pay();                                      // won: paid here, a Quit before the card can't lose it
            char b[40];
            snprintf(b, sizeof b, "%s!", gClawCapsules[gMgClawCapsule].name);
            Sfx_Mg(MGS_PRIZE);
            Mg_Flash(b, gMgClawCapsule >= 2 ? TC_GOLD : TC_WHITE);
        }
        if (sPT >= 40) {
            sPhase = CP_DONE;
            sPT = 0;
        }
        return -1;
    case CP_DONE:
        if (sPT < 20)
            return -1;
        if (gMgClawCapsule < 0)
            sMiss = sMiss < 5 ? sMiss + 1 : 5;
        // (beta B6) the card over the machine every time; out of tokens it offers Back only
        sPhase = CP_POPUP;
        sPT = 0;
        Popup();
        return -1;
    default: {                                      // the popup: Play again (A) / Back (B)
        PopupTick();
        if (UiTip_TapSpots(t, 40))
            return -1;
        bool again = (gUiNav & KEY_A) || (t->down && Ui_In(t->x, t->y, PLAY_X, FOOT_Y - 3, PLAY_W, 20));
        bool back = (gUiNav & KEY_B) || (t->down && Ui_In(t->x, t->y, BACK_X, FOOT_Y - 3, BACK_W, 20)) ||
                    (!Inv_Count(gClawToken) && (gUiNav & KEY_A));   // (out of tokens, A leaves too)
        if (again && Inv_Take(gClawToken, 1)) {
            Save_RequestSoon();
            PopupOff();
            ClawBegin();                            // the same heap, a won capsule replaced
            return -1;
        }
        if (back) {
            PopupOff();
            Ui_PopPage();
        }
        return -1;
    }
    }
}

bool Mg_ClawSteering(void) { return sPhase == CP_AIM; }
// (beta B5) the try's token is still unspent in effect: the claw hasn't gone down yet
bool Mg_ClawUndropped(void) { return sPhase == CP_AIM; }
void Mg_ClawLeave(void) { PopupOff(); }

const MgGame gMgClaw = {
    "UFO Catcher",
    // (beta B13: no play tips) the controls and the rule, nothing more
    "Move the claw with the D-pad or the stylus, then press A or Drop. It grabs the highest capsule under its "
    "centre. Carry a capsule to the chute and it's yours!",
    ClawBegin, ClawUpdate, 0, NULL, NULL,
};
