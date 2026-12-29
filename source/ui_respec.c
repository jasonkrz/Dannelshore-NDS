// The Memory Keeper:
// talking to her opens this page. She stands by her open book
// (tools/stable_art.py): a page each, its price under its button, which pays on the second tap ("Sure?"); then the ink lifts
// off that page and it is written anew.
//   Ability points  every assigned AP back to spend (player.c Player_ApReset)
//   Skills the
//                   class's own skills back to 0 (SP, skill.c Skill_RespecSp) and the subclass with its talent points
//                   (talent.c Talent_Reset), together
// her Class row is gone.
// A class change is the Class Change Writ (Grist, Bouffon's Curios; tools/class_writ_2026_12_11.py): used from the
// Bag it opens gPageClassWrit below, a different class at the same level (player.c Player_SetClass: skills, talents
// and gear it can't use reset), from Lv 10, not for Beginners (the Academy's trainers teach the first class). It
// offers only the classes a trainer would teach this hero now (trainers.json: the level, Brann's talk on the
// classes), and the Writ is spent on the confirmed change only.
#include <stdio.h>
#include <string.h>

#include "croft.h"
#include "drops.h"
#include "inventory.h"
#include "npc.h"
#include "folk.h"
#include "player.h"
#include "recall.h"
#include "save.h"
#include "skill.h"
#include "sfx.h"
#include "subgfx.h"
#include "talent.h"
#include "text.h"
#include "trainer.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define CLASS_MIN_LEVEL 10
#define SURE_CLASS 100                  // UiSure keys: a page, SURE_CLASS + a class
#define FOOT_Y   173
#define PG_W     80                     // a page of the book
#define PG_X(r)  ((r) ? 168 : 85)
#define PG_Y     66
#define RST_Y    131
#define PAST_X   62
#define PAST_W   132
#define LIFT_T   46                     // frames: the ink lifting, then a line written every 7
#define LINE_T   7

enum { R_AP, R_SKILLS, R_COUNT };
extern const UiPageDef gPagePast;
static s8 sLiftOf = -1;                 // the page whose ink lifts, -1 none
static u8 sLiftT;
static u16 sTick;

static u16 ApAssigned(void) { return (u16)(AP_PER_LEVEL * (gPlayer.level - 1) - Player_ApFree()); }

static u32 Cost(int r)
{
    switch (r) {
    case R_AP:     return ApAssigned() ? Player_ApResetCost() : 0;
    default:       return Skill_RespecCost() + Talent_RespecCost();
    }
}

// the classes the Writ may change to: what a trainer would teach this hero now (Trainer_Open: the trainer's
// level, Brann's talk on the classes; Tam's Homesteader from Lv 30), not the Beginner, not the current one
static int Choices(u8 *out)
{
    bool open[CLASS_COUNT] = { false };
    for (int t = 0; t < TRAINER_COUNT; t++) {
        if (!Trainer_Open(t))
            continue;
        u8 cl[TRAINER_MAX_CLASSES];
        int k = Trainer_Classes(t, cl);
        for (int i = 0; i < k; i++)
            open[cl[i]] = true;
    }
    int n = 0;
    for (u8 c = 0; c < CLASS_COUNT; c++)
        if (open[c] && c != CLASS_BEGINNER && c != gPlayer.classId)
            out[n++] = c;
    return n;
}

typedef struct { const char *k; char v[14]; } Line;

static u16 Base(int i)                                  // the class's own STR..LUK, before any point
{
    const ClassData *c = &gClasses[gPlayer.classId];
    for (u8 k = 0; k < c->baseCount; k++)
        if (c->base[k].stat == STAT_STR + i)
            return (u16)c->base[k].value;
    return 0;
}

