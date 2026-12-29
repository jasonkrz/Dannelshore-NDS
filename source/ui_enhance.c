// Scroll page: the piece lies large on Scrollkeeper
// Lutil's reading table (tools/scroll_art.py "scroll_desk", ui_parts.h's paper and brass), the gear the scroll fits in
// pockets under it (worn first, then the bag), its sheet on the right: full name, upgrade slots as boxes (gold = succeeded,
// crossed = failed), the chance and what it adds. < and > step through the scrolls in the bag. Used, the scroll unrolls
// over the piece and burns away; then the circle lights up or ash falls, and the sheet says what became of the numbers.
// The rules are enhance.c's: rolled, spent and saved at the press; what follows is only the show (a tap or A ends it).
// The result also plays over the hero's head on the top screen (enchfx.c). Opened from the Bag, or from the scroll case
// (ui_scrollcase.c); Back returns there.
#include "quest.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "achieve.h"
#include "enchfx.h"
#include "asset.h"
#include "enhance.h"
#include "feel.h"
#include "gearlevel.h"
#include "inventory.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "storage.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_slots.h"
#include "gen/assets.h"

#define CX      79                              // the table's circle
#define CY      96
#define PK_N    4                               // pockets
#define PK_X    20
#define PK_Y    133
#define PK_DX   30
#define SH_X    158                             // the sheet
#define SH_Y    64
#define SH_W    94
#define SH_H    105
#define FOOT_Y  174
#define VIEW_X  4                               // the table's view: the pictures over it are its size
#define VIEW_Y  59
#define VIEW_W  150
#define VIEW_H  71
#define ACT_X   4
#define ACT_W   96
#define PIECE   8                               // big cells 8..11 draw the large piece; 0..3 the pockets
#define C_HEAD  28                              // small cell: the scroll's icon

typedef struct { u8 worn, idx; } Target;        // worn: idx = EquipSlot, else bag Equip-tab index

static u16 sScroll = ITEM_NONE;
static Target sT[SLOT_COUNT + INV_CAP];
static u8 sCount, sSel;
#define SURE_SCROLL 1                           // UiSure: a destroy-chance scroll asked (QA)
static u16 sShown;                              // the piece on the table
#define PIECE_OFF 999
static u32 sStamp;                              // gInvStamp the list was built for
static s16 sDownX = -1;                         // a touch on the pockets, for the swipe

// the show: SHOW_T frames of unrolling and burning (a 10 % scroll takes HOLD_T, the button filling with it), then GLOW_T
#define HOLD_PCT 10
#define SHOW_T  26
#define HOLD_T  48
#define UNROLL  8
#define GLOW_T  40
static u8 *sFx;                                 // the show's pictures (ui/scroll_fx.bin), while the page is open; NULL = no show
static s8 sFxAt;                                // the one on the table
static u8 sShow, sShowT;                        // frames in, frames in all (0 = nothing waiting)
static u8 sGlow;                                // frames left of the light / the ash
static u8 sRes;                                 // the result on the sheet: 0 none, else 1 + ENH_*
static bool sResSlate;
static u16 sResItem;
static s32 sWas[4], sIs[4];                     // the scroll's stats on the piece, before and after
static s16 sLvWas, sLvIs;
static u16 sPal[12 * 16];                       // the backdrop's own colours (the light and the ash change them)
static bool sPalOn;

void UiEnhance_Open(u16 scroll)
{
    sScroll = scroll;
    Ui_PushPage(&gPageEnhance);
}

void UiEnhance_OpenOver(u16 scroll)             // over the scroll case: Back returns to it
{
    sScroll = scroll;
    Ui_PushPageOver(&gPageEnhance);
}

static u16 TItem(const Target *t) { return t->worn ? gPlayer.equip[t->idx] : gInv.slot[ITYPE_EQUIP][t->idx].item; }
static ItemEnh *TEnh(const Target *t) { return t->worn ? &gPlayer.equipEnh[t->idx] : &gInv.enh[t->idx]; }

