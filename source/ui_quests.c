// Quests page. A place for each tab
// (tools/quest_art.py): the hero's journal lies open for Quests, Daily and Events; Board is the cork itself, each notice under
// the board it came from and goes back to; Dungeons a door with its boss in it, or all of them as drawers.
// Kept from before: newest quests first, the errand on top, the main story and its next steps ahead of the rest, one tracked
// quest, the giver's name and the place open the map, names of items their tooltip, goals count live. The daily card also comes
// up by itself on the first launch of a day and with a stamp. Events: timed bonuses on the DS clock (event.c).
// Everything on the page that can be pressed goes through Hot_Add (ui_parts.h): stylus and D-pad take the same way.
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "calendar.h"
#include "dungeon.h"
#include "errand.h"
#include "event.h"
#include "inventory.h"
#include "level.h"
#include "player.h"
#include "quest.h"
#include "rep.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "textfile.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_slots.h"
#include "ui_upgrade.h"
#include "world.h"
#include "gen/assets.h"
#include "gen/tables.h"

enum { TAB_QUESTS, TAB_BOARD, TAB_DAILY, TAB_EVENTS, TAB_DUNGEONS, TAB_COUNT };
static const char *const kTab[TAB_COUNT] = { "Quests", "Board", "Daily", "Events", "Dungeons" };
static const u8 kTabX[TAB_COUNT] = { 2, 51, 95, 136, 183 }, kTabW[TAB_COUNT] = { 46, 41, 38, 44, 68 };

#define BAR_Y    173
#define LIST_X   10                     // the journal's left leaf
#define LIST_W   104
#define LIST_Y   75
#define ROW_H    13
#define ROWS     7
#define LEAF_X   126                    // ... and its right one
#define LEAF_W   112
#define LEAF_Y   64
#define LEAF_B   167
#define NOTE_X   100                    // a notice taken off the cork
#define NOTE_W   124
#define CARD_W   74
#define CARD_H   42
#define CARDS    6

// sprites: rows' marks, a notice's mark (tree icons); goals' items and rewards (cells); cells 0..5 the notices' creatures,
// 0..3 whoever stands there large
#define ROW_SLOT  6                     // 6..12
#define TYPE_SLOT 13
#define GOAL_CELL 14                    // 14..16
#define REW_CELL  17                    // 17..30

static u8 sTab, sLastTab;               // sLastTab: the tab last picked, the page opens on it (the daily popup is no pick)
static bool sWantDaily;
static const char *sBd;                 // the backdrop on the screen
static u8 sAt[TAB_COUNT];               // the row, card page or dungeon each tab is on
static bool sNote, sAll;                // Board: one notice taken down; Dungeons: every one as a drawer
static u16 sSelQ = 0xFFFE, sNoteQ;      // the quest picked in the list: kept when the list changes under it
#define LIST_MAX 160                    // quests under way at once, more than a hero ever has
static u16 sList[LIST_MAX];
static u32 sKey[LIST_MAX];
static u16 sCount;
static u32 sSig;                        // what the page shows, to redraw as it changes
static u8 sTick;
static u16 sAnim;

#define ERRAND_ROW 0xFFFF               // a list row: a townsperson's errand ...
#define BOARD_ROW  0x8000               // ... or notices done at a board: | its map
#define IS_QUEST(r) ((r) < QUEST_COUNT)

// ------------------------------------------------------------------ what can be pressed

enum { H_TAB, H_BACK, H_ROW, H_LEAF, H_TRACK, H_DROP, H_NPC, H_MAP, H_ITEM, H_CARD, H_SCROLL, H_ALL, H_DOOR };
static void Rule(int x, int y, int w) { Text_FillRect(x, y, w, 1, PC_FOLD); }

// ------------------------------------------------------------------ the quests under way

static bool IsOffer(int q) { return gQuest.state[q] != QS_ACTIVE; }
static bool OnBoard(int q)                              // a notice off a board: it hangs on the Board tab
{
    u16 g = Quest_GiverNpc(q);
    return g < NPC_COUNT && gNpcs[g].opens == NPC_OPENS_BOARD && Quest_BoardZone(q);
}

#define OFFERS_MAX 8
enum { GRP_MAIN, GRP_OFFER, GRP_SIDE };
#define KEY(grp, seq, q) ((u32)(grp) << 28 | (u32)(0xFFFF - (seq)) << 11 | (u32)(0x7FF - (q)))
_Static_assert(QUEST_COUNT <= 0x800, "KEY holds a quest index in 11 bits");

static void Sort(int first)
{
    for (int i = first + 1; i < sCount; i++)
        for (int j = i; j > first && sKey[j - 1] > sKey[j]; j--) {
            u32 k = sKey[j - 1];
            u16 q = sList[j - 1];
            sKey[j - 1] = sKey[j];
            sList[j - 1] = sList[j];
            sKey[j] = k;
            sList[j] = q;
        }
}

static void BuildList(void)
{
    sCount = 0;
    if (Errand_Active())
        sList[sCount++] = ERRAND_ROW;
    for (int q = 0; q < QUEST_COUNT; q++) {             // a board with notices done: one row each
        if (IsOffer(q) || !Quest_Ready(q) || !OnBoard(q))
            continue;
        int at = Quest_NpcLevelFor(q, Quest_GiverNpc(q)), k = 0;
        while (k < sCount && sList[k] != (BOARD_ROW | (at & 0x3FFF)))
            k++;
        if (at >= 0 && k == sCount && sCount < 16)
            sList[sCount++] = (u16)(BOARD_ROW | at);
    }
    int first = sCount;
    for (int q = 0; q < QUEST_COUNT; q++)
        if (!IsOffer(q) && !OnBoard(q) && sCount < LIST_MAX - OFFERS_MAX) {
            sKey[sCount] = KEY(gQuests[q].type == QTYPE_MAIN ? GRP_MAIN : GRP_SIDE, Quest_Seq(q), q);
            sList[sCount++] = (u16)q;
        }
    u16 off[OFFERS_MAX];
    for (int i = 0, n = Quest_MainOffers(off, OFFERS_MAX); i < n && sCount < LIST_MAX; i++) {
        sKey[sCount] = KEY(GRP_OFFER, 0xFFFF - gQuests[off[i]].lv, off[i]);
        sList[sCount++] = off[i];
    }
    Sort(first);
    u8 *at = &sAt[TAB_QUESTS];
    int was = *at;
    for (int i = 0; i < sCount; i++)
        if (sList[i] == sSelQ)
            was = i;
    if (was >= sCount)
        was = sCount ? sCount - 1 : 0;
    while (was < sCount - 1 && sList[was] != ERRAND_ROW && (sList[was] & BOARD_ROW))
        was++;                                          // (a board's row is a way there, not a page of its own)
    *at = (u8)was;
    sSelQ = sCount ? sList[was] : 0xFFFE;
}

// the notices, board by board (the newest board's first), six to a page
static u8 sPage[64];            // each card page's first notice in sList
static u8 sPages;
static int BoardOf(int q) { return Quest_NpcLevelFor(q, Quest_GiverNpc(q)); }
static void BuildBoard(void)
{
    sCount = 0;
    for (int q = 0; q < QUEST_COUNT && sCount < LIST_MAX; q++)
        if (!IsOffer(q) && OnBoard(q)) {
            int seq = Quest_Seq(q), z = BoardOf(q);
            for (int p = 0; p < QUEST_COUNT; p++)
                if (!IsOffer(p) && OnBoard(p) && BoardOf(p) == z && Quest_Seq(p) > seq)
                    seq = Quest_Seq(p);
            sKey[sCount] = (u32)(0xFFFF - seq) << 16 | (u32)(0xFFFF - Quest_Seq(q));
            sList[sCount++] = (u16)q;
        }
    Sort(0);
    sPages = 0;
    for (int i = 0, n = 0; i < sCount && sPages < sizeof sPage; i++, n++)
        if (!i || n == CARDS || BoardOf(sList[i]) != BoardOf(sList[i - 1])) {
            sPage[sPages++] = (u8)i;
            n = 0;
        }
    if (sAt[TAB_BOARD] >= sPages)
        sAt[TAB_BOARD] = sPages ? (u8)(sPages - 1) : 0;
}

static int BoardsDone(void)
{
    int n = 0;
    for (int q = 0; q < QUEST_COUNT; q++)
        n += !IsOffer(q) && OnBoard(q) && Quest_Ready(q);
    return n;
}