static int Lines(int r, Line *l)                        // what that page says now
{
    static const char *const kStat[4] = { "STR", "DEX", "INT", "LUK" };
    int n = 0;
    if (r == R_AP) {                                    // the two stats most points went into (none: the class's own two)
        const ClassData *c = &gClasses[gPlayer.classId];
        int a = c->apStat[0] - STAT_STR, b = c->apStat[1] - STAT_STR;
        if (a == b)
            b = (a + 1) & 3;
        for (int i = 0; i < 4; i++) {
            int up = gPlayer.baseStat[i] - Base(i);
            if (i == a || i == b)
                continue;
            int ua = gPlayer.baseStat[a] - Base(a), ub = gPlayer.baseStat[b] - Base(b);
            if (up > ua || up > ub) {
                if (ua < ub)
                    a = i;
                else
                    b = i;
            }
        }
        if (a > b) {
            int t = a;
            a = b;
            b = t;
        }
        l[n].k = kStat[a], snprintf(l[n++].v, sizeof l->v, "%u", gPlayer.baseStat[a]);
        l[n].k = kStat[b], snprintf(l[n++].v, sizeof l->v, "%u", gPlayer.baseStat[b]);
        l[n].k = "Assigned", snprintf(l[n++].v, sizeof l->v, "%u", ApAssigned());
        l[n].k = "Free", snprintf(l[n++].v, sizeof l->v, "%u", Player_ApFree());
        return n;
    }
    u8 sp = Talent_SpecIdx();
    l[n].k = sp != 0xFF ? gSpecs[sp].name : "No subclass", l[n++].v[0] = 0;
    l[n].k = "Skill", snprintf(l[n++].v, sizeof l->v, "%u/%u", Skill_SpSpent(), Skill_SpSpent() + Skill_SpFree());
    if (Talent_Points())                                // (none before Lv 20)
        l[n].k = "Talent", snprintf(l[n++].v, sizeof l->v, "%u/%u", Talent_Spent(), Talent_Spent() + Talent_Left());
    return n;
}

static void DrawPage(int r, int lines)                  // the first so many lines of it; all of them: the button too
{
    char b[32];
    int x = PG_X(r), y = PG_Y + 17;
    Line l[4];
    int n = Lines(r, l);
    Text_FillRect(x - 2, PG_Y - 1, PG_W + 3, 102, TC_CLEAR);
    Text_SetFlat(true);
    Text_DrawCentered(x + PG_W / 2, PG_Y + 1, r == R_AP ? "Stats" : "Skills", PC_BRASS);
    Text_FillRect(x + 3, PG_Y + 14, PG_W - 6, 1, PC_FOLD);
    for (int i = 0; i < n && i < lines; i++, y += 11)
        if (r == R_SKILLS && !i) {
            bool small = Text_Width(l[i].k) > PG_W - 4;
            Text_SetSmall(small);
            Text_DrawCentered(x + PG_W / 2, y + (small ? 3 : 0), l[i].k, gPlayer.classId != CLASS_BEGINNER && Talent_SpecIdx() != 0xFF ? PC_INK : TC_MUTED);
            Text_SetSmall(false);
            y += 2;
        } else {
            Text_Draw(x + 5, y, l[i].k, TC_MUTED);
            bool small = strchr(l[i].v, '/');           // ("100/100" in the full font touches its name)
            Text_SetSmall(small);
            Text_DrawRight(x + PG_W - 5, y + (small ? 3 : 0), l[i].v, PC_INK);
            Text_SetSmall(false);
        }
    Text_SetFlat(false);
    if (lines < 5)
        return;
    u32 cost = Cost(r);
    bool sure = UiSure_On((u32)r), can = cost && cost <= gPlayer.meso;
    Part_Button(x + 8, RST_Y, PG_W - 16, sure ? "Sure?" : "Reset", can, sure ? PC_WAX : 0);
    Focus_Add(x + 8, RST_Y, PG_W - 16, 15);
    Text_SetFlat(true);
    if (!cost)
        Part_SmallC(x + PG_W / 2, RST_Y + 18, "Nothing spent", TC_MUTED);
    else {
        char m[20];
        Ui_FormatThousands(m, sizeof m, cost);
        snprintf(b, sizeof b, "%s meso", m);
        Part_SmallC(x + PG_W / 2, RST_Y + 18, b, can ? PC_INK : PC_WAX);
        b[0] = 0;
        if (!can)
            snprintf(b, sizeof b, "Not enough meso");
        else if (r == R_SKILLS && Talent_RespecStep() > 1)      // (R6)
            snprintf(b, sizeof b, "x%u this week", Talent_RespecStep());
        Part_SmallC(x + PG_W / 2, RST_Y + 27, b, can ? TC_MUTED : PC_WAX);
    }
    Text_SetFlat(false);
}