static void Build(void)
{
    int n = 0;
    sStamp = gInvStamp;
    for (int s = 0; s < SLOT_COUNT; s++)
        if (gPlayer.equip[s] != ITEM_NONE && Enh_Fits(sScroll, gPlayer.equip[s]))
            sT[n++] = (Target){ 1, (u8)s };
    for (int i = 0; i < INV_CAP; i++)
        if (gInv.slot[ITYPE_EQUIP][i].item != ITEM_EMPTY && Enh_Fits(sScroll, gInv.slot[ITYPE_EQUIP][i].item))
            sT[n++] = (Target){ 0, (u8)i };
    sCount = (u8)n;
    if (sSel >= n)
        sSel = (u8)(n ? n - 1 : 0);
}

// why this scroll can't go on this piece now; NULL = it can
static const char *WhyNot(void)
{
    if (!Inv_Count(sScroll))
        return "No scrolls left";
    if (!sCount)
        return "No gear here fits it";
    const Target *t = &sT[sSel];
    const ItemEnh *e = TEnh(t);
    if (Enh_IsRestore(sScroll)) {
        if (!Enh_Failed(e))
            return "No failed slots";
    } else if (!Enh_SlotsLeft(TItem(t), e))
        return "No upgrade slots left";
    return Enh_HasRoom(sScroll, e) ? NULL : "It has four bonus stats";
}

// ------------------------------------------------------------------ pictures and plates (also the case's, ui_scrollcase.c)

// tools/scroll_art.py pack(): "SFX1", u16 count, u16, u32 offsets; a picture = w, h, then rows of runs (length << 4 | colour), 0 ends one
void ScrollFx_Draw(const u8 *f, int k, int x0, int y0)
{
    if (!f || memcmp(f, "SFX1", 4) || k < 0 || k >= (f[4] | f[5] << 8))
        return;
    const u8 *o = f + 8 + 4 * k, *p = f + (o[0] | o[1] << 8 | o[2] << 16 | (u32)o[3] << 24);
    int h = p[1];
    p += 2;
    for (int y = 0; y < h; y++, p++)
        for (int x = x0; *p; p++) {
            int n = *p >> 4;
            if (*p & 15)
                Text_FillRect(x, y0 + y, n, 1, *p & 15);
            x += n;
        }
}

void ScrollPlate(int x, int y, int w, const char *s, bool on, u8 col)      // a button: its brass is the backdrop's
{
    Text_FillRect(x, y, w, 15, TC_CLEAR);
    if (!on)
        Part_Dith(x + 1, y + 1, w - 2, 13, PC_DARK, 2);
    Text_DrawCentered(x + w / 2, y + 2, s, !on ? PC_FOLD : col ? col : TC_WHITE);
}

// ------------------------------------------------------------------ the light

static void Light(int pct)                      // the backdrop's colours: > 0 toward candle gold, < 0 toward dark
{
    if (!sPalOn)
        return;
    for (int b = 0; b < 12; b++)
        for (int i = 1; i < 16; i++) {
            u16 c = sPal[b * 16 + i];
            int r = c & 31, g = c >> 5 & 31, u = c >> 10 & 31;
            if (pct >= 0) {
                r += (31 - r) * pct / 100;
                g += (26 - g) * pct / 100 * (g < 26);
                u += (14 - u) * pct / 100 * (u < 14);
            } else {
                r += r * pct / 100;
                g += g * pct / 100;
                u += u * pct / 100;
            }
            BG_PALETTE_SUB[(b + 1) * 16 + i] = RGB15(r, g, u);
        }
}

// ------------------------------------------------------------------ drawing

static void DrawHead(void)
{
    char b[16];
    Text_FillRect(0, 40, 256, 19, TC_CLEAR);
    SubGfx_SetCell(C_HEAD, sScroll, 21, 41, false);
    bool tight = Text_Width(gItems[sScroll].name) > 168;    // (the longest names in the small letters, whole)
    Text_SetSmall(tight);
    Text_DrawEllipsis(41, tight ? 46 : 43, 172, gItems[sScroll].name, Part_Rarity(gItems[sScroll].rarity, false));
    Text_SetSmall(false);
    u32 n = Inv_Count(sScroll);
    snprintf(b, sizeof b, "x%lu", (unsigned long)n);
    Text_DrawRight(235, 43, b, n ? PC_FOLD : TC_RED);
    for (int k = 0; k < 2; k++) {
        int x = k ? 240 : 4;
        Focus_Add(x, 42, 12, 13);                                       // (the arrows are the backdrop's)
    }
}