static u32 Sig(void)
{
    u32 h = Errand_Active() ? 1u + Errand_Get()->have : 0;
    if (sTab == TAB_DAILY)
        return gDaily.progress + gDaily.done * 1000u;
    if (sTab > TAB_BOARD)
        return (u32)time(NULL) / 60;                    // countdowns
    u16 off[OFFERS_MAX];
    for (int i = 0, n = Quest_MainOffers(off, OFFERS_MAX); i < n; i++)
        h = h * 37 + off[i] + 1;
    for (int q = 0; q < QUEST_COUNT; q++)
        if (!IsOffer(q)) {
            h = h * 31 + (u32)q * 2 + Quest_Ready(q);
            for (int g = 0; g < gQuests[q].goalCount; g++)
                h = h * 31 + (u32)Quest_Have(q, g);
        }
    return h;
}

// ------------------------------------------------------------------ a quest's page: what's fixed, then a block that scrolls

enum { R_TEXT, R_NPC, R_GOAL, R_ITEM, R_ICONS, R_RULE, R_GAP };
typedef struct { u8 kind, color, n; u16 arg; const char *s; } Row;
#define STORY_ROWS 72
static Row sRow[STORY_ROWS];
static int sRows, sTop, sMax, sTopFor = -1;
static s16 sBlkY = -1, sBlkX, sBlkW;                    // the block on the screen (-1: none), to drag
static TextHold sStory;
static char sHand[64], sGoal[3][72], sPay[2][44];
static struct { u16 item, count; } sRew[16];
static int sRewN;
#define SLOT_STEP 28

static int RowH(const Row *r)
{
    static const u8 k[] = { 8, 9, 11, 17, QSLOT_PX + 3, 5, 4 };
    return k[r->kind];
}
static void Push(u8 kind, u8 color, int n, u16 arg, const char *s)
{
    if (sRows < STORY_ROWS)
        sRow[sRows++] = (Row){ kind, color, (u8)n, arg, s };
}
static void Lines(const char *s, u8 kind, u8 color, u16 arg, int w)     // one row a wrapped line, small
{
    Text_SetSmall(true);
    for (const char *p = s; p && *p && sRows < STORY_ROWS; p = Text_WrapSkip(p, w, 1))
        Push(kind, color, 0, arg, p);
    Text_SetSmall(false);
}

static void GoalRows(int q, int w)
{
    const QuestDef *d = &gQuests[q];
    for (int g = 0; g < d->goalCount && g < 3; g++) {
        const QuestGoal *goal = &gQuestGoals[d->goalFirst + g];
        bool item = goal->kind == QGOAL_ITEM && goal->target < ITEM_COUNT, met = Quest_Have(q, g) >= goal->n;
        if (item)
            snprintf(sGoal[g], sizeof sGoal[g], "%s", gItems[goal->target].name);
        else {
            Quest_GoalText(q, g, sGoal[g], sizeof sGoal[g]);
            const char *tail = Text_CountTail(sGoal[g]);
            if (tail)
                sGoal[g][tail - sGoal[g]] = 0;          // (its count is drawn on the right)
        }
        Text_SetSmall(true);                            // a long one: its first lines, then the row with the count
        const char *p = sGoal[g];
        while (!item && Text_Width(p) > w - 34 && Text_WrapSkip(p, w - 34, 1)[0]) {
            Push(R_TEXT, met ? TC_GREEN : PC_INK, 1, 0, p);
            p = Text_WrapSkip(p, w - 34, 1);
        }
        Text_SetSmall(false);
        Push(item ? R_ITEM : R_GOAL, met ? TC_GREEN : PC_INK, g, (u16)q, p);
    }
}

static void PayRows(int q)
{
    const QuestDef *d = &gQuests[q];
    if (!(d->exp || d->expPm || d->meso || d->grist || d->rewCount || d->pickCount || d->lifeSkill))
        return;                                         // a vision pays nothing
    char a[16], b[16];
    Push(R_RULE, 0, 0, 0, NULL);
    Ui_FormatThousands(a, sizeof a, Quest_Exp(q));
    Ui_FormatThousands(b, sizeof b, d->meso);
    snprintf(sPay[0], sizeof sPay[0], d->meso ? "%s EXP   %s meso" : "%s EXP", a, b);
    Push(R_TEXT, PC_INK, 0, 0, sPay[0]);
    sPay[1][0] = 0;
    if (d->lifeSkill && d->lifeSkill - 1 < LIFE_COUNT)
        snprintf(sPay[1], sizeof sPay[1], "%lu %s EXP", (unsigned long)Quest_LifeExp(q), gLifeSkills[d->lifeSkill - 1].name);
    if (d->grist) {
        size_t n = strlen(sPay[1]);
        snprintf(sPay[1] + n, sizeof sPay[1] - n, "%s%u Grist", n ? "   " : "", d->grist);
    }
    if (sPay[1][0])
        Push(R_TEXT, PC_INK, 0, 0, sPay[1]);
    sRewN = 0;
    for (int part = 0; part < 2; part++) {              // what you get, then what you choose from
        int first = part ? d->pickFirst : d->rewFirst, n = part ? d->pickCount : d->rewCount, at = sRewN;
        for (int i = 0; i < n && sRewN < 16; i++) {
            sRew[sRewN].item = gQuestRewards[first + i].item;
            sRew[sRewN++].count = part ? 1 : gQuestRewards[first + i].count;
        }
        if (sRewN > at)
            Push(R_TEXT, TC_MUTED, 0, 0, part ? "Choose one of these:" : "You will receive:");
        for (int i = at; i < sRewN; i += 4)
            Push(R_ICONS, 0, sRewN - i < 4 ? sRewN - i : 4, (u16)i, NULL);
    }
}

static void HideIcons(void)
{
    for (int i = 0; i < QSLOT_MAX; i++)
        SubGfx_QuestSlot((u8)i, 0, 0, 0, false);
    for (int c = GOAL_CELL; c < ICON_CELLS; c++)
        SubGfx_HideCell((u8)c);
}

static void DrawBlock(int id, int x, int y, int w, int bottom)      // sRow, from sTop, between y and bottom
{
    char b[24];
    int room = bottom - y, h = 0, last = sRows, cell = REW_CELL, slot = 0, y0 = y;
    if (sTopFor != id) {
        sTopFor = id;
        sTop = 0;
    }
    while (last > 0 && h + RowH(&sRow[last - 1]) <= room)
        h += RowH(&sRow[--last]);
    sMax = last;
    if (sTop > sMax)
        sTop = sMax;
    sBlkX = (s16)x, sBlkY = (s16)y, sBlkW = (s16)w;
    for (int i = sTop; i < sRows && y + RowH(&sRow[i]) <= bottom; y += RowH(&sRow[i]), i++) {
        const Row *r = &sRow[i];
        if (r->kind == R_RULE) {
            Rule(x, y + 1, w);
        } else if (r->kind == R_TEXT || r->kind == R_NPC) {
            Text_SetSmall(true);
            Text_DrawLines(x, y, r->kind == R_TEXT && r->n ? w - 34 : w, r->s, r->color, 1);   // (a goal's row: as wide as GoalRows cut it)
            Text_SetSmall(false);
            if (r->kind == R_NPC)
                Hot_Add(x, y - 1, w, 9, H_NPC, r->arg);
        } else if (r->kind == R_GOAL || r->kind == R_ITEM) {
            const QuestGoal *goal = &gQuestGoals[gQuests[r->arg].goalFirst + r->n];
            int have = Quest_Have(r->arg, r->n), ix = r->kind == R_ITEM ? x + 19 : x, ty = r->kind == R_ITEM ? y + 4 : y;
            if (have > goal->n)
                have = goal->n;
            if (r->kind == R_ITEM) {
                SubGfx_SetCell((u8)(GOAL_CELL + r->n), goal->target, x, y - 1, false);
                Hot_Add(x - 1, y - 1, w, 16, H_ITEM, goal->target);
            }
            snprintf(b, sizeof b, "%d/%u", have, goal->n);
            Text_SetSmall(true);
            int cw = goal->n > 1 ? Text_Width(b) : 0;
            Text_DrawEllipsis(ix, ty, x + w - ix - cw - 3, r->s, r->color);
            if (cw)
                Text_DrawRight(x + w, ty, b, r->color);
            Text_SetSmall(false);
            if (goal->n > 1)
                Part_Bar(ix, ty + 7, x + w - ix, 2, have, goal->n);
        } else if (r->kind == R_ICONS) {
            for (int k = 0; k < r->n; k++) {
                u16 it = sRew[r->arg + k].item, cnt = sRew[r->arg + k].count;
                int sx = x + k * SLOT_STEP;
                if (slot < QSLOT_MAX)
                    SubGfx_QuestSlot((u8)slot++, sx, y, gItems[it].rarity, true);
                if (cell < ITEM_CARD_CELL)
                    SubGfx_SetCell((u8)cell++, it, sx + 3, y + 3, false);
                GearCmp up;
                if (Gear_Compare(it, NULL, &up) && up.dir > 0) {
                    up.num = false;
                    UiUpgrade_Sign(sx + QSLOT_PX, y, &up);
                }
                if (cnt > 1) {
                    snprintf(b, sizeof b, "%u", cnt);
                    Part_Small(sx + QSLOT_PX + 1, y + QSLOT_PX - 7, b, PC_INK);
                }
                Hot_Add(sx, y, QSLOT_PX, QSLOT_PX, H_ITEM, it);
            }
        }
    }
    if (sMax) {                                         // more of it: where you are, and a step up or down
        int bx = x + w + 3, bh = room - 20, th = bh - sMax * bh / (sMax + 3);
        Text_FillRect(bx + 3, y0 + 10, 2, bh, PC_FOLD);
        Text_FillRect(bx + 3, y0 + 10 + (bh - th) * sTop / sMax, 2, th, PC_WOOD);
        for (int k = 0; k < 2; k++) {
            int ay = k ? bottom - 9 : y0;
            for (int i = 0; i < 4; i++)
                Text_FillRect(bx + 3 - i, ay + (k ? 6 - i : 2 + i), 2 + 2 * i, 1, (k ? sTop < sMax : sTop > 0) ? PC_WOOD : PC_FOLD);
            Hot_Add(bx, ay, 8, 9, H_SCROLL, k ? 1 : -1);
        }
    }
}