static void Draw(void)
{
    char b[24];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    int k = Npc_Keeper(NPC_OPENS_RESPEC);
    Text_Draw(8, 43, k < 0 ? "The Memory Keeper" : gNpcs[k].name, TC_GOLD);
    Focus_Begin();
    for (int r = 0; r < R_COUNT; r++)
        DrawPage(r, 9);
    RecallDef past[RECALL_MAX];
    int won = Recall_List(past), left = 0;
    for (int i = 0; i < won; i++)
        left += !Recall_Today(&past[i]);
    if (won) {
        Part_Button(PAST_X, FOOT_Y, PAST_W, "", true, 0);
        Text_Draw(PAST_X + 5, FOOT_Y + 1, "Past battles", TC_WHITE);
        snprintf(b, sizeof b, "%d left", left);
        Text_DrawRight(PAST_X + PAST_W - 5, FOOT_Y + 1, b, left ? TC_GOLD : PC_FOLD);
        Focus_Add(PAST_X, FOOT_Y, PAST_W, 15);
    }
    Part_Button(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, TC_RED);
    Focus_Add(UI_BACKP_X, FOOT_Y, UI_BACKP_W, 15);
    Focus_Draw();
}

static void Flame(int t)                                // the candle's, a new shape every 6th frame
{
    static const char kF[4][9][8] = {
        { "...o...", "...o...", "..oo...", "..oyo..", ".oyyo..", ".oywyo.", ".oywyo.", "..ywo..", "...y..." },
        { "....o..", "...oo..", "...oo..", "..oyo..", "..oyyo.", ".oywyo.", ".oywyo.", "..ywo..", "...y..." },
        { ".......", "...o...", "...oo..", "..oyo..", "..yyo..", ".oywyo.", ".oywyo.", "..owy..", "...y..." },
        { "..o....", "..oo...", "..oo...", "..oyo..", ".oyyo..", ".oywyo.", ".oywyo.", "..ywo..", "...y..." },
    };
    Text_FillRect(8, 136, 8, 10, TC_CLEAR);
    for (int y = 0; y < 9; y++)
        for (int x = 0; x < 7; x++) {
            char c = kF[t / 6 & 3][y][x];
            if (c != '.')
                Text_FillRect(9 + x, 136 + y, 1, 1, c == 'o' ? PC_BRASS : c == 'y' ? TC_GOLD : TC_WHITE);
        }
    Text_FillRect(12, 145, 1, 1, PC_DARK);              // the wick
}

static void Lift(void)                                  // the ink off the page, then a line at a time
{
    int r = sLiftOf, x = PG_X(r);
    sLiftT++;
    if (sLiftT > LIFT_T) {
        int k = (sLiftT - LIFT_T) / LINE_T;
        if (k > 4) {
            sLiftOf = -1;
            Draw();
        } else if ((sLiftT - LIFT_T) % LINE_T == 0 || sLiftT == LIFT_T + 1)
            DrawPage(r, k);
        return;
    }
    Text_FillRect(x - 2, PG_Y - 1, PG_W + 3, 102, TC_CLEAR);
    u32 q = 0x2545F491u;
    for (int i = 0; i < 110; i++) {                     // flecks of ink: each leaves when its line does, drifts and rises
        q = q * 1664525u + 1013904223u;
        int x0 = (int)(q >> 8 & 0xFF) * (PG_W - 8) >> 8, y0 = (int)(q >> 16 & 0xFF) * 62 >> 8, t = sLiftT - (int)(q >> 25 & 15);
        if (t < 0)
            t = 0;
        int y = y0 - t * t / 24, dx = ((t + (int)(q >> 4 & 7)) >> 2 & 3) - 1;
        if (y < 0 || t > 40)
            continue;
        Text_FillRect(x + 4 + x0 + (t ? dx : 0), PG_Y + 16 + y - 14, 1 + (int)(q >> 29 & 1), 1,
                      t < 12 ? PC_INK : t < 26 ? PC_BRASS : TC_GOLD);
    }
}

static void Stand(void)                                 // she stands behind her table
{
    SubGfx_StageDraw(ANIM_STAND, sTick / 12, 49, 160);
}

static void Look(const char *art)
{
    SubGfx_Acquire();
    Ui_PagePanel();
    Part_Swap();
    Ui_Backdrop(art);
    Text_SetPostLook();
    Focus_Reset();
    UiSure_Clear();
    sTick = 0;
}

static void Open(void)
{
    Look("memory_study");
    sLiftOf = -1;
    int k = Npc_Keeper(NPC_OPENS_RESPEC);
    SubGfx_StageSet(k < 0 ? "npcs/memory_keeper.bin" : gNpcs[k].file, 110, 96);
    SubGfx_StageClip(78);
    Stand();
    Draw();
    Flame(0);
}