static void Piece(int light)                    // large on the circle, in this light; PIECE_OFF = none
{
    SubGfx_Piece2x(PIECE, sShown, CX, CY, light, light != PIECE_OFF && sShown != ITEM_NONE);
}

static void ClearTable(void)
{
    if (sFxAt >= 0)
        Text_FillRect(VIEW_X, VIEW_Y, VIEW_W, VIEW_H, TC_CLEAR);
    sFxAt = -1;
}

static void Table(int k)                        // picture k over the table
{
    if (k == sFxAt || !sFx)
        return;
    Text_FillRect(VIEW_X, VIEW_Y, VIEW_W, VIEW_H, TC_CLEAR);
    ScrollFx_Draw(sFx, k, VIEW_X, VIEW_Y);
    sFxAt = (s8)k;
}

static void DrawPockets(void)
{
    int page = sSel / PK_N, pages = sCount ? (sCount + PK_N - 1) / PK_N : 1;
    Text_FillRect(2, PK_Y - 3, 152, 39, TC_CLEAR);
    for (int c = 0; c < PK_N; c++) {
        int i = page * PK_N + c, x = PK_X + c * PK_DX, y = PK_Y;
        if (i >= sCount) {
            SubGfx_HideCell((u8)c);
            continue;
        }
        u16 item = TItem(&sT[i]);
        SubGfx_SetCellBigEx((u8)c, item, x + 2, y + 2, 2, !Enh_IsRestore(sScroll) && !Enh_SlotsLeft(item, TEnh(&sT[i])));
        if (i == sSel) {
            Text_FillRect(x - 1, y - 1, 30, 2, TC_GOLD);
            Text_FillRect(x - 1, y + 27, 30, 2, TC_GOLD);
            Text_FillRect(x - 1, y - 1, 2, 30, TC_GOLD);
            Text_FillRect(x + 27, y - 1, 2, 30, TC_GOLD);
        }
        if (sT[i].worn)
            Part_SmallC(x + 14, y + 30, "Worn", PC_FOLD);
        Focus_Add(x, y, 28, 28);
    }
    for (int k = 0; k < 2 && pages > 1; k++) {
        int x = k ? 141 : 5;
        Text_DrawCentered(x + 6, PK_Y + 7, k ? ">" : "<", TC_GOLD);
        Focus_Add(x, PK_Y + 6, 12, 14);
    }
}

static void Boxes(int x, int y, const ItemEnh *e, u16 item)     // the upgrade slots: gold = succeeded, dark and cracked = failed, free
{
    static const u8 kCrack[8][2] = { { 1, 0 }, { 2, 1 }, { 2, 2 }, { 3, 3 }, { 4, 3 }, { 4, 4 }, { 5, 5 }, { 5, 6 } };
    int ok = e->ok, bad = Enh_Failed(e), n = ok + bad + Enh_SlotsLeft(item, e), d = n > 7 ? 8 : 11, q = d - 2;
    for (int k = 0; k < n && k < 10; k++, x += d) {
        bool f = k >= ok && k < ok + bad;
        Text_FillRect(x, y, q, q, k < ok + bad ? PC_INK : TC_MUTED);
        Text_FillRect(x + 1, y + 1, q - 2, q - 2, k < ok ? TC_GOLD : f ? TC_MUTED : PC_PAPER);
        for (int j = 0; f && j < 8; j++)
            if (kCrack[j][1] < q - 2)
                Text_FillRect(x + 1 + kCrack[j][0], y + 1 + kCrack[j][1], 1, 1, PC_INK);
        if (k < ok)
            Text_FillRect(x + 1, y + 1, q - 2, 1, TC_WHITE);
    }
}

static void ModText(char *b, int n, const StatMod *m)
{
    snprintf(b, n, "%+d%s %s", m->value, Stat_IsPct(m->stat) ? "%" : "", gStatLabel[m->stat]);
}

