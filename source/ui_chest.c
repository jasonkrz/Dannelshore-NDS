// The treasure chest page (lootroom.h): the dungeon chest's loot hovering in the light of the opened chest
// (same day: "change the background to not use the default parchment, should be a treasure chest background,
// don't show stats the player can tap to see them"). The scene is tools/chest_art.py (MapleStory's Goo Ruins gold
// chest, lid open, beams rising) on sub BG2, borrowed like the Free Market's stall (ui_market.c). The loot is a row
// of icons in the beams, each ringed in its rarity's colour (a wear check on gear, a count on stacks); nothing else.
// Tapping a piece opens its card (stats, set, "Dungeon exclusive") with Take; Take all does the lot or nothing when
// the bag can't hold it all. Back leaves the chest open: walk up to
// it again (Up / A) for what's left. B closes the card first.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "textfile.h"
#include "asset.h"
#include "inventory.h"
#include "lootroom.h"
#include "player.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_upgrade.h"
#include "ui_slots.h"
#include "gen/assets.h"

#define ROW_Y    58                 // the loot row (cells CELL px, centred)
#define CELL     30
#define ICON_OFS 3
#define CARD_Y   92                 // the piece's card: full width under the row
#define CARD_H   96
#define TAKE_X   186
#define TAKE_W   60
#define BAR_Y    172
#define ALL_X    6
#define ALL_W    64
// the scene layer: the Free Market's slot (map base 3, tile base 6, tiles 260.., palette banks 1..12)
#define SCN_MAP_BASE  3
#define SCN_TILE_BASE 6
#define SCN_BLANK     259
#define SCN_BG        6
#define SCN_BANKS     12
#define SCENE_Y       40
#define SCENE_ROWS    19

static s8 sSel = -1;
static bool sCard;
static u32 sSeen;
static u8 *sArt;
static u16 sOldCnt;

// ------------------------------------------------------------------ the scene

static void SceneShow(void)
{
    const u8 *p = sArt + 8;
    u8 pals = sArt[5];
    u16 tile0 = *(const u16 *)(sArt + 6);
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
}

static void SceneOn(void)
{
    sArt = Asset_Load("ui/chest.bin", NULL);
    if (sArt && memcmp(sArt, "MKS1", 4)) {
        free(sArt);
        sArt = NULL;
    }
    if (!sArt) {                                    // no art: the dark panel at least, never the parchment
        Ui_TreeReset();
        Ui_TreePanel(0, SCENE_Y / 8, 32, 24 - SCENE_Y / 8, RGB15(14, 10, 6));
        return;
    }
    sOldCnt = REG_BG2CNT_SUB;
    REG_BG2CNT_SUB = (u16)(BG_32x32 | BG_COLOR_16 | BG_MAP_BASE(SCN_MAP_BASE) | BG_TILE_BASE(SCN_TILE_BASE) | BG_PRIORITY(3));
    bgSetScroll(SCN_BG, 0, 0);
    Ui_ClearPanelRows(SCENE_Y / 8, 24);
    SceneShow();
}

static void SceneOff(void)
{
    if (!sArt)
        return;
    REG_BG2CNT_SUB = sOldCnt;
    bgSetScroll(SCN_BG, 0, 0);
    u16 *map = (u16 *)((u8 *)BG_GFX_SUB + SCN_MAP_BASE * 0x800);
    for (int i = 0; i < 0x400; i++)
        map[i] = 0;
    free(sArt);
    sArt = NULL;
}

// ------------------------------------------------------------------ the loot

static int RowX(void) { return 128 - LootRoom_Count() * CELL / 2; }
static int CellX(int c) { return RowX() + c * CELL; }
static int CellY(int c)                             // a gentle arc, as if they'd just popped out
{
    int n = LootRoom_Count(), d = 2 * c - (n - 1);
    return ROW_Y + (d * d) / 10;
}

static void DrawCell(int c)
{
    int x = CellX(c), y = CellY(c);
    const LootSlot *s = LootRoom_Slot((u8)c);
    bool has = s && !s->taken;
    SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
    SubGfx_SetCellBig((u8)c, has ? s->item : ITEM_NONE, x + ICON_OFS, y + ICON_OFS, false);
    if (!has)
        return;
    u8 ring = gItems[s->item].rarity ? Text_RarityColor(gItems[s->item].rarity) : TC_MUTED;
    Text_Ring(x + CELL / 2, y + CELL / 2, CELL / 2 - 1, c == sSel && sCard ? TC_GOLD : ring);
    if (c == sSel && sCard)
        Text_Ring(x + CELL / 2, y + CELL / 2, CELL / 2, TC_GOLD);
    if (gItems[s->item].type == ITYPE_EQUIP)
        UiUpgrade_Badge(x + CELL - 8, y + 2, s->item, NULL);
    if (s->count > 1) {
        char n[8];
        snprintf(n, sizeof n, "%u", s->count);
        Text_DrawOutlinedRight(x + CELL - 3, y + CELL - 11, n, TC_SHADOW, TC_WHITE);
    }
}