static void Close(void)
{
    SubGfx_StageEnd();
    Text_SetShop(false);
    SubGfx_Release();
    Npc_EndTalk();
}

static void PayRow(int r)
{
    bool ok = false;
    switch (r) {
    case R_AP:
        ok = Player_ApReset();
        if (ok)                             // (auto-assign would put them straight back the same way)
            gManualAp = true;
        break;
    case R_SKILLS:                          // both together: the price checked first, then each takes its share
        if (Cost(R_SKILLS) > gPlayer.meso)
            return;
        ok = Skill_RespecSp();
        ok = Talent_Reset() || ok;
        if (ok)
            Talent_RespecCounted();             // (R6) the next one costs a step more
        break;
    }
    if (!ok)
        return;
    Ui_HeaderDirty();
    Sfx_Play(SND_CONFIRM);
    sLiftOf = (s8)r;
    sLiftT = 0;
}

static bool sKeeper;                    // opened at the Memory Keeper, who has two lines on each (content/keeper_lines.json)

static void Update(const UiTouch *t)
{
    sTick++;
    Stand();
    if (sTick % 6 == 0)
        Flame(sTick);
    if (sLiftOf >= 0) {
        if (!t->down && !(gUiNav & KEY_A)) {
            Lift();
            return;
        }
        sLiftOf = -1;                                   // a press: written already
        Draw();
        Flame(sTick);
        return;
    }
    UiTouch press = *t;
    int f = gUiNav ? Focus_Nav(gUiNav, &press) : FOCUS_NONE;
    if (UiSure_Lapsed() || f == FOCUS_MOVED) {
        Draw();
        Flame(sTick);
    }
    if (f == FOCUS_PRESS)
        t = &press;
    if (!t->down)
        return;
    if (Ui_In(t->x, t->y, UI_BACKP_X, FOOT_Y - 2, UI_BACKP_W, 20)) {
        Ui_Back();
        return;
    }
    RecallDef past[RECALL_MAX];
    if (Ui_In(t->x, t->y, PAST_X, FOOT_Y - 2, PAST_W, 20) && Recall_List(past)) {
        sKeeper = true;
        Ui_PushPage(&gPagePast);
        return;
    }
    for (int r = 0; r < R_COUNT; r++) {
        if (!Ui_In(t->x, t->y, PG_X(r) + 6, RST_Y - 3, PG_W - 12, 22) || !Cost(r) || Cost(r) > gPlayer.meso)
            continue;
        if (UiSure_Tap((u32)r))
            PayRow(r);
        if (sLiftOf < 0) {                              // (the new page waits for the ink to lift)
            Draw();
            Flame(sTick);
        } else
            Lift();
        return;
    }
}

const UiPageDef gPageRespec = { Open, Update, Close, NULL, false, true };

// ---- Past battles (recall.c): the Memory Keeper's third row, and Leira's own page ----
// one boss at a time: arrows (or the D-pad) either side of it, A or Fight to go.
#define PB_ARR_Y  86
#define PB_ARR_W  26
#define PB_ARR_H  32
#define PB_ARR_L  6
#define PB_ARR_R  (256 - PB_ARR_L - PB_ARR_W)
#define PB_CARD_X (sKeeper ? 8 : 26)
#define PB_CARD_Y (sKeeper ? 122 : 141)
#define PB_CARD_W (sKeeper ? 240 : 204)
#define PB_CARD_H (sKeeper ? 50 : 31)
#define PB_LINES  (sKeeper ? 19 : 0)    // they push the rows under the name down
#define PB_FOOT   (PB_CARD_Y - 1)                   // the boss's feet; up to PB_TALL, so its head stays under the bar
#define PB_TALL   (sKeeper ? 59 : 78)
#define PB_LOW    (sKeeper ? 43 : 24)                    // a tall one's feet may be this far behind the card
#define PB_GO_X   70
#define PB_GO_W   116
static u8 sPastAt;                      // the one shown (kept: the next visit opens on it)
static bool sPastUp;                    // it has a picture

