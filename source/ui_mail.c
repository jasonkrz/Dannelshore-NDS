// Mail page (mail.c): opened by talking to a town mailbox.
// Rebuilt as
// the post's own counter (tools/post_art.py's backdrops, ui_parts.h's paper, wax and pockets). The rules, delays, postage,
// limits, codes and saves are mail.c's and mailcode.c's as before. Three tabs:
// - Inbox: envelopes in the rack: title, sender, age, the first thing in it; a red seal = unread, a grey broken one =
//   read. Open breaks the seal and unfolds the letter over the whole page (OPEN_END frames; a tap, A or B ends it): who,
//   the text (drag or Up / Down scrolls it), what came with it on the shelf below. Take, Delete (twice while it still
//   holds something), Return (a hero's untouched letter goes back), and Take all in the rack.
// - Send, to another of your heroes: a parcel to pack: the bag's pockets on the left (tap: in / out, hold: tooltip), the
//   open box on the right (tap a stack in it: how many), the label (tap: the next hero), a note, meso. Send posts it at
//   once (Post_Send); then only the show: lid, ribbon, stamp, off the counter.
// - Code (mailcode.h): one plain stack to a FRIEND's DS as 18 characters. Make / Redeem / Codes (the last four).
// The D-pad moves a cursor over what can be pressed, A presses it; in the rack it walks the envelopes.
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "asset.h"
#include "enhance.h"
#include "inventory.h"
#include "loadout.h"
#include "mail.h"
#include "mailcode.h"
#include "npc.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_keys.h"
#include "ui_parts.h"
#include "ui_scroll.h"
#include "ui_slots.h"
#include "gen/assets.h"

#define TABS    3
#define TAB_X(t) (33 + (t) * 62)
#define TAB_Y   43
#define TAB_W   58
#define FOOT_Y  174
#define FOOT_W  56
#define FOOT_X(k) (4 + (k) * 60)            // Back: UI_BACKP_X
// the rack
#define RACK_X  5
#define RACK_Y  68
#define ENV_W   224
#define ENV_H   20
#define ROW_H   25
#define ROWS    4
// the open letter
#define LET_X   5
#define LET_Y   40
#define LET_W   246
#define SHELF_Y 142                         // what came with it: the rack's last shelf
#define SHELF_X 16
#define SHELF_DX 40
#define BODY_X  14
#define BODY_Y  74
#define BODY_W  224
#define OPEN_CRACK 9
#define OPEN_END   28
// packing
#define BOX_X   156                         // the box's four corners (post_send's open box)
#define BOX_Y   99
#define BOX_DX  36
#define BOX_DY  34
#define BOX_CELL 8                          // big cells: 0..7 the pockets or the rack, 8..11 the box or the shelf
#define LABEL_X 145
#define LABEL_Y 67
#define LABEL_W 107
#define ICON_FACE 30                        // tree icon slots: the hero's class, a story letter's seal, the rack's seals
#define ICON_SEAL 29
#define ICON_ROW  24
// the ticket (codes)
#define TIC_X   143
#define TIC_Y   67
#define TIC_W   109
#define TIC_H   100
#define KEYS_Y  46
// sending: the show's frames
#define W_LID   15
#define W_STAMP 52
#define W_GO    66
#define W_GONE  86
#define W_END   200

enum { V_INBOX, V_LETTER, V_SEND, V_NOTES, V_NOTEKEYS, V_WRAP, V_CODE, V_POSTKEYS, V_REDEEMKEYS, V_CODES, V_TICKET };
static u8 sView;
static const char *sBd;                     // the backdrop on show
static u8 sFoot;                            // the rack: the D-pad is on Take all (1) or Back (2), 0 the envelopes
static u8 sTick;

static UiScroll sList = { .x = RACK_X, .y = RACK_Y, .w = 247, .rowH = ROW_H, .rows = ROWS };
static u8 sOpenT;                           // the letter's unfolding: its frame (0 = open)
static s16 sScroll, sScrollMax, sDragY, sDragFrom;

static PostHero sHeroes[4];
static int sHeroN, sTo;
static u8 sFace = 0xFF;                     // the hero whose face is drawn (save slot), 0xFF none
static PostAttach sAtt[POST_ITEMS];
static u16 sAttItem[POST_ITEMS];            // what was packed: the slot may hold something else by now
static int sAttN;
static u32 sMeso;
static char sNote[POST_NOTE];
static UiKeys sKeys = { .paper = true };
static UiAmount sAmt;
static s8 sAmtFor = -1;                     // the amount card's: a packed stack, AMT_MESO, AMT_CODE; -1 = not up
enum { AMT_MESO = 8, AMT_CODE };

static u8 sWrapT;
static struct { char name[16]; u32 in; bool parcel; } sSent;

static s16 sPickAt = -1;                    // the Code tab's stack: tab << 8 | idx
static u16 sCodeCount;
static char sCodePost[MCODE_POST_LEN + 1], sCodeIn[MCODE_LEN + 1];
static u8 sTicket;                          // which of the codes made is on show, 0 = newest

static UiPockets sPk = { .x = 8, .y = 84, .cols = 4, .rows = 2, .dx = 34, .dy = 35, .pageX0 = 40, .pageX1 = 90, .pageY = 154,
                         .cat = ITYPE_EQUIP + 1 };

static const char *const kPhrases[] = {
    "Good luck out there!", "Some gear for you.", "Potions for the road.", "Spare materials. Enjoy!",
    "Meso to get you started.", "Sell these if you like.", "Thanks for the help!",
};
#define PHRASES ((int)(sizeof kPhrases / sizeof kPhrases[0]))

static void Draw(void);

static void Age(char *b, int n, u32 at)
{
    u32 now = (u32)time(NULL), s = now > at ? now - at : 0;
    if (s < 60)           snprintf(b, n, "just now");
    else if (s < 3600)    snprintf(b, n, "%lum ago", (unsigned long)(s / 60));
    else if (s < 86400)   snprintf(b, n, "%luh ago", (unsigned long)(s / 3600));
    else                  snprintf(b, n, "%lud ago", (unsigned long)(s / 86400));
}

