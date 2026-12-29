// The ending's window (ui_ending.h). The pictures: tools/ending_art_2026_12_27.py -> nitrofs ending/<key>_{top,book,card}.bin (256 RGB15
// colours, 256 x 192 pixels). It runs as the films do: the game saved, the map out of memory, both screens its own, then the map back.
#include "ui_ending.h"
#include "asset.h"
#include "achieve.h"
#include "autohunt.h"
#include "death.h"
#include "demo.h"
#include "dungeon.h"
#include "film.h"
#include "level.h"
#include "log.h"
#include "music.h"
#include "npc.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "scene.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_sub.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "world.h"
#include "gen/assets.h"
#include "soundbank.h"
#include <stdio.h>
#include <string.h>

enum { E_NONE = -1, E_HERO, E_CROWN, E_OLD };
static const char *const kKey[] = { "hero", "crown", "old" };
#define BOOK_PAL 16                     // the book's colours: banks 1-12; the rest is the bottom screen's own
#define BOOK_COLS 192
#define PX_L 119                        // the right page's words (= the tool's L, R)
#define PX_R 236
#define BTN_X 195
#define BTN_Y 168
#define BTN_W 58
#define BTN_H 23

static bool sAsked;
static int sKind;

static int Kind(void)
{
    return Quest_Flag(QFLAG_SEED_BURIED) ? E_CROWN : Quest_Flag(QFLAG_LAND_DYING) ? E_OLD : Quest_Flag(QFLAG_WAR_OVER) ? E_HERO : E_NONE;
}

bool Ending_Reached(void) { return Kind() != E_NONE; }
void Ending_Request(void) { sAsked = true; }

// ---- the pictures, straight into video memory (4 KB of heap)
typedef struct { u16 pal[256]; vu16 *to; } Pic;

static void Piece(void *ctx, const u8 *p, u32 n, u32 at)
{
    Pic *c = ctx;
    if (at < 512) {                                     // (the first piece: its colours)
        memcpy((u8 *)c->pal + at, p, n);
        return;
    }
    vu16 *d = c->to + (at - 512) / 2;
    for (u32 i = 0; i + 1 < n; i += 2)
        *d++ = (u16)(p[i] | p[i + 1] << 8);
}

static bool Show(const char *what, Pic *c, vu16 *to)
{
    char path[32];
    snprintf(path, sizeof path, "ending/%s_%s.bin", kKey[sKind], what);
    memset(c->pal, 0, sizeof c->pal);
    c->to = to;
    return Asset_LzStream(path, Piece, c);
}

static void Frame(void)
{
    swiWaitForVBlank();
    Ui_Vblank();
    bgUpdate();
    Music_Tick();
    scanKeys();
}

static void Fade(int screens, int from, int to, int frames)
{
    for (int f = 1; f <= frames; f++) {
        setBrightness(screens, from + (to - from) * f / frames);
        Frame();
    }
}

// ---- the page
static void Row(int *y, const char *s)
{
    Text_FillRect(PX_L, *y + 4, 7, 5, PC_WAX);
    Text_FillRect(PX_L + 1, *y + 3, 5, 7, PC_WAX);
    Text_Draw(PX_L + 10, *y, s, PC_INK);
    *y += 11;
}

static void Number(int i, const char *name, const char *v)
{
    int y = 88 + i * 10, x = Text_Draw(PX_L, y, name, TC_MUTED) + 3, w = Text_Width(v);
    for (; x < PX_R - w - 2; x += 3)
        Text_FillRect(x, y + 6, 1, 1, TC_MUTED);
    Text_DrawRight(PX_R, y, v, PC_INK);
}

static void Thousands(char *b, u32 size, u32 n)
{
    if (n >= 1000000)
        snprintf(b, size, "%lu,%03lu,%03lu", (unsigned long)(n / 1000000), (unsigned long)(n / 1000 % 1000), (unsigned long)(n % 1000));
    else if (n >= 1000)
        snprintf(b, size, "%lu,%03lu", (unsigned long)(n / 1000), (unsigned long)(n % 1000));
    else
        snprintf(b, size, "%lu", (unsigned long)n);
}

