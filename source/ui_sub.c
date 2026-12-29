#include "debuff.h"
#include "hardcore.h"
#include "sfx.h"
#include "voice.h"
#include "feel.h"
#include "ui_sub.h"
#include "patch.h"
#include "version.h"
#include "update.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bossfight.h"
#include "autohunt.h"
#include "game.h"
#include "level.h"
#include "npc.h"
#include "farm.h"
#include "node.h"
#include "quick.h"
#include "inventory.h"
#include "loadout.h"
#include "storage.h"
#include "death.h"
#include "dps.h"
#include "player.h"
#include "save.h"
#include "scene.h"
#include "subgfx.h"
#include "text.h"
#include "festive.h"
#include "npc.h"
#include "ui_common.h"
#include "music.h"
#include "ui_slots.h"
#include "guide.h"
#include "errand.h"
#include "minigame.h"
#include "ui_trans.h"
#include "asset.h"
#include "log.h"
#include "testmode.h"
#include "quest.h"
#include "skill.h"
#include "talent.h"
#include "achieve.h"
#include "portal.h"
#include "gen/assets.h"
#include "onramp.h"

// Sub-engine VRAM plan (bank C = 128 KB sub BG, bank D = 128 KB sub sprites):
//   BG1 UI 9-slice   map base 0 (0-2 KB)   tiles base 1 (16 KB+)
//   BG2 icons        map base 2 (4-6 KB)   tiles base 1 (shares the UI tile block, icon slots at tile 256+)
//   BG0 text canvas  map base 1 (2-4 KB)   tiles base 2 (32-56 KB)
//   Layer order: text (BG0 prio 1) > icons (BG2 prio 1) > parchment (BG1 prio 2), so icon
//   pixels sit on the parchment and labels/rings draw over both.
//   56-128 KB of bank C stays free for minigames (the World Map page borrows
//   64-128 KB for its bitmap while it is open); bank D is only borrowed by
//   pages that need sprites (bag/equipment: ~12 KB) while they are open.
#define UI_MAP_BASE   0
#define UI_TILE_BASE  1
#define TXT_MAP_BASE  1
#define TXT_TILE_BASE 2
#define ICON_MAP_BASE 2
#define ICON_TILE0    256   // icon slot tiles, after the UI 9-slices
#define ICON_SLOTS    11
#define ICON_PAL0     3     // sub BG palette banks 3..13 (world map uses 1-2, text 14-15)

// ------------------------------------------------------------------ pages

extern const UiPageDef gPageSettings;                // Options (ui_options.c)
#define sTextPage gPageSettings

typedef struct {
    const char *label;
    const UiPageDef *page;  // NULL = action
    u16 icon;               // UiIcon
    const char *title, *body;
} MenuButton;

// Journal home: 4x2 stamped icons, then Auto-Hunt / Options along the bottom.
// Data, not code: adding a feature = adding a row.
static const MenuButton sButtons[] = {
    { "Map",     &gPageWorld,  UI_ICON_MENU_MAP,     "World Map", "" },
    { "Quests",  &gPageQuests, UI_ICON_MENU_QUESTS,  "Quests", "" },
    { "Bag",     &gPageBag,    UI_ICON_MENU_BAG,     "Bag", "" },
    { "Hero",    &gPageEquip,  UI_ICON_MENU_HERO,    "Hero", "" },
    { "Skills",  &gPageSkills, UI_ICON_MENU_SKILLS,  "Skills", "" },
    { "Life",    &gPageLife,   UI_ICON_MENU_LIFE,    "Life Skills", "" },
    { "Market",  &gPageMarket, UI_ICON_MENU_MARKET,  "Free Market", "" },
    { "Journal", &gPageJournal, UI_ICON_MENU_JOURNAL, "Journal", "" },
    { "Auto",    NULL,         UI_ICON_MENU_AUTO,    "", "" },
    { "Save",    &sTextPage,   UI_ICON_MENU_OPTIONS, "Save", "" },
};
#define BTN_COUNT    10
#define BTN_AUTO     8
#define BTN_SETTINGS 9

#define HEADER_H 5      // tiles
#define GRID_Y0 6
#define PRESS_TICKS 8
#define TOAST_FRAMES 100

static int sBg, sIconBg;
static const UiPageDef *sPage;      // NULL = home
static int sPageButton = -1;        // which home button opened the current page
static s8 sPressed = -1;
static u8 sPressTimer;
static u8 sHeaderTick, sHomeTick = 7;            // (sHomeTick: half a beat behind the header)
static bool sLastAuto, sHeaderDirty;
static s32 sAutoDps;                    // the DPS the home's Auto-hunt button shows (0 none)
// toasts: sTq[0] is on show, the rest wait (ToastPush)
#define TOAST_Q 5
typedef struct {
    char msg[112];                  // (96 cut long chatter short; text.c MQ_TEXT is 112)
    u8 color, pri;                  // 2 red, gold; 1 the rest; 0 white, muted
    bool page;                      // raised by the page itself (a tap's answer)
    u16 frames, shown;
    u16 need;                       // frames its chip takes to scroll it whole (Text_FitFrames)
    u32 at;                         // the frame it was raised on
    bool (*tap)(void);
} Toast;
static Toast sTq[TOAST_Q];
static u8 sTn;
static u16 sToastSeq;               // toasts raised so far
static u32 sFrameN;
static bool sInPage;                // the page's update is running
static int sToastW;                 // the one on show, as drawn
static UiTouch sTouch;
// their pixels on the way to VRAM. One buffer with the tree backdrop's tiles (sTreeTile): both go to the
// same VRAM tiles, so only one of them is ever on the way (TreeVblank drops the icons waiting; was 5.6 KB each)
static union { u8 slot[ICON_SLOTS][UI_ICON_BYTES]; u8 tree[ICON_SLOTS * 16 * 32]; } sIconPx ALIGN(32);
#define sSlotPx   sIconPx.slot
#define sTreeTile sIconPx.tree
static u32 sSlotIcon[ICON_SLOTS];   // icon | tone << 16, 0xFFFFFFFF = free

// The parchment (BG1) and icon (BG2) maps and the icon slots' tiles + palettes are drawn into RAM and reach
// VRAM in Ui_Vblank, together with the text canvas (Text_Flush). Written straight to VRAM they changed
// mid-frame while the text only changed at the next vblank: opening a page from home (the Daily card
// popup) showed the home rings and labels with their icons gone for a frame or two.
#define MAP_CELLS (32 * 24)
static u16 sUiMap[32 * 32] ALIGN(32), sIconMap[32 * 32] ALIGN(32);   // whole 256x256 maps (rows 0..23 shown)
static bool sMapsDirty;
static u16 sIconUpload;             // bit per icon slot whose tiles + palette are waiting for vblank

#ifdef DEBUG_UIPERF
u32 gUiTrLoadTicks;                     // the last themed turn's art load (UiTrans_Begin), for the perf toast
// Test builds: tap -> page fully drawn, the time spent building it (and loading art), the heap peak since the
// tap, as a toast once the page is on screen. Ticks of timers 2+3 (33.514 MHz, started in Ui_Init).
#include <malloc.h>
#include "asset.h"
static const UiPageDef *sOpen;          // (defined with the transitions below)
extern u32 gPerfAcqTicks;
static u32 sPerfTap, sPerfBuild;
static bool sPerfArm, sPerfFresh;   // a report is due / an input started a new measurement
static u16 sPerfToast;              // frames the report holds the chip (other toasts wait)
#define PERF_MS(t) ((unsigned long)((t) / 33514))
static void PerfInput(void)
{
    sPerfTap = cpuGetTiming();
    sPerfBuild = 0;
    gPerfAcqTicks = 0;
    gPerfHeapPeak = 0;
    sPerfFresh = true;
}
static u32 PerfBuildBegin(void)
{
    if (!sPerfFresh && !sPerfArm)   // not started by a tap / key (daily card, death...): from here
        PerfInput();
    sPerfFresh = false;
    return cpuGetTiming();
}
#define PERF_BUILD_BEGIN u32 perfB0 = PerfBuildBegin()
#define PERF_BUILD_END   (sPerfBuild += cpuGetTiming() - perfB0, sPerfArm = true)
static void PerfReport(void)
{
    if (!sPerfArm)
        return;
    sPerfArm = false;
    u32 now = cpuGetTiming();
    struct mallinfo mi = mallinfo();
    char b[96];
    snprintf(b, sizeof b, "T%lu B%lu L%lu R%lu H%lu P%luK", PERF_MS(now - sPerfTap), PERF_MS(sPerfBuild),
             PERF_MS(gPerfAcqTicks), PERF_MS(gUiTrLoadTicks), (unsigned long)mi.uordblks / 1024,
             (unsigned long)gPerfHeapPeak / 1024);
    Log("uiperf page %p: %s", (const void *)sOpen, b);   // the same numbers in the SD diary
    gUiTrLoadTicks = 0;
    sPerfToast = 0;
    sTn = 0;
    Ui_ToastFor(b, TC_WHITE, 400);
    sPerfToast = 400;
}
#else
#define PERF_BUILD_BEGIN
#define PERF_BUILD_END
#endif

static u16 *UiMap(void) { sMapsDirty = true; return sUiMap; }
u16 *Ui_MapForEdit(void) { return UiMap(); }        // the UI layer's map, for a page's own tile tweaks
static u16 *IconMap(void) { sMapsDirty = true; return sIconMap; }

// ------------------------------------------------------------------ shared helpers

void Ui_Box(int x, int y, int w, int h, const u16 nine[9])
{
    u16 *map = UiMap();
    for (int yy = 0; yy < h; yy++) {
        int row = yy == 0 ? 0 : yy == h - 1 ? 2 : 1;
        for (int xx = 0; xx < w; xx++) {
            int col = xx == 0 ? 0 : xx == w - 1 ? 2 : 1;
            map[(y + yy) * 32 + x + xx] = nine[row * 3 + col];
        }
    }
}

void Ui_PanelShade(int pct)
{
    for (int i = 3; i <= 5; i++) {                  // gUiPal 3..5: the parchment ramp
        u16 c = gUiPal[i];
        int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
        BG_PALETTE_SUB[i] = RGB15(r * pct / 100, g * pct / 100, b * pct / 100);
    }
}

// ---- Page backdrops:
// a composed scene under the header
// (tools/ui_backdrops.py: the notice board, the leather journal, the workbench, the hub, a rich parchment) on sub BG2,
// borrowed the way the Free Market's stall is (map base 3, tile base 6), behind everything (prio 3). Its tiles start
// at 420 (109.1 KB): the parchment page turn's sheet + seal (56..109.1 KB) is still on screen while the page builds.
// Palette banks 1..12 (a backdrop page draws no BG icons: its icons are sprites). ClearScreen turns it off.
#define BD_MAP_BASE  3
#define BD_TILE_BASE 6
#define BD_BLANK     1023
#define BD_FRAME     420                // BackdropFrame's eight tiles, where a picture's begin
static bool sBdOn, sBdDark;
static u16 sBdOldCnt;

static void BackdropOff(void)
{
    if (sBdDark) {                                  // Ui_BackdropDark's rows: parchment ink again
        sBdDark = false;
        Text_SetRowsDark(HEADER_H, 24, false);
    }
    if (!sBdOn)
        return;
    sBdOn = false;
    REG_BG2CNT_SUB = sBdOldCnt;
    bgSetScroll(sIconBg, 0, 0);
    dmaFillHalfWords(0, (u8 *)BG_GFX_SUB + BD_MAP_BASE * 0x800, 0x800);
}

// a page that turns to a minigame scene (sub BG3's bitmap shares the backdrop's VRAM) drops it
void Ui_BackdropClear(void) { BackdropOff(); }

// (perf: ~1 ms of a backdrop's 3.6 ms copy) VRAM takes halfwords and the art sits 2-byte aligned in the
// file, so halfwords, in ARM. volatile: O2 would otherwise turn the loop into a memcpy call, which may store bytes.
ARM_CODE __attribute__((optimize("O2"))) static void Copy16(volatile u16 *dst, const u16 *src, int n)
{
    for (int i = 0; i < n; i++)
        dst[i] = src[i];
}

// (perf, wave 4F) the world boss panel's open read ui/bd_boss.bin from the card (~10 ms of its 32 ms,
// every time auto-hunt brought the hero back in reach). The boss fight reads it ahead, 4 KB of it a frame while a boss
// is near, and the open takes it from RAM. Only with room to spare on the heap; otherwise the open reads it as before.
#define PREFETCH_STEP     4096
#define PREFETCH_MIN_KB   96
static AssetLz sPre;
static u8 *sPreRaw;
static u32 sPreSize;
static char sPreName[12];
void Ui_BackdropPrefetch(const char *name)
{
    if (sPreRaw && (!name || strcmp(name, sPreName))) {     // another one, or not wanted now
        Asset_LzClose(&sPre);
        free(sPreRaw);
        sPreRaw = NULL;
    }
    if (!name)
        return;
    if (!sPreRaw) {
        if (strlen(name) >= sizeof sPreName || Log_HeapFreeKb() < PREFETCH_MIN_KB)
            return;
        char path[32];
        snprintf(path, sizeof path, "ui/bd_%s.bin", name);
        sPreRaw = Asset_LzOpen(&sPre, path, &sPreSize);
        if (!sPreRaw)
            return;
        strcpy(sPreName, name);
        return;                                     // (the open was this frame's read)
    }
    if (!sPre.f)
        return;                                     // all there
    u32 have = (u32)(sPre.dst - sPre.raw), want = have + PREFETCH_STEP < sPreSize ? have + PREFETCH_STEP : sPreSize;
    if (!Asset_LzUpto(&sPre, want) || want >= sPreSize)
        Asset_LzClose(&sPre);                       // done (or short: Ui_Backdrop checks it)
}

bool Ui_BackdropPrefetched(const char *name) { return sPreRaw && !strcmp(name, sPreName); }

static u8 *TakePrefetch(const char *name)
{
    if (!sPreRaw || strcmp(name, sPreName))
        return NULL;
    bool ok = Asset_LzUpto(&sPre, sPreSize);        // (the rest, if it isn't all there yet)
    Asset_LzClose(&sPre);
    u8 *a = sPreRaw;
    sPreRaw = NULL;
    if (!ok) {
        free(a);
        return NULL;
    }
    return a;
}

// (the last battle: 34 KB free, the largest block 21) the art straight into VRAM, 512 bytes at a time: a 4 KB
// ring instead of the whole file (~21 KB in one piece). Slower, so only when memory is short. The file: "MKS1", u8, u8 palettes,
// u16 first tile, u16 tiles, the palettes, the map's rows, the tiles.
#define BD_WHOLE_KB 48                  // the art in one piece only with this much to spare
typedef struct { u16 pals, tile0, n; bool ok; } BdStream;
static void BdPiece(void *ctx, const u8 *p, u32 n, u32 at)
{
    BdStream *b = ctx;
    if (!at) {
        b->ok = !memcmp(p, "MKS1", 4);
        b->pals = p[5];
        b->tile0 = *(const u16 *)(p + 6);
        b->n = *(const u16 *)(p + 8);
        if (b->tile0 + b->n > BD_BLANK)
            b->n = (u16)(BD_BLANK - b->tile0);
    }
    if (!b->ok)
        return;
    u32 mapAt = 10 + b->pals * 32u, tileAt = mapAt + 32 * (24 - HEADER_H) * 2, end = tileAt + b->n * 32u;
    u16 *map = (u16 *)((u8 *)BG_GFX_SUB + BD_MAP_BASE * 0x800) + 32 * HEADER_H;
    u16 *tiles = (u16 *)((u8 *)BG_GFX_SUB + BD_TILE_BASE * 0x4000) + b->tile0 * 16;
    for (u32 o = at < 10 ? 10 : at; o < at + n && o < end; o += 2) {
        u16 v = *(const u16 *)(p + (o - at));
        if (o >= tileAt)
            tiles[(o - tileAt) / 2] = v;
        else if (o >= mapAt)
            map[(o - mapAt) / 2] = v;
        else if (((o - 10) / 2 & 15) && (o - 10) / 32 < 12)
            BG_PALETTE_SUB[16 + (o - 10) / 2] = v;
    }
}

