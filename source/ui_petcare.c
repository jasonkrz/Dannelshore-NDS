// The pet care scene (Animal Training, petcare.h).
//
// The pet that's out stands big on a rug in a bright log-house living room (ui_backdrops.py "petroom";
// SubGfx_Pet: its own catalog pet frames and expressions (pets/c<NN>.bin), hopped, leaned and tilted by springs each
// frame, with only a little give (no more than ~8% on an axis); emote sprites over it). Five
// tools along the foot, each a catalog icon over its name:
//   Brush  stroke along the fur with the comb: it fluffs up and sparkles, gets cleaner and happier (with the grain,
//          head to tail, counts double; against it, a shiver).
//   Pet    rub it: it leans into the stylus, wiggles, hearts; each personality has a favourite spot.
//   Feed   drag a food from the tray to its mouth: chomps, likes and dislikes (pet foods from the Beast Tamers,
//          garden fruit, milk, fish).
//   Train  draw a gesture: swipe down Sit, flick up Jump, a circle Spin, a long swipe across Roll Over, a zigzag
//          side to side Play Dead, a zigzag up and down Dance. A trick learns with practice and sticks better in a
//          good mood; harder tricks need more Animal Training.
//   Dance  tap on the beat as the ring closes: the pet dances in its own style.
// Every touch answers in the same frame: a bob, a sound, an expression. Personalities (petcare.h PERS_*) set the
// favourite spot, the food liked and disliked, learning speed, the dance style and how it reacts.
#include "quest.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "companion.h"
#include "guide.h"
#include "inventory.h"
#include "life.h"
#include "log.h"
#include "minigame.h"
#include "petcare.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/mg_sfx.h"
#include "gen/tables.h"

// (on the mock-up: "I like all 4 a lot!") nothing lies over the room but the pet's name card, the card under it
// (its needs; the food or the tricks with those tools) and the tools, all painted (tools/page_places_2026_12_27.py "petcare")
#define PET_CX     166
#define FOOT_Y     162
#define STAGE_Y0   60
#define STAGE_Y1   168
#define EMO_TOP    (MSG_Y + 18)     // an emote's centre stays under the header and the message line (16 px, centred)
#define COL_W      96               // the cards at the left
#define CARD_Y     76               // the second one's inside
#define CARD_H     86
#define TOOL_Y     166              // the tool buttons: an icon over its name, 36x25
#define TOOL_H     25
#define TOOL_SLOT0 24               // their icons: SubGfx tree-icon slots 24.. (the cells 0-7 and 20-21 are the tray's)
#define SQ_DIV     4                // the body spring as drawn: sSq / 4, so +-80 is +-20/256 (~8%)
#define GIVE_LO    236              // and every squash, stretch and puff together stays within these (256 = 1x)
#define GIVE_HI    278
#define HOME_X     234              // the pet collection, a small Pet House (ui_croft.c)
#define HOME_Y     43
#define MSG_Y      46

enum { TOOL_BRUSH, TOOL_PET, TOOL_FEED, TOOL_TRAIN, TOOL_DANCE, TOOL_COUNT };
static const char *const kToolName[TOOL_COUNT] = { "Brush", "Pet", "Feed", "Train", "Dance" };

enum { EX_IDLE, EX_HAPPY, EX_EXCITED, EX_SLEEPY, EX_SULKY, EX_DIZZY, EX_SHY, EX_PROUD, EX_EAT, EX_TRICK, EX_DANCE,
       EX_REFUSE };
enum { SPOT_HEAD, SPOT_BACK, SPOT_BELLY };

// ---- personalities
typedef struct { u8 spot, like, dislike, learn, bounce, tilt, tempo; } Pers;
static const Pers kPers[PERS_COUNT] = {
    //  spot        like dislike learn% hop tilt beat
    { SPOT_BELLY, 1, 6,    130, 34, 10, 24 },      // playful: treats; spins and bounces
    { SPOT_HEAD,  4, 7,    100, 14,  4, 32 },      // shy: apples; small sways, shy until it trusts you
    { SPOT_BACK,  0, 3,     70, 10, 14, 40 },      // lazy: plain pet food; slow and dozy
    { SPOT_HEAD,  2, 0,    110, 22,  2, 28 },      // proud: fancy snacks only; poses
    { SPOT_BELLY, 7, 0xFF,  90, 28,  6, 26 },      // greedy: fish; eats anything
    { SPOT_BACK,  6, 1,    100, 18,  8, 30 },      // gentle: milk; hearts easily
};

// ---- foods (the tray shows the ones in the bag)
#define FOOD_COUNT 8
static const struct { u16 item; u8 mood, full, xp, exp; } kFood[FOOD_COUNT] = {
    { ITEM_PET_FOOD, 20, 6, 6, 10 }, { ITEM_DRY_TREAT, 30, 3, 8, 12 }, { ITEM_PET_SNACK, 48, 3, 12, 16 },
    { ITEM_CARROT, 12, 4, 4, 6 }, { ITEM_APPLE, 12, 4, 4, 6 }, { ITEM_STRAWBERRY, 14, 3, 4, 6 },
    { ITEM_FRESH_MILK, 14, 3, 4, 6 }, { ITEM_MUD_CATFISH, 22, 5, 6, 8 },
};
#define CELL_COMB  20
#define CELL_BONE  21
#define CELL_FOOD0 0

static s8 sId = -1;
static u8 sTool, sPers;
static u16 sT;
static bool sHavePet;
static u32 sSeed = 0x9E3779B9;
static u32 Rnd(void) { sSeed ^= sSeed << 13; sSeed ^= sSeed >> 17; sSeed ^= sSeed << 5; return sSeed; }

// the pet's body: a spring for squash (+ = flatter), a hop, a tilt, a lean, a flip
static s32 sSq, sSqV, sHop, sHopV, sTilt, sTiltTo, sX, sXTo;
static bool sFlip;
static u8 sFluff;
static int sBase = 320;                 // its scale (256 = 1x)
static int sArtTop, sArtL, sArtR;
static u8 sEx;
static u16 sExT, sIdle, sDirty;
static u16 sMsgT;

// touch
static bool sHeld, sOnPet, sOnStage;
static int sLX, sLY, sTX0, sTY0;
static s32 sRub, sBrush;
static u16 sHeldT;

// emotes
#define EMO_LIFE 44             // frames an emote lives
typedef struct { s16 x, y; s8 vx, vy; u8 kind, t; } Emo;
static Emo sEmo[EMO_SLOTS];

// feed
static s8 sDrag = -1;                   // the kFood being carried
static u8 sFoodN, sFoodAt[FOOD_COUNT];
static bool sSniffed;

// train
#define GMAX 64
static u8 sGN, sGX[GMAX], sGY[GMAX];
static s8 sTrick = -1;
static u16 sTrickT;
static u8 sTrickLv;

// dance
static bool sDancing;
static u8 sBeat, sHits, sRingR;
static s16 sBeatT, sSinceBeat;
static bool sTakeLast, sTakeNext;          // the last / coming beat has had its tap

// ------------------------------------------------------------------ helpers

static int Tri(int t, int period)       // -256..256
{
    int p = t % period, h = period / 2;
    return p < h ? -256 + 512 * p / h : 256 - 512 * (p - h) / h;
}