static void DrawResult(const ScrollDef *sc)
{
    char b[32];
    static const char *const kSay[3] = { "Success", "Failed", "Destroyed" };
    bool ok = sRes == 1 + ENH_OK;
    Text_DrawCentered(SH_X + SH_W / 2, SH_Y + 52, ok && sResSlate ? "Slot restored" : kSay[sRes - 1], ok ? TC_GREEN : PC_WAX);
    if (sRes == 1 + ENH_DESTROYED || sResSlate)
        return;
    for (int i = 0; i < sc->modCount && i < 3; i++) {
        int y = SH_Y + 64 + i * 10;
        const char *pc = Stat_IsPct(sc->mods[i].stat) ? "%" : "";
        Text_Draw(SH_X + 5, y, gStatLabel[sc->mods[i].stat], TC_MUTED);
        if (sIs[i] != sWas[i]) {
            snprintf(b, sizeof b, "%ld%s", (long)sIs[i], pc);
            Text_DrawRight(SH_X + SH_W - 5, y, b, TC_GREEN);
            int w = Text_Width(b);
            snprintf(b, sizeof b, "%ld > ", (long)sWas[i]);
            Text_DrawRight(SH_X + SH_W - 5 - w, y, b, TC_MUTED);
        } else {
            snprintf(b, sizeof b, "%ld%s", (long)sIs[i], pc);
            Text_DrawRight(SH_X + SH_W - 5, y, b, PC_INK);
        }
    }
    if (sLvIs) {
        Part_Small(SH_X + 5, SH_Y + 97, "Item level", TC_MUTED);
        snprintf(b, sizeof b, sLvIs != sLvWas ? "%d > %d" : "%d", sLvIs != sLvWas ? sLvWas : sLvIs, sLvIs);
        Part_SmallR(SH_X + SH_W - 5, SH_Y + 97, b, sLvIs != sLvWas ? TC_GREEN : TC_MUTED);
    }
}

static void DrawSheet(void)
{
    char b[40];
    const ScrollDef *sc = gItems[sScroll].use->scroll;
    Text_FillRect(SH_X - 2, SH_Y - 2, SH_W + 4, SH_H + 4, TC_CLEAR);
    Text_SetFlat(true);
    const char *why = WhyNot();
    if (sCount || sRes == 1 + ENH_DESTROYED) {
        bool gone = sRes == 1 + ENH_DESTROYED;
        u16 item = gone ? sResItem : TItem(&sT[sSel]);
        const ItemEnh *e = gone ? NULL : TEnh(&sT[sSel]);
        Text_DrawWrappedN(SH_X + 5, SH_Y + 6, SH_W - 9, gItems[item].name, Part_Rarity(gItems[item].rarity, true), 2);
        if (!gone) {
            snprintf(b, sizeof b, "Slots left %d of %u", Enh_SlotsLeft(item, e), gItems[item].upgrades);
            Part_Small(SH_X + 5, SH_Y + 32, b, TC_MUTED);
            Boxes(SH_X + 5, SH_Y + 41, e, item);
        }
    }
    if (sRes)
        DrawResult(sc);
    else if (why && !sCount)
        Text_DrawWrappedN(SH_X + 5, SH_Y + 8, SH_W - 9, why, PC_WAX, 3);
    else {
        if (why)
            Text_DrawWrappedN(SH_X + 5, SH_Y + 53, SH_W - 9, why, PC_WAX, 2);
        else {
            int ch = Enh_Chance(sScroll);
            Part_Small(SH_X + 5, SH_Y + 57, "Chance", TC_MUTED);
            if (ch > sc->success) {                     // scroll_bonus
                snprintf(b, sizeof b, "(+%d)", ch - sc->success);
                Part_Small(SH_X + 5, SH_Y + 65, b, TC_GREEN);
            }
            snprintf(b, sizeof b, "%d%%", ch);
            Part_Big(SH_X + SH_W - 5 - Part_BigW(b) / 2, SH_Y + 54, b, PC_INK);
        }
        if (Enh_IsRestore(sScroll))
            Text_DrawWrappedN(SH_X + 5, SH_Y + 76, SH_W - 9, "Restores 1 failed slot", PC_INK, 2);
        for (int i = 0; i < sc->modCount && i < 3; i++) {
            ModText(b, sizeof b, &sc->mods[i]);
            Text_Draw(SH_X + 5, SH_Y + 74 + i * 10, b, why ? TC_MUTED : PC_INK);
        }
    }
    Text_SetFlat(false);
}