static bool BackdropStream(const char *path)
{
    BdStream b = { 0 };
    u16 *map = (u16 *)((u8 *)BG_GFX_SUB + BD_MAP_BASE * 0x800), *tiles = (u16 *)((u8 *)BG_GFX_SUB + BD_TILE_BASE * 0x4000);
    for (int i = 0; i < 32 * 32; i++)                   // blank until its rows come (they come before the tiles)
        map[i] = BD_BLANK;
    for (int i = 0; i < 16; i++)
        tiles[BD_BLANK * 16 + i] = 0;
    return Asset_LzStream(path, BdPiece, &b) && b.ok;
}

// a backdrop that can't be read: the page stands on a plain wooden frame round its sheet, or round dark wood
// where its words are light. Eight tiles in palette 1: wood, its grain, brass above and below, brass left and right, sheet, dark.
static bool BackdropFrame(const char *name)
{
    static const u16 kPal[8] = { 0, RGB15(12, 7, 4), RGB15(14, 8, 4), RGB15(18, 12, 4), RGB15(6, 3, 2), RGB15(29, 24, 16), RGB15(9, 5, 3), RGB15(8, 4, 2) };
    u16 *map = (u16 *)((u8 *)BG_GFX_SUB + BD_MAP_BASE * 0x800), *tiles = (u16 *)((u8 *)BG_GFX_SUB + BD_TILE_BASE * 0x4000);
    bool sheet = !strcmp(name, "quest_journal") || !strcmp(name, "journal_beasts");
    if (!strcmp(name, "home") || !strcmp(name, "vault_hole"))
        return false;                                   // (these pages draw their own older look instead)
    int in = sheet ? 5 : 6;                      // (the sheet, or the first of two dark boards)
    for (int i = 0; i < 32 * 32; i++)
        map[i] = BD_BLANK;
    for (int i = 0; i < 16; i++)
        tiles[BD_BLANK * 16 + i] = 0;
    for (int i = 1; i < 8; i++)
        BG_PALETTE_SUB[16 + i] = kPal[i];
    for (int t = 0; t < 8; t++)
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x += 4) {
                u16 v = 0;
                for (int k = 0; k < 4; k++) {
                    int px = x + k, wood = t == 1 && (y == 2 || (y == 6 && px > 2)) ? 2 : 1, c = wood;
                    int d = t == 2 ? 7 - y : t == 3 ? y : t == 4 ? 7 - px : t == 5 ? px : 8;     // from the inner edge
                    if (t >= 6)
                        c = t == 6 ? in : (y == 3 && px != 5) ? 7 : 6;
                    else if (d < 3)
                        c = d == 0 ? 4 : d == 1 ? 3 : wood;
                    v |= (u16)(c << (k * 4));
                }
                tiles[(BD_FRAME + t) * 16 + y * 2 + x / 4] = v;
            }
    for (int y = HEADER_H; y < 24; y++)
        for (int x = 0; x < 32; x++) {
            int t = y == 7 && x && x < 31 ? 2 : y == 21 && x && x < 31 ? 3 : y < 7 || y > 21 ? y & 1
                    : x == 0 && y > 7 && y < 21 ? 4 : x == 31 && y > 7 && y < 21 ? 5 : !x || x == 31 ? 0 : sheet ? 6 : 6 + (y & 1);
            map[y * 32 + x] = (u16)((BD_FRAME + t) | 1 << 12);
        }
    return true;
}

bool Ui_Backdrop(const char *name)
{
    char path[32];
    snprintf(path, sizeof path, "ui/bd_%s.bin", name);
    u8 *a = TakePrefetch(name);
    if (!a && Log_HeapLargestKb() < BD_WHOLE_KB) {
        if (!BackdropStream(path) && !BackdropFrame(name))
            return false;
        if (!strcmp(name, "home"))
            Festive_Tint(1, 12);
        goto shown;
    }
    if (!a)
        a = Asset_Load(path, NULL);
    if (!a || memcmp(a, "MKS1", 4)) {
        free(a);
        if (!BackdropFrame(name))
            return false;
        goto shown;
    }
    u8 pals = a[5];
    u16 tile0 = *(const u16 *)(a + 6), n = *(const u16 *)(a + 8);
    const u8 *p = a + 10;
    if (sBdOn)                                      // one backdrop over another: while the beam is away, or half of it shows torn
        swiWaitForVBlank();
    for (int b = 0; b < pals && b < 12; b++)
        for (int i = 1; i < 16; i++)
            BG_PALETTE_SUB[(b + 1) * 16 + i] = ((const u16 *)p)[b * 16 + i];
    if (!strcmp(name, "home"))                      // a festival's colours on the main menu
        Festive_Tint(1, pals < 12 ? pals : 12);
    p += pals * 32;
    u16 *map = (u16 *)((u8 *)BG_GFX_SUB + BD_MAP_BASE * 0x800);
    for (int i = 0; i < 32 * HEADER_H; i++)
        map[i] = BD_BLANK;
    const u16 *src = (const u16 *)p;                  // VRAM takes no byte writes: halfwords
    Copy16(map + 32 * HEADER_H, src, 32 * (24 - HEADER_H));
    for (int i = 32 * 24; i < 32 * 32; i++)
        map[i] = BD_BLANK;
    p += 32 * (24 - HEADER_H) * 2;
    u16 *tiles = (u16 *)((u8 *)BG_GFX_SUB + BD_TILE_BASE * 0x4000);
    for (int i = 0; i < 16; i++)
        tiles[BD_BLANK * 16 + i] = 0;
    if (tile0 + n > BD_BLANK)
        n = (u16)(BD_BLANK - tile0);
    src = (const u16 *)p;
    Copy16(tiles + tile0 * 16, src, n * 16);
    free(a);
shown:
    if (!sBdOn)
        sBdOldCnt = REG_BG2CNT_SUB;
    sBdOn = true;
    REG_BG2CNT_SUB = (u16)(BG_32x32 | BG_COLOR_16 | BG_MAP_BASE(BD_MAP_BASE) | BG_TILE_BASE(BD_TILE_BASE) | BG_PRIORITY(3));
    bgSetScroll(sIconBg, 0, 0);
    Ui_ClearPanelRows(HEADER_H, 24);
    return true;
}

bool Ui_BackdropOn(void) { return sBdOn; }

// (the Bestiary's homes) "MKP1", u8 column, row, width, height, u16 first tile, u8 first palette bank, palettes, u16 tiles,
// u16 0; the palettes, its map, its tiles: at most 4 KB. The backdrop under it leaves those tiles and banks free.
bool Ui_BackdropPatch(const char *name)
{
    char path[32];
    snprintf(path, sizeof path, "ui/pl_%s.bin", name);
    u8 *a = sBdOn ? Asset_Load(path, NULL) : NULL;
    if (!a || memcmp(a, "MKP1", 4)) {
        free(a);
        return false;
    }
    int tx = a[4], ty = a[5], w = a[6], h = a[7], bank = a[10], pals = a[11];
    u16 tile0 = *(const u16 *)(a + 8), n = *(const u16 *)(a + 12);
    const u16 *pal = (const u16 *)(a + 16), *m = pal + pals * 16, *px = m + w * h;
    u16 *map = (u16 *)((u8 *)BG_GFX_SUB + BD_MAP_BASE * 0x800), *tiles = (u16 *)((u8 *)BG_GFX_SUB + BD_TILE_BASE * 0x4000);
    if (tile0 + n <= BD_BLANK && tx + w <= 32 && ty + h <= 24 && bank + pals <= 13) {
        swiWaitForVBlank();                             // (all of it before the beam comes back: 4 KB)
        for (int i = 0; i < pals * 16; i++)
            if (i & 15)
                BG_PALETTE_SUB[bank * 16 + i] = pal[i];
        Copy16(tiles + tile0 * 16, px, n * 16);
        for (int y = 0; y < h; y++)
            Copy16(map + (ty + y) * 32 + tx, m + y * w, w);
    }
    free(a);
    return true;
}

#ifdef UI_TOUR
bool gUiTourOld;                                    // the UI tour's "before" pass: the old parchment pages
#endif

bool Ui_BackdropDark(const char *name)
{
#ifdef UI_TOUR
    if (gUiTourOld) {
        Ui_Backdrop("parch");
        return false;
    }
#endif
    if (!Ui_Backdrop(name))
        return false;
    Text_SetRowsDark(HEADER_H, 24, true);
    sBdDark = true;
    return true;
}

void Ui_PagePanel(void)
{
    if (sBdOn)                                      // a page redrawing itself keeps its backdrop
        Ui_ClearPanelRows(HEADER_H, 24);
    else
        Ui_Box(0, HEADER_H, 32, 24 - HEADER_H, gUi9_panel);
}

void Ui_ClearPanelRows(int row0, int row1)
{
    u16 *map = UiMap();
    for (int y = row0; y < row1 && y < 24; y++)
        for (int x = 0; x < 32; x++)
            map[y * 32 + x] = 0;
}

// ---- 32x32 icons on BG2: slots of 16 tiles + one palette bank, reused per page

void Ui_IconsReset(void)
{
    u16 *map = IconMap();
    for (int i = 0; i < MAP_CELLS; i++)
        map[i] = 0;
    for (int i = 0; i < ICON_SLOTS; i++)
        sSlotIcon[i] = 0xFFFFFFFF;
    sIconUpload = 0;
}

// tone: UI_TONE_NORMAL, UI_TONE_DIM (locked: faded into the parchment), UI_TONE_GLOW (pressed/selected)
static void IconPalette(int slot, u16 icon, u8 tone)
{
    const u16 *src = Asset_UiIconPal(icon);
    u16 *dst = &BG_PALETTE_SUB[(ICON_PAL0 + slot) * 16];
    for (int i = 0; i < 16; i++) {
        u16 c = src[i];
        int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
        if (tone == UI_TONE_DIM) {                  // grey, then 60% toward the parchment shade
            int l = (r * 3 + g * 6 + b) / 10;
            r = (l * 2 + 26 * 3) / 5; g = (l * 2 + 23 * 3) / 5; b = (l * 2 + 17 * 3) / 5;
        } else if (tone == UI_TONE_GLOW) {
            r += (31 - r) / 4; g += (31 - g) / 4; b += (31 - b) / 6;
        }
        dst[i] = RGB15(r, g, b);
    }
}

void Ui_DrawIcon(u16 icon, int tx, int ty, u8 tone)
{
    u32 key = icon | ((u32)tone << 16);
    int slot = -1;
    for (int i = 0; i < ICON_SLOTS && slot < 0; i++)
        if (sSlotIcon[i] == key)
            slot = i;
    for (int i = 0; i < ICON_SLOTS && slot < 0; i++)
        if (sSlotIcon[i] == 0xFFFFFFFF)
            slot = i;
    if (slot < 0)
        return;                                     // out of slots: the page shows too many icons
    if (sSlotIcon[slot] != key) {
        sSlotIcon[slot] = key;
        Asset_UiIcon((u16)(key & 0xFFFF), sSlotPx[slot]);
        DC_FlushRange(sSlotPx[slot], UI_ICON_BYTES);
        sIconUpload |= BIT(slot);                   // tiles + palette at vblank (Ui_Vblank)
    }
    u16 *map = IconMap();
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            map[(ty + y) * 32 + tx + x] = (ICON_TILE0 + slot * 16 + y * 4 + x) | ((ICON_PAL0 + slot) << 12);
}

void Ui_IconsOnTop(bool top)
{
    bgSetPriority(sIconBg, top ? 0 : 1);            // text (BG0) is prio 1: 0 puts icons over text-layer fills
}

void Ui_ClearIcon(int tx, int ty)
{
    u16 *map = IconMap();
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++)
            map[(ty + y) * 32 + tx + x] = 0;
}

// ---- Tree backdrop (the skill UI "not have the parchment paper background", Classic WoW talents):
// the Skills and Talents pages paint BG1 with dark, softly lit, tinted panels. Their tiles are made here into the
// icon-slot tile space and palette banks 3.. (those pages show their icons as sprites, ui_tree.c), uploaded in
// Ui_Vblank; the icon slots are marked free so the next page's icons upload their own tiles + palettes again.
#define TREE_TILES (ICON_SLOTS * 16)
#define TREE_BANKS 8
static u32 sTreeKey[TREE_TILES];
static u16 sTreeN, sTreeUp;         // tiles made / uploaded
static u16 sTreePal[TREE_BANKS * 16] ALIGN(4);
static u8 sTreeBanks;
static bool sTreeDirty;

void Ui_TreeReset(void)
{
    sTreeN = sTreeUp = 0;
    sTreeBanks = 0;
}

static u32 TreeHash(u32 x)
{
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}

// Row r of a th-row panel; h = how far in from a side (0 = the edge tile, 1 = the next, 2 = inside), v = grain variant.
static int TreeTile(int r, int th, int h, int v)
{
    u32 key = (u32)r | (u32)th << 8 | (u32)h << 16 | (u32)v << 20 | 1u << 31;
    for (int i = 0; i < sTreeN; i++)
        if (sTreeKey[i] == key)
            return i;
    if (sTreeN >= TREE_TILES)
        return sTreeN - 1;
    int i = sTreeN++;
    sTreeKey[i] = key;
    u8 *t = &sTreeTile[i * 32];
    static const u8 kBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    int H = th * 8;
    for (int py = 0; py < 8; py++) {
        int y = r * 8 + py;
        int p = (int)((s32)1024 * y * (H - y) / (H * H));          // 0 at the top / bottom, 256 in the middle
        int lit = 64 + p * 192 / 256 - (y < H / 3 ? 0 : (y - H / 3) * 24 / H);   // a little brighter above centre
        for (int px = 0; px < 8; px++) {
            int hf = h == 0 ? 120 + px * 14 : h == 1 ? 232 + px * 3 : 256;      // dark toward the panel's sides
            int val = lit * hf / 256;                                          // 0..256
            int g = (int)(TreeHash((u32)(i * 64 + py * 8 + px) ^ (u32)v * 0x9E37u) & 127) - 64;   // painted grain
            int lf = val * 14 + kBayer[py & 3][px & 3] * 16 - 120 + g;
            int k = 1 + (lf < 0 ? 0 : lf / 256);
            if (k > 15) k = 15;
            u8 *b = &t[py * 4 + px / 2];
            *b = px & 1 ? (u8)((*b & 0x0F) | k << 4) : (u8)((*b & 0xF0) | k);
        }
    }
    sTreeDirty = true;
    return i;
}

// A panel (tiles) lit in `tint` (its brightest colour, RGB15); returns false once the banks are used up.
bool Ui_TreePanel(int tx, int ty, int tw, int th, u16 tint)
{
    return Ui_TreePanelEx(tx, ty, tw, th, tint, false);
}

// flat = the same light top to bottom (the page behind the panels: 6 tiles instead of 6 per row)
bool Ui_TreePanelEx(int tx, int ty, int tw, int th, u16 tint, bool flat)
{
    if (sTreeBanks >= TREE_BANKS || tw < 1 || th < 1)
        return false;
    int bank = ICON_PAL0 + sTreeBanks;
    u16 *pal = &sTreePal[sTreeBanks++ * 16];
    int tr = tint & 31, tg = (tint >> 5) & 31, tb = (tint >> 10) & 31;
    pal[0] = 0;
    for (int k = 1; k < 16; k++) {
        int f = 18 + 238 * (k - 1) / 14;                            // 7%..100% of the tint
        pal[k] = RGB15(tr * f / 256, tg * f / 256, tb * f / 256);
    }
    u16 *map = UiMap();
    for (int r = 0; r < th; r++)
        for (int c = 0; c < tw; c++) {
            int in = c < tw - 1 - c ? c : tw - 1 - c;               // tiles from the nearer side
            int h = in > 2 ? 2 : in;
            int v = (int)(TreeHash((u32)(c * 131 + r * 17 + tx * 7 + ty)) & 1);
            int tile = flat ? TreeTile(1, 4, h, v) : TreeTile(r, th, h, v);
            bool flip = h < 2 && c > tw - 1 - c;                    // the right side mirrors the left
            map[(ty + r) * 32 + tx + c] = (u16)((ICON_TILE0 + tile) | (flip ? BIT(10) : 0) | bank << 12);
        }
    sTreeDirty = true;
    return true;
}