static int Title(int x, int y, int w, const char *s, u8 col)    // in the main font on two lines, else small on up to three
{
    bool small = Text_WrapSkip(s, w, 2)[0] != 0;
    Text_SetSmall(small);
    int n = Text_DrawWrappedN(x, y + (small ? 2 : -1), w, s, col, small ? 3 : 2);
    Text_SetSmall(false);
    return n * (small ? TEXT_SMALL_LINE_H : TEXT_LINE_H) + (small ? 3 : 0);
}

static int Place(int x, int y, int w, const char *pre, int at)  // where, in blue: the map opens on it
{
    char b[64];
    bool here = gLevel.info && (int)(gLevel.info - gLevels) == at;
    snprintf(b, sizeof b, "%s%s", pre, World_Visited(at) || here ? gLevels[at].name : "???");
    Text_SetSmall(true);
    Text_DrawEllipsis(x, y, w, b, here ? TC_GREEN : TC_RARE);
    Text_SetSmall(false);
    int m = World_MapLevel(at);
    Hot_Add(x - 1, y - 1, w, 9, H_MAP, m >= 0 ? m : at);
    return 9;
}

static void DrawQuest(int q, bool note)                 // the journal's right leaf, or a notice's sheet
{
    char b[64];
    const QuestDef *d = &gQuests[q];
    int x = note ? NOTE_X : LEAF_X, w = note ? NOTE_W - 10 : LEAF_W, y = note ? 68 : LEAF_Y, bottom = note ? 163 : LEAF_B;
    bool offer = IsOffer(q), shut = offer && gPlayer.level < d->lv, ready = !offer && Quest_Ready(q);
    u16 who = ready ? Quest_HandInNpc(q) : Quest_GiverNpc(q);
    if (!ready && who >= NPC_COUNT)
        who = Quest_HandInNpc(q);                       // it came by itself: whoever waits at its end
    bool person = who < NPC_COUNT && !gNpcs[who].vision;
    const char *name = shut ? "???" : d->name;          // a story step's name waits for its level
    int hx = x, hw = w, hy = y;
    if (!note) {                                        // whose word it is, in a brass frame
        Text_FillRect(x, y, 38, 38, PC_DARK);
        Text_FillRect(x + 1, y + 1, 36, 36, PC_BRASS);
        Text_FillRect(x + 3, y + 3, 32, 32, PC_WOOD);
        if (!person || !SubGfx_NpcFace(who, x + 3, y + 3, true))
            SubGfx_TreeIconPx(TYPE_SLOT, Quest_TypeIcon(q), x + 11, y + 11, TREE_TONE_NORMAL, 1, 16, true);
        hx += 42;
        hw -= 40;
    }
    y += Title(hx, y, hw, name, PC_INK);
    if (person && !note) {
        Text_SetSmall(true);
        Text_DrawEllipsis(hx, y + 1, hw, gNpcs[who].name, TC_RARE);
        Text_SetSmall(false);
        Hot_Add(hx - 1, y, hw, 9, H_NPC, who);
        y += 9;
    }
    int part, total;
    if (!offer && Quest_ChainPos(q, &part, &total)) {
        snprintf(b, sizeof b, "Part %d of %d", part, total);
        Part_Small(hx, y + 1, b, TC_MUTED);
        y += 9;
    } else if (offer || d->type == QTYPE_MAIN) {
        Part_Small(hx, y + 1, "Main story", TC_MUTED);
        y += 9;
    }
    if (d->hard) {
        Part_SmallR(x + w, y - 8, "Hard", TC_EPIC);
    }
    if (!note && y < hy + 39)
        y = hy + 39;
    y += 2;
    int to = offer ? Quest_NpcZone(Quest_GiverNpc(q)) : Quest_TargetLevel(q);
    if (to >= 0 && to < LEVEL_COUNT && (!ready || World_Visited(to) || gLevel.info == &gLevels[to]))     // (done: who takes it stands below)
        y += Place(x, y, w, "Go to: ", to);
    if (ready) {                                        // stays while the rest scrolls
        Text_Draw(x, y - 1, d->goalCount ? "Done" : "Report", TC_GREEN);
        if (person) {
            snprintf(b, sizeof b, "to %s", gNpcs[who].name);
            Text_SetSmall(true);
            Text_DrawEllipsis(x + 40, y + 2, w - 40, b, TC_MUTED);
            Text_SetSmall(false);
        }
        y += 12;
    }
    sRows = 0;
    if (offer) {
        snprintf(sHand, sizeof sHand, shut ? "Opens at Lv %u" : "Not taken yet", d->lv);
        Push(R_TEXT, shut ? PC_WAX : TC_MUTED, 0, 0, sHand);
    } else {
        GoalRows(q, w);
        u16 in = Quest_HandInNpc(q);
        if (!ready && in < NPC_COUNT && !gNpcs[in].vision && in != Quest_GiverNpc(q)) {
            snprintf(sHand, sizeof sHand, "Hand in to %s", gNpcs[in].name);
            Lines(sHand, R_NPC, TC_RARE, in, w);
        }
        Push(R_GAP, 0, 0, 0, NULL);
        Lines(Text_Hold(&sStory, Quest_Text(q)), R_TEXT, TC_MUTED, 0, w);     // (its rows point into it)
        PayRows(q);
    }
    Text_LinksBegin();                                  // items named in the text can be tapped
    DrawBlock(q, x, y, w, bottom);
    Text_LinksEnd();
}

static void DrawErrand(void)
{
    static char t[3][72];
    const ErrandSave *e = Errand_Get();
    SubGfx_NpcFace(-1, 0, 0, false);
    int y = LEAF_Y + Title(LEAF_X, LEAF_Y, LEAF_W, "Errand", PC_INK) + 3;
    snprintf(t[0], sizeof t[0], "For the %s of %s", gMobNames[e->look], gRepTowns[e->town].name);
    Errand_Goal(t[1], sizeof t[1]);
    snprintf(t[2], sizeof t[2], "%lu meso by mail, and the town's thanks", (unsigned long)e->meso);
    sRows = 0;
    Lines(t[0], R_TEXT, TC_MUTED, 0, LEAF_W);
    Push(R_GAP, 0, 0, 0, NULL);
    Lines(t[1], R_TEXT, PC_INK, 0, LEAF_W);
    DrawBlock(ERRAND_ROW, LEAF_X, y, LEAF_W, 140);
    Part_Bar(LEAF_X, 122, LEAF_W, 4, e->have, e->need);
    Rule(LEAF_X, 134, LEAF_W);
    Text_SetSmall(true);
    Text_DrawWrappedN(LEAF_X, 139, LEAF_W, t[2], PC_INK, 3);
    Text_SetSmall(false);
}

