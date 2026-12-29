// Free Market page (market.c): the simulated PLAYER market, separate from NPC merchants / shops.
//
// "POV: you're at a stall". The page is a market stall seen from the shopper's side of the
// counter (tools/market_art.py: MapleStory market props under the Market page turn's striped awning):
//   Stalls   today's 12 player offers spread over 3 neighbouring stalls of 4, each with its owner's name on
//            the board, its own awning colour and goods on the back shelf. Walk between them with the arrows
//            on the posts, a swipe, or Left / Right. Tap an item on the counter: a card with its stats (the
//            bag's card: compared with what you wear), the price and Buy.
//   My Shop  your own stall: your listings on your counter, 4 per counter (more counters as you rent space),
//            each with its price tag; tap one for its sales and Take down, an empty mat to put something up
//            for sale (your tradable bag stacks, an asking price, what it earns), the last mat to rent space.
// Trading needs a town; browsing works anywhere.
//
// The scene is a 4bpp tile layer on sub BG2 (the icon layer: this page draws no icons), retargeted while the
// page is open: map base 3 (6..8 KB of bank C), tile base 6 with the tiles at 104..128 KB, clear of the Market
// page turn's sheet (56..104 KB, built while this page opens under it) and of every other page's VRAM. Its
// palettes are sub BG banks 1..12 (the icon banks, which every page switch reloads).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "textfile.h"
#include "asset.h"
#include "fixed.h"
#include "inventory.h"
#include "loadout.h"
#include "level.h"
#include "market.h"
#include "player.h"
#include "sfx.h"
#include "ui_parts.h"
#include "ui_slots.h"
#include "ui_upgrade.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "gristmarket.h"
#include "mount.h"
#include "gen/tables.h"
#include "ui_trans.h"
#include "gen/assets.h"

// ------------------------------------------------------------------ layout (tools/market_art.py must match)
#define SCENE_Y   40
#define SCENE_ROWS 19
#define SPOTS     4                     // mats on a counter
static const u8 kSpotX[SPOTS] = { 46, 102, 156, 210 };   // mat centres
#define ICON_Y    116                   // big icon box top (24 px; it stands on the mat at y 140)
#define TAG_Y     152                   // price tags on the counter's front
#define TAG_W     46
#define SIGN_CX   128                   // the name board on the awning
#define SIGN_Y    46
#define SIGN_W    124
#define ARROW_Y   86                    // walk arrows on the posts
#define ARROW_W   16
#define ARROW_H   22
#define BAR_Y     172
#define MODE_X    4
#define MODE_W    62
#define INFO_X    70
#define INFO_W    122
#define BACK_X    196
#define BACK_W    56
#define CARD_W    112
#define CARD_TOP  41
#define CARD_BOT  188                   // a tall card may cover the bar (B / the x / a tap away closes it)
// "put up for sale" panel (My Shop)
#define ASK_MIN   30
#define ASK_MAX   300
// My Shop in the post
// counter's look (ui_parts.h): a drawer slides out under the counter with what can be sold, the piece picked stands on
// the mat it will get, and its tag hangs over the stall: price (slider, held - / +), how many, how long, what you get.
#define BOARD_X   4                     // the tag board, over the awning
#define BOARD_Y   45
#define BOARD_W   248
#define BOARD_H   62
#define SLIDE_X   109                   // the asking price's slider
#define SLIDE_W   54
#define DRAWER_Y  149
#define MTAG_Y    140                   // price tags while the drawer is out: on the mats' front
#define SWING     45                    // frames a new tag swings
#define SIDE_X    192
#define FADE      6                     // frames each way when walking between stalls

// ------------------------------------------------------------------ VRAM (see the header comment)
#define SCN_MAP_BASE  3
#define SCN_TILE_BASE 6
#define SCN_BLANK     259               // an all-clear tile (header rows)
#define SCN_BG        6                 // libnds id of sub BG2
#define SCN_BANKS     12

enum { MODE_STALLS, MODE_MINE };
// the player stalls (3), then the Grist stalls (gristmarket.c: The Modern Thread, Wonder Stable, the
// Seasonal Stall), walked to the same way
#define PSTALLS (MARKET_OFFERS / SPOTS)  // 3
#define STALLS (PSTALLS + GM_STALLS)
_Static_assert(GM_SPOTS == SPOTS, "a Grist stall's mats are the counter's");
enum { SCENE_MINE = 3, SCENE_GRIST = 4 };   // market.bin: stall_blue, stall_red, stall_purple, myshop, grist x4
static GmOffer sGm[GM_STALLS][GM_SPOTS];

static u8 sMode, sStall, sPage;
static bool GristStall(void) { return sMode == MODE_STALLS && sStall >= PSTALLS; }
static int Scene(void) { return sMode != MODE_STALLS ? SCENE_MINE : sStall < PSTALLS ? sStall : SCENE_GRIST + sStall - PSTALLS; }
static s8 sSel = -1;                    // spot whose card is open
static bool sPick;                      // My Shop: the "put up for sale" panel
static u8 *sArt;                        // ui/market/<k>.bin, one scene (unpacked); or all of an SD patch's old ui/market.bin
static s8 sArtK = -1;                   // the scene sArt holds (-1: none, -2: the old file with every scene)
static bool sScene;                     // the scene layer is on (SceneOn)
static s8 sShown = -1;                  // scene in VRAM
static u16 sOldCnt;
static u8 sTick, sBob;
static u32 sStamp;
static const char *sNote;               // one-line feedback in the card, kept for NOTE_FRAMES (audit 23)
static u8 sNoteT;
#define NOTE_FRAMES 180
static void Redraw(void);
static void Refuse(const char *why)
{
    sNote = why;
    sNoteT = NOTE_FRAMES;
    Sfx_Play(SND_MENU_CLOSE);
}
static int sCardX, sCardY, sCardW, sCardH, sBtnX, sBtnY, sBtnW;
// walking between stalls: fade the scene out, swap, fade in, the wares drop onto the mats
static s8 sWalkDir;
static u8 sWalkT, sDropT;
static s16 sSwipeX = -1;

static bool Sellable(u8 tab, u8 idx) { return Market_Tradable(gInv.slot[tab][idx].item); }
static u8 SellMark(u8 tab, u8 idx);
static UiPockets sPk = { .x = 17, .y = 154, .cols = 5, .rows = 1, .dx = 32, .dy = 34, .pageX0 = 2, .pageX1 = 176, .pageY = 163,
                         .keep = Sellable, .mark = SellMark, .cell0 = 8 };
static s16 sSellAt = -1;                // the stack on the tag board: tab << 8 | idx
static u16 sSellItem;
static u16 sAskPct = 100;               // (kept from piece to piece while the page is open)
static u16 sQty;                        // how many of the stack to list
static u8 sSwingT;
static s8 sSwingK = -1;                 // the listing whose tag swings
static bool sSlide;                     // the stylus is on the slider
static bool sBare;
static MarketOffer sOffers[MARKET_OFFERS];

static bool InTown(void) { return gLevel.info && gLevel.info->town; }