static void KeeperSays(MobId s)
{
    const char *t = NULL;
    for (int i = 0; i < KEEPER_LINE_COUNT; i++)
        if (gKeeperLines[i].species == s)
            t = gKeeperLines[i].text;
    if (!t)
        return;
    char a[96];
    int cut = 0;
    Text_SetSmall(true);
    for (int i = 0; t[i] && i < (int)sizeof a - 1; i++) {   // the first line: as many words as fit
        a[i] = t[i];
        a[i + 1] = 0;
        if (!t[i + 1] && Text_Width(a) <= PB_CARD_W - 12)
            cut = i + 1;
        else if (t[i + 1] == ' ' && Text_Width(a) <= PB_CARD_W - 12)
            cut = i + 1;
    }
    Text_SetSmall(false);
    a[cut] = 0;
    Part_SmallC(128, PB_CARD_Y + 13, a, PC_INK);
    if (t[cut])
        Part_SmallC(128, PB_CARD_Y + 22, t + cut + 1, PC_INK);
}

static void PastDraw(void)
{
    char b[64];
    RecallDef p[RECALL_MAX];
    int n = Recall_List(p);
    if (sPastAt >= n)
        sPastAt = 0;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Text_Draw(8, 43, "Past battles", TC_GOLD);
    Part_Button(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, TC_RED);
    if (!n)
        return;
    const RecallDef *d = &p[sPastAt];
    bool today = Recall_Today(d);
    snprintf(b, sizeof b, "%d/%d", sPastAt + 1, n);
    Text_DrawRight(248, 43, b, PC_PAPER);
    if (n > 1)
        for (int k = 0; k < 2; k++) {
            int x = k ? PB_ARR_R : PB_ARR_L;
            Part_Plate(x, PB_ARR_Y, PB_ARR_W, PB_ARR_H, PC_WOOD, TC_GOLD);
            for (int c = 0; c < 8; c++)                 // a solid arrowhead, a column at a time
                Text_FillRect(x + PB_ARR_W / 2 + (k ? 3 - c : c - 4), PB_ARR_Y + PB_ARR_H / 2 - c, 1, 2 * c + 1, TC_GOLD);
        }
    Part_Paper(PB_CARD_X, PB_CARD_Y, PB_CARD_W, PB_CARD_H);
    Text_FillRect(PB_CARD_X + 4, PB_CARD_Y + 2, PB_CARD_W - 8, PB_CARD_H - 4, PC_PAPER);  // (no fibres between the words)
    Text_SetFlat(true);
    Text_DrawCentered(128, PB_CARD_Y, gMobNames[d->species], PC_INK);
    if (sKeeper)
        KeeperSays(d->species);
    int own = 0, all = 0;                               // its outfit (tools/boss_outfits_2026_12_23.py): found so far
    const MobDrops *dr = &gMobDrops[d->species];
    for (int i = 0; i < dr->tier[0].count; i++) {
        u16 it = gDropEntries[dr->tier[0].first + i].item;
        if (gItems[it].type == ITYPE_EQUIP) {
            all++;
            own += !Drops_Missing(it);
        }
    }
    snprintf(b, sizeof b, "Lv %d, %s", Recall_Level(d), gLevels[d->level].name);
    Part_SmallC(128, PB_CARD_Y + 13 + PB_LINES, b, TC_MUTED);
    char part[3][28] = { "", "", "" };                  // its outfit, the best time (tenths of a second), the day's pay
    u8 ink[3] = { own == all ? TC_GREEN : TC_MUTED, PC_INK, today ? TC_MUTED : PC_BRASS };
    u32 best = Recall_Best(d);
    if (all)
        snprintf(part[0], sizeof part[0], "Outfit %d/%d", own, all);
    if (best)
        snprintf(part[1], sizeof part[1], "Best %lu:%02lu.%lu", (unsigned long)(best / 600), (unsigned long)(best / 10 % 60),
                 (unsigned long)(best % 10));
    if (today)
        snprintf(part[2], sizeof part[2], "Talismans paid today");
    else
        snprintf(part[2], sizeof part[2], "%d Talismans", RECALL_TAL);
    Text_SetSmall(true);
    int w = -10;
    for (int i = 0; i < 3; i++)
        w += part[i][0] ? Text_Width(part[i]) + 10 : 0;
    for (int i = 0, x = 128 - w / 2; i < 3; i++)
        if (part[i][0]) {
            Text_Draw(x, PB_CARD_Y + 22 + PB_LINES, part[i], ink[i]);
            x += Text_Width(part[i]) + 10;
        }
    Text_SetSmall(false);
    Text_SetFlat(false);
    Part_Button(PB_GO_X, FOOT_Y, PB_GO_W, today ? "Won today" : "Fight", !today, today ? 0 : TC_GREEN);
}