static void TrackDrop(int q)                            // the two buttons at the bottom left
{
    if (q == ERRAND_ROW || (IS_QUEST(q) && !IsOffer(q) && Quest_CanAbandon(q))) {
        bool armed = UiSure_On((u32)q);
        Hot_Button(68, BAR_Y, 60, armed ? "Sure?" : q == ERRAND_ROW ? "Drop it" : "Abandon", true, armed ? TC_RED : 0, H_DROP, q);
    }
    if (IS_QUEST(q) && !IsOffer(q)) {
        bool on = Quest_Pinned() == q;
        Hot_Button(4, BAR_Y, 60, on ? "Tracked" : "Track", true, on ? TC_GREEN : 0, H_TRACK, q);
    }
}

static void RowBase(int x, int y, int w, bool sel)      // a line of the leaf; the picked one lies in shade
{
    if (sel) {
        Text_FillRect(x, y, w, ROW_H - 1, PC_FOLD);
        Text_FillRect(x, y, 2, ROW_H - 1, PC_WOOD);
    } else
        Text_FillRect(x + 2, y + ROW_H - 1, w - 4, 1, PC_FOLD);
}

static void DrawQuests(void)
{
    char b[96];
    BuildList();
    int sel = sAt[TAB_QUESTS], page = sel / ROWS, pages = (sCount + ROWS - 1) / ROWS;
    Part_Small(LIST_X + 2, 65, "Under way", TC_MUTED);
    Hot_Leaves(LIST_X + LIST_W - 40, 63, page, pages, H_LEAF);
    if (!sCount) {
        Text_DrawCentered(LIST_X + LIST_W / 2, 100, "No quests yet", TC_MUTED);
        SubGfx_NpcFace(-1, 0, 0, false);
        return;
    }
    for (int r = 0; r < ROWS && page * ROWS + r < sCount; r++) {
        int i = page * ROWS + r, y = LIST_Y + r * ROW_H, tx = LIST_X + 13, end = LIST_X + LIST_W - 2;
        u16 q = sList[i];
        RowBase(LIST_X, y, LIST_W, i == sel);
        Hot_Add(LIST_X, y, LIST_W, ROW_H - 1, H_ROW, i);
        if (q != ERRAND_ROW && (q & BOARD_ROW)) {
            int at = q & 0x3FFF, n = 0;
            for (int k = 0; k < QUEST_COUNT; k++)
                n += !IsOffer(k) && OnBoard(k) && Quest_Ready(k) && BoardOf(k) == at;
            snprintf(b, sizeof b, "%d done", n);
            Part_BrassSeal(LIST_X + 6, y + 5, 4);
            Text_SetSmall(true);
            int bx = end - Text_Width(b);
            Text_DrawEllipsis(tx, y + 3, bx - tx - 3, gLevels[at].name, TC_RARE);
            Text_Draw(bx, y + 3, b, TC_GREEN);
            Text_SetSmall(false);
            continue;
        }
        SubGfx_TreeIconPx((u8)(ROW_SLOT + r), q == ERRAND_ROW ? UI_ICON_QUEST_ERRAND : Quest_TypeIcon(q), LIST_X + 3, y + 2,
                          q != ERRAND_ROW && IsOffer(q) ? TREE_TONE_DIM : TREE_TONE_NORMAL, 1, 8, true);
        if (q == ERRAND_ROW) {
            Part_Small(tx, y + 3, "Errand", PC_INK);
            continue;
        }
        const QuestDef *d = &gQuests[q];
        bool offer = IsOffer(q), ready = !offer && Quest_Ready(q);
        if (Quest_Tracked() == q) {
            end -= 11;
            Ui_TrackPin(end + 1, y, ready, PC_WOOD, PC_DARK);
        } else if (ready) {
            end -= 11;
            Part_BrassSeal(end + 6, y + 5, 4);
        }
        snprintf(b, sizeof b, "%u", d->lv);
        Part_SmallR(tx + 11, y + 3, b, d->lv > gPlayer.level ? PC_WAX : TC_RARE);
        tx += 15;
        const char *nm = offer && d->lv > gPlayer.level ? "???" : d->name;
        u8 col = offer ? TC_MUTED : PC_INK;
        Text_SetSmall(true);
        Text_DrawEllipsis(tx, y + 3, end - tx, nm, col);    // (the picked one whole on the right leaf)
        Text_SetSmall(false);
    }
    u16 q = sList[sel];
    if (q == ERRAND_ROW)
        DrawErrand();
    else if (IS_QUEST(q))
        DrawQuest(q, false);
    TrackDrop(q);
}

// ------------------------------------------------------------------ the board

static u8 sThumb = CARDS;                               // the next card whose creature is loaded: one a frame

static MobId GoalMob(int q)
{
    if (Quest_Secret(q))                                // nobody has seen it yet
        return MOB_NONE;
    const QuestDef *d = &gQuests[q];
    for (int g = 0; g < d->goalCount; g++) {
        const QuestGoal *goal = &gQuestGoals[d->goalFirst + g];
        if ((goal->kind == QGOAL_KILL || goal->kind == QGOAL_BOSS || goal->kind == QGOAL_CAPTURE) && goal->target < MOB_SPECIES_COUNT)
            return (MobId)goal->target;
    }
    return MOB_NONE;
}

static u16 GoalItem(int q)
{
    if (Quest_Secret(q))                                // ... what calls it instead
        return Quest_Secret(q)->item;
    const QuestDef *d = &gQuests[q];
    for (int g = 0; g < d->goalCount; g++)
        if (gQuestGoals[d->goalFirst + g].kind == QGOAL_ITEM && gQuestGoals[d->goalFirst + g].target < ITEM_COUNT)
            return gQuestGoals[d->goalFirst + g].target;
    return ITEM_NONE;
}

static void Card(int k, int *x, int *y) { *x = 11 + k % 3 * 80; *y = 81 + k / 3 * 45; }

static const char *Plain(int q)                         // on the board itself the word says nothing new
{
    return strncmp(gQuests[q].name, "NOTICE: ", 8) ? gQuests[q].name : gQuests[q].name + 8;
}

static bool TwoLines(int q)                             // a card's name in the small font: its picture gets smaller
{
    Text_SetSmall(true);
    const char *rest = Text_WrapSkip(Plain(q), CARD_W - 6, 1);
    Text_SetSmall(false);
    return rest && rest[0];
}

static void Thumb(int k)                                // card k's picture
{
    int x, y, i = sPages ? sPage[sAt[TAB_BOARD]] + k : sCount;
    int end = sAt[TAB_BOARD] + 1 < sPages ? sPage[sAt[TAB_BOARD] + 1] : sCount;
    if (i >= end)
        return;
    int q = sList[i];
    Card(k, &x, &y);
    MobId m = GoalMob(q);
    u16 it = GoalItem(q);
    bool two = TwoLines(q);
    int cy = two ? y + 30 : y + 27, px = two ? 23 : 28;
    if (m != MOB_NONE && SubGfx_MobThumb((u8)k, gMobFiles[m], x + 16, cy, px))
        return;
    if (m == MOB_NONE && it != ITEM_NONE && two)
        SubGfx_SetCell((u8)k, it, x + 8, y + 22, false);
    else if (m == MOB_NONE && it != ITEM_NONE)
        SubGfx_SetCellFit((u8)k, it, x + 16, y + 28, 32);
    else
        SubGfx_TreeIconPx((u8)(ROW_SLOT + k), Quest_TypeIcon(q), x + 8, y + 19, TREE_TONE_NORMAL, 1, 16, true);
}


