// Journal page: Bestiary, Story, Rep, Feats, Log (ui_collect.c), Guide, Find (ui_find.c).
// the hero's journal lies open for most of
// it (tools/quest_art.py, tools/journal_art.py): the Bestiary has the creature in a small painted meadow, the Story is a map
// with the road on it and a flag for each of its ten places, the Feats lie as badges in a velvet case, what waits to be
// claimed first. Kept from before:
//  - Bestiary: what you've killed or met, by level; what was only heard of last, by name. Drops not found yet as a shadow.
//    A boss says when it comes, whoever inflicts something says what.
//  - Rep: a town reads "???" until you've been there; Ride / Walk its mount; the weekly chest's progress.
//  - Feats: the filter with the account's Legacy feats, claiming, wearing a title; every title earned.
//  - Guide: tips, debuffs, minigames and twists met, the classes, the running launch event.
// What can be pressed goes through Hot_Add (ui_parts.h): stylus and D-pad take the same way.
#include <stdio.h>
#include <string.h>

#include "achieve.h"
#include "ailment.h"
#include "debuff.h"
#include "drops.h"
#include "dungeon.h"
#include "event.h"
#include "film.h"
#include "ui_ending.h"
#include "guide.h"
#include "legacy.h"
#include "minigame.h"
#include "mob.h"
#include "mount.h"
#include "npc.h"
#include "player.h"
#include "quest.h"
#include "rep.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "titles.h"
#include "ui_book.h"
#include "ui_collect.h"
#include "ui_common.h"
#include "ui_find.h"
#include "ui_parts.h"
#include "ui_slots.h"
#include "world.h"
#include "gen/assets.h"
#include "gen/tables.h"

enum { TAB_BESTIARY, TAB_STORY, TAB_REP, TAB_FEATS, TAB_LOG, TAB_GUIDE, TAB_FIND, TAB_COUNT };
static const char *const kTab[TAB_COUNT] = { "Bestiary", "Story", "Rep", "Feats", "Log", "Guide", "Find" };
static const u8 kTabX[TAB_COUNT] = { 2, 45, 78, 105, 138, 163, 196 }, kTabW[TAB_COUNT] = { 41, 31, 25, 31, 23, 31, 27 };

// sprites: cells 0..3 whoever stands there large, 0..11 a page of badges (tree icons); 14..19 a row of drops, 14..15 the event's
// items, 13 a badge on the leaf
#define DROP_CELL  14
#define DROPS      6
#define BADGE_SLOT 13

static u8 sTab;
static const char *sBd;                 // the backdrop on the screen
static bool sLog;                       // the Log's lists are up
static bool sFilms, sTitles;            // Story: the films seen; Feats: the titles
static u16 sAnim;

// the lists: which row is at the top, which is picked
enum { L_BEAST, L_FILM, L_REP, L_TITLE, L_GUIDE, L_COUNT };
static UiScroll sL[L_COUNT] = { BOOK_LIST, BOOK_LIST, BOOK_LIST, BOOK_LIST, BOOK_LIST };

enum { H_TAB, H_BACK, H_UNKNOWN, H_DROPS, H_SCROLL, H_FILMS, H_WATCH, H_ENDING, H_FLAG, H_WEEK, H_RIDE, H_FILTER,
       H_TITLES, H_BADGE, H_CASE, H_CLAIM, H_SHOW };

static UiScroll *List(void)             // the open view's list, NULL none
{
    switch (sTab) {
    case TAB_BESTIARY: return &sL[L_BEAST];
    case TAB_STORY:    return sFilms ? &sL[L_FILM] : NULL;
    case TAB_REP:      return &sL[L_REP];
    case TAB_FEATS:    return sTitles ? &sL[L_TITLE] : NULL;
    case TAB_LOG:      return UiCollect_List();
    case TAB_GUIDE:    return &sL[L_GUIDE];
    }
    return UiFind_List();
}

static void ListFit(UiScroll *l)
{
    int top = l->top > l->count - l->rows ? l->count - l->rows : l->top;
    l->top = (u16)(top < 0 ? 0 : top);
    if (l->sel >= l->count)
        l->sel = l->count ? (u16)(l->count - 1) : 0;
}

static void ListShow(UiScroll *l)       // the picked row in view
{
    if (l->sel < l->top)
        l->top = l->sel;
    if (l->sel >= l->top + l->rows)
        l->top = (u16)(l->sel - l->rows + 1);
}

void Book_Head(const UiScroll *l, const char *title)
{
    Part_Small(LIST_X + 2, 65, title, TC_MUTED);
    Hot_Leaves(LIST_X + LIST_W - 40, 63, (l->top + l->rows - 1) / l->rows, (l->count + l->rows - 1) / l->rows, BK_LEAF);
}

// a line: a number on the left (NULL none), the name, what stands on the right
void Book_Line(const UiScroll *l, int i, const char *num, const char *name, u8 col, const char *right, u8 rcol)
{
    int y = LIST_Y + (i - l->top) * ROW_H, x = LIST_X + 5, end = LIST_X + LIST_W - 3;
    Part_Line(LIST_X, y, LIST_W, ROW_H, i == l->sel);
    Hot_Add(LIST_X, y, LIST_W, ROW_H - 1, BK_ROW, i);
    Text_SetSmall(true);
    if (num) {
        Text_DrawRight(LIST_X + 16, y + 3, num, TC_RARE);
        x = LIST_X + 20;
    }
    if (right && right[0]) {
        Text_DrawRight(end, y + 3, right, rcol);
        end -= Text_Width(right) + 4;
    }
    Text_DrawEllipsis(x, y + 3, end - x, name, col);
    Text_SetSmall(false);
}

static void Rule(int x, int y, int w) { Text_FillRect(x, y, w, 1, PC_FOLD); }

// ------------------------------------------------------------------ words that may be longer than their place: they scroll

enum { K_TEXT, K_PAIR, K_BIG, K_RULE, K_GAP };
typedef struct { u8 kind, col; const char *s, *v; } Row;
#define ROW_MAX 64
static Row sRow[ROW_MAX];
static u8 sRows;
static char sPool[900];                 // the lines made here
static u16 sPooled;
static int sTop, sMax;
static s16 sBlkY = -1;                  // the block on the screen (-1 none), to drag

static const char *Keep(const char *s)
{
    size_t n = strlen(s) + 1;
    if (sPooled + n > sizeof sPool)
        return "";
    char *p = memcpy(sPool + sPooled, s, n);
    sPooled += (u16)n;
    return p;
}

static void BlkBegin(void) { sRows = 0; sPooled = 0; }
static void Push(u8 kind, u8 col, const char *s, const char *v)
{
    if (sRows < ROW_MAX)
        sRow[sRows++] = (Row){ kind, col, s, v };
}
static void Gap(void) { Push(K_GAP, 0, NULL, NULL); }
static void Pair(const char *k, const char *v, u8 col) { Push(K_PAIR, col, k, Keep(v)); }
static void Say(const char *s, u8 col)  // wrapped, small; s stays where it is (or comes from Keep)
{
    Text_SetSmall(true);
    for (const char *p = s; p && *p && sRows < ROW_MAX; p = Text_WrapSkip(p, LEAF_W - 6, 1))
        Push(K_TEXT, col, p, NULL);
    Text_SetSmall(false);
}

static int KindH(u8 k) { return k == K_BIG ? TEXT_LINE_H : k == K_RULE ? 5 : k == K_GAP ? 4 : 9; }