static s16 sPastFoot;

// (Y to "the boss answers") Fight pressed: he plays his own attack once, then the battle; a press skips it
static u8 sBlow;                        // the step of it that lands; 0 = he isn't answering
static u8 sAnsStep, sAnsTick, sHeadroom;

static bool AnswerBegin(MobId s)        // false: nothing to play (no such art, or no memory for more than one frame)
{
    int n = sPastUp ? SubGfx_StageSteps(ANIM_ATTACK) : 0;
    if (n < 2)
        return false;
    sBlow = n < 4 ? 1 : s == MOB_MAGNUS_BOSS || s == MOB_MAGNUS_LAST ? 4 : 3;       // (picked by eye, all ten of them)
    if (SubGfx_StagePace())
        sBlow = (u8)SubGfx_StagePace();                 // the Fey Druid lifts first, and sinks after
    sHeadroom = s == MOB_VALDEROTH_BOSS || s == MOB_KING_AUGUST_BOSS ? 72 : 62;     // (a crumb of the slash hangs over his head there)
    sAnsStep = sAnsTick = 0;
    Sfx_PlayPitch(SND_CAST, 640);                       // (a boss's cast in the fight sounds like this)
    return true;
}

static bool Answering(void)             // a frame of it; false: done
{
    bool lift = SubGfx_StagePace() > 0;                 // the Fey Druid dips before she rises, or her head is under the title bar
    int n = SubGfx_StageSteps(ANIM_ATTACK);
    int hold = sAnsStep + 1 == sBlow ? 18 : sAnsStep == sBlow ? 9 : sAnsStep + 1 == n ? 12 : !lift ? 7 : sAnsStep ? 5 : 10;     // drawn back a while, then the blow
    if (sAnsTick++ >= hold) {
        sAnsTick = 1;
        if (++sAnsStep >= n)
            return false;
        if (sAnsStep == sBlow)
            Sfx_PlayPitch(SND_SWING_HEAVY, 760);
    }
    SubGfx_StageTop(sAnsStep == sBlow ? sHeadroom : 62);
    int dip = !lift ? 0 : sAnsStep ? 30 : sAnsTick * 3;
    SubGfx_StageDraw(ANIM_ATTACK, sAnsStep, 128, sPastFoot + dip);
    return true;
}

static void PastGo(void)
{
    RecallDef p[RECALL_MAX];
    int n = Recall_List(p);
    sBlow = 0;
    if (sPastAt >= n || Recall_Today(&p[sPastAt]))
        return;
    RecallDef d = p[sPastAt];
    Ui_GoHome();
    Npc_EndTalk();
    Recall_Go(&d);
}

static void PastShow(void)              // that boss's picture
{
    RecallDef p[RECALL_MAX];
    int n = Recall_List(p);
    sTick = 0;
    sPastUp = sPastAt < n && SubGfx_StageSet(gMobFiles[p[sPastAt].species], 128, PB_TALL + PB_LOW);
    int over = sPastUp ? SubGfx_StageHigh() - PB_TALL : 0;  // higher than the hall is: it stands nearer, its feet behind the card
    sPastFoot = (s16)(PB_FOOT + (over > 0 ? over : 0));
    if (sPastUp)
        SubGfx_StageDraw(ANIM_STAND, 0, 128, sPastFoot);
}

static void PastOpen(void)
{
    Look("memory_ring");
    sBlow = 0;
    SubGfx_StageTop(62);                // (under the title's brass edge)
    PastDraw();
    PastShow();
}

static void PastStep(int by)
{
    RecallDef p[RECALL_MAX];
    int n = Recall_List(p);
    if (n < 2)
        return;
    sPastAt = (u8)((sPastAt + n + by) % n);
    Sfx_Play(SND_MENU_OPEN);
    PastDraw();
    PastShow();
}