static void DrawFoot(void)
{
    char b[24];
    bool can = !WhyNot(), sure = can && UiSure_On(SURE_SCROLL);
    Text_FillRect(0, FOOT_Y - 1, 256, 19, TC_CLEAR);
    ScrollPlate(ACT_X, FOOT_Y, ACT_W, sure ? "Sure?" : "Use scroll", can && !sShowT, sure ? TC_GOLD : 0);
    if (gItems[sScroll].use->scroll->destroy) {
        snprintf(b, sizeof b, "Destroys %u%%", gItems[sScroll].use->scroll->destroy);
        Part_SmallC(148, FOOT_Y + 5, b, TC_RED);
    }
    ScrollPlate(UI_BACKP_X, FOOT_Y, UI_BACKP_W, "Back", true, 0);
    Focus_Add(ACT_X, FOOT_Y, ACT_W, 15);
    Focus_Add(UI_BACKP_X, FOOT_Y, UI_BACKP_W, 15);
}

static void Draw(void)
{
    Build();
    sShown = sCount ? TItem(&sT[sSel]) : ITEM_NONE;
    Focus_Begin();
    Text_FillRect(0, 59, 256, 133, TC_CLEAR);
    DrawHead();
    ClearTable();
    Piece(sRes == 1 + ENH_DESTROYED ? PIECE_OFF : 0);
    DrawPockets();
    DrawSheet();
    DrawFoot();
    Focus_Draw();
}

// ------------------------------------------------------------------ the show

// the pictures in ui/scroll_fx.bin (tools/scroll_art.py frames()): it unrolls, burns from the left while the runes rise one
// after another; then the light, or the ash
#define FX_OPEN 0
#define FX_BURN 6
#define FX_WIN  20
#define FX_FAIL 34
#define FX_N    14

static void GlowOff(void)
{
    sGlow = 0;
    Light(0);
    ClearTable();
    if (sRes != 1 + ENH_DESTROYED)
        Piece(0);
}

static void Reveal(void)                        // the result: sheet, sound, light, the effect over the hero
{
    int r = sRes - 1;
    sShow = sShowT = 0;
    Feat_Add(r == ENH_OK ? FEAT_SCROLL_OK : FEAT_SCROLL_FAIL, 1);
    Daily_On(DAILY_GEAR);
    if (r == ENH_DESTROYED) {
        char b[64];
        snprintf(b, sizeof b, "%s was destroyed!", gItems[sResItem].name);
        Ui_Toast(b, TC_RED);
    }
    Player_RecalcStats();
    gInvStamp++;
    Sfx_Play(r == ENH_OK ? SND_QUEST_DONE : r == ENH_DESTROYED ? SND_DEATH : SND_MENU_CLOSE);
    if (r == ENH_DESTROYED)
        Feel_Shake(3, 20);
    EnchFx_Play(r == ENH_OK);
    Save_RequestSoon();
}

static void ShowStep(void)
{
    int burn = sShowT - UNROLL, f = ++sShow;
    Table(f <= UNROLL ? FX_OPEN + (f - 1) * (FX_BURN - FX_OPEN) / UNROLL : FX_BURN + (f - UNROLL - 1) * FX_N / burn);
    if (sShowT == HOLD_T && f % 18 == 1)
        Sfx_Play(SND_CURSOR);
}

static void EndShow(void)
{
    Reveal();
    sGlow = sFx ? GLOW_T : 0;
    Draw();
}

static void GlowStep(void)
{
    int t = GLOW_T - sGlow;
    bool ok = sRes == 1 + ENH_OK;
    if (--sGlow == 0) {
        GlowOff();
        return;
    }
    Light(ok ? 34 * sGlow / GLOW_T : -(t < 6 ? 5 * t : 32 * sGlow / GLOW_T));
    Table((ok ? FX_WIN : FX_FAIL) + (t < GLOW_T ? t : GLOW_T - 1) * FX_N / GLOW_T);
    if (ok)
        Piece(90 * sGlow / GLOW_T);
    else if (sRes == 1 + ENH_FAIL)
        Piece(-(t < 8 ? 7 * t : 52 * sGlow / GLOW_T));
}