static void Mins(char *b, int n, u32 s)
{
    if (s >= 3600)  snprintf(b, n, "%luh %02lum", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
    else if (s >= 60) snprintf(b, n, "%lum", (unsigned long)((s + 59) / 60));
    else            snprintf(b, n, "%lus", (unsigned long)s);
}

static u16 ClassIcon(u8 classId)
{
    const ClassData *c = &gClasses[classId < CLASS_COUNT ? classId : CLASS_BEGINNER];
    return c->skillCount ? gSkills[c->skills[0]].icon : 0xFFFF;
}

static void HideAll(void)
{
    SubGfx_HeroFaceAt(0, 0, 0, false);
    for (int c = 0; c < BOX_CELL + POST_ITEMS; c++) {
        SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
        SubGfx_HideCell((u8)c);
    }
    for (int k = ICON_ROW; k <= ICON_FACE; k++)
        SubGfx_TreeIconPx((u8)k, 0, 0, 0, TREE_TONE_NORMAL, 0, 16, false);
    SubGfx_NpcFace(-1, 0, 0, false);
}

static int TabOf(int view) { return view <= V_LETTER ? 0 : view <= V_WRAP ? 1 : 2; }

static void DrawTabs(void)
{
    static const char *const kTab[TABS] = { "Inbox", "Send", "Code" };
    for (int k = 0; k < TABS; k++) {
        bool on = k == TabOf(sView);
        Part_Plate(TAB_X(k), TAB_Y, TAB_W, 15, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_SetFlat(on);
        Text_DrawCentered(TAB_X(k) + TAB_W / 2, TAB_Y + 1, kTab[k], on ? PC_INK : PC_FOLD);
        Text_SetFlat(false);
        if (!k && Mail_Unread()) {
            Text_FillRect(TAB_X(0) + TAB_W - 8, TAB_Y + 2, 5, 5, PC_DARK);
            Text_FillRect(TAB_X(0) + TAB_W - 7, TAB_Y + 3, 3, 3, TC_RED);
        }
        if (sView != V_INBOX)                       // (the rack has its own keys)
            Focus_Add(TAB_X(k), TAB_Y, TAB_W, 15);
    }
}

static void Foot(int k, const char *label, bool on, u8 edge)
{
    Part_Button(FOOT_X(k), FOOT_Y, FOOT_W, label, on, edge);
    if (sView != V_INBOX)
        Focus_Add(FOOT_X(k), FOOT_Y, FOOT_W, 15);
}
static bool FootHit(const UiTouch *t, int k) { return Ui_In(t->x, t->y, FOOT_X(k) - 2, FOOT_Y - 4, FOOT_W + 4, 22); }

static void BackButton(void)
{
    Part_Button(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, TC_RED);
    if (sView != V_INBOX)
        Focus_Add(UI_BACKP_X, FOOT_Y, UI_BACKP_W, 15);
}

// ------------------------------------------------------------------ inbox

static bool AnyAttachments(void)
{
    for (int i = 0; i < Mail_Count(); i++)
        if (Mail_HasAttachments(i))
            return true;
    return false;
}

static void DrawEnvelope(int r)
{
    char from[32], subj[48], body[4], b[24];
    int i = sList.top + r, x = RACK_X + 3, y = RACK_Y + r * ROW_H + 1, tw = 146;
    const MailSave *m = Mail_Get(i);
    u8 icon = (u8)(ICON_ROW + r);
    if (!m) {
        SubGfx_HideCell((u8)r);
        SubGfx_TreeIconPx(icon, 0, 0, 0, TREE_TONE_NORMAL, 0, 16, false);
        return;
    }
    u8 edge = m->read ? TC_MUTED : PC_FOLD, ink = m->read ? TC_MUTED : PC_INK;
    if (i == sList.sel && !sFoot)
        Text_FillRect(x - 2, y - 2, ENV_W + 4, ENV_H + 4, TC_GOLD);
    Text_FillRect(x + 1, y + 1, ENV_W, ENV_H, PC_DARK);
    Text_FillRect(x, y, ENV_W, ENV_H, m->read ? PC_FOLD : PC_PAPER);
    Part_Grain(x, y, ENV_W, ENV_H, m->read);
    Text_FillRect(x, y, ENV_W, 1, m->read ? PC_PAPER : TC_WHITE);
    Text_FillRect(x, y + ENV_H - 1, ENV_W, 1, edge);
    Text_FillRect(x + ENV_W - 1, y, 1, ENV_H, edge);
    int sx = x + ENV_W - 23;                            // the flap's folds meet at the seal
    for (int k = 0; k < 10; k++) {
        Text_FillRect(sx - 20 + k * 2, y + k, 2, 1, edge);
        Text_FillRect(sx + 20 - k * 2, y + k, 2, 1, edge);
    }
    Mail_Text(i, from, sizeof from, subj, sizeof subj, body, 1);
    Text_SetFlat(true);
    if (Text_Width(subj) <= tw)
        Text_Draw(x + 5, y, subj, ink);
    else {                                              // a long title: small, up to two lines
        Text_SetSmall(true);
        Text_DrawWrappedN(x + 5, y + 1, tw, subj, ink, 2);
        Text_SetSmall(false);
    }
    Age(b, sizeof b, m->at);
    Part_Small(x + 5, y + 14, from, TC_MUTED);
    Part_SmallR(x + 5 + tw, y + 14, b, TC_MUTED);
    Text_SetFlat(false);
    u16 it = ITEM_NONE;                                 // the first thing in it, else its coins
    for (int k = 0; k < MAIL_SLOTS_MAX && it == ITEM_NONE; k++)
        it = Mail_ItemAt(i, k);
    if (it != ITEM_NONE)
        SubGfx_SetCell((u8)r, it, x + 166, y + 2, false);
    else {
        SubGfx_HideCell((u8)r);
        if (Mail_Meso(i))
            Part_Big(x + 175, y - 1, "\x80", PC_BRASS);
    }
    Part_Seal(sx, y + 10, 8, m->read);
    u8 seal = Mail_Seal(i);
    SubGfx_TreeIconPx(icon, seal, sx - 8, y + 2, TREE_TONE_NORMAL, 0, 16, seal != 0xFF && !m->read);
}

static void DrawRack(void)
{
    char b[16];
    sList.count = (u16)Mail_Count();
    UiScroll_Clamp(&sList);
    Text_FillRect(0, RACK_Y - 1, 256, ROWS * ROW_H + 1, TC_CLEAR);
    for (int r = 0; r < ROWS; r++)
        DrawEnvelope(r);
    if (UiScroll_Needed(&sList))
        UiScroll_DrawBar(&sList);
    if (!sList.count) {
        Part_Paper(62, 98, 116, 32);
        Text_SetFlat(true);
        Text_DrawCentered(120, 101, "No mail", PC_INK);
        Part_SmallC(120, 116, "The box is empty", TC_MUTED);
        Text_SetFlat(false);
    }
    Text_FillRect(0, FOOT_Y - 2, 256, 20, TC_CLEAR);
    Text_FillRect(222, TAB_Y, 34, 15, TC_CLEAR);
    snprintf(b, sizeof b, "%u / %d", sList.count, MAIL_MAX + POST_IN);
    Part_SmallR(251, 48, b, PC_FOLD);
    Foot(0, "Open", sList.count > 0, 0);
    Foot(1, "Take all", AnyAttachments(), 0);
    BackButton();
    if (sFoot) {
        int x = sFoot == 1 ? FOOT_X(1) : UI_BACKP_X;
        Focus_Begin();
        Focus_Add(x, FOOT_Y, FOOT_W, 15);
        Focus_To(x + 28, FOOT_Y + 7);
        Focus_Draw();
    }
}

// Takes letter i's things; what went: *item its first kind, *n how many of it, *more the other kinds (audit 37: the toast
// names it, as the chest's does). Returns the stacks left behind.
static int TakeLetter(int i, u16 *item, u16 *n, int *more)
{
    u16 it[MAIL_SLOTS_MAX], ct[MAIL_SLOTS_MAX];
    for (int k = 0; k < MAIL_SLOTS_MAX; k++) {
        it[k] = Mail_ItemAt(i, k);
        ct[k] = it[k] == ITEM_NONE ? 0 : Mail_CountAt(i, k);
    }
    int left = Mail_Take(i);
    for (int k = 0; k < MAIL_SLOTS_MAX; k++) {
        if (it[k] == ITEM_NONE || !ct[k])
            continue;
        u16 now = Mail_ItemAt(i, k) == it[k] ? Mail_CountAt(i, k) : 0;
        if (now >= ct[k])
            continue;
        if (*item == ITEM_NONE)
            *item = it[k];
        if (*item == it[k])
            *n += (u16)(ct[k] - now);
        else
            ++*more;
    }
    return left;
}

static void Take(int from, int to)                      // letters [from, to)
{
    char b[72] = "", t[20];
    u16 item = ITEM_NONE, n = 0;
    int more = 0, left = 0;
    u32 meso = 0;
    for (int i = from; i < to; i++)
        if (Mail_HasAttachments(i)) {
            meso += Mail_Meso(i);
            left += TakeLetter(i, &item, &n, &more);
        }
    if (item != ITEM_NONE) {
        int l = snprintf(b, sizeof b, n > 1 ? "Took %s x%u" : "Took %s", gItems[item].name, n);
        if (more && l < (int)sizeof b - 8)
            snprintf(b + l, sizeof b - l, " +%d more", more);
    } else if (meso) {
        Ui_FormatThousands(t, sizeof t, meso);
        snprintf(b, sizeof b, "Took \x80%s", t);
    }
    Sfx_Play(left && !b[0] ? SND_MENU_CLOSE : meso && item == ITEM_NONE ? SND_MESO : SND_PICKUP);
    if (left)
        Ui_Toast("Bag full: the rest stays in the letter", TC_RED);
    else if (b[0])
        Ui_Toast(b, TC_GREEN);
}

static void OpenLetter(void)
{
    const MailSave *m = Mail_Get(sList.sel);
    if (!m)
        return;
    UiSure_Clear();
    sOpenT = m->read ? OPEN_CRACK : 1;                  // (a seal broken before doesn't break again)
    Mail_MarkRead(sList.sel);
    sScroll = 0;
    sDragY = -1;
    sView = V_LETTER;
    Focus_Reset();
    Sfx_Play(SND_MENU_OPEN);
    Draw();
}

static void UpdateInbox(const UiTouch *t)
{
    u16 nav = gUiNav;
    if (!t->down && sFoot && (nav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_A))) {
        if (nav & KEY_UP)
            sFoot = 0;
        else if (nav & KEY_A) {
            if (sFoot == 2) {
                Ui_Back();
                return;
            }
            if (AnyAttachments())
                Take(0, Mail_Count());
        } else
            sFoot ^= 3;
        DrawRack();
        return;
    }
    if (!t->down && !sFoot && (nav & KEY_DOWN) && sList.sel + 1 >= sList.count) {
        sFoot = 1;
        DrawRack();
        return;
    }
    int r = UiScroll_Touch(&sList, t);
    if (r == UI_SCROLL_NONE && !t->down && !t->held && !sFoot && UiScroll_Nav(&sList, nav) == UI_SCROLL_PICKED)
        r = UI_SCROLL_MOVED;
    if (r == UI_SCROLL_MOVED)
        DrawRack();
    else if (r == UI_SCROLL_PICKED || (t->down && FootHit(t, 0)) || (!t->down && !sFoot && (nav & KEY_A))) {
        sFoot = 0;
        OpenLetter();
    } else if (t->down && FootHit(t, 1) && AnyAttachments()) {
        Take(0, Mail_Count());
        DrawRack();
    }
}

// ------------------------------------------------------------------ the open letter

static int LetterEnd(void) { return Mail_HasAttachments(sList.sel) ? SHELF_Y - 1 : 166; }

static void DrawBody(const char *body, int end)         // the part of the text between the head and the foot
{
    int lines = 0, rows = (end - 1 - BODY_Y) / TEXT_LINE_H, h = rows * TEXT_LINE_H;    // whole lines
    for (const char *p = body; *p && lines < 60; lines++)
        p = Text_WrapSkip(p, BODY_W, 1);
    sScrollMax = (s16)((lines - rows) * TEXT_LINE_H);
    if (sScrollMax < 0)
        sScrollMax = 0;
    if (sScroll > sScrollMax)
        sScroll = sScrollMax;
    const char *at = Text_WrapSkip(body, BODY_W, sScroll / TEXT_LINE_H);
    Text_SetFlat(true);
    Text_ClipRows(BODY_Y, BODY_Y + h + (sScroll % TEXT_LINE_H ? 0 : 2));
    Text_DrawLines(BODY_X, BODY_Y - sScroll % TEXT_LINE_H, BODY_W, at, PC_INK, rows + (sScroll % TEXT_LINE_H ? 1 : 0));
    Text_ClipRows(0, 192);
    Text_SetFlat(false);
    if (sScrollMax) {
        int bar = h * h / (lines * TEXT_LINE_H), y = (h - bar) * sScroll / sScrollMax;
        Text_FillRect(244, BODY_Y, 3, h, PC_FOLD);
        Text_FillRect(244, BODY_Y + y, 3, bar, PC_WAX);
    }
}

// a hero's own face (no hat), head and shoulders with the feet of the picture at (cx, y); the class emblem where there is none
static void HeroFace(int k, int cx, int y, int scale, int ex, int ey, int epx)
{
    static SavePeek p;
    const PostHero *h = &sHeroes[k];
    bool ok = sFace == h->slot;
    if (!ok && Save_Peek(h->slot, &p) && SubGfx_HeroFace(&p.look, p.equip, p.cosmetic, p.classId)) {
        sFace = h->slot;
        ok = true;
    }
    if (ok)
        SubGfx_HeroFaceAt(cx, y, scale, true);
    else if (ClassIcon(h->classId) != 0xFFFF)
        SubGfx_TreeIconPx(ICON_FACE, ClassIcon(h->classId), ex, ey, TREE_TONE_NORMAL, 0, epx, true);
}

static int NpcNamed(const char *name)
{
    for (int k = 0; k < NPC_COUNT; k++)
        if (gNpcs[k].name && !strcmp(gNpcs[k].name, name))
            return k;
    return -1;
}

static void DrawLetter(void)
{
    static char body[MAIL_BODY_MAX];
    char from[32], subj[48], b[64], age[16];
    int i = sList.sel, end = LetterEnd();
    const MailSave *m = Mail_Get(i);
    if (!m)
        return;
    bool mine = Mail_IsPlayer(i), att = Mail_HasAttachments(i);
    Mail_Text(i, from, sizeof from, subj, sizeof subj, body, sizeof body);
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Part_Paper(LET_X, LET_Y, LET_W, end - LET_Y);
    // who: their face, a hero's class, else the post's seal
    int npc = mine ? -1 : NpcNamed(from), h = -1, tx = 50;
    Text_FillRect(10, 42, 34, 32, PC_BRASS);
    Text_FillRect(11, 43, 32, 31, PC_WOOD);
    if (!SubGfx_NpcFace(npc, 11, 42, npc >= 0)) {
        for (int k = 0; k < sHeroN && mine; k++)
            if (!strcmp(sHeroes[k].name, from))
                h = k;
        if (h >= 0)
            HeroFace(h, 27, 73, 190, 11, 42, 32);
        else
            Part_Seal(27, 58, 12, false);
    }
    u8 seal = Mail_Seal(i);
    if (seal != 0xFF)
        SubGfx_TreeIconPx(ICON_SEAL, seal, 214, 42, TREE_TONE_NORMAL, 0, 32, true);
    Text_SetFlat(true);
    int n = Text_DrawWrappedN(tx, 41, (seal != 0xFF ? 212 : 246) - tx, subj, PC_INK, 2);
    Age(age, sizeof age, m->at);
    snprintf(b, sizeof b, "%s, %s", from, age);
    Part_Small(tx, 44 + n * TEXT_LINE_H, b, TC_MUTED);
    Text_SetFlat(false);
    DrawBody(body, end);
    // the shelf: what came with it
    int ax = SHELF_X;
    for (int k = 0; k < MAIL_SLOTS_MAX; k++) {
        u16 it = Mail_ItemAt(i, k);
        if (it == ITEM_NONE) {
            SubGfx_HideCell((u8)(BOX_CELL + k));
            continue;
        }
        SubGfx_SetCellBigEx((u8)(BOX_CELL + k), it, ax, SHELF_Y + 1, 2, false);
        if (Mail_CountAt(i, k) > 1) {
            Ui_FormatShort(b, sizeof b, Mail_CountAt(i, k));
            Text_SetSmall(true);
            Text_DrawOutlinedRight(ax + 31, SHELF_Y + 18, b, PC_DARK, TC_WHITE);
            Text_SetSmall(false);
        }
        Focus_Add(ax, SHELF_Y + 1, 26, 22);
        ax += SHELF_DX;
    }
    if (Mail_Meso(i)) {
        char t[16];
        Ui_FormatThousands(t, sizeof t, Mail_Meso(i));
        snprintf(b, sizeof b, "\x80%s", t);
        Text_Draw(ax + 4, SHELF_Y + 7, b, TC_GOLD);
    }
    bool sure = UiSure_On((u32)i);
    Foot(0, "Take", att, 0);
    Foot(1, sure ? "Sure?" : "Delete", sure || !att, sure ? TC_RED : 0);
    if (Mail_CanReturn(i))
        Foot(2, "Return", true, 0);
    BackButton();
    Focus_Draw();
}

static void DrawUnfold(void)                            // the seal breaks, then the sheet opens out from its envelope
{
    int row = RACK_Y + (sList.sel - sList.top) * ROW_H + 1, sx = RACK_X + 3 + ENV_W - 23;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    if (sOpenT < OPEN_CRACK) {
        int k = sOpenT, drop = k > 3 ? (k - 3) * 2 : 0;
        Part_Paper(RACK_X + 3, row, ENV_W, ENV_H);
        Part_Seal(sx, row + 10 + drop, 8, false);
        for (int q = 0; q < 17; q++)                    // the crack runs down it and widens
            Text_FillRect(sx - 1 - k / 3 + ((q >> 1) & 1), row + 2 + q + drop, 1 + k * 2 / 3, 1, PC_PAPER);
        return;
    }
    int len = OPEN_END - OPEN_CRACK, q = OPEN_END - sOpenT, e = 256 - 256 * q * q / (len * len);
    int end = LetterEnd(), y = row + (LET_Y - row) * e / 256, h = ENV_H + (end - LET_Y - ENV_H) * e / 256;
    int x = RACK_X + 3 + (LET_X - RACK_X - 3) * e / 256, w = ENV_W + (LET_W - ENV_W) * e / 256;
    Part_Paper(x, y, w, h);
    for (int k = 1; k < 3; k++) {                       // its two folds, flattening
        int fy = y + h * k / 3;
        Part_Dith(x + 1, fy, w - 2, 1 + 7 * q / len, PC_FOLD, 2);
        Text_FillRect(x + 1, fy - 1, w - 2, 1, TC_WHITE);
    }
}

static void LetterGone(void)                            // it left the box: back to the rack
{
    if (sList.sel > 0 && sList.sel >= Mail_Count())
        sList.sel--;
    sView = V_INBOX;
    Draw();
}

static void UpdateLetter(const UiTouch *t)
{
    int i = sList.sel;
    if (sOpenT) {
        if (t->down || (gUiNav & (KEY_A | KEY_B)) || ++sOpenT >= OPEN_END) {
            sOpenT = 0;
            Draw();
        } else
            DrawUnfold();
        return;
    }
    if (UiSure_Lapsed())
        Draw();
    int to = sScroll;                                   // the text: drag, Up / Down held
    u16 held = keysHeld();
    if (t->down && t->y >= LET_Y && t->y < LetterEnd()) {
        sDragY = (s16)t->y;
        sDragFrom = sScroll;
    } else if (!t->held)
        sDragY = -1;
    else if (sDragY >= 0)
        to = sDragFrom + sDragY - t->y;
    int part = sScroll % TEXT_LINE_H;
    if (held & (KEY_DOWN | KEY_UP))
        to += held & KEY_DOWN ? 3 : -3;
    else if (part && !t->held)                          // let go: it settles on a whole line
        to += part * 2 < TEXT_LINE_H ? -1 : 1;
    to = to < 0 ? 0 : to > sScrollMax ? sScrollMax : to;
    if (to != sScroll) {
        sScroll = (s16)to;
        Focus_Begin();
        DrawLetter();
        return;
    }
    if (!t->down)
        return;
    for (int k = 0, ax = SHELF_X; k < MAIL_SLOTS_MAX; k++) {
        u16 it = Mail_ItemAt(i, k);
        if (it == ITEM_NONE)
            continue;
        if (Ui_In(t->x, t->y, ax - 2, SHELF_Y - 1, 36, 26)) {
            ItemEnh e;
            UiTip_ShowEnh(it, Mail_EnhAt(i, k, &e) ? &e : NULL, ax, SHELF_Y, 28, 44, -1, 0);
            return;
        }
        ax += SHELF_DX;
    }
    if (FootHit(t, 0) && Mail_HasAttachments(i)) {
        Take(i, i + 1);
        Draw();
    } else if (FootHit(t, 2) && Mail_CanReturn(i)) {
        char from[32], subj[4], body[4], b[48];
        Mail_Text(i, from, sizeof from, subj, sizeof subj, body, sizeof body);
        const char *why = Mail_Return(i);
        snprintf(b, sizeof b, "Sent back to %s", from);
        Ui_Toast(why ? why : b, why ? TC_RED : TC_GREEN);
        if (!why)
            LetterGone();
    } else if (FootHit(t, 1)) {
        if (Mail_HasAttachments(i) && !UiSure_Tap((u32)i)) {   // still holds something: ask once
            Draw();
            return;
        }
        Mail_Delete(i);
        Sfx_Play(SND_MENU_CLOSE);
        LetterGone();
    }
}

// ------------------------------------------------------------------ send

static int AttachedAt(u8 tab, u8 idx)
{
    for (int a = 0; a < sAttN; a++)
        if (sAtt[a].tab == tab && sAtt[a].idx == idx)
            return a;
    return -1;
}

static bool Held(u8 tab, u8 idx) { return Loadout_Holds(gInv.slot[tab][idx].item, Inv_Enh(tab, idx)) >= 0; }

static u8 SendMark(u8 tab, u8 idx)
{
    return AttachedAt(tab, idx) >= 0 ? PMARK_IN : Held(tab, idx) ? PMARK_OFF : PMARK_NONE;
}

static void Detach(int a)
{
    memmove(&sAtt[a], &sAtt[a + 1], sizeof sAtt[0] * (size_t)(sAttN - a - 1));
    memmove(&sAttItem[a], &sAttItem[a + 1], sizeof sAttItem[0] * (size_t)(sAttN - a - 1));
    sAttN--;
}

static void CheckAttachments(void)     // the bag may have changed (a potion used): drop stale ones
{
    for (int a = 0; a < sAttN; a++) {
        const ItemStack *st = &gInv.slot[sAtt[a].tab][sAtt[a].idx];
        if (st->item != sAttItem[a] || !st->count) {
            Detach(a);
            a--;
        } else if (sAtt[a].count > st->count) {
            sAtt[a].count = st->count;
        }
    }
}

static u32 Fee(void) { return Post_Fee(sAttN, sMeso); }
static bool Any(void) { return sAttN || sMeso || sNote[0]; }
static bool Afford(void) { return (u64)sMeso + Fee() <= gPlayer.meso; }

static void DrawPockets(u8 (*mark)(u8, u8))
{
    sPk.mark = mark;
    Text_SetSmall(true);
    for (int k = 0; k < INV_TABS; k++) {
        u8 tab = Inv_TabAt(k);
        bool on = sPk.cat == tab + 1;
        int x = 4 + k * 27;
        Text_Pill(x, 67, 26, 12, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_SetFlat(on);
        Text_DrawCentered(x + 13, 70, gInvTabName[tab], on ? PC_INK : PC_FOLD);
        Text_SetFlat(false);
        Focus_Add(x, 67, 26, 12);
    }
    Text_SetSmall(false);
    Pockets_Draw(&sPk);
    if (!sPk.count) {
        Text_DrawCentered(75, 110, "Nothing here", PC_FOLD);
    } else if (sPk.pages > 1) {
        char b[12];
        snprintf(b, sizeof b, "%u/%u", sPk.page + 1, sPk.pages);
        Part_SmallC(72, 158, b, TC_WHITE);
    }
}

static bool PocketTab(const UiTouch *t)
{
    for (int k = 0; t->down && k < INV_TABS; k++)
        if (Ui_In(t->x, t->y, 4 + k * 27, 64, 27, 17)) {
            sPk.cat = (u8)(Inv_TabAt(k) + 1);
            sPk.page = 0;
            Sfx_Play(SND_CURSOR);
            return true;
        }
    return false;
}

static void DrawSend(void)
{
    char b[48], t[24];
    bool up = sAmtFor >= 0;                             // the amount card is over the pockets
    if (up) {
        Focus_Begin();
        Amount_Draw(&sAmt);
    } else {
        CheckAttachments();
        DrawPockets(SendMark);
    }
    // the label: who it goes to
    Part_Paper(LABEL_X, LABEL_Y, LABEL_W, 25);
    Text_SetFlat(true);
    if (sHeroN) {
        const PostHero *h = &sHeroes[sTo];
        Text_FillRect(LABEL_X + 2, LABEL_Y + 1, 24, 23, PC_FOLD);
        HeroFace(sTo, LABEL_X + 14, LABEL_Y + 24, 144, LABEL_X + 2, LABEL_Y, 24);
        Text_DrawEllipsis(LABEL_X + 28, LABEL_Y + 1, 66, h->name, PC_INK);
        snprintf(b, sizeof b, "Lv %u %s", h->level, h->classId < CLASS_COUNT ? gClasses[h->classId].name : "");
        Part_Small(LABEL_X + 28, LABEL_Y + 16, b, TC_MUTED);
        if (sHeroN > 1)
            Text_DrawRight(LABEL_X + LABEL_W - 4, LABEL_Y + 6, ">", PC_WAX);
        if (!up)
            Focus_Add(LABEL_X, LABEL_Y, LABEL_W, 25);
    } else
        Text_DrawCentered(LABEL_X + LABEL_W / 2, LABEL_Y + 6, "No other hero", TC_MUTED);
    Text_SetFlat(false);
    // the box
    for (int k = 0; k < sAttN; k++) {
        int x = BOX_X + (k & 1) * BOX_DX, y = BOX_Y + (k >> 1) * BOX_DY;
        const ItemStack *st = &gInv.slot[sAtt[k].tab][sAtt[k].idx];
        const ItemEnh *e = Inv_Enh(sAtt[k].tab, sAtt[k].idx);
        SubGfx_SetCellBigEx((u8)(BOX_CELL + k), st->item, x + 2, y + 2, 2, false);
        if (st->count > 1 || (e && !Enh_Empty(e))) {
            Ui_FormatShort(b, sizeof b, sAtt[k].count);
            Text_SetSmall(true);
            Text_DrawOutlinedRight(x + 30, y + 23, st->count > 1 ? b : "+", PC_DARK, TC_WHITE);
            Text_SetSmall(false);
        }
        if (!up)
            Focus_Add(x, y, 29, 29);
    }
    // the note and the coins beside it
    if (sNote[0])
        UiSlot_Badge(243, 107, true);
    Part_SmallC(243, 115, "Note", PC_FOLD);
    Ui_FormatShort(t, sizeof t, sMeso);
    Part_SmallC(242, 142, t, sMeso ? TC_GOLD : PC_FOLD);
    if (!up) {
        Focus_Add(236, 94, 15, 19);
        Focus_Add(236, 122, 15, 17);
        Foot(0, "Send", sHeroN && Any() && Afford(), 0);
        Foot(1, "Clear", false, 0);
        BackButton();
    }
    // facts: postage, how long, what is on its way
    u32 next;
    int n = Post_InTransit(&next), y = n ? 173 : 176;
    Ui_FormatThousands(t, sizeof t, Fee());
    snprintf(b, sizeof b, "Postage %s", t);
    Part_Small(125, y, b, Afford() ? TC_GOLD : TC_RED);
    snprintf(b, sizeof b, "%d-%d min", POST_DELAY_MIN / 60, POST_DELAY_MAX / 60);
    Part_Small(125, y + 7, b, PC_FOLD);
    if (n) {
        Mins(t, sizeof t, next);
        snprintf(b, sizeof b, next ? "Posted %d: %s" : "Posted %d", n, t);
        Part_Small(125, y + 13, b, PC_FOLD);
    }
}

static const ItemStack *CodeStack(void)
{
    if (sPickAt < 0)
        return NULL;
    const ItemStack *st = &gInv.slot[sPickAt >> 8][sPickAt & 255];
    return st->item == ITEM_EMPTY || !st->count ? NULL : st;
}

static void AmountFor(int what)
{
    static const u32 kSteps[] = { 0, 100, 500, 1000, 5000, 10000, 50000, 100000, 500000, 1000000, 5000000,
                                  10000000, 50000000, 100000000 };
    memset(&sAmt, 0, sizeof sAmt);
    if (what == AMT_MESO) {
        u32 fee = Post_Fee(sAttN, 1);
        sAmt.title = "Meso";
        sAmt.titleCol = PC_INK;
        sAmt.all = "Max";
        sAmt.meso = true;
        sAmt.max = gPlayer.meso > fee ? gPlayer.meso - fee : 0;
        sAmt.val = sMeso > sAmt.max ? sAmt.max : sMeso;
        sAmt.steps = kSteps;
        sAmt.stepN = sizeof kSteps / sizeof kSteps[0];
    } else {
        bool code = what == AMT_CODE;
        const ItemStack *st = code ? CodeStack() : &gInv.slot[sAtt[what].tab][sAtt[what].idx];
        sAmt.title = gItems[st->item].name;
        sAmt.titleCol = Part_Rarity(gItems[st->item].rarity, true);
        sAmt.all = "All";
        sAmt.min = 1;
        sAmt.max = code && st->count > MCODE_MAX_COUNT ? MCODE_MAX_COUNT : st->count;
        sAmt.val = code ? sCodeCount : sAtt[what].count;
    }
    sAmtFor = (s8)what;
    Focus_Reset();
    Sfx_Play(SND_CURSOR);
    Draw();
}

static void AmountClose(void)
{
    u32 v = sAmt.val < sAmt.min ? sAmt.min : sAmt.val;
    if (sAmtFor == AMT_MESO)
        sMeso = v;
    else if (sAmtFor == AMT_CODE)
        sCodeCount = (u16)v;
    else if (sAmtFor < sAttN)
        sAtt[sAmtFor].count = (u16)v;
    sAmtFor = -1;
    Focus_Reset();
    Draw();
}

static void UpdateAmount(const UiTouch *t)
{
    int r = Amount_Touch(&sAmt, t);
    if (r == AMOUNT_DONE || (t->down && !Ui_In(t->x, t->y, AMT_X, AMT_Y, 136, 100)))
        AmountClose();
    else if (r == AMOUNT_CHANGED) {
        Sfx_Play(SND_CURSOR);
        Focus_Begin();
        Amount_Draw(&sAmt);
        Focus_Draw();
    }
}

static void ClearLetter(void)
{
    sAttN = 0;
    sMeso = 0;
    sNote[0] = 0;
}

static void DoSend(void)
{
    u32 in = 0;
    bool parcel = sAttN || sMeso;
    const char *why = Post_Send(&sHeroes[sTo], sAtt, sAttN, sMeso, sNote, &in);
    if (why) {
        Ui_Toast(why, TC_RED);
        return;
    }
    snprintf(sSent.name, sizeof sSent.name, "%s", sHeroes[sTo].name);
    sSent.in = in;
    sSent.parcel = parcel;
    ClearLetter();
    sWrapT = 0;
    sView = V_WRAP;
}

static void UpdateSend(const UiTouch *t)
{
    if (++sTick >= 60) {                                // "on its way" counts down
        sTick = 0;
        if (Post_InTransit(NULL) && !sPk.held && !t->down) {
            Draw();
            return;
        }
    }
    u8 tab, idx;
    int r = PocketTab(t) ? POCKET_PAGE : Pockets_Touch(&sPk, t, &tab, &idx);
    if (r == POCKET_PICK) {
        int a = AttachedAt(tab, idx);
        if (a >= 0)
            Detach(a);
        else if (Held(tab, idx))
            Ui_Toast("A loadout uses that piece", TC_RED);
        else if (!sHeroN)
            Ui_Toast("No other hero to send to yet", TC_MUTED);
        else if (sAttN >= POST_ITEMS) {
            Sfx_Play(SND_MENU_CLOSE);
            Ui_Toast("A letter holds 4 items", TC_RED);
        } else {
            sAttItem[sAttN] = gInv.slot[tab][idx].item;
            sAtt[sAttN++] = (PostAttach){ tab, idx, gInv.slot[tab][idx].count };
            Sfx_Play(SND_PICKUP);
        }
    }
    if (r == POCKET_PICK || r == POCKET_PAGE) {
        Draw();
        return;
    }
    if (r == POCKET_WAIT || !t->down)
        return;
    if (FootHit(t, 0)) {
        if (sHeroN && Any() && Afford())
            DoSend();
        else
            Ui_Toast(!sHeroN ? "No other hero to send to yet" : !Any() ? "The box is empty" : "Not enough meso for the postage",
                     Any() ? TC_RED : TC_MUTED);
    } else if (FootHit(t, 1)) {
        ClearLetter();
        Sfx_Play(SND_MENU_CLOSE);
    } else if (Ui_In(t->x, t->y, LABEL_X, LABEL_Y - 2, LABEL_W, 27)) {
        if (sHeroN < 2)
            return;
        sTo = (sTo + 1) % sHeroN;
        Sfx_Play(SND_CURSOR);
    } else if (Ui_In(t->x, t->y, 233, 92, 22, 28)) {
        sView = V_NOTES;
        Focus_Reset();
    } else if (Ui_In(t->x, t->y, 233, 120, 22, 30)) {
        AmountFor(AMT_MESO);
        return;
    } else {
        int k = (t->x - BOX_X + 2) / BOX_DX + 2 * ((t->y - BOX_Y + 2) / BOX_DY);
        if (!Ui_In(t->x, t->y, BOX_X - 2, BOX_Y - 2, 2 * BOX_DX, 2 * BOX_DY) || k >= sAttN)
            return;
        if (gInv.slot[sAtt[k].tab][sAtt[k].idx].count > 1) {
            AmountFor(k);
            return;
        }
        Detach(k);
        Sfx_Play(SND_CURSOR);
    }
    Draw();
}

#define PAD_X 34
#define PAD_Y 63
#define PAD_W 188
static void DrawNotes(void)                             // a pad on the desk: the phrases on its lines
{
    Text_FillRect(PAD_X + 4, PAD_Y + 4, PAD_W, 103, PC_DARK);
    Part_Paper(PAD_X, PAD_Y, PAD_W, 103);
    Text_FillRect(PAD_X, PAD_Y, PAD_W, 4, PC_WAX);      // its glued top edge
    Text_FillRect(PAD_X, PAD_Y + 4, PAD_W, 1, PC_FOLD);
    Text_FillRect(PAD_X + 15, PAD_Y + 5, 1, 97, TC_RED);
    for (int r = 0; r < PHRASES; r++) {
        int y = PAD_Y + 6 + r * 14;
        bool on = !strcmp(sNote, kPhrases[r]);
        if (r < PHRASES - 1)
            Text_FillRect(PAD_X + 1, y + 12, PAD_W - 2, 1, PC_FOLD);
        if (on)
            Text_FillRect(PAD_X + 16, y - 1, PAD_W - 17, 13, TC_WHITE);
        Text_SetFlat(true);
        if (on)
            Text_Draw(PAD_X + 4, y, "\x81", PC_WAX);
        Text_Draw(PAD_X + 21, y, kPhrases[r], PC_INK);
        Text_SetFlat(false);
        Focus_Add(PAD_X + 17, y - 1, PAD_W - 20, 13);
    }
    Foot(0, "Write", false, 0);
    Foot(1, "No note", !sNote[0], 0);
    BackButton();
}

static void UpdateNotes(const UiTouch *t)
{
    if (!t->down)
        return;
    if (FootHit(t, 0)) {
        UiKeys_Open(&sKeys, sNote, POST_NOTE - 1, "Your note");
        sView = V_NOTEKEYS;
    } else if (FootHit(t, 1)) {
        sNote[0] = 0;
        sView = V_SEND;
    } else {
        int r = (t->y - PAD_Y - 5) / 14;
        if (!Ui_In(t->x, t->y, PAD_X, PAD_Y + 5, PAD_W, 14 * PHRASES))
            return;
        snprintf(sNote, sizeof sNote, "%s", kPhrases[r]);
        sView = V_SEND;
    }
    Sfx_Play(SND_CURSOR);
    Focus_Reset();
    Draw();
}

// ------------------------------------------------------------------ sending: the show

// Frames rendered by tools/post_show.py,
// in their own 15 colours (the text layer's wood bank, rows SHOW_R0..): "PSH1", the colours, a frame table, 4bpp rows.
#define SHOW_R0 8
#define SHOW_R1 21
#define SHOW_X  52
#define SHOW_Y  66
static u8 *sShow;
enum { PAR_LABEL = 12, PAR_POSTED, PAR_STAMP, ENV_SEALED = 6, ENV_POSTED, ENV_STAMP };

static void ShowFree(void)
{
    free(sShow);
    sShow = NULL;
}

static void ShowEnd(void)                               // left early: the rows in the page's own colours again
{
    if (sShow)
        Text_SetRowsDark(SHOW_R0, SHOW_R1, false);
    ShowFree();
}

static void ShowDraw(int f, int dx, int dy)
{
    if (!sShow || f >= sShow[4])
        return;
    const ShowFrame *a = (const ShowFrame *)(sShow + 40) + f;
    Text_ClipRows(SHOW_R0 * 8, SHOW_R1 * 8);
    Text_Blit(SHOW_X + a->x + dx, SHOW_Y + a->y + dy, a->w, a->h, sShow + a->off);
    Text_ClipRows(0, 192);
}

static void DrawWrap(void)
{
    int t = sWrapT;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    if (!t) {
        ShowFree();
        sShow = Asset_Load(sSent.parcel ? "ui/bd_post_parcel.bin" : "ui/bd_post_env.bin", NULL);
        if (sShow && memcmp(sShow, "PSH1", 4))
            ShowFree();
        if (sShow)
            Text_SetWoodPal((const u16 *)(sShow + 8));
    }
    bool gone = t >= W_GONE || !sShow;
    if (gone) {
        Text_Flush();                                   // the last of it goes before its colours do
        Text_SetRowsDark(SHOW_R0, SHOW_R1, false);
    } else
        Text_SetRowsWood(SHOW_R0, SHOW_R1);
    DrawTabs();
    BackButton();
    if (!gone) {
        // the frame each step starts: flaps, tape, ribbon, bow, label, stamped / letter in, flap, seal, stamped
        static const u8 kParAt[14] = { 0, 5, 9, 12, 15, 18, 22, 25, 28, 32, 35, 38, 42, W_STAMP };
        static const u8 kEnvAt[8] = { 0, 6, 11, 17, 20, 23, 32, W_STAMP };
        const u8 *at = sSent.parcel ? kParAt : kEnvAt;
        int n = sSent.parcel ? 14 : 8, f = 0;
        while (f + 1 < n && t >= at[f + 1])
            f++;
        int go = t > W_GO ? t - W_GO : 0, dx = go * go / 2, dy = 0;     // it slides off the counter
        if (t == W_LID || t == W_LID + 1 || t == W_STAMP || t == W_STAMP + 1)
            dy = 2 - (t & 1);                           // the thump
        ShowDraw(f, dx, dy);
        if (t >= W_STAMP - 6 && t < W_STAMP)            // the stamp comes down on it
            ShowDraw(sSent.parcel ? PAR_STAMP : ENV_STAMP, sSent.parcel ? 48 : 85, (sSent.parcel ? 32 : 18) - (W_STAMP - t) * 5);
        return;
    }
    ShowFree();
    char b[40], m[16];
    Part_Paper(64, 86, 128, 44);
    Text_FillRect(70, 90, 116, 1, PC_WAX);
    Text_FillRect(70, 125, 116, 1, PC_WAX);
    Text_SetFlat(true);
    snprintf(b, sizeof b, "Sent to %s", sSent.name);
    Text_DrawCentered(128, 95, b, PC_INK);
    Mins(m, sizeof m, sSent.in);
    snprintf(b, sizeof b, "Arrives in %s", m);
    Text_DrawCentered(128, 108, b, TC_MUTED);
    Text_SetFlat(false);
}

static void UpdateWrap(const UiTouch *t)
{
    bool skip = t->down || (gUiNav & (KEY_A | KEY_B));
    if (skip && sWrapT < W_GONE)
        sWrapT = W_GONE;
    else if (skip || ++sWrapT >= W_END) {
        sView = V_SEND;
        Focus_Reset();
        Draw();
        return;
    }
    if (sWrapT == W_LID || sWrapT == W_STAMP)
        Sfx_Play(SND_HIT);
    else if (sWrapT == W_GO)
        Sfx_Play(SND_SWING_THROW);
    else if (sWrapT == W_GONE)
        Sfx_Play(SND_QUEST_ACCEPT);
    if (sWrapT <= W_GONE)
        DrawWrap();
}

// ------------------------------------------------------------------ code (mail codes, mailcode.h)

static const char *CodeWhy(void) { return MailCode_CanSend((u8)(sPickAt >> 8), (u8)sPickAt); }

static u8 CodeMark(u8 tab, u8 idx)
{
    return sPickAt == (tab << 8 | idx) ? PMARK_SEL : MailCode_CanSend(tab, idx) ? PMARK_OFF : PMARK_NONE;
}

static bool PostTyped(void)
{
    u32 p;
    char me[MCODE_POST_LEN + 1];
    MailCode_MyPost(me);
    return MailCode_ParsePost(sCodePost, &p) && strcmp(sCodePost, me);
}

static void CodeStep(int d)                             // (0: only keeps it in range)
{
    const ItemStack *st = CodeStack();
    int most = !st ? 0 : st->count > MCODE_MAX_COUNT ? MCODE_MAX_COUNT : st->count, c = sCodeCount + d;
    sCodeCount = (u16)(!most ? 0 : c < 1 ? 1 : c > most ? most : c);
}

static void Ticket(int x, int y, int w, int h)          // punched edges, two red rules
{
    Text_FillRect(x + 2, y + 2, w, h, PC_DARK);
    Text_FillRect(x, y, w, h, PC_PAPER);
    Part_Grain(x, y, w, h, false);
    Text_FillRect(x, y, w, 1, TC_WHITE);
    Text_FillRect(x + 4, y + 2, w - 8, 1, PC_WAX);
    Text_FillRect(x + 4, y + h - 3, w - 8, 1, PC_WAX);
    for (int i = 4; i < h - 4; i += 7) {
        Text_FillRect(x, y + i, 2, 3, PC_DARK);
        Text_FillRect(x + w - 2, y + i, 2, 3, PC_DARK);
    }
}

static void DrawCode(void)
{
    char b[24], me[MCODE_POST_LEN + 1];
    bool up = sAmtFor >= 0;
    const ItemStack *st = CodeStack();
    if (!st)
        sPickAt = -1;
    CodeStep(0);
    if (up) {
        Focus_Begin();
        Amount_Draw(&sAmt);
    } else
        DrawPockets(CodeMark);
    int x = TIC_X + 8, r = TIC_X + TIC_W - 8, w = r - x;
    Ticket(TIC_X, TIC_Y, TIC_W, TIC_H);
    Text_SetFlat(true);
    MailCode_MyPost(me);
    Part_Small(x, 76, "My post code", TC_MUTED);
    Text_DrawRight(r, 72, me, PC_INK);
    Text_FillRect(x, 86, w, 1, PC_FOLD);
    Text_FillRect(x, 90, 30, 30, PC_WOOD);
    const char *why = st ? CodeWhy() : NULL;
    if (st) {
        SubGfx_SetCellBigEx(BOX_CELL, st->item, x + 3, 93, 1, false);
        Part_Small(x, 122, gItems[st->item].name, Part_Rarity(gItems[st->item].rarity, true));
        snprintf(b, sizeof b, "%u", sCodeCount);
        Text_DrawCentered(x + 63, 98, b, PC_INK);
    } else
        Text_DrawCentered(x + 15, 98, "?", PC_FOLD);
    if (why)
        Text_DrawWrappedN(x, 130, w, why, PC_WAX, 3);
    else {
        Part_Small(x, 135, "Friend's post code", TC_MUTED);
        Text_FillRect(x, 143, w, 15, TC_WHITE);
        Text_FillRect(x, 143, w, 1, TC_MUTED);
        Text_DrawCentered(x + w / 2, 144, sCodePost[0] ? sCodePost : "----", !sCodePost[0] ? PC_FOLD : PostTyped() ? PC_INK : TC_RED);
    }
    Text_SetFlat(false);
    bool many = st && st->count > 1;
    if (many) {
        Part_Button(x + 33, 97, 15, "-", sCodeCount > 1, 0);
        Part_Button(x + 78, 97, 15, "+", sCodeCount < st->count, 0);
    }
    if (up)
        return;
    if (!why)
        Focus_Add(x, 143, w, 15);
    if (many) {
        Focus_Add(x + 33, 97, 15, 15);
        Focus_Add(x + 50, 97, 26, 15);
        Focus_Add(x + 78, 97, 15, 15);
    }
    Foot(0, "Make", st && !why && PostTyped(), 0);
    Foot(1, "Redeem", true, 0);
    Foot(2, "Codes", MailCode_SentCount() > 0, 0);
    BackButton();
}

static void Threes(char *out, const char *code)         // "ABC DEF GHJ", 9 characters
{
    for (int i = 0; i < 9 && code[i]; i++) {
        if (i && i % 3 == 0)
            *out++ = ' ';
        *out++ = code[i];
    }
    *out = 0;
}

static void DrawTicket(void)                            // one code, large, in threes
{
    char code[MCODE_LEN + 1], post[MCODE_POST_LEN + 1], b[56], l[16];
    u16 it, n;
    if (!MailCode_Sent(sTicket, code, &it, &n, post))
        return;
    Ticket(10, 64, 236, 101);
    Text_FillRect(22, 72, 30, 30, PC_WOOD);
    if (it != ITEM_NONE)
        SubGfx_SetCellBigEx(BOX_CELL, it, 25, 75, 1, false);
    Text_SetFlat(true);
    snprintf(b, sizeof b, "%s x%u", it != ITEM_NONE ? gItems[it].name : "?", n);
    Text_DrawEllipsis(60, 74, 150, b, it != ITEM_NONE ? Part_Rarity(gItems[it].rarity, true) : PC_INK);
    snprintf(b, sizeof b, "For %s", post);
    Text_Draw(60, 87, b, TC_MUTED);
    for (int r = 0; r < 2; r++) {
        Threes(l, code + r * 9);
        Part_Big(128, 107 + r * 26, l, PC_INK);
    }
    Text_SetFlat(false);
    Part_Seal(226, 83, 11, false);
    Foot(0, "Codes", true, 0);
    BackButton();
}

static void DrawCodes(void)                             // the last four
{
    char code[MCODE_LEN + 1], post[MCODE_POST_LEN + 1], b[56], l[2][16];
    for (int i = 0; i < MailCode_SentCount(); i++) {
        u16 it, n;
        if (!MailCode_Sent(i, code, &it, &n, post))
            break;
        int y = 64 + i * 26;
        Ticket(10, y, 236, 24);
        if (it != ITEM_NONE)
            SubGfx_SetCellBigEx((u8)(BOX_CELL + i), it, 15, y, 1, false);
        Threes(l[0], code);
        Threes(l[1], code + 9);
        Text_SetFlat(true);
        snprintf(b, sizeof b, "%s %s", l[0], l[1]);
        Text_Draw(46, y + 3, b, PC_INK);
        snprintf(b, sizeof b, "%s x%u, for %s", it != ITEM_NONE ? gItems[it].name : "?", n, post);
        Part_Small(46, y + 14, b, TC_MUTED);
        Text_SetFlat(false);
        Focus_Add(10, y, 236, 24);
    }
    BackButton();
}

static void DoMake(void)
{
    char code[MCODE_LEN + 1];
    const char *why = MailCode_Make((u8)(sPickAt >> 8), (u8)sPickAt, sCodeCount, sCodePost, code);
    if (why) {
        Ui_Toast(why, TC_RED);
        return;
    }
    Sfx_Play(SND_QUEST_DONE);
    sPickAt = -1;
    sTicket = 0;
    sView = V_TICKET;
    Focus_Reset();
}

static bool DoRedeem(void)
{
    u16 it = ITEM_NONE, cnt = 0;
    const char *why = MailCode_Redeem(sCodeIn, &it, &cnt);
    if (why) {                                      // stays on the keyboard: fix the typo
        Ui_ToastNow(why, TC_RED);
        return false;
    }
    char b[96];
    snprintf(b, sizeof b, "Redeemed: %s x%u!", gItems[it].name, cnt);
    Ui_ToastFor(b, TC_GREEN, 200);
    Sfx_Play(SND_PICKUP);
    sCodeIn[0] = 0;
    return true;
}

static void UpdateCode(const UiTouch *t)
{
    int x = TIC_X + 8;
    u8 tab, idx;
    const ItemStack *st = CodeStack();
    for (int d = 0; st && st->count > 1 && d < 2; d++)
        if (Part_Run(t, x + (d ? 76 : 31), 94, 19, 21)) {
            CodeStep(d ? 1 : -1);
            Draw();
            return;
        }
    int r = PocketTab(t) ? POCKET_PAGE : Pockets_Touch(&sPk, t, &tab, &idx);
    if (r == POCKET_PICK) {
        s16 at = (s16)(tab << 8 | idx);
        sPickAt = sPickAt == at ? -1 : at;
        sCodeCount = sPickAt < 0 ? 0 : gInv.slot[tab][idx].count;   // the whole stack
        Sfx_Play(SND_CURSOR);
    }
    if (r == POCKET_PICK || r == POCKET_PAGE) {
        Draw();
        return;
    }
    if (r == POCKET_WAIT || !t->down)
        return;
    if (FootHit(t, 0)) {
        const char *why = !st ? "Nothing is picked" : CodeWhy();
        if (!why && !PostTyped())
            why = sCodePost[0] ? "That post code is yours or too short" : "No post code yet";
        if (why)
            Ui_Toast(why, TC_MUTED);
        else
            DoMake();
    } else if (FootHit(t, 1)) {
        UiKeys_OpenCode(&sKeys, sCodeIn, MCODE_LEN, "A friend's code (18 characters)");
        sView = V_REDEEMKEYS;
    } else if (FootHit(t, 2)) {
        if (!MailCode_SentCount()) {
            Ui_Toast("No codes made yet", TC_MUTED);
            return;
        }
        sView = V_CODES;
        Focus_Reset();
    } else if (st && st->count > 1 && Ui_In(t->x, t->y, x + 50, 94, 26, 21)) {
        AmountFor(AMT_CODE);
        return;
    } else if (!(st && CodeWhy()) && Ui_In(t->x, t->y, x - 2, 140, TIC_W - 12, 21)) {
        UiKeys_OpenCode(&sKeys, sCodePost, MCODE_POST_LEN, "Your friend's post code (4)");
        sView = V_POSTKEYS;
    } else
        return;
    Draw();
}

// ------------------------------------------------------------------ page

static bool KeysView(void) { return sView == V_NOTEKEYS || sView == V_POSTKEYS || sView == V_REDEEMKEYS; }

static void Draw(void)
{
    static const char *const kBd[3] = { "post_in", "post_send", "post_desk" };
    const char *bd = kBd[sView <= V_LETTER ? 0 : sView == V_SEND || sView == V_CODE ? 1 : 2];
    HideAll();
    Focus_Begin();
    if (sView != V_WRAP)
        ShowEnd();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    if (sBd != bd)
        Part_Swap();                                    // the old view's things go before the counter changes
    if (sBd != bd && Ui_Backdrop(bd)) {
        sBd = bd;
        Text_SetPostLook();
    }
    if (KeysView()) {
        UiKeys_Draw(&sKeys, KEYS_Y);
        BackButton();
        return;
    }
    if (sView == V_LETTER) {
        if (sOpenT)
            DrawUnfold();
        else
            DrawLetter();
        return;
    }
    if (sView != V_WRAP)
        DrawTabs();
    switch (sView) {
    case V_INBOX: DrawRack(); return;
    case V_WRAP: DrawWrap(); return;
    case V_SEND: DrawSend(); break;
    case V_NOTES: DrawNotes(); break;
    case V_CODE: DrawCode(); break;
    case V_CODES: DrawCodes(); break;
    case V_TICKET: DrawTicket(); break;
    }
    Focus_Draw();
}

static void SetTab(int k)
{
    static const u8 kView[TABS] = { V_INBOX, V_SEND, V_CODE };
    sView = kView[k];
    sFoot = 0;
    sAmtFor = -1;
    sPk.held = 0;
    UiSure_Clear();
    Focus_Reset();
    if (sTo >= sHeroN)
        sTo = 0;
    Draw();
}

static void Open(void)
{
    Ui_PagePanel();
    sBd = NULL;
    SubGfx_Acquire();
    SubGfx_UseBig();
    SubGfx_WellColours(RGB15(8, 4, 2));
    Mail_PostSync();                    // anything that has arrived by now is here
    sHeroN = Post_Heroes(sHeroes, 4);
    sList.top = sList.sel = 0;
    sPk.page = 0;
    sOpenT = 0;
    sFace = 0xFF;
    ClearLetter();
    sPickAt = -1;
    sCodeIn[0] = 0;
    SetTab(0);
}

static void Close(void)
{
    HideAll();
    ShowEnd();
    sFace = 0xFF;
    Text_SetShop(false);
    SubGfx_TreeIconsFree();
    SubGfx_Release();
    Npc_EndTalk();
}

static bool Back(void)                  // B: what is on top closes first
{
    static const u8 kUp[] = { [V_LETTER] = V_INBOX, [V_NOTES] = V_SEND, [V_NOTEKEYS] = V_SEND, [V_WRAP] = V_SEND,
                              [V_POSTKEYS] = V_CODE, [V_REDEEMKEYS] = V_CODE, [V_CODES] = V_CODE, [V_TICKET] = V_CODE };
    if (sAmtFor >= 0) {
        AmountClose();
        return true;
    }
    if (sView == V_INBOX || sView == V_SEND || sView == V_CODE)
        return false;
    if ((sView == V_WRAP && sWrapT < W_GONE) || (sView == V_LETTER && sOpenT))
        return true;                    // (Update ends the show)
    sView = kUp[sView];
    Focus_Reset();
    Draw();
    return true;
}

static void Update(const UiTouch *in)
{
    UiTouch press;
    const UiTouch *t = in;
    bool show = sView == V_WRAP || (sView == V_LETTER && sOpenT);
    if (!show && Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (KeysView()) {
        int r = t->down ? UiKeys_Touch(&sKeys, KEYS_Y, t->x, t->y) : UiKeys_Nav(&sKeys, gUiNav & ~KEY_B);
        if (r == UIKEYS_DONE) {
            if (sView == V_REDEEMKEYS && sCodeIn[0] && !DoRedeem())
                return;
            sView = sView == V_NOTEKEYS ? V_SEND : V_CODE;
            Draw();
        } else if (r == UIKEYS_TYPED) {
            UiKeys_Draw(&sKeys, KEYS_Y);
        }
        return;
    }
    if (sView == V_INBOX) {
        if (!t->down && !sFoot && (gUiNav & (KEY_LEFT | KEY_RIGHT))) {
            SetTab((gUiNav & KEY_RIGHT) ? 1 : 2);
            return;
        }
    } else if (!show && !t->down) {
        int f = Focus_Nav(sView == V_LETTER ? gUiNav & ~(KEY_UP | KEY_DOWN) : gUiNav, &press);  // (they scroll a letter)
        if (f == FOCUS_MOVED) {
            Draw();
            return;
        }
        if (f == FOCUS_PRESS) {
            t = &press;
            if (Ui_BackHit(t)) {
                Ui_Back();
                return;
            }
        }
    }
    if (sAmtFor >= 0) {
        UpdateAmount(t);
        return;
    }
    if (t->down && !show && sView != V_LETTER)
        for (int k = 0; k < TABS; k++)
            if (Ui_In(t->x, t->y, TAB_X(k) - 1, TAB_Y - 3, TAB_W + 2, 21)) {
                Sfx_Play(SND_CURSOR);
                SetTab(k);
                return;
            }
    switch (sView) {
    case V_INBOX: UpdateInbox(t); break;
    case V_LETTER: UpdateLetter(t); break;
    case V_SEND: UpdateSend(t); break;
    case V_WRAP: UpdateWrap(t); break;
    case V_NOTES: UpdateNotes(t); break;
    case V_CODE: UpdateCode(t); break;
    case V_CODES:
        for (int i = 0; t->down && i < MailCode_SentCount(); i++)
            if (Ui_In(t->x, t->y, 10, 64 + i * 26, 236, 25)) {
                sTicket = (u8)i;
                sView = V_TICKET;
                Focus_Reset();
                Draw();
                return;
            }
        break;
    case V_TICKET:
        if (t->down && FootHit(t, 0)) {
            sView = V_CODES;
            Focus_Reset();
            Draw();
        }
        break;
    }
}

const UiPageDef gPageMail = { Open, Update, Close, Back, false, true };   // navKeys: the D-pad drives the page