static void DrawBlk(int y, int bottom)
{
    int room = bottom - y, h = 0, last = sRows, y0 = y;
    while (last > 0 && h + KindH(sRow[last - 1].kind) <= room)
        h += KindH(sRow[--last].kind);
    sMax = last;
    sTop = sTop > sMax ? sMax : sTop;
    sBlkY = (s16)y;
    for (int i = sTop; i < sRows && y + KindH(sRow[i].kind) <= bottom; y += KindH(sRow[i].kind), i++) {
        const Row *r = &sRow[i];
        if (r->kind == K_RULE)
            Rule(LEAF_X, y + 1, LEAF_W - 4);
        else if (r->kind == K_BIG)
            Text_DrawEllipsis(LEAF_X, y - 1, LEAF_W - 4, r->s, r->col);
        else if (r->kind != K_GAP) {
            Text_SetSmall(true);
            if (r->kind == K_PAIR) {
                Text_Draw(LEAF_X, y, r->s, TC_MUTED);
                int w = Text_Width(r->v), have = LEAF_W - 4 - Text_Width(r->s) - 6;
                Text_DrawEllipsis(LEAF_X + LEAF_W - 4 - (w < have ? w : have), y, have + 1, r->v, r->col);
            } else
                Text_DrawLines(LEAF_X, y, LEAF_W - 6, r->s, r->col, 1);
            Text_SetSmall(false);
        }
    }
    if (sMax) {                         // more of it: where you are, a step up or down
        int bx = LEAF_X + LEAF_W - 1, bh = room - 20, th = bh - sMax * bh / (sMax + 3);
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

int Book_Title(int x, int y, int w, const char *s, u8 col)
{
    bool small = Text_WrapSkip(s, w, 2)[0] != 0;
    Text_SetSmall(small);
    int n = Text_DrawWrappedN(x, y + (small ? 2 : -1), w, s, col, small ? 3 : 2);
    Text_SetSmall(false);
    return n * (small ? TEXT_SMALL_LINE_H : TEXT_LINE_H) + (small ? 3 : 0);
}

// ------------------------------------------------------------------ Bestiary

static u16 sBeast[MOB_SPECIES_COUNT];
static u16 sKilled, sTotal;             // killed / all that live somewhere
static u8 sDropRow;
static int sStage = -1;                 // who stands in the picture (sBeast's species), -1 nobody

static void BuildBeasts(void)
{
    int n = 0;
    sKilled = sTotal = 0;
    for (int s = 0; s < MOB_SPECIES_COUNT; s++) {
        sTotal += gMobHome[s] != 0xFF;
        sKilled += gMobHome[s] != 0xFF && gPlayer.mobKills[s] != 0;
        if (gPlayer.mobKills[s] || Bestiary_Known((MobId)s))
            sBeast[n++] = (u16)s;
    }
    for (int i = 1; i < n; i++) {       // by level, what was only heard of last
        u16 v = sBeast[i];
        int j = i - 1, k = (Bestiary_Seen(v) ? 0 : 1000) + gMobStats[v].level;
        while (j >= 0 && (Bestiary_Seen(sBeast[j]) ? 0 : 1000) + gMobStats[sBeast[j]].level > k) {
            sBeast[j + 1] = sBeast[j];
            j--;
        }
        sBeast[j + 1] = v;
    }
    sL[L_BEAST].count = (u16)n;
    ListFit(&sL[L_BEAST]);
}

static int BeastAt(void) { return sL[L_BEAST].count ? sBeast[sL[L_BEAST].sel] : -1; }

#define ELEM_KILLS 3                    // a monster's elements show from this many on

static void DrawBestiary(void)
{
    char b[128], info[64], t[16];
    UiScroll *l = &sL[L_BEAST];
    snprintf(b, sizeof b, "Found %u/%u", sKilled, sTotal);
    Book_Head(l, b);
    for (int i = l->top; i < l->count && i < l->top + ROWS; i++) {
        u16 s = sBeast[i];
        bool seen = Bestiary_Seen(s);
        snprintf(b, sizeof b, "%u", gMobStats[s].level);
        Ui_FormatShort(t, sizeof t, gPlayer.mobKills[s]);
        Book_Line(l, i, seen ? b : NULL, gMobNames[s], seen ? PC_INK : TC_MUTED, seen ? t : "?",
                 gPlayer.shinyKills[s] ? PC_BRASS : gPlayer.mobKills[s] ? TC_GREEN : TC_MUTED);
    }
    int s = BeastAt(), y = 117;
    const int x = LEAF_X, w = LEAF_W, end = LEAF_X + LEAF_W + 3;
    if (s < 0) {
        Text_DrawCentered(x + w / 2, 124, "No monsters yet", TC_MUTED);
        return;
    }
    bool seen = Bestiary_Seen((MobId)s);
    const MobStats *ms = &gMobStats[s];
    snprintf(b, sizeof b, "Lv %u", ms->level);
    u8 fam = gMobSlay[s][0], kin = gMobSlay[s][1];      // its type, on the picture's top left corner
    if (seen && (fam || kin)) {
        char ty[32];
        snprintf(ty, sizeof ty, "%s%s%s", fam ? gSlayOne[fam] : "", fam && kin ? ", " : "", kin ? gSlayOne[kin] : "");
        Text_SetSmall(true);
        int tw = Text_Width(ty) + 7;
        Text_Pill(x + 2, 67, tw, 10, PC_PAPER, PC_WOOD);
        Text_Draw(x + 6, 69, ty, PC_INK);
        Text_SetSmall(false);
    }
    int lw = seen ? Text_Width(b) : 0;
    bool small = Text_Width(gMobNames[s]) > w - lw + 2;
    Text_SetSmall(small);
    Text_DrawEllipsis(x, y + (small ? 3 : 0), end - x - lw - 2, gMobNames[s], PC_INK);
    Text_SetSmall(false);
    if (!seen) {
        Part_Big(x + w / 2 + 2, 78, "?", TC_WHITE);
        Text_SetSmall(true);
        Text_DrawWrappedN(x, y + 15, w, "Heard of it in talk. Not seen yet.", TC_MUTED, 2);
        Text_SetSmall(false);
        return;
    }
    Part_SmallR(end, y + 3, b, ms->boss ? PC_WAX : TC_RARE);
    const LevelInfo *bossAt = NULL;
    const BossDef *boss = NULL;
    bool isBoss = Boss_Find((MobId)s, &bossAt, &boss);
    y += 13;
    // what it is weak to and what it resists, once a few have fallen (a boss: one). One that inflicts
    // something has no line left: its home stands beside them
    bool told = gPlayer.mobKills[s] >= (ms->boss || isBoss ? 1 : ELEM_KILLS) && (gMobElem[s][0] | gMobElem[s][1]);
    bool beside = told && Ailment_BossInfo((MobId)s, info, sizeof info);
    int rowY = y, rowEnd = x;
    if (told) {
        rowEnd = Ui_ElemRow(x, y - 1, gMobElem[s][0], false, beside);
        rowEnd = Ui_ElemRow(rowEnd, y - 1, gMobElem[s][1], true, beside);
        y += 9;
    }
    Ui_FormatShort(t, sizeof t, (unsigned long)ms->maxHp);
    if (isBoss) {                       // when it comes, in place of its EXP
        char when[32];
        Boss_When(boss, true, when, sizeof when);
        snprintf(b, sizeof b, "HP %s   %s", t, when);
    } else
        snprintf(b, sizeof b, "HP %s   EXP %lu", t, (unsigned long)ms->exp);
    snprintf(info, sizeof info, "%lu kill%s", (unsigned long)gPlayer.mobKills[s], gPlayer.mobKills[s] == 1 ? "" : "s");
    Part_SmallR(end, y, info, gPlayer.mobKills[s] ? TC_GREEN : TC_MUTED);
    Text_SetSmall(true);
    Text_DrawEllipsis(x, y, w - Text_Width(info), b, isBoss ? PC_WAX : TC_MUTED);
    y += told ? 7 : 8;
    // where it lives (a boss: its own ground); a world boss under its own name and level; what it inflicts
    int at = isBoss ? (int)(bossAt - gLevels) : gMobHome[s] != 0xFF ? gMobHome[s] : -1, wb = -1, sw = 0;
    int hx = beside ? rowEnd : x, hy = beside ? rowY : y;
    if (gPlayer.shinyKills[s] && !beside) {
        snprintf(b, sizeof b, "%u shiny", gPlayer.shinyKills[s]);
        sw = Text_Width(b) + 4;
        Text_DrawRight(end, y, b, PC_BRASS);
    }
    Text_DrawEllipsis(hx, hy, end - hx - sw, at >= 0 ? gLevels[at].name : "Unknown", TC_RARE);
    if (at >= 0) {
        int m = World_MapLevel(at);
        Hot_Add(hx - 1, hy - 1, x + w - sw - hx, 9, BK_MAP, m >= 0 ? m : at);
    }
    y += beside ? 0 : 8;
    for (int i = 0; i < WORLD_BOSS_COUNT && wb < 0 && !ms->boss; i++)
        if (gWorldBosses[i].species == s)
            wb = i;
    if (Ailment_BossInfo((MobId)s, info, sizeof info)) {
        snprintf(b, sizeof b, "%s", info);
        for (int k = 0; k < 3 && wb >= 0 && (!k || Text_Width(b) > end - x); k++)     // the longest that fits
            if (k < 2)
                snprintf(b, sizeof b, k ? "World boss %s" : "World boss %s, Lv %u", gWorldBosses[wb].name, gWorldBosses[wb].level);
            else
                snprintf(b, sizeof b, "World boss, Lv %u", gWorldBosses[wb].level);
        if (wb < 0 && Text_Width(b) > end - x)
            Ailment_BossInflicts((MobId)s, b, sizeof b);        // (without what it leaves on the ground)
        Text_DrawEllipsis(x, y, end - x, b, PC_WAX);
        y += 9;
    }
    Text_SetSmall(false);
    const MobDrops *d = &gMobDrops[s];
    if (!d->listCount) {
        Part_Small(x, 159, "No drops", TC_MUTED);
        return;
    }
    int rows = (d->listCount + DROPS - 1) / DROPS;
    sDropRow = sDropRow >= rows ? 0 : sDropRow;
    for (int c = 0; c < DROPS && sDropRow * DROPS + c < d->listCount; c++) {
        int i = sDropRow * DROPS + c, ix = x + c * (rows > 1 ? 17 : 19);
        u16 item = gMobDropList[d->listFirst + i];
        bool have = (gPlayer.mobDropsFound[s] >> i) & 1;
        if (have)
            SubGfx_SetCell((u8)(DROP_CELL + c), item, ix, 154, false);
        else
            SubGfx_SetCellGhost((u8)(DROP_CELL + c), gItems[item].icon, ix, 154);
        Hot_Add(ix, 154, 16, 16, have ? BK_ITEM : H_UNKNOWN, item);
    }
    if (rows > 1)
        for (int k = 0; k < 2; k++) {   // another row of them
            int ay = 153 + k * 9;
            for (int i = 0; i < 4; i++)
                Text_FillRect(end - 5 - i, ay + (k ? 6 - i : 2 + i), 2 + 2 * i, 1, (k ? sDropRow + 1 < rows : sDropRow > 0) ? PC_WOOD : PC_FOLD);
            Hot_Add(end - 9, ay, 9, 9, H_DROPS, k ? 1 : -1);
        }
}

// (Y to "creatures before their own homes") the kind of place it lives in, by its map's own scenery (tools/place_art.py)
enum { PL_MEADOW, PL_FARM, PL_WOOD, PL_HOLLOW, PL_FOG, PL_ICE, PL_DESERT, PL_SHORE, PL_MINE, PL_CAVE, PL_CRYPT, PL_CRAG, PL_DEEP, PL_FEN, PL_QUARRY };
static const char *const kPlaceFile[] = { "meadow", "farm", "wood", "hollow", "fog", "ice", "desert", "shore", "mine", "cave", "crypt", "crag", "deep", "fen", "quarry" };
static const struct { const char *art; u8 place; } kScene[] = {     // the first that begins like it; none: the meadow
    { "farmlands", PL_FARM }, { "kings_road", PL_WOOD }, { "timberland", PL_WOOD }, { "dense_forest", PL_WOOD },
    { "forest_tree_d", PL_HOLLOW }, { "forest_golem", PL_HOLLOW }, { "forest_grey", PL_HOLLOW }, { "forest_rot", PL_HOLLOW },
    { "forest_pat", PL_HOLLOW }, { "forest", PL_WOOD }, { "fog_forest", PL_FOG }, { "dead_woods", PL_FOG }, { "greyrock", PL_FOG },
    { "snowfields", PL_ICE }, { "cave_cold", PL_ICE }, { "barrens", PL_DESERT }, { "badlands", PL_DESERT }, { "leighwraldi", PL_DESERT },
    { "excavation", PL_DESERT }, { "south_coast", PL_SHORE }, { "peridot_coast", PL_SHORE }, { "harbour", PL_SHORE },
    { "mine_exc", PL_QUARRY }, { "mine_perion", PL_DESERT }, { "mine_dig", PL_DESERT }, { "mine", PL_MINE },      // (those three: open sky)
    { "cave_dark", PL_CRYPT }, { "cave_temple", PL_CRYPT }, { "cave_horn", PL_CRAG }, { "cave_mirror", PL_ICE }, { "cave_of_life", PL_CRAG },
    { "cave_lost", PL_DEEP }, { "cave_drake", PL_DEEP }, { "cave", PL_CAVE }, { "dragon_nest.", PL_MEADOW }, { "dragon", PL_CRAG },
};
static const struct { u16 zone; u8 place; } kOwn[] = {              // maps that borrow another kind's scenery
    { 122, PL_QUARRY }, { 290, PL_ICE }, { 463, PL_FEN }, { 439, PL_FEN }, { 494, PL_CRAG }, { 211, PL_ICE },
};
static u8 sPlace;                       // the one painted now

static int PlaceOf(int s)               // a species' (its boss ground, else the first map it lives on)
{
    const LevelInfo *at = NULL;
    const BossDef *boss = NULL;
    if (s < 0)
        return PL_MEADOW;
    if (!Boss_Find((MobId)s, &at, &boss))
        at = gMobHome[s] != 0xFF ? &gLevels[gMobHome[s]] : NULL;
    if (!at || !at->backdrop)
        return PL_MEADOW;
    for (u32 i = 0; i < sizeof kOwn / sizeof *kOwn; i++)
        if (at->zone == kOwn[i].zone)
            return kOwn[i].place;
    const char *art = strrchr(at->backdrop, '/');
    art = art ? art + 1 : at->backdrop;
    for (u32 i = 0; i < sizeof kScene / sizeof *kScene; i++)
        if (!strncmp(art, kScene[i].art, strlen(kScene[i].art)))
            return kScene[i].place;
    return PL_MEADOW;
}

static void Home(void)                  // the picked creature's home into the picture
{
    int s = BeastAt(), p = PlaceOf(s >= 0 && Bestiary_Seen((MobId)s) ? s : -1);
    if (p != sPlace && Ui_BackdropPatch(kPlaceFile[p]))
        sPlace = (u8)p;
}

static bool sOnRoad;                    // the story's map is on the screen
static void RoadHero(void);
static void Draw(void);
static void Idle(void)                  // the creature breathes in its picture
{
    sAnim++;
    if (sOnRoad)
        RoadHero();
    if (sTab != TAB_BESTIARY || UiTip_Up())
        return;
    int s = BeastAt();
    if (s >= 0 && !Bestiary_Seen((MobId)s))
        s = -1;
    if (s != sStage) {
        sStage = s;
        SubGfx_StageHide();
        Home();
        if (s >= 0 && !SubGfx_StageSet(gMobFiles[s], 112, 45))
            sStage = -2;
    }
    if (sStage >= 0)
        SubGfx_StageDraw(ANIM_STAND, sAnim / 11, 183, 111);
}

// ------------------------------------------------------------------ Story: a flag for each of its places

#define PLACES 10
static const u8 kFlag[PLACES][2] = { { 18, 118 }, { 42, 106 }, { 66, 90 }, { 90, 84 }, { 114, 96 }, { 136, 114 }, { 160, 118 },
                                     { 184, 104 }, { 208, 88 }, { 234, 94 } };      // = tools/journal_art.py FLAG
// the quest that is done there (FNV-1a of its key, gQuestHash) and the map; where a choice was made, the other quest
#define Q_TORM       0x69552B56u
#define Q_GATE       0xF0E8D294u
#define Q_TRAP       0x441469DFu
#define Q_PARLEY     0xAAD82F21u
#define Q_ANSWER     0xE5898EA4u
#define Q_VALDEROTH  0x1421992Fu
#define Q_MAGNUS     0xAF91912Fu
#define Q_TOLL       0x431ED5E9u
#define Q_COUNCIL    0xD331D7BCu
#define Q_MORNING    0xD3FBD9E8u
#define Q_OATH       0xA8337D71u
#define Q_ABOMINATION 0x75AB7F92u
#define Q_ARCHDRUID  0x2B013593u
static const struct { u32 quest, other; u16 zone, otherZone; } kPlace[PLACES] = {
    { Q_TORM, 0, 400, 0 }, { Q_GATE, 0, 440, 0 }, { Q_TRAP, Q_PARLEY, 311, 311 }, { Q_ANSWER, 0, 100, 0 },
    { Q_VALDEROTH, 0, 211, 0 }, { Q_MAGNUS, 0, 419, 0 }, { Q_TOLL, 0, 402, 0 }, { Q_COUNCIL, 0, 500, 0 },
    { Q_MORNING, Q_OATH, 592, 512 }, { Q_ABOMINATION, Q_ARCHDRUID, 591, 593 },
};
static s8 sFlag = -1;                   // the flag picked, -1 = the chapter under way

static int QuestOf(u32 hash)
{
    for (int q = 0; hash && q < QUEST_COUNT; q++)
        if (gQuestHash[q] == hash)
            return q;
    return -1;
}

static int LevelOfZone(u16 zone)
{
    for (int i = 0; i < LEVEL_COUNT; i++)
        if (gLevels[i].zone == zone)
            return i;
    return -1;
}

static bool PlaceDone(int p, int *quest, int *level)
{
    for (int k = 0; k < 2; k++) {
        int q = QuestOf(k ? kPlace[p].other : kPlace[p].quest);
        if (q >= 0 && gQuest.state[q] == QS_DONE) {
            *quest = q;
            *level = LevelOfZone(k ? kPlace[p].otherZone : kPlace[p].zone);
            return true;
        }
    }
    return false;
}

// (Y to "walk the story road") the hero, small, stands by the last flag; a new one: they walk there when the page
// is opened next, and it goes up as they come. sRoad = flags walked to (the save keeps it + 1).
#define ROAD_MOST 3                     // so many flags at once at most: a longer way starts nearer
#define ROAD_PACE 40                    // px a second
static u8 sRoad;
static u8 sGoal;                        // walking to this flag (1..), 0 = standing
static u8 sFrom;                        // the flag walked from (0: the road's start)
static u16 sWalk;                       // frames on this stretch
static u8 sRaise;                       // the flag reached is on its way up, frames left

static int Reached(void)                // the farthest flag that stands, 1..; 0 none
{
    int q, lv;
    for (int p = PLACES; p > 0; p--)
        if (PlaceDone(p - 1, &q, &lv))
            return p;
    return 0;
}

u8 Road_Save(void) { return sRoad + 1; }
void Road_Reset(void) { sRoad = sGoal = sRaise = 0; }
void Road_Load(u8 saved)
{
    Road_Reset();
    sRoad = saved && saved <= PLACES + 1 ? saved - 1 : (u8)Reached();
}

static void RoadPoint(int i, int *x, int *y)    // flag i's place on the road, 0 = where it comes in
{
    const u8 *f = kFlag[i < 1 ? 0 : i > PLACES ? PLACES - 1 : i - 1];
    *x = i < 1 ? 4 : i > PLACES ? 250 : f[0];
    *y = i < 1 ? 120 : i > PLACES ? 100 : f[1];
}

static void RoadAt(int from, int t, int *x, int *y)     // t 0..256 of the way to the next flag (journal_art.py way(): the same curve)
{
    int px[4], py[4];
    for (int k = 0; k < 4; k++)
        RoadPoint(from - 1 + k < 0 ? 0 : from - 1 + k, &px[k], &py[k]);
    for (int k = 0; k < 2; k++) {
        const int *p = k ? py : px;
        s32 a = 2 * p[1], b = p[2] - p[0], c = 2 * p[0] - 5 * p[1] + 4 * p[2] - p[3], d = 3 * p[1] - p[0] - 3 * p[2] + p[3];
        *(k ? y : x) = (int)((a * 256 + b * t + ((c + (d * t >> 8)) * t >> 8) * t) >> 9);
    }
}

static int Stretch(int from)            // frames from that flag to the next
{
    int ax, ay, bx, by;
    RoadPoint(from, &ax, &ay);
    RoadPoint(from + 1, &bx, &by);
    if (!from)
        return 40;                      // (in from the map's edge)
    int dx = bx - ax, dy = by > ay ? by - ay : ay - by;
    return (dx + dy / 2) * 60 / ROAD_PACE;
}

static void RoadOpen(void)              // the page comes up
{
    int at = Reached();
    sRaise = sGoal = 0;
    if (at > sRoad) {
        sFrom = at - sRoad > ROAD_MOST ? (u8)(at - ROAD_MOST) : sRoad;
        sGoal = (u8)at;
        sWalk = 0;
    }
    if (at != sRoad)
        Save_RequestSoon();
    sRoad = (u8)at;                     // walked, however it ends
}

static void FlagAt(int x, int y, u8 cloth, bool up, int low);
static void RoadHero(void)              // a frame of it
{
    int x, y;
    if (sRaise && sRoad) {              // the cloth runs up its pole
        int f = sGoal ? sFrom - 1 : sRoad - 1;
        sRaise--;
        Text_FillRect(kFlag[f][0], kFlag[f][1] - 15, 14, 16, TC_CLEAR);
        FlagAt(kFlag[f][0], kFlag[f][1], TC_GREEN, true, sRaise / 2);
    }
    if (!sGoal) {
        RoadPoint(sRoad, &x, &y);
        if (sRoad)                      // (before the first flag nobody is on the map yet)
            SubGfx_HeroMini(x < 21 ? 12 : x - 9, y + 3, PANIM_STAND, sAnim / 24, true);
        return;
    }
    int n = Stretch(sFrom);
    if (++sWalk >= n) {                 // there: its flag goes up
        sFrom++;
        sWalk = 0;
        Sfx_Play(SND_CONFIRM);
        if (sFrom == sGoal)
            sGoal = 0;
        Draw();
        sRaise = 14;
        RoadHero();
        return;
    }
    RoadAt(sFrom, sWalk * 256 / n, &x, &y);
    SubGfx_HeroMini(sFrom ? (x < 21 ? 12 : x - 9) : -12 + 24 * sWalk / n, y + 3, PANIM_WALK, sWalk / 7, true);
}

static void Flag(int x, int y, u8 cloth, bool up) { FlagAt(x, y, cloth, up, 0); }
static void FlagAt(int x, int y, u8 cloth, bool up, int low)
{
    Text_FillRect(x, y - 15, 2, 16, PC_WOOD);
    Text_FillRect(x, y - 15, 1, 15, PC_DARK);
    if (!up) {                          // not reached: a bare pole with its cloth rolled up
        Text_FillRect(x + 2, y - 15, 3, 6, PC_FOLD);
        Text_FillRect(x + 4, y - 14, 1, 5, TC_MUTED);
        return;
    }
    for (int k = 0; k < 11; k++) {      // the cloth, a wave in it
        int dy = k < 3 ? 0 : k < 7 ? 1 : 0;
        Text_FillRect(x + 2 + k, y - 15 + dy + low, 1, k == 10 ? 6 : 8, cloth);
        Text_FillRect(x + 2 + k, y - 15 + dy + low, 1, 1, TC_WHITE);
    }
}

static void DrawStory(void)
{
    char b[64];
    int next = -1, q = -1, lv = -1;
    for (int p = 0; p < PLACES; p++) {
        int fx = kFlag[p][0], fy = kFlag[p][1];
        bool done = PlaceDone(p, &q, &lv), there = !sGoal || p < sFrom;     // (one not walked to yet: its pole is bare)
        if (!done && next < 0)
            next = p;
        Flag(fx, fy, done ? TC_GREEN : PC_WAX, there && (done || p == next));
        Hot_Add(fx - 7, fy - 17, 22, 21, H_FLAG, p);
    }
    int step = World_StoryStep(), at = sFlag;
    if (at >= 0) {                      // its name on the map
        bool done = PlaceDone(at, &q, &lv);
        const char *nm = done && lv >= 0 ? gLevels[lv].name : "???";
        Text_SetSmall(true);
        int w = Text_Width(nm), cx = kFlag[at][0] + 4, x = cx - w / 2;
        x = x < 9 ? 9 : x + w > 246 ? 246 - w : x;
        Text_FillRect(x - 3, kFlag[at][1] + 2, w + 6, 10, PC_FOLD);
        Text_FillRect(x - 2, kFlag[at][1] + 3, w + 4, 8, PC_PAPER);
        Text_Draw(x, kFlag[at][1] + 3, nm, done ? PC_INK : TC_MUTED);
        Text_SetSmall(false);
    }
    Part_Paper(6, 132, 243, 38);
    Text_FillRect(8, 134, 239, 34, PC_PAPER);
    if (at >= 0) {
        bool done = PlaceDone(at, &q, &lv);
        Text_DrawEllipsis(12, 136, 180, done ? gQuests[q].name : "???", PC_INK);
        Part_SmallR(243, 139, done ? "Done" : at == next ? "Next" : "Not reached", done ? TC_GREEN : at == next ? PC_WAX : TC_MUTED);
        if (done && lv >= 0) {
            Part_Small(12, 151, gLevels[lv].name, TC_RARE);
            int m = World_MapLevel(lv);
            Hot_Add(11, 150, 120, 9, BK_MAP, m >= 0 ? m : lv);
        }
    } else if (step >= STORY_COUNT) {
        Text_Draw(12, 136, "The main story is complete", TC_GREEN);
    } else {
        const StoryStep *st = &gStory[step];
        Text_DrawEllipsis(12, 133, 186, st->title, PC_INK);
        snprintf(b, sizeof b, "%d of %d", step + 1, STORY_COUNT);
        Part_SmallR(243, 136, b, TC_MUTED);
        q = Quest_MainNow();
        Text_SetSmall(true);
        Text_DrawWrappedN(12, 144, 231, st->text, TC_MUTED, q >= 0 ? 2 : 3);
        if (q >= 0) {                   // the main quest you are on
            snprintf(b, sizeof b, World_StoryLocked() ? "Now: %s (Lv %u)" : "Now: %s", gQuests[q].name, gQuests[q].lv);
            Text_DrawEllipsis(12, 160, 231, b, World_StoryLocked() ? PC_WAX : TC_RARE);
        }
        Text_SetSmall(false);
    }
}

// ---- its films (content/films.json): Watch plays one again (film.c: saved, the top screen, the map put back)
static u8 sFilmAt[FILM_COUNT];
static const FilmDef *sFilmPic;         // the one whose picture lies on the leaf

static void DrawFilms(void)
{
    char b[48];
    UiScroll *l = &sL[L_FILM];
    int n = 0, all = 0;
    for (int i = 0; i < FILM_COUNT; i++) {
        if (Film_Unlocked(i))
            sFilmAt[n++] = (u8)i;
        all += !i || gFilms[i].chapter != gFilms[i - 1].chapter;    // (the versions of one chapter count once)
    }
    l->count = (u16)n;
    ListFit(l);
    snprintf(b, sizeof b, "Films %d/%d", n, all);
    Book_Head(l, b);
    if (!n) {
        Text_DrawCentered(LIST_X + LIST_W / 2, 100, "None yet", TC_MUTED);
        return;
    }
    for (int i = l->top; i < n && i < l->top + ROWS; i++) {
        snprintf(b, sizeof b, "%u", gFilms[sFilmAt[i]].chapter);
        Book_Line(l, i, b, gFilms[sFilmAt[i]].title, PC_INK, NULL, 0);
    }
    const FilmDef *f = &gFilms[sFilmAt[l->sel]];
    int y = LEAF_Y - 2;
    char file[32];
    snprintf(file, sizeof file, "film/still/%s.bin", f->key);
    if (sFilmPic != f || sStage != -3) {                // (its title stands in the list)
        sFilmPic = SubGfx_StageStill(file, LEAF_X, y) ? f : NULL;
        sStage = sFilmPic ? -3 : -1;
    }
    if (sFilmPic) {
        Text_FillRect(LEAF_X - 1, y - 1, 114, 58, PC_INK);
        Text_FillRect(LEAF_X, y, 112, 56, TC_CLEAR);
        y += 60;
    } else
        y += Book_Title(LEAF_X, LEAF_Y, LEAF_W, f->title, PC_INK) + 4;
    BlkBegin();
    Say(f->summary, TC_MUTED);
    DrawBlk(y, LEAF_B);
}

static void Watch(void)
{
    if (!sL[L_FILM].count)
        return;
    if (Dungeon_ReviveLevel() >= 0) {   // (a reload in a dungeon run would start the floor over)
        Ui_Toast("Not inside a dungeon", TC_MUTED);
        return;
    }
    Sfx_Play(SND_CONFIRM);
    Film_Request(gFilms[sFilmAt[sL[L_FILM].sel]].key);
}

// ------------------------------------------------------------------ Rep: who speaks for the town, five studs

static const u8 kTierCol[REP_TIER_COUNT] = { TC_MUTED, TC_GREEN, TC_RARE, TC_EPIC, TC_LEGEND };
static u8 RepCol(int t) { return Rep_Bad(t) ? PC_WAX : kTierCol[Rep_Tier(t)]; }

// (lore spoilers hidden until they happen) "???" until you've been there or have any standing with it
static bool RepKnown(int t) { return t == Rep_Here() || Rep_Points(t) != 0 || World_Visited(gRepTowns[t].level); }

static int Signer(int t)                // who signs the town's letter
{
    for (int n = 0; gRepTowns[t].payFrom && n < NPC_COUNT; n++)
        if (gNpcs[n].name && !strcmp(gNpcs[n].name, gRepTowns[t].payFrom))
            return n;
    return -1;
}

static void DrawRep(void)
{
    char b[80], n[16];
    UiScroll *l = &sL[L_REP];
    const int x = LEAF_X, w = LEAF_W;
    Book_Head(l, "Towns");
    for (int i = l->top; i < l->count && i < l->top + ROWS; i++) {
        bool known = RepKnown(i);
        Book_Line(l, i, NULL, known ? gRepTowns[i].name : "???", !known ? TC_MUTED : i == Rep_Here() ? TC_GREEN : PC_INK,
                 known ? Rep_StandingName(i) : NULL, RepCol(i));
    }
    int t = l->sel;
    const RepTown *rt = &gRepTowns[t];
    if (!RepKnown(t)) {
        Text_Draw(x, LEAF_Y - 1, "???", PC_INK);
        Part_Small(x, LEAF_Y + 15, "Not yet visited", TC_MUTED);
        return;
    }
    Text_FillRect(x, LEAF_Y, 38, 38, PC_DARK);
    Text_FillRect(x + 1, LEAF_Y + 1, 36, 36, PC_BRASS);
    Text_FillRect(x + 3, LEAF_Y + 3, 32, 32, PC_WOOD);
    if (!SubGfx_NpcFace(Signer(t), x + 3, LEAF_Y + 3, true))
        SubGfx_TreeIconPx(BADGE_SLOT, UI_ICON_HUB_MAP, x + 7, LEAF_Y + 7, TREE_TONE_NORMAL, 1, 24, true);
    int y = LEAF_Y + Book_Title(x + 43, LEAF_Y, w - 41, rt->name, PC_INK);
    s32 pts = Rep_Points(t);
    u8 tier = Rep_Tier(t), bad = Rep_Bad(t);
    Part_Small(x + 43, y + 1, Rep_StandingName(t), RepCol(t));
    Ui_FormatThousands(n, sizeof n, (u32)(pts < 0 ? -pts : pts));
    snprintf(b, sizeof b, "%s%s", pts < 0 ? "-" : "", n);
    Part_SmallR(x + w + 2, y + 1, b, TC_MUTED);
    BlkBegin();
    y = LEAF_Y + 48;
    if (pts < 0) {                      // below Stranger: how far down, and what it means here
        static const char *const kShop[REP_BAD_COUNT] = { "No discount", "Prices +10%", "Open", "No trade" };
        int fill = (int)((s64)-pts * (w - 2) / -REP_FLOOR);
        Text_FillRect(x, y - 2, w, 6, PC_WOOD);
        Text_FillRect(x + 1, y - 1, w - 2, 4, PC_FOLD);
        Text_FillRect(x + w - 1 - fill, y - 1, fill, 4, PC_WAX);
        Pair("Shop", kShop[bad], bad ? PC_WAX : TC_MUTED);
        if (bad >= REP_BAD_HOSTILE) {
            Pair("Guards", "Attack you", PC_WAX);
            Pair("Revive, warp", "Not there", PC_WAX);
        } else
            Pair("Stranger", "at 0", TC_MUTED);
    } else {
        u32 lo = Rep_TierAt(tier), hi = tier + 1 < REP_TIER_COUNT ? Rep_TierAt(tier + 1) : lo;
        int span = (w - 14) / (REP_TIER_COUNT - 1), fill = tier * span + (hi > lo ? (int)((u64)((u32)pts - lo) * span / (hi - lo)) : 0);
        Text_FillRect(x + 6, y - 1, span * (REP_TIER_COUNT - 1), 3, PC_WOOD);
        Text_FillRect(x + 6, y - 1, fill, 3, PC_BRASS);
        Text_FillRect(x + 6, y - 1, fill, 1, TC_GOLD);
        for (int k = 0; k < REP_TIER_COUNT; k++) {
            int cx = x + 6 + k * span;
            if (k <= tier)
                Part_BrassSeal(cx, y, 5);
            else {
                for (int r = 0; r < 4; r++)
                    Text_Ring(cx, y, r, PC_FOLD);
                Text_Ring(cx, y, 4, PC_WOOD);
            }
        }
        u8 d = Rep_Discount(t);
        snprintf(b, sizeof b, "%u%% off", d);
        Pair("Shop", d ? b : "No discount", d ? TC_GREEN : TC_MUTED);
        Pair("Rare stock", tier >= REP_HONORED ? "Open" : "At Honored", tier >= REP_HONORED ? TC_GREEN : TC_MUTED);
        if (tier + 1 < REP_TIER_COUNT) {
            Ui_FormatThousands(n, sizeof n, hi);
            snprintf(b, sizeof b, "at %s", n);
            Pair(Rep_TierName(tier + 1), b, kTierCol[tier + 1]);
        } else
            Pair("Standing", "The highest", TC_LEGEND);
        int m = Mount_ForTown(t);
        if (m >= 0) {                   // its mount: how fast, the share of a hit it takes for you, its health
            const MountDef *md = &gMounts[m];
            bool own = Mount_Owned(m);
            if (own)
                Pair("Mount", md->name, TC_GREEN);
            else {
                snprintf(b, sizeof b, "%s (%s)", md->name, Rep_TierName(md->tier));
                Pair("Mount", b, tier >= md->tier ? PC_INK : TC_MUTED);
            }
            if (Mount_Active() == m && Mount_CooldownSecs()) {
                snprintf(b, sizeof b, "%u s", Mount_CooldownSecs());
                Pair("Calming down", b, PC_WAX);
            } else if (Mount_Active() == m) {
                snprintf(b, sizeof b, "%ld/%ld", (long)Mount_Hp(), (long)Mount_MaxHp());
                Pair("Its health", b, Mount_Hp() * 3 < Mount_MaxHp() ? PC_WAX : TC_GREEN);
            } else {
                snprintf(b, sizeof b, "+%u%%, HP %u%%", md->speed, md->hpPct);
                Pair("Speed", b, TC_MUTED);
            }
            snprintf(b, sizeof b, "%u%%", md->guard);
            Pair("Guard", b, TC_MUTED);
        }
    }
    snprintf(b, sizeof b, "Earned in %s", rt->areas);
    Say(Keep(b), TC_RARE);
    Rule(x, y + 8, w);
    DrawBlk(y + 12, LEAF_B);
}

// ------------------------------------------------------------------ Feats: the medal case

#define CASE 12                         // rounds
#define FEAT_CATS (ACAT_COUNT + 2)
#define FEAT_LEGACY (ACAT_COUNT + 1)    // the account's feats (legacy.h)
static const char *const kCat[FEAT_CATS] = { "All", "Combat", "Slayer", "Life", "Seasonal", "Rare", "Other", "Legacy" };
static u8 sCat;                         // 0 = All, else 1 + AchCat
static u8 sFeat[ACH_COUNT > LEGACY_COUNT ? ACH_COUNT : LEGACY_COUNT];
static u8 sFeats, sFeatSel, sFeatsDone;
static bool Legacy(void) { return sCat == FEAT_LEGACY; }

// "???" until it's done
static bool Secret(int a) { return !Ach_Done(a) && (gAchs[a].cat == ACAT_RARE || gAchs[a].track == ACHT_WORLDBOSS); }

static void BuildFeats(void)
{
    sFeats = sFeatsDone = 0;
    if (Legacy()) {
        for (int l = 0; l < LEGACY_COUNT; l++)
            sFeat[sFeats++] = (u8)l;
        sFeatsDone = (u8)Legacy_DoneCount();
    } else
        for (int pass = 0; pass < 2; pass++)            // a reward waiting first, then the newest done, then the rest
            for (int r = 0; r < ACH_COUNT; r++) {
                int a = Ach_Order(r);
                bool waits = Ach_Done(a) && !Ach_Claimed(a);
                if ((sCat && gAchs[a].cat != sCat - 1) || waits == (pass == 1))
                    continue;
                sFeat[sFeats++] = (u8)a;
                sFeatsDone += Ach_Done(a);
            }
    if (sFeatSel >= sFeats)
        sFeatSel = sFeats ? (u8)(sFeats - 1) : 0;
}

static void Mark(int cx, int cy)        // a small red "!": a reward waits
{
    static const u8 kHalf[] = { 2, 3, 4, 4, 4, 4, 4, 3, 2 };
    for (int dy = -4; dy <= 4; dy++) {
        int h = kHalf[dy + 4];
        Text_FillRect(cx - h - 1, cy + dy, 2 * h + 3, 1, PC_DARK);
        Text_FillRect(cx - h, cy + dy, 2 * h + 1, 1, TC_RED);
    }
    Text_FillRect(cx, cy - 3, 1, 4, TC_WHITE);
    Text_FillRect(cx, cy + 2, 1, 1, TC_WHITE);
}

static void LegacyMedal(int cx, int cy, int l)          // the account's: red wax for a Hardcore one, else brass; a dent until done
{
    if (!Legacy_Done(l)) {
        Text_Ring(cx, cy, 11, gLegacy[l].hardcore ? PC_WAX : PC_WOOD);
        Text_DrawCentered(cx, cy - 6, "?", TC_MUTED);
    } else if (gLegacy[l].hardcore)
        Part_Seal(cx, cy, 12, false);
    else
        Part_BrassSeal(cx, cy, 12);
}

static int Rewards(const AchDef *d, char *b, int n)
{
    char t[16];
    int k = 0;
    b[0] = 0;
    if (d->grist)
        k += snprintf(b + k, n - k, "%u \x82", d->grist);
    if (d->meso) {
        Ui_FormatShort(t, sizeof t, d->meso);
        k += snprintf(b + k, n - k, "%s\x80%s", k ? "  " : "", t);
    }
    if (d->item != ITEM_NONE)
        k += snprintf(b + k, n - k, "%s%s", k ? "  " : "", gItems[d->item].name);
    if (d->slay && d->slay < SLAY_GROUPS)               // a slayer feat's lasting bonus
        k += d->slayDmg == d->slayMeso
            ? snprintf(b + k, n - k, "%s+%u%% damage and meso vs %s", k ? "  " : "", d->slayDmg, gSlayPlural[d->slay])
            : snprintf(b + k, n - k, "%s+%u%% damage, +%u%% meso vs %s", k ? "  " : "", d->slayDmg, d->slayMeso, gSlayPlural[d->slay]);
    if (d->title) {
        bool same = !strcmp(d->title, d->name);         // (its own name stands above)
        k += snprintf(b + k, n - k, same ? "%sTitle" : "%sTitle: %s", k ? "  " : "", d->title);
        for (int i = 0; i < d->modCount && k < n; i++)
            k += snprintf(b + k, n - k, "%s%s +%d%s", i ? ", " : " (", gStatLabel[d->mods[i].stat], d->mods[i].value,
                          Stat_IsPct(d->mods[i].stat) ? "%" : "");
        if (d->modCount && k < n)
            k += snprintf(b + k, n - k, ")");
    }
    return k;
}

static void DrawFeats(void)
{
    char b[160], t[16], u[16];
    BuildFeats();
    int page = sFeatSel / CASE, pages = (sFeats + CASE - 1) / CASE;
    for (int k = 0; k < CASE && page * CASE + k < sFeats; k++) {
        int i = page * CASE + k, a = sFeat[i], cx = 28 + k % 6 * 40, cy = 83 + k / 6 * 41;
        if (Legacy())
            LegacyMedal(cx, cy, a);
        else {
            SubGfx_TreeIconPx((u8)k, gAchs[a].badge, cx - 16, cy - 16, Ach_Done(a) ? TREE_TONE_NORMAL : TREE_TONE_DIM, 1, 32, true);
            if (Ach_Done(a) && !Ach_Claimed(a))
                Mark(cx + 14, cy - 13);
        }
        if (i == sFeatSel) {
            Text_FillRect(cx - 19, cy - 19, 39, 1, TC_GOLD);
            Text_FillRect(cx - 19, cy + 19, 39, 1, TC_GOLD);
            Text_FillRect(cx - 19, cy - 19, 1, 39, TC_GOLD);
            Text_FillRect(cx + 19, cy - 19, 1, 39, TC_GOLD);
        }
        Hot_Add(cx - 18, cy - 18, 37, 37, H_BADGE, i);
    }
    Part_Paper(4, 146, 247, 26);
    Text_FillRect(5, 147, 245, 24, PC_PAPER);
    Text_SetFlat(true);
    const char *act = NULL;
    if (!sFeats) {
        Text_DrawCentered(128, 152, "None here", TC_MUTED);
    } else if (Legacy()) {
        static const char *const kPerk[] = { "", "EXP", "Drop rate", "Meso" };
        int a = sFeat[sFeatSel];
        const LegacyDef *L = &gLegacy[a];
        bool done = Legacy_Done(a);
        Text_DrawEllipsis(9, 146, 170, Legacy_Name(a), PC_INK);
        Part_SmallR(246, 149, done ? "Earned" : L->hardcore ? "Hardcore" : "Not yet", done ? TC_GREEN : L->hardcore ? PC_WAX : TC_MUTED);
        int k = 0;
        b[0] = 0;
        if (L->perk != LP_NONE)
            k = snprintf(b, sizeof b, "All heroes: %s +%u%%", kPerk[L->perk], L->pct);
        if (L->title && !(L->secret && !done))
            snprintf(b + k, sizeof b - k, "%sTitle: %s", k ? "  " : "", L->title);
        Text_SetSmall(true);
        Text_DrawFit(9, 156, 237, Legacy_Desc(a), TC_MUTED);
        Text_DrawFit(9, 164, 237, b, TC_RARE);
        Text_SetSmall(false);
    } else {
        int a = sFeat[sFeatSel];
        const AchDef *d = &gAchs[a];
        bool done = Ach_Done(a), got = Ach_Claimed(a);
        u32 p = Ach_Progress(a);
        p = done || p > d->n ? d->n : p;
        Ui_FormatThousands(t, sizeof t, p);
        Ui_FormatThousands(u, sizeof u, d->n);
        snprintf(b, sizeof b, "%s/%s", t, u);
        Part_SmallR(246, 148, b, done ? TC_GREEN : PC_INK);
        Part_Bar(186, 155, 60, 2, (int)((u64)p * 60 / (d->n ? d->n : 1)), 60);
        Text_DrawEllipsis(9, 146, 174, Secret(a) ? "???" : d->name, PC_INK);
        Text_SetSmall(true);
        Text_DrawFit(9, 157, 237, Secret(a) ? "Hidden until it happens" : d->desc, TC_MUTED);
        Rewards(d, b, sizeof b);
        Text_DrawFit(9, 165, 237, b, got ? TC_MUTED : TC_RARE);
        Text_SetSmall(false);
        act = done && !got ? "Claim" : got && d->title ? Ach_Title() == a ? "Take off" : "Wear" : NULL;
    }
    Text_SetFlat(false);
    snprintf(b, sizeof b, "%s %d/%d", kCat[sCat], sFeatsDone, sFeats);
    Hot_Small(3, BAR_Y + 1, 60, b, true, 0, H_FILTER, 0);
    Hot_Small(66, BAR_Y + 1, 30, "Titles", true, 0, H_TITLES, 0);
    if (pages > 1) {
        Hot_Arrow(99, BAR_Y + 1, false, H_CASE);
        snprintf(b, sizeof b, "%d/%d", page + 1, pages);
        Part_SmallC(127, BAR_Y + 5, b, PC_PAPER);
        Hot_Arrow(140, BAR_Y + 1, true, H_CASE);
    }
    if (act)
        Hot_Small(157, BAR_Y + 1, 37, act, true, !strcmp(act, "Claim") ? TC_GREEN : 0, H_CLAIM, 0);
}

static void Claim(void)
{
    char b[48];
    if (Legacy() || !sFeats)
        return;
    int a = sFeat[sFeatSel];
    if (Ach_Done(a) && !Ach_Claimed(a)) {
        Ach_Claim(a);
        if (gAchs[a].title)
            snprintf(b, sizeof b, "Claimed! Title: %s", gAchs[a].title);
        else
            snprintf(b, sizeof b, "Claimed!");
        Ui_Toast(b, TC_GOLD);
        if (!Ach_Unclaimed()) {                         // (the next one that waits moves up into its place, else stay on it)
            BuildFeats();
            for (int i = 0; i < sFeats; i++)
                if (sFeat[i] == a)
                    sFeatSel = (u8)i;
        }
    } else if (Ach_Claimed(a) && gAchs[a].title) {
        bool off = Ach_Title() == a;
        Ach_SetTitle(off ? -1 : a);
        if (off)
            snprintf(b, sizeof b, "Title taken off");
        else
            snprintf(b, sizeof b, "Now known as: %s", gAchs[a].title);
        Ui_Toast(b, off ? TC_MUTED : TC_GREEN);
    }
}

// ---- titles (titles.h): None, those earned, the feats' claimed ones; the one shown is on the name tag
static void DrawTitles(void)
{
    char b[48];
    UiScroll *l = &sL[L_TITLE];
    const int cx = LEAF_X + LEAF_W / 2;
    int got = Titles_EarnedCount(), all = TITLE_COUNT;
    for (int k = 0; k < LEGACY_COUNT; k++)
        if (gLegacy[k].title) {
            all++;
            got += Legacy_Done(k);
        }
    l->count = (u16)Titles_Rows();
    ListFit(l);
    snprintf(b, sizeof b, "Titles %d/%d", got, all);
    Book_Head(l, b);
    for (int i = l->top; i < l->count && i < l->top + ROWS; i++)
        Book_Line(l, i, NULL, Titles_RowText(i), i ? PC_INK : TC_MUTED, Titles_RowShown(i) ? "on" : NULL, TC_GREEN);
    int row = l->sel, y = LEAF_Y + 4;
    // the name tag as it reads with this title
    bool two = row && Titles_Cut(Titles_RowText(row));
    Part_Plate(cx - 45, y, 90, row ? two ? 35 : 26 : 17, PC_WOOD, TC_GOLD);
    Text_SetFlat(false);
    Text_DrawCentered(cx, y + 2, gPlayer.name, TC_WHITE);
    Text_SetSmall(true);
    if (two) {
        char *cut = b + Titles_Cut(Titles_RowText(row));
        snprintf(b, sizeof b, "%s", Titles_RowText(row));
        *cut = 0;
        Text_DrawCentered(cx, y + 15, b, TC_GOLD);
        Text_DrawCentered(cx, y + 24, cut + 1, TC_GOLD);
    } else if (row)
        Text_DrawCentered(cx, y + 15, Titles_RowText(row), TC_GOLD);
    Text_SetFlat(true);
    Text_DrawWrappedN(LEAF_X, y + 42, LEAF_W, Titles_RowDesc(row), TC_MUTED, 5);
    Text_SetSmall(false);
    Hot_Button(4, BAR_Y, 48, "Feats", true, 0, H_TITLES, 0);
    if (!Titles_RowShown(row))
        Hot_Button(126, BAR_Y, 60, "Show", true, TC_GREEN, H_SHOW, 0);
}

static void ShowTitle(void)
{
    char b[48];
    int row = sL[L_TITLE].sel;
    Titles_Show(row);
    if (row)
        snprintf(b, sizeof b, "Title shown: %s", Titles_RowText(row));
    else
        snprintf(b, sizeof b, "No title shown");
    Ui_Toast(b, row ? TC_GREEN : TC_MUTED);
}

// ------------------------------------------------------------------ Guide (guide.c)
// rows: a tip's index, else one of these + its number
#define GUIDE_MG     0x100              // a game met * 8 + a twist met (0 = the game itself)
#define GUIDE_CLASS  0x200
#define GUIDE_LAUNCH 0x300              // the Launch Celebration, first while it runs
#define GUIDE_DEBUFF 0x400              // a debuff met
static u16 sGuide[192];
static const u16 kLaunchTowns[3] = { 100, 300, 500 };   // Peridot, Leighwraldi, Cresthill (maps.json ufo_catcher)

static bool LaunchOn(void)
{
    for (int e = 0; e < EVENT_COUNT; e++)
        if (!strcmp(gEvents[e].name, "Launch Celebration"))
            return Event_Active(e);
    return false;
}

static void BuildGuide(void)
{
    int n = 0, cap = (int)(sizeof sGuide / sizeof sGuide[0]);
    if (LaunchOn())
        sGuide[n++] = GUIDE_LAUNCH;
    for (int k = 0; k < DEBUFF_COUNT && n < cap; k++)
        if (Debuff_Seen(k))
            sGuide[n++] = (u16)(GUIDE_DEBUFF + k);
    for (int i = 0; i < gGuideTipCount && n < cap; i++)
        if (Guide_Seen(i) || !gGuideTips[i].page)
            sGuide[n++] = (u16)i;
    for (int g = 0; g < gMgGuideCount && n < cap; g++) {
        const MgGuide *m = &gMgGuide[g];
        if (!Guide_MgSeen(m->bit))
            continue;
        sGuide[n++] = (u16)(GUIDE_MG + g * 8);
        for (int v = 1; v < m->game->varCount && v < 8 && n < cap; v++)
            if (Guide_MgSeen(Mg_GuideBit(m, v)))
                sGuide[n++] = (u16)(GUIDE_MG + g * 8 + v);
    }
    for (int c = 0; c < CLASS_COUNT && n < cap; c++)
        sGuide[n++] = (u16)(GUIDE_CLASS + c);
    sL[L_GUIDE].count = (u16)n;
    ListFit(&sL[L_GUIDE]);
}

static void GuideRow(int i)
{
    u16 g = sGuide[i];
    if (g >= GUIDE_DEBUFF)
        Book_Line(&sL[L_GUIDE], i, NULL, Debuff_Name(g - GUIDE_DEBUFF), PC_WAX, "debuff", TC_MUTED);
    else if (g == GUIDE_LAUNCH)
        Book_Line(&sL[L_GUIDE], i, NULL, "Launch Celebration", TC_EPIC, "event", TC_MUTED);
    else if (g >= GUIDE_CLASS)
        Book_Line(&sL[L_GUIDE], i, NULL, gClasses[g - GUIDE_CLASS].name, PC_INK, g - GUIDE_CLASS == gPlayer.classId ? "you" : "class",
                 g - GUIDE_CLASS == gPlayer.classId ? TC_GREEN : TC_MUTED);
    else if (g >= GUIDE_MG) {
        const MgGuide *m = &gMgGuide[(g - GUIDE_MG) >> 3];
        int v = (g - GUIDE_MG) & 7;
        Book_Line(&sL[L_GUIDE], i, v ? "" : NULL, v ? m->game->varNames[v] : m->name, v ? TC_MUTED : PC_INK, v ? NULL : "game", TC_MUTED);
    } else
        Book_Line(&sL[L_GUIDE], i, NULL, gGuideTips[g].title, PC_INK, gGuideTips[g].account ? "account" : NULL, TC_RARE);
}

static void DrawGuide(void)
{
    static const char *const st[4] = { "STR", "DEX", "INT", "LUK" };
    char b[96];
    UiScroll *l = &sL[L_GUIDE];
    const int x = LEAF_X;
    BuildGuide();
    snprintf(b, sizeof b, "%d/%d  %d/%d", Guide_SeenCount(), gGuideTipCount, Guide_MgSeenCount(), gMgGuideCount);
    Book_Head(l, b);
    for (int i = l->top; i < l->count && i < l->top + ROWS; i++)
        GuideRow(i);
    if (!l->count)
        return;
    u16 g = sGuide[l->sel];
    int y = LEAF_Y;
    BlkBegin();
    if (g >= GUIDE_DEBUFF) {
        int k = g - GUIDE_DEBUFF;
        Debuff_DrawIcon(k, x, y);
        y += Book_Title(x + 21, y + 2, LEAF_W - 20, Debuff_Name(k), PC_WAX) + 7;
        Debuff_Effect(k, false, b, sizeof b);
        Say(Keep(b), PC_INK);
        if (Debuff_BossEffect(k, b, sizeof b)) {
            Gap();
            Push(K_TEXT, TC_GOLD, "From a Lv 40+ boss", NULL);
            Say(Keep(b), PC_INK);
        }
        if (k >= AIL_COUNT) {
            Gap();
            Push(K_TEXT, TC_MUTED, "Stays until cured", NULL);
        }
        Debuff_Cures(k, b, sizeof b);
        Push(K_RULE, 0, NULL, NULL);
        Push(K_TEXT, TC_MUTED, "Cured by", NULL);
        Say(Keep(b), TC_GREEN);
    } else if (g == GUIDE_LAUNCH) {     // its two items, the towns with its machine
        static const u16 kItem[2] = { ITEM_MYSTERY_BOX, ITEM_UFO_TOKEN };
        static const char *const kFrom[2] = { "Any monster drops it", "Any monster, 1 a try" };
        y += Book_Title(x, y, LEAF_W, "Launch Celebration", TC_EPIC) + 3;
        for (int k = 0; k < 2; k++, y += 20) {
            SubGfx_SetCell((u8)(DROP_CELL + k), kItem[k], x, y, false);
            Hot_Add(x, y, 16, 16, BK_ITEM, kItem[k]);
            Text_SetSmall(true);
            Text_DrawEllipsis(x + 20, y, LEAF_W - 20, gItems[kItem[k]].name, Part_Rarity(gItems[kItem[k]].rarity, true));
            Text_DrawEllipsis(x + 20, y + 9, LEAF_W - 20, kFrom[k], TC_MUTED);
            Text_SetSmall(false);
        }
        Part_Small(x, y + 1, "UFO Catcher", PC_INK);
        y += 10;
        for (int k = 0; k < 3; k++) {
            int lv = LevelOfZone(kLaunchTowns[k]);
            if (lv < 0)
                continue;
            Part_Small(x + 6, y, gLevels[lv].name, TC_RARE);
            Hot_Add(x, y - 1, LEAF_W, 9, BK_MAP, lv);
            y += 9;
        }
        return;
    } else if (g >= GUIDE_CLASS) {      // role, stats, what it is
        const ClassData *c = &gClasses[g - GUIDE_CLASS];
        y += Book_Title(x, y, LEAF_W, c->name, PC_INK);
        snprintf(b, sizeof b, "%s, %s/%s%s", c->role, st[c->apStat[0] - STAT_STR], st[c->apStat[1] - STAT_STR], c->usesMp ? "" : ", no MP");
        Say(Keep(b), TC_RARE);
        Gap();
        Say(c->desc, TC_MUTED);
    } else if (g >= GUIDE_MG) {
        const MgGuide *m = &gMgGuide[(g - GUIDE_MG) >> 3];
        int v = (g - GUIDE_MG) & 7;
        SubGfx_TreeIconPx(BADGE_SLOT, (u16)(UI_ICON_BADGE_MG_CHOP + ((g - GUIDE_MG) >> 3)), x + LEAF_W - 30, y - 1, TREE_TONE_NORMAL, 1, 32, true);
        int ty = y + Book_Title(x, y, LEAF_W - 33, v ? m->game->varNames[v] : m->name, PC_INK) + 1;
        Text_SetSmall(true);
        Text_DrawWrappedN(x, ty, LEAF_W - 33, v ? m->name : m->where, TC_RARE, 2);
        Text_SetSmall(false);
        y += 38;
        Say(v ? m->game->varHints[v] : m->game->hint, TC_MUTED);
    } else {
        y += Book_Title(x, y, LEAF_W, gGuideTips[g].title, PC_INK) + 2;
        Say(gGuideTips[g].text, TC_MUTED);
    }
    DrawBlk(y, LEAF_B);
}

// ------------------------------------------------------------------ the page

static void DrawTabs(void)
{
    for (int k = 0; k < TAB_COUNT; k++) {
        bool on = k == sTab;
        Part_Plate(kTabX[k], 42, kTabW[k], 14, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_SetFlat(on);
        Part_SmallC(kTabX[k] + kTabW[k] / 2, 45, kTab[k], on ? PC_INK : PC_FOLD);
        Text_SetFlat(false);
        Hot_Add(kTabX[k], 42, kTabW[k], 14, H_TAB, k);
    }
    if (Ach_Unclaimed())                // a feat's reward waits
        Mark(kTabX[TAB_FEATS] + kTabW[TAB_FEATS] - 2, 45);
}

static void Draw(void)
{
    const char *bd = sTab == TAB_BESTIARY ? "journal_beasts" : sTab == TAB_STORY && !sFilms ? "journal_road" :
                     sTab == TAB_FEATS && !sTitles ? "journal_case" : "quest_journal";
    bool swap = bd != sBd;
    Hot_Begin();
    sBlkY = -1;
    if (sTab != TAB_LOG && sLog) {
        sLog = false;
        UiCollect_Close();
    }
    if (sTab != TAB_FIND)
        UiFind_Close();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    for (int c = sTab == TAB_BESTIARY ? 4 : sTab == TAB_STORY && sFilms && sStage == -3 ? 2 : 0; c < ICON_CELLS; c++)
        SubGfx_HideCell((u8)c);
    if (sTab != TAB_BESTIARY && sStage != -1 && !(sTab == TAB_STORY && sFilms && sStage == -3)) {
        sStage = -1;
        SubGfx_StageHide();
    }
    if (sTab != TAB_REP)
        SubGfx_NpcFace(-1, 0, 0, false);
    if (sTab != TAB_STORY || sFilms) {
        sGoal = sRaise = 0;
        SubGfx_HeroMini(0, 0, -1, 0, false);
    } else if (!sOnRoad)
        RoadOpen();
    sOnRoad = sTab == TAB_STORY && !sFilms;
    Text_SetPostLook();
    if (swap) {                         // the old page's words off before the new paper lies there
        Part_Swap();
        Ui_Backdrop(bd);
        sBd = bd;
        sPlace = PL_MEADOW;             // (the backdrop's own picture)
        if (sTab == TAB_BESTIARY)
            Home();
    }
    DrawTabs();
    Text_SetFlat(true);
    switch (sTab) {
    case TAB_BESTIARY: DrawBestiary(); break;
    case TAB_STORY:
        if (sFilms)
            DrawFilms();
        else
            DrawStory();
        break;
    case TAB_REP:   DrawRep(); break;
    case TAB_FEATS:
        if (sTitles)
            DrawTitles();
        else
            DrawFeats();
        break;
    case TAB_LOG:
        if (!sLog) {
            sLog = true;
            UiCollect_Open();
        }
        UiCollect_Draw();
        break;
    case TAB_GUIDE: DrawGuide(); break;
    case TAB_FIND:
        UiFind_Open();
        UiFind_Draw();
        break;
    }
    Text_SetFlat(false);
    if (sTab == TAB_STORY) {
        Hot_Button(4, BAR_Y, 48, sFilms ? "Story" : "Films", true, 0, H_FILMS, 0);
        if (sFilms && sL[L_FILM].count)
            Hot_Button(126, BAR_Y, 60, "Watch", true, TC_GREEN, H_WATCH, 0);
        if (Ending_Reached())               // the ending's window again
            Hot_Button(sFilms ? 56 : 126, BAR_Y, sFilms ? 66 : 60, "Ending", true, TC_GOLD, H_ENDING, 0);
    } else if (sTab == TAB_REP) {
        Hot_Button(4, BAR_Y, 78, "Weekly chest", true, 0, H_WEEK, 0);
        int m = Mount_ForTown(sL[L_REP].sel);
        if (m >= 0 && Mount_Owned(m))
            Hot_Button(126, BAR_Y, 60, Mount_Active() == m ? "Walk" : "Ride", true, TC_GREEN, H_RIDE, m);
    }
    if (!(sTab == TAB_FIND && UiFind_Typing()))
        Hot_Button(UI_BACKP_X, BAR_Y + (sTab == TAB_FEATS && !sTitles), UI_BACKP_W, "Back", true, TC_RED, H_BACK, 0);
    Focus_Draw();
}

static void Open(void)
{
    sBd = NULL;
    sStage = -1;
    sTop = 0;
    sFlag = -1;
    sOnRoad = false;
    Ui_PagePanel();
    SubGfx_Acquire();
    SubGfx_UseBig();
    Text_SetPostLook();
    Focus_Reset();
    BuildBeasts();
    sL[L_REP].count = REP_TOWN_COUNT;
    if (Rep_Here() >= 0)                // the town whose ground you're on
        sL[L_REP].sel = (u16)Rep_Here();
    ListShow(&sL[L_REP]);
    ListFit(&sL[L_REP]);
    Draw();
}

static void Close(void)
{
    sLog = false;
    UiCollect_Close();
    UiFind_Close();
    SubGfx_HeroMini(0, 0, -1, 0, false);
    SubGfx_StageEnd();
    SubGfx_TreeIconsFree();
    Text_SetFlat(false);
    Text_SetShop(false);
    SubGfx_Release();
}

static void Picked(void)                // another row of the open list
{
    sTop = sDropRow = 0;
    if (sTab == TAB_LOG)
        UiCollect_Picked();
    else if (sTab == TAB_FIND)
        UiFind_Picked();
}

static void Act(const UiHot *h)
{
    int a = h->arg;
    UiScroll *l = List();
    switch (h->kind) {
    case H_BACK:   Ui_Back(); return;
    case H_TAB:
        if (a == sTab && !sFilms && !sTitles)
            return;
        sTab = (u8)a;
        sFilms = sTitles = false;
        sTop = 0;
        sFlag = -1;
        break;
    case BK_ROW:
        l->sel = (u16)a;
        Picked();
        break;
    case BK_LEAF: {
        int top = l->top + a * l->rows;
        l->top = (u16)(top < 0 ? 0 : top);
        ListFit(l);
        break;
    }
    case BK_ITEM:   UiTip_Show((u16)a, h->x, h->y, h->w, 60, -1, 0); return;
    case BK_MAP:    UiWorldMap_OpenAt(a); return;
    case H_UNKNOWN: Ui_Toast("??? (not found yet)", TC_MUTED); return;
    case H_DROPS: {
        int s = BeastAt(), row = sDropRow + a;
        if (s < 0 || row < 0 || row * DROPS >= gMobDrops[s].listCount)
            return;
        sDropRow = (u8)row;
        break;
    }
    case H_SCROLL: sTop = sTop + a < 0 ? 0 : sTop + a; break;
    case H_FILMS:  sFilms = !sFilms; sTop = 0; break;
    case H_WATCH:  Watch(); return;
    case H_ENDING:
        if (Dungeon_ReviveLevel() >= 0)
            Ui_Toast("Not inside a dungeon", TC_MUTED);
        else
            Ending_Request();
        return;
    case H_FLAG:   sFlag = (s8)(sFlag == a ? -1 : a); break;
    case H_WEEK:   UiVault_Open(false); return;
    case H_RIDE:   Mount_Ride(Mount_Active() == a ? -1 : a); break;
    case H_FILTER: sCat = (u8)((sCat + 1) % FEAT_CATS); sFeatSel = 0; break;
    case H_TITLES: sTitles = !sTitles; break;
    case H_BADGE:  sFeatSel = (u8)a; break;
    case H_CASE: {
        int pages = (sFeats + CASE - 1) / CASE;
        sFeatSel = (u8)((sFeatSel / CASE + pages + a) % pages * CASE);
        break;
    }
    case H_CLAIM:  Claim(); break;
    case H_SHOW:   ShowTitle(); break;
    default: {
        UiHot k = *h;                   // (Draw writes them anew)
        if (!(sTab == TAB_LOG ? UiCollect_Act(&k, false) : UiFind_Act(&k)))
            return;
        Sfx_Play(SND_CURSOR);
        Draw();
        if (k.kind == BK_PIECE)
            UiTip_Show(UiCollect_Pick(), k.x, k.y, 16, 60, -1, 0);
        return;
    }
    }
    Sfx_Play(SND_CURSOR);
    Draw();
}

static bool PadKeys(UiTouch *press)        // the D-pad: true = it was for here (press->down: something pressed)
{
    int x, y;
    UiScroll *l = List();
    Focus_Where(&x, &y);
    const UiHot *at = x >= 0 ? Hot_At(x, y) : NULL;
    if (at && at->kind == BK_ROW && l && (gUiNav & (KEY_UP | KEY_DOWN))) {      // past the leaf's edge the list moves on
        int to = at->arg + ((gUiNav & KEY_DOWN) ? 1 : -1);
        if (to >= 0 && to < l->count && (to < l->top || to >= l->top + l->rows)) {
            l->sel = (u16)to;
            ListShow(l);
            Picked();
            Sfx_Play(SND_CURSOR);
            Draw();
            return true;
        }
    }
    int f = Focus_Nav(gUiNav, press);
    if (f == FOCUS_MOVED) {             // each row, badge, flag or piece shows itself at once
        Focus_Where(&x, &y);
        const UiHot *h = Hot_At(x, y);
        if (h && h->kind == BK_ROW && l && h->arg != l->sel) {
            l->sel = (u16)h->arg;
            Picked();
        } else if (h && h->kind == H_BADGE)
            sFeatSel = (u8)h->arg;
        else if (h && h->kind == H_FLAG)
            sFlag = (s8)h->arg;
        else if (h && h->kind >= BK_LOG && sTab == TAB_LOG)
            UiCollect_Act(h, true);
        Draw();
        return true;
    }
    return f == FOCUS_PRESS;
}

static bool Runs(int kind) { return kind == BK_LEAF || kind == H_CASE || kind == H_SCROLL; }

static void Update(const UiTouch *t)
{
    static u8 drag;                     // 1 the list, 2 the words on the right leaf: a drag moves them, a tap picks
    static bool moved;
    static s16 dx0, dy0, top0;
    static UiHot held;                  // "<" or ">" held: it goes on
    UiTouch press = *t;
    if (sTab == TAB_FIND && UiFind_Typing() && !(t->down && t->y < 57)) {      // the keys own the page; a tab still leaves
        UiFind_Type(t);
        if (!UiFind_Typing())
            Draw();
        return;
    }
    Idle();
    if (sGoal && (t->down || gUiNav)) {  // a press ends the walk: every flag up, the hero by the last
        sGoal = sRaise = 0;
        Draw();
        return;
    }
    if (gUiNav) {
        press.down = false;
        if (PadKeys(&press)) {
            if (press.down) {
                const UiHot *h = Hot_At(press.x, press.y);
                if (h)
                    Act(h);
            }
            return;
        }
    }
    UiScroll *l = List();
    if (drag) {
        if (!t->held || !l) {
            drag = 0;
            const UiHot *h = moved ? NULL : Hot_At(dx0, dy0);
            if (h)
                Act(h);
            return;
        }
        int d = dy0 - t->y;
        moved |= d > 4 || d < -4;
        if (!moved)
            return;
        int top = top0 + d / (drag == 1 ? l->rowH : 8), max = drag == 1 ? l->count - l->rows : sMax;
        top = top > max ? max : top;
        top = top < 0 ? 0 : top;
        if (drag == 1 && top != l->top) {
            l->top = (u16)top;
            Draw();
        } else if (drag == 2 && top != sTop) {
            sTop = top;
            Draw();
        }
        return;
    }
    if (held.w && t->held && !t->down) {
        if (Part_Run(t, held.x, held.y, held.w, held.h))
            Act(&held);
        return;
    }
    held.w = 0;
    if (!t->down)
        return;
    const UiHot *h = Hot_At(t->x, t->y);
    if (h && Runs(h->kind)) {
        held = *h;
        Part_Run(t, held.x, held.y, held.w, held.h);
    } else if (l) {
        drag = Ui_In(t->x, t->y, l->x, l->y, l->w, l->rows * l->rowH) ? 1 :
               sBlkY >= 0 && sMax && Ui_In(t->x, t->y, LEAF_X, sBlkY, LEAF_W, LEAF_B - sBlkY) ? 2 : 0;
        if (drag) {
            moved = false;
            dx0 = (s16)t->x, dy0 = (s16)t->y, top0 = (s16)(drag == 1 ? l->top : sTop);
            return;
        }
    }
    if (h)
        Act(h);
}

static bool JournalBack(void)           // B / Back: Find a level back, the films to the story, the titles to the case
{
    if (sTab == TAB_FIND ? !UiFind_Back() : !sFilms && !sTitles)
        return false;
    sFilms = sTitles = false;
    Draw();
    return true;
}

const UiPageDef gPageJournal = { Open, Update, Close, JournalBack };