// ---- The night sky behind the skill web: stars over drifting
// nebula on BG2 (the icon layer: the page shows its icons as sprites), behind everything (prio 3), scrolled at a
// third of the web's pace. 32 star tiles in the icon slots' tile space; 4 palette banks are the nebula's shades
// (navy, violet, teal, deep blue), picked per 8x8 cell from a smooth noise field, so the same tiles tint by region.
#define SKY_TILES 32
#define SKY_BANKS 4
static u8 sSkyBank0;

static int SkyNoise(int x, int y)                  // value noise, 0..255, period 8 cells
{
    int gx = x >> 3, gy = y >> 3, fx = x & 7, fy = y & 7;
    #define H(a, b) ((int)(TreeHash((u32)(((a) & 3) * 977 + ((b) & 3) * 131 + 7)) & 255))
    int a = H(gx, gy), b = H(gx + 1, gy), c = H(gx, gy + 1), d = H(gx + 1, gy + 1);
    #undef H
    int top = a * (8 - fx) + b * fx, bot = c * (8 - fx) + d * fx;
    return (top * (8 - fy) + bot * fy) / 64;
}

void Ui_SkyOn(void)
{
    static const u16 kSky[SKY_BANKS][2] = {          // nebula shade: darkest, lightest background colour
        { RGB15(1, 1, 3), RGB15(3, 4, 8) }, { RGB15(2, 1, 4), RGB15(4, 3, 9) },
        { RGB15(1, 2, 4), RGB15(2, 5, 8) }, { RGB15(1, 1, 4), RGB15(3, 4, 10) },
    };
    Ui_TreeReset();
    sSkyBank0 = sTreeBanks;
    for (int b = 0; b < SKY_BANKS && sTreeBanks < TREE_BANKS; b++) {
        u16 *pal = &sTreePal[sTreeBanks++ * 16];
        int r0 = kSky[b][0] & 31, g0 = (kSky[b][0] >> 5) & 31, b0 = (kSky[b][0] >> 10) & 31;
        int r1 = kSky[b][1] & 31, g1 = (kSky[b][1] >> 5) & 31, b1 = (kSky[b][1] >> 10) & 31;
        for (int k = 1; k <= 8; k++)                // 1..8: the background ramp
            pal[k] = RGB15(r0 + (r1 - r0) * (k - 1) / 7, g0 + (g1 - g0) * (k - 1) / 7, b0 + (b1 - b0) * (k - 1) / 7);
        pal[9] = RGB15(9, 10, 15);  pal[10] = RGB15(15, 16, 22);   // faint stars
        pal[11] = RGB15(22, 23, 28); pal[12] = RGB15(31, 31, 31);  // bright star, its core
        pal[13] = RGB15(29, 24, 14); pal[14] = RGB15(18, 22, 31);  // a gold one, a blue one
        pal[15] = RGB15(12, 13, 20);                                // a bright star's glints
    }
    static const u8 kBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    int t0 = sTreeN;
    for (int i = 0; i < SKY_TILES && sTreeN < TREE_TILES; i++) {
        u8 *t = &sTreeTile[sTreeN++ * 32];
        u8 px[64];
        for (int y = 0; y < 8; y++)                 // the dark ground: grainy, mostly shades 1..4
            for (int x = 0; x < 8; x++) {
                int g = (int)(TreeHash((u32)(i * 64 + y * 8 + x) * 2654435761u) & 63);
                px[y * 8 + x] = (u8)(1 + (g + kBayer[y & 3][x & 3] * 3) / 32);
            }
        u32 h = TreeHash((u32)i * 7919u + 3);
        int sx = (int)(h & 7), sy = (int)((h >> 3) & 7);
        if (i >= 10 && i < 22)                      // a faint star
            px[sy * 8 + sx] = (u8)(9 + (h >> 6 & 1));
        else if (i >= 22 && i < 26) {               // two faint stars
            px[sy * 8 + sx] = 10;
            px[((sy + 4) & 7) * 8 + ((sx + 3) & 7)] = 9;
        } else if (i >= 26) {                       // a bright star with glints (or a coloured one)
            int cx = 2 + (int)(h & 3), cy = 2 + (int)((h >> 2) & 3);
            px[cy * 8 + cx] = i == 30 ? 13 : i == 31 ? 14 : 12;
            px[cy * 8 + cx - 1] = px[cy * 8 + cx + 1] = 11;
            px[(cy - 1) * 8 + cx] = px[(cy + 1) * 8 + cx] = 11;
            if (cx >= 2) px[cy * 8 + cx - 2] = 15;
            if (cx <= 5) px[cy * 8 + cx + 2] = 15;
            if (cy >= 2) px[(cy - 2) * 8 + cx] = 15;
            if (cy <= 5) px[(cy + 2) * 8 + cx] = 15;
        }
        for (int k = 0; k < 32; k++)
            t[k] = (u8)(px[k * 2] | px[k * 2 + 1] << 4);
    }
    u16 *map = IconMap();
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            u32 h = TreeHash((u32)(x * 37 + y * 1013 + 11));
            int v = (int)(h % 100);                 // (few stars, bright ones 1 in 100: they read as nodes)
            int tile = v < 82 ? (int)(h >> 8) % 10 : v < 97 ? 10 + (int)(h >> 8) % 12 : v < 99 ? 22 + (int)(h >> 8) % 4
                     : 26 + (int)(h >> 8) % 6;
            int n = SkyNoise(x, y) + (int)((h >> 16) & 31) - 16;    // nebula patch, edges broken up a little
            int bank = n < 90 ? 0 : n < 140 ? 3 : n < 185 ? 1 : 2;
            map[y * 32 + x] = (u16)((ICON_TILE0 + t0 + tile) | (sSkyBank0 + ICON_PAL0 + bank) << 12);
        }
    sTreeDirty = true;
    bgSetPriority(sIconBg, 3);                      // under the sprites (prio 2), the text and the header ribbon
    Ui_SkyScroll(0, 0);
}

u8 gUiSkyX, gUiSkyY;                             // (as last set, for a bug report: the registers can't be read)
void Ui_SkyScroll(int x, int y)
{
    gUiSkyX = (u8)x;
    gUiSkyY = (u8)y;
    REG_BG2HOFS_SUB = (u16)(x & 255);
    REG_BG2VOFS_SUB = (u16)(y & 255);
}

void Ui_SkyOff(void)
{
    Ui_SkyScroll(0, 0);
    bgSetPriority(sIconBg, 1);
    Ui_IconsReset();
    sTreeDirty = false;                             // closed before the first V-blank (a boss's panel): its stars would land on the next page
}

static void TreeVblank(void)
{
    if (!sTreeDirty)
        return;
    if (sTreeN > sTreeUp) {
        DC_FlushRange(&sTreeTile[sTreeUp * 32], (sTreeN - sTreeUp) * 32);
        dmaCopy(&sTreeTile[sTreeUp * 32], (u8 *)BG_TILE_RAM_SUB(UI_TILE_BASE) + (ICON_TILE0 + sTreeUp) * 32,
                (sTreeN - sTreeUp) * 32);
        sTreeUp = sTreeN;
    }
    for (int b = 0; b < sTreeBanks; b++)
        for (int i = 1; i < 16; i++)
            BG_PALETTE_SUB[(ICON_PAL0 + b) * 16 + i] = sTreePal[b * 16 + i];
    for (int i = 0; i < ICON_SLOTS; i++)
        sSlotIcon[i] = 0xFFFFFFFF;                                      // their tiles are the backdrop's now
    sIconUpload = 0;
    sTreeDirty = false;
}

void Ui_DrawBack(void)
{
    Ui_Box(UI_BACK_X, UI_BACK_Y, 9, 4, gUi9_btn_acc3);
    Text_DrawCentered(UI_BACK_X * 8 + 36, UI_BACK_Y * 8 + 12, "Back", TC_WHITE);
}

bool Ui_InBack(int px, int py) { return Ui_In(px, py, UI_BACK_X * 8, UI_BACK_Y * 8, 72, 32); }

void Ui_HeaderDirty(void) { sHeaderDirty = true; }

// ---- the pages' shared pieces
void Ui_BackPill(void)
{
    Text_Pill(UI_BACKP_X, UI_BACKP_Y, UI_BACKP_W, 16, TC_CHIP_OFF, TC_RED);
    Text_DrawCentered(UI_BACKP_X + UI_BACKP_W / 2, UI_BACKP_Y + 2, "Back", TC_WHITE);
}

bool Ui_BackHit(const UiTouch *t)
{
    return t->down && Ui_In(t->x, t->y, UI_BACKP_X, UI_BACKP_Y - 2, UI_BACKP_W, 20);
}