static void Emote(u8 kind, int x, int y, int vx, int vy)
{
    int best = 0;
    for (int i = 0; i < EMO_SLOTS; i++) {
        if (!sEmo[i].t) { best = i; break; }
        if (sEmo[i].t < sEmo[best].t) best = i;
    }
    if (y < EMO_TOP)
        y = EMO_TOP;
    sEmo[best] = (Emo){ (s16)x, (s16)y, (s8)vx, (s8)vy, kind, EMO_LIFE };
}

static void EmoteStep(void)
{
    for (int i = 0; i < EMO_SLOTS; i++) {
        Emo *e = &sEmo[i];
        if (!e->t) {
            SubGfx_Emote((u8)i, 0, 0, 0, false);
            continue;
        }
        e->t--;
        if ((e->t & 3) == 0) {
            e->x += e->vx;
            e->y += e->vy;
        }
        if (e->kind == EMO_HEART || e->kind == EMO_NOTE)       // a little side to side on the way up
            e->x += (e->t & 15) == 0 ? ((e->t & 16) ? 1 : -1) : 0;
        if (e->y < EMO_TOP) {                                  // never into the header: stop at the
            e->y = EMO_TOP;                                    // stage's top edge and blink out there
            e->vy = 0;
            if (e->t > 10)
                e->t = 10;
        }
        // a pop: in small, overshoot, settle; out
        // by shrinking (it used to blink out). Hearts and notes rock as they float, anger throbs, sparkles twinkle.
        static const s16 kPop[8] = { 80, 150, 230, 300, 310, 285, 262, 256 };
        int age = EMO_LIFE - 1 - e->t, sc = age < 8 ? kPop[age] : 256, deg = 0;
        if (e->t < 8)
            sc = sc * e->t / 8;
        if (e->kind == EMO_HEART || e->kind == EMO_NOTE)
            deg = Tri(age * 4 + i * 9, 64) * 12 / 256;
        else if (e->kind == EMO_ANGER)
            sc = sc * (age % 10 < 3 ? 296 : 256) / 256;
        else if (e->kind == EMO_SPARK)
            sc = sc * (240 + Tri(age * 3 + i * 7, 36) * 40 / 256) / 256;
        else if (e->kind == EMO_ZZZ)
            sc = sc * (224 + age * 2) / 256;
        SubGfx_EmoteFx((u8)i, e->kind, e->x, e->y, sc, deg, sc > 0);
    }
}

static void MsgClear(void) { Text_FillRect(COL_W, MSG_Y - 2, HOME_X - 1 - COL_W, 15, TC_CLEAR); }

