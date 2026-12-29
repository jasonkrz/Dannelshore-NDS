// Town shop page (shop.c), opened by tapping the merchant in the Bag in a town that has one: this
// town's locally sourced stock for meso (shop_discount + reputation apply). Its own look
// ("make it clear you're in an NPC shop"): a wooden counter instead of parchment, the
// shopkeeper's portrait with a speech line that greets you and answers what you do, your meso on the counter bar.
// Grist shops (Oakhaven carnival's conjurer, "same interface as a normal shop with items but make
// it a bit more magical and mysterious"): the same page in midnight velvet with gold trim, lavender cards, twinkling
// stars and the conjurer's own voice; priced in Grist (the star), no Sell tab.
// Its wonders come first:
// the Grist skills (grist.c; bought, they show in the skill web's centre) and the Free Market's slots, each
// with its skill icon, then his curios.
//
// Market + bag layout:
// Vendor grid:
//   Buy   every line at a glance in the Sell tab's satchel: pockets 6 x 2 a page (stitched, rarity wells), the price
//         under each, the pager < 1/N > where Sell has it and the picked line's name beside it. Sold out: slate icon,
//         "Sold out"; reputation-locked: slate icon, a padlock, the tier. Tap a pocket for its card, hold it for the
//         tooltip. Grist shops: the same satchel lined in velvet, the wonders first.
//   Card  (Buy) step 1, the item: icon + name (tap: the tooltip), what it does, stock and restock countdown, the price
//         each, what you hold, Buy. Step 2, the quantity: stock and the price each, [-] Buy x n [+] (held: it keeps
//         counting), the total and Buy. A wonder buys from step 1 (one rank at a time). The x or B steps back one.
//   Sell junk (Buy and Sell) and Sell marked (Sell) ask first, with the count and the total; Undo takes the sales
//   back, the last one first, until you leave (single sales too; upgraded gear keeps its upgrades). Sort puts the tab shown in order (inventory.h Inv_Sort).
//   Sell  the Bag's own tabs and its satchel: leather pockets 7 x 2 a page (stitched, rarity wells, stack counts),
//         the bag's stacks in slot order, those with no sale value dimmed. Tap one for its card (quantity, total and
//         Sell in one), hold for the tooltip.
//   Keys  (navKeys) Up / Down / Left / Right move through the pockets, A opens the card, then the quantity, then buys
//         (sells); the D-pad sets the quantity (Up / Down by 10); Up from the first row reaches the tabs, where
//         Left / Right walk Buy - Equip - Etc - Use - Cash. B steps back one, then leaves.
#include <stdio.h>
#include <string.h>

#include "textfile.h"
#include "enhance.h"
#include "heirloom.h"
#include "grist.h"
#include "market.h"
#include "fixed.h"
#include "inventory.h"
#include "loadout.h"
#include "level.h"
#include "player.h"
#include "npc.h"
#include "shop.h"
#include "companion.h"
#include "junk.h"
#include "lootfilter.h"
#include "rep.h"
#include "save.h"
#include "sfx.h"
#include "ui_upgrade.h"
#include "ui_slots.h"
#include "subgfx.h"
#include "testmode.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

// tile rows 5-8: shopkeeper strip (wood), 9-21: goods, 22-23: counter bar (wood: a row lower, the goods
// got its 8 px)
#define STRIP_Y   40
#define GOODS_Y   72
#define GOODS_END 176
#define BAR_ROW   22
#define BAR_Y     177
#define BAR_H     14
#define GRIST_BAR_ROW 21                // the Grist page's counter bar (ui_grist.c: UiShop_Velvet / UiShop_Twinkle)
#define LEAVE_X   194
#define LEAVE_W   58
// the counter bar, left to
// right: the purse, Sell junk (Buy and Sell), Sell marked, Sort (Sell), Leave. Undo sits at the end of the keeper's line.
#define JUNK_X    68
#define JUNK_W    42
#define SELLM_X   112
#define SELLM_W   50
#define UNDO_X    214
#define UNDO_Y    57
#define UNDO_W    38
#define SORT_X    164
#define SORT_W    28
#define PORTRAIT_X 4
#define PORTRAIT_Y 43
#define TAB_BUY_X  186
#define TAB_SELL_X 220
#define TAB_W      32
#define TAB_Y      (STRIP_Y + 2)

// Sell: the Bag's tabs and pockets (the Bag's 30 px slot, 4 px apart)
#define BTAB_Y    76
#define BTAB_W    37
#define PG_PREV_X 194
#define PG_NEXT_X 238
#define PG_W      12
#define POCKET_X  8                     // the leather (the page panel, recoloured as the Bag's satchel)
#define POCKET_Y  94
#define POCKET_W  240
#define POCKET_H  78
#define GCOLS     7
#define GPER      (GCOLS * 2)
#define GCELL     30
#define GPITCH    34
#define GRID_X    11
#define GRID_Y    100

// Buy: the vendor grid, in the same satchel: pockets 6 x 2 a page (cells, wells and a Grist shop's tree icons 0..11,
// by place on the page), 39 px apart across, 41 down (the price under each). A 32 px icon sprite covers its pocket and
// 1 px round it: 7 px clear of the next across, the price line between it and the next down.
#define BCOLS      6
#define BPER       (BCOLS * 2)
#define BPITCH_X   39
#define BPITCH_Y   41
#define BGRID_X    15
#define BGRID_Y    92
#define BSATCHEL_Y 90
#define BSATCHEL_H 86
#define BLABEL_W   (BPITCH_X - 5)  // a gap between neighbours: "@1,000@6,000" ran together; wider goes short ("@6K")
#define BNAME_X    4                    // the picked line's name plate, left of the pager
#define BNAME_W    (PG_PREV_X - 6 - BNAME_X)
#define WELL_EPIC  3                    // (a wonder's well: the epic tint)

// the card (over the goods area)
#define CARD_X    4
#define CARD_Y    73
#define CARD_W    248
#define CARD_H    (GOODS_END - CARD_Y)
#define CI_X      15                    // its icon's 24 px box (3 px in, the slot sat on
#define CI_Y      83                    // the card's corner)
#define CNAME_X   48
#define CNAME_Y   78
#define CNAME_W   180
#define STAT_Y    138
#define QROW_Y    156
#define MINUS_X   10
#define PLUS_X    74
#define QBTN_W    20
#define TOTAL_X   104
#define ACT_X     192
#define ACT_W     54
#define CLOSE_X   (CARD_X + CARD_W - 18)
#define QMAX_X    150                   // (shelves of 200) Buy's quantity step: [Max] left of [Buy]
#define QMAX_W    36
#define QQ_Y      134                   // Buy's quantity step: [-] Buy x n [+]
#define QM_X      40
#define QP_X      194
#define QQ_W      22

// a piece of gear's card: the tooltip (tiles 0..17 of the goods rows), then a column: icon, price, stock, the button
#define GC_TIP_TW 18
#define GC_X      146
#define GC_W      (CARD_X + CARD_W - GC_X)
#define GC_IX     156
#define GC_IY     83
#define GC_PRICE_Y 112
#define GC_QM_X   (GC_X + 5)
#define GC_QP_X   (GC_X + GC_W - 5 - QQ_W)

#define CARD_CELL 22                    // big cell of the card's icon
// the Armorer's reforge (ui_reforge.c), where a second row of pockets would be (the stock is one row)
#define RF_W      64
#define RF_X(k)   (k ? 134 : 58)        // 0 Reforge, 1 Gear powers (ui_gearpower.c)
#define RF_Y      135
#define RF_H      38
#define RF_CELL(k) (12 + (k))                   // (Sell's last two pockets: unused on Buy)
#define TREE_CARD 21                    // tree icon slot of a wonder's card (the grid's are 0..11)

static int sShop = -1;
static u8 sRfFocus;                     // the D-pad is on the Armorer's Reforge (1) or Gear powers (2), 0 = neither
static int sNext = -1;                  // Shop_SetOpen: the shop to open next

void Shop_SetOpen(int shop) { sNext = shop; }
static u16 sQty = 1;
static u8 sTick;
static bool sMystic;                // a Grist shop: the conjurer's look and voice
static u16 sToken = ITEM_NONE;      // a festival shop: the event token it takes (no Sell, no discount)
static const char *Cur(void) { return sToken != ITEM_NONE ? "\x85" : sMystic ? "\x82" : "\x80"; }   // token / Grist / meso
static char sSay[96];               // what the shopkeeper says
static u8 sSayCol;
// Sell tab: your bag, at each item's base price (the shop sells at 4x)
enum { MODE_BUY, MODE_SELL };
static u8 sMode;
static u8 sTab = ITYPE_EQUIP;              // Sell: the bag tab shown
static u8 sSell[INV_LIFE_CAP];             // its stacks' slots, in slot order (the most any tab has)
static u16 sSellCount, sSellSel;
static s16 sConfirm = -1;                  // rare or upgraded: tab << 8 | slot waiting for a second Sell tap
enum { CARD_NONE, CARD_INFO, CARD_QTY };   // Buy: the item, then its quantity (Sell's card is CARD_INFO)
static u8 sCard;
static u16 sBuySel, sBuyCount;             // Buy: the picked pocket, the lines (wonders first)
static u32 sBuySig;                        // the shown page's stock (redrawn when a line restocks)
static bool sTabsFocus;                    // the D-pad is on the tabs
static UiHold sHold;
static u32 sInvSeen;


static void BuildSell(void)
{
    sSellCount = 0;
    for (int pass = 0; pass < 2; pass++)                // the stacks marked to sell first, then the rest
        for (int i = 0; i < gInv.capacity[sTab]; i++) {
            const ItemStack *st = &gInv.slot[sTab][i];
            if (st->item != ITEM_EMPTY && st->count && SellMark_Is(st->item) == (pass == 0))
                sSell[sSellCount++] = (u8)i;
        }
    if (sSellSel >= sSellCount)
        sSellSel = sSellCount ? sSellCount - 1 : 0;
    sInvSeen = gInvStamp;
}

static const ItemStack *SellStack(int i, u8 *idx)
{
    if (i < 0 || i >= sSellCount)
        return NULL;
    *idx = sSell[i];
    return &gInv.slot[sTab][*idx];
}

static bool Sellable(u16 item) { return Junk_Price(item) > 0; }

static bool Upgraded(u8 idx)
{
    const ItemEnh *e = Inv_Enh(sTab, idx);
    return e && !Enh_Empty(e);
}