void Ui_TabPill(int x, int y, int w, int h, const char *label, bool on)
{
    Text_Pill(x, y, w, h, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(x + w / 2, y + (h - 12) / 2, label, on ? TC_GREEN : TC_MUTED);
}

void Ui_DrawCatLabel(int cx, int y, int w, int tab, u8 col)
{
    // one look for the whole row: the glyph and name in the main font if every tab's fits, else the glyph full size
    // with the name small after it, else the glyph alone
    bool small = Text_IsSmall();
    Text_SetSmall(false);
    int gw = Text_Width(gInvTabGlyph[tab]), widest = 0, widestSmall = 0;
    for (int t = 0; t < INV_TABS; t++) {
        int n = Text_Width(gInvTabName[t]);
        widest = n > widest ? n : widest;
    }
    Text_SetSmall(true);
    for (int t = 0; t < INV_TABS; t++) {
        int n = Text_Width(gInvTabName[t]);
        widestSmall = n > widestSmall ? n : widestSmall;
    }
    int nameSmall = Text_Width(gInvTabName[tab]);
    Text_SetSmall(false);
    if (!small && gw + widest <= w) {
        char b[16];
        snprintf(b, sizeof b, "%s%s", gInvTabGlyph[tab], gInvTabName[tab]);
        Text_DrawCentered(cx, y, b, col);
    } else if (gw + 1 + widestSmall <= w) {
        int x = cx - (gw + 1 + nameSmall) / 2;
        int gy = small ? y - 3 : y;                 // (a small caller's y is the small line's)
        Text_Draw(x, gy, gInvTabGlyph[tab], col);
        Text_SetSmall(true);
        Text_Draw(x + gw + 1, gy + 4, gInvTabName[tab], col);
    } else {
        Text_DrawCentered(cx, small ? y - 3 : y, gInvTabGlyph[tab], col);
    }
    Text_SetSmall(small);
}

int Ui_NavTab(u16 nav, int cur, int n)
{
    return nav & KEY_RIGHT ? (cur + 1) % n : nav & KEY_LEFT ? (cur + n - 1) % n : -1;
}

#define SURE_FRAMES 180
static u32 sSureKey;
static u8 sSureT;
static bool sSureLapsed;

bool UiSure_On(u32 key) { return sSureT && sSureKey == key; }
bool UiSure_Any(void) { return sSureT != 0; }

bool UiSure_Tap(u32 key)
{
    bool yes = UiSure_On(key);
    sSureKey = key;
    sSureT = yes ? 0 : SURE_FRAMES;
    return yes;
}

bool UiSure_Lapsed(void)
{
    bool l = sSureLapsed;
    sSureLapsed = false;
    return l;
}

void UiSure_Clear(void)
{
    sSureT = 0;
    sSureLapsed = false;
}

// ---- toasts
static void ToastDrop(int i)
{
    memmove(&sTq[i], &sTq[i + 1], sizeof sTq[0] * (sTn - i - 1));
    sTn--;
    if (!i) {
        sTq[0].shown = 0;
        sHeaderDirty = true;
    }
}

static void ToastPush(const char *msg, u8 color, u16 frames, bool (*tap)(void), bool now)
{
#ifdef DEBUG_UIPERF
    if (sPerfToast)                 // the perf report keeps the chip
        return;
#endif
    static Toast t;
    if (gTest.on)                   // test runs only: a check reads its results from the log
        Log("toast: %s", msg);
    snprintf(t.msg, sizeof t.msg, "%s", msg);
    t.color = color;
    t.pri = color == TC_RED || color == TC_GOLD ? 2 : color == TC_WHITE || color == TC_MUTED ? 0 : 1;
    t.page = sInPage;
    t.frames = frames;
    {                               // a long one: up until its end has scrolled into view
        bool sm = Text_LineH() < TEXT_LINE_H;
        Text_SetSmall(false);
        int need = Text_FitFrames(228, t.msg);
        Text_SetSmall(sm);
        t.need = (u16)(need > 1200 ? 1200 : need);
        if (t.frames < t.need)
            t.frames = t.need;
    }
    t.shown = 0;
    t.at = sFrameN;
    t.tap = tap;
    sToastSeq++;
    sHeaderDirty = true;
    for (int i = tap ? sTn - 1 : -1; i >= 0; i--)       // one errand line at a time
        if (sTq[i].tap)
            ToastDrop(i);
    for (int i = 0; i < sTn; i++)                       // the same text: once (on show: its time starts over)
        if (!strcmp(sTq[i].msg, t.msg)) {
            sTq[i] = t;
            return;
        }
    Toast *cur = &sTq[0];
    if (now && sTn) {                                   // on show at once; the one it covers waits first
        if (sTn == TOAST_Q)
            sTn--;                                      // (the last one waiting goes)
        memmove(&sTq[1], &sTq[0], sizeof sTq[0] * sTn);
        sTq[1].shown = 0;
        sTn++;
        *cur = t;
        return;
    }
    if (!sTn || (sTn == 1 && t.page && cur->page && cur->at != t.at) ||    // a tap's answer replaces the last one's
        (t.pri == 2 && !cur->pri && cur->shown >= 30)) {                    // red / gold over white / muted
        *cur = t;
        if (!sTn)
            sTn = 1;
        return;
    }
    if (sTn == TOAST_Q) {                               // full: the oldest of the least important ones waiting goes
        u8 low = sTq[TOAST_Q - 1].pri;
        if (low > t.pri)
            return;
        int i = TOAST_Q - 1;
        while (i > 1 && sTq[i - 1].pri == low)
            i--;
        ToastDrop(i);
    }
    int at = sTn++;                                     // behind the waiting ones that matter as much
    while (at > 1 && sTq[at - 1].pri < t.pri) {
        sTq[at] = sTq[at - 1];
        at--;
    }
    sTq[at] = t;
}

static void ToastTick(void)
{
    if (!sTn)
        return;
    u16 end = sTq[0].frames;
    if (sTn > 1) {                                      // others wait: it goes after a second (a long one at half time)
        u16 cut = end >= 200 ? end / 2 : 60;
        if (cut < sTq[0].need)                          // never before it has all been read
            cut = sTq[0].need;
        if (end > cut)
            end = cut;
    }
    if (++sTq[0].shown >= end)
        ToastDrop(0);
}

void Ui_Toast(const char *msg, u8 color) { ToastPush(msg, color, TOAST_FRAMES, NULL, false); }
void Ui_ToastNow(const char *msg, u8 color) { ToastPush(msg, color, TOAST_FRAMES, NULL, true); }
void Ui_ToastFor(const char *msg, u8 color, u16 frames) { ToastPush(msg, color, frames, NULL, false); }
void Ui_ToastTap(const char *msg, u8 color, u16 frames, bool (*tap)(void)) { ToastPush(msg, color, frames, tap, false); }

void Ui_FormatShort(char *out, size_t n, unsigned long v)
{
    static const char kUnit[] = { 'K', 'M', 'B', 'T' };
    if (v < 10000) {
        Ui_FormatThousands(out, n, v);
        return;
    }
    unsigned long div = 1000;
    int u = 0;
    while (u < 3 && v >= div * 1000) {
        div *= 1000;
        u++;
    }
    unsigned long whole = v / div, tenth = (v % div) * 10 / div;
    if (whole >= 100 || tenth == 0)
        snprintf(out, n, "%lu%c", whole, kUnit[u]);
    else
        snprintf(out, n, "%lu.%lu%c", whole, tenth, kUnit[u]);
}

void Ui_FormatThousands(char *out, size_t n, unsigned long v)
{
    char tmp[16];
    int len = snprintf(tmp, sizeof tmp, "%lu", v);
    size_t o = 0;
    for (int i = 0; i < len && o + 1 < n; i++) {
        if (i && (len - i) % 3 == 0 && o + 2 < n)
            out[o++] = ',';
        out[o++] = tmp[i];
    }
    out[o] = 0;
}

// ------------------------------------------------------------------ header

// Header: map name, currency, status chip (or a toast). HP/MP/EXP live on the top HUD.
static int sTalkChipW;
static int sQuickX, sQuickW;       // the Quick chip beside the gathering chip (w 0 = not shown)
static int sSpotSkill = -1;         // header chip: the gathering spot the player stands on
static const char *const kSpotName[] = { "Ore vein", "Timber", "Herb patch", "Fishing spot", "Creature trail", "Farm plot" };
// a farm plot's Up, as the other spots' Quick chip: 1 = something ripe (a press harvests),
// 2 = an empty plot (holding Up plants), 0 = all growing (no chip)
static int FarmUp(void)
{
    int spot = Farm_SpotHere(), ripe = 0, empty = 0;
    if (spot < 0)
        return 0;
    for (int p = 0; p < FARM_BED; p++) {
        int crop;
        u32 left;
        u8 pct, st = Farm_State(spot, p, &crop, &left, &pct);
        ripe += st == PLOT_RIPE;
        empty += st == PLOT_EMPTY;
    }
    return ripe ? 1 : empty ? 2 : 0;
}

static const char *const kSpotVerb[] = { "mine", "chop", "pick", "fish", "track", "tend" };   // (not "dig")

// Auto-hunt supply box: while auto-hunt is on, the food / potion it will
// use next and how many are left, at the right of the chip row.
#define SUPPLY_X 200
#define CHIP_MAX_W (SUPPLY_X - 12)

// (beta B36) the stack the L key drinks, not auto-hunt's next pick (that flipped to any 1-2 pink
// drop picked up): L's own item, or for the Auto key the biggest HP stack
static u16 SupplyItem(void)
{
    bool ready;
    u16 item = gPlayer.hotItem[HOTITEM_L];
    // L's item
    // run out showed x0 while the key and auto-hunt drank the rest of the bag: what the key drinks instead, else the
    // biggest HP stack
    if (item != ITEM_AUTO && item < ITEM_COUNT && !Inv_Count(item)) {
        item = Player_KeyItem(HOTITEM_L, &ready);
        if (item < ITEM_COUNT && !Inv_Count(item))
            item = ITEM_NONE;
    }
    if (item == ITEM_AUTO || item == ITEM_NONE || item >= ITEM_COUNT) {
        item = ITEM_NONE;
        u32 most = 0;
        for (int s = 0; s < gInv.capacity[ITYPE_USE]; s++) {
            const ItemStack *st = &gInv.slot[ITYPE_USE][s];
            if (st->item != ITEM_EMPTY && st->count > most &&
                (gItems[st->item].use->useHp > 0 || gItems[st->item].use->useHpPct > 0))
                item = st->item, most = st->count;
        }
    }
    return item;
}

static void DrawSupply(void)
{
    char b[12];
    if (!gAutoHunt.enabled) {
        SubGfx_QuickSlot(0, ITEM_NONE, 0, 0);
        return;
    }
    u16 item = SupplyItem();
    Text_Pill(SUPPLY_X, 20, 50, 16, TC_CHIP_OFF, item == ITEM_NONE ? TC_RED : TC_CHIP_EDGE);
    if (item == ITEM_NONE) {
        SubGfx_QuickSlot(0, ITEM_NONE, 0, 0);
        Text_DrawCentered(SUPPLY_X + 25, 22, "No food", TC_RED);
        return;
    }
    u32 n = Inv_Count(item);
    SubGfx_QuickSlot(0, item, SUPPLY_X + 3, 20);
    snprintf(b, sizeof b, "x%lu", (unsigned long)(n > 999 ? 999 : n));
    Text_DrawRight(SUPPLY_X + 46, 22, b, n <= 5 ? TC_RED : TC_WHITE);
}

// Manual play: the hot-bar preset picker, 1 2 3, where auto-hunt shows its food.
#define PICK_STEP 17
// (beta B37) with auto-hunt on, the presets sit left of the food chip (they used to give way to it).
// Unattended (the AFK chip) they step aside again: its longer text needs the room.
static inline bool PresetsShown(void) { return !(gAutoHunt.enabled && AutoHunt_Unattended()); }
static inline int PresetX(void)
{
    return gAutoHunt.enabled && PresetsShown() ? SUPPLY_X - HOTBAR_PRESETS * PICK_STEP - 2 : SUPPLY_X;
}
static inline int ChipMaxW(void) { return PresetX() - 12; }      // the left chip ends before the presets
// (subtle Flyff / WoW polish) the header's chips raised: a light line inside the top, a dark one
// along the bottom and right, a drop shadow (the header's light-on-navy ink)
static void Chip(int x, int y, int w, int h, u8 fill, u8 edge, bool shadow)
{
    Text_PillBevel(x, y, w, h, fill, edge, fill == TC_CHIP_ON ? TC_GREEN : TC_MUTED, TC_CHIP_EDGE,
                   shadow ? TC_SHADOW : TEXT_NO_SHADOW);
}
static void DrawHotbars(void)
{
    if (!PresetsShown())
        return;
    char b[2] = { 0, 0 };
    int x0 = PresetX();
    for (int n = 0; n < HOTBAR_PRESETS; n++) {      // green: the loadout that is on; gold: the bar in use (the
        bool on = Loadout_On() == n, bar = gPlayer.hotbar == n;   // same, but for a bar changed in a fight)
        Chip(x0 + n * PICK_STEP, 20, PICK_STEP - 2, 16, on ? TC_CHIP_ON : TC_CHIP_OFF, bar ? TC_GOLD : TC_CHIP_EDGE, false);
        b[0] = (char)('1' + n);
        Text_DrawCentered(x0 + n * PICK_STEP + (PICK_STEP - 2) / 2, 22, b, bar ? TC_GOLD : TC_MUTED);
    }
}

static void Fit(char *s, int w)
{
    while (Text_Width(s) > w && strlen(s) > 1)
        s[strlen(s) - 1] = 0;
}

static int sAutoChipW = CHIP_MAX_W;     // the auto chip as drawn: only it toggles auto (QA)

#define BOSS_CHIP_X 8
#define BOSS_CHIP_W 36
// the meso total's middle on row 1 (as HdrRow1 lays it out): the Bag's sale coins land there (they flew
// to a fixed x 232, the Grist star)
int Ui_MesoX(void)
{
    char buf[24], num[20];
    snprintf(buf, sizeof buf, "%lu", (unsigned long)gPlayer.grist);
    int gx = 246 - Text_Width(buf) - 10;
    Ui_FormatShort(num, sizeof num, gPlayer.meso);
    char mb[24];
    snprintf(mb, sizeof mb, "\x80 %s", num);
    return gx - 6 - Text_Width(mb) / 2;
}

static void HdrRow1(void)                       // meso, Grist, the zone, the Boss chip (y 4-19)
{
    char buf[48], num[20];
    // meso (short: 12.3K / 4.5M / 1.2B) + Grist, the blue star (full amounts in shops / other pages)
    Ui_FormatShort(num, sizeof num, gPlayer.meso);
    snprintf(buf, sizeof buf, "%lu", (unsigned long)gPlayer.grist);
    int gx = 246 - Text_Width(buf);
    Text_Draw(gx, 5, buf, TC_WHITE);
    gx -= 10;
    Text_Draw(gx, 5, "\x82", TC_RARE);
    Text_Draw(gx, 5, "\x83", TC_WHITE);
    char mb[24];
    snprintf(mb, sizeof mb, "\x80 %s", num);
    Text_DrawRight(gx - 6, 5, mb, TC_GOLD);

    // the zone name gets what's left (long ones, e.g. "The Rootworn Cellars: Treasure Room", are clipped
    // instead of running into the meso)
    int boss = BossFight_CanOpen() ? BOSS_CHIP_W + 4 : 0;   // a boss fight's panel is away: the way back
    if (boss) {                                             // (this row: toasts take the other)
        Text_Pill(BOSS_CHIP_X, 4, BOSS_CHIP_W, 14, TC_CHIP_OFF, TC_RED);
        Text_DrawCentered(BOSS_CHIP_X + BOSS_CHIP_W / 2, 5, "Boss", TC_RED);
    }
    int room = gx - 6 - Text_Width(mb) - 8 - 10 - boss;
    const char *name = gLevel.info ? gLevel.info->name : "";
    bool town = gLevel.info && gLevel.info->town;
    int tw = town ? Text_Width("\x81 Town") + 4 : 0;
    if (town && Text_Width(name) + tw > room)
        town = false, tw = 0;                       // no room for the tag: the name matters more
    bool small = boss && Text_Width(name) > room - tw;      // beside the Boss chip: the small font before a cut name
    Text_SetSmall(small);
    int nx = Text_DrawFit(10 + boss, small ? 8 : 5, room - tw, name, TC_GOLD);
    Text_SetSmall(false);
    if (town)
        Text_Draw(nx + 4, 5, "\x81 Town", TC_MUTED);
}

static void HdrLeft(void)                       // the left chip of row 2 (x 6 .. PresetX() - 4, y 20-35), a toast over it
{
    char buf[48];
    sQuickW = 0;
    const NpcData *npc = Npc_Talking() || Scene_Active() ? NULL : Npc_NearData();
    if (npc) {
        // Up talks (A attacks), except in a doorway, where Up takes the door (main.c): then no "[Up]"
        // (Peridot's grocer stands by the Pantheon's door; "[Up] Talk to Grocer Hilde" went to the Pantheon).
        // The chip still talks when tapped.
        bool door = Portal_At();
        snprintf(buf, sizeof buf, door ? "Talk to %s" : GLY_UP " Talk to %s", npc->name);
        if (Text_Width(buf) > ChipMaxW() - 12)     // a long name: "[Up] Thessaly the Hedge-Druid", not "...the Hedg"
            snprintf(buf, sizeof buf, door ? "%s" : GLY_UP " %s", npc->name);
        Fit(buf, ChipMaxW() - 12);
        sTalkChipW = Text_Width(buf) + 12;
        Chip(8, 21, sTalkChipW, 14, TC_CHIP_ON, TC_CHIP_EDGE, true);
        Text_Draw(14, 22, buf, TC_GOLD);
    } else if ((sSpotSkill = !Npc_Talking() && !Scene_Active() && Node_Near() >= 0 ? Node_Skill(gNodeSpots[Node_Near()].type) : -1) >= 0) {
        u8 type = gNodeSpots[Node_Near()].type;
        int fu = type == NODE_FARM ? FarmUp() : 0;   // a farm plot: Harvest / Plant, like Quick
        bool quick = Quick_Is((u8)sSpotSkill) || fu;    // and the quick gather beside it
        const char *ql = fu == 1 ? (gAutoHunt.enabled ? "Harvest" : GLY_UP " Harvest") :
                         fu == 2 ? (gAutoHunt.enabled ? "Plant" : "Hold " GLY_UP " Plant") :
                         gAutoHunt.enabled ? "Quick" : GLY_UP " Quick";
        int qw = quick ? Text_Width(ql) + 12 : 0, max = ChipMaxW() - (quick ? qw + 4 : 0);
        snprintf(buf, sizeof buf, "%s (%s)", kSpotVerb[type], kSpotName[type]);   // touch gathers; A swings
        if (Text_Width(buf) > max - 12)              // (beta B74) clear of the presets: the verb alone
            snprintf(buf, sizeof buf, "%s", kSpotVerb[type]);
        Fit(buf, max - 12);
        sTalkChipW = Text_Width(buf) + 12;
        if (quick) {
            sQuickX = 8 + sTalkChipW + 4;
            sQuickW = qw;
            Chip(sQuickX, 21, qw, 14, TC_CHIP_OFF, TC_CHIP_EDGE, true);
            Text_Draw(sQuickX + 6, 22, ql, TC_WHITE);
            if (Quick_Active())                      // how far it has come
                Text_FillRect(sQuickX + 3, 32, (qw - 6) * Quick_Pct() / 100, 2, TC_GREEN);
        }
        Chip(8, 21, sTalkChipW, 14, TC_CHIP_ON, TC_GOLD, true);
        Text_Draw(14, 22, buf, TC_GOLD);
    } else if (gAutoHunt.enabled && AutoHunt_Unattended()) {
        // nobody has touched the DS for a while (docs/DROPS.md AFK loot is the full rate, so the
        // chip no longer shows a loot %). Dim, not loud; any button brings back the green chip.
        char exph[20];
        Ui_FormatShort(exph, sizeof exph, AutoHunt_ExpPerHour());
        snprintf(buf, sizeof buf, "AFK \x81 %s EXP/h", AutoHunt_ExpPerHour() ? exph : "--");
        Fit(buf, ChipMaxW() - 12);
        sAutoChipW = Text_Width(buf) + 12;
        Chip(8, 21, sAutoChipW, 14, TC_CHIP_OFF, TC_CHIP_EDGE, true);
        Text_Draw(14, 22, buf, TC_MUTED);
    } else if (gAutoHunt.enabled) {
        char exph[20];
        Ui_FormatThousands(exph, sizeof exph, AutoHunt_ExpPerHour());
        snprintf(buf, sizeof buf, "AUTO \x81 %s EXP/h", AutoHunt_ExpPerHour() ? exph : "--");
        if (Text_Width(buf) > ChipMaxW() - 12) {      // room for the presets: "116.8K" for "116,799"
            Ui_FormatShort(exph, sizeof exph, AutoHunt_ExpPerHour());
            snprintf(buf, sizeof buf, "AUTO \x81 %s EXP/h", AutoHunt_ExpPerHour() ? exph : "--");
            Fit(buf, ChipMaxW() - 12);
        }
        sAutoChipW = Text_Width(buf) + 12;
        Chip(8, 21, sAutoChipW, 14, TC_CHIP_ON, TC_CHIP_EDGE, true);
        Text_Draw(14, 22, buf, TC_GREEN);
    } else {
        const char *s = "Auto-hunt: off";            // (beta B12: facts only, no coaching)
        sAutoChipW = Text_Width(s) + 12;
        Chip(8, 21, sAutoChipW, 14, TC_CHIP_OFF, TC_CHIP_EDGE, true);
        Text_Draw(14, 22, s, TC_MUTED);
    }
    // the damage meter
    // (dps.c, the last 10 s) beside the left chip while there is damage in its window, when it fits before the presets
    if (Dps_Total() > 0) {
        int end = sQuickW ? sQuickX + sQuickW : (npc || sSpotSkill >= 0) ? 8 + sTalkChipW : 8 + sAutoChipW;
        char n[16];
        Ui_FormatThousands(n, sizeof n, (u32)Dps_PerSec());
        snprintf(buf, sizeof buf, "DPS %s", n);
        if (Text_Width(buf) + 12 > PresetX() - 4 - (end + 4)) {
            Ui_FormatShort(n, sizeof n, (u32)Dps_PerSec());
            snprintf(buf, sizeof buf, "DPS %s", n);
        }
        int w = Text_Width(buf) + 12, x = end + 4;
        if (x + w <= PresetX() - 4) {
            Chip(x, 21, w, 14, TC_CHIP_OFF, TC_CHIP_EDGE, true);
            Text_Draw(x + 6, 22, buf, TC_GOLD);
        }
    }
}

static bool ToastLong(void)                     // a toast too long for the left chip: it takes the whole row (HdrToast)
{
    if (!sTn)
        return false;
    int w = Text_Width(sTq[0].msg) + 12;
    return 8 + (w > 240 ? 240 : w) > PresetX() - 3;
}

static void HdrToast(void)
{
    if (sTn) {                                      // a toast over the left chip (the whole row when it is long: the quick
        const Toast *t = &sTq[0];                   // slots step aside); the chips under it still take a tap
        sToastW = Text_Width(t->msg) + 12;
        if (sToastW > 240)
            sToastW = 240;
        int x1 = PresetX() - 3;
        if (8 + sToastW > x1) {
            x1 = 250;
            SubGfx_HideQuick();
        }
        Text_FillRect(6, 20, x1 - 6, 16, TC_CLEAR);
        Chip(8, 21, sToastW, 14, TC_CHIP_OFF, TC_CHIP_EDGE, true);
        Text_DrawFit(14, 22, 228, t->msg, t->color);    // long ones (chatter) scroll in the chip
    }
}

// (perf) the header's three parts, by what they show: the 15-frame refresh redraws only the parts that
// changed (a whole redraw was ~5 ms a quarter second while hunting, the EXP/h chip alone moving)
static u32 Mix(u32 h, u32 v) { return (h ^ v) * 16777619u; }
static u32 Row1Sig(void)
{
    u32 h = Mix(Mix(2166136261u, (u32)gPlayer.meso), (u32)gPlayer.grist);
    return Mix(Mix(h, (u32)gLevel.info), BossFight_CanOpen());
}
static u32 LeftSig(void)
{
    const NpcData *npc = Npc_Talking() || Scene_Active() ? NULL : Npc_NearData();
    u32 h = Mix(Mix(Mix(2166136261u, (u32)npc), npc ? Portal_At() : 0), Npc_Talking() * 2u + Scene_Active());
    int nn = Node_Near();
    h = Mix(h, (u32)nn);
    if (nn >= 0) {
        int sk = Node_Skill(gNodeSpots[nn].type);
        h = Mix(Mix(Mix(Mix(h, gNodeSpots[nn].type), sk >= 0 && Quick_Is((u8)sk)), Quick_Active()), (u32)Quick_Pct());
        if (gNodeSpots[nn].type == NODE_FARM)
            h = Mix(h, (u32)FarmUp());
    }
    h = Mix(Mix(Mix(Mix(h, gAutoHunt.enabled), AutoHunt_Unattended()), AutoHunt_ExpPerHour()), (u32)PresetX());
    h = Mix(h, (u32)Dps_PerSec() * 2u + (Dps_Total() > 0));   // the DPS chip
    h = Mix(h, sTn);
    if (sTn) {
        for (const char *c = sTq[0].msg; *c; c++)
            h = Mix(h, (u8)*c);
        h = Mix(h, sTq[0].color);
    }
    return h;
}
static u32 RightSig(void)
{
    u32 h = Mix(Mix(Mix(2166136261u, gAutoHunt.enabled), PresetsShown()), (u32)PresetX());
    h = Mix(Mix(h, gPlayer.hotbar), (u32)(Loadout_On() + 1));
    if (gAutoHunt.enabled) {
        u16 item = SupplyItem();
        h = Mix(Mix(h, item), item == ITEM_NONE ? 0 : Inv_Count(item));
    }
    return h;
}
static u32 sHdrSig[3];
static int sHdrPx;
static bool sHdrLong;
static u8 sHdrFull;                             // refreshes since the last whole redraw

static void DrawHeader(void)
{
    Text_FillRect(6, 4, 244, HEADER_H * 8 - 8, TC_CLEAR);
    HdrRow1();
    HdrLeft();
    DrawSupply();
    DrawHotbars();
    HdrToast();
    sHdrSig[0] = Row1Sig();
    sHdrSig[1] = LeftSig();
    sHdrSig[2] = RightSig();
    sHdrPx = PresetX();
    sHdrLong = ToastLong();
    sHdrFull = 0;
    sHeaderDirty = false;
}

// the 15-frame refresh: a part is redrawn only when what it shows changed; the whole header when asked (sHeaderDirty),
// when the row's layout moves (the presets, a long toast) and every 2 s (anything drawn over it comes back)
static void HeaderTick(void)
{
    if (sHeaderDirty || ++sHdrFull >= 8 || PresetX() != sHdrPx || sHdrLong || ToastLong()) {
        DrawHeader();
        return;
    }
    u32 r1 = Row1Sig(), l = LeftSig(), r = RightSig();
    if (r1 != sHdrSig[0]) {
        Text_FillRect(6, 4, 244, 16, TC_CLEAR);
        HdrRow1();
        sHdrSig[0] = r1;
    }
    if (l != sHdrSig[1]) {
        Text_FillRect(6, 20, PresetX() - 6, 16, TC_CLEAR);
        HdrLeft();
        HdrToast();
        sHdrSig[1] = l;
    }
    if (r != sHdrSig[2]) {
        Text_FillRect(PresetX(), 20, 250 - PresetX(), 16, TC_CLEAR);
        DrawSupply();
        DrawHotbars();
        sHdrSig[2] = r;
    }
}

// ------------------------------------------------------------------ home

static s8 sCursor = -1;                  // home D-pad cursor (menu mode); -1 = not shown

#ifdef UI_HOME_GRID
// The old journal home (until; build with EXTRA_CFLAGS=-DUI_HOME_GRID): a 5x2 grid of stamped icons.
// 5x2 grid of stamped icons (Auto / Options are the last two).
#define GRID_COLS 5
static void ButtonIconTile(int i, int *tx, int *ty)
{
    *tx = 2 + (i % GRID_COLS) * 6;
    *ty = 7 + (i / GRID_COLS) * 8;
}

static void ButtonRect(int i, int *x, int *y, int *w, int *h)    // px, touch area
{
    int tx, ty;
    ButtonIconTile(i, &tx, &ty);
    *x = tx * 8 - 8; *y = ty * 8 - 4; *w = 48; *h = 52;
}

static u8 RingColor(int i, bool down)
{
    if (down)
        return TC_GOLD;
    return i == BTN_AUTO && gAutoHunt.enabled ? TC_GREEN : TC_CHIP_EDGE;
}

static void DrawButton(int i, bool down)
{
    int tx, ty;
    ButtonIconTile(i, &tx, &ty);
    int cx = tx * 8 + 16, cy = ty * 8 + 16;
    Text_Ring(cx, cy, 17, RingColor(i, down));       // ink-stamp ring around the icon
    Text_Ring(cx, cy, 18, down ? TC_GOLD : TC_CELL);
    Ui_DrawIcon(sButtons[i].icon, tx, ty, down ? UI_TONE_GLOW : UI_TONE_NORMAL);
}

static void DrawButtonLabel(int i)
{
    int tx, ty;
    ButtonIconTile(i, &tx, &ty);
    const char *label = sButtons[i].label;
    u8 col = TC_WHITE;
    if (i == BTN_AUTO) {
        label = gAutoHunt.enabled ? "Auto ON" : "Auto";
        col = gAutoHunt.enabled ? TC_GREEN : TC_WHITE;
        DrawButton(i, false);
    }
    int cx = tx * 8 + 16, y = ty * 8 + 37;
    Text_FillRect(cx - 24, y, 48, 12, TC_CLEAR);
    Text_DrawCentered(cx, y, label, col);
}

static void DrawHome(void)
{
    Ui_PagePanel();
    for (int i = 0; i < BTN_COUNT; i++) {
        DrawButton(i, false);
        DrawButtonLabel(i);
    }
}

static void HomeClose(void) {}
static void HomeTick(void) {}
static void HomeNav(u16 nav)
{
    int old = sCursor, c = sCursor < 0 ? 0 : sCursor;
    if (sCursor >= 0) {
        int col = c % GRID_COLS, row = c / GRID_COLS, rows = (BTN_COUNT + GRID_COLS - 1) / GRID_COLS;
        if (nav & KEY_LEFT)  col = (col + GRID_COLS - 1) % GRID_COLS;
        if (nav & KEY_RIGHT) col = (col + 1) % GRID_COLS;
        if (nav & KEY_UP)    row = (row + rows - 1) % rows;
        if (nav & KEY_DOWN)  row = (row + 1) % rows;
        c = row * GRID_COLS + col;
        if (c >= BTN_COUNT) c = BTN_COUNT - 1;
    }
    sCursor = (s8)c;
    if (old >= 0 && old != c)
        DrawButton(old, false);
    DrawButton(c, true);
}
#define HUB_ITEMS BTN_COUNT
#else
// The Adventurer's Hub
// (the options are compared in docs/UI_MAIN_MENU.md). A guild-hall
// desk (tools/ui_backdrops.py "home"): the quest tracker scroll on top (tap: the Quests page), eight cards with
// full-colour icons (sprites) and live badges like an MMO's menu (quests ready to hand in, SP / talent points to
// spend, a full bag tab), and the dock: Auto-hunt and Save & Options. One tap opens a page; the D-pad moves a gold
// frame (tracker / cards / dock) and A opens. Positions must match the art (HUB_* in ui_backdrops.py).
#define BTN_TRACK  BTN_COUNT                     // the tracker scroll (opens Quests)
#define HUB_ITEMS  (BTN_COUNT + 1)
static const u8 kHubCardX[4] = { 8, 69, 130, 191 };
static const u8 kHubCardY[2] = { 68, 117 };
#define HUB_CARD_W 57
#define HUB_CARD_H 46
#define HUB_TRACK_X 6
#define HUB_TRACK_Y 43
#define HUB_TRACK_W 244
#define HUB_TRACK_H 22
#define HUB_DOCK_Y 168
#define HUB_DOCK_H 22
static const u8 kHubDockX[2] = { 8, 160 }, kHubDockW[2] = { 146, 88 };
static bool sHubArt;                             // the backdrop loaded (else the parchment + ink frames)
static u32 sHubSig;                              // what the badges / tracker last showed

static void ButtonRect(int i, int *x, int *y, int *w, int *h)    // px, touch area
{
    if (i < 8) {
        *x = kHubCardX[i % 4]; *y = kHubCardY[i / 4]; *w = HUB_CARD_W; *h = HUB_CARD_H;
    } else if (i == BTN_TRACK) {
        *x = HUB_TRACK_X; *y = HUB_TRACK_Y; *w = HUB_TRACK_W; *h = HUB_TRACK_H;
    } else {
        int k = i == BTN_AUTO ? 0 : 1;
        *x = kHubDockX[k]; *y = HUB_DOCK_Y; *w = kHubDockW[k]; *h = HUB_DOCK_H;
    }
}

static void Frame(int x, int y, int w, int h, u8 c)
{
    Text_Line(x, y, x + w - 1, y, c);
    Text_Line(x, y + h - 1, x + w - 1, y + h - 1, c);
    Text_Line(x, y, x, y + h - 1, c);
    Text_Line(x + w - 1, y, x + w - 1, y + h - 1, c);
}

static void Disc(int cx, int cy, int r, u8 c)
{
    for (int dy = -r; dy <= r; dy++) {
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dy * dy <= r * r + r)
            dx++;
        Text_FillRect(cx - dx, cy + dy, 2 * dx + 1, 1, c);
    }
}

