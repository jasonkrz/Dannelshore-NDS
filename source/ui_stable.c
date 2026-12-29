// Mount Store:
// MapleStory's Mount Store cart in each town that sells a mount (mounts.json "town").
// A stable (tools/stable_art.py): the mount stands on the straw at twice its size and breathes; the
// board beside it says how fast and tough it is, then the standing it needs and yours and its price, or that it's yours.
// Two tabs: the town's own ("For sale"), and every mount you own ("Yours"), leafed through: the next one trots in. The
// Journal's Factions card and the Hero page ride them too.
#include <stdio.h>

#include "level.h"
#include "mount.h"
#include "npc.h"
#include "player.h"
#include "rep.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define STAND_X  74                     // where the mount stands: its middle, its feet
#define STAND_Y  176
#define STAGE_W  126
#define STAGE_H  114
#define ENTER_X  214                    // it comes from behind the board
#define GONE_X   (-66)
#define TROT     3                      // px a frame

#define BRD_X    158
#define BRD_Y    64
#define BRD_W    92
#define BRD_H    103
#define BRD_CX   (BRD_X + BRD_W / 2)
#define BAR_Y    173
#define ACT_X    142
#define ACT_W    50

enum { T_SALE, T_YOURS };
enum { W_STAND, W_IN, W_LAP };          // the mount: standing, trotting in, off to the left first and in again (Ride)
static u8 sTab, sAt, sWalk;
static s16 sX;
static u16 sTick;
static int sShown = -1;                 // the mount on the stage

static int Town(void) { return Rep_Here(); }
static int Sold(void) { int t = Town(); return t >= 0 ? Mount_ForTown(t) : -1; }

static int Owned(u8 *out)
{
    int n = 0;
    for (int m = 0; m < MOUNT_COUNT; m++)
        if (Mount_Owned(m))
            out[n++] = (u8)m;
    return n;
}

static int Current(int *n)              // the mount this tab shows, -1 = none; *n = how many you own
{
    u8 own[MOUNT_COUNT];
    int k = Owned(own);
    if (n)
        *n = k;
    if (sTab == T_SALE)
        return Sold();
    if (sAt >= k)
        sAt = 0;
    return k ? own[sAt] : -1;
}

static void Bar(int y, const char *name, int v, int max, const char *fmt)
{
    char b[16];
    Text_FillRect(BRD_X + 3, y, BRD_W - 6, 8, PC_PAPER);                // (no fibres between the words)
    Part_Small(BRD_X + 4, y, name, TC_MUTED);
    Text_FillRect(BRD_X + 30, y + 1, 36, 5, PC_FOLD);
    Text_FillRect(BRD_X + 30, y + 1, max ? 36 * v / max : 0, 5, TC_GREEN);
    snprintf(b, sizeof b, fmt, v);
    Part_SmallR(BRD_X + BRD_W - 4, y, b, PC_INK);
}

static const char *WhyNot(int m)        // what stands in the way of buying it, NULL = nothing
{
    int t = Town();
    return t < 0 || Rep_Tier(t) < gMounts[m].tier ? "standing" : gPlayer.meso < gMounts[m].price ? "Not enough meso" : NULL;
}