static void DrawCards(void)
{
    char b[48];
    BuildBoard();
    int pg = sAt[TAB_BOARD];
    if (!sPages) {
        Part_Paper(70, 100, 116, 24);
        Text_SetFlat(true);
        Text_DrawCentered(128, 105, "No notices taken", TC_MUTED);
        Text_SetFlat(false);
        return;
    }
    int from = sPage[pg], end = pg + 1 < sPages ? sPage[pg + 1] : sCount, at = BoardOf(sList[from]);
    Part_Plate(66, 62, 124, 14, PC_DARK, PC_BRASS);     // the board's name on its brass-edged plate
    Text_SetFlat(false);
    snprintf(b, sizeof b, "%s", at >= 0 ? gLevels[at].name : "Board");
    bool tight = Text_Width(b) > 116;
    Text_SetSmall(tight);
    Text_DrawEllipsis(128 - (Text_Width(b) > 116 ? 116 : Text_Width(b)) / 2, tight ? 66 : 63, 118, b, TC_GOLD);
    Text_SetSmall(false);
    if (at >= 0)
        Hot_Add(66, 62, 124, 14, H_MAP, World_MapLevel(at) >= 0 ? World_MapLevel(at) : at);
    if (sPages > 1)
        for (int k = 0; k < 2; k++)
            Hot_Arrow(k ? 193 : 49, 62, k, H_LEAF);
    snprintf(b, sizeof b, "%d/%d", pg + 1, sPages);
    Part_SmallR(246, 66, b, TC_WHITE);
    for (int k = 0; from + k < end; k++) {
        int x, y, q = sList[from + k];
        const QuestDef *d = &gQuests[q];
        bool ready = Quest_Ready(q);
        Card(k, &x, &y);
        Part_Paper(x, y, CARD_W, CARD_H);
        Text_FillRect(x + 2, y + 3, CARD_W - 4, 15, PC_PAPER);
        for (int r = 0; r < 3; r++)                     // its pin
            Text_Ring(x + CARD_W / 2, y, r, r < 2 ? PC_WAX : PC_DARK);
        Text_SetFlat(true);
        Text_SetSmall(true);
        const char *nm = Plain(q), *rest = Text_WrapSkip(nm, CARD_W - 6, 1);
        if (rest[0]) {
            Text_DrawWrappedN(x + 3, y + 4, CARD_W - 6, nm, PC_INK, 2);
        } else
            Text_DrawCentered(x + CARD_W / 2, y + 6, nm, PC_INK);
        Text_SetSmall(false);
        int g = Quest_NextGoal(q);
        if (ready) {
            Text_DrawRight(x + CARD_W - 5, y + 22, "Done", TC_GREEN);
            Part_Bar(x + 34, y + 36, CARD_W - 39, 2, 1, 1);
        } else if (g >= 0) {
            int n = gQuestGoals[d->goalFirst + g].n, have = Quest_Have(q, g);
            snprintf(b, sizeof b, "%d/%d", have > n ? n : have, n);
            Text_FillRect(x + 33, y + 21, CARD_W - 36, 18, PC_PAPER);
            Text_DrawRight(x + CARD_W - 5, y + 22, b, PC_INK);
            Part_Bar(x + 34, y + 36, CARD_W - 39, 2, have, n);
        }
        Text_SetFlat(false);
        if (Quest_Tracked() == q)
            Ui_TrackPin(x + 33, y + 22, ready, PC_WOOD, PC_DARK);
        Hot_Add(x, y, CARD_W, CARD_H, H_CARD, q);
    }
}

static int sStage = -1;                                 // who stands there large
static void Stage(int mob, int w, int h)
{
    if (mob == sStage)
        return;
    sStage = mob;
    if (mob < 0 || mob >= MOB_SPECIES_COUNT || !SubGfx_StageSet(gMobFiles[mob], w, h))
        SubGfx_StageHide();
}

static void DrawNote(void)
{
    int q = sNoteQ;
    Part_Paper(24, 64, 208, 104);
    Text_FillRect(26, 66, 203, 99, PC_PAPER);
    for (int r = 0; r < 4; r++)
        Text_Ring(128, 64, r, r < 3 ? PC_WAX : PC_DARK);
    Text_SetFlat(true);
    MobId m = GoalMob(q);
    Text_FillRect(38, 148, 48, 2, PC_FOLD);             // the ground it stands on
    Text_FillRect(44, 150, 36, 1, PC_FOLD);
    if (m == MOB_NONE) {
        u16 it = GoalItem(q);
        if (it != ITEM_NONE)
            SubGfx_SetCellFit(5, it, 62, 134, 32);
        else
            SubGfx_TreeIconPx(TYPE_SLOT, Quest_TypeIcon(q), 46, 116, TREE_TONE_NORMAL, 1, 32, true);
    }
    DrawQuest(q, true);
    Text_SetFlat(false);
    TrackDrop(q);
}

// ------------------------------------------------------------------ the daily stamps

static bool Milestone(int n)
{
    for (int i = 0; i < DAILY_REWARD_COUNT; i++)
        if (gDailyRewards[i].stamps == n)
            return true;
    return false;
}

static void DrawDaily(void)
{
    char b[48];
    Part_Small(LIST_X + 2, 65, "Stamps", TC_MUTED);
    snprintf(b, sizeof b, "%u/28", gDaily.stamps);
    Part_SmallR(LIST_X + LIST_W - 2, 65, b, PC_INK);
    for (int i = 0; i < 28; i++) {                      // four weeks across; a day that pays has a brass plate
        int x = LIST_X + 1 + i % 4 * 26, y = 74 + i / 4 * 13;
        bool pays = Milestone(i + 1), today = i == gDaily.stamps && !gDaily.done;
        Text_FillRect(x, y, 24, 12, today ? PC_INK : pays ? PC_WOOD : PC_FOLD);
        Text_FillRect(x + 1, y + 1, 22, 10, pays && (i + 1) % 7 == 0 ? TC_EPIC : pays ? PC_BRASS : PC_PAPER);  // (a look)
        if (pays)
            Text_FillRect(x + 1, y + 1, 22, 1, TC_GOLD);
        if (i < gDaily.stamps) {
            Text_Ring(x + 12, y + 6, 5, TC_RARE);
            Text_Ring(x + 12, y + 6, 3, TC_RARE);
            Text_FillRect(x + 12, y + 5, 1, 3, TC_RARE);
            Text_FillRect(x + 11, y + 6, 3, 1, TC_RARE);
        } else {
            snprintf(b, sizeof b, "%d", i + 1);
            Part_SmallC(x + 12, y + 3, b, pays ? TC_WHITE : PC_INK);
        }
    }
    // three parts: today's task, the next stamp that pays, the week's look
    const int x = LEAF_X, w = LEAF_W + 6;
    const u16 need = Daily_N();
    char task[48];
    Daily_Text(task, sizeof task);
    SubGfx_TreeIconPx(TYPE_SLOT, UI_ICON_QUEST_DAILY, x, 66, TREE_TONE_NORMAL, 1, 8, true);
    Text_Draw(x + 12, 63, "Today", PC_INK);
    Text_SetSmall(true);
    Text_DrawWrappedN(x, 76, w, gDaily.day ? task : "Set the DS clock to get dailies.", TC_MUTED, 2);
    Text_SetSmall(false);
    if (gDaily.day) {
        Part_Bar(x, 93, w, 5, gDaily.done ? 1 : gDaily.progress, gDaily.done ? 1 : need);
        snprintf(b, sizeof b, "%u/%u", gDaily.progress, need);
        if (gDaily.done)
            Part_SmallR(x + w, 67, "Stamped", TC_GREEN);
        else
            Part_SmallR(x + w, 67, b, PC_INK);
    }
    Rule(x, 102, w);
    for (int i = 0; i < DAILY_REWARD_COUNT; i++) {
        const DailyReward *r = &gDailyRewards[i];
        if (r->stamps <= gDaily.stamps)
            continue;
        for (int k = 0; k < r->itemCount && k < 2; k++) {
            const ItemStack *it = &gQuestRewards[r->itemFirst + k];
            int sx = x + k * 25;
            SubGfx_QuestSlot((u8)k, sx, 107, gItems[it->item].rarity, true);
            SubGfx_SetCell((u8)(REW_CELL + k), it->item, sx + 3, 110, false);
            Hot_Add(sx, 107, QSLOT_PX, QSLOT_PX, H_ITEM, it->item);
            if (it->count > 1) {
                snprintf(b, sizeof b, "%u", it->count);
                Part_SmallR(sx + QSLOT_PX, 129, b, PC_INK);
            }
        }
        snprintf(b, sizeof b, "Stamp %u", r->stamps);
        Text_DrawRight(x + w, 106, b, PC_INK);
        char n[24];
        Ui_FormatThousands(n, 16, r->meso);
        strcat(n, " meso");
        Part_SmallR(x + w, 121, n, TC_MUTED);
        break;
    }
    int week = gDaily.stamps / 7;
    if (gDaily.day && week < 4) {
        u16 it = Daily_Look(week);
        Rule(x, 137, w);
        if (it != ITEM_NONE) {
            SubGfx_QuestSlot(2, x, 142, gItems[it].rarity, true);
            SubGfx_SetCell((u8)(REW_CELL + 2), it, x + 3, 145, false);
            Hot_Add(x, 142, QSLOT_PX, QSLOT_PX, H_ITEM, it);
        }
        snprintf(b, sizeof b, "Stamp %d", week * 7 + 7);
        Text_Draw(x + 27, 141, b, PC_INK);
        Text_SetSmall(true);
        if (it != ITEM_NONE)
            Text_DrawWrappedN(x + 27, 154, w - 27, gItems[it].name, Text_RarityColor(gItems[it].rarity), 1);
        else {
            snprintf(b, sizeof b, "+%d Grist", DAILY_LOOK_GRIST);
            Text_Draw(x + 27, 154, b, TC_MUTED);
        }
        Text_SetSmall(false);
    }
}