static void Msg(const char *s, u8 c)
{
    MsgClear();
    int w = Text_Width(s) + 12, cx = (COL_W + HOME_X) / 2;
    if (w > HOME_X - COL_W - 2)
        w = HOME_X - COL_W - 2;
    Text_Pill(cx - w / 2, MSG_Y - 2, w, 15, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(cx, MSG_Y, s, c);
    sMsgT = 100;
}

// the pet's box on screen (from its art inside the 64x64 cell, at sBase)
static void PetBox(int *x0, int *y0, int *x1, int *y1)
{
    int cx = PET_CX + sX / 16;
    int l = (sArtL - 32) * sBase / 256, r = (sArtR - 32) * sBase / 256;
    if (sFlip) { int t = -r; r = -l; l = t; }
    *x0 = cx + l - 4;
    *x1 = cx + r + 4;
    *y1 = FOOT_Y + 2 - sHop / 16;
    *y0 = FOOT_Y - (64 - sArtTop) * sBase / 256 - sHop / 16 - 4;
}

static bool OnPet(int x, int y)
{
    int x0, y0, x1, y1;
    PetBox(&x0, &y0, &x1, &y1);
    return x >= x0 && x < x1 && y >= y0 && y < y1;
}

// 0..256 across the pet from its face (the art faces left unless flipped), and down it
static void PetUV(int x, int y, int *u, int *v)
{
    int x0, y0, x1, y1;
    PetBox(&x0, &y0, &x1, &y1);
    int w = x1 - x0 > 1 ? x1 - x0 : 1, h = y1 - y0 > 1 ? y1 - y0 : 1;
    *u = (x - x0) * 256 / w;
    if (sFlip) *u = 256 - *u;
    *v = (y - y0) * 256 / h;
}

static int SpotAt(int x, int y)
{
    int u, v;
    PetUV(x, y, &u, &v);
    return v >= 150 ? SPOT_BELLY : u < 115 ? SPOT_HEAD : SPOT_BACK;
}

static void MouthXY(int *x, int *y)
{
    int x0, y0, x1, y1;
    PetBox(&x0, &y0, &x1, &y1);
    *x = sFlip ? x1 - (x1 - x0) / 5 : x0 + (x1 - x0) / 5;
    *y = y0 + (y1 - y0) * 45 / 100;
}

static void HeadXY(int *x, int *y)
{
    int x0, y0, x1, y1;
    PetBox(&x0, &y0, &x1, &y1);
    *x = (x0 + x1) / 2 + (sFlip ? 10 : -10);
    *y = y0 + 8;
}

static void Express(u8 ex, u16 frames)
{
    sEx = ex;
    sExT = frames;
}

static void Boop(int amount)            // the instant answer to a touch
{
    sSqV += amount;
    Sfx_PlayPitch(SND_PICKUP, (u16)(1300 + Rnd() % 300));
}

static void Hop(int v)
{
    if (sHop <= 0)
        sHopV = v;
}

// ------------------------------------------------------------------ the header (name, level, bars)

static void DrawHeader(void)                        // the name card
{
    char b[48];
    Text_FillRect(5, 44, 87, 26, TC_CLEAR);
    Text_SetPaper(true);
    if (!sHavePet)
        Text_Draw(9, 51, "No pet out", TC_MUTED);
    else {
        int lv = Companion_Level(sId), cap = Companion_LevelCap();
        Text_DrawFit(9, 46, 80, gCompanions[sId].name, TC_WHITE);
        snprintf(b, sizeof b, "Lv %d/%d", lv, cap > lv ? cap : lv);
        Text_SetSmall(true);
        Text_Draw(9, 58, b, TC_WHITE);
        Text_DrawRight(89, 58, gPersName[sPers], TC_RED);
        Text_SetSmall(false);
    }
    Text_SetPaper(false);
}

// need i (mood, clean, food, bond, XP) as a line of the card
static void Need(int i, int y)
{
    static const char *const kLab[5] = { "Mood", "Clean", "Food", "Bond", "XP" };
    static const u8 kCol[5] = { TC_GOLD, TC_BLUE, TC_GREEN, TC_RED, TC_WHITE };
    int lv = Companion_Level(sId), need = Companion_XpToNext(lv);
    bool top = lv >= Companion_LevelCap();
    int v = i == 0 ? PetCare_Mood(sId) : i == 1 ? PetCare_Clean(sId) : i == 2 ? PetCare_Full(sId) : i == 3 ? PetCare_Bond(sId)
          : top ? need : Companion_Xp(sId);
    Text_SetPaper(true);
    Text_Draw(9, y, kLab[i], TC_WHITE);
    Text_SetPaper(false);
    int max = i == 1 || i == 2 ? CARE_NEED_MAX : i == 4 ? need : 255, f = max > 0 ? v * 40 / max : 0;
    Text_FillRect(46, y + 3, 42, 6, TC_SHADOW);
    if (f > 0)
        Text_FillRect(47, y + 4, f > 40 ? 40 : f, 4, i == 4 && top ? TC_MUTED : kCol[i]);
}

// each tool a button: its catalog icon (ui_icons.json "care", 16 px) over its name in the small font
static void DrawTools(void)
{
    Text_FillRect(0, TOOL_Y - 2, UI_BACKP_X - 2, 192 - (TOOL_Y - 2), TC_CLEAR);
    Text_SetSmall(true);
    for (int i = 0; i < TOOL_COUNT; i++) {
        int x = 2 + i * 38;
        bool on = i == sTool;
        if (on)                                     // (the others are the painted wooden ones)
            Text_Pill(x, TOOL_Y, 36, TOOL_H - 1, TC_CHIP_ON, TC_GOLD);
        SubGfx_TreeIconPx((u8)(TOOL_SLOT0 + i), (u16)(UI_ICON_CARE_BRUSH + i), x + 10, TOOL_Y + 2, TREE_TONE_NORMAL, 0,
                          32, true);
        Text_DrawCentered(x + 18, TOOL_Y + 16, kToolName[i], on ? TC_GOLD : TC_WHITE);
    }
    Text_SetSmall(false);
    Text_Pill(HOME_X, HOME_Y, 20, 20, TC_CHIP_OFF, TC_CHIP_EDGE);
    SubGfx_TreeIconPx((u8)(TOOL_SLOT0 + TOOL_COUNT), UI_ICON_CARE_HOME, HOME_X + 2, HOME_Y + 2, TREE_TONE_NORMAL, 0, 32, true);
    Ui_BackPill();
}

#define TRAY_X(k) (8 + ((k) & 1) * 42)
#define TRAY_Y 79
#define TRAY_P 18

static void ClearColumn(void)
{
    Text_FillRect(5, CARD_Y, 87, CARD_H, TC_CLEAR);
    for (int i = 0; i < FOOD_COUNT; i++)
        SubGfx_HideCell((u8)(CELL_FOOD0 + i));
}

static void DrawTray(void)              // six foods, and what they feed
{
    char b[16];
    ClearColumn();
    sFoodN = 0;
    for (int i = 0; i < FOOD_COUNT && sFoodN < 6; i++) {
        u32 n = Inv_Count(kFood[i].item);
        if (!n)
            continue;
        int x = TRAY_X(sFoodN), y = TRAY_Y + sFoodN / 2 * TRAY_P;
        sFoodAt[sFoodN] = (u8)i;
        SubGfx_SetCell((u8)(CELL_FOOD0 + sFoodN), kFood[i].item, x, y, sDrag == i);
        snprintf(b, sizeof b, "%lu", (unsigned long)(n > 999 ? 999 : n));
        Text_SetPaper(true);
        Text_Draw(x + 18, y + 3, b, TC_WHITE);
        Text_SetPaper(false);
        sFoodN++;
    }
    if (!sFoodN) {
        Text_SetPaper(true);
        Text_Draw(9, 96, "No food", TC_WHITE);
        Text_SetPaper(false);
    }
    Need(0, 134);
    Need(2, 147);
}

static void DrawTricks(void)
{
    char b[24];
    ClearColumn();
    u8 sk = gLife.level[LIFE_TRAINING];
    Text_SetPaper(true);
    for (int i = 0; i < TRICK_COUNT; i++) {
        int y = 78 + i * 14, lv = PetCare_Trick(sId, i);
        bool open = sk >= gTrickSkillLv[i];
        if (!open)
            snprintf(b, sizeof b, "%u", gTrickSkillLv[i]);
        else
            snprintf(b, sizeof b, lv ? "Lv %d" : "new", lv);
        Text_SetSmall(true);
        Text_DrawRight(89, y + 2, b, !open ? TC_RED : lv ? TC_WHITE : TC_GOLD);
        Text_DrawFit(9, y + 2, 78 - Text_Width(b), gTrickName[i], open ? TC_WHITE : TC_GOLD);
        Text_SetSmall(false);
    }
    Text_SetPaper(false);
}

static void DrawColumn(void)
{
    if (!sHavePet)
        ClearColumn();
    else if (sTool == TOOL_FEED)
        DrawTray();
    else if (sTool == TOOL_TRAIN)
        DrawTricks();
    else {
        ClearColumn();
        for (int i = 0; i < 5; i++)
            Need(i, 79 + i * 16);
    }
}

// ------------------------------------------------------------------ rewards

static void Reward(u32 skillExp, int petXp)
{
    if (skillExp && PetCare_SkillExp(skillExp)) {
        char b[40];
        snprintf(b, sizeof b, "Training Lv %u", gLife.level[LIFE_TRAINING]);
        Msg(b, TC_GOLD);
        Sfx_Play(SND_LEVELUP);
        if (sTool == TOOL_TRAIN)
            DrawTricks();
    }
    if (petXp > 0 && Companion_GainXp(sId, petXp)) {
        char b[40];
        snprintf(b, sizeof b, "%s reached Lv %d", gCompanions[sId].name, Companion_Level(sId));
        Msg(b, TC_GREEN);
        Sfx_Play(SND_LEVELUP);
        Express(EX_PROUD, 90);
        Hop(70);
        int hx, hy;
        HeadXY(&hx, &hy);
        for (int k = 0; k < 6; k++)
            Emote(EMO_SPARK, hx - 30 + k * 12, hy + 10 - (k & 1) * 10, (k - 3) / 2, -2);
    }
    sDirty = 1;
}

// ------------------------------------------------------------------ touch: brush / pet / tap

static void TouchDown(int x, int y)
{
    sIdle = 0;
    if (sTrick >= 0) {                              // mid-trick: a boop, the trick goes on
        Boop(20);
        return;
    }
    int hx, hy;
    HeadXY(&hx, &hy);
    if (sEx == EX_SLEEPY) {                         // woken up: a startled wobble
        Express(EX_DIZZY, 40);
        Boop(70);
        Emote(EMO_QUESTION, hx, hy, 0, -1);
        return;
    }
    if (sTool == TOOL_BRUSH || sTool == TOOL_PET) {
        if (sPers == PERS_SHY && PetCare_Bond(sId) < 40) {
            Express(EX_SHY, 50);
            Boop(30);
            Emote(EMO_SWEAT, hx + 12, hy + 4, 0, 1);
            return;
        }
        Boop(sTool == TOOL_PET ? 60 : 40);
        if (sEx != EX_TRICK && sEx != EX_EAT)
            Express(sPers == PERS_PLAYFUL ? EX_EXCITED : EX_HAPPY, 40);
        if (sTool == TOOL_PET && SpotAt(x, y) == kPers[sPers].spot)
            Emote(EMO_HEART, x, y - 10, 0, -2);
    } else if (sTool == TOOL_TRAIN || sTool == TOOL_FEED) {
        Boop(50);
        Express(sPers == PERS_SHY && PetCare_Bond(sId) < 40 ? EX_SHY : EX_HAPPY, 30);
    }
}

static void BrushTick(int dx)
{
    bool grain = sFlip ? dx < 0 : dx > 0;           // face to tail
    int hx, hy;
    HeadXY(&hx, &hy);
    if (!grain) {
        sTilt += (Rnd() & 1) ? 48 : -48;            // a shiver
        if (sPers == PERS_PROUD && (Rnd() & 3) == 0) {
            Express(EX_SULKY, 60);
            Emote(EMO_ANGER, hx + 8, hy, 0, -1);
        }
    }
    sBrush += grain ? 2 : 1;
    sFluff = (u8)(sFluff + 6 > 40 ? 40 : sFluff + 6);
    sSqV += -18;                                    // the fur puffs: a stretch
    Sfx_Mg(MGS_RUSTLE);
    Emote(EMO_SPARK, sLX + (int)(Rnd() % 13) - 6, sLY - 6, 0, -1);
    if (sBrush >= 4) {
        sBrush -= 4;
        Daily_On(DAILY_BRUSH);
        bool clean = PetCare_Clean(sId) >= CARE_NEED_MAX;
        PetCare_AddMood(sId, 3);
        if (!clean) {
            PetCare_AddClean(sId, 1);
            Reward(4, 1);
            if (PetCare_Clean(sId) >= CARE_NEED_MAX) {
                Msg("Spotless", TC_BLUE);
                Express(sPers == PERS_PROUD ? EX_PROUD : EX_HAPPY, 80);
                for (int k = 0; k < 5; k++)
                    Emote(EMO_SPARK, hx - 24 + k * 12, hy + 14, 0, -2);
            }
        }
        sDirty = 1;
    }
}

static void RubTick(int x, int y)
{
    int spot = SpotAt(x, y);
    bool fav = spot == kPers[sPers].spot;
    sTiltTo = (x - PET_CX) / 10;                    // a few degrees, a few pixels
    if (sTiltTo > 6) sTiltTo = 6;
    if (sTiltTo < -6) sTiltTo = -6;
    if (!fav) sTiltTo /= 2;
    sXTo = (x - PET_CX) * 16 / 12;                  // it leans into the stylus
    if (sXTo > 6 * 16) sXTo = 6 * 16;
    if (sXTo < -6 * 16) sXTo = -6 * 16;
    sSqV += fav ? 30 : 18;
    u8 mood = PetCare_Mood(sId);
    PetCare_AddMood(sId, fav ? 4 : 2);
    static u8 sRubs;
    if (++sRubs >= 4) {
        sRubs = 0;
        PetCare_AddBond(sId, 1);
    }
    if (mood < 220)
        Reward(fav ? 2 : 1, (sRubs & 1) ? 1 : 0);
    else
        sDirty = 1;
    if (sPers == PERS_SHY && PetCare_Bond(sId) < 40 && sEx == EX_SHY) {
        if (!(Rnd() & 3))
            Emote(EMO_SWEAT, x + 8, y - 8, 0, 1);
        return;
    }
    if (mood >= 250 && !fav && sPers == PERS_PROUD) {   // enough is enough
        Express(EX_SULKY, 50);
        Emote(EMO_ANGER, x, y - 12, 0, -1);
        return;
    }
    u8 ex = sPers == PERS_PLAYFUL ? EX_EXCITED : sPers == PERS_LAZY && !fav ? EX_SLEEPY : EX_HAPPY;
    if (sEx != ex || sExT < 20)
        Express(ex, 50);
    if (fav || sPers == PERS_GENTLE || !(Rnd() & 1))
        Emote(sPers == PERS_PLAYFUL ? EMO_NOTE : EMO_HEART, x + (int)(Rnd() % 11) - 5, y - 10, 0, -2);
    Sfx_PlayPitch(SND_CURSOR, (u16)(fav ? 1500 : 1200));
}

// ------------------------------------------------------------------ feed

static void FeedDrop(int x, int y)
{
    int f = sDrag;
    sDrag = -1;
    SubGfx_DragEx(CELL_FOOD0, 0, 0, 256, 0, false);
    int mx, my;
    MouthXY(&mx, &my);
    if (abs(x - mx) > 26 || abs(y - my) > 26 || f < 0) {
        DrawTray();
        return;
    }
    int hx, hy;
    HeadXY(&hx, &hy);
    if (PetCare_Full(sId) >= CARE_NEED_MAX) {
        Express(EX_REFUSE, 40);
        Emote(EMO_SWEAT, hx + 10, hy, 0, 1);
        Msg("Full", TC_MUTED);
        Sfx_Mg(MGS_MISS);
        DrawTray();
        return;
    }
    if (!Inv_Take(kFood[f].item, 1)) {
        DrawTray();
        return;
    }
    const Pers *p = &kPers[sPers];
    bool like = f == p->like || sPers == PERS_GREEDY, hate = f == p->dislike;
    int mood = kFood[f].mood * (like ? 3 : hate ? 1 : 2) / 2;
    PetCare_AddMood(sId, mood);
    PetCare_AddFull(sId, kFood[f].full);
    Daily_On(DAILY_FEED);
    PetCare_AddBond(sId, like ? 4 : hate ? 0 : 2);
    Express(EX_EAT, sPers == PERS_GREEDY ? 30 : 40);
    Sfx_PlayPitch(SND_PICKUP, 900);
    if (hate) {
        Msg("Not a fan", TC_MUTED);
        Emote(EMO_SWEAT, hx + 10, hy, 0, 1);
    } else if (like) {
        Msg("Loves it", TC_GREEN);
        for (int k = 0; k < 3; k++)
            Emote(EMO_HEART, hx - 12 + k * 12, hy - (k & 1) * 6, 0, -2);
    } else
        Msg("Ate it", TC_WHITE);
    Reward(hate ? kFood[f].exp / 2 : like ? kFood[f].exp * 3 / 2 : kFood[f].exp,
           hate ? kFood[f].xp / 2 : like ? kFood[f].xp * 3 / 2 : kFood[f].xp);
    Save_RequestSoon();
    DrawTray();
}

// ------------------------------------------------------------------ train: the gesture

static int Classify(void)
{
    if (sGN < 4)
        return -1;
    int minx = 255, maxx = 0, miny = 255, maxy = 0, len = 0, turn = 0, xr = 0, yr = 0, xd = 0, yd = 0;
    int xa = sGX[0], ya = sGY[0];                   // the last turning points (6 px hysteresis)
    int lastA = -1;
    for (int i = 0; i < sGN; i++) {
        if (sGX[i] < minx) minx = sGX[i];
        if (sGX[i] > maxx) maxx = sGX[i];
        if (sGY[i] < miny) miny = sGY[i];
        if (sGY[i] > maxy) maxy = sGY[i];
        if (i) {
            int dx = sGX[i] - sGX[i - 1], dy = sGY[i] - sGY[i - 1];
            len += abs(dx) > abs(dy) ? abs(dx) + abs(dy) / 2 : abs(dy) + abs(dx) / 2;
            int a = Mg_Angle(dx, dy);
            if (lastA >= 0) {
                int d = ((a - lastA + 128) & 255) - 128;
                if (abs(d) < 80)
                    turn += d;
            }
            lastA = a;
        }
        int ddx = sGX[i] - xa, ddy = sGY[i] - ya;
        if (ddx > 6 || ddx < -6) {
            int s = ddx > 0 ? 1 : -1;
            if (xd && s != xd) xr++;
            xd = s;
            xa = sGX[i];
        }
        if (ddy > 6 || ddy < -6) {
            int s = ddy > 0 ? 1 : -1;
            if (yd && s != yd) yr++;
            yd = s;
            ya = sGY[i];
        }
    }
    int w = maxx - minx, h = maxy - miny;
    int dx = sGX[sGN - 1] - sGX[0], dy = sGY[sGN - 1] - sGY[0];
    if (abs(turn) >= 190 && len >= 70 && w >= 20 && h >= 20)
        return TRICK_SPIN;
    if (xr >= 3 && w >= 30 && w * 5 >= h * 4)
        return TRICK_DEAD;
    if (yr >= 3 && h >= 24 && h * 5 >= w * 4)
        return TRICK_DANCE;
    if (abs(dy) >= 28 && abs(dx) * 5 < abs(dy) * 3 && yr <= 1)
        return dy < 0 ? TRICK_JUMP : TRICK_SIT;
    if (abs(dx) >= 56 && abs(dy) * 2 < abs(dx) && xr <= 1)
        return TRICK_ROLL;
    return -1;
}

static void TrailClear(void)
{
    Text_FillRect(COL_W, STAGE_Y0 + 13, 256 - COL_W, TOOL_Y - 2 - STAGE_Y0 - 13, TC_CLEAR);   // (above the tools)
}

static void TrickStart(int tr)
{
    int hx, hy;
    HeadXY(&hx, &hy);
    if (tr < 0) {                                   // not a trick it knows the sign for: a head tilt
        Express(EX_DIZZY, 30);
        Emote(EMO_QUESTION, hx, hy, 0, -1);
        return;
    }
    char b[48];
    if (gLife.level[LIFE_TRAINING] < gTrickSkillLv[tr]) {
        snprintf(b, sizeof b, "%s: Training %u", gTrickName[tr], gTrickSkillLv[tr]);
        Msg(b, TC_RED);
        Express(EX_DIZZY, 30);
        Emote(EMO_QUESTION, hx, hy, 0, -1);
        return;
    }
    if (PetCare_Mood(sId) < 80) {
        Msg("Not in the mood", TC_MUTED);
        Express(EX_SULKY, 50);
        Emote(EMO_ANGER, hx + 8, hy, 0, -1);
        return;
    }
    int lv = PetCare_Trick(sId, tr);
    int chance = (lv ? 60 + 12 * lv : 45) + (PetCare_Mood(sId) - 128) / 6;
    chance = chance * kPers[sPers].learn / 100;
    chance = chance < 10 ? 10 : chance > 97 ? 97 : chance;
    bool ok = (int)(Rnd() % 100) < chance;
    PetCare_AddMood(sId, -3);
    if (!ok) {
        Express(EX_DIZZY, 50);
        Emote(EMO_QUESTION, hx, hy, 0, -1);
        Msg("Didn't get it", TC_MUTED);
        Sfx_Mg(MGS_MISS);
        Reward(1, 0);
        return;
    }
    sTrick = (s8)tr;
    sTrickT = 0;
    sTrickLv = (u8)lv;
    Express(EX_TRICK, 400);                         // (TrickDone ends it)
    snprintf(b, sizeof b, "%s!", gTrickName[tr]);
    Msg(b, TC_WHITE);
    if (tr == TRICK_JUMP)
        Hop(90);
}

static void TrickDone(void)
{
    int tr = sTrick, lv = sTrickLv;
    sTrick = -1;
    Daily_On(DAILY_TRICK);
    int learn = kPers[sPers].learn;
    char b[48];
    int hx, hy;
    HeadXY(&hx, &hy);
    if (!lv && (int)(Rnd() % 100) < 40 * learn / 100) {
        PetCare_SetTrick(sId, tr, 1);
        snprintf(b, sizeof b, "Learned %s", gTrickName[tr]);
        Msg(b, TC_GOLD);
        Sfx_Mg(MGS_PERFECT);
    } else if (lv && lv < 3 && (int)(Rnd() % 100) < (lv == 1 ? 14 : 6) * learn / 100) {
        PetCare_SetTrick(sId, tr, lv + 1);
        snprintf(b, sizeof b, "%s Lv %d", gTrickName[tr], lv + 1);
        Msg(b, TC_GOLD);
        Sfx_Mg(MGS_PERFECT);
    } else
        Sfx_Mg(MGS_GREAT);
    Express(sPers == PERS_PROUD ? EX_PROUD : EX_HAPPY, 60);
    for (int k = 0; k < 3; k++)
        Emote(sPers == PERS_PROUD ? EMO_SPARK : EMO_HEART, hx - 12 + k * 12, hy, 0, -2);
    Reward(6 + 2 * (u32)tr + 2 * (u32)lv, 3 + tr);
    DrawTricks();
    Save_RequestSoon();
}

// ------------------------------------------------------------------ dance

#define BEATS 16

static void RingDraw(int r, u8 c)
{
    if (r > 0)
        Text_Ring(PET_CX, FOOT_Y - 30, r, c);
}

static void DanceStart(void)
{
    sDancing = true;
    sBeat = 0;
    sHits = 0;
    sBeatT = (s16)(kPers[sPers].tempo * 2);
    sSinceBeat = 99;
    sTakeLast = true;
    sTakeNext = false;
    sRingR = 0;
    Express(EX_DANCE, 1000);
    Msg("Dance", TC_GOLD);
}

static void DanceEnd(void)
{
    RingDraw(sRingR, TC_CLEAR);
    sRingR = 0;
    sDancing = false;
    char b[32];
    snprintf(b, sizeof b, "Dance %d/%d", sHits, BEATS);
    Msg(b, sHits >= 12 ? TC_GREEN : TC_WHITE);
    if (sBeat >= BEATS)                             // (danced to the end)
        Daily_On(DAILY_DANCE);
    sMsgT = 300;                                    // (the score stays up a while; a tap now doesn't restart)
    PetCare_AddMood(sId, sHits);
    if (sHits >= 12)
        PetCare_AddBond(sId, 2);
    Express(sHits >= 12 ? (sPers == PERS_PROUD ? EX_PROUD : EX_HAPPY) : EX_IDLE, 70);
    Sfx_Mg(sHits >= 14 ? MGS_PERFECT : sHits >= 10 ? MGS_GREAT : sHits >= 6 ? MGS_GOOD : MGS_MISS);
    Reward((u32)sHits, sHits / 3);
    Save_RequestSoon();
}

static void DanceTap(void)
{
    bool next = sBeat < BEATS && sBeatT < sSinceBeat;  // nearer the coming beat than the last one
    int dt = next ? sBeatT : sSinceBeat;
    bool *taken = next ? &sTakeNext : &sTakeLast;
    if (*taken) {                                   // that beat has had its tap
        Boop(16);
        return;
    }
    *taken = true;                                  // (a miss spends it too: no tapping on every frame)
    int hx, hy;
    HeadXY(&hx, &hy);
    if (dt <= 9) {
        sHits++;
        Emote(dt <= 4 ? EMO_SPARK : EMO_NOTE, hx + (int)(Rnd() % 31) - 15, hy, 0, -2);
        Sfx_PlayPitch(SND_CURSOR, (u16)(dt <= 4 ? 1800 : 1500));
        Boop(40);
    } else {
        Emote(EMO_SWEAT, hx + 10, hy + 4, 0, 1);
        Sfx_Mg(MGS_MISS);
    }
}

static void DanceStep(void)
{
    const Pers *p = &kPers[sPers];
    sSinceBeat++;
    if (sSinceBeat == 10 && sBeat > 0 && !sTakeLast) {     // a beat went by without a tap
        int hx, hy;
        HeadXY(&hx, &hy);
        Emote(EMO_SWEAT, hx + 10, hy + 4, 0, 1);
    }
    if (--sBeatT <= 0) {
        if (sBeat >= BEATS) {                       // (the short wait after the last beat for a late tap)
            DanceEnd();
            return;
        }
        sBeat++;
        sTakeLast = sTakeNext;
        sTakeNext = false;
        sSinceBeat = 0;
        sBeatT = (s16)(sBeat == BEATS ? 12 : p->tempo);
        Hop(p->bounce * 2);
        sTiltTo = (sBeat & 1) ? (p->tilt > 8 ? 8 : p->tilt) : -(p->tilt > 8 ? 8 : p->tilt);   // a sway, a few degrees
        if (sPers == PERS_PLAYFUL && !(sBeat & 3))
            sFlip = !sFlip;
        Sfx_PlayPitch(SND_CURSOR, 1000);
    }
    int r = sBeat >= BEATS ? 0 : 10 + 26 * (sBeatT > p->tempo ? p->tempo : sBeatT) / p->tempo;   // closes on the beat
    if (r != sRingR) {
        RingDraw(sRingR, TC_CLEAR);
        RingDraw(r, sBeatT <= 9 ? TC_GOLD : TC_WHITE);
        sRingR = (u8)r;
    }
}

// ------------------------------------------------------------------ the pet each frame

static u8 IdleEx(void)
{
    if (sPers == PERS_LAZY && sIdle > 300)
        return EX_SLEEPY;
    if (PetCare_Mood(sId) < 96)
        return EX_SULKY;
    return EX_IDLE;
}

static void PetStep(void)
{
    // the spring
    sSqV += (-sSq * 36) / 256 - (sSqV * 40) / 256;
    sSq += sSqV;
    if (sSq > 80) sSq = 80;
    if (sSq < -80) sSq = -80;
    // the hop
    if (sHop > 0 || sHopV > 0) {
        sHop += sHopV / 2;
        sHopV -= 6;
        if (sHop <= 0) {
            sHop = 0;
            sSqV += sHopV < -40 ? 70 : 40;          // landing: a squash
            sHopV = 0;
        }
    }
    sTilt += (sTiltTo * 16 - sTilt) / 6;
    sX += (sXTo - sX) / 8;
    if (!sHeld || sTool != TOOL_PET) {
        sTiltTo = sTiltTo * 7 / 8;
        sXTo = sXTo * 7 / 8;
    }
    if (sFluff && !(sT & 7))
        sFluff--;
    if (sTrick >= 0 && sEx != EX_TRICK)             // (never left hanging)
        TrickDone();
    if (sExT && --sExT == 0)
        sEx = IdleEx();
    if (!sExT && sEx != IdleEx() && sEx != EX_DANCE)
        sEx = IdleEx();
    if (sIdle < 0xFFFF)
        sIdle++;

    u8 anim = ANIM_STAND;
    int frame = sT / 14, sx = 256, sy = 256, deg = 0, xo = 0;
    bool flip = sFlip;
    int hx, hy;
    HeadXY(&hx, &hy);
    switch (sEx) {
    case EX_IDLE:
        sy += Tri(sT, 120 + sPers * 12) / 64;       // breathing: about a pixel (slower for the calmer ones)
        if (sPers == PERS_PLAYFUL && sIdle > 120 && !(sT % 150))
            Hop(36);
        if (!(sT % 400) && sIdle > 200)             // looks around
            sFlip = !sFlip;
        {                                           // now and then its own second idle (the
            int every = 240 + sPers * 50, at = (sT + sId * 37) % every;  // catalog's stand1: a fidget, a glance)
            if (sIdle > 90 && at < 50 && SubGfx_PetFrames(PET_ANIM_X(PEXP_FIDGET))) {
                anim = PET_ANIM_X(PEXP_FIDGET);
                frame = at / 12;
            }
        }
        break;
    case EX_HAPPY:
        frame = sT / 10;
        if (SubGfx_PetFrames(PET_ANIM_X(PEXP_CHAT)) && ((sHeld && sOnPet) || (sT / 45) & 1)) {
            anim = PET_ANIM_X(PEXP_CHAT);           // its own happy (love) pose: held while it's being petted,
            frame = sT / 14;                        // now and then otherwise
        }
        if (!(sT % 30)) Hop(24);
        if (!(sT % 26)) Emote(EMO_HEART, hx + (int)(Rnd() % 21) - 10, hy, 0, -2);
        break;
    case EX_EXCITED:
        anim = ANIM_MOVE;
        frame = sT / 5;
        if (!(sT % 16)) Hop(34);
        if (sPers == PERS_PLAYFUL && !(sT % 24)) sFlip = !sFlip;
        if (!(sT % 20)) Emote(EMO_NOTE, hx + (int)(Rnd() % 25) - 12, hy, (int)(Rnd() % 3) - 1, -2);
        break;
    case EX_SLEEPY:
        frame = 0;
        if (SubGfx_PetFrames(PET_ANIM_X(PEXP_SLEEP))) {     // its own sleeping pose: just breathing
            anim = PET_ANIM_X(PEXP_SLEEP);
            sy += Tri(sT, 160) / 64;
        } else {                                    // (no sleeping pose) head down, a slow sway as it breathes
            sy += Tri(sT, 160) / 64 - 4;
            deg = (sFlip ? -5 : 5) + Tri(sT, 160) / 128;
        }
        if (!(sT % 50)) Emote(EMO_ZZZ, hx + (sFlip ? -10 : 10), hy, sFlip ? -1 : 1, -1);
        break;
    case EX_SULKY:
        frame = 0;
        flip = !sFlip;                              // turned away
        if (SubGfx_PetFrames(PET_ANIM_X(PEXP_SAD)))
            anim = PET_ANIM_X(PEXP_SAD);
        deg = flip ? -3 : 3;                        // head a little low
        if (!(sT % 90)) Emote(EMO_SWEAT, hx, hy + 6, 0, 1);
        break;
    case EX_DIZZY:
        anim = SubGfx_PetFrames(PET_ANIM_X(PEXP_WHAT)) ? PET_ANIM_X(PEXP_WHAT) : ANIM_HIT;   // a puzzled look
        deg = Tri(sT, 30) * 6 / 256;
        break;
    case EX_SHY:                                    // shrinks back: leans away, head turned down
        if (SubGfx_PetFrames(PET_ANIM_X(PEXP_SAD)))
            anim = PET_ANIM_X(PEXP_SAD);
        xo = sFlip ? -6 : 6;
        deg = sFlip ? 4 : -4;
        if (!(sT % 40)) Emote(EMO_SWEAT, hx + 12, hy + 4, 0, 1);
        break;
    case EX_PROUD:
        if (SubGfx_PetFrames(PET_ANIM_X(PEXP_PROUD)))
            anim = PET_ANIM_X(PEXP_PROUD);
        sy += 8;                                    // stands tall, chest out
        deg = sFlip ? 3 : -3;
        if (!(sT % 18)) Emote(EMO_SPARK, hx + (int)(Rnd() % 31) - 15, hy - 4, 0, -1);
        break;
    case EX_EAT:
        frame = (sExT / 9) & 1;                     // its own eating frames, in time with the chomps
        if (SubGfx_PetFrames(PET_ANIM_X(PEXP_EAT)))
            anim = PET_ANIM_X(PEXP_EAT);
        if (!(sExT % 9)) {                          // chomp: a nod into the food
            sTilt += (sFlip ? -1 : 1) * (sPers == PERS_GREEDY ? 72 : 48);
            sSqV += 20;
            Sfx_PlayPitch(SND_PICKUP, (u16)(800 + Rnd() % 200));
        }
        break;
    case EX_REFUSE:                                 // turns its head away, a little shake
        xo = Tri(sT, 10) * 2 / 256;
        deg = flip ? -4 : 4;
        if (SubGfx_PetFrames(PET_ANIM_X(PEXP_ANGRY)))
            anim = PET_ANIM_X(PEXP_ANGRY);
        break;
    case EX_DANCE:
        anim = SubGfx_PetFrames(PET_ANIM_X(PEXP_DANCE)) ? PET_ANIM_X(PEXP_DANCE) : ANIM_MOVE;
        frame = sDancing ? sBeat : sT / 6;          // a step a beat
        if (sPers == PERS_PROUD && sDancing && sBeatT > kPers[sPers].tempo / 2) {
            sy += 8;                                // a pose on each beat
            deg = sFlip ? 3 : -3;
        }
        break;
    case EX_TRICK: {
        int t = sTrickT++;
        switch (sTrick) {
        case TRICK_SIT:                             // its own sit; else settles back onto its haunches
            if (SubGfx_PetFrames(PET_ANIM_X(PEXP_SIT)) && t >= 4 && t < 46) {
                anim = PET_ANIM_X(PEXP_SIT);
            } else if (!SubGfx_PetFrames(PET_ANIM_X(PEXP_SIT))) {
                sSq += (40 - sSq) / 6;
                deg = (sFlip ? -1 : 1) * (t < 12 ? t / 2 : 6);
            }
            if (t == 46) Hop(30);
            if (t >= 60) TrickDone();
            break;
        case TRICK_JUMP:
            if (sHop > 0 && SubGfx_PetFrames(ANIM_JUMP)) anim = ANIM_JUMP;
            if (t >= 56 && sHop <= 0) TrickDone();
            break;
        case TRICK_SPIN: {                          // a hop and two turns in the air: it
            if (t == 0) Hop(64);                    // faces about every quarter, with a hint of the turn (never flat)
            int c = cosLerp(degreesToAngle(t * 12)) / 16;
            if (c < 0) { flip = !flip; c = -c; }
            sx = sx * (GIVE_LO + c * (256 - GIVE_LO) / 256) / 256;
            if (sHop > 0 && SubGfx_PetFrames(ANIM_JUMP)) {
                anim = ANIM_JUMP;
            } else {
                anim = ANIM_MOVE;
                frame = t / 5;
            }
            if (t >= 60 && sHop <= 0) TrickDone();
            break;
        }
        case TRICK_ROLL:
            if (SubGfx_PetFrames(PET_ANIM_X(PEXP_ROLL))) {  // its own roll frames as it travels
                if (t < 48) {
                    anim = PET_ANIM_X(PEXP_ROLL);
                    frame = t / 8;
                }
            } else {                                // eased: slow over, quick through, slow up
                int k = t < 48 ? t * 256 / 48 : 256, e = k * k * (768 - 2 * k) / 65536;
                deg = (sFlip ? -1 : 1) * (t < 48 ? e * 360 / 256 : 0);
            }
            xo = (sinLerp(degreesToAngle(t * 180 / 48 > 180 ? 180 : t * 180 / 48)) * 24) >> 12;
            if (sFlip) xo = -xo;
            if (t == 50) Hop(26);
            if (t >= 66) TrickDone();
            break;
        case TRICK_DEAD:
            if (t >= 8 && t < 74) {
                if (SubGfx_PetFrames(ANIM_DIE)) anim = ANIM_DIE;
                else {                              // tips over (eased), not snapped
                    int k = t - 8 < 12 ? (t - 8) * 256 / 12 : 256, e = k * k * (768 - 2 * k) / 65536;
                    deg = (sFlip ? -90 : 90) * e / 256;
                }
                if (t == 40) Emote(EMO_ZZZ, hx, hy + 12, 0, -1);
            }
            if (t == 74) Hop(60);
            if (t >= 90) TrickDone();
            break;
        case TRICK_DANCE:
            anim = SubGfx_PetFrames(PET_ANIM_X(PEXP_DANCE)) ? PET_ANIM_X(PEXP_DANCE) : ANIM_MOVE;
            frame = SubGfx_PetFrames(PET_ANIM_X(PEXP_DANCE)) ? t / 12 : t / 5;
            sTiltTo = (t / 12) & 1 ? 7 : -7;        // sways side to side on the beat (the tilt spring eases it)
            if (!(t % 12)) { Hop(30); Emote(EMO_NOTE, hx + ((t / 12) & 1 ? 14 : -14), hy, 0, -2); }
            if (t >= 72) TrickDone();
            break;
        default:
            TrickDone();
        }
        break;
    }
    }
    sx += sFluff / 3;                               // brushed fur: a little puffier
    sy += sFluff / 6;
    sx = sx * (256 + sSq / SQ_DIV) / 256;           // the spring: a little give, never flat
    sy = sy * (256 - sSq / SQ_DIV) / 256;
    sx = sx < GIVE_LO ? GIVE_LO : sx > GIVE_HI ? GIVE_HI : sx;
    sy = sy < GIVE_LO ? GIVE_LO : sy > GIVE_HI ? GIVE_HI : sy;
    SubGfx_Pet(anim, frame, PET_CX + sX / 16 + xo, FOOT_Y - sHop / 16, sx * sBase / 256, sy * sBase / 256,
               deg + sTilt / 16, flip, sHavePet);
}

// ------------------------------------------------------------------ page

static void DrawAll(void)
{
    DrawHeader();
    DrawColumn();
    DrawTools();
}

static void Open(void)
{
    Log("petcare: open, heap free %lu KB", (unsigned long)Log_HeapFreeKb());
    Ui_PagePanel();
    if (!Ui_BackdropDark("petcare") && !Ui_BackdropDark("petroom"))   // a bright living room, a rug
        Ui_Backdrop("parch");
    SubGfx_Acquire();
    Sfx_MgLoad(true);
    PetCare_Drift();
    sId = (s8)Companion_Active();
    sHavePet = false;
    sPers = (u8)PetCare_Personality(sId);
    memset(sEmo, 0, sizeof sEmo);
    sSq = sSqV = sHop = sHopV = sTilt = sTiltTo = sX = sXTo = 0;
    sFluff = 0;
    sFlip = false;
    sTrick = -1;
    sDrag = -1;
    sDancing = false;
    sHeld = false;
    sMsgT = 0;
    sT = 0;
    sIdle = 0;
    sTool = TOOL_PET;
    sSeed ^= (u32)REG_VCOUNT * 2654435761u + sId;
    DrawTools();                                    // (the tool icons' VRAM first, then the pet's frames)
    if (sId >= 0 && SubGfx_PetOpen(gCompanions[sId].mob, sId) > 0) {
        sHavePet = true;
        SubGfx_PetArt(&sArtTop, &sArtL, &sArtR);
        int h = 64 - sArtTop, w = sArtR - sArtL;     // its catalog art is near full size: ~1.4x
        sBase = h > 0 ? 76 * 256 / h : 320;
        if (w > 0 && w * sBase / 256 > 150) sBase = 150 * 256 / w;
        sBase = sBase < 256 ? 256 : sBase > 420 ? 420 : sBase;
        SubGfx_SetCell(CELL_COMB, ITEM_GROOMING_COMB, 0, 0, false);
        SubGfx_HideCell(CELL_COMB);
        Express(sPers == PERS_SHY && PetCare_Bond(sId) < 40 ? EX_SHY : EX_HAPPY, 50);
        Hop(40);
    }
    DrawAll();
    if (!sHavePet && sId >= 0)
        Msg("No room to show it", TC_MUTED);
}

static void Close(void)
{
    if (sDancing)
        RingDraw(sRingR, TC_CLEAR);
    sDancing = false;
    for (int i = 0; i < EMO_SLOTS; i++)
        SubGfx_Emote((u8)i, 0, 0, 0, false);
    SubGfx_Pet(0, 0, 0, 0, 256, 256, 0, false, false);
    SubGfx_DragEx(0, 0, 0, 256, 0, false);
    SubGfx_PetClose();
    SubGfx_TreeIconsFree();                         // the tool icons
    SubGfx_Release();
    Sfx_MgLoad(false);
    Save_RequestSoon();
    Log("petcare: close, heap free %lu KB", (unsigned long)Log_HeapFreeKb());
}

static void SetTool(int t)
{
    if (sDancing)
        DanceEnd();
    sTool = (u8)t;
    sDrag = -1;
    SubGfx_DragEx(0, 0, 0, 256, 0, false);
    TrailClear();
    DrawColumn();
    DrawTools();
    Sfx_Play(SND_CURSOR);
    if (t == TOOL_DANCE)
        DanceStart();
    else if (t == TOOL_FEED && sPers == PERS_GREEDY)
        Express(EX_EXCITED, 60);
}

static void Update(const UiTouch *t)
{
    sT++;
    if (!(sT % 3600)) {                             // a minute: the real-time drift
        PetCare_Drift();
        sDirty = 1;
    }
    if ((gUiNav & KEY_B) || Ui_BackHit(t)) {
        Ui_PopPage();
        return;
    }
    if (Ui_In(t->x, t->y, HOME_X - 2, HOME_Y - 2, 24, 24) && t->down) {
        UiCroft_OpenPets();
        return;
    }
    if (t->down && t->y >= TOOL_Y - 1 && t->x < 2 + TOOL_COUNT * 38) {
        int i = (t->x - 2) / 38;
        if (i >= 0 && i < TOOL_COUNT && sHavePet)
            SetTool(i);
        return;
    }
    if (!sHavePet) {
        EmoteStep();
        return;
    }
    if (sMsgT && --sMsgT == 0)
        MsgClear();

    // ---- touch
    if (t->down) {
        sHeld = true;
        sHeldT = 0;
        sTX0 = sLX = t->x;
        sTY0 = sLY = t->y;
        sOnPet = OnPet(t->x, t->y);
        sOnStage = t->x >= COL_W && t->y >= STAGE_Y0 && t->y < STAGE_Y1;
        sRub = sBrush = 0;
        sGN = 0;
        sSniffed = false;
        if (sTool == TOOL_FEED && t->x < COL_W) {   // a food from the tray
            int k = (t->y - TRAY_Y) / TRAY_P * 2 + (t->x >= 48);
            if (k >= 0 && k < sFoodN && t->y >= TRAY_Y) {
                sDrag = (s8)sFoodAt[k];
                SubGfx_SetCell(CELL_FOOD0 + k, kFood[sDrag].item, TRAY_X(k), TRAY_Y + k / 2 * TRAY_P, true);
                SubGfx_SetCell(CELL_FOOD0 + 6, kFood[sDrag].item, 0, 0, false);
                SubGfx_HideCell(CELL_FOOD0 + 6);
                Sfx_Mg(MGS_GRAB);
                if (sPers == PERS_GREEDY || kFood[sDrag].item == kFood[kPers[sPers].like].item)
                    Express(EX_EXCITED, 200);
            }
        } else if (sTool == TOOL_DANCE && sDancing && sOnStage) {
            DanceTap();
        } else if (sTool == TOOL_DANCE && !sDancing && sOnStage && !sMsgT) {
            DanceStart();
        } else if (sOnPet)
            TouchDown(t->x, t->y);
        if (sTool == TOOL_TRAIN && sOnStage && sTrick < 0) {
            sGX[0] = (u8)t->x;
            sGY[0] = (u8)t->y;
            sGN = 1;
        }
    } else if (t->held && sHeld) {
        sHeldT++;
        int dx = t->x - sLX, dy = t->y - sLY, d = abs(dx) + abs(dy);
        bool on = OnPet(t->x, t->y);
        if (sTool == TOOL_BRUSH) {
            SubGfx_DragEx(CELL_COMB, t->x + 6, t->y - 4, 384, sFlip ? 30 : -30, true);
            if (on && d) {
                sRub += d;
                if (sRub >= 18) {
                    sRub -= 18;
                    BrushTick(dx);
                }
            }
        } else if (sTool == TOOL_PET) {
            if (on && d) {
                sRub += d;
                if (sRub >= 26) {
                    sRub -= 26;
                    RubTick(t->x, t->y);
                }
            }
        } else if (sTool == TOOL_FEED && sDrag >= 0) {
            SubGfx_DragEx(CELL_FOOD0 + 6, t->x, t->y, 384, 0, true);
            int mx, my;
            MouthXY(&mx, &my);
            if (!sSniffed && abs(t->x - mx) < 30 && abs(t->y - my) < 30) {
                sSniffed = true;                    // it leans in for a sniff
                sSqV -= 30;
                Sfx_Mg(MGS_SNIFF);
                sTiltTo = sFlip ? -8 : 8;
            }
        } else if (sTool == TOOL_TRAIN && sGN > 0 && sGN < GMAX && d >= 3) {
            int cx = t->x < COL_W ? COL_W : t->x, cy = t->y < STAGE_Y0 + 13 ? STAGE_Y0 + 13 : t->y > TOOL_Y - 3 ? TOOL_Y - 3 : t->y;
            Text_Line(sGX[sGN - 1], sGY[sGN - 1], cx, cy, TC_GOLD);
            sGX[sGN] = (u8)cx;
            sGY[sGN] = (u8)cy;
            sGN++;
        }
        if (d) {
            sLX = t->x;
            sLY = t->y;
            sIdle = 0;
        }
    } else if (sHeld && !t->held) {
        sHeld = false;
        if (sTool == TOOL_BRUSH)
            SubGfx_DragEx(CELL_COMB, 0, 0, 256, 0, false);
        if (sTool == TOOL_FEED && sDrag >= 0)
            FeedDrop(sLX, sLY);
        if (sTool == TOOL_TRAIN && sGN > 0) {
            int len = abs(sLX - sTX0) + abs(sLY - sTY0);
            TrailClear();
            if (sGN >= 4 || len >= 20)
                TrickStart(Classify());
            sGN = 0;
        }
    }
    if (sDancing)
        DanceStep();
    PetStep();
    EmoteStep();
    if (sDirty) {
        sDirty = 0;
        DrawHeader();
        if (sTool != TOOL_TRAIN && sDrag < 0)       // (its needs are on the second card)
            DrawColumn();
    }
}

const UiPageDef gPagePetCare = { Open, Update, Close, NULL, true };