static void Act(void)
{
    if (WhyNot()) {
        Sfx_Play(SND_MENU_CLOSE);
        sRes = 0;
        Draw();
        return;
    }
    Target t = sT[sSel];
    u16 item = TItem(&t);
    ItemEnh *e = TEnh(&t);
    const ScrollDef *sc = gItems[sScroll].use->scroll;
    if (sc->destroy && !UiSure_Tap(SURE_SCROLL)) {      // ask first: this scroll can break the item
        sRes = 0;
        Draw();
        return;
    }
    for (int i = 0; i < sc->modCount && i < 4; i++)
        sWas[i] = Enh_ItemStat(item, e, sc->mods[i].stat);
    sLvWas = (s16)Gear_Level(item, e);
    sResSlate = Enh_IsRestore(sScroll);
    sResItem = item;
    Inv_Take(sScroll, 1);
    int r = Enh_Roll(sScroll, item, e);
    if (r != ENH_DESTROYED) {
        for (int i = 0; i < sc->modCount && i < 4; i++)
            sIs[i] = Enh_ItemStat(item, e, sc->mods[i].stat);
        sLvIs = (s16)Gear_Level(item, e);
    }
    if (r == ENH_DESTROYED) {
        if (t.worn) Player_TakeOff(t.idx, false);
        else Inv_RemoveAt(ITYPE_EQUIP, t.idx, 1);
    }
    Save_Write();                               // at once, before it shows: a failed scroll can't be undone by switching off
    sRes = (u8)(1 + r);
    sShow = 0;
    sShowT = sc->success <= HOLD_PCT ? HOLD_T : SHOW_T;
    UiSure_Clear();
    if (!sFx) {                                 // (no memory for the pictures: the result at once)
        EndShow();
        return;
    }
    DrawHead();
    DrawFoot();
    ShowStep();
}

// ------------------------------------------------------------------ page

static void Step(int d)                         // the bag's next scroll, in the case's order
{
    u16 best = ITEM_NONE, end = ITEM_NONE;
    for (int i = 0; i < gInv.capacity[ITYPE_USE]; i++) {
        u16 it = gInv.slot[ITYPE_USE][i].item;
        if (it == ITEM_EMPTY || !Scroll_Is(it) || it == sScroll)
            continue;
        int c = Scroll_Cmp(it, sScroll) * d;
        if (c > 0 && (best == ITEM_NONE || Scroll_Cmp(it, best) * d < 0))
            best = it;
        if (end == ITEM_NONE || Scroll_Cmp(it, end) * d < 0)
            end = it;                           // (past the last: round to the first)
    }
    if (best == ITEM_NONE)
        best = end;
    if (best == ITEM_NONE)
        return;
    Target was = sCount ? sT[sSel] : (Target){ 0, 0xFF };
    sScroll = best;
    sRes = 0;
    UiSure_Clear();
    sSel = 0;
    Build();
    for (int i = 0; i < sCount; i++)            // the same piece stays on the table where it fits
        if (sT[i].worn == was.worn && sT[i].idx == was.idx)
            sSel = (u8)i;
    Sfx_Play(SND_CURSOR);
    Draw();
}

static void Pick(int i)
{
    if (i < 0 || i >= sCount)
        return;
    if (i != sSel)
        Sfx_Play(SND_CURSOR);
    sSel = (u8)i;
    sRes = 0;
    UiSure_Clear();
    Draw();
}

static void PagePk(int d)
{
    int pages = (sCount + PK_N - 1) / PK_N;
    if (pages > 1)
        Pick((sSel / PK_N + pages + d) % pages * PK_N);
}

static void Open(void)
{
    UiSure_Clear();
    Ui_PagePanel();
    sPalOn = Ui_Backdrop("scroll_desk");
    if (sPalOn)
        for (int i = 0; i < 12 * 16; i++)
            sPal[i] = BG_PALETTE_SUB[16 + i];
    Text_SetPostLook();
    SubGfx_Acquire();
    SubGfx_UseBig();
    Focus_Reset();
    sSel = sRes = sShow = sShowT = sGlow = 0;
    sDownX = -1;
    sFx = Asset_Load("ui/scroll_fx.bin", NULL);
    sFxAt = -1;
    Draw();
}