static void Duration(char *b, int n, u32 s)
{
    if (s >= 3600)       snprintf(b, n, "%luh %02lum", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
    else if (s >= 60)    snprintf(b, n, "%lum", (unsigned long)((s + 59) / 60));
    else                 snprintf(b, n, "%lus", (unsigned long)s);
}

// ------------------------------------------------------------------ the scene layer

// The scene's art, one file a scene: the page used to load all eight scenes (146 KB in one block), which a
// town's heap often couldn't give in one piece ("no memory for ui/market.bin": bare parchment). *idx: the scene's
// place in what's returned (0, or k in an SD patch's old all-scenes file).
static const u8 *SceneArt(int k, int *idx)
{
    *idx = sArtK == -2 ? k : 0;
    if (sArtK == -2 || sArtK == k)
        return sArt;
    free(sArt);
    char path[24];
    snprintf(path, sizeof path, "ui/market/%d.bin", k);
    sArt = Asset_Load(path, NULL);
    sArtK = (s8)k;
    if (!sArt) {                                      // an SD patch from before the split: the old file, once
        sArt = Asset_Load("ui/market.bin", NULL);
        sArtK = -2;
        *idx = k;
    }
    if (sArt && (memcmp(sArt, "MKS1", 4) || *idx >= sArt[4])) {
        free(sArt);
        sArt = NULL;
    }
    if (!sArt)
        sArtK = -1;
    return sArt;
}

static void SceneShow(int k)
{
    if (!sScene || k == sShown)
        return;
    int idx;
    const u8 *art = SceneArt(k, &idx);
    if (!art)
        return;
    if (sShown >= 0 && !sWalkT) {                     // one stall over another in plain sight (walking has gone dark): the
        for (int i = 0; i < SPOTS; i++)               // old wares go first, then the scene while the beam is away
            SubGfx_SetCellBig((u8)i, ITEM_NONE, 0, 0, false);
        Part_Swap();
        swiWaitForVBlank();
    }
    const u8 *p = art + 8;
    u8 pals = art[5];
    u16 tile0 = *(const u16 *)(art + 6);
    for (int s = 0; s < idx; s++) {                   // skip to the scene (the old all-scenes file only)
        u16 n = *(const u16 *)p;
        p += 2 + pals * 32 + 32 * SCENE_ROWS * 2 + n * 32;
    }
    u16 n = *(const u16 *)p;
    p += 2;
    for (int b = 0; b < pals && b < SCN_BANKS; b++)
        for (int i = 1; i < 16; i++)
            BG_PALETTE_SUB[(b + 1) * 16 + i] = ((const u16 *)p)[b * 16 + i];
    p += pals * 32;
    u16 *map = (u16 *)((u8 *)BG_GFX_SUB + SCN_MAP_BASE * 0x800);
    for (int i = 0; i < 32 * (SCENE_Y / 8); i++)
        map[i] = SCN_BLANK;
    const u16 *src = (const u16 *)p;                  // VRAM takes no byte writes: halfwords, by the CPU
    for (int i = 0; i < 32 * SCENE_ROWS; i++)
        map[32 * (SCENE_Y / 8) + i] = src[i];
    p += 32 * SCENE_ROWS * 2;
    u16 *tiles = (u16 *)((u8 *)BG_GFX_SUB + SCN_TILE_BASE * 0x4000);
    for (int i = 0; i < 16; i++)
        tiles[SCN_BLANK * 16 + i] = 0;
    src = (const u16 *)p;
    for (int i = 0; i < n * 16; i++)
        tiles[tile0 * 16 + i] = src[i];
    sShown = (s8)k;
}

static void SceneOn(void)
{
    sOldCnt = REG_BG2CNT_SUB;
    REG_BG2CNT_SUB = (u16)(BG_32x32 | BG_COLOR_16 | BG_MAP_BASE(SCN_MAP_BASE) | BG_TILE_BASE(SCN_TILE_BASE) | BG_PRIORITY(3));
    bgSetScroll(SCN_BG, 0, 0);
    Ui_ClearPanelRows(SCENE_Y / 8, 24);               // the parchment's rows below the header: the stall shows
}

static void SceneOff(void)
{
    REG_BG2CNT_SUB = sOldCnt;
    bgSetScroll(SCN_BG, 0, 0);
    REG_BLDCNT_SUB = 0;
    REG_BLDY_SUB = 0;
    u16 *map = (u16 *)((u8 *)BG_GFX_SUB + SCN_MAP_BASE * 0x800);
    for (int i = 0; i < 0x400; i++)
        map[i] = 0;
    sShown = -1;
}

// ------------------------------------------------------------------ data

static const ItemStack *Sell(void)      // the stack picked (NULL: none, or it has gone)
{
    if (sSellAt < 0)
        return NULL;
    const ItemStack *st = &gInv.slot[sSellAt >> 8][sSellAt & 255];
    if (st->item == sSellItem && st->count)
        return st;
    sSellAt = -1;
    return NULL;
}

static void Build(void)
{
    const ItemStack *st = Sell();
    if (st && sQty > st->count)
        sQty = st->count;
    Market_Offers(sOffers);
    for (int g = 0; g < GM_STALLS; g++)
        GM_Offers(g, sGm[g]);
    sStamp = gInvStamp;
}

static int MineSpots(void) { return gMarket.slots + Market_CanExpand(); }     // last: rent more space
static int MinePages(void) { return (MineSpots() + SPOTS - 1) / SPOTS; }
static int Pages(void) { return sMode == MODE_STALLS ? STALLS : MinePages(); }

enum { SPOT_NONE, SPOT_OFFER, SPOT_LISTING, SPOT_FREE, SPOT_RENT, SPOT_GRIST };
// what spot i of the counter in view holds; *k = offer / listing slot
static int SpotKind(int i, int *k)
{
    if (GristStall()) {
        *k = i;
        return sGm[sStall - PSTALLS][i].item == ITEM_EMPTY ? SPOT_NONE : SPOT_GRIST;
    }
    if (sMode == MODE_STALLS) {
        *k = sStall * SPOTS + i;
        return sOffers[*k].item == ITEM_EMPTY ? SPOT_NONE : SPOT_OFFER;
    }
    *k = sPage * SPOTS + i;
    if (*k < gMarket.slots)
        return gMarket.list[*k].item == ITEM_EMPTY ? SPOT_FREE : SPOT_LISTING;
    return *k == gMarket.slots && Market_CanExpand() ? SPOT_RENT : SPOT_NONE;
}

static u16 SpotItem(int i, u16 *count, const ItemEnh **enh)
{
    int k, kind = SpotKind(i, &k);
    *count = 0;
    *enh = NULL;
    if (kind == SPOT_OFFER) {
        *count = sOffers[k].count;
        *enh = &sOffers[k].enh;
        return sOffers[k].item;
    }
    if (kind == SPOT_GRIST) {
        *count = 1;
        return sGm[sStall - PSTALLS][k].item;
    }
    if (kind == SPOT_LISTING) {
        *count = Market_Left(k);
        *enh = &gMarket.list[k].enh;
        return gMarket.list[k].item;
    }
    return ITEM_EMPTY;
}

// ------------------------------------------------------------------ drawing: the stall

static void Pill(int x, int y, int w, int h, const char *s, u8 ink, u8 edge)
{
    Text_Pill(x, y, w, h, TC_CHIP_OFF, edge);
    Text_DrawCentered(x + w / 2, y + (h - 11) / 2 + 1, s, ink);
}

static void Tag(int x, int y, int w, int h, const char *s, u8 ink, u8 edge)   // a price tag: the small font
{
    Text_Pill(x, y, w, h, TC_CHIP_OFF, edge);
    Text_SetSmall(true);
    Text_DrawCentered(x + w / 2, y + (h - TEXT_SMALL_LINE_H) / 2, s, ink);
    Text_SetSmall(false);
}

// The Seasonal Stall's banner:
// it hangs from the name board over the awning, in the season's colour, with the
// celebration's name and the day it ends.
#define BANNER_W 150
#define BANNER_Y (SIGN_Y + 15)
static void DrawBanner(void)
{
    const GmSeasonDef *se = GristStall() ? GM_Season(sStall - PSTALLS) : NULL;
    if (!se)
        return;
    static const u8 kInk[] = { TC_RARE, TC_RED, TC_GREEN, TC_GOLD, TC_LEGEND };   // GM_INK_*
    static const char *const kMonth[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov",
                                          "Dec" };
    u8 ink = kInk[se->ink < sizeof kInk ? se->ink : 3];
    char b[40];
    int x = SIGN_CX - BANNER_W / 2;
    for (int k = 0; k < 2; k++) {                           // swallow-tail ends behind it
        int ex = k ? x + BANNER_W - 2 : x - 6;
        Text_FillRect(ex, BANNER_Y + 4, 8, 16, ink);
        Text_FillRect(k ? ex + 5 : ex, BANNER_Y + 10, 3, 4, TC_CLEAR);
    }
    Text_Pill(x, BANNER_Y, BANNER_W, 24, TC_CHIP_OFF, ink);
    snprintf(b, sizeof b, "\x82 %s \x82", se->name);
    Text_DrawCentered(SIGN_CX, BANNER_Y + 2, b, ink);
    int m = se->to / 100, d = se->to % 100;
    snprintf(b, sizeof b, "Celebrating until %s %d", kMonth[(m >= 1 && m <= 12) ? m - 1 : 0], d);
    Text_SetSmall(true);
    Text_DrawCentered(SIGN_CX, BANNER_Y + 14, b, TC_MUTED);
    Text_SetSmall(false);
}

static void DrawSign(void)
{
    char b[40], nm[24];
    Text_FillRect(SIGN_CX - SIGN_W / 2, SIGN_Y - 1, SIGN_W, 13, TC_CLEAR);
    if (GristStall()) {
        snprintf(b, sizeof b, "%s", GM_StallName(sStall - PSTALLS));
    } else if (sMode == MODE_STALLS) {
        Market_SellerName(sStall * SPOTS, nm, sizeof nm);
        snprintf(b, sizeof b, "%s's Stall", nm);
    } else if (gPlayer.name[0]) {
        snprintf(b, sizeof b, "%s's Stall", gPlayer.name);
    } else {
        snprintf(b, sizeof b, "Your Stall");
    }
    if (Text_Width(b) > SIGN_W - 6) {                   // a long name: just the name
        char *q = strstr(b, "'s Stall");
        if (q)
            *q = 0;
    }
    // dark ink straight on the board's wood grain was hard to read: a parchment plate inside the board
    int tw = Text_Width(b), pw = (tw > SIGN_W - 12 ? SIGN_W - 12 : tw) + 10;
    bool mine = sMode == MODE_MINE;
    Text_Pill(SIGN_CX - pw / 2, SIGN_Y - 1, pw, 12, mine ? PC_PAPER : TC_CHIP_OFF, mine ? PC_FOLD : TC_CHIP_EDGE);
    Text_SetFlat(mine);
    if (tw > SIGN_W - 12)
        Text_DrawEllipsis(SIGN_CX - pw / 2 + 5, SIGN_Y, pw - 10, b, mine ? PC_INK : TC_WHITE);
    else
        Text_DrawCentered(SIGN_CX, SIGN_Y, b, mine ? PC_INK : TC_WHITE);
    Text_SetFlat(false);
    DrawBanner();
}

static void DrawArrows(void)
{
    if (sPick || sSel >= 0)                            // a card / the sale panel is over them (Redraw cleared them)
        return;
    Text_FillRect(1, ARROW_Y - 1, ARROW_W + 3, ARROW_H + 2, TC_CLEAR);
    Text_FillRect(256 - ARROW_W - 4, ARROW_Y - 1, ARROW_W + 3, ARROW_H + 2, TC_CLEAR);
    if (Pages() <= 1)
        return;
    Pill(2, ARROW_Y, ARROW_W, ARROW_H, "<", TC_WHITE, TC_GOLD);
    Pill(256 - ARROW_W - 3, ARROW_Y, ARROW_W, ARROW_H, ">", TC_WHITE, TC_GOLD);
}

static void DrawBar(void)
{
    char b[40], t[16];
    if (sPick)                                         // (the drawer is there)
        return;
    Text_FillRect(0, BAR_Y - 2, 256, 20, TC_CLEAR);
    if (sMode == MODE_MINE) {
        Part_Button(MODE_X, BAR_Y, MODE_W, "Stalls", true, 0);
        snprintf(b, sizeof b, "%d / %d listed", Market_Used(), gMarket.slots);
        Text_DrawCentered(INFO_X + INFO_W / 2, BAR_Y + 1, b, TC_WHITE);
        if (MinePages() > 1) {
            snprintf(t, sizeof t, "%d/%d", sPage + 1, MinePages());
            Part_SmallR(INFO_X + INFO_W - 2, BAR_Y + 5, t, PC_FOLD);
        }
        Part_Button(BACK_X, BAR_Y, BACK_W, "Back", true, TC_RED);
        return;
    }
    Pill(MODE_X, BAR_Y, MODE_W, 16, "My Shop", TC_WHITE, TC_GOLD);
    Text_Pill(INFO_X, BAR_Y, INFO_W, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    {                                                  // "Stall 2/3   restock 1h 05m" (the time alone if tight)
        snprintf(b, sizeof b, "Stall %d/%d", sStall + 1, STALLS);
        int x = Text_Draw(INFO_X + 5, BAR_Y + 2, b, TC_WHITE);
        Duration(t, sizeof t, Market_RestockIn());
        snprintf(b, sizeof b, "restock %s", t);
        if (x + 6 + Text_Width(b) > INFO_X + INFO_W - 5)
            snprintf(b, sizeof b, "%s", t);
        Text_DrawRight(INFO_X + INFO_W - 5, BAR_Y + 2, b, TC_MUTED);
    }
    Pill(BACK_X, BAR_Y, BACK_W, 16, "Back", TC_WHITE, TC_RED);
}

static void PriceTag(int cx, int y, const char *s, bool gold, int dx)     // paper on a string, dx: swung aside
{
    Text_SetSmall(true);
    int w = Text_Width(s) + 13, x = cx - w / 2 + dx;
    u8 c = gold ? TC_GOLD : PC_PAPER;
    Text_FillRect(cx, y - 3, 1, 3, PC_PAPER);
    Text_FillRect(x + 2, y + 1, w, 9, PC_DARK);
    Text_FillRect(x + 2, y, w - 2, 9, c);
    Text_FillRect(x, y + 2, 2, 5, c);
    Text_FillRect(x + 1, y + 1, 1, 7, c);
    Text_FillRect(x + 4, y + 4, 2, 2, PC_DARK);
    Text_SetFlat(true);
    Text_Draw(x + 9, y + 2, s, PC_INK);
    Text_SetFlat(false);
    Text_SetSmall(false);
}

static int SwingAt(int k)
{
    static const s8 kSwing[15] = { 4, 3, 1, -2, -3, -2, 0, 2, 2, 1, -1, -1, 0, 1, 0 };
    return sSwingT && k == sSwingK ? kSwing[(SWING - sSwingT) * 15 / SWING] : 0;
}

static void DrawSpot(int i)
{
    int cx = kSpotX[i];
    char b[24], q[12];
    Text_FillRect(cx - TAG_W / 2 - 1, ICON_Y - 4, TAG_W + 2, (sPick ? DRAWER_Y : TAG_Y + 13) - (ICON_Y - 4), TC_CLEAR);
    u16 count;
    const ItemEnh *enh;
    u16 item = SpotItem(i, &count, &enh);
    int k, kind = SpotKind(i, &k);
    const ItemStack *put = sPick && kind == SPOT_FREE && k == Market_FreeSlot() ? Sell() : NULL;
    if (put) {                                          // the piece on the tag board tries its mat
        item = put->item;
        count = sQty;
    }
    bool hide = sWalkT || (kind == SPOT_OFFER && sOffers[k].bought);   // sold: gone from the mat
    // (an open card needs no hiding: it's on the text layer, over the wares' sprites)
    int lift = 0;
    if (sDropT)
        lift = -(sDropT * sDropT) / 3;                   // the wares drop onto the mats after a walk
    else if (i == sSel)
        lift = -2 - ((sBob >> 3) & 1);                   // the one you're looking at hovers
    SubGfx_SetCellBig((u8)i, item == ITEM_EMPTY || hide ? ITEM_NONE : item, cx - 12, ICON_Y + lift, false);
    if (hide || sWalkT)
        return;
    if (i == sSel || put)
        UiSlot_Ring(cx - 15, ICON_Y - 3, 30, TC_GOLD);
    switch (kind) {
    case SPOT_OFFER: {
        const MarketOffer *o = &sOffers[k];
        if (o->bought) {
            Tag(cx - TAG_W / 2, TAG_Y, TAG_W, 11, "Sold", TC_RED, TC_RED);
            break;
        }
        Ui_FormatShort(q, sizeof q, o->price);
        snprintf(b, sizeof b, "\x80%s", q);
        Tag(cx - TAG_W / 2, TAG_Y, TAG_W, 11, b, gPlayer.meso >= o->price ? TC_GOLD : TC_RED, TC_CHIP_EDGE);
        break;
    }
    case SPOT_LISTING: {
        Ui_FormatShort(q, sizeof q, gMarket.list[k].unitPrice);
        PriceTag(cx, sPick ? MTAG_Y : TAG_Y, q, i == sSel || (sSwingT && k == sSwingK), SwingAt(k));
        break;
    }
    case SPOT_FREE:
        if (!sPick)
            PriceTag(cx, TAG_Y, "+ Sell", false, 0);
        break;
    case SPOT_RENT:
        snprintf(b, sizeof b, "+%d mats", MARKET_SLOT_STEP);
        if (!sPick)
            PriceTag(cx, TAG_Y, b, false, 0);
        break;
    case SPOT_GRIST: {                                  // a Grist price, or "Owned"
        const GmOffer *g = &sGm[sStall - PSTALLS][k];
        if (GM_Owned(g)) {
            Tag(cx - TAG_W / 2, TAG_Y, TAG_W, 11, "Owned", TC_GREEN, TC_GREEN);
            break;
        }
        snprintf(b, sizeof b, "\x82%u", g->grist);
        Tag(cx - TAG_W / 2, TAG_Y, TAG_W, 11, b, gPlayer.grist >= g->grist ? TC_RARE : TC_RED, TC_RARE);
        break;
    }
    }
    if (item != ITEM_EMPTY && !(kind == SPOT_OFFER && sOffers[k].bought) && (count > 1 || (kind == SPOT_LISTING && sMode != MODE_MINE))) {
        snprintf(q, sizeof q, "x%u", count);
        bool mine = sMode == MODE_MINE;
        Text_SetSmall(mine);
        Text_DrawOutlinedRight(cx + 16, ICON_Y + (mine ? 17 : 14) + lift, mine ? q + 1 : q, mine ? PC_DARK : TC_SHADOW, TC_WHITE);
        Text_SetSmall(false);
    }
}

static void DrawSpots(void)
{
    for (int i = 0; i < SPOTS; i++)
        DrawSpot(i);
}

// ------------------------------------------------------------------ the item card (tap an item on the counter)

static bool sDraw;
static int CT(int x, int y, const char *s, u8 c) { return sDraw ? Text_Draw(x, y, s, c) : x + Text_Width(s); }
static int CW(int x, int y, int w, const char *s, u8 c, int maxLines)
{
    if (sDraw)
        return Text_DrawWrappedN(x, y, w, s, c, maxLines);
    int n = 0;
    for (const char *p = s; *p && n < maxLines; n++) {
        const char *q = Text_WrapSkip(p, w, 1);
        if (q == p)
            break;
        p = q;
    }
    return n ? n : 1;
}

// what the item is: name, rarity, then its stats (gear: vs what you wear) / effect / description
static bool sNoSet;                     // a card too tall even with one set line: leave the set out

static int ItemLines(int x, int y, int w, u16 item, const ItemEnh *enh)
{
    const ItemData *it = &gItems[item];
    char b[48], t[16];
    Enh_Name(b, sizeof b, item, Enh_Empty(enh) ? NULL : enh);
    y += Text_LineH() * CW(x, y, w - 8, b, Text_RarityColor(it->rarity), 2);   // (the card's x on its right)
    // the rarity, with what one is worth on the market on the right ("Uncommon    worth 1.7K")
    const char *rn = Text_RarityName(it->rarity);
    int ex = CT(x, y, rn ? rn : "Common", rn ? Text_RarityColor(it->rarity) : TC_MUTED);
    Ui_FormatShort(t, sizeof t, Market_ValueOf(item, Enh_Empty(enh) ? NULL : enh, Market_Now()));
    snprintf(b, sizeof b, "worth \x80%s", t);
    if (ex + 6 + Text_Width(b) > x + w)
        snprintf(b, sizeof b, "~\x80%s", t);           // tight: "Uncommon   ~1.7K"
    if (sDraw)
        Text_DrawRight(x + w, y, b, TC_MUTED);
    y += Text_LineH();
    if (it->type == ITYPE_EQUIP || it->type == ITYPE_CASH) {
        y = UiCard_Gear(x, y, w, item, Enh_Empty(enh) ? NULL : enh, sDraw);
        if (!sNoSet)
            y = UiCard_SetLines(x, y, w, item, sDraw);
    } else if (it->type == ITYPE_USE && it->use->scroll) {
        const ScrollDef *sc = it->use->scroll;
        snprintf(b, sizeof b, "%u%% for %s", Enh_Chance(item), Enh_ScrollFor(item));   // group scrolls
        y += Text_LineH() * CW(x, y, w, b, TC_MUTED, 2);
        for (int i = 0; i < sc->modCount && i < 3; i++) {
            snprintf(b, sizeof b, "%s +%d%s", gStatLabel[sc->mods[i].stat], sc->mods[i].value,
                     Stat_IsPct(sc->mods[i].stat) ? "%" : "");
            CT(x, y, b, TC_WHITE);
            y += Text_LineH();
        }
    } else if (it->type == ITYPE_USE) {
        Player_UseText(item, b, sizeof b);
        y += Text_LineH() * CW(x, y, w, b, TC_GREEN, 2);
    } else {
        y += Text_LineH() * CW(x, y, w, Item_Desc(item), TC_MUTED, 3);
    }
    return y;
}

// the deal's row: text on the left, the button on its right (the button is part of the row: a tall gear card
// still fits above the counter's bar)
static int DealRow(int x, int y, int w, const char *txt, u8 col, const char *act, bool can)
{
    int bw = Text_Width(act) + 14;
    sBtnX = x + w - bw;
    sBtnY = y - 2;
    sBtnW = bw;
    if (sDraw) {
        Text_DrawEllipsis(x, y, w - bw - 4, txt, col);
        Text_Pill(sBtnX, sBtnY, bw, 12, can ? TC_CHIP_ON : TC_CHIP_OFF, can ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(sBtnX + bw / 2, sBtnY + 2, act, can ? TC_GREEN : TC_MUTED);
    }
    return y + Text_LineH() + 4;
}

// the selected spot's card from (x, y): the item, then the deal with its button. Returns the y below it.
static int CardBody(int x, int y)
{
    int w = sCardW - 12, k, kind = SpotKind(sSel, &k);
    char b[48], t[24];
    const char *note = sNote;                          // what was refused, else what stands in the way
    if (sDraw)                                         // close
        Text_DrawRight(sCardX + sCardW - 4, sCardY + 3, "x", TC_MUTED);
    if (kind == SPOT_RENT) {
        CT(x, y, "Rent more space", TC_GOLD);
        y += Text_LineH() + 2;
        snprintf(b, sizeof b, "%d more mats on your", MARKET_SLOT_STEP);
        CT(x, y, b, TC_WHITE);
        y += Text_LineH();
        snprintf(b, sizeof b, "counter (%d of %d)", gMarket.slots, MARKET_LISTINGS);
        CT(x, y, b, TC_WHITE);
        y += Text_LineH();
        snprintf(b, sizeof b, "You have %lu", (unsigned long)gPlayer.grist);
        int ex = CT(x, y, b, gPlayer.grist >= MARKET_SLOT_GRIST ? TC_MUTED : TC_RED);
        CT(ex + 1, y, "\x82", TC_RARE);
        y += Text_LineH() + 4;
        bool can = gPlayer.grist >= MARKET_SLOT_GRIST;  // a permit, not a trade: works anywhere
        snprintf(b, sizeof b, "%d \x82", MARKET_SLOT_GRIST);
        y = DealRow(x, y, w, b, TC_RARE, "Rent", can);
        if (!can && !note)
            note = "Not enough Grist";
    } else if (kind == SPOT_GRIST) {                   // a Grist cosmetic / mount: one of a kind
        const GmOffer *g = &sGm[sStall - PSTALLS][k];
        const ItemData *it = &gItems[g->item];
        y += Text_LineH() * CW(x, y, w - 8, it->name, Text_RarityColor(it->rarity), 2);
        if (g->mount >= 0) {
            const MountDef *m = &gMounts[g->mount];
            CT(x, y, "Mount", TC_RARE);
            y += Text_LineH();
            snprintf(b, sizeof b, "Speed +%u%%, takes %u%% of hits", m->speed, m->guard);
            y += Text_LineH() * CW(x, y, w, b, TC_GREEN, 2);
            y += Text_LineH() * CW(x, y, w, "Ride it from the Grist page.", TC_MUTED, 2);
        } else {
            snprintf(b, sizeof b, "Cosmetic: %s", gSlotInfo[it->slot].name);
            CT(x, y, b, TC_RARE);
            y += Text_LineH();
            y += Text_LineH() * CW(x, y, w, Item_Desc(g->item), TC_MUTED, 3);
        }
        y += 4;
        bool own = GM_Owned(g), can = !own && gPlayer.grist >= g->grist;
        snprintf(b, sizeof b, "%u \x82", g->grist);
        y = DealRow(x, y, w, b, own ? TC_MUTED : TC_RARE, own ? "Owned" : "Buy", can);
        if (!own && !can && !note)
            note = "Not enough Grist";
    } else {
        u16 count;
        const ItemEnh *enh;
        u16 item = SpotItem(sSel, &count, &enh);
        y = ItemLines(x, y, w, item, enh) + 4;
        bool town = InTown();
        if (kind == SPOT_OFFER) {
            const MarketOffer *o = &sOffers[k];
            Ui_FormatThousands(t, sizeof t, o->price);
            if (count > 1)
                snprintf(b, sizeof b, "x%u \x80%s", count, t);
            else
                snprintf(b, sizeof b, "\x80%s", t);
            s32 disc = clamp_s32(gPlayer.stats.v[STAT_SHOP_DISCOUNT], 0, 75);
            if (disc > 0 && !o->bought) {               // haggled
                snprintf(t, sizeof t, " -%d%%", (int)disc);
                strncat(b, t, sizeof b - strlen(b) - 1);
            }
            bool can = !o->bought && gPlayer.meso >= o->price && town;
            y = DealRow(x, y, w, b, o->bought ? TC_MUTED : TC_GOLD, o->bought ? "Sold" : "Buy", can);
            if (!o->bought && gPlayer.meso < o->price && !note)
                note = "Not enough meso";
        } else {
            const MarketListing *l = &gMarket.list[k];
            Ui_FormatShort(t, sizeof t, l->unitPrice);
            snprintf(b, sizeof b, "\x80%s each, %u/%u sold", t, l->sold, l->count);
            CT(x, y, b, TC_GOLD);
            y += Text_LineH() + 3;
            Duration(t, sizeof t, Market_SecsToNext(k));
            snprintf(b, sizeof b, "Next sale in %s", t);
            CT(x, y - 3, b, TC_WHITE);
            y += Text_LineH() + 1;
            y = DealRow(x, y, w, "", TC_WHITE, "Take down", town);
        }
        if (!town && !note)
            note = "Trading is done in towns";
    }
    if (note)
        y += Text_LineH() * CW(x, y, w, note, TC_RED, 2);
    return y;
}

// beside the item: over the half of the counter away from it (x 2..126 / 130..254)
static void CardPlace(void)
{
    sCardW = CARD_W + 12;
    sCardX = kSpotX[sSel] < 128 ? 256 - sCardW - 2 : 2;
}

static void ClearCard(void)
{
    if (sCardW)
        Text_FillRect(sCardX, sCardY, sCardW, sCardH, TC_CLEAR);
    sCardW = 0;
}

static void DrawCard(void)
{
    if (sSel < 0) {
        ClearCard();
        return;
    }
    CardPlace();
    Text_SetSmall(true);                                // (the market's text in the small font)
    sDraw = false;
    int h = CardBody(0, 0) + 6;
    sNoSet = false;
    for (int cap = 2; h > CARD_BOT - CARD_TOP && cap >= -1; cap--) {
        if (cap >= 0)
            gUiSetTierCap = cap;                        // too tall: fewer set-bonus lines,
        else
            sNoSet = true;                              // then none (the bag's card has them all)
        h = CardBody(0, 0) + 6;
    }
    if (CARD_TOP + h > BAR_Y - 4)
        h = 190 - CARD_TOP;                             // into the bar: cover it to the bottom on this side
    sCardH = h;
    sCardY = CARD_TOP;
    sDraw = true;
    Text_Pill(sCardX, sCardY, sCardW, sCardH, TC_CHIP_OFF, TC_CHIP_EDGE);
    CardBody(sCardX + 6, sCardY + 4);
    Text_SetSmall(false);
    gUiSetTierCap = 99;
}

// ------------------------------------------------------------------ My Shop: the drawer and the tag board

static void Board(int h)                                // the paper, hung from the awning
{
    Text_FillRect(0, SCENE_Y, 256, BOARD_Y + BOARD_H + 3 - SCENE_Y, TC_CLEAR);
    Text_FillRect(20, SCENE_Y, 1, BOARD_Y - SCENE_Y, PC_PAPER);
    Text_FillRect(235, SCENE_Y, 1, BOARD_Y - SCENE_Y, PC_PAPER);
    Part_Paper(BOARD_X, BOARD_Y, BOARD_W, h);
}

static bool Fits(const char *s, int w, int n)           // whole words in n lines of w px
{
    if (*Text_WrapSkip(s, w, n))
        return false;
    for (char t[32]; *s; s += *s == ' ') {
        int k = 0;
        for (; *s && *s != ' '; s++)
            if (k < (int)sizeof t - 1)
                t[k++] = *s;
        t[k] = 0;
        if (Text_Width(t) > w)
            return false;
    }
    return true;
}

// its name in up to n lines (a long one in the small letters), item level (gear) and the line s under it; w px wide
static void BoardItem(u16 item, const ItemEnh *enh, int w, int n, const char *s)
{
    char b[96];
    Enh_Name(b, sizeof b, item, enh);
    Text_SetFlat(true);
    u8 rar = gItems[item].rarity;
    int in = rar ? 4 : 0;                               // a rare piece: its colour as a ribbon beside the name, the name in ink
    bool small = !Fits(b, w - in, n);
    Text_SetSmall(small);
    int y = BOARD_Y + (small ? 4 : 2), y0 = y;
    y += Text_LineH() * Text_DrawWrappedN(BOARD_X + 5 + in, y, w - in, b, PC_INK, small ? n + 1 : n);
    Text_SetSmall(false);
    if (rar) {
        Text_FillRect(BOARD_X + 4, y0 + (small ? 0 : 2), 3, y - y0 - (small ? 1 : 2), PC_INK);
        Text_FillRect(BOARD_X + 5, y0 + (small ? 1 : 3), 1, y - y0 - (small ? 3 : 4), Part_Rarity(rar, true));
    }
    y += 3;
    int lv = gItems[item].type == ITYPE_EQUIP ? Gear_Level(item, enh) : 0;
    if (lv > 0) {
        snprintf(b, sizeof b, "Item level %d", lv);
        Part_Small(BOARD_X + 5, y, b, TC_MUTED);
        y += 8;
    }
    Part_Small(BOARD_X + 5, y, s, TC_MUTED);
    Text_SetFlat(false);
}

// what that many bring: the tax is taken and rounded unit by unit, as they sell (market.c Market_Advance); units sold together
// round once, so never less than this
static u32 Paid(u32 unit, u32 n) { return (u32)((u64)unit * (100 - MARKET_TAX_PCT) / 100) * n; }

static const char *SellWhy(u8 tab, u8 idx)              // why that stack can't go on a mat (NULL: it can)
{
    static char hb[48];
    const ItemEnh *enh = Inv_Enh(tab, idx);
    if (!InTown())
        return "Trading is done in towns";
    if (enh && Enh_Fav(enh))                            // un-star it in the Bag first
        return "Favourite: not listed";
    int held = Loadout_Holds(gInv.slot[tab][idx].item, enh);    // a loadout needs it
    if (held >= 0) {
        Loadout_HeldText(held, "not listed", hb, sizeof hb);
        return hb;
    }
    return NULL;
}

static u8 SellMark(u8 tab, u8 idx)
{
    return sSellAt == (tab << 8 | idx) ? PMARK_SEL : SellWhy(tab, idx) ? PMARK_OFF : PMARK_NONE;
}

static const ItemEnh *SellEnh(void)
{
    const ItemEnh *e = Inv_Enh((u8)(sSellAt >> 8), (u8)sSellAt);
    return !e || Enh_Empty(e) ? NULL : e;
}

static u32 Ask(u32 value)
{
    u32 a = (u32)((u64)value * sAskPct / 100);
    return a ? a : 1;
}

static void DrawBoard(void)                             // the piece picked: price, how many, what it brings
{
    char b[48], t[24];
    const ItemStack *st = Sell();
    if (!st)
        return;
    const ItemEnh *enh = SellEnh();
    u32 value = Market_ValueOf(st->item, enh, Market_Now()), ask = Ask(value);
    Board(BOARD_H);
    Ui_FormatThousands(t, sizeof t, value);
    snprintf(b, sizeof b, "Worth %s", t);
    BoardItem(st->item, enh, 75, 2, b);
    Text_FillRect(89, BOARD_Y + 4, 1, BOARD_H - 9, PC_FOLD);
    Text_FillRect(182, BOARD_Y + 4, 1, BOARD_H - 9, PC_FOLD);
    // the price: large, its slider, the % of what it is worth
    Ui_FormatThousands(t, sizeof t, ask);
    Text_SetFlat(true);
    if (Part_BigW(t) <= 88)
        Part_Big(136, BOARD_Y + 1, t, PC_INK);
    else
        Text_DrawCentered(136, BOARD_Y + 9, t, PC_INK);
    snprintf(b, sizeof b, "%u%%", sAskPct);
    Text_DrawCentered(136, BOARD_Y + 47, b, TC_MUTED);
    Text_SetFlat(false);
    int kx = SLIDE_X + SLIDE_W * (sAskPct - ASK_MIN) / (ASK_MAX - ASK_MIN);
    int nx = SLIDE_X + SLIDE_W * (100 - ASK_MIN) / (ASK_MAX - ASK_MIN);
    Text_FillRect(SLIDE_X, BOARD_Y + 36, SLIDE_W, 3, PC_FOLD);
    Text_FillRect(SLIDE_X, BOARD_Y + 36, SLIDE_W, 1, TC_MUTED);
    Text_FillRect(nx, BOARD_Y + 33, 1, 9, TC_MUTED);   // what it is worth
    Text_Pill(kx - 3, BOARD_Y + 32, 7, 11, TC_GOLD, PC_BRASS);
    Part_Button(92, BOARD_Y + 30, 14, "-", sAskPct > ASK_MIN, 0);
    Part_Button(167, BOARD_Y + 30, 14, "+", sAskPct < ASK_MAX, 0);
    // how many, how long, what you get; or why not
    const char *why = SellWhy((u8)(sSellAt >> 8), (u8)sSellAt);
    if (!why)
        why = sNote;
    if (st->count > 1) {
        static const struct { u8 x, w; const char *s; } kQ[3] = { { 185, 14, "1" }, { 201, 24, "Half" }, { 227, 20, "All" } };
        u16 q[3] = { 1, (u16)((st->count + 1) / 2), st->count };
        for (int k = 0; k < 3; k++) {
            bool on = sQty == q[k];
            Text_Pill(kQ[k].x, BOARD_Y + 4, kQ[k].w, 11, on ? PC_BRASS : PC_FOLD, on ? TC_GOLD : TC_MUTED);
            Text_SetFlat(!on);
            Part_SmallC(kQ[k].x + kQ[k].w / 2, BOARD_Y + 7, kQ[k].s, on ? TC_WHITE : PC_INK);
            Text_SetFlat(false);
            Focus_Add(kQ[k].x, BOARD_Y + 4, kQ[k].w, 11);
        }
        for (int d = 0; d < 2; d++) {
            int x = d ? 234 : 185;
            Text_Pill(x, BOARD_Y + 18, 13, 13, PC_BRASS, TC_GOLD);
            Text_DrawCentered(x + 6, BOARD_Y + 18, d ? "+" : "-", TC_WHITE);
            Focus_Add(x, BOARD_Y + 18, 13, 13);
        }
        snprintf(b, sizeof b, "%u/%u", sQty, st->count);
        Text_SetFlat(true);
        if (Text_Width(b) <= 34)
            Text_DrawCentered(216, BOARD_Y + 18, b, PC_INK);
        else
            Part_SmallC(216, BOARD_Y + 22, b, PC_INK);
        Text_SetFlat(false);
    }
    Focus_Add(92, BOARD_Y + 30, 14, 15);
    Focus_Add(167, BOARD_Y + 30, 14, 15);
    Text_SetFlat(true);
    if (why) {
        Text_SetSmall(true);
        Text_DrawWrappedN(185, BOARD_Y + 34, 62, why, PC_WAX, 3);
        Text_SetSmall(false);
    } else {
        Duration(t, sizeof t, Market_SecsPerUnit(st->item, ask, value) * sQty);
        snprintf(b, sizeof b, "Sells in ~%s", t);
        Part_Small(185, BOARD_Y + 34, b, TC_MUTED);
        Ui_FormatThousands(t, sizeof t, Paid(ask, sQty));
        Part_Small(185, BOARD_Y + 42, "You get", TC_MUTED);
        Text_DrawRight(247, BOARD_Y + 48, t, TC_GREEN);
    }
    Text_SetFlat(false);
}

static void DrawDrawer(void)
{
    Text_FillRect(0, DRAWER_Y, 256, 1, PC_BRASS);
    Text_FillRect(0, DRAWER_Y + 1, 256, 1, TC_GOLD);
    Text_FillRect(0, DRAWER_Y + 2, 256, 1, PC_BRASS);
    Text_FillRect(0, DRAWER_Y + 3, 256, 192 - DRAWER_Y - 3, TC_CLEAR);
    Focus_Begin();
    Pockets_Draw(&sPk);
    if (!sPk.count) {
        Part_Paper(46, 159, 100, 19);
        Text_SetFlat(true);
        Text_DrawCentered(96, 162, "Nothing to sell", PC_INK);
        Text_SetFlat(false);
    }
    bool can = Sell() && !SellWhy((u8)(sSellAt >> 8), (u8)sSellAt);
    Part_Button(SIDE_X, 154, 29, "", false, PC_FOLD);   // what kind is shown
    Part_SmallC(SIDE_X + 14, 159, sPk.cat ? gInvTabName[sPk.cat - 1] : "All", TC_WHITE);
    Part_Button(SIDE_X + 31, 154, 31, "List", can, 0);
    Part_Button(SIDE_X, 173, 62, "Back", true, TC_RED);
    Focus_Add(SIDE_X, 154, 29, 15);
    Focus_Add(SIDE_X + 31, 154, 31, 15);
    Focus_Add(SIDE_X, 173, 62, 15);
}

static void DrawPick(void)
{
    DrawDrawer();
    if (Sell())
        DrawBoard();
    else
        DrawSign();
    Focus_Draw();
}

static void DrawListed(void)                            // a listing's own tag: sold, earned, the next sale
{
    char b[48], t[24];
    int k;
    SpotKind(sSel, &k);
    const MarketListing *l = &gMarket.list[k];
    sCardX = BOARD_X;
    sCardY = BOARD_Y;
    sCardW = BOARD_W;
    sCardH = BOARD_H;
    Board(BOARD_H);
    Ui_FormatThousands(t, sizeof t, l->unitPrice);
    snprintf(b, sizeof b, "%s each", t);
    BoardItem(l->item, Enh_Empty(&l->enh) ? NULL : &l->enh, 100, 2, l->count > 1 ? b : t);
    Text_FillRect(112, BOARD_Y + 4, 1, BOARD_H - 9, PC_FOLD);
    Text_SetFlat(true);
    Part_Small(118, BOARD_Y + 7, "Sold", TC_MUTED);
    snprintf(b, sizeof b, "%u / %u", l->sold, l->count);
    Text_DrawRight(186, BOARD_Y + 4, b, PC_INK);
    Text_FillRect(118, BOARD_Y + 17, 68, 4, PC_FOLD);
    Text_FillRect(118, BOARD_Y + 17, l->count ? 68 * l->sold / l->count : 0, 4, TC_GREEN);
    Part_Small(118, BOARD_Y + 28, "Earned", TC_MUTED);
    Ui_FormatThousands(t, sizeof t, Paid(l->unitPrice, l->sold));
    Text_DrawRight(186, BOARD_Y + 25, t, l->sold ? TC_GREEN : TC_MUTED);
    bool town = InTown();
    if (sNote || !town) {
        Text_SetSmall(true);
        Text_DrawWrappedN(118, BOARD_Y + 41, 68, sNote ? sNote : "Trading is done in towns", PC_WAX, 2);
        Text_SetSmall(false);
    } else {
        Duration(t, sizeof t, Market_SecsToNext(k));
        snprintf(b, sizeof b, "Next sale in %s", t);
        Part_Small(118, BOARD_Y + 41, b, TC_MUTED);
    }
    Text_SetFlat(false);
    sBtnX = 193;
    sBtnY = BOARD_Y + 16;
    sBtnW = 52;
    Text_FillRect(sBtnX + 1, sBtnY + 28, sBtnW - 1, 1, PC_DARK);
    Part_Plate(sBtnX, sBtnY, sBtnW, 28, town ? PC_BRASS : PC_WOOD, town ? TC_GOLD : PC_BRASS);
    Text_DrawCentered(sBtnX + sBtnW / 2, sBtnY + 3, "Take", town ? TC_WHITE : PC_FOLD);
    Text_DrawCentered(sBtnX + sBtnW / 2, sBtnY + 14, "down", town ? TC_WHITE : PC_FOLD);
}

static void DrawRent(void)                              // four more mats: the price and what you hold, on the same paper
{
    char b[48];
    bool can = gPlayer.grist >= MARKET_SLOT_GRIST;      // a permit, not a trade: works anywhere
    sCardX = BOARD_X;
    sCardY = BOARD_Y;
    sCardW = BOARD_W;
    sCardH = BOARD_H;
    Board(BOARD_H);
    Text_SetFlat(true);
    Text_Draw(BOARD_X + 6, BOARD_Y + 3, "Rent more space", PC_INK);
    snprintf(b, sizeof b, "%d mats more, %d of %d now", MARKET_SLOT_STEP, gMarket.slots, MARKET_LISTINGS);
    Part_Small(BOARD_X + 6, BOARD_Y + 21, b, TC_MUTED);
    snprintf(b, sizeof b, "Costs %d Grist", MARKET_SLOT_GRIST);
    Part_Small(BOARD_X + 6, BOARD_Y + 32, b, PC_INK);
    if (can)
        snprintf(b, sizeof b, "You have %lu", (unsigned long)gPlayer.grist);
    else
        snprintf(b, sizeof b, "Not enough Grist: you have %lu", (unsigned long)gPlayer.grist);
    Part_Small(BOARD_X + 6, BOARD_Y + 43, b, can ? TC_GREEN : PC_WAX);
    Text_SetFlat(false);
    sBtnX = 193;
    sBtnY = BOARD_Y + 16;
    sBtnW = 52;
    Text_FillRect(sBtnX + 1, sBtnY + 28, sBtnW - 1, 1, PC_DARK);
    Part_Plate(sBtnX, sBtnY, sBtnW, 28, can ? PC_BRASS : PC_WOOD, can ? TC_GOLD : PC_BRASS);
    Text_DrawCentered(sBtnX + sBtnW / 2, sBtnY + 8, "Rent", can ? TC_WHITE : PC_FOLD);
}

#define DRW_ROW  19                                     // its rows on the scene layer
#define DRW_TILE 860                                    // past the scene's own tiles
static void Bare(bool on)                               // the drawer's own wood (tools/post_show.py) on the scene layer
{
    if (on && !sBare && sScene) {
        u8 *a = Asset_Load("ui/bd_stall_drawer.bin", NULL);
        if (a && !memcmp(a, "PDR1", 4)) {
            const u16 *p = (const u16 *)(a + 4), *m = p + 18;
            int n = p[16] > 160 ? 160 : p[16];
            u16 *map = (u16 *)((u8 *)BG_GFX_SUB + SCN_MAP_BASE * 0x800) + 32 * DRW_ROW;
            u16 *tiles = (u16 *)((u8 *)BG_GFX_SUB + SCN_TILE_BASE * 0x4000) + DRW_TILE * 16;
            Text_SetWoodPal(p);
            for (int i = 0; i < n * 16; i++)            // VRAM takes no byte writes
                tiles[i] = m[160 + i];
            for (int i = 0; i < 160; i++)
                map[i] = (u16)((DRW_TILE + m[i]) | TEXT_PAL_WOOD << 12);
        }
        free(a);
    } else if (!on && sBare)
        sShown = -1;                                    // (SceneShow puts its rows back)
    sBare = on;
}

static void PickClose(void)
{
    sPick = false;
    sSellAt = -1;
    sPk.held = 0;
    Pockets_Hide(&sPk);
}

static void PickOpen(void)
{
    sPick = true;
    sSellAt = -1;
    sPk.page = 0;
    sPk.held = 0;
    sSlide = false;
    sPage = (u8)(Market_FreeSlot() / SPOTS);            // the mat it will get
    Focus_Reset();
}

static void DoList(void)
{
    char b[48];
    const ItemStack *st = Sell();
    if (!st)
        return;
    u8 tab = (u8)(sSellAt >> 8), idx = (u8)sSellAt;
    if (SellWhy(tab, idx)) {                            // (the tag says why)
        Sfx_Play(SND_MENU_CLOSE);
        return;
    }
    ItemStack s = *st;
    const ItemEnh *enh = SellEnh();
    s.count = sQty;
    u32 ask = Ask(Market_ValueOf(s.item, enh, Market_Now()));
    int slot = Market_List(s.item, s.count, ask, enh);
    if (slot < 0) { Refuse("No free mat"); return; }
    Inv_RemoveAt(tab, idx, s.count);
    char pr[16];                                        // (the piece itself drops onto the mat: no name)
    if (s.count > 1)
        snprintf(b, sizeof b, "Listed %u", s.count);
    else {
        Ui_FormatThousands(pr, sizeof pr, ask);
        snprintf(b, sizeof b, "Listed for %s meso", pr);
    }
    Ui_ToastNow(b, TC_GOLD);
    Sfx_Play(SND_MESO);
    sSellAt = -1;
    sSwingK = (s8)slot;
    sSwingT = SWING;
    int next = Market_FreeSlot();                       // the drawer stays, the next empty mat is chosen
    if (next < 0)
        PickClose();
    sPage = (u8)((next < 0 ? slot : next) / SPOTS);
}

static void UpdatePick(const UiTouch *t)
{
    UiTouch press;
    if (!t->down && !t->held) {
        int f = Focus_Nav(gUiNav, &press);
        if (f == FOCUS_MOVED) {
            DrawPick();
            return;
        }
        if (f == FOCUS_PRESS)
            t = &press;
    }
    const ItemStack *st = Sell();
    if (st) {
        for (int d = 0; d < 2; d++)                     // the price, 10 % at a time
            if (Part_Run(t, d ? 165 : 90, BOARD_Y + 27, 19, 21)) {
                int p = sAskPct + (d ? 10 : -10);
                sAskPct = (u16)(p < ASK_MIN ? ASK_MIN : p > ASK_MAX ? ASK_MAX : p);
                DrawPick();
                return;
            }
        if (t->down && Ui_In(t->x, t->y, SLIDE_X - 3, BOARD_Y + 28, SLIDE_W + 6, 19))
            sSlide = true;
        if (sSlide) {
            if (!t->down && !t->held) {
                sSlide = false;
                return;
            }
            int p = ASK_MIN + ((t->x - SLIDE_X) * (ASK_MAX - ASK_MIN) + SLIDE_W * 5) / SLIDE_W / 10 * 10;
            p = p < ASK_MIN ? ASK_MIN : p > ASK_MAX ? ASK_MAX : p;
            if (p != sAskPct) {
                sAskPct = (u16)p;
                DrawPick();
            }
            return;
        }
        for (int d = 0; st->count > 1 && d < 2; d++)
            if (Part_Run(t, d ? 231 : 183, BOARD_Y + 16, 18, 17)) {
                sQty = (u16)(d ? (sQty < st->count ? sQty + 1 : 1) : (sQty > 1 ? sQty - 1 : st->count));
                Redraw();
                return;
            }
        if (t->down && st->count > 1 && Ui_In(t->x, t->y, 183, BOARD_Y + 1, 66, 15)) {
            sQty = t->x < 200 ? 1 : t->x < 226 ? (u16)((st->count + 1) / 2) : st->count;
            Sfx_Play(SND_CURSOR);
            Redraw();
            return;
        }
    }
    u8 tab, idx;
    switch (Pockets_Touch(&sPk, t, &tab, &idx)) {
    case POCKET_PICK: {
        s16 at = (s16)(tab << 8 | idx);
        sSellAt = sSellAt == at ? -1 : at;
        sSellItem = gInv.slot[tab][idx].item;
        sQty = gInv.slot[tab][idx].count;
        sNote = NULL;
        Sfx_Play(SND_CURSOR);
        Redraw();
        return;
    }
    case POCKET_PAGE:
        DrawPick();
        return;
    case POCKET_WAIT:
        return;
    }
    if (!t->down)
        return;
    if (Ui_In(t->x, t->y, SIDE_X - 1, 151, 31, 20)) {   // the next kind
        int k = 0;
        while (k < INV_TABS && sPk.cat && Inv_TabAt(k) + 1 != sPk.cat)
            k++;
        k = sPk.cat ? k + 1 : 0;
        sPk.cat = (u8)(k < INV_TABS ? Inv_TabAt(k) + 1 : 0);
        sPk.page = 0;
        Sfx_Play(SND_CURSOR);
        DrawPick();
    } else if (Ui_In(t->x, t->y, SIDE_X + 30, 151, 34, 20)) {
        DoList();
        Redraw();
    } else if (t->y >= 171 && t->x >= SIDE_X - 1) {
        Ui_Back();
    } else if (t->y >= SCENE_Y && t->y < DRAWER_Y && !(st && t->y < BOARD_Y + BOARD_H)) {
        PickClose();                                    // a tap on the stall
        Redraw();
    }
}

// ------------------------------------------------------------------ page

static void Redraw(void)
{
    int at;
    Build();
    if (sSel >= 0 && !sPick) {                          // its card shows what is there: rented, sold out or gone by
        int kind = SpotKind(sSel, &at);                 // now, the spot is empty (the game froze on the card of no item)
        if (kind == SPOT_NONE || kind == SPOT_FREE)
            sSel = -1;
    }
    Text_FillRect(0, SCENE_Y, 256, 192 - SCENE_Y, TC_CLEAR);
    sCardW = 0;
    static s8 look = -1;
    if (sShown >= 0 && look != (sMode == MODE_MINE)) {  // the old signs and wares go before the letters' colours do
        for (int i = 0; i < SPOTS; i++)
            SubGfx_SetCellBig((u8)i, ITEM_NONE, 0, 0, false);
        Part_Swap();
    }
    look = sMode == MODE_MINE;
    if (sMode == MODE_MINE)
        Text_SetPostLook();
    else
        Text_SetShop(false);
    if (!sPick)
        Bare(false);
    SceneShow(Scene());
    if (sPick)
        Bare(true);
    if (!sWalkT)
        DrawSign();
    DrawArrows();
    DrawBar();                                          // before the card: a tall one covers it
    int k;
    if (sPick) {
        DrawSpots();
        DrawPick();
    } else if (sSel >= 0 && SpotKind(sSel, &k) == SPOT_LISTING) {
        DrawSpots();
        DrawListed();
    } else if (sSel >= 0 && SpotKind(sSel, &k) == SPOT_RENT) {
        DrawSpots();
        DrawRent();
    } else {
        if (sSel >= 0)
            CardPlace();                                // first: its box decides which wares hide under it
        DrawSpots();
        DrawCard();
    }
}

static void Open(void)
{
    Market_Advance(true);
    Ui_PagePanel();
    SubGfx_Acquire();
    SubGfx_UseBig();
    SubGfx_WellColours(RGB15(6, 3, 2));
    sBare = false;
    sAskPct = 100;
    sPk.cat = 0;
    sSwingT = 0;
    free(sArt);
    sArt = NULL;
    sArtK = -1;
    sShown = -1;
    int idx;
    sScene = SceneArt(Scene(), &idx) != NULL;           // this page's scene now; the others when they're walked to
    if (sScene)
        SceneOn();
    sSel = -1;
    sPick = false;
    sNote = NULL;
    sNoteT = 0;
    sWalkT = sDropT = 0;
    sSwipeX = -1;
    if (sMode == MODE_MINE && sPage >= MinePages())
        sPage = 0;
    Redraw();
}

static void Close(void)
{
    PickClose();
    Bare(false);
    Text_SetShop(false);
    if (sScene)
        SceneOff();
    sScene = false;
    free(sArt);
    sArt = NULL;
    sArtK = -1;
    SubGfx_Release();
}

static void Walk(int dir)
{
    if (Pages() <= 1 || sWalkT)
        return;
    sWalkDir = (s8)dir;
    sWalkT = 1;
    sSel = -1;
    ClearCard();
    Text_FillRect(0, SCENE_Y, 256, BAR_Y - 2 - SCENE_Y, TC_CLEAR);     // tags + sign go with the old stall
    for (int i = 0; i < SPOTS; i++)
        SubGfx_SetCellBig((u8)i, ITEM_NONE, 0, 0, false);
}

static void WalkTick(void)
{
    // fade the stall to black while stepping sideways, swap, fade the next one in from the other side
    if (sWalkT <= FADE) {
        REG_BLDCNT_SUB = BLEND_FADE_BLACK | BLEND_SRC_BG2;
        REG_BLDY_SUB = (u16)(sWalkT * 16 / FADE);
        bgSetScroll(SCN_BG, sWalkDir * sWalkT * 4, 0);
        if (sWalkT == FADE) {
            int n = Pages();
            if (sMode == MODE_STALLS)
                sStall = (u8)((sStall + n + sWalkDir) % n);
            else
                sPage = (u8)((sPage + n + sWalkDir) % n);
            SceneShow(Scene());
        }
    } else {
        int t = 2 * FADE - sWalkT;                       // FADE-1 .. 0
        REG_BLDY_SUB = (u16)(t * 16 / FADE);
        bgSetScroll(SCN_BG, -sWalkDir * t * 4, 0);
    }
    if (++sWalkT > 2 * FADE) {
        sWalkT = 0;
        REG_BLDCNT_SUB = 0;
        REG_BLDY_SUB = 0;
        bgSetScroll(SCN_BG, 0, 0);
        sDropT = 6;
        Redraw();
    }
}

static void Act(void)
{
    char b[88];
    int k, kind = SpotKind(sSel, &k);
    if (kind == SPOT_RENT) {
        if (!Market_Expand()) { Refuse("Not enough Grist"); return; }
        Sfx_Play(SND_MESO);
        snprintf(b, sizeof b, "Your stall now has %d mats", gMarket.slots);
        Ui_ToastNow(b, TC_GOLD);
        return;
    }
    if (kind == SPOT_GRIST) {                          // (a delivery, not a haggle: anywhere)
        const GmOffer *g = &sGm[sStall - PSTALLS][k];
        if (GM_Owned(g)) { Refuse("You own it already"); return; }
        if (gPlayer.grist < g->grist) { Refuse("Not enough Grist"); return; }
        if (!GM_Buy(g)) { Refuse("No room in your bag"); return; }
        Sfx_Play(SND_MESO);
        snprintf(b, sizeof b, g->mount >= 0 ? "Your %s is ready to ride" : "Bought %s: wear it from your Bag",
                 g->mount >= 0 ? gMounts[g->mount].name : gItems[g->item].name);
        Ui_ToastNow(b, TC_GOLD);
        return;
    }
    if (!InTown()) { Refuse("Trading is done in towns"); return; }
    if (kind == SPOT_OFFER) {
        const MarketOffer *o = &sOffers[k];
        if (o->bought) return;
        if (gPlayer.meso < o->price) { Refuse("Not enough meso"); return; }
        if (!Market_Buy(k)) { Refuse("No room in your bag"); return; }
        char nm[72];
        Enh_Name(nm, sizeof nm, o->item, Enh_Empty(&o->enh) ? NULL : &o->enh);
        if (o->count > 1)
            snprintf(b, sizeof b, "Bought %u %s", o->count, nm);
        else
            snprintf(b, sizeof b, "Bought %s", nm);
        Ui_ToastNow(b, TC_GREEN);
        Sfx_Play(SND_MESO);
        sSel = -1;
    } else if (kind == SPOT_LISTING) {
        if (!Market_Cancel(k)) { Refuse("No room in your bag"); return; }
        Sfx_Play(SND_PICKUP);
        Ui_ToastNow("Taken down: back in your bag", TC_WHITE);
        sSel = -1;
    }
}

static void Select(int i)
{
    sNote = NULL;
    sNoteT = 0;
    int k, kind = SpotKind(i, &k);
    if (kind == SPOT_NONE || (kind == SPOT_OFFER && sOffers[k].bought)) {
        sSel = -1;
    } else if (kind == SPOT_FREE) {
        sSel = -1;
        PickOpen();
    } else {
        sSel = (s8)(sSel == i ? -1 : i);
    }
    Redraw();
}

static int SpotAt(int x, int y)
{
    if (y < ICON_Y - 6 || y >= TAG_Y + 14)
        return -1;
    for (int i = 0; i < SPOTS; i++)
        if (x >= kSpotX[i] - 26 && x < kSpotX[i] + 26)
            return i;
    return -1;
}

static bool Back(void)
{
    if (sPick) { PickClose(); Redraw(); return true; }
    if (sSel >= 0) { sSel = -1; Redraw(); return true; }
    return false;
}

static void Update(const UiTouch *t)
{
    if (sWalkT) {
        if (!UiTrans_Active())
            WalkTick();
        return;
    }
    if (sDropT) {
        sDropT--;
        DrawSpots();
    }
    if (sSwingT) {
        sSwingT--;
        int i = sSwingK - sPage * SPOTS;
        if (sMode == MODE_MINE && i >= 0 && i < SPOTS)
            DrawSpot(i);
    }
    int at, open = sSel >= 0 && !sPick ? SpotKind(sSel, &at) : SPOT_OFFER;
    if (open == SPOT_NONE || open == SPOT_FREE)             // sold out under its card: the card goes with it
        Redraw();
    if (sSel >= 0 && !(++sBob & 7))
        DrawSpot(sSel);                                  // the hovering item bobs
    // keep times and sales current (market.c also advances from the main loop)
    if ((++sTick >= 60 || sStamp != gInvStamp) && !t->held && !t->down && !t->up) {
        sTick = 0;
        Redraw();
    }
    if (sNoteT && !--sNoteT) {
        sNote = NULL;
        Redraw();
    }
    if (sPick) {
        UpdatePick(t);
        return;
    }
    u16 nav = gUiNav;
    if (nav & (KEY_LEFT | KEY_RIGHT)) {
        int dir = nav & KEY_LEFT ? -1 : 1;
        if (sSel < 0) {
            Walk(dir);
            return;
        }
        for (int i = sSel + dir; i >= 0 && i < SPOTS; i += dir) {   // the card moves to the next ware
            int k, kind = SpotKind(i, &k);
            if (kind != SPOT_NONE && kind != SPOT_FREE) {
                sSel = (s8)i;
                break;
            }
        }
        Redraw();
        return;
    }
    if (nav & KEY_A) {
        if (sSel >= 0) {
            Act();
            Redraw();
        } else {
            for (int i = 0; i < SPOTS; i++) {
                int k;
                if (SpotKind(i, &k) != SPOT_NONE) { Select(i); break; }
            }
        }
        return;
    }
    // swipe across the stall to walk
    if (t->down && sSel < 0 && t->y >= SCENE_Y + 20 && t->y < BAR_Y - 4)
        sSwipeX = (s16)t->x;
    if (t->held && sSwipeX >= 0 && (t->x - sSwipeX > 44 || sSwipeX - t->x > 44)) {
        int dir = t->x < sSwipeX ? 1 : -1;               // drag left = walk right
        sSwipeX = -1;
        Walk(dir);
        return;
    }
    if (t->up)
        sSwipeX = -1;
    if (!t->down)
        return;
    if (Ui_In(t->x, t->y, BACK_X, BAR_Y - 2, BACK_W, 20)) {
        Ui_Back();
        return;
    }
    if (Ui_In(t->x, t->y, MODE_X, BAR_Y - 2, MODE_W, 20)) {
        sMode = sMode == MODE_STALLS ? MODE_MINE : MODE_STALLS;
        sSel = -1;
        if (sPage >= MinePages())
            sPage = 0;
        sDropT = 6;
        Redraw();
        return;
    }
    if (sSel >= 0 && Ui_In(t->x, t->y, sCardX, sCardY, sCardW, sCardH)) {
        if (sCardW != BOARD_W && Ui_In(t->x, t->y, sCardX + sCardW - 16, sCardY, 16, 16)) {
            sSel = -1;
            Redraw();
            return;
        }
        if (Ui_In(t->x, t->y, sBtnX, sBtnY - 2, sBtnW, sCardW == BOARD_W ? 32 : 19)) {
            Act();
            Redraw();
        }
        return;
    }
    if (Pages() > 1 && sSel < 0) {
        if (Ui_In(t->x, t->y, 0, ARROW_Y - 4, ARROW_W + 6, ARROW_H + 8)) { Walk(-1); return; }
        if (Ui_In(t->x, t->y, 256 - ARROW_W - 6, ARROW_Y - 4, ARROW_W + 6, ARROW_H + 8)) { Walk(1); return; }
    }
    int i = SpotAt(t->x, t->y);
    if (i >= 0) {
        sSwipeX = -1;
        Select(i);
    } else if (sSel >= 0 && t->y >= SCENE_Y) {
        sSel = -1;                                       // tap the stall away from the card: put it down
        Redraw();
    }
}

const UiPageDef gPageMarket = { Open, Update, Close, Back, false, true };   // navKeys: the D-pad drives the page