static void DrawBoard(int m)
{
    char b[48], n[16];
    const MountDef *d = &gMounts[m];
    Text_FillRect(BRD_X + 8, 60, 1, 4, PC_PAPER);                       // its two cords
    Text_FillRect(BRD_X + BRD_W - 9, 60, 1, 4, PC_PAPER);
    Part_Paper(BRD_X, BRD_Y, BRD_W, BRD_H);
    Text_SetFlat(true);
    bool small = Text_Width(d->name) > BRD_W - 6;
    Text_SetSmall(small);
    Text_DrawCentered(BRD_CX, BRD_Y + (small ? 5 : 2), d->name, PC_INK);
    Text_SetSmall(false);
    Text_FillRect(BRD_X + 4, BRD_Y + 15, BRD_W - 8, 1, PC_FOLD);
    int sp = 1, gd = 1, hp = 1;                                         // the bars: full = the best there is
    for (int i = 0; i < MOUNT_COUNT; i++) {
        if (gMounts[i].speed > sp) sp = gMounts[i].speed;
        if (gMounts[i].guard > gd) gd = gMounts[i].guard;
        if (gMounts[i].hpPct > hp) hp = gMounts[i].hpPct;
    }
    Bar(BRD_Y + 19, "Speed", d->speed, sp, "+%d%%");
    Bar(BRD_Y + 30, "Guard", d->guard, gd, "%d%%");
    Bar(BRD_Y + 41, "HP", d->hpPct, hp, "%d%%");
    Text_FillRect(BRD_X + 4, BRD_Y + 52, BRD_W - 8, 1, PC_FOLD);
    if (Mount_Owned(m)) {
        Text_DrawCentered(BRD_CX, BRD_Y + 58, "Yours", PC_INK);
        u16 heal = Mount_Active() == m ? Mount_CooldownSecs() : 0;
        if (Mount_Active() == m)
            Text_DrawCentered(BRD_CX, BRD_Y + 73, "Riding", TC_GREEN);
        if (heal) {
            snprintf(b, sizeof b, "Healing: %us", heal);
            Part_SmallC(BRD_CX, BRD_Y + 89, b, TC_MUTED);
        }
    } else {
        int t = Town();
        u8 tier = Rep_Tier(t);
        bool ok = tier >= d->tier, meso = gPlayer.meso >= d->price;
        snprintf(b, sizeof b, "Needs %s", Rep_TierName(d->tier));
        Part_Small(BRD_X + 4, BRD_Y + 55, b, ok ? TC_GREEN : PC_WAX);
        snprintf(b, sizeof b, "You: %s", Rep_StandingName(t));
        Part_Small(BRD_X + 4, BRD_Y + 64, b, TC_MUTED);
        s32 have = Rep_Points(t), need = (s32)Rep_TierAt(d->tier);
        int w = ok || need <= 0 ? BRD_W - 8 : have <= 0 ? 0 : (int)((s64)(BRD_W - 8) * have / need);
        Text_FillRect(BRD_X + 4, BRD_Y + 73, BRD_W - 8, 4, PC_FOLD);
        Text_FillRect(BRD_X + 4, BRD_Y + 73, w, 4, ok ? TC_GREEN : PC_BRASS);
        Ui_FormatThousands(n, sizeof n, d->price);
        snprintf(b, sizeof b, "%s meso", n);
        Text_DrawCentered(BRD_CX, BRD_Y + 79, b, meso ? PC_INK : PC_WAX);
        if (!meso)
            Part_SmallC(BRD_CX, BRD_Y + 93, "Not enough meso", PC_WAX);
    }
    Text_SetFlat(false);
}

static void Draw(void)
{
    char b[32];
    int n, m = Current(&n);
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Focus_Begin();
    int x = 4;
    if (Sold() >= 0) {
        Part_Plate(x, 42, 60, 14, sTab == T_SALE ? PC_PAPER : PC_WOOD, sTab == T_SALE ? TC_GOLD : PC_BRASS);
        Text_SetFlat(sTab == T_SALE);
        Text_DrawCentered(x + 30, 43, "For sale", sTab == T_SALE ? PC_INK : PC_FOLD);
        Focus_Add(x, 42, 60, 14);
        x += 62;
    }
    snprintf(b, sizeof b, "Yours %d", n);
    Part_Plate(x, 42, 60, 14, sTab == T_YOURS ? PC_PAPER : PC_WOOD, sTab == T_YOURS ? TC_GOLD : PC_BRASS);
    Text_SetFlat(sTab == T_YOURS);
    Text_DrawCentered(x + 30, 43, b, sTab == T_YOURS ? PC_INK : PC_FOLD);
    Text_SetFlat(false);
    Focus_Add(x, 42, 60, 14);
    if (sTab == T_YOURS && n > 1) {
        snprintf(b, sizeof b, "%d/%d", sAt + 1, n);
        for (int k = 0; k < 2; k++) {
            int px = k ? 238 : 190;
            Part_Plate(px, 42, 14, 14, PC_WOOD, TC_GOLD);
            Text_DrawCentered(px + 7, 43, k ? ">" : "<", TC_WHITE);
            Focus_Add(px, 42, 14, 14);
        }
        Text_DrawCentered(221, 43, b, PC_PAPER);
    }
    if (m >= 0) {
        DrawBoard(m);
        bool own = Mount_Owned(m), on = own || !WhyNot(m);
        Part_Button(ACT_X, BAR_Y, ACT_W, own ? (Mount_Active() == m ? "Walk" : "Ride") : "Buy", on, on ? TC_GREEN : 0);
        Focus_Add(ACT_X, BAR_Y, ACT_W, 15);
    } else {
        Part_Paper(BRD_X, BRD_Y, BRD_W, 30);
        Text_SetFlat(true);
        Text_DrawCentered(BRD_CX, BRD_Y + 9, "None yet", TC_MUTED);
        Text_SetFlat(false);
    }
    Part_Button(UI_BACKP_X, BAR_Y, UI_BACKP_W, "Back", true, TC_RED);
    Focus_Add(UI_BACKP_X, BAR_Y, UI_BACKP_W, 15);
    Focus_Draw();
}