// the cursor / pressed frame: two gold lines just outside the item (the art's own edge stays)
static void DrawButton(int i, bool down)
{
    int x, y, w, h;
    ButtonRect(i, &x, &y, &w, &h);
    Frame(x - 1, y - 1, w + 2, h + 2, down ? TC_GOLD : TC_CLEAR);
    Frame(x - 2, y - 2, w + 4, h + 4, down ? TC_LEGEND : TC_CLEAR);   // (the ink palette's brightest orange)
    if (!sHubArt && !down)                       // no art: an ink frame stands in for the card
        Frame(x - 1, y - 1, w + 2, h + 2, TC_CHIP_EDGE);
    if (i < 8)
        SubGfx_TreeIconPx((u8)i, (u8)(UI_ICON_HUB_MAP + i), x + (HUB_CARD_W - 32) / 2, y + 1,
                          down ? TREE_TONE_GLOW : TREE_TONE_NORMAL, 2, 32, true);
}

static int QuestsReady(void)
{
    int n = 0;
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuest.state[q] == QS_ACTIVE && Quest_Ready(q))
            n++;
    return n;
}

static int TrackedQuest(void) { return Quest_Tracked(); }

// the main quest, when the tracker is on a side quest: its second line takes turns with it, a few seconds each
#define MAIN_TURN 240
static int HubMainTurn(int q)
{
    int m = q >= 0 ? Quest_MainNow() : -1;
    return m >= 0 && m != q && gQuests[q].type != QTYPE_MAIN && !gQuests[q].autoStart &&   // (not over the on-ramp)
           (sFrameN / MAIN_TURN) & 1 ? m : -1;
}

static bool BagFull(void)
{
    for (int t = 0; t < ITYPE_COUNT; t++)
        if (gInv.capacity[t] && Inv_Used((u8)t) >= gInv.capacity[t])
            return true;
    return false;
}

// a badge's text for card i ("" = none): red = something to do, green = points to spend
static const char *Badge(int i, char *b, size_t n, u8 *col)
{
    *col = TC_RED;
    b[0] = 0;
    if (i == 1) {                                // Quests: ready to hand in
        int r = QuestsReady();
        if (r) snprintf(b, n, "%d", r > 9 ? 9 : r);
    } else if (i == 4) {                         // Skills: SP + talent points to spend
        unsigned p = Skill_SpFree() + Talent_Left();
        if (p) snprintf(b, n, "%u", p > 99 ? 99 : p);
        *col = TC_GREEN;
    } else if (i == 2) {                         // Bag: a tab is full
        if (BagFull()) snprintf(b, n, "!");
    } else if (i == 7) {                         // Journal: a feat done, its reward not taken
        if (Ach_Unclaimed()) snprintf(b, n, "!");
    }
    return b;
}

static char sBadgeTxt[8][4];                    // what each card's badge last showed (redraw only a changed one)
static u8 sBadgeCol[8];

static void DrawBadge(int i, bool force)
{
    char b[8];
    u8 col;
    Badge(i, b, sizeof b, &col);
    if (!force && sBadgeCol[i] == col && !strncmp(sBadgeTxt[i], b, sizeof sBadgeTxt[i]))
        return;
    snprintf(sBadgeTxt[i], sizeof sBadgeTxt[i], "%s", b);
    sBadgeCol[i] = col;
    int x, y, w, h;
    ButtonRect(i, &x, &y, &w, &h);
    int bx = x + w - 9, by = y + 8;
    Text_FillRect(bx - 22, by - 7, 31, 15, TC_CLEAR);   // (inside the card: its frame lines are outside it)
    if (!*b)
        return;
    int bw = Text_Width(b);
    if (bw <= 7) {                               // one glyph: a round dot
        Disc(bx, by, 6, TC_CHIP_EDGE);
        Disc(bx, by, 5, col);
    } else {                                     // two digits: a pill, its right end on the dot's
        int pw = bw + 8;
        Text_Pill(bx + 7 - pw, by - 6, pw, 13, col, TC_CHIP_EDGE);
        bx = bx + 7 - pw / 2;
    }
    Text_Draw(bx - bw / 2, by - 6, b, TC_CELL);
}

void Ui_TrackPin(int x, int y, bool turnin, u8 edge, u8 ink)
{
    Text_Pill(x, y, 9, 10, TC_BLUE, edge);
    Text_FillRect(x + 4, y + 10, 1, 1, edge);                // the tail
    const char *g = turnin ? "?" : "!";
    Text_SetSmall(true);
    Text_DrawPlainCentered(x + 5, y + 2, g, ink);
    if (!turnin)
        Text_DrawPlainCentered(x + 4, y + 2, g, ink);        // (two wide)
    Text_SetSmall(false);
}

