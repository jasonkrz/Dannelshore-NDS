// Speech bubble page: one dialogue line at a time from the NPC being talked
// to. A or a tap advances; after the last line it closes and returns to the
// page that was open before. Quests come before small talk; class trainers
// (trainer.c) add a choice after their last line: pick a class, confirm, done.
// Bulletin boards (npcs.json opens "board") show their notices as parchment sheets instead (see BOARD below).
#include <stdio.h>
#include <string.h>

#include "festival.h"
#include "fixed.h"
#include "inventory.h"
#include "npc.h"
#include "folk.h"
#include "player.h"
#include "croft.h"
#include "quest.h"
#include "rep.h"
#include "text.h"
#include "textfile.h"
#include "trainer.h"
#include "ui_common.h"
#include "ui_scroll.h"
#include "gen/assets.h"
#include "gen/tables.h"
#include "ui_slots.h"
#include "subgfx.h"
#include "level.h"
#include "scene.h"
#include "voice.h"

#define BX 8
#define BY 66
#define BW 240
#define BH 96
#define TEXT_X (BX + 12)
#define TEXT_Y (BY + 10)
#define TEXT_W (BW - 24)

static u8 sLine;
static bool sFresh;      // ignore the A press that opened the page
static int sQ = -1;      // quest being offered / turned in / checked (quests come before small talk)
static u8 sQMode;
static bool sQDone;      // turned in: showing the thanks
static s8 sChoiceMade = -1;   // the option picked at that turn-in (its own reply, if it has one)
static bool sTelling;    // ... and before them how it ended (its done text: each option has a reply of its own)
static bool sChoosing;   // a quest with choices: the options are showing
static u8 sChoiceSel;    // the highlighted option (pad), SEL_NONE at first: no stray A decides
// quest-chain gear (quests.json reward "pick"): the pieces show one per row before the turn-in, like
// WoW's "choose your reward" (one per class family); the one you take goes in your bag. A story choice, if the quest
// has one too, follows the pick.
#define SEL_NONE 0xFF
static bool sPicking;    // the reward pieces are showing
static s8 sPicked = -1;  // the piece taken (index into the quest's pick list), -1 none yet
static u8 sPickSel;      // the highlighted row: a tap or the pad highlights, again (or A) takes it; SEL_NONE at first
static u8 sPickMine;     // your class's piece: where the pad starts
static UiHold sHold;     // ... and a held row shows its tooltip
static TextId sPaged;        // (PAGED_NONE none) long quest text: shown a few lines at a time ([A] More)
static u8 sPage;
#define PAGED_NONE 0xFFFF
static TextHold sSaid, sAsked;       // the text shown, a choice's question
static bool sMore;       // the text goes on past this page
// Back to an NPC whose quest you already took:
// one of their small-talk lines
// (npcs.json "lines"), then the progress. -1 = no lines (the quest text, as before). Once it's done, the hand-in
// goes straight to the quest's own ending (TurnInNow, polish), no everyday line first.
static int sLiner = -1;
#define REW_CELLS 7             // icon cells 0..6: the rewards, the reward pick's rows, an offer's rewards and picks
static u16 sOrder[32];      // small talk: the lines said now, reactive ones first (npc.c Npc_LinesNow)
static u8 sOrderN;
// bulletin boards (BOARD below)
static bool sBoard;                     // talking to a board
static bool sOnBoard;                   // the board is showing (else a notice, in the quest view)
static bool sSheetScene;                // the notice just handed in plays a scene: the board closes for it
#define CHOICE_Y (BY + 44)
#define CHOICE_H 17
#define PICK_Y (BY + 21)        // the reward pick: up to four rows of 18 (an icon's ring) under the quest's name
#define PICK_H 18

#define BTN_Y (BY + BH - 20)
#define PAGE_LINES 5        // lines of quest text a page: from BY + 20 they end on the row above the buttons

// class trainer step (after the small talk)
enum { TR_NONE, TR_SAY, TR_PICK, TR_CONFIRM };
static u8 sTr;                   // TR_*
static int sTrainer = -1;
static const char *sTrSay;       // TR_SAY: "come back at 10" / "already chosen"
static u8 sTrClass[TRAINER_MAX_CLASSES];
static UiScroll sPick = { .x = TEXT_X - 2, .y = BY + 32, .w = TEXT_W + 4, .rowH = 14, .rows = 3 };

// item link popup (tap an underlined item name): UiTip (ui_slots.h)

// White speech bubble: the talk page swaps the ink palette (Text_SetBubble),
// so CHIP_OFF is white, CHIP_EDGE the outline and WHITE the (black) ink.
static void DrawBubble(const NpcData *n)
{
    Reveal_Clear();                                     // (the speech below draws itself in again, if it's still there)
    Text_FillRect(0, 41, 256, 151, TC_CLEAR);
    Ui_HideItemCard();
    UiTip_ClearSpots();
    for (int i = 0; i < REW_CELLS; i++)                 // the turn-in page's reward icons
        SubGfx_HideCell((u8)i);
    Text_LinksBegin();                                  // forget the last view's item links
    Text_LinksEnd();
    if (!n->vision) {                                   // a vision speaks with no name over it (STORY.md: Leira)
        int nw = Text_Width(n->name) + 16;
        Text_Pill(BX + 6, BY - 18, nw, 15, TC_CHIP_OFF, TC_CHIP_EDGE);
        Text_Draw(BX + 14, BY - 17, n->name, TC_GOLD);
    }
    Text_Pill(BX, BY, BW, BH, TC_CHIP_EDGE, TC_CHIP_EDGE);
    Text_Pill(BX + 1, BY + 1, BW - 2, BH - 2, TC_CHIP_OFF, TC_CHIP_OFF);
    for (int i = 0; i < 7; i++) {                       // tail pointing up at the speaker on the top screen
        Text_FillRect(BX + BW - 46 + i, BY - 7 + i, 14 - 2 * i, 1, TC_CHIP_EDGE);
        if (i > 0)
            Text_FillRect(BX + BW - 45 + i, BY - 7 + i, 12 - 2 * i, 1, TC_CHIP_OFF);
    }
    Text_FillRect(BX + BW - 45, BY, 12, 1, TC_CHIP_OFF);
}

// Dialogue text with item links recorded for taps. It appears a few letters a frame, in the speaker's
// voice (voice.h Reveal_Text).
static void Say(int x, int y, int w, const char *text)
{
    Text_LinksBegin();
    Reveal_Text(x, y, w, text, 0);
    Text_LinksEnd();
}

static void MorePage(void)
{
    sMore = true;
    Text_DrawRight(BX + BW - 12, BTN_Y + 2, GLY_A " More \x81 tap", TC_GOLD);
}

// Lines a page: five, or four when five would leave one line alone on the last page.
static int PageLines(const char *text)
{
    int n = 0;
    for (const char *p = text; *p; n++)
        p = Text_WrapSkip(p, TEXT_W, 1);
    return n > PAGE_LINES && n % PAGE_LINES == 1 && n % (PAGE_LINES - 1) != 1 ? PAGE_LINES - 1 : PAGE_LINES;
}

// (a page ended in "what are we trying to feed people,") does a sentence end just before s[i]?
static bool SentenceEnd(const char *s, int i)
{
    if (s[i] != ' ' && s[i] != '\n')
        return false;
    int k = i - 1;
    while (k > 0 && (s[k] == '"' || s[k] == '\'' || s[k] == ')'))
        k--;
    if (k < 0 || (s[k] != '.' && s[k] != '!' && s[k] != '?'))
        return false;
    const char *next = s + i;
    while (*next == ' ' || *next == '\n')
        next++;
    if (*next >= 'a' && *next <= 'z')               // "no combat experience... no formal education"
        return false;
    static const char *const kTitle[] = { "Mr", "Mrs", "Ms", "Dr", "St" };
    for (u32 t = 0; s[k] == '.' && t < sizeof kTitle / sizeof *kTitle; t++) {
        int n = (int)strlen(kTitle[t]);
        if (k >= n && !strncmp(s + k - n, kTitle[t], n) && (k == n || s[k - n - 1] == ' ' || s[k - n - 1] == '"'))
            return false;
    }
    return true;
}