static void PastUpdate(const UiTouch *t)
{
    u32 k = keysDown();
    bool go = (k & KEY_A) != 0;
    if (sBlow) {
        if (t->down || (k & (KEY_A | KEY_B | KEY_START)) || !Answering())
            PastGo();
        return;
    }
    sTick++;
    if (sPastUp)
        SubGfx_StageDraw(ANIM_STAND, sTick / 11, 128, sPastFoot);
    if (k & (KEY_LEFT | KEY_RIGHT)) {
        PastStep(k & KEY_RIGHT ? 1 : -1);
        return;
    }
    if (k & KEY_B) {
        Ui_Back();
        return;
    }
    if (t->down) {
        if (Ui_In(t->x, t->y, UI_BACKP_X, FOOT_Y - 2, UI_BACKP_W, 20)) {
            Ui_Back();
            return;
        }
        if (Ui_In(t->x, t->y, 0, PB_ARR_Y - 12, 44, PB_ARR_H + 24)) { PastStep(-1); return; }
        if (Ui_In(t->x, t->y, 212, PB_ARR_Y - 12, 44, PB_ARR_H + 24)) { PastStep(1); return; }
        go = Ui_In(t->x, t->y, PB_GO_X, FOOT_Y - 2, PB_GO_W, 20);
    }
    RecallDef p[RECALL_MAX];
    int n = Recall_List(p);
    if (!go || sPastAt >= n || Recall_Today(&p[sPastAt]))
        return;
    if (!AnswerBegin(p[sPastAt].species)) {
        PastGo();
        return;
    }
    Text_FillRect(0, 60, 256, 132, TC_CLEAR);           // his card, the arrows, the buttons: out of his way
    Answering();
}

static void PastClose(void)
{
    sKeeper = false;
    SubGfx_StageEnd();
    Text_SetShop(false);
    SubGfx_Release();
    Npc_EndTalk();
}

const UiPageDef gPagePast = { PastOpen, PastUpdate, PastClose, NULL, true };

// ---- the Class Change Writ: a banner a class; the chosen one, then Change, then "Sure?" ----
#define BN_X(k)  (6 + (k) % 4 * 64)     // (tools/stable_art.py class_hall)
#define BN_Y(k)  (66 + (k) / 4 * 48)
#define BN_W     52
#define BN_H     45
#define BN_COUNT 8
#define CHG_X    130
#define CHG_W    63
static const u8 kBanner[BN_COUNT] = { CLASS_BARBARIAN, CLASS_DRUID, CLASS_SAMURAI, CLASS_HUNTER, CLASS_MOB, CLASS_NECROMANCER,
                                      CLASS_HOMESTEADER, CLASS_TINKERER };
static s8 sPick;                        // the banner chosen, -1 none

static bool Open_(int k)                                // a class the Writ may change to
{
    u8 ch[CLASS_COUNT];
    int n = Choices(ch);
    for (int i = 0; i < n; i++)
        if (ch[i] == kBanner[k])
            return true;
    return false;
}

static void WritDraw(void)
{
    char b[48];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Text_Draw(8, 43, "Change class", TC_GOLD);
    snprintf(b, sizeof b, "Lv %u stays", gPlayer.level);
    Text_DrawRight(248, 43, b, PC_PAPER);
    Focus_Begin();
    for (int k = 0; k < BN_COUNT; k++) {
        int x = BN_X(k), y = BN_Y(k);
        bool now = kBanner[k] == gPlayer.classId, open = Open_(k);
        Text_FillRect(x, y + 34, BN_W, 10, PC_DARK);    // the name on a dark strip under the emblem
        Text_FillRect(x, y + 34, BN_W, 1, open ? PC_BRASS : PC_WOOD);
        Part_SmallC(x + BN_W / 2, y + 36, now ? "Yours now" : gClasses[kBanner[k]].name, open ? TC_WHITE : now ? TC_GOLD : TC_MUTED);
        if (open) {
            Focus_Add(x, y, BN_W, BN_H - 4);
            if (sPick == k)
                for (int e = 0; e < 2; e++) {
                    int l = x - 4 - e, u = y - 1 - e, w = BN_W + 8 + 2 * e, h = BN_H + 1 + 2 * e;
                    u8 c = e ? PC_DARK : TC_GOLD;
                    Text_FillRect(l, u, w, 1, c);
                    Text_FillRect(l, u + h - 1, w, 1, c);
                    Text_FillRect(l, u, 1, h, c);
                    Text_FillRect(l + w - 1, u, 1, h, c);
                }
        }
    }
    Part_Small(6, 162, "Skills, talents and stats start over.", PC_PAPER);      // (player.c Player_SetClass)
    Part_SmallR(250, 162, "Unfit gear: to the bag", PC_PAPER);
    snprintf(b, sizeof b, "Class Change Writ x%lu", (unsigned long)Inv_Count(ITEM_CLASS_WRIT));
    Part_Small(6, 177, b, TC_GOLD);
    bool sure = sPick >= 0 && UiSure_On(SURE_CLASS + kBanner[sPick]);
    Part_Button(CHG_X, FOOT_Y, CHG_W, sure ? "Sure?" : "Change", sPick >= 0, sPick >= 0 ? sure ? TC_RED : TC_GREEN : 0);
    Focus_Add(CHG_X, FOOT_Y, CHG_W, 15);
    Part_Button(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, TC_RED);
    Focus_Add(UI_BACKP_X, FOOT_Y, UI_BACKP_W, 15);
    Focus_Draw();
}