// ------------------------------------------------------------------ events
static void Countdown(char *b, int n, u32 s)
{
    if (s >= 2 * 86400)  snprintf(b, n, "%lud", (unsigned long)(s / 86400));
    else if (s >= 3600)  snprintf(b, n, "%luh %02lum", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
    else                 snprintf(b, n, "%lum", (unsigned long)((s + 59) / 60));
}


static void Sky(int x, int y, int w, int h)              // tonight's moon (the DS clock)
{
    int ph = Cal_MoonPhase((u32)time(NULL)), r = 15, cx = x + w / 2, cy = y + h / 2;
    static const s8 kCos[8] = { 0, 11, 0, -11, 0, 11, 0, -11 };     // the shadow's edge, of 16
    Text_FillRect(x, y, w, h, PC_BRASS);
    Text_FillRect(x + 1, y + 1, w - 2, h - 2, TC_EPIC);     // night blue on this tab (Draw)
    for (int k = 0; k < 18; k++) {
        int sx = x + 4 + (k * 47 + k * k * 5) % (w - 8), sy = y + 3 + (k * 29) % (h - 6);
        Text_FillRect(sx, sy, 1, 1, k % 3 ? PC_FOLD : TC_WHITE);
    }
    for (int dy = -r; dy <= r; dy++) {
        int hw = 0;
        while ((hw + 1) * (hw + 1) + dy * dy <= r * r + r / 2)
            hw++;
        int e = hw * kCos[ph] / 16, x0 = -hw, x1 = hw;
        if (ph == MOON_NEW)
            x1 = x0 - 1;
        else if (ph < MOON_FULL)
            x0 = e;                                     // waxing: lit on the right
        else if (ph > MOON_FULL)
            x1 = e;
        Text_FillRect(cx - hw, cy + dy, 2 * hw + 1, 1, PC_WOOD);
        if (x1 >= x0)
            Text_FillRect(cx + x0, cy + dy, x1 - x0 + 1, 1, PC_PAPER);
        static const s8 kSea[7][3] = { { -5, -6, 4 }, { 4, -8, 2 }, { 6, 1, 3 }, { -8, 3, 2 }, { -1, 6, 4 }, { 8, 8, 1 }, { 0, -1, 1 } };
        for (int c = 0; c < 7; c++) {                   // its seas, on the lit side
            int v = dy - kSea[c][1], q = kSea[c][2], a = 0;
            if (v < -q || v > q)
                continue;
            while ((a + 1) * (a + 1) + v * v <= q * q + q / 2)
                a++;
            int m0 = kSea[c][0] - a, m1 = kSea[c][0] + a;
            m0 = m0 < x0 ? x0 : m0;
            m1 = m1 > x1 ? x1 : m1;
            if (m1 >= m0)
                Text_FillRect(cx + m0, cy + dy, m1 - m0 + 1, 1, PC_FOLD);
        }
    }
    Text_SetSmall(true);
    Text_Draw(x + 4, y + h - 10, "Tonight", PC_FOLD);
    Text_DrawRight(x + w - 4, y + h - 10, Cal_MoonName(ph), TC_WHITE);
    Text_SetSmall(false);
}

static void DrawEvents(void)
{
    static char mods[4][40];
    char b[64], t[16];
    int sel = sAt[TAB_EVENTS], page = sel / ROWS;
    Part_Small(LIST_X + 2, 65, "Events", TC_MUTED);
    Hot_Leaves(LIST_X + LIST_W - 40, 63, page, (EVENT_COUNT + ROWS - 1) / ROWS, H_LEAF);
    for (int r = 0; r < ROWS && page * ROWS + r < EVENT_COUNT; r++) {
        int e = page * ROWS + r, y = LIST_Y + r * ROW_H;
        bool on = Event_Active(e);
        u32 left = Event_SecsToChange(e);
        RowBase(LIST_X, y, LIST_W, e == sel);
        Hot_Add(LIST_X, y, LIST_W, ROW_H - 1, H_ROW, e);
        if (left)
            Countdown(t, sizeof t, left);
        else
            t[0] = 0;
        Text_SetSmall(true);
        const char *when = on ? "now" : t;
        int ww = Text_Width(when);
        Text_DrawEllipsis(LIST_X + 5, y + 3, LIST_W - 12 - ww, gEvents[e].name, on ? TC_GREEN : PC_INK);
        Text_DrawRight(LIST_X + LIST_W - 3, y + 3, when, on ? TC_GREEN : TC_MUTED);
        Text_SetSmall(false);
    }
    Sky(LEAF_X, LEAF_Y, LEAF_W + 6, 38);
    const EventDef *d = &gEvents[sel];
    bool on = Event_Active(sel);
    int y = LEAF_Y + 42;
    y += Title(LEAF_X, y, LEAF_W, d->name, PC_INK) + 1;
    u32 left = Event_SecsToChange(sel);
    if (left) {
        Countdown(t, sizeof t, left);
        snprintf(b, sizeof b, on ? "Ends in %s" : "Starts in %s", t);
        Part_Small(LEAF_X, y, b, on ? TC_GREEN : TC_MUTED);
        y += 9;
    }
    sRows = 0;
    Event_Schedule(sel, sHand, sizeof sHand);
    for (int i = 0; i < d->modCount && i < 4; i++) {
        snprintf(mods[i], sizeof mods[i], "+%d%% %s", d->mods[i].value, gStatLabel[d->mods[i].stat]);
        Push(R_TEXT, on ? TC_GREEN : PC_INK, 0, 0, mods[i]);
    }
    Lines(sHand, R_TEXT, TC_RARE, 0, LEAF_W);
    Lines(d->desc, R_TEXT, TC_MUTED, 0, LEAF_W);
    DrawBlock(0x4000 + sel, LEAF_X, y, LEAF_W, LEAF_B);
}

// ------------------------------------------------------------------ dungeons, in level order
static u8 sDg[DUNGEON_COUNT + 1];

static int DgLv(int d) { return gLevels[gDungeons[d].firstLevel].mobLvMin; }

static void SortDungeons(void)
{
    for (int i = 0; i < DUNGEON_COUNT; i++) {
        int j = i;
        while (j > 0 && DgLv(sDg[j - 1]) > DgLv(i)) {
            sDg[j] = sDg[j - 1];
            j--;
        }
        sDg[j] = (u8)i;
    }
}

static int NearestDungeonRow(void)
{
    int best = 0;
    for (int r = 0; r < DUNGEON_COUNT; r++)
        if (DgLv(sDg[r]) <= gPlayer.level)
            best = r;
    return best;
}

#define DG_BEST 12
static u32 DgScore(u16 it)
{
    const ItemData *d = &gItems[it];
    bool mine = (Player_ItemClassMask(it) & BIT(gPlayer.classId)) != 0;
    return ((u32)(d->rarity * 2 + (mine ? 3 : 0)) << 16) | d->price;
}

static int DungeonBest(const DungeonDef *dg, u16 *out, int max)
{
    int n = 0;
    for (int i = 0; i < dg->exCount; i++) {
        u16 it = gDungeonExclusive[dg->exFirst + i].item;
        if (it >= ITEM_COUNT || gItems[it].type != ITYPE_EQUIP || !gDungeonExclusive[dg->exFirst + i].count)
            continue;
        bool dup = false;
        for (int k = 0; k < n; k++)
            dup |= out[k] == it;
        if (dup || (n == max && DgScore(out[n - 1]) >= DgScore(it)))
            continue;
        int at = n < max ? n++ : n - 1;
        for (; at > 0 && DgScore(out[at - 1]) < DgScore(it); at--)
            out[at] = out[at - 1];
        out[at] = it;
    }
    return n;
}


#define DRAWERS 8
static void DrawDrawers(void)
{
    char b[24], t[16];
    int page = sAt[TAB_DUNGEONS] / DRAWERS;
    for (int k = 0; k < DRAWERS && page * DRAWERS + k < DUNGEON_COUNT; k++) {
        int i = page * DRAWERS + k, d = sDg[i], x = 4 + k % 2 * 125, y = 63 + k / 2 * 27, lv = DgLv(d);
        Text_FillRect(x + 12, y + 4, 98, 18, PC_DARK);
        Text_FillRect(x + 11, y + 3, 98, 18, PC_PAPER);
        Text_FillRect(x + 11, y + 20, 98, 1, PC_FOLD);
        snprintf(b, sizeof b, "%d", lv);
        Text_SetFlat(true);
        Part_SmallR(x + 26, y + 5, b, lv > gPlayer.level ? PC_WAX : TC_RARE);
        Text_SetSmall(true);
        Text_DrawEllipsis(x + 30, y + 5, 77, gDungeons[d].name, PC_INK);
        if (Dungeon_WeeklyDone(d)) {
            Countdown(t, sizeof t, Cal_SecsToNextWeek((u32)time(NULL)));
            snprintf(b, sizeof b, "Loot in %s", t);
            Text_Draw(x + 30, y + 13, b, TC_MUTED);
        } else
            Text_Draw(x + 30, y + 13, "Loot ready", TC_GREEN);
        Text_SetSmall(false);
        Text_SetFlat(false);
        Hot_Add(x, y, 122, 25, H_DOOR, i);
    }
    Hot_Leaves(4, 176, page, (DUNGEON_COUNT + DRAWERS - 1) / DRAWERS, H_LEAF);
}

#define DG_X 130
#define DG_W 120
static int DgRow(int y, const char *k, const char *v, u8 col)
{
    Part_Small(DG_X + 5, y, k, TC_MUTED);
    Text_SetSmall(true);
    int w = Text_Width(v), room = DG_W - 14 - Text_Width(k);
    Text_DrawEllipsis(DG_X + DG_W - 5 - (w < room ? w : room), y, room + 1, v, col);
    Text_SetSmall(false);
    return 9;
}

static void DrawDoor(void)
{
    char b[56], t[16];
    int d = sDg[sAt[TAB_DUNGEONS]], y = 66;
    const DungeonDef *dg = &gDungeons[d];
    const LevelInfo *first = &gLevels[dg->firstLevel], *last = &gLevels[dg->firstLevel + dg->floors - 1];
    bool known = World_Visited(dg->entrance), week = Dungeon_WeeklyDone(d);
    Part_Paper(DG_X, 63, DG_W, 106);
    Text_FillRect(DG_X + 2, 65, DG_W - 4, 101, PC_PAPER);
    Text_SetFlat(true);
    bool small = Text_Width(dg->name) > DG_W - 8;
    Text_SetSmall(small);
    Text_DrawCentered(DG_X + DG_W / 2, y + (small ? 3 : -1), dg->name, PC_INK);
    Text_SetSmall(false);
    if (dg->endless)
        snprintf(b, sizeof b, "Lv %u+   %u floors, endless", first->mobLvMin, dg->floors);
    else
        snprintf(b, sizeof b, "Lv %u-%u   %u floors", first->mobLvMin, last->mobLvMax, dg->floors);
    Part_SmallC(DG_X + DG_W / 2, y + 12, b, TC_MUTED);
    Rule(DG_X + 5, y + 21, DG_W - 10);
    y += 24;
    if (last->bosses[0].species != MOB_NONE)
        y += DgRow(y, "Boss", gMobNames[last->bosses[0].species], PC_INK);
    DgRow(y, "Door", known ? gLevels[dg->entrance].name : gLevels[dg->entrance].region, known ? TC_RARE : TC_MUTED);
    if (known)
        Hot_Add(DG_X + 3, y - 1, DG_W - 6, 9, H_MAP, dg->entrance);
    y += 9;
    if (dg->endless) {
        snprintf(b, sizeof b, "%lu", (unsigned long)Dungeon_Best(d));
        y += DgRow(y, "Best depth", b, PC_INK);
    }
    if (week) {
        Countdown(t, sizeof t, Cal_SecsToNextWeek((u32)time(NULL)));
        snprintf(b, sizeof b, "in %s", t);
    }
    y += DgRow(y, "Weekly loot", week ? b : "Ready", week ? TC_MUTED : TC_GREEN);
    Rule(DG_X + 5, y + 1, DG_W - 10);
    y += 5;
    u16 best[DG_BEST];
    int n = DungeonBest(dg, best, DG_BEST);
    for (int i = 0; i < n; i++) {                       // the treasure room's best pieces
        int ix = DG_X + 4 + i % 6 * 19, iy = y + i / 6 * 19;
        SubGfx_SetCell((u8)(REW_CELL + i), best[i], ix, iy, false);
        if (!(Player_ItemClassMask(best[i]) & BIT(gPlayer.classId)))
            UiSlot_Badge(ix + 9, iy - 1, false);        // another class's: the Bag's cross
        Hot_Add(ix - 1, iy - 1, 18, 18, H_ITEM, best[i]);
    }
    Text_SetFlat(false);
    for (int k = 0; k < 2; k++)
        Hot_Button(k ? 60 : 4, BAR_Y, 16, k ? ">" : "<", true, 0, H_LEAF, k ? 1 : -1);
    snprintf(b, sizeof b, "%d/%d", sAt[TAB_DUNGEONS] + 1, DUNGEON_COUNT);
    Text_DrawCentered(40, BAR_Y + 1, b, PC_PAPER);
}

// ------------------------------------------------------------------ the page

static void DrawTabs(void)
{
    for (int k = 0; k < TAB_COUNT; k++)
        Hot_Tab(kTabX[k], kTabW[k], kTab[k], k == sTab, H_TAB, k);
    if (sTab != TAB_BOARD && BoardsDone())
        Part_BrassSeal(kTabX[TAB_BOARD] + kTabW[TAB_BOARD] - 4, 44, 4);
}

static void Draw(void)
{
    const char *bd = sTab == TAB_BOARD ? "quest_board" : sTab == TAB_DUNGEONS ? (sAll ? "chest" : "quest_door") : "quest_journal";
    bool swap = bd != sBd, cards = sTab == TAB_BOARD && !sNote;
    Hot_Begin();
    sBlkY = -1;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    HideIcons();
    for (int k = 0; k <= TYPE_SLOT - ROW_SLOT; k++)
        SubGfx_TreeIconPx((u8)(ROW_SLOT + k), 0, 0, 0, TREE_TONE_NORMAL, 1, 8, false);
    if (sTab != TAB_QUESTS)
        SubGfx_NpcFace(-1, 0, 0, false);
    if (cards || swap || sTab == TAB_DAILY) {
        for (int c = 0; c < CARDS; c++)
            SubGfx_HideCell((u8)c);
        sStage = -1;
        SubGfx_StageHide();
    }
    if (sTab == TAB_EVENTS)
        Text_SetInk(TC_EPIC, RGB15(3, 4, 10));
    else
        Text_SetPostLook();
    SubGfx_Over(sTab == TAB_BOARD);                     // its creatures stand on paper
    if (swap) {                                         // the old page's words off before the new paper lies there
        Part_Swap();
        Ui_Backdrop(bd);
        sBd = bd;
    }
    DrawTabs();
    if (sTab == TAB_BOARD) {
        if (sNote)
            DrawNote();
        else {
            DrawCards();
            sThumb = 0;
        }
    } else if (sTab == TAB_DUNGEONS) {
        if (sAll)
            DrawDrawers();
        else
            DrawDoor();
        Hot_Button(84, BAR_Y, 40, sAll ? "Door" : "All", true, 0, H_ALL, 0);
    } else {
        Text_SetFlat(true);
        if (sTab == TAB_QUESTS)
            DrawQuests();
        else if (sTab == TAB_DAILY)
            DrawDaily();
        else
            DrawEvents();
        Text_SetFlat(false);
    }
    Hot_Button(UI_BACKP_X, BAR_Y, UI_BACKP_W, "Back", true, TC_RED, H_BACK, 0);
    Focus_Draw();
    sSig = Sig();
}

static void Idle(void)                                  // whoever stands there large breathes; the cards' creatures arrive
{
    sAnim++;
    if (sTab == TAB_BOARD && !sNote && sThumb < CARDS)
        Thumb(sThumb++);
    if (sTab == TAB_BOARD && sNote) {
        MobId m = GoalMob(sNoteQ);
        if (m == MOB_NONE)
            return;
        Stage(m, 66, 78);
        SubGfx_StageDraw(ANIM_STAND, sAnim / 11, 62, 150);
    } else if (sTab == TAB_DUNGEONS && !sAll) {
        const DungeonDef *dg = &gDungeons[sDg[sAt[TAB_DUNGEONS]]];
        MobId m = gLevels[dg->firstLevel + dg->floors - 1].bosses[0].species;
        bool fresh = (int)m != sStage;
        Stage(m == MOB_NONE ? -1 : (int)m, 92, 100);
        if (fresh && m != MOB_NONE && !gPlayer.mobKills[m])
            SubGfx_StageShade(RGB15(2, 1, 3), RGB15(17, 13, 25));   // not beaten yet: its shape, a rim of light round it
        if (m != MOB_NONE)
            SubGfx_StageDraw(ANIM_STAND, sAnim / 11, 66, 166);
    }
}

static void Open(void)
{
    sTab = sWantDaily ? TAB_DAILY : sLastTab;
    sWantDaily = false;
    sNote = false;
    sBd = NULL;
    sStage = -1;
    sTopFor = -1;
    Ui_PagePanel();
    SubGfx_Acquire();
    SubGfx_UseBig();
    Text_SetPostLook();
    Text_LinksBegin();
    Text_LinksEnd();
    Focus_Reset();
    SortDungeons();
    Draw();
}

static void Close(void)
{
    sRows = 0;
    Text_Release(&sStory);
    SubGfx_Over(false);
    SubGfx_StageEnd();
    SubGfx_QuestSlotsFree();
    SubGfx_TreeIconsFree();
    Text_SetShop(false);
    SubGfx_Release();
}

static void ShowOnMap(u16 npc, int q)                   // a name tapped: the world map, on their zone
{
    int at = Quest_NpcLevelFor(q, npc);
    if (at < 0) {
        char b[48];
        snprintf(b, sizeof b, "%s: not on the map", gNpcs[npc].name);
        Ui_Toast(b, TC_WHITE);
        return;
    }
    UiWorldMap_OpenAt(at);
}

static void SetTab(int k)
{
    sTab = sLastTab = (u8)k;
    sNote = sAll = false;
    if (k == TAB_DUNGEONS)                              // (beta B35) on the dungeon nearest the hero's level
        sAt[k] = (u8)NearestDungeonRow();
}

static void Leaf(int by)
{
    int per = sTab == TAB_QUESTS || sTab == TAB_EVENTS ? ROWS : sTab == TAB_DUNGEONS && sAll ? DRAWERS : 1;
    int n = sTab == TAB_QUESTS ? sCount : sTab == TAB_EVENTS ? EVENT_COUNT : sTab == TAB_BOARD ? sPages : DUNGEON_COUNT;
    if (!n)
        return;
    int pages = (n + per - 1) / per, page = (sAt[sTab] / per + pages + by) % pages;
    sAt[sTab] = (u8)(page * per);
    if (sTab == TAB_QUESTS)
        sSelQ = sList[sAt[sTab]];
}

static void Pick(int i)                                 // a row of the list
{
    if (sTab == TAB_QUESTS && sList[i] != ERRAND_ROW && (sList[i] & BOARD_ROW)) {
        int at = sList[i] & 0x3FFF;                     // that board
        SetTab(TAB_BOARD);
        BuildBoard();
        for (int p = sPages - 1; p >= 0; p--)
            if (BoardOf(sList[sPage[p]]) == at)
                sAt[TAB_BOARD] = (u8)p;
        return;
    }
    sAt[sTab] = (u8)i;
    if (sTab == TAB_QUESTS)
        sSelQ = sList[i];
}

static void Act(const UiHot *h)
{
    int a = h->arg, x = h->x, y = h->y, w = h->w;
    u8 kind = h->kind;
    if (kind != H_DROP)
        UiSure_Clear();
    switch (kind) {
    case H_BACK:
        if (sNote || sAll) {                            // back to the cards, to the door
            sNote = sAll = false;
            break;
        }
        Ui_Back();
        return;
    case H_TAB:
        if (a == sTab && !sNote && !sAll)
            return;
        SetTab(a);
        break;
    case H_ROW:    Pick(a); break;
    case H_LEAF:   Leaf(a); break;
    case H_TRACK:  Quest_SetPinned(Quest_Pinned() == a ? -1 : a); break;
    case H_DROP: {
        u16 q = (u16)a;
        if (UiSure_Tap(q)) {
            if (q == ERRAND_ROW) {
                Errand_Drop();
                Ui_Toast("Errand dropped", TC_WHITE);
            } else
                Quest_Abandon(q);
            sNote = false;
        }
        break;
    }
    case H_NPC:    ShowOnMap((u16)a, sTab == TAB_BOARD ? sNoteQ : sSelQ); return;
    case H_MAP:    UiWorldMap_OpenAt(a); return;
    case H_ITEM:   UiTip_Show((u16)a, x, y, w, 60, -1, 0); return;
    case H_CARD:   sNote = true; sNoteQ = (u16)a; break;
    case H_SCROLL:
        sTop += a;
        if (sTop < 0) sTop = 0;
        break;
    case H_ALL:    sAll = !sAll; break;
    case H_DOOR:   sAt[TAB_DUNGEONS] = (u8)a; sAll = false; break;
    }
    Sfx_Play(SND_CURSOR);
    Draw();
}

static void Update(const UiTouch *t)
{
    static bool drag, moved;                            // the block under the title: a drag reads on, a tap picks
    static s16 dx0, dy0, top0;
    UiTouch press = *t;
    int f = gUiNav ? Focus_Nav(gUiNav, &press) : FOCUS_NONE;
    if (f == FOCUS_MOVED) {
        int x, y;
        Focus_Where(&x, &y);
        const UiHot *h = Hot_At(x, y);                  // Up / Down the list: each row shows its page at once
        if (h && h->kind == H_ROW && h->arg != sAt[sTab] &&
            (sTab != TAB_QUESTS || sList[h->arg] == ERRAND_ROW || !(sList[h->arg] & BOARD_ROW)))
            Pick(h->arg);
        UiSure_Clear();
        Draw();
        return;
    }
    if (f == FOCUS_PRESS)
        t = &press;
    Idle();
    if (drag) {
        if (!t->held) {
            drag = false;
            u16 it = moved ? ITEM_NONE : Text_LinkAt(dx0, dy0);
            const UiHot *h = moved ? NULL : Hot_At(dx0, dy0);
            if (it != ITEM_NONE)
                UiTip_Show(it, dx0 - 8, dy0 - 6, 12, 60, -1, 0);
            else if (h)
                Act(h);
            return;
        }
        int d = dy0 - t->y, top = top0 + d / 8;         // finger up = read on
        moved |= d > 3 || d < -3;
        top = top < 0 ? 0 : top > sMax ? sMax : top;
        if (moved && top != sTop) {
            sTop = top;
            Draw();
        }
        return;
    }
    if (UiSure_Lapsed())                                // 3 s: it asks again
        Draw();
    if (!t->held && !t->down && ++sTick >= 15) {        // counts move while you hunt
        sTick = 0;
        if (sSig != Sig()) {
            if (sNote && IsOffer(sNoteQ))
                sNote = false;
            Draw();
        }
    }
    if (!t->down)
        return;
    if (f != FOCUS_PRESS && sBlkY >= 0 && Ui_In(t->x, t->y, sBlkX - 2, sBlkY, sBlkW + 2, 168 - sBlkY)) {
        drag = true;
        moved = false;
        dx0 = (s16)t->x, dy0 = (s16)t->y, top0 = (s16)sTop;
        return;
    }
    const UiHot *h = Hot_At(t->x, t->y);
    if (h)
        Act(h);
    else if (UiSure_Any()) {
        UiSure_Clear();
        Draw();
    }
}

static bool Back(void)
{
    if (!sNote && !sAll)
        return false;
    sNote = sAll = false;
    Draw();
    return true;
}

const UiPageDef gPageQuests = { Open, Update, Close, Back, false, true };

void UiQuests_OpenDaily(void)
{
    sWantDaily = true;
    Ui_SwitchPage(&gPageQuests);
}