static void DrawCard(void)
{
    const LootSlot *s = LootRoom_Slot((u8)sSel);
    const ItemData *it = &gItems[s->item];
    char b[40];
    int x = 4, w = 248, y = CARD_Y;
    Text_FillRect(x, y, w, CARD_H, TC_CHIP_EDGE);                   // the tooltip look of the tree pages
    Text_FillRect(x + 1, y + 1, w - 2, CARD_H - 2, TC_MUTED);
    Text_FillRect(x + 2, y + 2, w - 4, CARD_H - 4, TC_CELL);
    Text_DrawFit(x + 6, y + 4, TAKE_X - x - 12, it->name, Text_RarityColor(it->rarity));
    Text_Pill(TAKE_X, y + 4, TAKE_W, 16, TC_CHIP_ON, TC_GOLD);
    Text_DrawCentered(TAKE_X + TAKE_W / 2, y + 6, "Take", TC_GREEN);
    int ly = y + 4 + TEXT_LINE_H, lw = 126, rx = x + 6 + lw + 8, rw = w - (rx - x) - 6;
    const char *tag = LootRoom_Exclusive(s->item) ? "Dungeon exclusive" : Text_RarityName(it->rarity);
    u8 tagInk = LootRoom_Exclusive(s->item) ? TC_EPIC : Text_RarityColor(it->rarity);
    bool gear = it->type == ITYPE_EQUIP || it->type == ITYPE_CASH;
    if (tag && gear)
        Text_DrawFit(rx, y + 24, rw, tag, tagInk);
    if (gear) {
        Text_SetSmall(true);                        // stats + set in the small font
        UiCard_Gear(x + 6, ly + 2, lw, s->item, NULL, true);
        if (UiCard_SetLines(rx, y + 26 + TEXT_LINE_H, rw, s->item, false) <= CARD_Y + CARD_H - 2)
            UiCard_SetLines(rx, y + 26 + TEXT_LINE_H, rw, s->item, true);   // its set beside the stats
        Text_SetSmall(false);
    } else {
        snprintf(b, sizeof b, "x%u", s->count);
        int ex = Text_Draw(x + 6, ly, b, TC_WHITE);
        if (tag)
            Text_Draw(ex + 8, ly, tag, tagInk);
        Text_DrawWrappedN(x + 6, ly + TEXT_LINE_H, w - 12, Item_Desc(s->item), TC_GOLD, 4);
    }
}

static void Redraw(void)
{
    char b[48];
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Text_DrawCentered(128, 42, LootRoom_Left() ? LootRoom_Name() : "You took it all.", TC_GOLD);
    for (int c = 0; c < LOOT_MAX; c++) {
        if (c < LootRoom_Count())
            DrawCell(c);
        else {
            SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
            SubGfx_SetCellBig((u8)c, ITEM_NONE, 0, 0, false);
        }
    }
    if (sCard && sSel >= 0 && LootRoom_Slot((u8)sSel) && !LootRoom_Slot((u8)sSel)->taken) {
        DrawCard();
        return;
    }
    sCard = false;
    if (LootRoom_Left()) {
        Text_Pill(ALL_X, BAR_Y, ALL_W, 16, TC_CHIP_ON, TC_GOLD);
        Text_DrawCentered(ALL_X + ALL_W / 2, BAR_Y + 2, "Take all", TC_GREEN);
    }
    snprintf(b, sizeof b, "Bag %u/%u", Inv_Used(ITYPE_EQUIP), gInv.capacity[ITYPE_EQUIP]);
    Text_DrawRight(UI_BACKP_X + UI_BACKP_W, BAR_Y - 14, b, Inv_Used(ITYPE_EQUIP) >= gInv.capacity[ITYPE_EQUIP] ? TC_RED : TC_WHITE);
    Ui_BackPill();
}

static void Open(void)
{
    SubGfx_Acquire();
    SubGfx_UseBig();
    Ui_PagePanel();
    SceneOn();
    Text_SetRowsDark(SCENE_Y / 8, 24, true);
    sSel = -1;
    sCard = false;
    sSeen = gInvStamp;
    Redraw();
}

static void Close(void)
{
    SceneOff();
    Text_SetRowsDark(SCENE_Y / 8, 24, false);
    SubGfx_Release();
}

static void Take(void)
{
    if (LootRoom_Take((u8)sSel)) {
        char b[88];
        snprintf(b, sizeof b, "Took %s", gItems[LootRoom_Slot((u8)sSel)->item].name);
        Ui_Toast(b, Text_RarityColor(gItems[LootRoom_Slot((u8)sSel)->item].rarity));
        sCard = false;
    }
    Redraw();
}

static void Update(const UiTouch *t)
{
    if (sSeen != gInvStamp) {
        sSeen = gInvStamp;
        Redraw();
    }
    if (gUiNav & KEY_A && sCard) {
        Take();
        return;
    }
    if (!t->down)
        return;
    for (int c = 0; c < LootRoom_Count(); c++)
        if (Ui_In(t->x, t->y, CellX(c), CellY(c), CELL, CELL)) {
            const LootSlot *s = LootRoom_Slot((u8)c);
            if (s && !s->taken) {
                bool again = sCard && sSel == c;
                sSel = (s8)c;
                sCard = !again;
                Redraw();
            }
            return;
        }
    if (sCard) {
        if (Ui_In(t->x, t->y, TAKE_X, CARD_Y + 2, TAKE_W, 20))
            Take();
        else if (!Ui_In(t->x, t->y, 4, CARD_Y, 248, CARD_H)) {
            sCard = false;                          // a tap off the card closes it
            Redraw();
        }
        return;
    }
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (LootRoom_Left() && Ui_In(t->x, t->y, ALL_X, BAR_Y - 2, ALL_W, 20)) {
        int n = LootRoom_TakeAll();
        if (n) {
            char b[32];
            snprintf(b, sizeof b, "Took %d piece%s", n, n == 1 ? "" : "s");
            Ui_Toast(b, TC_GREEN);
        }
        Redraw();
    }
}

static bool Back(void)
{
    if (sCard) {
        sCard = false;
        Redraw();
        return true;
    }
    return false;
}

// navKeys: in manual play B closed nothing and made the hero jump; now A takes the open card's
// piece, B closes the card, then the page (ui_common.h already listed the chest as a navKeys page)
const UiPageDef gPageChest = { Open, Update, Close, Back, false, true };