// The page that starts at p, PAGE_LINES at most, broken after its last full sentence when at least half its lines stay.
// Returns the next page's start; *n its lines, *cut where it breaks (NULL: at a line's end).
static const char *SentencePage(const char *p, int *n, const char **cut)
{
    const char *end = Text_WrapSkip(p, TEXT_W, PAGE_LINES), *line = p, *linked = NULL;
    *n = PAGE_LINES;
    *cut = NULL;
    if (!*end)
        return end;
    for (int l = 1; l <= PAGE_LINES; l++) {
        const char *next = Text_WrapSkip(line, TEXT_W, 1);
        for (const char *c = line; c < next; c++) {
            if ((u8)*c == TEXT_LINK && c[1] && c[2]) {  // (an item link's number isn't text)
                c += 2;
                linked = c + 1;
                continue;
            }
            if (l * 2 >= PAGE_LINES && c > p && c != linked && SentenceEnd(p, (int)(c - p))) {
                *n = l;
                *cut = c;
            }
        }
        line = next;
    }
    if (!*cut)
        return end;
    const char *q = *cut;
    while (*q == ' ' || *q == '\n')
        q++;
    return q;
}

// Where the page being read starts, its lines and how many pages there are. Pages end on full sentences unless that
// takes over one page more than filling each does.
static const char *PageOf(TextId id, int *lines, int *pages)
{
    const char *text = id ? Text_Hold(&sSaid, id) : "...", *cut;
    int fill = PageLines(text), plain = 0, whole = 0, n;
    for (const char *p = text; *p; plain++)
        p = Text_WrapSkip(p, TEXT_W, fill);
    for (const char *p = text; *p && whole < 99; whole++)
        p = SentencePage(p, &n, &cut);
    int at = id == sPaged ? sPage : 0;
    if (whole > plain + 1) {
        *lines = fill;
        *pages = plain;
        return Text_WrapSkip(text, TEXT_W, at * fill);
    }
    *pages = whole;
    const char *p = text;
    while (at-- > 0 && *p)
        p = SentencePage(p, &n, &cut);
    *lines = PAGE_LINES;
    if (!*p)
        return p;
    SentencePage(p, lines, &cut);
    if (!cut)
        return p;
    static char sCut[PAGE_LINES * 64 + 1];          // up to the break (a line is 61 letters at most, text.c Wrap); it is
    int len = (int)(cut - p);                       // drawn over many frames, so it outlives this call
    if (len >= (int)sizeof sCut)
        len = sizeof sCut - 1;
    memcpy(sCut, p, len);
    sCut[len] = 0;
    return sCut;
}

// Quest text that may not fit: [A] More until the last page.
static void SayPaged(int y, TextId id)
{
    if (id != sPaged) { sPaged = id; sPage = 0; }
    int lines, pages;
    const char *p = PageOf(id, &lines, &pages);
    Text_LinksBegin();
    Reveal_Text(TEXT_X, y, TEXT_W, p, lines);
    Text_LinksEnd();
    sMore = sPage + 1 < pages;
    if (sMore)
        MorePage();
}