#define TRACK_ICON_SLOT 9    // SubGfx tree-icon slot (the hub's cards use 0..7)
static void DrawTracker(void)
{
    char b[96];
    int x = HUB_TRACK_X + 10, y = HUB_TRACK_Y + 1, right = HUB_TRACK_X + HUB_TRACK_W - 10;
    Text_FillRect(HUB_TRACK_X + 6, HUB_TRACK_Y + 1, HUB_TRACK_W - 12, HUB_TRACK_H - 2, TC_CLEAR);
    // (the strand's swags hang over the tracker's top: only their pixels in the rows just cleared)
    Festive_DrawHubRows(HUB_TRACK_Y + 1, HUB_TRACK_Y + HUB_TRACK_H - 1);
    // the daily count, right
    if (!gDaily.day || !Onramp_Told(ONRAMP_DAILY))      // a new hero: from Lv 5, once told of it (onramp.c)
        b[0] = 0;                                       // (UI sweep) no task rolled yet: no tag ("Daily -")
    else if (gDaily.done)
        snprintf(b, sizeof b, "Daily done");
    else
        snprintf(b, sizeof b, "Daily %u/%u", gDaily.progress, Daily_N());
    Text_SetSmall(true);
    int dw = Text_Width(b);
    Text_Draw(right - dw, y + 5, b, gDaily.done ? TC_GREEN : TC_RED);   // (+3 met the festive swags)
    Text_SetSmall(false);
    int q = TrackedQuest(), room = right - dw - 8 - x;
    // the quest's type icon before its name (ui_icons.json "quest"); the name moves right of it
    int shown = q >= 0 ? q : -1, at0 = -1, offer = q < 0 ? Quest_NextOffer(&at0) : -1;
    if (shown < 0)
        shown = offer;
    SubGfx_TreeIconPx(TRACK_ICON_SLOT, shown >= 0 ? Quest_TypeIcon(shown) : 0, x, y + 3,
                      q >= 0 ? TREE_TONE_NORMAL : TREE_TONE_DIM, 1, 8, shown >= 0);
    if (shown >= 0) {                                    // both lines start right of it
        room -= 11;
        x += 11;
    }
    if (q < 0) {
        int at, o = Quest_NextOffer(&at);               // nothing taken: who offers one
        if (o < 0) {
            Text_DrawEllipsis(x, y, room, "No quests yet", TC_MUTED);   // (where to find them: the Quests tip)
            return;
        }
        int here = gLevel.info ? (int)(gLevel.info - gLevels) : -1;
        Text_SetSmall(true);
        if (at != here)
            snprintf(b, sizeof b, "Offered by %s at %s", gNpcs[Quest_GiverNpc(o)].name, gLevels[at].name);
        else
            snprintf(b, sizeof b, "Offered by %s", gNpcs[Quest_GiverNpc(o)].name);
        Text_DrawEllipsis(x, y + 12, right - x, b, TC_WHITE);
        Text_SetSmall(false);
        Text_DrawFit(x, y, room, gQuests[o].name, TC_MUTED);   // (after the line under it: drawing that stops a scroll)
        return;
    }
    bool ready = Quest_Ready(q);
    Ui_TrackPin(x, y + 1, ready, TC_CHIP_EDGE, TC_CELL);          // its pin: the one on the maps
    Text_SetSmall(true);
    int m = HubMainTurn(q);
    if (m >= 0) {                                    // its turn: the main quest, "Main: <name>" + level
        int mx = Text_Draw(x, y + 12, "Main: ", TC_GOLD), lw = 0;
        bool active = gQuest.state[m] == QS_ACTIVE, locked = !active && gPlayer.level < gQuests[m].lv;
        if (locked || !active) {
            if (locked)
                snprintf(b, sizeof b, "Lv %u", gQuests[m].lv);
            else
                snprintf(b, sizeof b, "Not taken");
            lw = Text_Width(b);
            Text_Draw(right - lw, y + 12, b, locked ? TC_RED : TC_MUTED);
        }
        Text_DrawFit(mx, y + 12, right - mx - (lw ? lw + 6 : 0), gQuests[m].name,
                          active && Quest_Ready(m) ? TC_GOLD : TC_WHITE);
        Text_SetSmall(false);
        Text_DrawFit(x + 12, y, room - 12, gQuests[q].name, ready ? TC_GOLD : TC_WHITE);   // (scrolls, was cut)
        return;
    }
    // (newplayer lane) and where: "Done! Take it to Fisherman Holt" left a new player walking the
    // streets of Peridot; now "... at Harbour Pier" when it's somewhere else
    int here = gLevel.info ? (int)(gLevel.info - gLevels) : -1, to = Quest_TargetLevel(q);
    const char *where = to >= 0 && to != here ? gLevels[to].name : NULL;
    if (ready && !gNpcs[Quest_HandInNpc(q)].vision) {
        bool did = gQuests[q].goalCount != 0;               // only an errand: nothing was "done"
        snprintf(b, sizeof b, where ? "%s %s at %s" : "%s %s", did ? "Done! Take it to" : "Report to",
                 gNpcs[Quest_HandInNpc(q)].name, where);
        Text_DrawEllipsis(x, y + 12, right - x, b, did ? TC_GREEN : TC_WHITE);
    } else {
        const QuestDef *d = &gQuests[q];
        int g = Quest_NextGoal(q);                       // the first goal not met yet (the dungeon before its boss)
        if (g < 0)
            g = d->goalCount - 1;
        const QuestGoal *goal = &gQuestGoals[d->goalFirst + g];
        if (goal->kind == QGOAL_ITEM) {                  // (an item goal's text is a link: the plain name here)
            int have = Quest_Have(q, g);
            snprintf(b, sizeof b, "%s %d/%u", gItems[goal->target].name, have > goal->n ? goal->n : have, goal->n);
        } else {
            Quest_GoalText(q, g, b, sizeof b);
        }
        if (where && goal->kind != QGOAL_VISIT && goal->kind != QGOAL_USE &&   // (those name their zone already, and a
            !(goal->kind == QGOAL_SONG && goal->where != QCAP_ANYWHERE)) {      // song with a town:)
            size_t len = strlen(b);   // a dungeon: its door's zone ("The Rootworn Cellars floor 3 (Oakhaven Meadow)")
            snprintf(b + len, sizeof b - len, goal->kind == QGOAL_DUNGEON ? " (%s)" : " in %s", where);
        }
        int more = Quest_ActiveCount() - 1, mw = 0;
        if (more > 0) {
            char m[24];
            snprintf(m, sizeof m, "+%d more", more);
            mw = Text_Width(m);
            Text_Draw(right - mw, y + 12, m, TC_MUTED);
        }
        Text_DrawGoal(x, y + 12, right - x - (mw ? mw + 6 : 0), b, TC_WHITE);
    }
    Text_SetSmall(false);
    // the name last: a long one scrolls, and drawing the line under it (its box overlaps) would stop that
    Text_DrawFit(x + 12, y, room - 12, gQuests[q].name, ready ? TC_GOLD : TC_WHITE);
}

// a red "!" in Save & Options' corner while the update check (the title's quiet check,
// or the Updates button) has a newer version to download
static bool sDockAlert;
static bool UpdateOffered(void)
{
    UpdState s = Update_State();
    return s == UPD_AVAILABLE || s == UPD_ROM_AVAILABLE;
}

static void DrawButtonLabel(int i)
{
    int x, y, w, h;
    ButtonRect(i, &x, &y, &w, &h);
    if (i == BTN_TRACK) {
        DrawTracker();
        return;
    }
    const char *label = sButtons[i].label;
    u8 col = TC_WHITE;
    int ly = y + 33;
    if (i == BTN_AUTO) {
        label = gAutoHunt.enabled ? "Auto-hunt: ON" : "Auto-hunt: off";
        col = gAutoHunt.enabled ? TC_GREEN : TC_WHITE;
        ly = y + 5;
    } else if (i == BTN_SETTINGS) {
        label = "Save & Options";
        ly = y + 5;
    }
    int cx = x + w / 2;
    if (i == BTN_SETTINGS) {
        sDockAlert = UpdateOffered();
        Text_FillRect(x + 2, y + 1, w - 4, h - 2, TC_CLEAR);   // (inside the button: the cursor frames sit outside)
        if (sDockAlert) {
            int bx = x + w - 8, by = y + h / 2;
            Disc(bx, by, 5, TC_CHIP_EDGE);
            Disc(bx, by, 4, TC_RED);
            Text_SetSmall(true);
            Text_Draw(bx - Text_Width("!") / 2, by - 4, "!", TC_CELL);
            Text_SetSmall(false);
            cx = x + (w - 14) / 2 + 2;
        }
    } else {
        Text_FillRect(x + 6, ly, w - 12, 11, TC_CLEAR);
    }
    bool small = i == BTN_SETTINGS && Text_Width(label) > w - (sDockAlert ? 20 : 12);   // (room for the badge / the ends)
    if (i == BTN_AUTO && Dps_Total() > 0) {         // the label left, DPS right
        char d[24], n[16];
        Ui_FormatThousands(n, sizeof n, (u32)Dps_PerSec());
        snprintf(d, sizeof d, "DPS %s", n);
        Text_SetSmall(true);
        int lw = Text_Width(label) + 8;
        Text_SetSmall(false);
        if (Text_Width(d) + lw > w - 16) {
            Ui_FormatShort(n, sizeof n, (u32)Dps_PerSec());
            snprintf(d, sizeof d, "DPS %s", n);
        }
        Text_SetSmall(true);
        Text_Draw(x + 8, ly + 1, label, col);
        Text_SetSmall(false);
        Text_DrawRight(x + w - 8, ly, d, TC_GOLD);
        sAutoDps = Dps_PerSec();
        return;
    }
    if (i == BTN_AUTO)
        sAutoDps = 0;
    Text_SetSmall(small);
    Text_DrawCentered(cx, small ? ly + 2 : ly, label, col);
    Text_SetSmall(false);
    if (i < 8)
        DrawBadge(i, true);
}

static u32 HubSig(void)                          // what the tracker shows (the badges compare their own text)
{
    int q = TrackedQuest();
    u32 s = (u32)(q + 1) * 40503u ^ (u32)gDaily.progress << 16 ^ (gDaily.done ? 1u << 31 : 0) ^ (u32)Quest_ActiveCount() << 24;
    if (q >= 0 && Quest_Ready(q))
        s ^= 1u << 12;
    int m = HubMainTurn(q);                          // the main quest's turn on the second line
    if (m >= 0)
        s = s * 31 + (u32)(m + 1) * 7919u + (u32)gPlayer.level;
    s ^= (u32)(gLevel.info ? gLevel.info - gLevels : 0) * 2654435761u;   // the "in <zone>" part follows where you are
    if (q >= 0)
        for (int g = 0; g < gQuests[q].goalCount; g++)
            s = s * 31 + (u32)Quest_Have(q, g);
    else {                                           // the offer it shows instead (a level-up can open one)
        int at, o = Quest_NextOffer(&at);
        s = s * 31 + (u32)(o + 1) * 977u + (u32)(at + 1);
    }
    return s;
}

// home in parts: coming back to it from a page, Apply builds one part a covered frame (the whole of it
// was 32-37 ms in one frame, measured: the cards ~20, the garland ~5.5); drawn any other time, all at once.
#define HOME_PARTS 5
static void DrawHomePart(int part)
{
    static const u8 kFrom[4] = { 0, 0, 5, BTN_TRACK }, kTo[4] = { 0, 5, BTN_TRACK, HUB_ITEMS };
    switch (part) {
    case 0:
        Ui_PagePanel();
        sHubArt = Ui_Backdrop("home");
        break;
    case 1:                             // cards 0-4, 5-9 (the dock's two among them), then the tracker on its own
    case 2:
    case 3:
        for (int i = kFrom[part]; i < kTo[part]; i++) {
            DrawButton(i, false);
            DrawButtonLabel(i);
        }
        break;
    default:
        Festive_DrawHub();
        sHubSig = HubSig();
        break;
    }
}

static void DrawHome(void)
{
    for (int p = 0; p < HOME_PARTS; p++)
        DrawHomePart(p);
}

static void HomeClose(void) { SubGfx_TreeIconsFree(); }

static void HomeTick(void)                       // a few times a second: badges and the tracker follow the game
{
    static const u8 kBadged[] = { 1, 2, 4, 7 };  // the cards that can carry a badge (Badge())
    for (unsigned k = 0; k < sizeof kBadged; k++)
        DrawBadge(kBadged[k], false);
    if (UpdateOffered() != sDockAlert)
        DrawButtonLabel(BTN_SETTINGS);
    if ((Dps_Total() > 0 ? Dps_PerSec() : 0) != sAutoDps)
        DrawButtonLabel(BTN_AUTO);
    u32 s = HubSig();
    if (s == sHubSig)
        return;
    sHubSig = s;
    DrawTracker();
}

// D-pad: tracker (top) / cards (2 x 4) / dock (2)
static void HomeNav(u16 nav)
{
    int old = sCursor, c = sCursor < 0 ? 0 : sCursor;
    if (sCursor >= 0) {
        if (c == BTN_TRACK) {
            if (nav & KEY_DOWN) c = 1;
        } else if (c == BTN_AUTO || c == BTN_SETTINGS) {
            if (nav & (KEY_LEFT | KEY_RIGHT)) c = c == BTN_AUTO ? BTN_SETTINGS : BTN_AUTO;
            if (nav & KEY_UP) c = c == BTN_AUTO ? 5 : 7;
        } else {
            int col = c % 4, row = c / 4;
            if (nav & KEY_LEFT)  col = (col + 3) % 4;
            if (nav & KEY_RIGHT) col = (col + 1) % 4;
            c = row * 4 + col;
            if (nav & KEY_UP)   c = row ? c - 4 : BTN_TRACK;
            if (nav & KEY_DOWN) c = row ? (col < 2 ? BTN_AUTO : BTN_SETTINGS) : c + 4;
        }
    }
    sCursor = (s8)c;
    if (old >= 0 && old != c)
        DrawButton(old, false);
    DrawButton(c, true);
}
#endif

static void ClearScreen(void)
{
    BackdropOff();
    Text_Clear();
    Ui_IconsReset();
    u16 *map = UiMap();
    for (int i = 0; i < MAP_CELLS; i++)
        map[i] = UI_TILE_BG;
    Ui_Box(0, 0, 32, HEADER_H, gUi9_ribbon);
    DrawHeader();
}


static void RedrawHome(void)
{
    ClearScreen();
    DrawHome();
    if (sCursor >= 0)
        DrawButton(sCursor, true);
    sLastAuto = gAutoHunt.enabled;
}

static void AutoChanged(bool cursor)     // auto-hunt toggled on the home screen: just its button
{
#ifdef UI_HOME_GRID
    (void)cursor;
    RedrawHome();
#else
    DrawButton(BTN_AUTO, cursor);
    DrawButtonLabel(BTN_AUTO);
    sLastAuto = gAutoHunt.enabled;
#endif
}

static const UiPageDef *sReturnPage;
static s8 sReturnButton;
static bool sPushed;
static const UiPageDef *sOuterPage;     // Ui_PushPageOver: the return under the page pushed over
static s8 sOuterButton;
static bool sOuterPushed, sOuter;

// ------------------------------------------------------------------ page transitions
//  A page used to
// be torn down and rebuilt in place: the half-cleared panel, palette swaps landing mid-frame and the art
// popping in were all on screen. Now a switch first covers the bottom screen (UI_TR_STEPS vblanks), builds the
// new page in the dark, waits until its text / maps / sprites have reached VRAM (UI_TR_HOLD vblanks) and only
// then uncovers it. Everything is hardware registers written at vblank, so it runs at a steady 60 fps and the
// top screen is never touched:
//   UI_TR_FADE: the sub screen's master brightness fades to black and back (REG_MASTER_BRIGHT_SUB).
//   UI_TR_WIPE: a page-turn wipe: windows 0 / 1 sweep a black cover across with a soft shadow on the edge,
//               right to left going in, left to right going back (home / pop).
// sPage is the page the player is on (what Ui_CurrentPage says from the moment it was asked for); sOpen is the
// page whose open() has run, i.e. what the canvas holds (NULL = home). They differ only while the screen covers.
#define UI_TR_STEPS 8
#define UI_TR_HOLD  2
#define UI_TR_SHADOW 6                  // px of the wipe's edge shadow
#define UI_TR_SHADE  7                  // its darkness (/16)
u8 gUiTrStyle = UI_TRANSITION;
enum { TR_IDLE, TR_OUT, TR_HOLD, TR_IN };
static const UiPageDef *sOpen;
static u8 sTr, sTrStep, sTrHold;        // phase; how covered (0 .. UI_TR_STEPS); vblanks since the build
static bool sTrApply;                   // a switch waits for the cover
static bool sTrBack, sTrLead;           // wipe: going back (sweeps left to right); the covering edge leads
static bool sTrThemed;                  // this switch runs a ui_trans.c theme (Themed style, from home)
static u8 sTrLive;                      // main-loop frames seen (before ~16 the boot fade owns the brightness)
static const u8 kTrEase[UI_TR_STEPS + 1] = { 0, 11, 40, 81, 128, 175, 216, 245, 255 };   // smoothstep, /255
static struct { u32 dispcnt; u16 winin, winout, bldcnt, pal0; } sTrSaved;
static u16 sWinH[2], sWinV[2];          // window rectangles as last set (Ui_SubWindow): WINxH / V are write-only