static void Write(void)
{
    char b[24];
    int y = 26;
    Text_SetFlat(true);
    if (Quest_Flag(QFLAG_FERGUS_BETRAYED))
        Row(&y, "Betrayed Fergus");
    else if (Quest_Flag(QFLAG_FERGUS_WARNED))
        Row(&y, "Warned Fergus");
    if (Quest_Flag(QFLAG_LEG_DRAGON_SPARED))
        Row(&y, "Spared the dragon");
    else if (Quest_Flag(QFLAG_LEG_HEART_CROWN) || Quest_Flag(QFLAG_LEG_HEART_GUILD))
        Row(&y, "Killed the dragon");
    Row(&y, sKind == E_CROWN ? "Obeyed the King" : sKind == E_OLD ? "Listened to Leira" : "Burned the letter");
    Row(&y, Quest_Flag(QFLAG_COUNCIL_FELL) ? "Killed the council" : sKind == E_OLD ? "Beat King August" :
        Quest_Flag(QFLAG_STOOD_ALONE) ? "Stood alone" : "Stood with Ankh");
    Row(&y, sKind == E_CROWN ? "Moander spared you" : "Killed the avatar");

    snprintf(b, sizeof b, "%u", gPlayer.level);
    Number(0, "Level", b);
    u32 s = Save_PlaySeconds(), n = 0;
    snprintf(b, sizeof b, "%lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60));
    Number(1, "Time", b);
    for (int q = 0; q < QUEST_COUNT; q++)
        n += gQuest.state[q] == QS_DONE;
    Thousands(b, sizeof b, n);
    Number(2, "Quests", b);
    Thousands(b, sizeof b, gPlayer.kills);
    Number(3, "Kills", b);
    n = 0;
    for (u32 l = 0; l < LEVEL_COUNT; l++)
        n += gLevels[l].wx >= 0 && World_Visited(l);
    Thousands(b, sizeof b, n);
    Number(4, "Zones", b);
    Thousands(b, sizeof b, gFeatCount[FEAT_DUNGEONS]);
    Number(5, "Dungeon bosses", b);

    Text_DrawCentered(59, 139, gClasses[gPlayer.classId].name, PC_INK);
    Text_SetFlat(false);
    if (Text_Width(gPlayer.name) > 82)
        Text_DrawEllipsis(18, 123, 82, gPlayer.name, TC_WHITE);
    else
        Text_DrawCentered(59, 123, gPlayer.name, TC_WHITE);
}

static bool Continue(void)
{
    u16 k = keysDown();
    if (k & KEY_TOUCH) {
        touchPosition t;
        touchRead(&t);
        return Ui_In(t.px, t.py, BTN_X, BTN_Y, BTN_W, BTN_H);
    }
    return k & (KEY_A | KEY_B | KEY_START);
}

static void Nothing(void) {}
static void NoTouch(const UiTouch *t) { (void)t; }
static const UiPageDef sPage = { .open = Nothing, .update = NoTouch, .close = Nothing };

static void Run(bool again)
{
    static Pic c;                                       // (512 B: not on the DTCM stack)
    sKind = Kind();
    if (sKind == E_NONE)
        return;
    WorldAt at = Film_LeaveWorld();
    Log("ending %s: heap free %lu KB, largest %lu KB", kKey[sKind], (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());
    Fade(3, 0, -16, 16);
    Music_Scene(MOD_PANTHEON_VIGIL + 1);

    // the top screen: an 8-bit bitmap in bank A, as the films have it
    u32 dispcnt = REG_DISPCNT;
    u16 bgcnt[4] = { REG_BG0CNT, REG_BG1CNT, REG_BG2CNT, REG_BG3CNT }, bld = REG_BLDCNT, alpha = REG_BLDALPHA;
    oamClear(&oamMain, 0, 128);
    oamUpdate(&oamMain);
    videoSetMode(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    REG_BLDCNT = 0;
    REG_BG3CNT = BG_BMP8_256x256 | BG_BMP_BASE(0) | BG_PRIORITY(0);
    REG_BG3PA = 256, REG_BG3PB = 0, REG_BG3PC = 0, REG_BG3PD = 256;
    REG_BG3X = 0, REG_BG3Y = 0;
    dmaFillWords(0, BG_GFX, 128 * 1024);
    Show("top", &c, (vu16 *)BG_GFX);
    for (int i = 0; i < 256; i++)
        BG_PALETTE[i] = c.pal[i];

    // the bottom one: a page of its own (whatever was open closes, and comes back after), without the header; the book on BG3, where the
    // world map's picture goes (bank C, 64 KB on)
    u8 turn = gUiTrStyle;
    gUiTrStyle = UI_TR_OFF;
    Ui_PushPage(&sPage);
    u16 cnt3 = REG_BG3CNT_SUB, pal[BOOK_COLS + 1], zero = BG_PALETTE_SUB[0];
    for (int i = 0; i < BOOK_COLS; i++)
        pal[i] = BG_PALETTE_SUB[BOOK_PAL + i];
    u32 sub = REG_DISPCNT_SUB;
    oamClear(&oamSub, 0, 128);
    Text_Clear();
    Text_SetRowsDark(0, 24, false);
    Text_SetPostLook();
    Text_SetRectDark(0, 15, 14, 2, true);               // the name's ribbon
    REG_DISPCNT_SUB = (sub & ~(DISPLAY_BG1_ACTIVE | DISPLAY_BG2_ACTIVE | DISPLAY_WIN0_ON | DISPLAY_WIN1_ON)) | DISPLAY_BG3_ACTIVE;
    REG_BG3CNT_SUB = BG_BMP8_256x256 | BG_BMP_BASE(4) | BG_PRIORITY(3);
    REG_BG3PA_SUB = 256, REG_BG3PB_SUB = 0, REG_BG3PC_SUB = 0, REG_BG3PD_SUB = 256;
    REG_BG3X_SUB = 0, REG_BG3Y_SUB = 0;
    vu16 *book = (vu16 *)((u8 *)BG_GFX_SUB + 64 * 1024);
    Show("book", &c, book);
    for (int i = 0; i < BOOK_COLS; i++)
        BG_PALETTE_SUB[BOOK_PAL + i] = c.pal[BOOK_PAL + i];
    BG_PALETTE_SUB[0] = 0;
    SubGfx_Acquire();
    SubGfx_Portrait(27, 17, true, true);
    Write();
    Fade(3, -16, 0, 24);
    for (int t = 0, on = 0; ; t++) {
        SubGfx_PortraitIdle(27, 17, t);
        Frame();
        if (t > 20 && Continue())
            on = 1;
        if (on)
            break;
    }
    Sfx_Play(SND_CONFIRM);
    if (!again) {                                       // the snapshot: its words on black, only the button below
        Quest_SetFlag(QFLAG_ENDING_SEEN);
        Fade(3, 0, -16, 20);
        Text_Clear();
        SubGfx_Portrait(0, 0, false, false);
        for (int y = 0; y < 192; y++)
            for (int x = 0; x < 128; x++)
                if (y < BTN_Y || x * 2 < BTN_X - 1)
                    book[y * 128 + x] = 0;
        Show("card", &c, (vu16 *)BG_GFX);
        for (int i = 0; i < 256; i++)
            BG_PALETTE[i] = c.pal[i];
        Fade(3, -16, 0, 40);
        for (int t = 0; t < 40 || !Continue(); t++)
            Frame();
        Sfx_Play(SND_CONFIRM);
    }
    Fade(3, 0, -16, 20);

    SubGfx_PortraitDrop();
    SubGfx_Release();
    Text_Clear();
    Text_SetShop(false);
    Text_SetRowsDark(0, 24, false);
    Text_SetRowsDark(0, UI_HEADER_H / 8, true);
    REG_BG3CNT_SUB = cnt3;
    REG_DISPCNT_SUB = sub;
    for (int i = 0; i < BOOK_COLS; i++)
        BG_PALETTE_SUB[BOOK_PAL + i] = pal[i];
    BG_PALETTE_SUB[0] = zero;
    Ui_PopPage();
    gUiTrStyle = turn;
    Music_Scene(0);
    dmaFillWords(0, BG_GFX, 128 * 1024);
    REG_DISPCNT = dispcnt;
    REG_BG0CNT = bgcnt[0], REG_BG1CNT = bgcnt[1], REG_BG2CNT = bgcnt[2], REG_BG3CNT = bgcnt[3];
    REG_BLDCNT = bld, REG_BLDALPHA = alpha;
    Film_BackToWorld(at);
    if (!again)
        Save_Write();
}

void Ending_Tick(void)
{
    static u8 calm;                                     // frames in a row with nothing going on
    if (sAsked) {
        sAsked = false;
        Run(true);
        return;
    }
    if (Quest_Flag(QFLAG_ENDING_SEEN) || Kind() == E_NONE)
        return;
    // a hero who finished before this version sees it in the next town; else where the last words are spoken
    int zone = gLevel.info->zone;
    bool ok = (gLevel.info->town || zone == 591 || zone == 593) && Dungeon_ReviveLevel() < 0 && !Scene_Active() && !Film_Pending() &&
              !Npc_Talking() && !Ui_CurrentPage() && !Death_Active() && !Demo_Active() && gPlayer.body.grounded;
    calm = ok ? calm + 1 : 0;
    if (calm < 45)
        return;
    calm = 0;
    Run(false);
}