static void Btn(int x, int w, const char *s, bool accent)
{
    Text_Pill(x, BTN_Y, w, 16, accent ? TC_CHIP_ON : TC_CHIP_OFF, accent ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(x + w / 2, BTN_Y + 2, s, accent ? TC_GOLD : TC_WHITE);
}

// Item rewards on the turn-in page (polish: only EXP / meso showed there; the items went by in the loot
// feed). Each is its icon + name (an item link: tap shows the card) + count, in rows of REW_ROW_H under the text.
#define REW_CELL0 0             // icon cells 0..2 (the item card uses ITEM_CARD_CELL)
#define REW_MAX 3
#define REW_ROW_H 18            // the icon's ring is 18 px tall
#define REW_ICON_W 19

static void RewName(char *b, int n, const ItemStack *r)
{
    int o = snprintf(b, n, "%c%c%c", TEXT_LINK, r->item / 255 + 1, r->item % 255 + 1);
    if (r->count > 1)
        snprintf(b + o, n - o, " x%u", r->count);
}

// Lay the rewards out like words, from `top` (the rings' top edge). Returns the rows used, or 99 when one is wider
// than a row. draw = false only measures; ellipsis = one per row, cut to fit (plain names, the last resort).
// What the turn-in gives: the piece you picked first, then the quest's own items (REW_MAX at most).
static int RewList(const QuestDef *d, ItemStack *rs)
{
    int n = 0;
    if (sPicked >= 0 && sPicked < d->pickCount)
        rs[n++] = gQuestRewards[d->pickFirst + sPicked];
    for (int i = 0; i < d->rewCount && n < REW_MAX; i++)
        rs[n++] = gQuestRewards[d->rewFirst + i];
    return n;
}

static int RewFlow(const QuestDef *d, int top, bool draw, bool ellipsis)
{
    ItemStack rs[REW_MAX];
    int x = TEXT_X, row = 0, n = RewList(d, rs);
    char b[24];
    for (int i = 0; i < n; i++) {
        const ItemStack *r = &rs[i];
        RewName(b, sizeof b, r);
        int w = REW_ICON_W + Text_Width(b);
        if (ellipsis) { x = TEXT_X; row = i; }
        else if (w > TEXT_W) return 99;
        else if (x > TEXT_X && x + w > TEXT_X + TEXT_W) { x = TEXT_X; row++; }
        if (draw) {
            int y = top + row * REW_ROW_H, ty = y + (Text_LineH() == TEXT_LINE_H ? 4 : 6);
            UiTip_Icon((u8)(REW_CELL0 + i), r->item, x, y + 1);
            if (ellipsis) {
                if (r->count > 1) snprintf(b, sizeof b, " x%u", r->count);
                else b[0] = 0;
                int cw = Text_Width(b);
                int ex = Text_DrawEllipsis(x + REW_ICON_W, ty, TEXT_W - REW_ICON_W - cw, gItems[r->item].name, TC_BLUE);
                Text_Draw(ex, ty, b, TC_WHITE);
            } else {
                Text_Draw(x + REW_ICON_W, ty, b, TC_WHITE);
            }
        }
        x += w + 8;
    }
    return row + 1;
}

// The rewards from `top` down to the buttons: normal font, else the small one, else (a page of their own only)
// one per row cut to fit. false = no room here (they get the next page).
static bool DrawRewards(const QuestDef *d, int top, bool ownPage)
{
    int room = (BTN_Y - 1 - top) / REW_ROW_H;
    bool small = false, ellipsis = false;
    if (RewFlow(d, top, false, false) > room) {
        Text_SetSmall(true);
        small = true;
        if (RewFlow(d, top, false, false) > room) {
            if (!ownPage) { Text_SetSmall(false); return false; }
            Text_SetSmall(false);
            small = false;
            ellipsis = true;
        }
    }
    Text_SetSmall(small);
    Text_LinksResume();                     // after the dialogue's own links
    RewFlow(d, top, true, ellipsis);
    Text_LinksEnd();
    Text_SetSmall(false);
    return true;
}

// "+100 EXP  +M50 +2*" at (x, y); the x after it. A zero part is left out (Dirty Work said "+100 EXP  +0"), and a
// vision pays nothing.
// standing a turn-in costs (the quest's reward rep_loss, or the option picked): " Valkyrie Encampment
// -2,500" after the pay, in red, cut to end by maxX
static int DrawLoss(int x, int y, u8 town, u16 pts, int maxX)
{
    if (town == 0xFF || town >= REP_TOWN_COUNT || !pts || x + 12 >= maxX)
        return x;
    char b[56], m[12];
    Ui_FormatThousands(m, sizeof m, pts);
    if (pts >= REP_LOSS_TO_HOSTILE)                     // a "rep_set": where it leaves you
        snprintf(b, sizeof b, "%s: %s", gRepTowns[town].name, pts == REP_LOSS_TO_HATED ? "Hated" :
                 pts == REP_LOSS_TO_HOSTILE ? "Hostile" : "Stranger");
    else
        snprintf(b, sizeof b, "%s -%s", gRepTowns[town].name, m);
    x += 6;
    return Text_DrawFit(x, y, maxX - x, b, pts == REP_LOSS_TO_STRANGER ? TC_GOLD : TC_RED);
}

static const QuestChoice sLossOwnLine = { .lossTown = 0xFF };   // DrawPay's ch: the loss is drawn already

static int DrawPay(const QuestDef *d, int x, int y, bool life, const QuestChoice *ch, int maxX)
{
    char b[48], e[16], m[16];
    b[0] = 0;
    u32 exp = Quest_Exp((int)(d - gQuests));          // a seasonal notice / work order: by your level
    Ui_FormatThousands(e, sizeof e, exp);
    Ui_FormatThousands(m, sizeof m, d->meso);
    if (exp && d->meso)
        snprintf(b, sizeof b, "+%s EXP  +\x80%s", e, m);
    else if (exp)
        snprintf(b, sizeof b, "+%s EXP", e);
    else if (d->meso)
        snprintf(b, sizeof b, "+\x80%s", m);
    if (b[0])
        x = Text_Draw(x, y, b, TC_GREEN);
    if (d->grist) {
        snprintf(b, sizeof b, " +%u", d->grist);
        x = Text_Draw(x, y, b, TC_GREEN);
        x = Text_Draw(x + 2, y, "\x82", TC_RARE);
    }
    if (life && d->lifeSkill && d->lifeSkill - 1 < LIFE_COUNT) {   // a work order: its life skill EXP (not beside OK: the toast says it)
        snprintf(b, sizeof b, "  +%lu %s", (unsigned long)Quest_LifeExp((int)(d - gQuests)),
                 gLifeSkills[d->lifeSkill - 1].name);
        x = Text_Draw(x, y, b, TC_GREEN);
    }
    if (ch == &sLossOwnLine)                         // DrawQuest gave the lost standing its own line
        return x;
    x = DrawLoss(x, y, d->lossTown, d->lossPts, maxX);
    if (ch)
        x = DrawLoss(x, y, ch->lossTown, ch->lossPts, maxX);
    if (ch && ch->lossTown2 != 0xFF)                 // Spared: a second town's standing
        x = DrawLoss(x, y, ch->lossTown2, ch->lossPts2, maxX);
    return x;
}

// An offer's terms under its last words (they only showed on the Quests page, once accepted):
// its goals, EXP / meso, and the items: as on the thanks page, or, with a piece to choose, one row of icons.
static void IconRow(const QuestDef *d, int top)
{
    int x = TEXT_X, cell = REW_CELL0, n = d->rewCount < REW_MAX ? d->rewCount : REW_MAX;
    char b[12];
    Text_SetSmall(true);
    for (int i = 0; i < n; i++) {
        const ItemStack *r = &gQuestRewards[d->rewFirst + i];
        b[0] = 0;
        if (r->count > 1)
            snprintf(b, sizeof b, "x%u", r->count);
        UiTip_Icon((u8)cell++, r->item, x, top + 1);
        x = Text_Draw(x + REW_ICON_W, top + 6, b, TC_WHITE) + 4;
    }
    if (d->pickCount) {
        x = Text_Draw(x, top + 6, "Pick one", TC_MUTED) + 4;
        for (int i = 0; i < d->pickCount && cell < REW_CELLS; i++, x += REW_ICON_W + 1)
            UiTip_Icon((u8)cell++, gQuestRewards[d->pickFirst + i].item, x, top + 1);
    }
    Text_SetSmall(false);
}

static bool DrawTerms(const QuestDef *d, int top, bool ownPage)   // false: no room here (they get the next page)
{
    char gt[3][96];
    int ng = d->goalCount < 3 ? d->goalCount : 3;
    // the
    // standing a quest costs shows on the thanks page once it's handed in, not on the offer
    bool pay = d->exp || d->meso || d->grist, items = d->rewCount || d->pickCount, small = false;
    for (int g = 0; g < ng; g++) {
        Quest_GoalText(sQ, g, gt[g], sizeof gt[g]);
        if (Text_Width(gt[g]) > TEXT_W)
            small = true;
    }
    int room = BTN_Y - 1 - top - (items ? REW_ROW_H : 0);
    if ((ng + pay) * TEXT_LINE_H > room) {
        if (!ownPage)
            return false;
        small = true;
    }
    if (!ng && !pay && !items)
        return true;
    Text_SetSmall(small);
    int lh = small ? Text_LineH() + 2 : TEXT_LINE_H, y = top;
    for (int g = 0; g < ng; g++, y += lh) {
        const QuestGoal *goal = &gQuestGoals[d->goalFirst + g];
        int x = Text_DrawGoal(TEXT_X, y, TEXT_W, gt[g], Quest_Have(sQ, g) >= goal->n ? TC_GREEN : TC_WHITE);
        if (goal->kind == QGOAL_ITEM || goal->kind == QGOAL_USE)
            UiTip_Spot(goal->target, TEXT_X, y, x - TEXT_X, lh);
    }
    if (pay) {
        DrawPay(d, TEXT_X, y, true, &sLossOwnLine, TEXT_X + TEXT_W);   // (no standing on the offer)
        y += lh;
    }
    Text_SetSmall(false);
    if (d->pickCount || (d->rewCount && !DrawRewards(d, y, false)))
        IconRow(d, y);                                  // (... or their names don't fit)
    return true;
}

// Paged text with something to show under it: false = more text to come. *top = where that goes, *own = it has the
// page after the text's last one to itself.
static bool SayThen(TextId id, int *top, bool *own)
{
    int page, pages;
    const char *p = PageOf(id, &page, &pages);
    *own = id == sPaged && sPage > 0 && sPage >= pages;
    *top = BY + 20;
    sMore = false;
    if (*own)
        return true;
    SayPaged(BY + 20, id);
    if (sMore)
        return false;
    int lines = page;                            // lines on this (the last) page
    for (int k = 1; k < page; k++)
        if (!*Text_WrapSkip(p, TEXT_W, k)) { lines = k; break; }
    *top = BY + 20 + lines * TEXT_LINE_H + 2;
    return true;
}

// Handing a quest in (polish): straight to its own ending. It used to show one of the NPC's everyday lines
// and a Turn in button first (Brann: "The camp runs on fire, food and scouts." before "Kit for the road"), and an NPC
// with no lines said "You did it? Let's see...". A decision shows its options at once.
static void TurnInNow(void)
{
    if (gQuests[sQ].pickCount && sPicked < 0) {
        sPicking = true;
        sPickSel = SEL_NONE;
        sPickMine = 0;
        sHold.on = false;
        for (int i = 0; i < gQuests[sQ].pickCount; i++)     // the pad starts on your class's piece
            if (Player_ItemClassMask(gQuestRewards[gQuests[sQ].pickFirst + i].item) & BIT(gPlayer.classId)) {
                sPickMine = (u8)i;
                break;
            }
    } else if (gQuests[sQ].choiceCount && Quest_FlagChoice(sQ) >= 0) {   // the outcome is set already
        int fc = Quest_FlagChoice(sQ);                                      // (the dragon netted: Spared), no question
        if (Quest_TurnIn(sQ, fc, sPicked)) {
            sChoiceMade = (s8)fc;
            sQDone = true;
            sSheetScene = Quest_TurnInScene(sQ) != 0xFF;
        }
    } else if (gQuests[sQ].choiceCount && Quest_DoneFirst(sQ)) {   // it was never seen: every option
        sTelling = true;                                            // answers with its own words
    } else if (gQuests[sQ].choiceCount) {
        sChoosing = true;
        sChoiceSel = SEL_NONE;
    } else if (Quest_TurnIn(sQ, -1, sPicked)) {
        sQDone = true;
        sSheetScene = Quest_TurnInScene(sQ) != 0xFF;
    }
}

static void DrawQuest(void)
{
    const NpcData *n = Npc_TalkData();
    const QuestDef *d = &gQuests[sQ];
    DrawBubble(n);
    Text_DrawFit(TEXT_X, BY + 6, BW - 24 - (sPicking ? 56 : 0), d->name, d->hard ? TC_EPIC : TC_GOLD);
    if (sQDone) {
        const QuestChoice *ch = sChoiceMade >= 0 ? &gQuestChoices[d->choiceFirst + sChoiceMade] : NULL;
        TextId said = Quest_SaidText(sQ, sChoiceMade);                  // the option's own reply first
        int top;
        bool own;
        if (!SayThen(said, &top, &own))
            return;
        // the standing it cost: "Valkyrie Encampment -2,500" in red on its own line above the pay.
        // Beside OK it had ~20 px and scrolled past as "cam" ... "nt". No room under the reply: on a page of its own.
        u8 lt = 0xFF;
        u16 lp = 0;
        if (ch && ch->lossTown != 0xFF) {
            lt = ch->lossTown;
            lp = ch->lossPts;
        } else if (d->lossTown != 0xFF) {
            lt = d->lossTown;
            lp = d->lossPts;
        }
        // with items too, if a row is free under them
        bool lossLine = lt != 0xFF && ((!d->rewCount && sPicked < 0) ||
                                       RewFlow(d, top, false, false) <= (BTN_Y - TEXT_LINE_H - 1 - top) / REW_ROW_H);
        if (lossLine && !own && top > BTN_Y - TEXT_LINE_H) {
            MorePage();
            return;
        }
        if ((d->rewCount || sPicked >= 0) && !DrawRewards(d, top, own)) {
            MorePage();
            return;
        }
        if (lossLine)
            DrawLoss(TEXT_X - 6, BTN_Y - TEXT_LINE_H, lt, lp, TEXT_X + TEXT_W);
        DrawPay(d, TEXT_X, BTN_Y + 2, false, lossLine ? &sLossOwnLine : ch, BX + BW - 84);   // beside OK
        Btn(BX + BW - 80, 68, GLY_A " OK", true);
        return;
    }
    if (sQMode == QNPC_TALK) {                     // a talk goal: what this NPC has to say
        SayPaged(BY + 20, Quest_TalkText(sQ));
        if (sMore)
            return;
        Btn(BX + BW - 64, 52, GLY_A " OK", true);
        return;
    }
    if (sQMode == QNPC_TURNIN && sPicking) {       // the chain's gear: one piece per row, yours in gold
        Text_DrawRight(BX + BW - 12, BY + 6, "Pick one", TC_MUTED);
        for (int i = 0; i < d->pickCount; i++) {
            int y = PICK_Y + i * PICK_H;
            u16 it = gQuestRewards[d->pickFirst + i].item;
            const ItemData *id = &gItems[it];
            bool mine = Player_ItemClassMask(it) & BIT(gPlayer.classId);
            bool sel = i == sPickSel;
            Text_Pill(TEXT_X - 4, y, TEXT_W + 8, PICK_H - 1, sel ? TC_CHIP_ON : TC_CHIP_OFF,
                      sel ? TC_GOLD : TC_CHIP_EDGE);
            UiTip_Icon((u8)(REW_CELL0 + i), it, TEXT_X - 2, y - 1);   // (dimmed, it vanished)
            // what it is: the weapon type or slot, then its first stat (a weapon's attack, armour's DEF)
            char k[32];
            int o = snprintf(k, sizeof k, "%s", UiCard_GearKind(id));
            if (id->modCount && o < (int)sizeof k)
                snprintf(k + o, sizeof k - o, " %s+%d", gStatLabel[id->mods[0].stat], id->mods[0].value);
            int kw = Text_Width(k);
            Text_DrawRight(TEXT_X + TEXT_W, y + 2, k, TC_MUTED);
            Text_DrawEllipsis(TEXT_X + REW_ICON_W, y + 2, TEXT_W - REW_ICON_W - kw - 6, id->name,
                              mine ? TC_GOLD : TC_MUTED);
        }
        return;
    }
    if (sQMode == QNPC_TURNIN && sTelling) {       // how it ended, then the question
        SayPaged(BY + 20, Quest_SaidText(sQ, -1));
        if (!sMore) {
            MorePage();
            sMore = false;                          // (the last page: A goes on to the options)
        }
        return;
    }
    if (sQMode == QNPC_TURNIN && sChoosing) {      // the decision: one option per row
        Reveal_Text(TEXT_X, BY + 20, TEXT_W, d->ask ? Text_Hold(&sAsked, Quest_AskText(sQ)) : "What will you do?", 2);
        for (int i = 0, shown = Quest_ChoicesShown(sQ); i < shown; i++) {   // (not a flagged one:)
            int y = CHOICE_Y + i * CHOICE_H;
            const QuestChoice *c = &gQuestChoices[d->choiceFirst + i];
            bool open = Quest_ChoiceOpen(c, NULL, 0);    // a stat / standing you don't have: dimmed, says why
            bool sel = i == sChoiceSel;
            Text_Pill(TEXT_X - 4, y, TEXT_W + 8, CHOICE_H - 2, sel ? TC_CHIP_ON : TC_CHIP_OFF,
                      sel ? TC_GOLD : open ? TC_CHIP_EDGE : TC_CHIP_OFF);
            Text_DrawFit(TEXT_X + 2, y + 1, TEXT_W - 4, Quest_OptionLabel(sQ, i), open ? TC_GOLD : TC_MUTED);
        }
        return;
    }
    if (sQMode == QNPC_TURNIN) {
        // only if TurnInNow couldn't (it hands in at once); words that fit any speaker, a vision too
        Reveal_Text(TEXT_X, BY + 20, TEXT_W, "The task is done.", 0);
        Btn(BX + BW - 96, 84, GLY_A " Complete", true);
        return;
    }
    if (sQMode == QNPC_PROGRESS) {
        SayPaged(BY + 20, sLiner >= 0 ? gNpcLines[sLiner] : Quest_Text(sQ));
        if (sMore)
            return;
        // each goal named, not just "0/10  0/2" (a new player at Holt couldn't tell which count was the fishing);
        // the small font when the names don't fit beside OK
        int x = TEXT_X, right = BX + BW - 64 - 6, ng = d->goalCount < 2 ? d->goalCount : 2, tw = 0;
        char gt[2][96];
        for (int g = 0; g < ng; g++) {
            Quest_GoalText(sQ, g, gt[g], sizeof gt[g]);
            tw += Text_Width(gt[g]) + (g ? 10 : 0);
        }
        bool small = tw > right - x;
        Text_SetSmall(small);
        for (int g = 0; g < ng; g++) {
            const QuestGoal *goal = &gQuestGoals[d->goalFirst + g];
            int w = g + 1 < ng ? (right - x) * 11 / 20 : right - x;   // the first of two keeps a little over half
            if (Text_Width(gt[g]) < w) w = Text_Width(gt[g]);
            x = Text_DrawGoal(x, BTN_Y + (small ? 4 : 2), w, gt[g],
                                  Quest_Have(sQ, g) >= goal->n ? TC_GREEN : TC_MUTED) + (small ? 6 : 10);
        }
        Text_SetSmall(false);
        Btn(BX + BW - 64, 52, GLY_A " OK", true);
        return;
    }
    int top;
    bool own;
    if (!SayThen(Quest_Text(sQ), &top, &own))
        return;
    if (!DrawTerms(d, own ? top : top + 4, own)) {      // (a gap after the story)                      // its goals and what it pays
        MorePage();
        return;
    }
    Btn(BX + BW - 150, 76, GLY_A " Accept", true);
    Btn(BX + BW - 68, 56, sBoard ? "Back" : "Later", false);
}

// ------------------------------------------------------------------ BOARD
// A board shows its notices
// pinned on cork, up to six at a time (the pad pages on): finished ones stamped DONE (tap to hand in), open ones, the
// ones you've taken (their progress), and the ones you're too green for, faded with their level. Tap one, or pick it
// with the pad and press A, to read it in the usual quest view; Accept / Hand in / OK / Later / B come back to the
// board, so several notices can be taken in one visit. Each notice belongs to one town's board (quests.json "board")
// or to every board.
enum { SH_READY, SH_OPEN, SH_TAKEN, SH_LOCKED, SH_KINDS };
#define BOARD_MAX   24
#define SHEETS_PER  6
#define SHEET_W     74
#define SHEET_H     56
#define SHEET_X0    12
#define SHEET_DX    80
#define SHEET_Y0    50
#define SHEET_DY    62
#define BOARD_FOOT  175
static u16 sSheet[BOARD_MAX];
static u8 sSheetSt[BOARD_MAX], sSheetN, sSheetSel;

static void BuildBoard(void)
{
    const NpcData *n = Npc_TalkData();
    int npc = n ? (int)(n - gNpcs) : -1;
    u16 zone = gLevel.info ? gLevel.info->zone : 0;
    sSheetN = 0;
    for (int kind = 0; kind < SH_KINDS; kind++)       // done first, then open, taken, faded
        for (int q = 0; q < QUEST_COUNT && sSheetN < BOARD_MAX; q++) {
            const QuestDef *d = &gQuests[q];
            u16 bz = Quest_BoardZone(q);                // a notice taken at another board: not this one's
            if ((d->giver != npc && d->turnIn != npc) || d->autoStart || (bz && bz != zone))
                continue;
            int st = gQuest.state[q] == QS_ACTIVE ? (d->turnIn == npc && Quest_Ready(q) ? SH_READY : SH_TAKEN)
                   : d->giver == npc && Quest_Available(q) ? SH_OPEN
                   : d->giver == npc && Quest_WaitsForLevel(q) && d->lv <= gPlayer.level + 15 ? SH_LOCKED : -1;
            if (st == kind) {
                sSheet[sSheetN] = (u16)q;
                sSheetSt[sSheetN++] = (u8)st;
            }
        }
    if (sSheetSel >= sSheetN)
        sSheetSel = sSheetN ? sSheetN - 1 : 0;
}

static void SheetPos(int i, int *x, int *y)          // slot on this page, a little crooked per notice
{
    int k = i % SHEETS_PER, q = sSheet[i];
    *x = SHEET_X0 + (k % 3) * SHEET_DX + (q * 7) % 5 - 2;
    *y = SHEET_Y0 + (k / 3) * SHEET_DY + (q * 3) % 3 - 1;
}

// each sheet's kind (festival, work order, weekly, daily: Quest_KindIcon) in its corner: tree-icon slots
// SHEET_ICON..+SHEETS_PER-1 (the home menu's 0..10 are closed while the board is up)
#define SHEET_ICON 16
static void SheetIconsOff(void)
{
    for (int k = 0; k < SHEETS_PER; k++)
        SubGfx_TreeIconPx((u8)(SHEET_ICON + k), 0, 0, 0, TREE_TONE_NORMAL, 1, 16, false);
}

static void DrawSheet(int i)
{
    int x, y, q = sSheet[i], st = sSheetSt[i];
    const QuestDef *d = &gQuests[q];
    bool sel = i == sSheetSel;
    SheetPos(i, &x, &y);
    Text_FillRect(x + 2, y + 2, SHEET_W, SHEET_H, TC_CHIP_EDGE);              // shadow on the cork
    Text_FillRect(x, y, SHEET_W, SHEET_H, sel ? TC_CHIP_ON : TC_CHIP_OFF);    // the parchment
    for (int k = 2; k < SHEET_W - 2; k += 5)                                   // a ragged bottom edge
        Text_FillRect(x + k, y + SHEET_H - 1, 2, 1, TC_CHIP_EDGE);
    if (sel) {                                                                 // picked: a gold rim
        Text_FillRect(x - 1, y - 1, SHEET_W + 2, 1, TC_GOLD);
        Text_FillRect(x - 1, y + SHEET_H, SHEET_W + 2, 1, TC_GOLD);
        Text_FillRect(x - 1, y, 1, SHEET_H, TC_GOLD);
        Text_FillRect(x + SHEET_W, y, 1, SHEET_H, TC_GOLD);
    }
    Text_FillRect(x + SHEET_W / 2 - 2, y - 2, 5, 5, TC_RED);                  // the pin
    Text_FillRect(x + SHEET_W / 2 - 1, y - 1, 1, 1, TC_CHIP_ON);
    const char *name = d->name;
    if (!strncmp(name, "NOTICE: ", 8))
        name += 8;
    u16 kind = Quest_KindIcon(q);
    if (kind)                                                                  // its kind, top right
        SubGfx_TreeIconPx((u8)(SHEET_ICON + i % SHEETS_PER), kind, x + SHEET_W - 15, y - 3, TREE_TONE_NORMAL, 1, 16, true);
    Text_SetSmall(true);
    u8 ink = st == SH_LOCKED ? TC_MUTED : d->hard ? TC_EPIC : TC_GOLD;
    Text_DrawWrappedN(x + 4, y + 5, SHEET_W - 8 - (kind ? 12 : 0), name, ink, 3);
    char b[40];
    int by = y + SHEET_H - Text_LineH() - 3;
    if (st == SH_READY) {                                                      // a red rubber stamp
        Text_FillRect(x + 6, by - 3, SHEET_W - 12, 1, TC_RED);
        Text_FillRect(x + 6, by + Text_LineH() + 1, SHEET_W - 12, 1, TC_RED);
        Text_FillRect(x + 6, by - 3, 1, Text_LineH() + 5, TC_RED);
        Text_FillRect(x + SHEET_W - 7, by - 3, 1, Text_LineH() + 5, TC_RED);
        Text_DrawCentered(x + SHEET_W / 2, by, "DONE! Hand in", TC_RED);
    } else if (st == SH_TAKEN && Quest_Ready(q) && d->turnIn < NPC_COUNT) {   // a work order: its client
        const char *who = strrchr(gNpcs[Quest_HandInNpc(q)].name, ' ');
        snprintf(b, sizeof b, "Done: %s", who ? who + 1 : gNpcs[Quest_HandInNpc(q)].name);
        Text_Draw(x + 4, by, b, TC_GREEN);
    } else if (st == SH_TAKEN) {
        int have = d->goalCount ? Quest_Have(q, 0) : 0, need = d->goalCount ? gQuestGoals[d->goalFirst].n : 0;
        if (need > 1)
            snprintf(b, sizeof b, "Taken  %d/%d", have < need ? have : need, need);
        else
            snprintf(b, sizeof b, "Taken");
        Text_Draw(x + 4, by, b, TC_GREEN);
    } else if (st == SH_LOCKED) {
        snprintf(b, sizeof b, "Needs Lv %u", d->lv);
        Text_Draw(x + 4, by, b, TC_RED);
    } else {
        snprintf(b, sizeof b, "Lv %u", d->lv);
        Text_Draw(x + 4, by, b, TC_MUTED);
        if (d->meso) {
            snprintf(b, sizeof b, "\x80%lu", (unsigned long)d->meso);
            Text_DrawRight(x + SHEET_W - 4, by, b, TC_GOLD);
        }
    }
    Text_SetSmall(false);
}

static void DrawBoard(void)
{
    Reveal_Clear();
    Text_FillRect(0, 41, 256, 151, TC_CLEAR);
    Ui_HideItemCard();
    UiTip_ClearSpots();
    for (int i = 0; i < REW_CELLS; i++)
        SubGfx_HideCell((u8)i);
    Text_LinksBegin();
    Text_LinksEnd();
    Text_FillRect(4, 43, 248, 130, TC_LEGEND);                                 // the frame
    Text_FillRect(7, 46, 242, 124, TC_CELL);                                   // cork
    for (int k = 0; k < 90; k++) {                                             // its grain
        u32 h = (u32)k * 2654435761u;
        Text_FillRect(8 + (int)(h % 240), 47 + (int)((h >> 8) % 122), 1 + (int)((h >> 20) & 1), 1, TC_CHIP_EDGE);
    }
    SheetIconsOff();
    int page = sSheetSel / SHEETS_PER, pages = (sSheetN + SHEETS_PER - 1) / SHEETS_PER;
    if (!sSheetN) {                                                            // nothing pinned today
        int x = 128 - SHEET_W, y = 80;
        Text_FillRect(x + 2, y + 2, SHEET_W * 2, 40, TC_CHIP_EDGE);
        Text_FillRect(x, y, SHEET_W * 2, 40, TC_CHIP_OFF);
        Text_FillRect(128 - 2, y - 2, 5, 5, TC_RED);
        Text_DrawWrapped(x + 6, y + 8, SHEET_W * 2 - 12, "No notices for you today.", TC_WHITE);
    }
    for (int i = page * SHEETS_PER; i < sSheetN && i < (page + 1) * SHEETS_PER; i++)
        DrawSheet(i);
    char b[24];
    if (pages > 1) {
        snprintf(b, sizeof b, "< %d/%d >", page + 1, pages);
        Text_DrawCentered(160, BOARD_FOOT + 2, b, TC_GOLD);
    }
    Text_Pill(196, BOARD_FOOT, 56, 16, TC_CHIP_OFF, TC_RED);
    Text_DrawCentered(224, BOARD_FOOT + 2, "Back", TC_WHITE);
    if (Festival_BoardSwapOn() && sSheetN > 1) {                               // Mischief Night's prank
        Text_Pill(6, BOARD_FOOT, 56, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
        Text_DrawCentered(34, BOARD_FOOT + 2, "Swap", TC_WHITE);
    }
}

static void SwapNotices(void)               // Mischief Night: the notices pinned in each other's places
{
    for (int i = 0, j = sSheetN - 1; i < j; i++, j--) {
        u16 q = sSheet[i]; sSheet[i] = sSheet[j]; sSheet[j] = q;
        u8 st = sSheetSt[i]; sSheetSt[i] = sSheetSt[j]; sSheetSt[j] = st;
    }
    Festival_SwapNotices();
    DrawBoard();
}

static void DrawQuest(void);
static void TurnInNow(void);

static void ShowBoard(void)
{
    sQ = -1;
    sOnBoard = true;
    sPaged = PAGED_NONE;
    sMore = false;
    Text_SetBoardLook();
    BuildBoard();
    DrawBoard();
}

static void OpenSheet(int i)
{
    int q = sSheet[i];
    if (sSheetSt[i] == SH_LOCKED) {
        char b[48];
        snprintf(b, sizeof b, "Needs Lv %u", gQuests[q].lv);
        Ui_Toast(b, TC_RED);
        return;
    }
    sQ = q;
    sQMode = sSheetSt[i] == SH_READY ? QNPC_TURNIN : sSheetSt[i] == SH_TAKEN ? QNPC_PROGRESS : QNPC_OFFER;
    sQDone = sTelling = sChoosing = sPicking = false;
    sChoiceMade = sPicked = -1;
    sPaged = PAGED_NONE;
    sMore = false;
    sLiner = -1;                                     // the notice's own text, never a liner
    sOnBoard = false;
    SheetIconsOff();
    Text_SetBubble(true);
    if (sQMode == QNPC_TURNIN)
        TurnInNow();
    DrawQuest();
}

// a notice's view is done (accepted, handed in, put back): back to the board, or out for a scene
static void QuestExit(void)
{
    if (!sBoard || sSheetScene) {
        Ui_PopPage();
        return;
    }
    ShowBoard();
}

// Something was just settled with this NPC (handed in, accepted, a talk heard): what they have for you next comes at
// once (it took another talk; only an offer after a hand-in went on). Put off with
// Later or B it closes. Not on a board (it stays open for this), nor when a scene is due (it plays as the bubble closes).
static bool NextBusiness(void)
{
    const NpcData *n = Npc_TalkData();
    u8 m;
    int q = !n || sBoard || Scene_Active() ? -1 : Quest_ForNpc((int)(n - gNpcs), &m);
    if (q < 0 || (m != QNPC_TALK && m != QNPC_TURNIN && m != QNPC_OFFER))
        return false;
    sQ = q;
    sQMode = m;
    sQDone = sTelling = sChoosing = sPicking = false;
    sChoiceMade = sPicked = -1;
    sPaged = PAGED_NONE;
    sMore = false;
    sLiner = -1;
    if (m == QNPC_TURNIN)
        TurnInNow();
    DrawQuest();
    return true;
}

static void UpdateBoard(const UiTouch *t)
{
    if ((gUiKeysDown & KEY_B) || (t->down && t->x >= 196 && t->y >= BOARD_FOOT - 2)) {
        Ui_PopPage();
        return;
    }
    if (t->down) {
        int page = sSheetSel / SHEETS_PER;
        for (int i = page * SHEETS_PER; i < sSheetN && i < (page + 1) * SHEETS_PER; i++) {
            int x, y;
            SheetPos(i, &x, &y);
            if (t->x >= x - 2 && t->x < x + SHEET_W + 2 && t->y >= y - 3 && t->y < y + SHEET_H + 2) {
                sSheetSel = (u8)i;
                OpenSheet(i);
                return;
            }
        }
        if (t->y >= BOARD_FOOT - 2 && t->x < 64 && Festival_BoardSwapOn() && sSheetN > 1) {
            SwapNotices();
            return;
        }
        if (t->y >= BOARD_FOOT - 2 && t->x >= 130 && t->x < 190 && sSheetN > SHEETS_PER) {   // < n/m >: next page
            int pages = (sSheetN + SHEETS_PER - 1) / SHEETS_PER, p = (sSheetSel / SHEETS_PER + (t->x >= 160 ? 1 : pages - 1)) % pages;
            sSheetSel = (u8)(p * SHEETS_PER);
            DrawBoard();
        }
        return;
    }
    int d = (gUiKeysDown & KEY_RIGHT) ? 1 : (gUiKeysDown & KEY_LEFT) ? -1 : (gUiKeysDown & KEY_DOWN) ? 3 :
            (gUiKeysDown & KEY_UP) ? -3 : 0;
    if (d && sSheetN) {
        int s = sSheetSel + d;
        if (s >= 0 && s < sSheetN) { sSheetSel = (u8)s; DrawBoard(); }
        return;
    }
    if ((gUiKeysDown & KEY_A) && sSheetN)
        OpenSheet(sSheetSel);
}

static void DrawTrainer(void)
{
    const NpcData *n = Npc_TalkData();
    const TrainerDef *t = &gTrainers[sTrainer];
    char b[64];
    DrawBubble(n);
    if (sTr == TR_SAY) {
        Reveal_Text(TEXT_X, TEXT_Y, TEXT_W, sTrSay, 0);
        Btn(BX + BW - 80, 68, GLY_A " OK", true);
        return;
    }
    if (sTr == TR_PICK) {
        Reveal_Text(TEXT_X, BY + 6, TEXT_W, t->offer, 0);
        int rw = UiScroll_RowW(&sPick);
        Text_FillRect(sPick.x - 1, sPick.y, sPick.w + 2, sPick.rows * sPick.rowH, TC_CHIP_OFF);
        for (int r = 0; r < sPick.rows; r++) {
            int i = sPick.top + r, y = UiScroll_RowY(&sPick, r);
            if (i >= sPick.count)
                break;
            const ClassData *c = &gClasses[sTrClass[i]];
            if (i == sPick.sel)
                Text_Pill(sPick.x, y, rw, sPick.rowH - 1, TC_CHIP_ON, TC_GOLD);
            Text_Draw(sPick.x + 6, y + 1, c->name, i == sPick.sel ? TC_GOLD : TC_WHITE);
            Text_DrawRight(sPick.x + rw - 6, y + 1, c->role, TC_MUTED);
        }
        UiScroll_DrawBar(&sPick);
        Btn(BX + BW - 150, 76, GLY_A " Choose", true);
        Btn(BX + BW - 68, 56, "Not now", false);
        return;
    }
    // TR_CONFIRM
    const ClassData *c = &gClasses[sTrClass[sPick.sel]];
    snprintf(b, sizeof b, "Become a %s?", c->name);
    Text_Draw(TEXT_X, BY + 6, b, TC_GOLD);
    Text_DrawWrapped(TEXT_X, BY + 20, TEXT_W, c->desc, TC_WHITE);
    Text_Draw(TEXT_X, BTN_Y + 2, "Permanent", TC_RED);
    Btn(BX + BW - 150, 76, GLY_A " Become", true);
    Btn(BX + BW - 68, 56, "Back", false);
}

// After the last small-talk line: does this NPC train classes?
static bool StartTrainer(void)
{
    const NpcData *n = Npc_TalkData();
    sTrainer = n ? Trainer_ForNpc((int)(n - gNpcs)) : -1;
    if (sTrainer < 0)
        return false;
    const TrainerDef *t = &gTrainers[sTrainer];
    sPick.count = (u16)Trainer_Classes(sTrainer, sTrClass);
    sPick.top = sPick.sel = 0;
    // the list sits under the offer: a three-line offer (Allan's "...holds out a practice sword.", Ayan's) had its
    // last line under the list; it moves down a line and shows two rows (more scroll)
    bool tall = t->offer && *Text_WrapSkip(t->offer, TEXT_W, 2);
    sPick.y = tall ? BY + 6 + 3 * TEXT_LINE_H + 1 : BY + 32;
    sPick.rows = tall ? 2 : 3;
    bool already = t->anyClass ? (sPick.count && gPlayer.classId == sTrClass[0])   // Tam: any class, from min_level
                               : gPlayer.classId != CLASS_BEGINNER;
    if (already)                           { sTr = TR_SAY; sTrSay = t->already; }
    else if (gPlayer.level < t->minLevel)  { sTr = TR_SAY; sTrSay = t->lowLevel; }
    else if (!Trainer_Open(sTrainer))      { sTr = TR_SAY; sTrSay = t->notYet; }
    else if (!sPick.count)                 return false;
    else                                   sTr = TR_PICK;
    DrawTrainer();
    return true;
}

static void UpdateTrainer(const UiTouch *t)
{
    bool a = gUiKeysDown & KEY_A, back = gUiKeysDown & KEY_B;
    bool onPrimary = t->down && t->y >= BTN_Y - 2 && t->y < BTN_Y + 18 && t->x >= BX + BW - 150 && t->x < BX + BW - 74;
    bool onSecond = t->down && t->y >= BTN_Y - 2 && t->y < BTN_Y + 18 && t->x >= BX + BW - 68;
    if (sTr == TR_SAY) {
        if (a || back || t->down) Ui_PopPage();
        return;
    }
    if (sTr == TR_PICK) {
        switch (UiScroll_Touch(&sPick, t)) {
        case UI_SCROLL_MOVED:  DrawTrainer(); return;
        case UI_SCROLL_PICKED: DrawTrainer(); return;      // tap selects; Choose confirms
        }
        if (gUiKeysDown & (KEY_UP | KEY_DOWN)) {
            int i = sPick.sel + ((gUiKeysDown & KEY_DOWN) ? 1 : -1);
            if (i >= 0 && i < sPick.count) { UiScroll_Show(&sPick, i); DrawTrainer(); }
            return;
        }
        if (a || onPrimary) { sTr = TR_CONFIRM; DrawTrainer(); }
        else if (back || onSecond) Ui_PopPage();
        return;
    }
    if (a || onPrimary) {
        u8 cls = sTrClass[sPick.sel];
        Player_SetClass(cls);
        Folk_News(CHAT_CLASS, cls, -1);
        Croft_OnClass(cls);                         // a Homesteader gets the Croft's deed with the trade
        char b[48];
        snprintf(b, sizeof b, "You are now a %s!", gClasses[cls].name);
        Ui_Toast(b, TC_GOLD);
        Ui_PopPage();
    } else if (back || onSecond) {
        sTr = TR_PICK;
        DrawTrainer();
    }
}

static void Draw(void)
{
    const NpcData *n = Npc_TalkData();
    if (!n)
        return;
    DrawBubble(n);
    Say(TEXT_X, TEXT_Y, TEXT_W, gTalkOnce ? gTalkOnce : sOrderN ? Text_Hold(&sSaid, gNpcLines[sOrder[sLine]]) : "...");
    // footer: progress + what A does
    char b[24];
    bool last = gTalkOnce || (sLine + 1 >= sOrderN && Trainer_ForNpc((int)(n - gNpcs)) < 0);   // trainers go on to the class choice
    if (sOrderN > 1) {                  // (one line a talk now: no counter)
        snprintf(b, sizeof b, "%u/%u", sLine + 1, sOrderN);
        Text_Draw(TEXT_X, BY + BH - 16, b, TC_MUTED);
    }
    Text_DrawRight(BX + BW - 12, BY + BH - 16, last ? GLY_A " Close" : GLY_A " Next \x81 tap", TC_GOLD);
}

// the item card is the shared tooltip now (UiTip), on every page
void Ui_ItemCard(u16 item, int tx, int ty, int minX, int maxX, int minY)
{
    (void)minX; (void)maxX;
    UiTip_Show(item, tx - 8, ty - 6, 12, minY, -1, 0);
}

void Ui_HideItemCard(void) { SubGfx_HideCell(ITEM_CARD_CELL); }

// Tap on an item link: the item card over the bubble.
static void ShowItem(u16 item, int tx, int ty)
{
    UiTip_Show(item, tx - 8, ty - 6, 12, 41, -1, 0);   // the same tooltip as every other page
}

static void Open(void)
{
    Text_SetBubble(true);
    SubGfx_Acquire();
    sLine = 0;
    sFresh = true;
    sQDone = false;
    sTelling = sChoosing = sPicking = false;
    sChoiceMade = sPicked = -1;
    sPaged = PAGED_NONE;
    sMore = false;
    sTr = TR_NONE;
    Ui_PagePanel();
    Ui_Backdrop("parch");
    const NpcData *n = Npc_TalkData();
    Voice_Speaker(n ? n->name : NULL);                  // their voice while their words appear
    if (!gTalkOnce && n)                                // out of hunt horns: another, with a word
        gTalkOnce = Quest_Refill((int)(n - gNpcs));
    if (gTalkOnce) {                                    // one given line (Npc_SayOnce): no quest, no board
        sBoard = sSheetScene = false;
        sQ = -1;
        sOrderN = 0;
        sLiner = -1;
        Draw();
        return;
    }
    sBoard = n && n->opens == NPC_OPENS_BOARD;
    sSheetScene = false;
    if (sBoard) {
        sSheetSel = 0;
        ShowBoard();
        return;
    }
    sQ = n ? Quest_ForNpc((int)(n - gNpcs), &sQMode) : -1;
    if (sQ >= 0 && sQMode == QNPC_TURNIN)
        TurnInNow();                                    // straight to the quest's ending (or its decision)
    int reactive = 0;
    sOrderN = n ? (u8)Npc_LinesNow(n, sOrder, 32, &reactive) : 0;
    if (sOrderN > 1) {                  // one line a talk, picked at random (not 1/3 .. 3/3);
        static u16 sLastSaid[NPC_COUNT];  // a line about what you did (reactive) gets half the chances, and an
        int npc = (int)(n - gNpcs);     // NPC never says the same thing twice in a row
        // what they have not said yet about what you did comes first, the newest first: the two newest at
        // most, each once a session (an old save's whole history is no news); after that by chance as before. It was all
        // chance: a line about the ending could stay unheard
        static u8 sTold[(sizeof gNpcLines / sizeof *gNpcLines + 7) / 8];
        int fresh = -1;
        for (int j = 0; j < reactive && fresh < 0; j++)     // what you are (a line for your class) before that
            if (gNpcLineCond[sOrder[j]].classId != 0xFF && !(sTold[sOrder[j] >> 3] >> (sOrder[j] & 7) & 1))
                fresh = j;
        for (int j = 0; j < reactive && j < 2 && fresh < 0; j++)
            if (!(sTold[sOrder[j] >> 3] >> (sOrder[j] & 7) & 1))
                fresh = j;
        int pick = fresh >= 0 ? fresh : reactive && Rng_Range(2) == 0 ? (int)Rng_Range((u32)reactive) : (int)Rng_Range(sOrderN);
        if (fresh < 0 && sOrder[pick] == sLastSaid[npc])
            pick = (pick + 1) % sOrderN;
        sOrder[0] = sOrder[pick];
        sOrderN = 1;
        reactive = 0;
        sLastSaid[npc] = sOrder[0];
        if (sQ < 0 || (sQMode == QNPC_PROGRESS && !n->vision))   // (a quest's own words are up: the line was not said)
            sTold[sOrder[0] >> 3] |= (u8)(1 << (sOrder[0] & 7));
    }
    sLiner = sQ >= 0 && sQMode == QNPC_PROGRESS && !n->vision && sOrderN   // still working on it: an everyday line
             ? sOrder[reactive ? 0 : (int)Rng_Range(sOrderN)] : -1;   // what you did comes up first
    if (sQ >= 0)
        DrawQuest();
    else
        Draw();
}

static void Advance(void)
{
    const NpcData *n = Npc_TalkData();
    if (!n || sLine + 1 >= sOrderN) {
        if (!gTalkOnce && sTr == TR_NONE && StartTrainer())
            return;                     // trainers: the class choice follows the small talk
        Ui_PopPage();                   // close() ends the talk
        return;
    }
    sLine++;
    Draw();
}

static void Update(const UiTouch *t)
{
    if (Reveal_Tick(!sFresh && (t->down || (gUiKeysDown & KEY_A))))
        return;                                         // A / a tap while the words appear: the whole page at once
    if (sFresh) {                       // the A that opened us is still "down" this frame
        sFresh = false;
        return;
    }
    if (t->down) {                                      // a tapped item link shows the item
        u16 it = Text_LinkAt(t->x, t->y);
        if (it != ITEM_NONE) {
            ShowItem(it, t->x, t->y);
            return;
        }
        if (UiTip_TapSpots(t, 41))                      // a reward's icon
            return;
    }
    if (sTr != TR_NONE) {
        UpdateTrainer(t);
        return;
    }
    if (sBoard && sOnBoard) {
        UpdateBoard(t);
        return;
    }
    if (gUiKeysDown & KEY_B) {                          // out, with nothing taken: an offer is put off, a
        // hand-in's pick or decision and a talk goal stay open, a notice goes back on its board
        const NpcData *n = Npc_TalkData();
        if (sQ < 0)
            Ui_PopPage();
        else if (sQDone || !n || !n->vision || (sQMode != QNPC_TALK && sQMode != QNPC_TURNIN))
            QuestExit();                                // (a vision waits for its answer: it would only come again)
        return;
    }
    if (sQ >= 0 && sMore) {                             // long text: the next few lines
        if (t->down || (gUiKeysDown & KEY_A)) { sPage++; DrawQuest(); }
        return;
    }
    if (sQ >= 0) {
        bool a = gUiKeysDown & KEY_A;
        bool primary = a || (t->down && t->y >= BTN_Y - 2 && t->y < BTN_Y + 18 &&
                             t->x >= BX + BW - (sQMode == QNPC_OFFER && !sQDone ? 150 : 96) &&
                             t->x < BX + BW - (sQMode == QNPC_OFFER && !sQDone ? 74 : 12));
        bool later = t->down && t->y >= BTN_Y - 2 && t->y < BTN_Y + 18 && t->x >= BX + BW - 68;
        int npc = (int)(Npc_TalkData() - gNpcs);
        if (sQDone || sQMode == QNPC_PROGRESS) {
            // a trainer with a quest of theirs under way (Tam's turnips) still offers the class after it
            if (a && !sQDone && !sBoard && sTr == TR_NONE && StartTrainer()) {
                sQ = -1;
                return;
            }
            if (a || t->down) {
                // handed in: the same NPC's next quest (a chain's next step) is offered at once, with its own text
                // and Accept / Later, rather than started behind the player's back
                if (sQDone && NextBusiness())
                    return;
                QuestExit();
            }
        } else if (sQMode == QNPC_TALK) {
            if (a || t->down) {
                Quest_TalkDone(sQ, npc);
                if (!NextBusiness())                 // the hand-in (or a decision) follows the talk at once
                    Ui_PopPage();
            }
        } else if (sQMode == QNPC_TURNIN && sPicking) {
            const QuestDef *d = &gQuests[sQ];
            UiTouch tap;
            switch (UiHold_Step(&sHold, t)) {
            case UIHOLD_WAIT:
                return;
            case UIHOLD_LONG: {
                int r = (sHold.y - PICK_Y) / PICK_H;
                if (r >= 0 && r < d->pickCount)
                    ShowItem(gQuestRewards[d->pickFirst + r].item, sHold.x, sHold.y);
                return;
            }
            case UIHOLD_TAP:
                tap = (UiTouch){ .down = true, .x = sHold.x, .y = sHold.y };
                t = &tap;
                break;
            }
            int i = t->down && t->x >= TEXT_X - 4 && t->x < TEXT_X + TEXT_W + 4 && t->y >= PICK_Y
                    ? (t->y - PICK_Y) / PICK_H : -1;
            if (i >= d->pickCount || (i >= 0 && UiHold_Begin(&sHold, t)))
                return;
            int mv = (gUiKeysDown & KEY_DOWN) ? 1 : (gUiKeysDown & KEY_UP) ? -1 : 0;
            int to = i >= 0 ? i : (a || mv) && sPickSel == SEL_NONE ? sPickMine : mv ? sPickSel + mv : a ? sPickSel : -1;
            if (to < 0 || to >= d->pickCount)
                return;
            if (to != sPickSel) {                   // highlighted first (one touch took it)
                sPickSel = (u8)to;
                DrawQuest();
            } else {
                sPicked = (s8)sPickSel;
                sPicking = false;
                TurnInNow();                        // a story choice next, if it has one; else handed in
                DrawQuest();
            }
        } else if (sQMode == QNPC_TURNIN && sTelling) {
            if (a || t->down) {
                sTelling = false;
                sChoosing = true;
                sChoiceSel = SEL_NONE;
                DrawQuest();
            }
        } else if (sQMode == QNPC_TURNIN && sChoosing) {
            const QuestDef *d = &gQuests[sQ];
            int shown = Quest_ChoicesShown(sQ);         // not a flagged option
            int i = t->down && t->x >= TEXT_X - 4 && t->x < TEXT_X + TEXT_W + 4 && t->y >= CHOICE_Y
                    ? (t->y - CHOICE_Y) / CHOICE_H : a && sChoiceSel != SEL_NONE ? sChoiceSel : -1;
            char why[64];
            if (a || (gUiKeysDown & (KEY_UP | KEY_DOWN))) {   // the pad: the first press only highlights
                int s = sChoiceSel == SEL_NONE ? 0 : sChoiceSel + ((gUiKeysDown & KEY_DOWN) ? 1 : (gUiKeysDown & KEY_UP) ? -1 : 0);
                if (s >= 0 && s < shown && s != sChoiceSel) {
                    sChoiceSel = (u8)s;
                    DrawQuest();
                    return;
                }
            }
            if (i >= 0 && i < shown && !Quest_ChoiceOpen(&gQuestChoices[d->choiceFirst + i], why, sizeof why))
                Ui_Toast(why, TC_RED);              // not yet: what it takes
            else if (i >= 0 && i < shown && Quest_TurnIn(sQ, i, sPicked)) {
                sChoosing = false;
                sChoiceMade = (s8)i;
                sQDone = true;
                sSheetScene = Quest_TurnInScene(sQ) != 0xFF;
                DrawQuest();
            }
        } else if (sQMode == QNPC_TURNIN) {
            if (primary && (gQuests[sQ].choiceCount || (gQuests[sQ].pickCount && sPicked < 0))) { TurnInNow(); DrawQuest(); }
            else if (primary && Quest_TurnIn(sQ, -1, sPicked)) { sQDone = true; sSheetScene = Quest_TurnInScene(sQ) != 0xFF; DrawQuest(); }
        } else if (primary) {
            Quest_Accept(sQ);
            if (!NextBusiness())
                QuestExit();
        } else if (later) {
            QuestExit();
        }
        return;
    }
    if (t->down || (gUiKeysDown & KEY_A))
        Advance();
}

static void Close(void)
{
    SheetIconsOff();
    Ui_HideItemCard();
    SubGfx_Release();
    Text_SetBubble(false);
    Text_Release(&sSaid);
    Text_Release(&sAsked);
    gTalkOnce = NULL;
    Reveal_Forget();
    Voice_End();
    Npc_EndTalk();
}

const UiPageDef gPageTalk = { Open, Update, Close, NULL, true };