void Ui_SubWindowShadow(u16 h[2], u16 v[2])
{
    h[0] = sWinH[0]; h[1] = sWinH[1];
    v[0] = sWinV[0]; v[1] = sWinV[1];
}

const UiPageDef *Ui_SettingsPage(void) { return &sTextPage; }

void Ui_SubWindow(int w, u16 h, u16 v)
{
    sWinH[w & 1] = h;
    sWinV[w & 1] = v;
    if (w & 1) { REG_WIN1H_SUB = h; REG_WIN1V_SUB = v; }
    else       { REG_WIN0H_SUB = h; REG_WIN0V_SUB = v; }
}

static bool TrOn(void) { return gUiTrStyle != UI_TR_OFF && sTrLive >= 16; }

static void TrSave(void)                // the page's own window / blend set-up (the minigame uses both windows)
{
    sTrSaved.dispcnt = REG_DISPCNT_SUB & (DISPLAY_WIN0_ON | DISPLAY_WIN1_ON | DISPLAY_SPR_WIN_ON);
    sTrSaved.winin = REG_WININ_SUB;
    sTrSaved.winout = REG_WINOUT_SUB;
    sTrSaved.bldcnt = REG_BLDCNT_SUB;
    sTrSaved.pal0 = BG_PALETTE_SUB[0];
}

static void TrRestore(void)
{
    REG_WIN0H_SUB = sWinH[0]; REG_WIN0V_SUB = sWinV[0];
    REG_WIN1H_SUB = sWinH[1]; REG_WIN1V_SUB = sWinV[1];
    REG_WININ_SUB = sTrSaved.winin;
    REG_WINOUT_SUB = sTrSaved.winout;
    REG_BLDCNT_SUB = sTrSaved.bldcnt;
    BG_PALETTE_SUB[0] = sTrSaved.pal0;
    REG_DISPCNT_SUB = (REG_DISPCNT_SUB & ~(DISPLAY_WIN0_ON | DISPLAY_WIN1_ON | DISPLAY_SPR_WIN_ON)) | sTrSaved.dispcnt;
}

static u16 WinX(int a, int b) { return (u16)((a << 8) | (b >= 256 ? 0 : b)); }   // x2 < x1 = to the right edge

// The wipe at coverage k (0..255): window 0 = the black cover (no layers: the backdrop, black meanwhile),
// window 1 = the shadow strip beside its edge on the page side (every layer, darkened), outside = the page.
static void TrWipe(int k)
{
    int c = k * 256 / 255;
    bool right = sTrLead != sTrBack;    // which side the cover is on
    int c0 = right ? 256 - c : 0, c1 = right ? 256 : c;
    int s0 = right ? c0 - UI_TR_SHADOW : c1, s1 = right ? c0 : c1 + UI_TR_SHADOW;
    if (s0 < 0) s0 = 0;
    if (s1 > 256) s1 = 256;
    u32 d = REG_DISPCNT_SUB & ~(DISPLAY_WIN0_ON | DISPLAY_WIN1_ON | DISPLAY_SPR_WIN_ON);
    BG_PALETTE_SUB[0] = 0;
    REG_BLDCNT_SUB = BLEND_FADE_BLACK | BLEND_SRC_BG0 | BLEND_SRC_BG1 | BLEND_SRC_BG2 | BLEND_SRC_BG3 |
                     BLEND_SRC_SPRITE | BLEND_SRC_BACKDROP;
    REG_BLDY_SUB = UI_TR_SHADE;
    REG_WININ_SUB = 0x3F << 8;          // window 0: nothing; window 1: everything + the darkening
    REG_WINOUT_SUB = 0x1F;              // outside: everything, no effect
    if (c >= 256) {
        REG_WINOUT_SUB = 0;             // all covered
    } else {
        if (c > 0) {
            REG_WIN0H_SUB = WinX(c0, c1);
            REG_WIN0V_SUB = 192;
            d |= DISPLAY_WIN0_ON;
        }
        if (c > 0 && s1 > s0) {
            REG_WIN1H_SUB = WinX(s0, s1);
            REG_WIN1V_SUB = 192;
            d |= DISPLAY_WIN1_ON;
        }
    }
    REG_DISPCNT_SUB = d;
}

static void TrShow(void)
{
    if (gUiTrStyle == UI_TR_WIPE)
        TrWipe(kTrEase[sTrStep]);
    else
        setBrightness(2, -((kTrEase[sTrStep] * 16 + 127) / 255));
}

static u8 sHomePart;                    // home being built under the cover: its next part + 1 (0: none)

static void HomeStep(void)              // one part of home a covered frame; the cover stays until the last is in
{
    if (sHomePart == 1)
        ClearScreen();
    DrawHomePart(sHomePart - 1);
    if (sHomePart++ >= HOME_PARTS) {
        sHomePart = 0;
        if (sCursor >= 0)
            DrawButton(sCursor, true);
        sLastAuto = gAutoHunt.enabled;
    }
    sTrApply = sHomePart != 0;
    sTrHold = 0;
}

// Builds the page the player is on (sPage) in place of the one on the canvas (sOpen).
extern const UiPageDef gPageScrollCase;
static void Apply(void)
{
    if (sHomePart && !sPage && !sOpen) {
        HomeStep();                     // home's next part
        return;
    }
    sHomePart = 0;
    sTrApply = false;
    sTrHold = 0;
    PERF_BUILD_BEGIN;
    // opening one of the everyday pages never puts the map's song out: it does
    // without its extras. The Market's stall, the world map and the minigames can't do without their picture
    Asset_KeepSong(!sPage || sPage == &gPageBag || sPage == &gPageEquip || sPage == &gPageSkills || sPage == &gPageQuests ||
                   sPage == &gPageJournal || sPage == &gPageLife || sPage == &gPageSettings || sPage == &gPageTalk ||
                   sPage == &gPageEnhance || sPage == &gPageScrollCase);
    UiTip_Drop();
    UiTip_ClearSpots();
    UiSure_Clear();
    if (sOpen && sOpen->close) {
        sOpen->close();
        Music_PageClosed();
        if (gTest.on)                   // test runs only: heap_guard reads what a page left behind
            Log("test: page closed, heap free %lu KB, largest block %lu KB", (unsigned long)Log_HeapFreeKb(),
                (unsigned long)Log_HeapLargestKb());
    } else if (!sOpen)
        HomeClose();                    // home's icon sprites
    sOpen = sPage;
    if (sPage) {
        ClearScreen();
        sPage->open();
    } else if (sTr == TR_HOLD) {
        sHomePart = 1;                  // covered: a part a frame (Ui_Update calls back while sTrApply)
        HomeStep();
    } else {
        RedrawHome();
    }
    Asset_KeepSong(false);
    PERF_BUILD_END;
}

static void Request(bool back)
{
    if (!TrOn() || sTr == TR_HOLD) {    // no transition, or already covered: now
        Apply();
        return;
    }
    sTrApply = true;
    if (sTr == TR_IDLE) {
        sTr = TR_OUT;
        sTrStep = 0;
        sTrLead = true;
        sTrBack = back;
#ifdef DEBUG_UIPERF
        u32 trT0 = cpuGetTiming();
#endif
        // Themed: a page opened from home gets its own cover (ui_trans.c); back / page -> page / no art: the fade
        Asset_KeepSong(true);
        sTrThemed = gUiTrStyle == UI_TR_THEMED && !back && !sOpen && sPage && UiTrans_Begin(sPage);
        Asset_KeepSong(false);
#ifdef DEBUG_UIPERF
        gUiTrLoadTicks = cpuGetTiming() - trT0;
#endif
        if (gUiTrStyle == UI_TR_WIPE)
            TrSave();
    } else if (sTr == TR_IN) {
        if (sTrThemed) {                // a switch while a theme uncovers: drop it, cover with the fade at once
            UiTrans_Abort();
            sTrThemed = false;
            sTrStep = UI_TR_STEPS;
        }
        sTr = TR_OUT;                   // turn round from where it is
    }
}

// Once per vblank, after the frame's VRAM commits.
static void TrVblank(void)
{
    switch (sTr) {
    case TR_OUT:
        if (sTrThemed) {                // the theme's cover; covered = its sheet alone on screen
            if (UiTrans_Cover()) {
                sTr = TR_HOLD;
                sTrHold = 0;
            }
            break;
        }
        if (sTrStep < UI_TR_STEPS)
            sTrStep++;
        if (sTrStep < UI_TR_STEPS) {
            TrShow();
            break;
        }
        setBrightness(2, -16);          // covered: hold it dark with the brightness (the build may touch the windows)
        if (gUiTrStyle == UI_TR_WIPE)
            TrRestore();
        sTr = TR_HOLD;
        sTrHold = 0;
        break;
    case TR_HOLD:
        if (sTrThemed)
            UiTrans_Hold();
        if (sTrApply || ++sTrHold < UI_TR_HOLD)
            break;                      // the build's text / maps / sprites reach VRAM first
        sTr = TR_IN;
        sTrLead = false;
        if (gUiTrStyle == UI_TR_WIPE)
            TrSave();                   // the new page's own windows, put back when the wipe is done
        if (!sTrThemed)
            setBrightness(2, 0);        // (the first wipe step below covers all but a sliver, in the same vblank)
        __attribute__((fallthrough));   // the first step shows this vblank
    case TR_IN:
        if (sTrThemed) {
            if (UiTrans_Reveal()) {     // done: the theme hands the registers back at the next vblank
                sTrThemed = false;
                sTr = TR_IDLE;
            }
            break;
        }
        if (sTrStep)
            sTrStep--;
        if (sTrStep) {
            TrShow();
            break;
        }
        if (gUiTrStyle == UI_TR_WIPE)
            TrRestore();
        setBrightness(2, 0);
        sTr = TR_IDLE;
        break;
    }
}

void Ui_GoHome(void)
{
    if (sPage)
        Sfx_Play(SND_MENU_CLOSE);
    sPage = NULL;
    sPageButton = -1;
    sPushed = false;                 // home has nothing under it (a stale flag made later pops do nothing)
    sReturnPage = NULL;
    sOuter = false;
    Request(true);
}

u16 gUiKeysDown;
u16 gUiNav;

const UiPageDef *Ui_CurrentPage(void) { return sPage; }
bool Ui_IsPushed(void) { return sPushed; }

static void SwitchTo(const UiPageDef *page, bool back);

void Ui_PushPage(const UiPageDef *page)
{
    if (!sPushed) {                  // a push over a pushed page keeps the first page to return to
        sReturnPage = sPage;
        sReturnButton = sPageButton;
    }
    sPushed = true;
    Ui_SwitchPage(page);
}

void Ui_Back(void)                                  // what B does
{
    if (sPage && sPage->back && sPage->back())
        return;
    Ui_PopPage();
}

// Open on top of a pushed page and come back to it (the Herald's Stall): one level deeper than Ui_PushPage
void Ui_PushPageOver(const UiPageDef *page)
{
    sOuter = true;
    sOuterPage = sReturnPage;
    sOuterButton = sReturnButton;
    sOuterPushed = sPushed;
    sReturnPage = sPage;
    sReturnButton = sPageButton;
    sPushed = true;
    Ui_SwitchPage(page);
}

bool Ui_PushedOver(void) { return sPushed && sOuter; }

void Ui_PopPage(void)
{
    if (!sPushed) {                  // nothing to return to: home, never a dead "Done" / "Back"
        Ui_GoHome();
        return;
    }
    sPushed = false;
    if (sReturnPage) {
        const UiPageDef *to = sReturnPage;
        sPageButton = sReturnButton;    // (before: the page may be built right away)
        if (sOuter) {                   // back to the page pushed over: its own return again
            sOuter = false;
            sReturnPage = sOuterPage;
            sReturnButton = sOuterButton;
            sPushed = sOuterPushed;
        }
        SwitchTo(to, true);
    } else {
        Ui_GoHome();
    }
}

static void SwitchTo(const UiPageDef *page, bool back)
{
    Guide_Queue(Guide_TipFor(page));             // first visit: the page, then its tip pops up over it
    Sfx_Play(back ? SND_MENU_CLOSE : SND_MENU_OPEN);
    sPage = page;
    Request(back);
}

void Ui_SwitchPage(const UiPageDef *page) { SwitchTo(page, false); }

// ------------------------------------------------------------------ the header's 1 2 3 (loadout.h)

#define SURE_LOADOUT 0x10AD0000u

// a whole other hero: gear, points, bar, with its toast. False: not now, or it asks first
bool Ui_LoadoutSwitch(int k)
{
    char b[80], nm[20], from[20];
    const char *no = Loadout_No();
    int was = Loadout_On();
    if (no) {
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast(no, TC_RED);
        return false;
    }
    if (was < 0 && !UiSure_Tap(SURE_LOADOUT + (u32)k)) {   // (an older save's, all three filled) nothing holds what is worn
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Not saved in a loadout", TC_RED);
        return false;
    }
    UiSure_Clear();
    LoadoutResult r;
    Loadout_Switch(k, &r);
    Loadout_Name(k, nm, sizeof nm);
    if (r.over)
        snprintf(b, sizeof b, "%s: too many points, now unspent", nm);
    else if (r.missing == 1 && r.missItem != ITEM_NONE)
        snprintf(b, sizeof b, Storage_Has(r.missItem) ? "%s: %s is in the vault" : "%s: %s is missing", nm, gItems[r.missItem].name);
    else if (r.missing)
        snprintf(b, sizeof b, "%s: %d piece%s missing", nm, r.missing, r.missing == 1 ? "" : "s");
    else if (r.blocked)
        snprintf(b, sizeof b, "%s: %d piece%s not changed", nm, r.blocked, r.blocked == 1 ? "" : "s");
    else if (r.copied && was >= 0) {
        Loadout_Name(was, from, sizeof from);
        snprintf(b, sizeof b, "%s on: a copy of %s", nm, from);
    } else
        snprintf(b, sizeof b, "%s on", nm);
    Ui_Toast(b, r.over || r.missing || r.blocked ? TC_GOLD : TC_GREEN);
    Sfx_Play(SND_PICKUP);
    Save_RequestSoon();
    sHeaderDirty = true;
    return true;
}

// the pages a whole switch can happen under: none that holds a place in the bag or a deal half made
static bool SwitchPageOk(void)
{
    static const UiPageDef *const kOk[] = { &gPageEquip, &gPageSkills, &gPageBag, &gPageRespec, &gPageWorld, &gPageQuests,
                                            &gPageJournal, &gPageBoss, &gPagePast, &gPageSettings };
    if (sTr != TR_IDLE || sTrApply || sPage != sOpen || Npc_Talking())
        return false;
    for (u32 i = 0; i < sizeof kOk / sizeof *kOk; i++)
        if (sPage == kOk[i])
            return true;
    return !sPage;
}

static void PresetTap(int n)
{
    if (n == Loadout_On() || !SwitchPageOk() || Loadout_No()) {   // the skill bar alone (always so in a fight)
        if (n == gPlayer.hotbar)
            return;
        Hotbar_Select((u8)n);
        Save_RequestSoon();                         // (the Skills page's key bar follows gPlayer.hotbar)
        if (n != Loadout_On()) {
            char b[24];
            snprintf(b, sizeof b, "Skill bar %d", n + 1);
            Ui_Toast(b, TC_WHITE);
        }
        return;
    }
    if (Ui_LoadoutSwitch(n) && (!sPage || sPage == &gPageEquip || sPage == &gPageSkills || sPage == &gPageBag || sPage == &gPageRespec))
        Apply();                                    // the page again: its bag places and numbers moved
}