static void Duration(char *b, int n, u32 s)
{
    if (s >= 3600)       snprintf(b, n, "%luh %02lum", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
    else if (s >= 60)    snprintf(b, n, "%lum", (unsigned long)((s + 59) / 60));
    else                 snprintf(b, n, "%lus", (unsigned long)s);
}

// ------------------------------------------------------------------ wood

static u32 Hash(u32 a)
{
    a ^= a >> 16; a *= 0x7FEB352D; a ^= a >> 15; a *= 0x846CA68B; a ^= a >> 16;
    return a;
}

// The goods rows take the light-on-wood palette under the Sell tab's satchel (the Bag's), else the cream tags' one.
static bool sGoodsWood;
static bool WoodRow(int y) { return (y >> 3) < GOODS_Y / 8 || (y >> 3) >= BAR_ROW || sGoodsWood; }

static void SetGoodsWood(bool on)
{
    sGoodsWood = on;
    if (on)
        Text_SetRowsWood(GOODS_Y / 8, BAR_ROW);
    else
        Text_SetRowsDark(GOODS_Y / 8, BAR_ROW, false);
}

// Planks 12 px tall: dark seams, staggered butt joints, a few grain streaks. The grain index is the
// same brown in both palettes (TC_MUTED on the cream rows, TC_CHIP_OFF on the wood rows).
static void Wood(int y0, int y1)
{
    Text_FillRect(0, y0, 256, y1 - y0, TC_CELL);
    for (int py = y0 - (y0 % 12); py < y1; py += 12) {
        int plank = py / 12;
        if (py >= y0)
            Text_FillRect(0, py, 256, 1, TC_CHIP_EDGE);
        for (int k = 0; k < 3; k++) {                       // butt joints
            int jx = (int)(Hash(plank * 7 + k) % 90) + k * 90;
            int ya = py + 1 > y0 ? py + 1 : y0, yb = py + 12 < y1 ? py + 12 : y1;
            if (jx < 256 && yb > ya)
                Text_FillRect(jx, ya, 1, yb - ya, TC_CHIP_EDGE);
        }
        for (int k = 0; k < 5; k++) {                       // grain
            u32 h = Hash(plank * 31 + k + 1000);
            int gy = py + 3 + (int)(h % 8), gx = (int)(h >> 8) % 240, gl = 12 + (int)(h >> 16) % 40;
            if (gy >= y0 && gy < y1)
                Text_FillRect(gx, gy, gl, 1, WoodRow(gy) ? TC_CHIP_OFF : TC_MUTED);
        }
    }
}

// Midnight velvet (Grist shops): drape folds (a dark crease and a soft highlight every 16 px), scattered stars,
// gold trim with tassels under the conjurer's strip and over the counter bar. Like Wood(), the tag rows (cream
// palette) and the strip / bar rows (velvet palette) take different indices for the same look.
static u8 sVelvetBar = GRIST_BAR_ROW;          // the counter bar's first row (the trim over it)
static bool VelvetRow(int y) { return (y >> 3) < GOODS_Y / 8 || (y >> 3) >= sVelvetBar || sGoodsWood; }

// fixed: the stars sit at the same places on the whole shop page however much of it is drawn (the grid's head is
// redrawn alone); else 40 spread over y0..y1 (the Grist page)
static void Velvet(int y0, int y1, u8 barRow, bool fixed)
{
    sVelvetBar = barRow;
    Text_FillRect(0, y0, 256, y1 - y0, TC_CELL);
    for (int x = 7; x < 256; x += 16)
        for (int y = y0; y < y1; y++) {
            Text_FillRect(x, y, 1, 1, TC_CHIP_EDGE);
            Text_FillRect(x + 1, y, 1, 1, VelvetRow(y) ? TC_CHIP_OFF : TC_MUTED);
        }
    for (int k = 0; k < (fixed ? 60 : 40); k++) {           // stars
        u32 h = Hash(k + 4242);
        int x = 2 + (int)(h % 252), y = fixed ? STRIP_Y + (int)((h >> 8) % (u32)(192 - STRIP_Y))
                                              : y0 + (int)((h >> 8) % (u32)(y1 - y0));
        if (y < y0 || y >= y1)
            continue;
        bool vel = VelvetRow(y), big = (h >> 20) % 5 == 0 && y > y0 && y + 1 < y1;
        u8 c = vel ? ((h >> 24) & 1 ? TC_GOLD : TC_MUTED) : TC_CHIP_ON;
        Text_FillRect(x, y, 1, 1, c);
        if (big) {
            Text_FillRect(x - 1, y, 3, 1, c);
            Text_FillRect(x, y - 1, 1, 3, c);
            if (vel)
                Text_FillRect(x, y, 1, 1, TC_WHITE);
        }
    }
    const int kTrim[2] = { GOODS_Y - 2, barRow * 8 };   // gold trim + tassels
    for (int k = 0; k < 2; k++) {
        int ty = kTrim[k];
        if (ty >= y0 && ty + 1 < y1) {
            Text_FillRect(0, ty, 256, 1, TC_GOLD);
            for (int x = 1; x < 256; x += 4)
                Text_FillRect(x, ty + 1, 1, 1, TC_GOLD);
        }
    }
}

void UiShop_Velvet(int y0, int y1) { Velvet(y0, y1, GRIST_BAR_ROW, false); }

static void Backdrop(int y0, int y1)
{
    if (sMystic)
        Velvet(y0, y1, BAR_ROW, true);
    else
        Wood(y0, y1);
}

// Twinkling stars in the velvet the page leaves bare: right of the shop's name (where a meso shop has its Buy / Sell
// tabs) and below the counter's buttons.
static const u8 kTwinkle[][2] = { { 156, 46 }, { 178, 50 }, { 203, 44 }, { 226, 49 }, { 247, 45 },
                                  { 20, 189 }, { 74, 189 }, { 128, 189 }, { 175, 189 }, { 236, 189 } };

// the shop's own bar (a row lower, its plates down to y 190): the strip's five, then three between purse and Leave
static const u8 kShopTwinkle[][2] = { { 156, 46 }, { 178, 50 }, { 203, 44 }, { 226, 49 }, { 247, 45 },
                                      { 140, 184 }, { 160, 181 }, { 179, 186 } };

static void Twinkle(int tick, const u8 (*pt)[2], int n)
{
    for (int i = 0; i < n; i++) {
        int x = pt[i][0], y = pt[i][1];
        int ph = (tick / 6 + i * 5) % 12;                  // 0 dot, 1 star, 2 bright star, 3 star, 4 dot, rest dark
        Text_FillRect(x - 1, y - 1, 3, 3, TC_CELL);
        if (ph == 0 || ph == 4)
            Text_FillRect(x, y, 1, 1, TC_MUTED);
        else if (ph <= 3) {
            Text_FillRect(x - 1, y, 3, 1, TC_GOLD);
            Text_FillRect(x, y - 1, 1, 3, TC_GOLD);
            if (ph == 2)
                Text_FillRect(x, y, 1, 1, TC_WHITE);
        }
    }
}

void UiShop_Twinkle(int tick) { Twinkle(tick, kTwinkle, (int)(sizeof kTwinkle / sizeof kTwinkle[0])); }
static void ShopTwinkle(int tick) { Twinkle(tick, kShopTwinkle, (int)(sizeof kShopTwinkle / sizeof kShopTwinkle[0])); }

// The satchel (Buy and Sell): the page panel under the cleared goods rows, its parchment ramp turned the Bag's leather
// (a Grist shop's: a velvet lining, a shade lighter than the drapes)
static void Leather(bool on)
{
    static const u16 kLeather[3] = { RGB15(19, 12, 7), RGB15(16, 10, 5), RGB15(14, 8, 4) };   // ui_bag.c's
    static const u16 kLining[3] = { RGB15(12, 6, 21), RGB15(10, 5, 18), RGB15(8, 4, 15) };
    for (int i = 0; i < 3; i++)
        BG_PALETTE_SUB[3 + i] = on ? (sMystic ? kLining : kLeather)[i] : gUiPal[3 + i];
    if (on)
        SubGfx_WellColours(BG_PALETTE_SUB[4]);      // pockets fade into the leather
}

// ------------------------------------------------------------------ wonders (Grist shops)

#define WONDERS    (GU_COUNT + 1)           // the Grist skills, then the market's slots
#define W_MARKET   GU_COUNT

static int Wonders(void) { return sMystic ? WONDERS : 0; }
static bool IsWonder(int row) { return row < Wonders(); }
static int LineOf(int row) { return row - Wonders(); }   // an item row's shop line

static const char *WonderName(int u) { return u == W_MARKET ? "Market Slots" : gGristUpgrades[u].name; }
static u16 WonderIcon(int u) { return u == W_MARKET ? UI_ICON_HUB_MARKET : gGristUpgrades[u].icon; }
static u32 WonderCost(int u)                                   // 0 = maxed
{
    if (u == W_MARKET)
        return Market_CanExpand() ? MARKET_SLOT_GRIST : 0;
    return Grist_NextCost(u);
}

static void TreeIcon(u8 slot, u16 icon, int x, int y, bool show)
{
    SubGfx_TreeIconPx(slot, icon, x, y, TREE_TONE_NORMAL, 1, TREE_ICON_PX, show);
}

// (both grids: a pocket's cell, its well, and on Buy a Grist shop's tree icon, which shares the cell's sprite)
static void HideGrid(void)
{
    for (int c = 0; c < GPER; c++) {
        SubGfx_HideCell((u8)c);
        SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
    }
}

// ------------------------------------------------------------------ shopkeeper

static void Say(u8 col, const char *fmt, const char *a, const char *b)
{
    snprintf(sSay, sizeof sSay, fmt, a ? a : "", b ? b : "");
    sSayCol = col;
}

static int KeeperNpc(void);

// (the header read "the Armorer") whose shop it is: the person's name. Bouffon's and Odette's pages and the
// stalls with a prize shelf keep the shop's own; a festival stall is whoever stands behind it
static const char *KeeperName(void)
{
    int k = KeeperNpc();
    if (sMystic || k < 0 || (sToken != ITEM_NONE && gShops[sShop].map))
        return Shop_Name(sShop);
    return gNpcs[k].name;
}

// a keeper without a hello of their own (shops.json greet): the first sentence of what they say about their trade that
// fits the strip ("I'm Zahir." is left out: the name is over it)
#define SAY_W 210
static void OwnHello(void)
{
    int k = KeeperNpc();
    TextHold hold = { 0 };
    const char *s = k >= 0 && gNpcs[k].lineCount ? Text_Hold(&hold, gNpcLines[gNpcs[k].firstLine]) : NULL;
    char b[sizeof sSay - 2];
    bool ok = false;
    for (int nth = 0; s && *s && !ok; nth++) {
        int n = 0;
        while (s[n] && !((s[n] == '.' || s[n] == '!' || s[n] == '?') && (s[n + 1] == ' ' || !s[n + 1])))
            n++;
        n += s[n] != 0;
        if (n < (int)sizeof b) {
            memcpy(b, s, n);
            b[n] = 0;
            const char *last = strrchr(gNpcs[k].name, ' ');
            bool intro = !nth && s[n] && n < (int)strlen(gNpcs[k].name) + 6 && strstr(b, last ? last + 1 : gNpcs[k].name);
            Text_SetSmall(true);
            ok = !intro && Text_Width(b) <= SAY_W - 8;
            Text_SetSmall(false);
        }
        s += n;
        while (*s == ' ')
            s++;
    }
    Text_Release(&hold);
    Say(TC_WHITE, "\"%s\"", ok ? b : "Have a look.", NULL);
}

static void Greet(void)
{
    if (sToken != ITEM_NONE) {                      // a Festival Herald's stall
        Say(TC_GOLD, "\"Paid in %s here.\"", gItems[sToken].name, NULL);
        return;
    }
    if (sMystic) {
        static const char *const kHello[] = {
            "\"Step closer... the stars said you'd come.\"",
            "\"Curios from far shores. Grist only, friend.\"",
            "\"Look, don't touch. Unless you're buying.\"",
        };
        Say(TC_MUTED, kHello[(gPlayer.grist + sTick) % 3], NULL, NULL);
        return;
    }
    int town = Shop_Town(sShop);
    u8 tier = Rep_Tier(town);
    char d[8];
    snprintf(d, sizeof d, "%u%%", Rep_Discount(town));
    if (tier >= REP_EXALTED)
        Say(TC_LEGEND, "\"A hero of %s! Take %s off, always.\"", town >= 0 ? gRepTowns[town].name : "", d);
    else if (tier >= REP_FRIENDLY)
        Say(TC_GOLD, "\"Good to see you, friend! %s off for you.\"", d, NULL);
    else if (sShop < SHOP_COUNT && gShops[sShop].greet)   // a keeper with their own hello (shops.json greet)
        Say(TC_WHITE, "%s", gShops[sShop].greet, NULL);
    else
        OwnHello();
}

#define UNDO_MAX 160
#define SALE_MAX 24
static ItemStack sUndo[UNDO_MAX];           // what each sale took, sale after sale
static struct { u32 pay; u8 n; ItemEnh enh; } sSale[SALE_MAX];
static int sUndoN, sSaleN;

static void DrawStrip(void)
{
    char b[40];
    Text_FillRect(PORTRAIT_X + 38, STRIP_Y + 2, 256 - PORTRAIT_X - 40, 28, TC_CELL);
    snprintf(b, sizeof b, "%s", KeeperName());
    Text_DrawFit(PORTRAIT_X + 40, STRIP_Y + 3, (sMystic ? 252 : TAB_BUY_X - 4) - PORTRAIT_X - 40, b, TC_GOLD);
    for (int m = 0; m < 2 && !sMystic && sToken == ITEM_NONE; m++) {   // Buy / Sell (Grist, festival shops buy nothing)
        int x = m ? TAB_SELL_X : TAB_BUY_X;
        bool on = sMode == m, focus = on && sTabsFocus && sMode == MODE_BUY;
        Text_Pill(x, TAB_Y - 1, TAB_W, 13, on ? TC_CHIP_ON : TC_CHIP_OFF, focus ? TC_WHITE : on ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(x + TAB_W / 2, TAB_Y - 1, m ? "Sell" : "Buy", on ? TC_GREEN : TC_MUTED);
        if (focus)                                      // the D-pad is on the tabs
            Text_FillRect(x + 4, TAB_Y + 13, TAB_W - 8, 2, TC_GOLD);
    }
    Text_DrawFit(PORTRAIT_X + 40, STRIP_Y + 17, sSaleN ? UNDO_X - 4 - PORTRAIT_X - 40 : SAY_W, sSay, sSayCol);
    if (sSaleN) {
        Text_Pill(UNDO_X, UNDO_Y, UNDO_W, 13, TC_CHIP_OFF, TC_GOLD);
        Text_DrawCentered(UNDO_X + UNDO_W / 2, UNDO_Y, "Undo", TC_GOLD);
    }
}

// ------------------------------------------------------------------ text that never ends in "..."

static bool Fits(const char *s, int w, int lines)
{
    const char *more = Text_WrapSkip(s, w, lines);
    return !more || !*more;
}

// The whole of s in w px from (x, y), in h px: as many lines as h holds (at most three), else the small font (the
// same). centre: in the middle of h, else from its top. Returns the height it took.
static int NameBlock(int x, int y, int w, int h, const char *s, u8 col, bool centre)
{
    for (int n = 1; n <= 3 && n * TEXT_LINE_H <= h + 1; n++)
        if (Fits(s, w, n)) {
            Text_DrawWrappedN(x, y + (centre ? (h - n * TEXT_LINE_H) / 2 : 0), w, s, col, n);
            return n * TEXT_LINE_H;
        }
    Text_SetSmall(true);
    int most = h / TEXT_SMALL_LINE_H, n = 1;
    if (most > 3)
        most = 3;
    while (n < most && !Fits(s, w, n))
        n++;
    Text_DrawWrappedN(x, y + (centre ? (h - n * TEXT_SMALL_LINE_H) / 2 : 0), w, s, col, n);
    Text_SetSmall(false);
    return n * TEXT_SMALL_LINE_H + 1;
}

// ------------------------------------------------------------------ the pager (Buy and Sell)

// < p/N > at the right of the row at BTAB_Y (Sell's bag tabs, Buy's name plate)
static void DrawPager(int pg, int pages)
{
    char b[16];
    bool prev = pg > 0, next = pg + 1 < pages;
    Text_Pill(PG_PREV_X, BTAB_Y, PG_W, 14, TC_CHIP_OFF, prev ? TC_CHIP_EDGE : TC_CELL);
    Text_DrawCentered(PG_PREV_X + PG_W / 2, BTAB_Y + 1, "<", prev ? TC_GOLD : TC_MUTED);
    snprintf(b, sizeof b, "%d/%d", pg + 1, pages);
    // on a plate: straight on the stall's planks, their lines cut through the digits
    Text_Pill(PG_PREV_X + PG_W + 1, BTAB_Y, PG_NEXT_X - PG_PREV_X - PG_W - 2, 14, TC_CHIP_OFF, TC_CELL);
    Text_DrawCentered((PG_PREV_X + PG_W + PG_NEXT_X) / 2, BTAB_Y + 1, b, pages > 1 ? TC_WHITE : TC_MUTED);
    Text_Pill(PG_NEXT_X, BTAB_Y, PG_W, 14, TC_CHIP_OFF, next ? TC_CHIP_EDGE : TC_CELL);
    Text_DrawCentered(PG_NEXT_X + PG_W / 2, BTAB_Y + 1, ">", next ? TC_GOLD : TC_MUTED);
}

// -1 / +1: a tap on the pager's < / >, else 0
static int PagerTap(const UiTouch *t)
{
    return Ui_In(t->x, t->y, PG_PREV_X - 4, BTAB_Y - 2, PG_W + 8, 18) ? -1
         : Ui_In(t->x, t->y, PG_NEXT_X - 4, BTAB_Y - 2, PG_W + 8, 18) ? 1 : 0;
}

// ------------------------------------------------------------------ Buy: the vendor grid

static int BuyPages(void) { int n = (sBuyCount + BPER - 1) / BPER; return n < 1 ? 1 : n; }
static int BuyPage(void) { return sBuySel / BPER; }
static void TilePos(int c, int *x, int *y) { *x = BGRID_X + (c % BCOLS) * BPITCH_X; *y = BGRID_Y + (c / BCOLS) * BPITCH_Y; }

static int TileAt(int px, int py)                       // a pocket and the price under it
{
    for (int c = 0; c < BPER; c++) {
        int x, y;
        TilePos(c, &x, &y);
        if (Ui_In(px, py, x - 4, y - 2, BPITCH_X, BPITCH_Y))
            return c;
    }
    return -1;
}

// the item on line i of the grid (ITEM_NONE: a wonder, or none)
static u16 BuyItem(int i)
{
    if (i < 0 || i >= sBuyCount || IsWonder(i))
        return ITEM_NONE;
    u16 item = Shop_Item(sShop, LineOf(i));
    return item == ITEM_EMPTY ? ITEM_NONE : item;
}

// A label under a pocket, centred on cx: the card's font when it fits, else the small one
static void TileLabel(int cx, int y, const char *s, u8 col)
{
    if (Text_Width(s) <= BLABEL_W) {
        Text_DrawCentered(cx, y, s, col);
        return;
    }
    Text_SetSmall(true);
    Text_DrawCentered(cx, y + 2, s, col);
    Text_SetSmall(false);
}

// A price for a label: "<coin> 1,200", else without the space, else short ("12K")
static void PriceLabel(char *b, int n, u32 v)
{
    char t[16];
    Ui_FormatThousands(t, sizeof t, v);
    snprintf(b, n, "%s %s", Cur(), t);
    if (Text_Width(b) > BLABEL_W)
        snprintf(b, n, "%s%s", Cur(), t);
    if (Text_Width(b) > BLABEL_W) {
        Ui_FormatShort(t, sizeof t, v);
        snprintf(b, n, "%s%s", Cur(), t);
    }
}

// A padlock (reputation-locked line) over the pocket's top right, 9 x 10, outlined
static void Padlock(int x, int y)
{
    static const char *const kLock[10] = {
        "..SSSSS..", ".SGGGGGS.", ".SGS.SGS.", ".SGS.SGS.", "SSSSSSSSS",
        "SGGGGGGGS", "SGGGSGGGS", "SGGGSGGGS", "SGGGGGGGS", "SSSSSSSSS",
    };
    for (int j = 0; j < 10; j++)
        for (int i = 0; i < 9; i++)
            if (kLock[j][i] != '.')
                Text_FillRect(x + i, y + j, 1, 1, kLock[j][i] == 'S' ? TC_SHADOW : TC_GOLD);
}

// Pocket c of the shown page: its well and icon, the selection ring or its stitching, the price (or why not) under it
static void DrawTile(int c)
{
    char b[24];
    int x, y, i = BuyPage() * BPER + c;
    TilePos(c, &x, &y);
    int cx = x + GCELL / 2, ly = y + GCELL + 1;
    Text_FillRect(x, y, GCELL, GCELL, TC_CLEAR);
    Text_FillRect(x - 4, ly, BLABEL_W, TEXT_LINE_H - 2, TC_CLEAR);
    bool any = i < sBuyCount && (IsWonder(i) || BuyItem(i) != ITEM_NONE);
    if (any && i == sBuySel && !sTabsFocus)
        UiSlot_Ring(x, y, GCELL, TC_GOLD);
    else if (any)                                       // (a short stock left rows of empty
        UiSlot_Stitch(cx, y + GCELL / 2, GCELL / 2 - 1, TC_MUTED);   // circles) an empty tile draws nothing
    if (!any) {
        SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
        SubGfx_HideCell((u8)c);
        return;
    }
    if (IsWonder(i)) {                                  // a Grist skill / the market's slots
        u32 cost = WonderCost(i);
        SubGfx_SetWell((u8)c, x, y, WELL_EPIC);
        TreeIcon((u8)c, WonderIcon(i), x + 3, y + 3, true);
        if (cost)
            PriceLabel(b, sizeof b, cost);
        else
            snprintf(b, sizeof b, "Max");
        TileLabel(cx, ly, b, !cost ? TC_GREEN : Shop_Purse(sShop) >= cost ? TC_GOLD : TC_RED);
        return;
    }
    int line = LineOf(i);
    u16 item = BuyItem(i);
    u16 stock = Shop_Stock(sShop, line);
    bool locked = Shop_Locked(sShop, line), off = !stock || locked;
    SubGfx_SetWell((u8)c, x, y, off ? 0xFF : gItems[item].rarity);
    SubGfx_SetCellBigEx((u8)c, item, x + 3, y + 3, 2, off);
    if (locked) {
        Padlock(x + GCELL - 9, y);
        TileLabel(cx, ly, Rep_TierName(Shop_RepNeed(sShop, line)), TC_EPIC);
    } else if (!stock) {
        TileLabel(cx, ly, "Sold out", TC_RED);
    } else {
        if (UiUpgrade_Is(item, NULL))                   // better than what you wear: the green arrow
            UiUpgrade_Badge(x + GCELL - 8, y + 1, item, NULL);
        u32 price = Shop_Price(sShop, line);
        if (!price && Heirloom_Owned(Heirloom_Of(item)))   // the account's heirloom: a free copy
            TileLabel(cx, ly, Heirloom_Carried(item) ? "Carried" : "Owned", TC_GREEN);
        else {
            PriceLabel(b, sizeof b, price);
            TileLabel(cx, ly, b, Shop_Purse(sShop) >= price ? TC_GOLD : TC_RED);
        }
    }
}

// The row over the grid: the picked line's name on a plate, the pager
static void DrawBuyHead(void)
{
    Backdrop(GOODS_Y, BSATCHEL_Y);
    Text_Pill(BNAME_X, BTAB_Y, BNAME_W, 14, TC_CHIP_OFF, TC_CHIP_EDGE);
    int i = sBuySel;
    u16 item = BuyItem(i);
    const char *name = NULL;
    u8 col = TC_WHITE;
    if (i < sBuyCount && IsWonder(i)) {
        name = WonderName(i);
        col = TC_EPIC;
    } else if (item != ITEM_NONE) {
        int line = LineOf(i);
        name = gItems[item].name;
        col = !Shop_Stock(sShop, line) || Shop_Locked(sShop, line) ? TC_MUTED : Text_RarityColor(gItems[item].rarity);
    }
    if (name && !sTabsFocus) {
        int w = BNAME_W - 10;
        if (Text_Width(name) <= w)
            Text_Draw(BNAME_X + 5, BTAB_Y + 1, name, col);
        else {                                          // the whole name, in the small font
            Text_SetSmall(true);
            Text_DrawFit(BNAME_X + 5, BTAB_Y + 4, w, name, col);
            Text_SetSmall(false);
        }
    }
    DrawPager(BuyPage(), BuyPages());
}

static u32 BuySig(void)                                 // the shown page's stock
{
    u32 s = 0;
    for (int c = 0; c < BPER; c++) {
        int i = BuyPage() * BPER + c;
        if (BuyItem(i) != ITEM_NONE)
            s = s * 31 + Shop_Stock(sShop, LineOf(i)) + 1;
    }
    return s;
}

static bool ReforgeShown(void) { return sShop == SHOP_ARMORER && sMode == MODE_BUY && !sCard && sBuyCount <= BCOLS; }

static int KeeperNpc(void)                      // who keeps this shop: its face in the strip (-1 = unknown)
{
    if (sShop != SHOP_ARMORER)
        return gShops[sShop].npc;
    return Npc_Keeper(NPC_OPENS_ARMORY);        // (the Armorer's stock is made here, not a shops.json shop)
}

static void DrawReforge(void)
{
    static const struct { u16 icon; const char *name; } kRf[2] = { { ITEM_GOLDEN_SMITH_HAMMER, "Reforge" }, { ITEM_EMBER_CORE, "Powers" } };
    for (int k = 0; k < 2; k++) {
        bool on = sRfFocus == k + 1;
        Text_Pill(RF_X(k), RF_Y, RF_W, RF_H, TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
        SubGfx_SetCellBigEx((u8)RF_CELL(k), kRf[k].icon, RF_X(k) + RF_W / 2 - 12, RF_Y + 2, 1, false);
        Text_DrawCentered(RF_X(k) + RF_W / 2, RF_Y + RF_H - 12, kRf[k].name, on ? TC_GOLD : TC_WHITE);
    }
}

static void DrawBuyGrid(void)
{
    Text_FillRect(POCKET_X, BSATCHEL_Y, POCKET_W, BSATCHEL_H, TC_CLEAR);
    UiSlot_StitchRect(POCKET_X + 2, BSATCHEL_Y + 1, POCKET_W - 4, BSATCHEL_H - 2, sMystic ? TC_GOLD : TC_MUTED);
    for (int c = 0; c < BPER; c++)
        DrawTile(c);
    for (int c = BPER; c < GPER; c++) {                 // (Sell's last two pockets)
        SubGfx_HideCell((u8)c);
        SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
    }
    if (ReforgeShown())
        DrawReforge();
    sBuySig = BuySig();
}

// ------------------------------------------------------------------ Sell: the satchel

static int Pages(void) { int n = (sSellCount + GPER - 1) / GPER; return n < 1 ? 1 : n; }
static int Page(void) { return sSellSel / GPER; }
static void CellPos(int c, int *x, int *y) { *x = GRID_X + (c % GCOLS) * GPITCH; *y = GRID_Y + (c / GCOLS) * GPITCH; }

static int CellAt(int px, int py)
{
    for (int c = 0; c < GPER; c++) {
        int x, y;
        CellPos(c, &x, &y);
        if (Ui_In(px, py, x - 2, y - 2, GCELL + 4, GCELL + 4))
            return c;
    }
    return -1;
}

static void DrawBagTabs(void)
{
    Text_FillRect(4, BTAB_Y - 1, 248, 17, TC_CELL);
    for (int i = 0; i < INV_TABS; i++) {
        bool on = Inv_TabAt(i) == sTab;
        Text_Pill(6 + i * BTAB_W, BTAB_Y, BTAB_W - 4, 14, on ? TC_CHIP_ON : TC_CHIP_OFF, on && sTabsFocus ? TC_GOLD : TC_CHIP_EDGE);
        Ui_DrawCatLabel(6 + i * BTAB_W + (BTAB_W - 4) / 2, BTAB_Y + 1, BTAB_W - 6, Inv_TabAt(i), on ? TC_GREEN : TC_MUTED);
    }
    DrawPager(Page(), Pages());                      // the pager: < 1/N >
}

static void DrawPocket(int c)
{
    int x, y, i = Page() * GPER + c;
    CellPos(c, &x, &y);
    u8 idx;
    const ItemStack *st = SellStack(i, &idx);
    Text_FillRect(x, y, GCELL, GCELL, TC_CLEAR);
    if (st && i == sSellSel && !sTabsFocus)
        UiSlot_Ring(x, y, GCELL, TC_GOLD);
    else
        UiSlot_Stitch(x + GCELL / 2, y + GCELL / 2, GCELL / 2 - 1, TC_MUTED);   // a stitched leather pocket
    if (!st) {
        SubGfx_SetWell((u8)c, x, y, 0xFF);
        SubGfx_HideCell((u8)c);
        return;
    }
    bool can = Sellable(st->item);
    SubGfx_SetWell((u8)c, x, y, can ? gItems[st->item].rarity : 0xFF);
    SubGfx_SetCellBigEx((u8)c, st->item, x + 3, y + 3, 2, !can);
    if (st->count > 1) {
        char n[8];
        snprintf(n, sizeof n, "%u", st->count);
        Text_DrawOutlinedRight(x + GCELL - 3, y + GCELL - 11, n, TC_SHADOW, TC_WHITE);   // (the Bag's)
    }
    if (Upgraded(idx))                                  // upgraded gear: a small gold "+" in its corner
        Text_DrawOutlinedRight(x + GCELL - 2, y + 1, "+", TC_SHADOW, TC_GOLD);
    if (SellMark_Is(st->item))                          // marked to sell in the Bag: a gold $, top left
        Text_DrawOutlinedRight(x + 9, y + 1, "$", TC_SHADOW, TC_GOLD);
    if (Enh_Fav(Inv_Enh(sTab, idx)))                    // a favourite: the Bag's gold star, bottom left
        UiSlot_FavMark(x + 4, y + GCELL - 9);
}

static void DrawGrid(void)
{
    Text_FillRect(POCKET_X, POCKET_Y, POCKET_W, POCKET_H, TC_CLEAR);
    UiSlot_StitchRect(POCKET_X + 2, POCKET_Y + 1, POCKET_W - 4, POCKET_H - 2, TC_MUTED);   // the satchel's seam
    for (int c = 0; c < GPER; c++)
        DrawPocket(c);
}

// ------------------------------------------------------------------ the card

static void Btn(int x, int y, int w, const char *s, bool can)
{
    Text_Pill(x, y, w, 16, can ? TC_CHIP_ON : TC_CHIP_OFF, can ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(x + w / 2, y + 2, s, can ? TC_WHITE : TC_MUTED);
}

// Sell's amount (audit 15): the card opens at the whole stack; 1 / Half / All beside [-] n [+]
#define Q1_X  104
#define Q1_W  18
#define QH_X  124
#define QH_W  30
#define QA_X  156
#define QA_W  24
static u16 SellStackCount(void)
{
    u8 idx;
    const ItemStack *st = SellStack(sSellSel, &idx);
    return st ? st->count : 1;
}

// the quantity [-] n [+]
static void QtyRow(void)
{
    char b[12];
    Btn(MINUS_X, QROW_Y, QBTN_W, "-", true);
    Btn(PLUS_X, QROW_Y, QBTN_W, "+", true);
    snprintf(b, sizeof b, "x%u", sQty);
    Text_DrawCentered((MINUS_X + QBTN_W + PLUS_X) / 2, QROW_Y + 2, b, TC_WHITE);
}

// What it is / does, from y down to the stock line: in the card's font, else the small one
static void DescBlock(u16 item, int y)
{
    char b[112];
    const ItemData *it = &gItems[item];
    const char *s = Item_Desc(item);
    u8 col = TC_MUTED;
    b[0] = 0;
    if (it->type == ITYPE_USE && it->use->scroll) {          // "60% for Helmet" (the Free Market card's line)
        snprintf(b, sizeof b, "%u%% for %s", Enh_Chance(item), Enh_ScrollFor(item));   // any-armor /
                                                    // accessory / gear scrolls read past gSlotInfo: "(null)", a crash
    } else if (it->type == ITYPE_USE && !it->use->useAmmo) {
        Player_UseText(item, b, sizeof b);
        col = TC_GREEN;
    }
    if (b[0])
        s = b;
    else
        col = TC_MUTED;
    if (s && *s)
        NameBlock(CARD_X + 8, y, CARD_W - 16, STAT_Y - 3 - y, s, col, false);
}

// The card's head: the round slot (the icon goes on it), the whole name, a line under it (rarity / rank), the x
// Returns where what follows starts (below the slot, or the name and its line when they are taller)
static int CardHead(u8 edge, const char *name, u8 nameCol, const char *sub, u8 subCol)
{
    UiSlot_Mini(CI_X + 12, CI_Y + 12, 14, edge);
    int y = CNAME_Y + NameBlock(CNAME_X, CNAME_Y, CNAME_W, 2 * TEXT_LINE_H + 1, name, nameCol, false);
    if (sub) {
        Text_Draw(CNAME_X, y + 1, sub, subCol);
        y += TEXT_LINE_H + 1;
    }
    Text_DrawRight(CARD_X + CARD_W - 6, CNAME_Y, "x", TC_MUTED);   // close
    return (y > CI_Y + 26 ? y : CI_Y + 26) + 3;
}

static void DrawWonderCard(int u)
{
    char b[48], e[32];
    u32 cost = WonderCost(u);
    TreeIcon(TREE_CARD, WonderIcon(u), CI_X, CI_Y, true);
    if (u == W_MARKET) {
        snprintf(e, sizeof e, "Now %d / %d slots", gMarket.slots, MARKET_LISTINGS);
        int y = CardHead(TC_EPIC, WonderName(u), TC_EPIC, e, TC_GREEN);
        snprintf(b, sizeof b, "+%d slots for your Free Market shop.", MARKET_SLOT_STEP);
        NameBlock(CARD_X + 8, y, CARD_W - 16, STAT_Y - 3 - y, b, TC_WHITE, false);
    } else {
        const GristUpgrade *g = &gGristUpgrades[u];
        u8 r = gGristRank[u];
        snprintf(e, sizeof e, "Rank %u/%u", r, g->maxRank);
        int y = CardHead(TC_EPIC, g->name, TC_EPIC, e, r >= g->maxRank ? TC_GREEN : TC_MUTED);
        NameBlock(CARD_X + 8, y, CARD_W - 16, STAT_Y - 3 - y, g->desc, TC_WHITE, false);
        Grist_EffectText(u, r, e, sizeof e);
        snprintf(b, sizeof b, "Now %s", e);
        Text_Draw(CARD_X + 8, STAT_Y, b, r ? TC_GREEN : TC_MUTED);
        if (cost) {
            Grist_EffectText(u, r + 1, e, sizeof e);
            snprintf(b, sizeof b, "Next %s", e);
            Text_DrawRight(CARD_X + CARD_W - 8, STAT_Y, b, TC_BLUE);
        }
    }
    if (cost) {
        Ui_FormatThousands(e, sizeof e, cost);
        snprintf(b, sizeof b, "Costs %s %s", Cur(), e);
        Text_Draw(MINUS_X, QROW_Y + 2, b, Shop_Purse(sShop) >= cost ? TC_GOLD : TC_RED);
    } else {
        Text_Draw(MINUS_X, QROW_Y + 2, u == W_MARKET ? "Every slot bought" : "Mastered", TC_GREEN);
    }
    Btn(ACT_X, QROW_Y, ACT_W, "Buy", cost && Shop_Purse(sShop) >= cost);
}

// Line y of a Buy card: the stock (+ the restock countdown), or the tier a locked line needs, on the left; the price
// each (and the discount) on the right
static void StockLine(int line, int y)
{
    char b[48], t[24], e[32];
    u16 stock = Shop_Stock(sShop, line), cap = Shop_Cap(sShop, line);
    u32 unit = Shop_Price(sShop, line);
    s32 disc = sMystic || sToken != ITEM_NONE ? 0 : (s32)Shop_Discount();     // Grist / tokens: always full price
    char d[16] = "";
    if (disc > 0)
        snprintf(d, sizeof d, " -%d%%", (int)disc);
    Ui_FormatThousands(t, sizeof t, unit);
    snprintf(e, sizeof e, "%s %s each", Cur(), t);
    if (Shop_Locked(sShop, line)) {                     // the tier, with the town when it fits beside the price
        int town = Shop_Town(sShop);
        const char *tier = Rep_TierName(Shop_RepNeed(sShop, line));
        snprintf(b, sizeof b, "%s with %s", tier, town >= 0 ? gRepTowns[town].name : "the town");
        if (Text_Width(b) > CARD_W - 16 - Text_Width(e) - 12)
            snprintf(b, sizeof b, "%s", tier);
        Text_Draw(CARD_X + 8, y, b, TC_EPIC);
    } else {
        snprintf(b, sizeof b, "Stock %u/%u", stock, cap);
        int x = Text_Draw(CARD_X + 8, y, b, stock ? TC_MUTED : TC_RED);
        u32 next = Shop_SecsToNext(sShop, line);
        if (next) {
            Duration(t, sizeof t, next);
            snprintf(b, sizeof b, "  +%lu in %s", (unsigned long)Shop_Step(sShop, line), t);
            // "Stock 1884/1900 +16 in 1m" beside a discounted price: in the small font when it has to
            Text_DrawFit(x, y, CARD_X + CARD_W - 12 - Text_Width(e) - Text_Width(d) - x, b, TC_MUTED);
        }
    }
    int rx = CARD_X + CARD_W - 8;
    if (disc > 0) {
        Text_DrawRight(rx, y, d, TC_GREEN);
        rx -= Text_Width(d);
    }
    Text_DrawRight(rx, y, e, TC_GOLD);
}

// Buy's step 1 leads to step 2: in stock, not locked, one affordable
static bool CanQty(int line)
{
    return Shop_Stock(sShop, line) && !Shop_Locked(sShop, line) && Shop_Purse(sShop) >= Shop_Price(sShop, line);
}

static int ItemHead(u16 item, bool dim)
{
    const ItemData *it = &gItems[item];
    SubGfx_SetCellBigEx(CARD_CELL, item, CI_X, CI_Y, 1, dim);
    return CardHead(UiSlot_Edge(item), it->name, Text_RarityColor(it->rarity), Text_RarityName(it->rarity),
                    Text_RarityColor(it->rarity));
}

// Gear: its card is the item tooltip itself (UiTip_Panel: rarity,
// slot, level, classes, stats with the change against what you wear, set), with the icon, the price and the button in
// a column to its right. Buy's two steps and Sell share it.
static bool IsGear(u16 item)
{
    return item < ITEM_COUNT && (gItems[item].type == ITYPE_EQUIP || gItems[item].type == ITYPE_CASH);
}

static bool sGearPanel;                             // the tooltip's tiles are up (the page panel is put back after)

static void GearHead(u16 item, const ItemEnh *enh, bool dim)
{
    Backdrop(GOODS_Y, GOODS_END);                   // (over the card's own pill)
    UiTip_Panel(item, enh, 0, GOODS_Y / 8, GC_TIP_TW, (GOODS_END - GOODS_Y) / 8);
    sGearPanel = true;
    Text_Pill(GC_X, CARD_Y, GC_W, CARD_H, TC_CHIP_OFF, TC_CHIP_EDGE);
    UiSlot_Mini(GC_IX + 12, GC_IY + 12, 14, UiSlot_Edge(item));
    SubGfx_SetCellBigEx(CARD_CELL, item, GC_IX, GC_IY, 1, dim);
    Text_DrawRight(CARD_X + CARD_W - 6, CNAME_Y, "x", TC_MUTED);   // close
}

// [Max]: what the shelf, the purse and the bag allow, at least 1
static int QtyMax(void)
{
    int line = LineOf(sBuySel);
    u32 unit = Shop_Price(sShop, line), n = Shop_Stock(sShop, line), room = Inv_Room(Shop_Item(sShop, line));
    u32 can = unit ? Shop_Purse(sShop) / unit : n;
    if (n > can) n = can;
    if (n > room) n = room;
    return n ? (int)n : 1;
}

static void DrawGearBuy(int line, u16 item)
{
    char b[48], t[24];
    u16 stock = Shop_Stock(sShop, line);
    bool locked = Shop_Locked(sShop, line);
    u32 unit = Shop_Price(sShop, line);
    GearHead(item, NULL, !stock || locked);
    u32 have = Inv_Count(item);
    if (have) {
        snprintf(b, sizeof b, "Have %lu", (unsigned long)have);
        Text_Draw(GC_IX + 34, GC_IY + 10, b, TC_MUTED);
    }
    int w = GC_W - 12;
    if (sCard == CARD_QTY) {
        if (sQty > stock) sQty = stock ? stock : 1;
        if (sQty < 1) sQty = 1;
        Ui_FormatThousands(t, sizeof t, unit * sQty);
        snprintf(b, sizeof b, "%s %s", Cur(), t);
        bool can = Shop_Purse(sShop) >= unit * sQty;
        Text_Draw(GC_X + 6, GC_PRICE_Y, b, can ? TC_GOLD : TC_RED);
        if (stock > 1) {
            Btn(GC_QM_X, QQ_Y, QQ_W, "-", sQty > 1);
            Btn(GC_QP_X, QQ_Y, QQ_W, "+", sQty < stock);
        }
        snprintf(b, sizeof b, "Buy x %u", sQty);
        Text_DrawCentered(GC_X + GC_W / 2, QQ_Y + 2, b, TC_WHITE);
        Btn(ACT_X, QROW_Y, ACT_W, "Buy", can && stock);
        return;
    }
    Ui_FormatThousands(t, sizeof t, unit);
    snprintf(b, sizeof b, "%s %s", Cur(), t);
    int x = Text_Draw(GC_X + 6, GC_PRICE_Y, b, Shop_Purse(sShop) >= unit ? TC_GOLD : TC_RED);
    s32 disc = sMystic || sToken != ITEM_NONE ? 0 : (s32)Shop_Discount();
    if (disc > 0) {
        snprintf(b, sizeof b, "-%d%%", (int)disc);
        Text_Draw(x + 4, GC_PRICE_Y, b, TC_GREEN);
    }
    int y = GC_PRICE_Y + TEXT_LINE_H + 1;
    if (locked) {
        int town = Shop_Town(sShop);
        snprintf(b, sizeof b, "%s with %s", Rep_TierName(Shop_RepNeed(sShop, line)), town >= 0 ? gRepTowns[town].name : "the town");
        NameBlock(GC_X + 6, y, w, 2 * TEXT_LINE_H + 1, b, TC_EPIC, false);
    } else {
        snprintf(b, sizeof b, "Stock %u/%u", stock, Shop_Cap(sShop, line));
        Text_Draw(GC_X + 6, y, b, stock ? TC_MUTED : TC_RED);
        u32 next = Shop_SecsToNext(sShop, line);
        if (next) {
            Duration(t, sizeof t, next);
            snprintf(b, sizeof b, "+1 in %s", t);
            Text_Draw(GC_X + 6, y + TEXT_LINE_H, b, TC_MUTED);
        }
    }
    Btn(ACT_X, QROW_Y, ACT_W, "Buy", CanQty(line));
}

static void DrawGearSell(const ItemStack *st, u8 idx)
{
    char b[48], t[24];
    const ItemEnh *enh = Inv_Enh(sTab, idx);
    bool can = Sellable(st->item);
    GearHead(st->item, enh, !can);
    if (can) {
        Ui_FormatThousands(t, sizeof t, Junk_Price(st->item));
        snprintf(b, sizeof b, "\x80 %s", t);
        Text_Draw(GC_X + 6, GC_PRICE_Y, b, TC_GREEN);
    } else {
        Text_Draw(GC_X + 6, GC_PRICE_Y, "Can't be sold", TC_MUTED);
    }
    if (Upgraded(idx))
        NameBlock(GC_X + 6, GC_PRICE_Y + TEXT_LINE_H + 1, GC_W - 12, 2 * TEXT_LINE_H + 1, "Upgraded: sells as plain", TC_EPIC, false);
    Btn(ACT_X, QROW_Y, ACT_W, "Sell", can);
}

// Step 1, the item: what it is and does, stock / restock and the price each, what you hold, Buy (to step 2)
static void DrawInfoCard(int line)
{
    char b[40], t[24];
    u16 item = Shop_Item(sShop, line);
    if (item == ITEM_EMPTY)
        return;
    DescBlock(item, ItemHead(item, !Shop_Stock(sShop, line) || Shop_Locked(sShop, line)));
    StockLine(line, STAT_Y);
    u32 have = Inv_Count(item);
    if (have) {
        Ui_FormatThousands(t, sizeof t, have);
        snprintf(b, sizeof b, "You have %s", t);
        Text_Draw(MINUS_X, QROW_Y + 2, b, TC_MUTED);
    }
    Btn(ACT_X, QROW_Y, ACT_W, "Buy", CanQty(line));
}

// Step 2, the quantity: stock and the price each, [-] Buy x n [+], the total, Buy
static void DrawQtyCard(int line)
{
    char b[40], t[24];
    u16 item = Shop_Item(sShop, line);
    if (item == ITEM_EMPTY)
        return;
    u16 stock = Shop_Stock(sShop, line);
    if (sQty > stock) sQty = stock ? stock : 1;
    if (sQty < 1) sQty = 1;
    StockLine(line, ItemHead(item, false) + 2);
    if (stock > 1) {
        Btn(QM_X, QQ_Y, QQ_W, "-", sQty > 1);
        Btn(QP_X, QQ_Y, QQ_W, "+", sQty < stock);
    }
    snprintf(b, sizeof b, "Buy x %u", sQty);
    Text_DrawCentered((QM_X + QQ_W + QP_X) / 2, QQ_Y + 2, b, TC_WHITE);
    u32 total = Shop_Price(sShop, line) * sQty;
    bool can = Shop_Purse(sShop) >= total;
    Ui_FormatThousands(t, sizeof t, total);
    snprintf(b, sizeof b, "Total %s %s", Cur(), t);
    Text_Draw(MINUS_X, QROW_Y + 2, b, can ? TC_GOLD : TC_RED);
    if (stock > 1)
        Btn(QMAX_X, QROW_Y, QMAX_W, "Max", sQty < QtyMax());
    Btn(ACT_X, QROW_Y, ACT_W, "Buy", can && stock);
}

static void DrawSellCard(void)
{
    char b[48], t[24];
    u8 idx;
    const ItemStack *st = SellStack(sSellSel, &idx);
    if (!st)
        return;
    const ItemData *it = &gItems[st->item];
    const ItemEnh *enh = Inv_Enh(sTab, idx);
    bool can = Sellable(st->item);
    if (sQty > st->count) sQty = st->count;
    if (sQty < 1) sQty = 1;
    SubGfx_SetCellBigEx(CARD_CELL, st->item, CI_X, CI_Y, 1, !can);
    Enh_Name(b, sizeof b, st->item, enh && !Enh_Empty(enh) ? enh : NULL);
    DescBlock(st->item, CardHead(UiSlot_Edge(st->item), b, Text_RarityColor(it->rarity), Text_RarityName(it->rarity),
                                 Text_RarityColor(it->rarity)));
    if (Upgraded(idx))
        Text_Draw(CARD_X + 8, STAT_Y, "Upgraded: sells as plain", TC_EPIC);
    else {
        Ui_FormatThousands(t, sizeof t, Junk_Price(st->item));
        int x = CARD_X + 8;
        if (st->count > 1) {
            snprintf(b, sizeof b, "Have %u  ", st->count);
            x = Text_Draw(x, STAT_Y, b, TC_MUTED);
        }
        if (can) {
            snprintf(b, sizeof b, "\x80%s each", t);
            Text_Draw(x, STAT_Y, b, TC_GOLD);
        }
    }
    if (!can) {
        Text_DrawRight(CARD_X + CARD_W - 8, STAT_Y, "Can't be sold", TC_MUTED);
        Btn(ACT_X, QROW_Y, ACT_W, "Sell", false);
        return;
    }
    Ui_FormatThousands(t, sizeof t, Junk_Price(st->item) * sQty);
    snprintf(b, sizeof b, "You get \x80%s", t);
    if (st->count > 1) {
        QtyRow();
        Btn(Q1_X, QROW_Y, Q1_W, "1", sQty == 1);
        Btn(QH_X, QROW_Y, QH_W, "Half", sQty == (st->count + 1) / 2);
        Btn(QA_X, QROW_Y, QA_W, "All", sQty == st->count);
        Text_DrawRight(CARD_X + CARD_W - 8, STAT_Y, b, TC_GREEN);
    } else {
        Text_Draw(MINUS_X, QROW_Y + 2, b, TC_GREEN);
    }
    Btn(ACT_X, QROW_Y, ACT_W, "Sell", true);
}

static void DrawCard(void)
{
    SubGfx_HideCell(CARD_CELL);
    if (sMystic)
        TreeIcon(TREE_CARD, 0, 0, 0, false);
    u8 idx = 0;
    const ItemStack *st = sMode == MODE_SELL ? SellStack(sSellSel, &idx) : NULL;
    u16 item = sMode == MODE_SELL ? (st ? st->item : ITEM_NONE) : BuyItem(sBuySel);
    if (IsGear(item)) {
        if (st)
            DrawGearSell(st, idx);
        else
            DrawGearBuy(LineOf(sBuySel), item);
        return;
    }
    Backdrop(GOODS_Y, GOODS_END);
    Text_Pill(CARD_X, CARD_Y, CARD_W, CARD_H, TC_CHIP_OFF, TC_CHIP_EDGE);
    if (sMode == MODE_SELL)
        DrawSellCard();
    else if (IsWonder(sBuySel))
        DrawWonderCard(sBuySel);
    else if (sCard == CARD_QTY)
        DrawQtyCard(LineOf(sBuySel));
    else
        DrawInfoCard(LineOf(sBuySel));
}

// ------------------------------------------------------------------ the page's parts

// A bulk sell of the bag's stacks (every tab): the ones marked to sell (upgraded gear is left out: it needs its own
// second tap), or the Etc items nothing needs (junk.h).
// The reagent bag: only with its tab showing, and never anything still needed.
enum { BULK_NONE, BULK_MARKED, BULK_JUNK };

static bool BulkTakes(u8 kind, u8 tab, int i)
{
    const ItemStack *st = &gInv.slot[tab][i];
    const ItemEnh *e = Inv_Enh(tab, (u8)i);
    return st->item != ITEM_EMPTY && st->count && (kind == BULK_MARKED ? SellMark_Is(st->item) : Junk_Is(st->item)) &&
           !(e && !Enh_Empty(e)) && !Enh_Fav(e) && Loadout_Holds(st->item, e) < 0 && Sellable(st->item) &&   // (never a favourite)
           (tab != INV_LIFE || (sTab == INV_LIFE && !Junk_Needed(st->item)));   // (Junk_Is: never the reagent bag's)
}

static int BulkInBag(u8 kind, u32 *pay)             // how many stacks, and what they fetch
{
    int n = 0;
    *pay = 0;
    for (int t = 0; t < INV_TABS; t++)
        for (int i = 0; i < gInv.capacity[t]; i++)
            if (BulkTakes(kind, (u8)t, i)) {
                n++;
                *pay += Junk_Price(gInv.slot[t][i].item) * gInv.slot[t][i].count;
            }
    return n;
}

static u8 sBulkArmed;                               // BULK_*: the first tap names the total; the second sells
static bool BulkState(u8 kind)                      // that bulk sale has something to take here
{
    u32 pay;
    return !sMystic && sToken == ITEM_NONE && (kind != BULK_MARKED || sMode == MODE_SELL) && BulkInBag(kind, &pay);
}

// The sales to take back, the last one first, until the shop is left; the oldest make room for new ones. A bulk sale
// never has upgraded gear (BulkTakes), so one set of upgrades a sale is enough.
static void SaleMade(const ItemStack *st, int n, const ItemEnh *enh, u32 pay)
{
    while (sSaleN && (sSaleN == SALE_MAX || sUndoN + n > UNDO_MAX)) {
        int k = sSale[0].n;
        memmove(sUndo, sUndo + k, sizeof sUndo[0] * (size_t)(sUndoN - k));
        memmove(sSale, sSale + 1, sizeof sSale[0] * (size_t)(sSaleN - 1));
        sUndoN -= k;
        sSaleN--;
    }
    if (n > UNDO_MAX)
        return;
    memcpy(sUndo + sUndoN, st, sizeof sUndo[0] * (size_t)n);
    sUndoN += n;
    sSale[sSaleN] = (typeof(sSale[0])){ .pay = pay, .n = (u8)n };
    if (enh)
        sSale[sSaleN].enh = *enh;
    sSaleN++;
}

static void BulkBtn(int x, int w, const char *s)
{
    Text_Pill(x, BAR_Y, w, BAR_H, TC_CHIP_ON, TC_GOLD);
    Text_SetSmall(true);                            // (the card font ran into Leave)
    Text_DrawCentered(x + w / 2, BAR_Y + 4, s, TC_GOLD);
    Text_SetSmall(false);
}

static void DrawBar(void)
{
    char b[64], t[24];                             // room for a festival token's name
    Backdrop(BAR_ROW * 8, 192);
    bool junk = BulkState(BULK_JUNK), marked = BulkState(BULK_MARKED);
    if (junk)                                       // beside Sell junk: a short purse ("2.0M")
        Ui_FormatShort(t, sizeof t, Shop_Purse(sShop));
    else
        Ui_FormatThousands(t, sizeof t, Shop_Purse(sShop));
    if (sToken != ITEM_NONE) {                      // a festival shop: the token's own name, short
        char nm[20];
        snprintf(nm, sizeof nm, "%s", gItems[sToken].name);
        snprintf(b, sizeof b, "%s %s %s", Cur(), t, nm);
    } else
        snprintf(b, sizeof b, "%s %s%s", Cur(), t, sMystic ? " Grist" : "");
    int pw = junk ? JUNK_X - 7 : 104;
    if (sToken != ITEM_NONE) {                      // as wide as the token's name needs ("200 Frostfall Ribbon")
        int need = Text_Width(b) + 12;
        pw = need < pw ? pw : need < LEAVE_X - 10 ? need : LEAVE_X - 10;   // (nothing else is on a stall's bar)
    }
    Text_Pill(4, BAR_Y, pw, BAR_H, TC_CHIP_OFF, TC_CHIP_EDGE);      // purse plate
    Text_DrawFit(10, BAR_Y + 1, pw - 10, b, TC_GOLD);
    Text_Pill(LEAVE_X, BAR_Y, LEAVE_W, BAR_H, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(LEAVE_X + LEAVE_W / 2, BAR_Y + 1, "Leave", TC_WHITE);
    if (junk)
        BulkBtn(JUNK_X, JUNK_W, "Sell junk");
    if (marked)
        BulkBtn(SELLM_X, SELLM_W, "Sell marked");
    if (sMode == MODE_SELL && !sCard && sTab != INV_LIFE) {   // (the reagent bag is always in order)
        Text_Pill(SORT_X, BAR_Y, SORT_W, BAR_H, TC_CHIP_OFF, TC_CHIP_EDGE);
        Text_DrawCentered(SORT_X + SORT_W / 2, BAR_Y + 1, "Sort", TC_WHITE);
    }
    if (sMystic)
        ShopTwinkle(sTick);
}

// The goods area as it is now: the card, or the satchel (Buy's grid, Sell's pockets)
static void DrawGoods(void)
{
    if (sGearPanel) {                               // the gear card's navy box: the page panel again
        Ui_PagePanel();
        sGearPanel = false;
    }
    if (sCard) {
        HideGrid();
        SetGoodsWood(false);
        DrawCard();
        return;
    }
    SubGfx_HideCell(CARD_CELL);
    if (sMystic)
        TreeIcon(TREE_CARD, 0, 0, 0, false);
    SetGoodsWood(true);
    Backdrop(GOODS_Y, GOODS_END);
    if (sMode == MODE_SELL) {
        BuildSell();
        DrawBagTabs();
        DrawGrid();
    } else {
        sBuyCount = (u16)(Wonders() + Shop_Lines(sShop));
        if (sBuySel >= sBuyCount)
            sBuySel = sBuyCount ? sBuyCount - 1 : 0;
        DrawBuyHead();
        DrawBuyGrid();
    }
}

static void Draw(void)
{
    DrawGoods();
    DrawBar();
}

// One step back: Buy's quantity to the item, the item (or Sell's card) to the grid
static void CloseCard(void)
{
    sCard = sCard == CARD_QTY ? CARD_INFO : CARD_NONE;
    sConfirm = -1;
    sQty = 1;
    Draw();
}

static void OpenCard(void)
{
    if (sMode == MODE_SELL ? !sSellCount : !(sBuySel < sBuyCount && (IsWonder(sBuySel) || BuyItem(sBuySel) != ITEM_NONE)))
        return;
    sCard = CARD_INFO;
    sTabsFocus = false;
    sQty = sMode == MODE_SELL ? SellStackCount() : 1;
    sConfirm = -1;
    Draw();
}

static void SetMode(u8 m)
{
    if (sMode == m)
        return;
    sMode = m;
    sBulkArmed = BULK_NONE;
    sBuySel = 0;
    sSellSel = 0;
    sQty = 1;
    sConfirm = -1;
    sCard = CARD_NONE;
    if (m == MODE_SELL)
        Say(TC_WHITE, "\"Got something for me? Let's see.\"", NULL, NULL);
    else
        Greet();
    DrawStrip();
    Draw();
}

static void SetBagTab(u8 tab)
{
    sBulkArmed = BULK_NONE;                             // (what a bulk sell takes follows the tab: the reagent bag)
    sTab = tab;
    sSellSel = 0;
    sConfirm = -1;
    if (sMode != MODE_SELL)
        SetMode(MODE_SELL);
    else
        Draw();
}

// The tabs as one row for the D-pad: Buy, then the bag's Equip / Use / Etc / Cash (Sell)
static void TabStep(int dir)
{
    int pos = sMode == MODE_BUY ? 0 : 1 + Inv_TabPos(sTab), np = pos + dir;
    if (np < 0 || np > INV_TABS)
        return;
    if (np == 0)
        SetMode(MODE_BUY);
    else
        SetBagTab(Inv_TabAt(np - 1));
    DrawStrip();
}

// ------------------------------------------------------------------ actions

static void SellAct(void)
{
    u8 idx;
    const ItemStack *st = SellStack(sSellSel, &idx);
    if (!st || !Sellable(st->item))
        return;
    if (Enh_Fav(Inv_Enh(sTab, idx))) {                 // a favourite: un-star it in the Bag first
        sConfirm = -1;
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast("Favourite: not sold", TC_RED);
        return;
    }
    int held = Loadout_Holds(st->item, Inv_Enh(sTab, idx));   // a loadout needs it
    if (held >= 0) {
        char hb[64];
        Loadout_HeldText(held, "not sold", hb, sizeof hb);
        sConfirm = -1;
        Sfx_Play(SND_MENU_CLOSE);
        Ui_Toast(hb, TC_RED);
        return;
    }
    s16 key = (s16)(sTab << 8 | idx);
    // marked to sell and not upgraded: the first tap sells it (as in the Bag); Undo takes it back
    if (Inv_Precious(st->item, Inv_Enh(sTab, idx)) && !(SellMark_Is(st->item) && !Upgraded(idx)) && sConfirm != key) {   // second tap sells it
        sConfirm = key;
        const char *rn = Text_RarityName(gItems[st->item].rarity);
        if (Upgraded(idx))
            Say(TC_EPIC, "\"Upgraded gear. Sell it?\"", NULL, NULL);
        else
            Say(Text_RarityColor(gItems[st->item].rarity), "\"%s. Sell it?\"", rn ? rn : "", NULL);
        DrawStrip();
        return;
    }
    sConfirm = -1;
    u16 item = st->item, n = sQty > st->count ? st->count : sQty;
    u32 pay = Junk_Price(item) * n;
    SaleMade(&(ItemStack){ item, n }, 1, Inv_Enh(sTab, idx), pay);
    Inv_RemoveAt(sTab, idx, n);
    gPlayer.meso += pay;
    Ui_HeaderDirty();
    Save_RequestSoon();
    char t[24], q[8];
    Ui_FormatThousands(t, sizeof t, pay);
    snprintf(q, sizeof q, "%u", n);
    if (n > 1) {
        char b[40];
        snprintf(b, sizeof b, "%sx %s", q, gItems[item].name);
        Say(TC_GREEN, "\"%s for \x80%s. Pleasure!\"", b, t);
    } else {
        Say(TC_GREEN, "\"%s for \x80%s. Pleasure!\"", gItems[item].name, t);
    }
    DrawStrip();
    Sfx_Play(SND_MESO);
    BuildSell();
    sQty = SellStackCount();
    if (sSellCount == 0 || gInv.slot[sTab][idx].item != item)   // the stack is gone: back to the satchel
        sCard = CARD_NONE;
}

static void SellBulk(u8 kind)
{
    u32 pay;
    int n = BulkInBag(kind, &pay);
    if (!n)
        return;
    char t[24];
    Ui_FormatThousands(t, sizeof t, pay);
    if (kind != BULK_MARKED && sBulkArmed != kind) {    // (the marked ones go at once; Undo takes them back)
        sBulkArmed = kind;
        char c2[28];                                // (short enough for the speech line: it must not scroll)
        Ui_FormatShort(t, sizeof t, pay);
        snprintf(c2, sizeof c2, "%d junk item%s", n, n == 1 ? "" : "s");
        Say(TC_GOLD, "\"Sell %s for \x80%s?\"", c2, t);
        DrawStrip();
        return;
    }
    sBulkArmed = BULK_NONE;
    static ItemStack took[UNDO_MAX];
    int k = 0;
    for (int tb = 0; tb < INV_TABS; tb++)
        for (int i = 0; i < gInv.capacity[tb]; i++)
            if (BulkTakes(kind, (u8)tb, i)) {
                if (k < UNDO_MAX)
                    took[k] = gInv.slot[tb][i];
                k++;
                Inv_RemoveAt((u8)tb, (u8)i, gInv.slot[tb][i].count);
            }
    SaleMade(took, k, NULL, pay);                   // (more stacks than it can hold: no Undo)
    gPlayer.meso += pay;
    Ui_HeaderDirty();
    Save_RequestSoon();
    Say(TC_GREEN, "\"All of it for \x80%s. Pleasure!\"", t, NULL);
    Sfx_Play(SND_MESO);
    DrawStrip();
    sCard = CARD_NONE;
    BuildSell();
    Draw();
}

// Takes the last sale back: every stack of it, or nothing
static void Undo(void)
{
    if (!sSaleN)
        return;
    u8 need[INV_TABS] = { 0 };
    u32 pay = sSale[sSaleN - 1].pay;
    int n = sSale[sSaleN - 1].n, first = sUndoN - n;
    for (int i = first; i < sUndoN; i++)
        need[Inv_TabOf(sUndo[i].item)]++;
    sBulkArmed = BULK_NONE;
    sConfirm = -1;
    bool room = true;
    for (int t = 0; t < INV_TABS; t++)
        room &= need[t] <= gInv.capacity[t] - Inv_Used((u8)t);
    if (n == 1 && Inv_TabOf(sUndo[first].item) != ITYPE_EQUIP)   // (part of a stack: what is left of it has room)
        room = Inv_Room(sUndo[first].item) >= sUndo[first].count;
    if (gPlayer.meso < pay) {
        Say(TC_RED, "\"You've spent some of it already.\"", NULL, NULL);
        Sfx_Play(SND_MENU_CLOSE);
        DrawStrip();
        return;
    }
    if (!room) {
        Sfx_Play(SND_MENU_CLOSE);
        Say(TC_RED, "\"Your bag's full, friend!\"", NULL, NULL);
        DrawStrip();
        return;
    }
    for (int i = first; i < sUndoN; i++)
        if (Inv_TabOf(sUndo[i].item) == ITYPE_EQUIP)
            Inv_AddEquip(sUndo[i].item, n == 1 ? &sSale[sSaleN - 1].enh : NULL);
        else
            Inv_Add(sUndo[i].item, sUndo[i].count);
    const char *nm = gItems[sUndo[first].item].name;
    gPlayer.meso -= pay;
    sUndoN = first;
    sSaleN--;
    Ui_HeaderDirty();
    Save_RequestSoon();
    if (n == 1)
        Say(TC_WHITE, "\"%s, back.\"", nm, NULL);
    else
        Say(TC_WHITE, "\"Here, all of it back.\"", NULL, NULL);
    Sfx_Play(SND_PICKUP);
    DrawStrip();
    sCard = CARD_NONE;
    BuildSell();
    Draw();
}

static void BuyWonder(int u)
{
    char b[48];
    if (!WonderCost(u)) {
        Say(TC_MUTED, "\"That's all of it I can give you.\"", NULL, NULL);
    } else if (Shop_Purse(sShop) < WonderCost(u)) {
        Say(TC_RED, "\"More Grist than you hold, alas.\"", NULL, NULL);
    } else if (u == W_MARKET) {
        Market_Expand();
        Say(TC_GOLD, "\"More room at the market. As foretold.\"", NULL, NULL);
    } else {
        Grist_Buy(u);
        const char *name = gGristUpgrades[u].name;
        if (gGristRank[u] == 1) {                    // a new skill in the web's centre
            Say(TC_GOLD, "\"%s is yours now. Look in your Skills.\"", name, NULL);
            snprintf(b, sizeof b, "New skill: %s", name);
        } else {
            Say(TC_GOLD, "\"%s grows stronger.\"", name, NULL);
            snprintf(b, sizeof b, "%s rank %u", name, gGristRank[u]);
        }
        Ui_Toast(b, TC_GOLD);
    }
    DrawStrip();
}

static void BuyAct(void)
{
    char t[24];
    int i = sBuySel;
    if (IsWonder(i)) {
        BuyWonder(i);
        return;
    }
    i = LineOf(i);
    u16 item = Shop_Item(sShop, i);
    if (item == ITEM_EMPTY)
        return;
    const char *name = gItems[item].name;
    if (!Shop_Buy(sShop, i, sQty)) {
        Sfx_Play(SND_MENU_CLOSE);
        int town = Shop_Town(sShop);
        if (Shop_Locked(sShop, i))
            Say(TC_EPIC, "\"I keep that for %s friends of %s.\"", Rep_TierName(Shop_RepNeed(sShop, i)),
                town >= 0 ? gRepTowns[town].name : "the town");
        else if (!Shop_Stock(sShop, i)) {
            Duration(t, sizeof t, Shop_SecsToNext(sShop, i));
            Say(TC_RED, sMystic ? "\"Vanished. It returns in %s.\"" : "\"All gone, sorry! More in %s.\"", t, NULL);
        } else if (Companion_ByEgg(item) >= 0 && (Companion_Owned(Companion_ByEgg(item)) || Inv_Count(item) || Nest_Holds(item)))
            Say(TC_RED, "\"That one's already yours.\"", NULL, NULL);
        else if (Heirloom_Of(item) >= 0 && Heirloom_Carried(item))
            Say(TC_RED, "\"It travels with you already.\"", NULL, NULL);
        else if (Shop_Purse(sShop) < Shop_Price(sShop, i) * sQty)
            Say(TC_RED, sMystic ? "\"More Grist than you hold, alas.\"" : "\"Hmm, you're a little short for %s.\"",
                sMystic ? NULL : name, NULL);
        else
            Say(TC_RED, sMystic ? "\"Your bag can't hold more wonders.\"" : "\"Your bag's full, friend!\"", NULL, NULL);
        DrawStrip();
        return;
    }
    Sfx_Play(SND_MESO);
    snprintf(t, sizeof t, "%u", sQty);
    if (sMystic) {
        if (sQty > 1)
            Say(TC_GOLD, "\"%sx %s. They chose you.\"", t, name);
        else
            Say(TC_GOLD, "\"%s. It chose you, you know.\"", name, NULL);
    } else if (sQty > 1)
        Say(TC_GREEN, "\"%sx %s! Thank you kindly.\"", t, name);
    else
        Say(TC_GREEN, "\"One %s! Thank you kindly.\"", name, NULL);
    DrawStrip();
    sQty = 1;
}

// Sell / the Buy button: Sell's card sells; Buy's item (step 1) goes on to its quantity (step 2), or the keeper says
// why not (sold out, locked, short); step 2 buys, and goes back to the item once no more can be bought
static void Act(void)
{
    if (sMode == MODE_SELL)
        SellAct();
    else if (IsWonder(sBuySel))
        BuyAct();
    else if (sCard == CARD_INFO && CanQty(LineOf(sBuySel))) {
        sCard = CARD_QTY;
        sQty = 1;
    } else {
        if (sCard == CARD_INFO)
            sQty = 1;
        int lines = sShop == SHOP_ARMORER ? 0 : Shop_Lines(sShop);
        BuyAct();
        if (sShop != SHOP_ARMORER && Shop_Lines(sShop) != lines)
            sCard = CARD_NONE;                      // the line left the shelf with it (a boss's piece)
        if (sCard == CARD_QTY && !CanQty(LineOf(sBuySel)))
            sCard = CARD_INFO;
    }
    sInvSeen = gInvStamp;
    Draw();
}

static u16 ShownItem(void);

static u16 QtyStock(void)                         // the most the count can go to (the +/- buttons)
{
    if (sMode == MODE_SELL) {
        u8 idx;
        const ItemStack *ss = SellStack(sSellSel, &idx);
        return ss ? ss->count : 1;
    }
    if (BuyItem(sBuySel) == ITEM_NONE)
        return 1;                                 // a wonder: one at a time
    u16 s = Shop_Stock(sShop, LineOf(sBuySel));
    return s ? s : 1;
}

static void QtyAdd(int d)
{
    int q = sQty + d, top = QtyStock();
    if (q > top) q = top;
    if (q < 1) q = 1;
    if (q != sQty) {
        sQty = (u16)q;
        DrawCard();
    }
}

// [-] / [+]: Sell's card row, Buy's quantity step
static bool InMinus(const UiTouch *t)
{
    if (sMode == MODE_BUY)
        return IsGear(ShownItem()) ? Ui_In(t->x, t->y, GC_QM_X - 4, QQ_Y - 4, QQ_W + 8, 22)
                                   : Ui_In(t->x, t->y, QM_X - 6, QQ_Y - 4, QQ_W + 12, 24);
    return Ui_In(t->x, t->y, MINUS_X - 4, QROW_Y - 4, QBTN_W + 8, 24);
}

static bool InPlus(const UiTouch *t)
{
    if (sMode == MODE_BUY)
        return IsGear(ShownItem()) ? Ui_In(t->x, t->y, GC_QP_X - 4, QQ_Y - 4, QQ_W + 8, 22)
                                   : Ui_In(t->x, t->y, QP_X - 6, QQ_Y - 4, QQ_W + 12, 24);
    return Ui_In(t->x, t->y, PLUS_X - 4, QROW_Y - 4, QBTN_W + 8, 24);
}

static bool QtyShown(void)                        // the card shows [-] n [+]
{
    if (sMode == MODE_BUY && sCard != CARD_QTY)
        return false;
    return QtyStock() > 1;
}

// + / - held keep counting, as the equip page's stat rows (beta B27): ammunition is bought
// by the hundred now (tools/ammo_shops_2026_11_17.py) and the count went up one a tap. After a third of a second
// 30 a second, after two seconds 5 a step, after four 25 (a 1,000 stack sold back).
static s8 sQtyHold;
static u16 sQtyT;

static void QtyHoldTick(const UiTouch *t)
{
    if (!sQtyHold)
        return;
    if (!sCard || !t->held || !(sQtyHold > 0 ? InPlus(t) : InMinus(t))) {
        sQtyHold = 0;
        return;
    }
    if (++sQtyT < 20 || (sQtyT & 1))
        return;
    QtyAdd(sQtyHold * (sQtyT >= 240 ? 25 : sQtyT >= 120 ? 5 : 1));
    if (sQtyT > 1000)
        sQtyT = 240;
}

// The item in the card (none for a Wonder row or an empty list): its icon / name opens its tooltip
static u16 ShownItem(void)
{
    if (sMode == MODE_SELL) {
        u8 idx;
        const ItemStack *st = SellStack(sSellSel, &idx);
        return st ? st->item : ITEM_NONE;
    }
    return BuyItem(sBuySel);
}

static bool CanAct(void)
{
    if (sMode == MODE_SELL) {
        u8 idx;
        const ItemStack *st = SellStack(sSellSel, &idx);
        return st && Sellable(st->item);
    }
    if (sBuySel >= sBuyCount)
        return false;
    if (IsWonder(sBuySel))
        return WonderCost(sBuySel) != 0;
    return BuyItem(sBuySel) != ITEM_NONE;          // (out of stock / locked / short: the keeper says why)
}

// ------------------------------------------------------------------ page

static void Open(void)
{
    sShop = sNext >= 0 ? sNext : gLevel.info ? Shop_ForLevel(gLevel.info - gLevels) : -1;   // keeper's, else the general store
    sNext = -1;
    sMystic = sShop >= 0 && Shop_IsGrist(sShop);
    sToken = Shop_Token(sShop);
    Ui_PagePanel();
    Text_SetShopLook(true, sMystic);
    Text_SetRowsWood(STRIP_Y / 8, GOODS_Y / 8);
    Text_SetRowsWood(BAR_ROW, 24);
    SubGfx_Acquire();
    SubGfx_UseBig();                                // full-size icons, the satchel's wells
    Leather(true);
    sGoodsWood = false;
    Backdrop(STRIP_Y, 192);
    Text_Pill(PORTRAIT_X, PORTRAIT_Y - 1, 36, 28, TC_CHIP_ON, sMystic ? TC_GOLD : TC_CHIP_EDGE);   // the shopkeeper's frame
    // the keeper's own face (every meso shop showed the same merchant); the merchant if it can't load
    bool face = !sMystic && SubGfx_NpcFace(KeeperNpc(), PORTRAIT_X + 2, PORTRAIT_Y - 6, true);
    SubGfx_Ui(sMystic ? UISPR_CONJURER : UISPR_MERCHANT, PORTRAIT_X + 2, PORTRAIT_Y - 6, !face);
    sBuySel = 0;
    sSellSel = 0;
    sQty = 1;
    sMode = MODE_BUY;
    sConfirm = -1;
    sCard = CARD_NONE;
    sBulkArmed = BULK_NONE;
    sUndoN = sSaleN = 0;
    sTabsFocus = false;
    sRfFocus = 0;
    sHold.on = false;
    sQtyHold = 0;
    Greet();
    DrawStrip();
    Draw();
}

static void Close(void)
{
    if (sMystic)
        SubGfx_TreeIconsFree();                 // the wonders' icons
    Leather(false);
    SubGfx_Release();
    Text_SetShop(false);
    Text_SetRowsDark(STRIP_Y / 8, 24, false);
    sGoodsWood = false;                         // (UiShop_Velvet: the Grist page's rows)
    if (Npc_Talking())
        Npc_EndTalk();                          // opened by talking to the keeper
}

static bool Back(void)                          // B: one step back (quantity, item), then the shop
{
    if (sCard) {
        CloseCard();
        return true;
    }
    return false;
}

// a hold on a pocket: that item's tooltip
static void HoldTip(int x, int y)
{
    if (sMode == MODE_SELL) {
        int c = CellAt(x, y);
        u8 idx;
        const ItemStack *st = c >= 0 ? SellStack(Page() * GPER + c, &idx) : NULL;
        if (st) {
            int cx, cy;
            CellPos(c, &cx, &cy);
            UiTip_ShowEnh(st->item, Inv_Enh(sTab, idx), cx, cy, GCELL, STRIP_Y, -1, 0);
        }
        return;
    }
    int c = TileAt(x, y);
    u16 item = c >= 0 ? BuyItem(BuyPage() * BPER + c) : ITEM_NONE;
    if (item != ITEM_NONE) {
        int cx, cy;
        TilePos(c, &cx, &cy);
        UiTip_Show(item, cx, cy, GCELL, STRIP_Y, -1, 0);
    }
}

// Buy: pick pocket i (another page: that page)
static void SelectTile(int i)
{
    if (i < 0 || i >= sBuyCount || i == sBuySel)
        return;
    int pg = BuyPage(), was = sBuySel;
    sBuySel = (u16)i;
    if (BuyPage() != pg)
        DrawBuyGrid();
    else {
        DrawTile(was % BPER);
        DrawTile(i % BPER);
    }
    DrawBuyHead();
}

static void SelectPocket(int i)
{
    if (i < 0 || i >= sSellCount)
        return;
    int pg = Page();
    sSellSel = (u16)i;
    if (Page() != pg)
        DrawBagTabs();                          // (the pager)
    DrawGrid();
}

static void Nav(u16 nav)
{
    if (sCard) {
        if (nav & KEY_A) {
            if (CanAct())
                Act();
        } else if (QtyShown() && (nav & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN))) {
            QtyAdd(nav & KEY_RIGHT ? 1 : nav & KEY_LEFT ? -1 : nav & KEY_UP ? 10 : -10);
        }
        return;
    }
    if (sTabsFocus) {
        if (nav & (KEY_DOWN | KEY_A)) {
            sTabsFocus = false;
            DrawStrip();
            Draw();
        } else if (nav & (KEY_LEFT | KEY_RIGHT)) {
            TabStep(nav & KEY_RIGHT ? 1 : -1);
        }
        return;
    }
    if (sMode == MODE_BUY) {                            // (as Sell's pockets: through the pages in order)
        int i = sBuySel;
        if (sRfFocus) {                                 // the Armorer's Reforge
            if (nav & KEY_A) {
                Ui_PushPageOver(sRfFocus == 2 ? &gPageGearPower : &gPageReforge);
                return;
            }
            sRfFocus = nav & KEY_RIGHT ? 2 : nav & KEY_LEFT ? 1 : 0;
            DrawBuyGrid();
            return;
        }
        if ((nav & KEY_DOWN) && ReforgeShown()) {
            sRfFocus = 1;
            DrawBuyGrid();
            return;
        }
        if (nav & KEY_A)
            OpenCard();
        else if ((nav & KEY_UP) && i % BPER < BCOLS && !sMystic && sToken == ITEM_NONE) {
            sTabsFocus = true;
            DrawStrip();
            DrawBuyHead();
            DrawBuyGrid();
        } else if (nav & KEY_UP)
            SelectTile(i - BCOLS);
        else if ((nav & KEY_DOWN) && i + BCOLS < sBuyCount)
            SelectTile(i + BCOLS);
        else if (nav & KEY_LEFT)
            SelectTile(i - 1);
        else if (nav & KEY_RIGHT)
            SelectTile(i + 1);
        return;
    }
    int i = sSellSel;
    if (nav & KEY_A)
        OpenCard();
    else if ((nav & KEY_UP) && (!sSellCount || i % GPER < GCOLS)) {
        sTabsFocus = true;
        DrawBagTabs();
        DrawGrid();
    } else if (nav & KEY_UP)
        SelectPocket(i - GCOLS);
    else if ((nav & KEY_DOWN) && i + GCOLS < sSellCount)
        SelectPocket(i + GCOLS);
    else if (nav & KEY_LEFT)
        SelectPocket(i - 1);
    else if (nav & KEY_RIGHT)
        SelectPocket(i + 1);
}

// taps on the strip, the bar and the Sell tab's own row (any view): true when one was taken
static bool CommonTap(const UiTouch *t)
{
    for (int m = 0; m < 2 && !sMystic && sToken == ITEM_NONE; m++)
        if (Ui_In(t->x, t->y, m ? TAB_SELL_X : TAB_BUY_X, TAB_Y - 3, TAB_W, 17)) {
            bool was = sTabsFocus;
            sTabsFocus = false;
            if (sMode != m)
                SetMode((u8)m);
            else if (sCard) {                       // (its own tab: back to the grid / pockets)
                sCard = CARD_INFO;
                CloseCard();
            }
            else if (was) {
                DrawStrip();
                Draw();
            }
            return true;
        }
    if (Ui_In(t->x, t->y, LEAVE_X, BAR_Y - 3, LEAVE_W, 20)) {
        Ui_PopPage();
        return true;
    }
    if (sSaleN && Ui_In(t->x, t->y, UNDO_X, UNDO_Y, UNDO_W, 14)) {
        Undo();
        return true;
    }
    if (Ui_In(t->x, t->y, SELLM_X, BAR_Y - 3, SELLM_W, 20) && BulkState(BULK_MARKED)) {
        SellBulk(BULK_MARKED);
        return true;
    }
    if (Ui_In(t->x, t->y, JUNK_X, BAR_Y - 3, JUNK_W + 2, 20) && BulkState(BULK_JUNK)) {
        SellBulk(BULK_JUNK);
        return true;
    }
    if (sMode == MODE_SELL && !sCard && sTab != INV_LIFE && Ui_In(t->x, t->y, SORT_X, BAR_Y - 3, SORT_W, 20)) {
        Inv_Sort(sTab);
        sSellSel = 0;
        sConfirm = -1;
        sBulkArmed = BULK_NONE;
        Save_RequestSoon();
        Draw();
        return true;
    }
    sBulkArmed = BULK_NONE;                             // (any other tap: the next one asks again)
    return false;
}

static void CardTouch(const UiTouch *t)
{
    if (!t->down)
        return;
    if (IsGear(ShownItem())) {                          // its icon: the whole tooltip
        if (Ui_In(t->x, t->y, GC_IX - 3, GC_IY - 3, 32, 32)) {
            u8 idx = 0;
            bool mine = sMode == MODE_SELL && SellStack(sSellSel, &idx);
            UiTip_ShowEnh(ShownItem(), mine ? Inv_Enh(sTab, idx) : NULL, GC_IX, GC_IY, 24, STRIP_Y, -1, 0);
            return;
        }
    } else if (UiTip_Tap(t, ShownItem(), CI_X - 2, CI_Y - 2, CNAME_X + CNAME_W - CI_X, 26, STRIP_Y))
        return;
    if (Ui_In(t->x, t->y, CLOSE_X, CARD_Y, 18, 18) ||
        t->y < GOODS_Y || t->y >= GOODS_END) {          // a tap off the card closes it
        CloseCard();
        return;
    }
    if (sMode == MODE_SELL && !IsGear(ShownItem()) && Sellable(ShownItem()) && SellStackCount() > 1 && t->y >= QROW_Y - 3 &&
        t->y < QROW_Y + 19) {
        u16 all = SellStackCount();
        u16 q = t->x >= Q1_X && t->x < Q1_X + Q1_W ? 1 : t->x >= QH_X && t->x < QH_X + QH_W ? (u16)((all + 1) / 2) :
                t->x >= QA_X && t->x < QA_X + QA_W ? all : 0;
        if (q) {
            sQty = q;
            Draw();
            return;
        }
    }
    if (QtyShown() && InMinus(t)) {
        sQtyHold = -1, sQtyT = 0;
        QtyAdd(-1);
        return;
    }
    if (sCard == CARD_QTY && sMode == MODE_BUY && !IsGear(ShownItem()) && BuyItem(sBuySel) != ITEM_NONE && QtyStock() > 1 &&
        Ui_In(t->x, t->y, QMAX_X - 2, QROW_Y - 3, QMAX_W + 4, 22)) {
        QtyAdd(QtyMax() - sQty);
        return;
    }
    if (QtyShown() && InPlus(t)) {
        sQtyHold = 1, sQtyT = 0;
        QtyAdd(1);
        return;
    }
    if (Ui_In(t->x, t->y, ACT_X - 2, QROW_Y - 3, ACT_W + 4, 22) && CanAct())
        Act();
}

// Buy's grid: a pocket's tap opens its card, a hold its tooltip; the name plate's tap the tooltip; the pager
static void BuyGridTouch(const UiTouch *t)
{
    UiTouch rt;
    switch (UiHold_Step(&sHold, t)) {
    case UIHOLD_WAIT:
        return;
    case UIHOLD_LONG:
        HoldTip(sHold.x, sHold.y);
        return;
    case UIHOLD_TAP:
        rt = (UiTouch){ .down = true, .x = sHold.x, .y = sHold.y };
        t = &rt;
        break;
    }
    if (!t->down)
        return;
    for (int k = 0; k < 2 && ReforgeShown(); k++)
        if (Ui_In(t->x, t->y, RF_X(k), RF_Y, RF_W, RF_H)) {
            Ui_PushPageOver(k ? &gPageGearPower : &gPageReforge);                       // (Back returns to the Armorer)
            return;
        }
    sRfFocus = 0;
    if (!sTabsFocus && UiTip_Tap(t, BuyItem(sBuySel), BNAME_X, BTAB_Y - 1, BNAME_W, 16, STRIP_Y))
        return;
    int pg = PagerTap(t);
    if (pg && BuyPage() + pg >= 0 && BuyPage() + pg < BuyPages()) {
        sBuySel = (u16)((BuyPage() + pg) * BPER);
        DrawBuyHead();
        DrawBuyGrid();
        return;
    }
    int c = TileAt(t->x, t->y), i = BuyPage() * BPER + c;
    if (c < 0 || i >= sBuyCount || (!IsWonder(i) && BuyItem(i) == ITEM_NONE))
        return;
    if (UiHold_Begin(&sHold, t))
        return;
    bool was = sTabsFocus;
    sTabsFocus = false;
    if (was)
        DrawStrip();
    sBuySel = (u16)i;
    OpenCard();
}

static void GridTouch(const UiTouch *t)
{
    UiTouch rt;
    switch (UiHold_Step(&sHold, t)) {           // a pocket: tap opens its card, hold shows its tooltip
    case UIHOLD_WAIT:
        return;
    case UIHOLD_LONG:
        HoldTip(sHold.x, sHold.y);
        return;
    case UIHOLD_TAP:
        rt = (UiTouch){ .down = true, .x = sHold.x, .y = sHold.y };
        t = &rt;
        break;
    }
    if (!t->down)
        return;
    for (int i = 0; i < INV_TABS; i++)
        if (Ui_In(t->x, t->y, 6 + i * BTAB_W, BTAB_Y - 2, BTAB_W - 4, 18) && Inv_TabAt(i) != sTab) {
            sTabsFocus = false;
            SetBagTab(Inv_TabAt(i));
            return;
        }
    int pg = PagerTap(t);
    if (pg && Page() + pg >= 0 && Page() + pg < Pages()) {
        sSellSel = (u16)((Page() + pg) * GPER);
        DrawBagTabs();
        DrawGrid();
        return;
    }
    int c = CellAt(t->x, t->y);
    if (c < 0 || Page() * GPER + c >= sSellCount)
        return;
    if (UiHold_Begin(&sHold, t))
        return;
    sSellSel = (u16)(Page() * GPER + c);
    sTabsFocus = false;
    OpenCard();
}

static void Update(const UiTouch *t)
{
    QtyHoldTick(t);
    if (++sTick % 60 == 0) {                      // restock countdowns (sTick wraps at 240: whole seconds)
        if (sCard && sMode == MODE_BUY)
            DrawCard();
        else if (!sCard && sMode == MODE_BUY && !t->held && BuySig() != sBuySig) {
            DrawBuyHead();                         // (a line back in stock)
            DrawBuyGrid();
        }
        DrawBar();
    } else if (sMystic && sTick % 6 == 0)
        ShopTwinkle(sTick);
    if (sTick >= 240)
        sTick = 0;
    if (sInvSeen != gInvStamp && sMode == MODE_SELL && !t->held) {   // (a potion drunk from a key meanwhile...)
        u8 idx;
        const ItemStack *was = sCard ? SellStack(sSellSel, &idx) : NULL;
        u16 item = was ? was->item : ITEM_NONE;
        BuildSell();
        if (sCard && (!SellStack(sSellSel, &idx) || gInv.slot[sTab][idx].item != item))
            sCard = CARD_NONE;
        Draw();
    }
    if (gUiNav & (KEY_A | KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)) {
        Nav(gUiNav);
        return;
    }
    if (t->down && CommonTap(t))
        return;
    if (sCard)
        CardTouch(t);
    else if (sMode == MODE_SELL)
        GridTouch(t);
    else
        BuyGridTouch(t);
}

const UiPageDef gPageShop = { Open, Update, Close, Back, false, true };   // navKeys: the D-pad drives the page