static void Stage(void)                                 // the mount, a frame on
{
    int m = Current(NULL);
    if (m != sShown) {
        sShown = m;
        if (m < 0 || !SubGfx_StageSet(gMobFiles[gMounts[m].species], STAGE_W, STAGE_H))
            SubGfx_StageHide();
    }
    if (m < 0)
        return;
    sTick++;
    if (sWalk == W_LAP) {
        sX -= TROT;
        if (sX <= GONE_X) {
            sX = ENTER_X;
            sWalk = W_IN;
        }
    } else if (sWalk == W_IN) {
        sX -= TROT;
        if (sX <= STAND_X) {
            sX = STAND_X;
            sWalk = W_STAND;
            sTick = 0;
        }
    }
    SubGfx_StageDraw(sWalk == W_STAND ? ANIM_STAND : ANIM_MOVE, sTick / (sWalk == W_STAND ? 11 : 6), sX, STAND_Y);
}

static void Enter(void)                                 // another one: it trots in
{
    sWalk = W_IN;
    sX = ENTER_X;
    sTick = 0;
}

static void Act(void)
{
    char b[56];
    int t = Town(), m = Current(NULL);
    if (m < 0)
        return;
    if (Mount_Owned(m)) {
        bool on = Mount_Active() == m;
        Mount_Ride(on ? -1 : m);
        Sfx_Play(SND_CURSOR);
        if (!on && Mount_Active() == m)
            sWalk = W_LAP;
    } else if (Mount_Buy(m)) {
        snprintf(b, sizeof b, "%s is yours", gMounts[m].name);
        Ui_ToastNow(b, TC_GREEN);
        Sfx_Play(SND_MESO);
        Ui_HeaderDirty();
        Save_RequestSoon();
        sWalk = W_LAP;
    } else {
        if (t >= 0 && Rep_Tier(t) < gMounts[m].tier)
            snprintf(b, sizeof b, "Needs %s with %s", Rep_TierName(gMounts[m].tier), gRepTowns[t].name);
        else
            snprintf(b, sizeof b, "Not enough meso");
        Ui_ToastNow(b, TC_RED);
        Sfx_Play(SND_MENU_CLOSE);
    }
}

static void SetTab(int k)
{
    if (sTab == k)
        return;
    sTab = (u8)k;
    int m = Mount_Active(), n;
    u8 own[MOUNT_COUNT];
    n = Owned(own);
    for (int i = 0; i < n; i++)                         // yours: on the one you ride
        if (own[i] == m)
            sAt = (u8)i;
    Sfx_Play(SND_CURSOR);
    if (Current(NULL) != sShown)
        Enter();
}

static void Leaf(int by)
{
    int n;
    Current(&n);
    if (sTab != T_YOURS || n < 2)
        return;
    sAt = (u8)((sAt + n + by) % n);
    Sfx_Play(SND_CURSOR);
    Enter();
}

static void Open(void)
{
    SubGfx_Acquire();
    Ui_PagePanel();
    Part_Swap();
    Ui_Backdrop("stable_yard");
    Text_SetPostLook();
    Focus_Reset();
    sTab = Sold() >= 0 ? T_SALE : T_YOURS;
    sAt = 0;
    sShown = -1;
    sWalk = W_STAND;
    sX = STAND_X;
    sTick = 0;
    Stage();
    Draw();
}

static void Close(void)
{
    SubGfx_StageEnd();
    Text_SetShop(false);
    SubGfx_Release();
    Npc_EndTalk();                                      // the talk that opened this page is over
}

static void Update(const UiTouch *t)
{
    static s16 downX = -1;                              // a swipe over the stable leafs
    UiTouch press = *t;
    int f = gUiNav ? Focus_Nav(gUiNav, &press) : FOCUS_NONE;
    if (f == FOCUS_MOVED) {
        Draw();
        Stage();
        return;
    }
    if (f == FOCUS_PRESS)
        t = &press;
    Stage();
    static u16 heal;                                    // a healing mount's seconds run down
    if (Mount_CooldownSecs() != heal) {
        heal = Mount_CooldownSecs();
        Draw();
    }
    if (downX >= 0 && !t->held && !t->down) {
        int d = t->x - downX;
        downX = -1;
        if (d > 24 || d < -24) {
            Leaf(d > 0 ? -1 : 1);
            Draw();
        }
        return;
    }
    if (!t->down)
        return;
    if (f != FOCUS_PRESS && t->x < BRD_X && t->y > 60 && t->y < BAR_Y - 4) {
        downX = t->x;
        return;
    }
    if (Ui_In(t->x, t->y, UI_BACKP_X, BAR_Y - 2, UI_BACKP_W, 20)) {
        Ui_Back();
        return;
    }
    if (t->y < 60) {
        bool sale = Sold() >= 0;
        if (t->x >= 186 && sTab == T_YOURS)
            Leaf(t->x < 221 ? -1 : 1);
        else if (sale && t->x < 65)
            SetTab(T_SALE);
        else if (t->x < (sale ? 128 : 66))
            SetTab(T_YOURS);
        else
            return;
    } else if (Ui_In(t->x, t->y, ACT_X, BAR_Y - 2, ACT_W, 20))
        Act();
    else
        return;
    Draw();
}

const UiPageDef gPageStable = { Open, Update, Close, NULL, false, true };