static void OpenPage(int button)
{
#ifndef UI_HOME_GRID
    if (button == BTN_TRACK)
        button = 1;                     // the tracker scroll: the Quests page
#endif
    sPageButton = button;
    Ui_SwitchPage(sButtons[button].page);
}

// ------------------------------------------------------------------ init / update

void Ui_Init(void)
{
    videoSetModeSub(MODE_3_2D);         // BG0-2 text (text, parchment, icons), BG3 = world-map bitmap (only while open)
    vramSetBankC(VRAM_C_SUB_BG);
    sBg = bgInitSub(1, BgType_Text4bpp, BgSize_T_256x256, UI_MAP_BASE, UI_TILE_BASE);
    bgSetPriority(sBg, 2);
    sIconBg = bgInitSub(2, BgType_Text4bpp, BgSize_T_256x256, ICON_MAP_BASE, UI_TILE_BASE);
    bgSetPriority(sIconBg, 1);
    dmaCopy(gUiTiles, bgGetGfxPtr(sBg), sizeof(gUiTiles));
    dmaCopy(gUiPal, BG_PALETTE_SUB, sizeof(gUiPal));
    Text_Init(0, TXT_MAP_BASE, TXT_TILE_BASE);
    Text_SetRowsDark(0, HEADER_H, true);        // header ribbon rows: light text on navy
    SubGfx_Init();
    UiTrans_Init();
#ifdef DEBUG_UIPERF
    cpuStartTiming(2);
#endif
    RedrawHome();
}

void Ui_Vblank(void)
{
    TreeVblank();                                           // before the maps that use its tiles
    for (int i = 0; sIconUpload && i < ICON_SLOTS; i++)     // icon slots first, then the maps that use them
        if (sIconUpload & BIT(i)) {
            u16 icon = sSlotIcon[i] & 0xFFFF;
            u8 tone = (u8)(sSlotIcon[i] >> 16);
            dmaCopy(sSlotPx[i], (u8 *)BG_TILE_RAM_SUB(UI_TILE_BASE) + (ICON_TILE0 + i * 16) * 32, 512);
            IconPalette(i, icon, tone);
            sIconUpload &= ~BIT(i);
        }
    if (sMapsDirty) {
        DC_FlushRange(sUiMap, sizeof sUiMap);
        DC_FlushRange(sIconMap, sizeof sIconMap);
        dmaCopy(sUiMap, bgGetMapPtr(sBg), sizeof sUiMap);
        // fixed addresses, not bgGetMapPtr(): libnds reads those from BG2CNT, which the Free Market page retargets
        // at its stall scene while it's open (the zeroed icon map landed on the scene's map)
        dmaCopy(sIconMap, BG_MAP_RAM_SUB(ICON_MAP_BASE), sizeof sIconMap);
        sMapsDirty = false;
    }
    Text_Flush();
    oamUpdate(&oamSub);
    TrVblank();
    UiTrans_Vblank();
#ifdef DEBUG_UIPERF
    Perf_HeapSample();
    if (sTr == TR_IDLE)
        PerfReport();
#endif
}

static int HitButton(int px, int py)
{
    for (int i = 0; i < HUB_ITEMS; i++) {
        int x, y, w, h;
        ButtonRect(i, &x, &y, &w, &h);
        if (Ui_In(px, py, x, y, w, h))
            return i;
    }
    return -1;
}

// The menu's ticks: a tap (on the press, or on the release where a row acts then) or A that changed
// something, the D-pad when it moved something; silent on empty space, and where the page played its own sound.
static bool sFresh;                                 // this press hasn't ticked yet
static void MenuSound(const UiTouch *t, bool header, bool changed, bool played)
{
    bool tap = header || ((t->down || t->up) && changed);
    if (played) {
        if (tap)
            sFresh = false;
    } else if (tap && sFresh) {
        sFresh = false;
        Sfx_Play(SND_CONFIRM);
    } else if (changed && (gUiNav & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT))) {
        Sfx_Play(SND_CURSOR);
    } else if (changed && (gUiNav & KEY_A)) {
        Sfx_Play(SND_CONFIRM);
    }
}

void Ui_Update(u16 down, u16 held, u16 up)
{
    UiTouch *t = &sTouch;
    t->down = down & KEY_TOUCH;
    t->held = held & KEY_TOUCH;
    t->up = up & KEY_TOUCH;
    if (t->held || t->down) {
        touchPosition tp;
        touchRead(&tp);
        t->x = tp.px;
        t->y = tp.py;
    }

    gUiKeysDown = down;
    sFrameN++;
    if (sTrLive < 255)
        sTrLive++;
    if (sTr == TR_HOLD && sTrApply)
        Apply();                        // covered: build the new page now
    // A switch on its way: the old page has stopped (no input); covered, the new page runs its first frames
    // without input so anything it draws late is in VRAM before it shows. The wipe takes no input until done.
    if (sTrThemed && (t->down || (down & (KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_START | KEY_SELECT |
                                          KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT))))
        UiTrans_Skip();                 // a themed turn: any tap / button finishes it
    if (sTr == TR_OUT || sTr == TR_HOLD || (sTr == TR_IN && (gUiTrStyle == UI_TR_WIPE || sTrThemed))) {
        if (sTr == TR_HOLD && sOpen) {
            static const UiTouch kNone;
            u16 nav = gUiNav;
            gUiNav = 0;
            gUiKeysDown = 0;
            sOpen->update(&kNone);
            gUiNav = nav;
        }
        goto header;
    }
#ifdef DEBUG_UIPERF
    if (t->down || (down & (KEY_A | KEY_B)))
        PerfInput();
#endif
    bool hit = t->down;                 // (the header's chips clear `down` when they take the tap: MenuSound)
    u32 draws = gTextDraws, sfx = gSfxPlayed;
    u16 toasts = sToastSeq;
    if (t->down)
        sFresh = true;
    if (t->down && UiTip_Up()) {        // a tap anywhere, the header too, only closes the tooltip
        UiTip_Hide();
        Sfx_Play(SND_CONFIRM);
        return;
    }
    if (t->down && BossFight_CanOpen() && Ui_In(t->x, t->y, BOSS_CHIP_X - 4, 1, BOSS_CHIP_W + 8, 18)) {
        BossFight_Reopen();             // the Boss chip, from any page
        t->down = false;
    }
    // a townsperson's request is showing: tapping that line takes the errand
    if (t->down && sTn && sTq[0].tap && Ui_In(t->x, t->y, 8, 21, sToastW, 14)) {
        bool (*tap)(void) = sTq[0].tap;
        ToastDrop(0);
        tap();
        t->down = false;
    }
    // header "[A] Talk" chip is tappable from any page
    if (t->down && !Npc_Talking() && Npc_Near() >= 0 && Ui_In(t->x, t->y, 8, 21, sTalkChipW, 14)) {
        Npc_StartTalk();
        t->down = false;
    }

    // standing on a gathering spot: the chip opens that life skill
    // (bughunt: not from the grave: it replaced the death card, the only way back to life)
    if (t->down && !Death_Active() && !Npc_Talking() && !BossFight_Casting() && Npc_Near() < 0 && sSpotSkill >= 0 && Node_Near() >= 0 &&
        Ui_In(t->x, t->y, 8, 21, sTalkChipW, 14)) {
        UiLife_OpenSkill(sSpotSkill);
        t->down = false;
    }

    // ... and its Quick chip gathers there and then
    if (t->down && !Death_Active() && !Npc_Talking() && sQuickW && Npc_Near() < 0 && Quick_SkillHere() >= 0 &&
        Ui_In(t->x, t->y, sQuickX, 19, sQuickW, 18)) {
        Quick_Start((u8)Quick_SkillHere());
        t->down = false;
    }
    //  or, at a farm plot, harvests what's ripe, else plants the best seed carried
    if (t->down && !Death_Active() && !Npc_Talking() && sQuickW && Npc_Near() < 0 && Farm_SpotHere() >= 0 &&
        Ui_In(t->x, t->y, sQuickX, 19, sQuickW, 18)) {
        if (!Quick_FarmHarvest(Farm_SpotHere()))
            Quick_FarmReplant(Farm_SpotHere());
        Ui_HeaderDirty();
        t->down = false;
    }

    // tap the meso / Grist counter: the Grist page (not over a pushed page, a minigame or a dialogue)
    if (t->down && t->y < 18 && t->x >= 150 && !Npc_Talking() && !sPushed && sPage != &gPageGrist &&
        sPage != &gPageMinigame && sPage != &gPageDeath && sPage != &gPageAway && sPage != &gPageTalk) {
        UiGrist_Open();
        t->down = false;
    }

    // the header's 1 2 3: the loadouts, from any page
    if (t->down && PresetsShown() && Ui_In(t->x, t->y, PresetX(), 18, HOTBAR_PRESETS * PICK_STEP, 20)) {
        int n = (t->x - PresetX()) / PICK_STEP;
        if (n >= 0 && n < HOTBAR_PRESETS)
            PresetTap(n);
        sHeaderDirty = true;
        t->down = false;
    }

    // the header auto chip toggles auto-hunt from any page (a tap that wakes an AFK chip only wakes it)
    // (bughunt: not from the grave either, as SELECT: Death_Start switches auto-hunt off)
    if (t->down && !Death_Active() && !Npc_Talking() && Npc_Near() < 0 &&
        Ui_In(t->x, t->y, 8, 21, sAutoChipW, 14)) {
        if (!AutoHunt_JustWoke())
            AutoHunt_TogglePlayer();
        sHeaderDirty = true;
        if (!sOpen)
            DrawButtonLabel(BTN_AUTO);
        t->down = false;
    }

    // an item tooltip (UiTip, any page): the next tap, A or B only closes it
    if (UiTip_Up()) {
        bool keys = UiTip_NoteTick();           // a debuff's note in play: only a tap or its time
        if (UiTip_Up() && (t->down || (keys && ((gUiNav & (KEY_A | KEY_B)) || (gUiKeysDown & (KEY_A | KEY_B)))))) {
            UiTip_Hide();
            Sfx_Play(SND_CONFIRM);
        }
        return;
    }
    if (!sPage && !sOpen && sTr == TR_IDLE && !sTrApply && !t->held && !Death_Active() && !Npc_Talking() && Debuff_Tick())
        return;                                 // a debuff met for the first time
    if (sPage && sOpen == sPage && sTr == TR_IDLE && !sTrApply && Guide_Tick())
        return;                                 // the page's first-visit tip, over it
    // menu mode: B leaves the page (after the page's own back, e.g. closing a card)
    if ((gUiNav & KEY_B) && sPage && !sPage->ownKeys) {
        if (!sPage->back || !sPage->back()) {
            Ui_PopPage();
            return;
        }
    }
    if (!sPage && (gUiNav & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)))   // home cursor
        HomeNav(gUiNav);
    if (!sPage && (gUiNav & KEY_A) && sCursor >= 0 && sPressed < 0) {
        sPressed = sCursor;                     // same flash-then-open as a tap
        sPressTimer = TrOn() && sCursor != BTN_AUTO ? 1 : PRESS_TICKS;   // the transition is the flash
        DrawButton(sCursor, true);
    }

    if (sPage) {
        sInPage = true;
        sPage->update(t);
        sInPage = false;
    } else {
        if (t->down) {
            int i = HitButton(t->x, t->y);
            if (i >= 0) {
                sPressed = (s8)i;
                sPressTimer = TrOn() && i != BTN_AUTO ? 1 : PRESS_TICKS;
                DrawButton(i, true);
            }
        }
        // Brief pressed-state flash, then act (feels like a real button).
        if (sPressed >= 0 && --sPressTimer == 0) {
            int i = sPressed;
            sPressed = -1;
            if (i == BTN_AUTO) {
                AutoHunt_TogglePlayer();
                AutoChanged(i == sCursor);
            } else {
                OpenPage(i);
            }
        }
        if (sLastAuto != gAutoHunt.enabled)       // SELECT toggles too
            AutoChanged(sCursor == BTN_AUTO);
    }
    MenuSound(t, hit && !t->down, gTextDraws != draws || sToastSeq != toasts, gSfxPlayed != sfx);

header:
    if (sSureT && !--sSureT)
        sSureLapsed = true;
#ifdef DEBUG_UIPERF
    if (sPerfToast)
        sPerfToast--;
#endif
    ToastTick();
    // (perf) the header and the home cards on their own beats, the cards off the header's frame when they
    // can be (both are a few ms in a hunt: the bag's stamp moves with every pickup, so the tracker's quest scans run
    // again), and neither on a frame that already did something heavy (gFrameHeavy: an autosave's snapshot, a load)
    if (sHeaderTick < 19)
        sHeaderTick++;
    if (sHomeTick < 21)
        sHomeTick++;
    bool drew = false;                          // (at most 4 frames late: loads on frame after frame don't starve them)
    if (sHeaderDirty || (sHeaderTick >= 15 && (!gFrameHeavy || sHeaderTick >= 19))) {
        sHeaderTick = 0;
        HeaderTick();
        drew = true;
    }
    if (sHomeTick >= 15 && (!gFrameHeavy || sHomeTick >= 21) && (!drew || sHomeTick >= 17)) {
        sHomeTick = 0;
        if (!sOpen && sTr == TR_IDLE) {
            DrawButtonLabel(BTN_AUTO);
            HomeTick();
        }
    }
}

#ifdef UI_TOUR
// The UI tour (build with ./build.sh EXTRA_CFLAGS=-DUI_TOUR): L + R + START opens the next
// bottom-screen page, service pages included (armorer, mail, bank, salon, shop, talk, scrolls, workshop, Grist...)
// so melonDS screenshots can reach every page without walking to its NPC. The first pass shows the old parchment
// backdrops (gUiTourOld), the second the new ones.
#include "shop.h"
extern const UiPageDef gPageAway, gPageStorage, gPageMail, gPageCroftChest, gPageScrollCase;
void UiTour_Next(void)
{
    static int sStep;
    gUiTrStyle = UI_TR_OFF;                         // every switch at once
    if (Npc_Talking())
        Npc_EndTalk();
    Ui_GoHome();
    if (sStep == 0)
        gUiTourOld = !gUiTourOld;
    switch (sStep++) {
    case 0:  Ui_PushPage(&gPageArmory); break;
    case 1:  Ui_PushPage(&gPageMail); break;
    case 2:  Ui_PushPage(&gPageWorkshop); break;
    case 3:  for (int i = 0; i < ITEM_COUNT; i++)
                 if (gItems[i].use->scroll) { UiEnhance_Open((u16)i); break; }
             break;
    case 4:  Ui_SwitchPage(&gPageAway); break;
    case 5:  OpenPage(BTN_SETTINGS); break;
    case 6:  Guide_Show(1, &gPageBag); break;
    case 7:  Ui_PushPage(&gPageStorage); break;
    case 8:  Ui_PushPage(&gPageSalon); break;
    case 9:  Shop_SetOpen(0); Ui_PushPage(&gPageShop); break;
    case 10: Npc_StartVision(0); break;
    case 11: UiGrist_Open(); break;
    case 12: Ui_PushPage(&gPageCroftChest); break;
    case 13: Ui_PushPage(&gPageScrollCase); break;
    case 14: Ui_PushPage(&gPageRespec); break;
    case 15: Ui_PushPage(&gPageCroft); break;
    case 16: Ui_PushPage(&gPageStable); break;
    case 17: Ui_PushPage(&gPageLootFilter); break;
    case 18: Ui_PushPage(&gPageWardrobe); break;
    case 19: Ui_PushPage(&gPageEvolve); break;
    default: {
        int b = sStep - 1 - 20;                     // the home tiles: Map .. Journal
        if (b >= 0 && b < 8) { OpenPage(b); break; }
        sStep = 0;
        break;
    }
    }
}
#endif