static void WritOpen(void)
{
    Look("class_hall");
    for (int k = 0; k < BN_COUNT; k++)                  // a closed class hangs in the dark: its alcove has a palette of its own
        if (!Open_(k))
            for (int i = 1; i < 16; i++) {
                u16 c = BG_PALETTE_SUB[(k + 1) * 16 + i];
                int r = c & 31, g = c >> 5 & 31, bl = c >> 10 & 31, y = (r + 2 * g + bl) / 4;
                BG_PALETTE_SUB[(k + 1) * 16 + i] = RGB15((r + y) * 5 / 24, (g + y) * 5 / 24, (bl + y) * 6 / 24);
            }
    sPick = -1;
    WritDraw();
}

static void WritUpdate(const UiTouch *t)
{
    UiTouch press = *t;
    int f = gUiNav ? Focus_Nav(gUiNav, &press) : FOCUS_NONE;
    if (UiSure_Lapsed() || f == FOCUS_MOVED)
        WritDraw();
    if (f == FOCUS_PRESS)
        t = &press;
    if (!t->down)
        return;
    if (Ui_In(t->x, t->y, UI_BACKP_X, FOOT_Y - 2, UI_BACKP_W, 20)) {
        Ui_Back();
        return;
    }
    for (int k = 0; k < BN_COUNT; k++)
        if (Ui_In(t->x, t->y, BN_X(k) - 2, BN_Y(k) - 2, BN_W + 4, BN_H + 4) && Open_(k)) {
            sPick = (s8)k;
            UiSure_Clear();
            Sfx_Play(SND_CURSOR);
            WritDraw();
            return;
        }
    if (sPick < 0 || !Ui_In(t->x, t->y, CHG_X, FOOT_Y - 2, CHG_W, 20))
        return;
    u8 c = kBanner[sPick];
    if (UiSure_Tap(SURE_CLASS + c)) {                   // second tap: the Writ is spent, the class changes
        if (!Inv_Count(ITEM_CLASS_WRIT))
            Ui_ToastNow("No Class Change Writ", TC_RED);
        else {
            char b[56];
            Inv_Take(ITEM_CLASS_WRIT, 1);
            Player_SetClass(c);
            Folk_News(CHAT_CLASS, c, -1);
            Croft_OnClass(c);
            snprintf(b, sizeof b, "You are now a %s!", gClasses[c].name);
            Ui_ToastNow(b, TC_GOLD);
            Save_RequestSoon();
            Ui_Back();
            return;
        }
    }
    WritDraw();
}

static void WritClose(void)
{
    Text_SetShop(false);
    SubGfx_Release();
}

const UiPageDef gPageClassWrit = { WritOpen, WritUpdate, WritClose, NULL, false, true };

// The Bag's Use on the Writ (player.c Player_UseItem): the list opens, or why not. Never spends it (the list does).
bool UiRespec_UseWrit(void)
{
    u8 ch[CLASS_COUNT];
    if (gPlayer.classId == CLASS_BEGINNER)
        Ui_Toast("Not for Beginners", TC_MUTED);
    else if (gPlayer.level < CLASS_MIN_LEVEL) {
        char b[32];
        snprintf(b, sizeof b, "From Lv %u", CLASS_MIN_LEVEL);
        Ui_Toast(b, TC_MUTED);
    } else if (!Choices(ch))
        Ui_Toast("No other class open", TC_MUTED);
    else {
        const UiPageDef *pg = Ui_CurrentPage();
        if (pg && pg->ownKeys)
            Ui_Toast("Not now", TC_MUTED);
        else
            Ui_PushPage(&gPageClassWrit);
    }
    return false;
}