static void Close(void)
{
    if (sShowT)                                 // left while it burned: it still counts, and shows over the hero
        Reveal();
    if (sGlow)
        GlowOff();
    sRes = 0;
    Piece(PIECE_OFF);
    ClearTable();
    free(sFx);
    sFx = NULL;
    for (int c = 0; c < PK_N; c++)
        SubGfx_HideCell((u8)c);
    SubGfx_HideCell(C_HEAD);
    Text_SetShop(false);
    SubGfx_Release();
}

static void Resync(void)                        // the bag changed under the page (auto-hunt loot): the same piece again
{
    bool had = sCount > 0;
    Target was = sT[sSel];
    Build();
    int at = -1;
    for (int i = 0; had && i < sCount; i++)
        if (sT[i].worn == was.worn && sT[i].idx == was.idx && TItem(&sT[i]) == sShown)
            at = i;
    if (at >= 0)
        sSel = (u8)at;
    else {
        UiSure_Clear();
        sRes = 0;
    }
    Draw();
}

static void Update(const UiTouch *in)
{
    UiTouch press = *in;
    const UiTouch *t = &press;
    if (sShowT) {                               // the scroll burns: a tap (or A) ends it
        if (t->down || (gUiNav & (KEY_A | KEY_B)) || sShow >= sShowT)
            EndShow();
        else
            ShowStep();
        return;
    }
    if (sGlow)
        GlowStep();                             // (the page listens on: the next scroll can go at once)
    if (sStamp != gInvStamp && !t->held)
        Resync();
    switch (Focus_Nav(gUiNav, &press)) {
    case FOCUS_MOVED: Draw(); return;
    }
    if (UiSure_Lapsed())
        Draw();
    if (sDownX >= 0) {                          // on the pockets: a swipe turns their page, a tap picks
        if (t->held) {
            int d = t->x - sDownX;
            if (d > 24 || d < -24) {
                sDownX = -1;
                PagePk(d < 0 ? 1 : -1);
            }
            return;
        }
        int c = (sDownX - PK_X + 1) / PK_DX;
        sDownX = -1;
        if (c >= 0 && c < PK_N)
            Pick(sSel / PK_N * PK_N + c);
        return;
    }
    if (!t->down)
        return;
    if (Ui_In(t->x, t->y, 0, 40, 18, 19)) { Step(-1); return; }
    if (Ui_In(t->x, t->y, 238, 40, 18, 19)) { Step(1); return; }
    if (Ui_In(t->x, t->y, UI_BACKP_X, FOOT_Y - 3, UI_BACKP_W, 21)) { Ui_Back(); return; }
    if (Ui_In(t->x, t->y, ACT_X, FOOT_Y - 3, ACT_W, 21)) {
        if (sGlow)
            GlowOff();
        Act();
        return;
    }
    if (sCount > PK_N && Ui_In(t->x, t->y, 2, PK_Y - 2, 17, 32)) { PagePk(-1); return; }
    if (sCount > PK_N && Ui_In(t->x, t->y, 140, PK_Y - 2, 16, 32)) { PagePk(1); return; }
    if (Ui_In(t->x, t->y, PK_X - 1, PK_Y - 3, PK_N * PK_DX, 38)) {
        if (press.x != in->x || !in->down)      // the D-pad's A
            Pick(sSel / PK_N * PK_N + (t->x - PK_X + 1) / PK_DX);
        else
            sDownX = (s16)t->x;
        return;
    }
    if (UiTip_Tap(t, sScroll, 19, 40, 190, 19, 44))                     // the scroll, the piece: their tooltips
        return;
    if (sCount && Ui_In(t->x, t->y, VIEW_X, VIEW_Y, VIEW_W, VIEW_H)) {
        if (sGlow)                              // a tap meant to skip the show, a moment late: no tooltip over the result
            return;
        UiTip_ShowEnh(sShown, TEnh(&sT[sSel]), CX - 20, CY - 20, 40, 44, -1, 0);
        return;
    }
    if (UiSure_Any()) {
        UiSure_Clear();                         // tapped elsewhere: cancel the "Sure?"
        Draw();
    }
}

const UiPageDef gPageEnhance = { Open, Update, Close };
