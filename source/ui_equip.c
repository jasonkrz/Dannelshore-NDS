// drawn as an armour hall: painted backdrops (tools/hero_art.py), full-size icons
// in pockets, ink on paper for cards, stats and loadouts (ui_parts.h).
// Character / Equipment page (WoW-style paper doll): slot columns either side of the hero,
// weapon / shield / medal under him, tabs for Equipment, Cosmetic (CASH) and Stats (the totals). Tap a slot for its card (drawn
// over the hero), Unequip from the card. Empty slots show a silhouette of a basic item for that slot.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "debuff.h"
#include "dps.h"
#include "combat.h"
#include "inventory.h"
#include "life.h"
#include "loadout.h"
#include "sfx.h"
#include "mount.h"
#include "player.h"
#include "save.h"
#include "subgfx.h"
#include "text.h"
#include "storage.h"
#include "ui_upgrade.h"
#include "weaponskill.h"
#include "ui_common.h"
#include "ui_keys.h"
#include "ui_parts.h"
#include "ui_scroll.h"
#include "ui_slots.h"
#include "wardrobe.h"
#include "gen/assets.h"
#include "gen/tables.h"
#include "boon.h"
#include "favor.h"

#define TAB_Y     42
#define S         18        // small squares: the cards' lists, the life tools
#define WELL      26        // a piece's pocket on the racks (painted in the backdrop: tools/hero_art.py POCKETS)
#define WIN_X     58        // the hall between the racks
#define WIN_Y     57
#define WIN_W     140
#define WIN_H     134
#define NSLOT     17
#define PREVIEW_X 97        // the hero portrait (64x96 box, art ~44x66 from y 24), on the step under the arch
#define PREVIEW_Y 58
#define PLQ_W     29        // STR DEX | INT LUK either side of him: gold with points to spend, a tap puts one in
#define PLQ_H     21
static const u8 kPlqX[4] = { 60, 60, 167, 167 }, kPlqY[4] = { 100, 123, 100, 123 };
#define TORCH_Y   75        // the flames' box, 9 x 15, over the brackets
static const u8 kTorchX[2] = { 70, 177 };
// AP: the free points and the Auto / Manual switch, bottom left
#define AP_X      2
#define AP_Y      172
#define AP_W      53
// Back at the bottom right like every other page,
// under STR..LUK
// the pages' one Back pill (ui_common.h UI_BACKP_*: 56 x 16 at 196, 172); it was 38 x 14
#define BACK_X    UI_BACKP_X
#define BACK_Y    UI_BACKP_Y
#define BACK_W    UI_BACKP_W
static int sTipX, sTipY;
#define TIP_X     sTipX
#define TIP_Y     sTipY
#define TIP_W     136
static int sTipH = 60;     // sized to the item (measured), + the Unequip button row
#define TIP_H     sTipH

// Left: clothes (hat, top, bottom, shoes) then face / eye accessories and cape. Right: earrings, neck,
// shoulder, then belt and the rings. Under the hero: gloves, weapon, shield, medal.
// sLayout[i] = the equip slot shown at (sPosX[i], sPosY[i]).
static const u8 sLayout[NSLOT] = {
    SLOT_CAP, SLOT_COAT, SLOT_PANTS, SLOT_SHOES,
    SLOT_FACE_ACC, SLOT_EYE_ACC, SLOT_CAPE,
    SLOT_EARRINGS, SLOT_PENDANT, SLOT_SHOULDER,
    SLOT_BELT, SLOT_RING1, SLOT_RING2,
    SLOT_GLOVES, SLOT_WEAPON, SLOT_SHIELD, SLOT_MEDAL,
};
#define C1 2
#define C2 29
#define C3 201
#define C4 228
#define BX 71
#define BOT_Y 164
#define R(n) (61 + (n) * 27)
static const u8 sPosX[NSLOT] = {
    C1, C1, C1, C1,  C2, C2, C2,  C3, C3, C3,  C4, C4, C4,
    BX, BX + 29, BX + 58, BX + 87,
};
static const u8 sPosY[NSLOT] = {
    R(0), R(1), R(2), R(3),  R(0), R(1), R(2),  R(0), R(1), R(2),  R(0), R(1), R(2),
    BOT_Y, BOT_Y, BOT_Y, BOT_Y,
};

enum { TAB_EQUIP, TAB_COSMETIC, TAB_STATS, TAB_LOADOUT, TAB_COUNT };
static u8 sTab;
#define sCosmetic (sTab == TAB_COSMETIC)
static s8 sTip = -1;                // layout index of the open card (-1: none)
static bool sPortraitDirty = true;  // re-merge the portrait's layers (open / outfit changed)
// Picker (QA, WoW-style): tap an empty slot, or Change on a worn piece's card -> the bag
// items that fit it: icon, name, what would change; a tap wears it, a hold is its tooltip.
#define PICK_ROWS 5
#define PICK_ROW  20
#define PICK_TOP  18                // the card's title over the rows
#define PICK_CELL NSLOT             // the rows' icon cells, after the slots'
static s8 sPick = -1;               // layout index of the slot being filled (-1: none)
static u8 sPickN, sPickIdx[INV_CAP];
static u16 sPickItem[INV_CAP];
static u32 sPickStamp;              // the bag it was made from
static int sPickX, sPickY, sPickH;
static UiScroll sList = { .rowH = PICK_ROW, .rows = PICK_ROWS, .bg = PC_PAPER };
static bool sHeld;                  // a row is held down: its tooltip after UIHOLD_FRAMES
static u8 sHeldT;
static bool sMounts;                // the card is the mounts' (Ride, with more than one)
// Ride / Walk beside the tabs, once a mount is yours
#define RIDE_X    213
#define RIDE_W    39

static u16 *Set(void) { return sCosmetic ? gPlayer.cosmetic : gPlayer.equip; }
static u16 ItemAt(int i) { return Set()[sLayout[i]]; }
static void CellPos(int i, int *x, int *y) { *x = sPosX[i]; *y = sPosY[i]; }

static int CellAt(int px, int py)
{
    for (int i = 0; i < NSLOT; i++)
        if (Ui_In(px, py, sPosX[i] - 1, sPosY[i] - 1, WELL + 2, WELL + 2))
            return i;
    return -1;
}

#define UNEQ_W 52                 // the card's Unequip button (bottom left of the card), Change (bottom right)
#define FOOT_Y   (TIP_Y + TIP_H - 19)
#define CHANGE_X (TIP_X + TIP_W - 4 - UNEQ_W)
static bool InUnequip(int px, int py) { return Ui_In(px, py, TIP_X + 4, FOOT_Y - 1, UNEQ_W, 17); }
static bool InChange(int px, int py) { return Ui_In(px, py, CHANGE_X, FOOT_Y - 1, UNEQ_W, 17); }
// the favourite star (lootfilter.h Fav_*): a chip between Unequip and Change, worn gear only
#define FAV_X (TIP_X + TIP_W / 2 - 6)
static bool InFav(int px, int py) { return Ui_In(px, py, FAV_X - 3, FOOT_Y - 1, 19, 17); }
static bool AnyPick(int i);
static bool AnyMount(void);
static void DrawPicker(int i);
static void DrawMounts(void);
static void DrawStats(void);
static void DrawLoadouts(void);

// ------------------------------------------------------------------ drawing

static const u8 kTabX[TAB_COUNT] = { 4, 66, 120, 162 }, kTabW[TAB_COUNT] = { 60, 52, 40, 48 };

// ---- the hall
static const char *sBd;                     // the backdrop on show

// The banner in the class's colour: the backdrop's strong reds are its cloth and nothing else, so their lightness is kept
// and the hue goes to the class's.
static void Banner(void)
{
    static const u16 kCloth[CLASS_COUNT] = {        // at the cloth's middle tone
        [CLASS_BEGINNER] = RGB15(8, 13, 18), [CLASS_BARBARIAN] = RGB15(17, 3, 4), [CLASS_DRUID] = RGB15(5, 13, 5),
        [CLASS_SAMURAI] = RGB15(5, 6, 18), [CLASS_HUNTER] = RGB15(3, 13, 12), [CLASS_MOB] = RGB15(19, 9, 3),
        [CLASS_NECROMANCER] = RGB15(12, 4, 17), [CLASS_HOMESTEADER] = RGB15(18, 13, 3), [CLASS_TINKERER] = RGB15(12, 12, 14),
    };
    u16 t = kCloth[gPlayer.classId < CLASS_COUNT ? gPlayer.classId : 0];
    for (int i = 16; i < 13 * 16; i++) {
        u16 c = BG_PALETTE_SUB[i];
        int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
        if (r < 7 || r * 10 < g * 28 || r * 10 < b * 24)
            continue;
        int o[3] = { t & 31, t >> 5 & 31, t >> 10 & 31 };
        for (int k = 0; k < 3; k++) {
            o[k] = o[k] * r / 16 + (g < b ? g : b) / 3;
            o[k] = o[k] > 31 ? 31 : o[k];
        }
        BG_PALETTE_SUB[i] = RGB15(o[0], o[1], o[2]);
    }
}

static void Frame(int x, int y, int w, int h, u8 c)
{
    Text_FillRect(x, y, w, 1, c);
    Text_FillRect(x, y + h - 1, w, 1, c);
    Text_FillRect(x, y + 1, 1, h - 2, c);
    Text_FillRect(x + w - 1, y + 1, 1, h - 2, c);
}

static u8 Edge(u16 it) { return it == ITEM_NONE ? PC_BRASS : gItems[it].rarity ? Part_Rarity(gItems[it].rarity, false) : PC_FOLD; }

static void Torches(int t)                              // t: frames, a new flame every 7th
{
    static const u8 kFlame[4][75] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x70, 0x00, 0x00,  0x00, 0x00, 0xEE, 0x00, 0x00,  0x00, 0x70, 0x3E, 0x07, 0x00,  0x00, 0xE0, 0x33, 0x0E, 0x00,  0x00, 0xE7, 0x33, 0x7E, 0x00,  0x00, 0x3E, 0x33, 0x7E, 0x00,  0x70, 0x3E, 0x31, 0xEE, 0x00,  0x70, 0x3E, 0x31, 0xEE, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0x00, 0x3E, 0x33, 0x0E, 0x00,  0x00, 0xE7, 0xE1, 0x07, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0xE0, 0x00, 0x00, 0x00,  0x00, 0xE0, 0x0E, 0x00, 0x00,  0x00, 0xE7, 0xE3, 0x00, 0x00,  0x00, 0x3E, 0xE3, 0x07, 0x00,  0x00, 0x3E, 0x31, 0x0E, 0x00,  0x70, 0x3E, 0x31, 0x7E, 0x00,  0x70, 0x3E, 0x31, 0xEE, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0x00, 0x3E, 0x33, 0x0E, 0x00,  0x00, 0xE7, 0xE1, 0x07, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x70, 0x00, 0x00, 0x00,  0x00, 0xE0, 0x0E, 0x00, 0x00,  0x00, 0x37, 0x7E, 0x00, 0x00,  0x00, 0x3E, 0xE3, 0x00, 0x00,  0x70, 0x3E, 0xE3, 0x07, 0x00,  0x70, 0x3E, 0x33, 0x0E, 0x00,  0xE0, 0x3E, 0x31, 0x7E, 0x00,  0xE0, 0x3E, 0x31, 0x7E, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0x00, 0x3E, 0x33, 0x0E, 0x00,  0x00, 0xE7, 0xE1, 0x07, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0x00, 0x00, 0x00,  0x00, 0x00, 0xE0, 0x00, 0x00,  0x00, 0x00, 0xEE, 0x00, 0x00,  0x00, 0xE0, 0xE3, 0x07, 0x00,  0x00, 0xE7, 0x33, 0x0E, 0x00,  0x00, 0x3E, 0x31, 0x0E, 0x00,  0x70, 0x3E, 0x31, 0x7E, 0x00,  0xE0, 0x3E, 0x31, 0x7E, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0xE0, 0x3E, 0x31, 0xEE, 0x00,  0x00, 0x3E, 0x33, 0x0E, 0x00,  0x00, 0xE7, 0xE1, 0x07, 0x00 },
    };
    for (int k = 0; k < 2; k++) {
        Text_FillRect(kTorchX[k], TORCH_Y, 9, 15, TC_CLEAR);
        Text_Blit(kTorchX[k], TORCH_Y, 10, 15, kFlame[(t / 7 + k * 2) & 3]);
    }
}

// ---- what in the bag is stronger than what is worn (gearlevel.h): a bag cell a frame, the best one's arrow on its slot
static GearCmp sUp[SLOT_COUNT];
static u8 sUpAt;                            // the next bag cell, INV_CAP = done
static u32 sUpStamp;

static void UpReset(void)
{
    memset(sUp, 0, sizeof sUp);
    sUpAt = 0;
    sUpStamp = gInvStamp;
}

static bool UpStep(void)                    // true: an arrow changed
{
    if (sUpStamp != gInvStamp)
        UpReset();
    while (sUpAt < gInv.capacity[ITYPE_EQUIP] && gInv.slot[ITYPE_EQUIP][sUpAt].item == ITEM_EMPTY)
        sUpAt++;
    if (sUpAt >= gInv.capacity[ITYPE_EQUIP])
        return false;
    GearCmp g;
    int k = sUpAt++;
    if (!Gear_CompareBag(k, &g) || g.dir <= 0)
        return false;
    u8 sl = gItems[gInv.slot[ITYPE_EQUIP][k].item].slot;
    if (sl == SLOT_RING1 || sl == SLOT_RING2) {         // (against the weaker ring: an empty finger, else the lower level)
        u16 a = gPlayer.equip[SLOT_RING1], b = gPlayer.equip[SLOT_RING2];
        sl = a == ITEM_NONE ? SLOT_RING1 : b == ITEM_NONE ? SLOT_RING2 :
             Gear_Level(a, &gPlayer.equipEnh[SLOT_RING1]) <= Gear_Level(b, &gPlayer.equipEnh[SLOT_RING2]) ? SLOT_RING1 : SLOT_RING2;
    }
    if (sl >= SLOT_COUNT || (sUp[sl].dir && sUp[sl].big >= g.big))
        return false;
    g.num = false;
    sUp[sl] = g;
    return true;
}

static void DrawTabs(void)
{
    static const char *const name[TAB_COUNT] = { "Equipment", "Cosmetic", "Stats", "Loadout" };
    for (int i = 0; i < TAB_COUNT; i++) {
        bool on = i == sTab;
        Part_Plate(kTabX[i], TAB_Y, kTabW[i], 14, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
        Text_SetFlat(on);
        Text_DrawCentered(kTabX[i] + kTabW[i] / 2, TAB_Y + 1, name[i], on ? PC_INK : PC_FOLD);
        Text_SetFlat(false);
        Focus_Add(kTabX[i], TAB_Y, kTabW[i], 14);
    }
    if (AnyMount()) {
        Part_Plate(RIDE_X, TAB_Y, RIDE_W, 14, sMounts ? PC_BRASS : PC_WOOD, TC_GOLD);
        Text_DrawCentered(RIDE_X + RIDE_W / 2, TAB_Y + 1, Mount_Active() >= 0 ? GLY_MOUNT "Walk" : GLY_MOUNT "Ride", TC_WHITE);   // (the mount glyph)
        Focus_Add(RIDE_X, TAB_Y, RIDE_W, 14);
    }
    Part_Button(UI_BACKP_X + 1, 173, UI_BACKP_W, "Back", true, TC_RED);
    Focus_Add(UI_BACKP_X + 1, 173, UI_BACKP_W, 15);
}

static void DrawCell(int i)
{
    int x, y;
    CellPos(i, &x, &y);
    u16 it = ItemAt(i);
    u8 slot = sLayout[i];
    Text_FillRect(x + 2, y + 2, WELL - 4, WELL - 4, TC_CLEAR);
    Frame(x, y, WELL, WELL, PC_DARK);
    Frame(x + 1, y + 1, WELL - 2, WELL - 2, i == sTip || i == sPick ? TC_GOLD : Edge(it));
    Focus_Add(x, y, WELL, WELL);
    if (it != ITEM_NONE)
        SubGfx_SetCellFit((u8)i, it, x + WELL / 2, y + WELL / 2, WELL - 4);
    else
        SubGfx_SetCellGhost(i, gSlotHintIcon[slot], x + 5, y + 5);
    if (sCosmetic)
        return;
    if (it != ITEM_NONE && gPlayer.equipEnh[slot].fav)   // a favourite: a star in the lower-left corner
        UiSlot_FavMark(x + 2, y + WELL - 8);
    if (sUp[slot].dir > 0)
        UiUpgrade_Sign(x + WELL - 11, y + 2, &sUp[slot]);
}

static void Plaque(int k, long v, bool ap)
{
    static const char *const kStat[4] = { "STR", "DEX", "INT", "LUK" };
    char b[12];
    int x = kPlqX[k], y = kPlqY[k];
    Part_Plate(x, y, PLQ_W, PLQ_H, PC_DARK, ap ? TC_GOLD : PC_BRASS);
    Part_SmallC(x + PLQ_W / 2, y + 3, kStat[k], ap ? TC_GOLD : PC_FOLD);
    snprintf(b, sizeof b, "%ld", v);
    Text_DrawCentered(x + PLQ_W / 2, y + 9, b, TC_WHITE);
    if (ap)
        Focus_Add(x, y, PLQ_W, PLQ_H);
}

static void DrawSummary(void)
{
    char b[40], v[24];
    const StatBlock *st = &gPlayer.stats;
    if (gPlayer.mastery)                                // past the cap
        snprintf(b, sizeof b, "%s  Lv %u  M%u", gClasses[gPlayer.classId].name, gPlayer.level, gPlayer.mastery);
    else
        snprintf(b, sizeof b, "%s  Lv %u", gClasses[gPlayer.classId].name, gPlayer.level);
    bool small = Text_Width(b) > WIN_W - 16;
    Text_SetSmall(small);
    int tw = Text_Width(b) + 14;                        // (beta B19) a name plate: a raised weapon goes behind it
    Part_Plate(128 - tw / 2, WIN_Y + 1, tw, 14, PC_DARK, TC_GOLD);
    Text_DrawCentered(128, WIN_Y + (small ? 5 : 2), b, TC_GOLD);
    Text_SetSmall(false);
    u16 ap = Player_ApFree();
    for (int k = 0; k < 4; k++)
        Plaque(k, (long)st->v[STAT_STR + k], ap);
    s32 mn, mx;
    bool mag = gClasses[gPlayer.classId].magic;         // (beta B27) a caster: the spell range, not the staff's swing
    if (mag)
        Combat_MagicRange(st, &mn, &mx);
    else
        Combat_DamageRange(st, Player_WeaponType(), &mn, &mx);
    Part_Plate(62, 149, 133, 13, PC_DARK, PC_BRASS);    // what he hits for, what he takes
    snprintf(b, sizeof b, "%ld-%ld", (long)mn, (long)mx);
    snprintf(v, sizeof v, "%ld", (long)st->v[STAT_WDEF]);
    Part_Small(66, 153, mag ? "Magic" : "Dmg", PC_FOLD);
    Text_SetSmall(true);
    int l = 66 + Text_Width(mag ? "Magic" : "Dmg") + 3, dw = Text_Width("DEF") + 3;
    Text_SetSmall(false);
    int r = 191 - Text_Width(v), dr = r - dw;
    Text_DrawRight(191, 149, v, TC_WHITE);
    Part_Small(dr, 153, "DEF", PC_FOLD);
    small = Text_Width(b) > dr - 4 - l;                 // (millions: the small font)
    Text_SetSmall(small);
    Text_DrawCentered((l + dr - 4) / 2, small ? 153 : 149, b, TC_WHITE);
    Text_SetSmall(false);
    int lv = 0, worn = 0;                               // the average item level of what is worn (as WoW's sheet)
    for (int s = 0; s < SLOT_COUNT; s++)
        if (gPlayer.equip[s] != ITEM_NONE && gItems[gPlayer.equip[s]].ilvl)
            lv += Gear_Level(gPlayer.equip[s], &gPlayer.equipEnh[s]), worn++;
    Part_Plate(201, 142, 53, 28, PC_DARK, TC_GOLD);
    Part_SmallC(227, 145, "Item level", PC_FOLD);
    snprintf(b, sizeof b, "%d", worn ? (lv + worn / 2) / worn : 0);
    Part_Big(228, 146, b, TC_GOLD);
    Part_Plate(AP_X, AP_Y, AP_W, 15, PC_WOOD, ap ? TC_GOLD : gManualAp ? PC_BRASS : TC_GREEN);
    snprintf(b, sizeof b, "AP %u", ap);
    Part_Small(AP_X + 5, AP_Y + 5, b, ap ? TC_GOLD : PC_FOLD);
    if (gManualAp)
        Part_SmallR(AP_X + AP_W - 3, AP_Y + 5, "Manual", TC_WHITE);
    else
        Text_DrawRight(AP_X + AP_W - 3, AP_Y + 1, "Auto", TC_WHITE);
    Focus_Add(AP_X, AP_Y, AP_W, 15);
    SubGfx_Portrait(PREVIEW_X, PREVIEW_Y, sPortraitDirty, true);
    sPortraitDirty = false;
}

// MapleStory-style item tooltip: name, divider, requirements (red if unmet), category, stats, then the
// Unequip button. Below the name the small font: set bonuses fit without cutting tiers. Measured first (sDry: only y advances), then drawn in a card that fits it.
static bool sDry;
static void TL(int x, int y, const char *t, u8 c) { if (!sDry) Text_Draw(x, y, t, c); }

static int TooltipBody(int i, int x, int y)
{
    u16 id = ItemAt(i);
    const ItemData *it = &gItems[id];
    char b[64];
    const ItemEnh *enh = sCosmetic ? NULL : &gPlayer.equipEnh[sLayout[i]];
    Enh_Name(b, sizeof b, id, enh);
    {                                           // a crafted skill prefix can make it long: small type,
        bool small = Text_Width(b) > TIP_W - 10;  // two lines if need be (beta 16c B6: the item's noun was cut)
        Text_SetSmall(small);
        bool two = small && Text_Width(b) > TIP_W - 10;
        if (!sDry && two)
            Text_DrawWrappedN(TIP_X + 5, y, TIP_W - 10, b, Text_RarityColor(it->rarity), 2);
        else if (!sDry)
            Text_DrawCentered(TIP_X + TIP_W / 2, y, b, Text_RarityColor(it->rarity));
        Text_SetSmall(false);
        y += two ? 2 * TEXT_SMALL_LINE_H + 1 : TEXT_LINE_H;
    }
    if (Text_RarityName(it->rarity)) {          // the rarity in words, not colour alone
        if (!sDry)
            Text_DrawCentered(TIP_X + TIP_W / 2, y, Text_RarityName(it->rarity), Text_RarityColor(it->rarity));
        y += TEXT_LINE_H;
    }
    y += 2;
    if (!sDry)
        Text_FillRect(TIP_X + 5, y - 2, TIP_W - 10, 1, PC_FOLD);
    Text_SetSmall(true);                          // the details in the small font, as on Skills
    static const char *const req[4] = { "STR", "DEX", "INT", "LUK" };
    if (sCosmetic && Wardrobe_IsLook(id)) {     // a look from the Wardrobe: no stats, nothing in the bag
        snprintf(b, sizeof b, "Look: %s", gSlotInfo[it->slot].name);
        TL(x, y, b, TC_MUTED); y += TEXT_SMALL_LINE_H;
        if (it->set < SET_COUNT) {
            TL(x, y, gSets[it->set].name, TC_GOLD);
            y += TEXT_SMALL_LINE_H;
        }
        Text_SetSmall(false);
        return y + 2 + 14 + 4;
    }
    if (it->type == ITYPE_EQUIP) {             // requirements on one line: "Lv 30  STR 80  DEX 40" (red if unmet)
        int rx = x;
        if (it->reqLevel) {
            snprintf(b, sizeof b, "Lv %u", it->reqLevel);
            TL(rx, y, b, gPlayer.level >= it->reqLevel ? TC_WHITE : TC_RED);
            rx += Text_Width(b) + 8;
        }
        for (int s = 0; s < 4; s++)
            if (it->reqStat[s]) {
                u16 need = Player_ReqStat(id, s);    // after the Mob class's req cuts
                snprintf(b, sizeof b, "%s %u", req[s], need);
                TL(rx, y, b, gPlayer.stats.v[STAT_STR + s] >= need ? TC_WHITE : TC_RED);
                rx += Text_Width(b) + 8;
            }
        if (rx > x)
            y += TEXT_SMALL_LINE_H;
    }
    if (it->ilvl)                                 // (R4) "Coat iLvl 54"
        snprintf(b, sizeof b, "%s   Item level %u", UiCard_GearKind(it), sCosmetic ? it->ilvl : (unsigned)Gear_Level(id, enh));
    else
        snprintf(b, sizeof b, "%s%s", it->type == ITYPE_CASH ? "Cash " : "", UiCard_GearKind(it));
    TL(x, y, b, TC_MUTED); y += TEXT_SMALL_LINE_H;
    if (it->type == ITYPE_EQUIP) {             // who can wear it
        y = UiCard_ClassRow(x, y, TIP_W - 12, id, !sDry);
        y = UiCard_SetLines(x, y, TIP_W - 12, id, !sDry);
        if (it->reqRepTown) {                  // the standing it needs, as in the Bag (ui_slots.c);
            char rb[56];                       // worn without it, its stats are off
            bool ok = Player_ItemRepOk(id);
            if (!sDry)
                Text_DrawFit(x, y, TIP_W - 12, UiCard_RepReq(id, rb, sizeof rb), ok ? TC_WHITE : TC_RED);
            y += TEXT_SMALL_LINE_H;
            if (!ok && (gPlayer.equip[Player_SlotFor(id)] == id || (it->slot == SLOT_RING1 &&   // (either ring)
                        (gPlayer.equip[SLOT_RING1] == id || gPlayer.equip[SLOT_RING2] == id)))) {
                TL(x, y, "Inactive: no stats while worn", TC_RED);
                y += TEXT_SMALL_LINE_H;
            }
        }
    }
    if (Enh_QualityName(enh)) {                                   // crafted bonus stats
        snprintf(b, sizeof b, "%s", Enh_QualityName(enh));
        TL(x, y, b, Enh_QualityColor(enh)); y += TEXT_SMALL_LINE_H;
    }
    static u8 st[ENH_MAX_LINES], up[ENH_MAX_LINES];
    static s32 val[ENH_MAX_LINES];
    int n = Enh_ItemStats(id, enh, st, val, up, ENH_MAX_LINES);
    int col = 0, fx = x;
    const bool flow = n > 8;                        // a boss outfit's 9-12 stats: as many to a line as fit
    for (int m = 0; m < n; m++) {                   // two columns; one too long for its column has the row to itself
        snprintf(b, sizeof b, "%s +%ld%s", gStatLabel[st[m]], (long)val[m], Stat_IsPct(st[m]) ? "%" : "");
        // MapleStory: scrolled stats in blue; crafted bonuses in green
        int tt = up[m] ? Enh_StatTier(enh, st[m]) : 0, half = (TIP_W - 12) / 2;
        if (flow) {
            int tw = Text_Width(b) + (tt ? Text_Width(UiTier_Tag(tt)) + 3 : 0);
            if (fx > x && fx + tw > x + TIP_W - 12) {
                fx = x;
                y += TEXT_SMALL_LINE_H;
            }
            if (!sDry) {
                int ex = Text_Draw(fx, y, b, up[m] & 1 ? TC_BLUE : up[m] ? TC_GREEN : TC_WHITE);
                if (tt)
                    Text_Draw(ex + 3, y, UiTier_Tag(tt), UiTier_Col(tt));
            }
            fx += tw + 6;
            if (m == n - 1)
                y += TEXT_SMALL_LINE_H;
            continue;
        }
        bool wide = Text_Width(b) + (tt ? Text_Width(UiTier_Tag(tt)) + 3 : 0) > half - 2;
        if (wide && col) {
            col = 0;
            y += TEXT_SMALL_LINE_H;
        }
        int cx = x + col * half, cw = (wide ? 2 * half : half) - 2;
        if (!sDry) {                                // (R8) a bonus line's tier at the column's right
            Text_DrawFit(cx, y, cw - (tt ? Text_Width(UiTier_Tag(tt)) + 3 : 0), b,
                         up[m] & 1 ? TC_BLUE : up[m] ? TC_GREEN : TC_WHITE);
            if (tt) {                               // (right after the stat, so it can't read as the next column's)
                int tw = Text_Width(UiTier_Tag(tt)), bw = Text_Width(b);
                Text_Draw(cx + (bw < cw - tw - 3 ? bw : cw - tw - 3) + 3, y, UiTier_Tag(tt), UiTier_Col(tt));
            }
        }
        col = wide ? 0 : col ^ 1;
        if (!col || m == n - 1)
            y += TEXT_SMALL_LINE_H;
    }
    for (int m = 0; m < n && gUiSetTierCap; m++)      // what Cooldown Cut / Buff Time adds to damage
        if (Player_GearStatNote(st[m], val[m], b, sizeof b)) {   // (the tightest card has no room for it)
            TL(x, y, b, TC_MUTED);
            y += TEXT_SMALL_LINE_H;
        }
    y = UiCard_SkillBonus(x, y, TIP_W - 12, id, enh, !sDry);   // "+2 Rend"
    if (it->type == ITYPE_EQUIP && it->upgrades) {
        snprintf(b, sizeof b, "Slots %d/%u", Enh_SlotsLeft(id, enh), it->upgrades);
        TL(x, y, b, TC_MUTED); y += TEXT_SMALL_LINE_H;
    }
    if (it->type == ITYPE_CASH) {
        TL(x, y, "Cosmetic: no stats", TC_MUTED); y += TEXT_SMALL_LINE_H;
    }
    Text_SetSmall(false);
    return y + 2 + 14 + 4;                        // the Unequip button row
}

// The icons lie under the text layer, so a card hides them by itself; only the empty slots' shapes lie over it.
static void HideGhosts(int x, int y, int w, int h)
{
    for (int i = 0; i < NSLOT; i++) {
        int cx, cy;
        CellPos(i, &cx, &cy);
        if (ItemAt(i) == ITEM_NONE && cx + WELL > x && cx < x + w && cy + WELL > y && cy < y + h)
            SubGfx_HideCell((u8)i);
    }
}

static void Square(int x, int y, u8 edge)                // an 18 px square on paper for a small icon
{
    Text_FillRect(x, y, S, S, edge);
    Text_FillRect(x + 1, y + 1, S - 2, S - 2, PC_DARK);
    Part_Dith(x + 1, y + 8, S - 2, 9, PC_WOOD, 1);
}

static void DrawTooltip(int i)
{
    sDry = true;
    sTipH = TooltipBody(i, 0, 0) + 3;
    for (int cap = 2; sTipH > WIN_H - 2 && cap >= 0; cap--) {
        gUiSetTierCap = cap;                      // too tall for the window: fewer set-bonus lines
        sTipH = TooltipBody(i, 0, 0) + 3;
    }
    sDry = false;
    if (sTipH > WIN_H - 2) sTipH = WIN_H - 2;
    int sx, sy;                                   // a card beside the slot, inside the hero's window (over him)
    CellPos(i, &sx, &sy);
    UiCard_Place(sx, sy, WELL, TIP_W, TIP_H, WIN_Y + 1, &sTipX, &sTipY);
    if (sTipX < WIN_X + 1) sTipX = WIN_X + 1;
    if (sTipX > WIN_X + WIN_W - 1 - TIP_W) sTipX = WIN_X + WIN_W - 1 - TIP_W;
    if (sTipY + TIP_H > WIN_Y + WIN_H - 1) sTipY = WIN_Y + WIN_H - 1 - TIP_H;
    Part_Paper(TIP_X, TIP_Y, TIP_W, TIP_H);
    HideGhosts(TIP_X, TIP_Y, TIP_W, TIP_H);
    Focus_Begin();
    Text_SetPaper(true);
    TooltipBody(i, TIP_X + 6, TIP_Y + 3);
    Text_SetPaper(false);
    Part_Button(TIP_X + 4, FOOT_Y, UNEQ_W, sCosmetic && Wardrobe_IsLook(ItemAt(i)) ? "Take off" : "Unequip", true, 0);
    bool any = AnyPick(i);                        // another piece for this slot in the bag
    Part_Button(CHANGE_X, FOOT_Y, UNEQ_W, "Change", any, 0);
    Focus_Add(TIP_X + 4, FOOT_Y, UNEQ_W, 15);
    Focus_Add(CHANGE_X, FOOT_Y, UNEQ_W, 15);
    if (!sCosmetic) {                             // the favourite star
        UiSlot_FavChip(FAV_X, FOOT_Y + 1, gPlayer.equipEnh[sLayout[i]].fav);
        Focus_Add(FAV_X, FOOT_Y + 1, 13, 13);
    }
    gUiSetTierCap = 99;
}

// ------------------------------------------------------------------ life tools (docs/LIFE_TOOLS.md)
// One square under the left columns opens a 5 x 3 grid (4 x 3 until Lockpicking, the 13th) in the hero's
// window, one square per life skill (Life page order): the equipped tool, or the skill's icon dimmed. A skill's square lists that skill's tools in the bag: tap a
// row to equip it (again: take it off), tap its icon for the equipment card.
#define LT_X      C2
#define LT_Y      R(3)
#define LT_CELL   (PICK_CELL + PICK_ROWS)                 // 22
#define LTC_X     (WIN_X + 2)
#define LTC_Y     (WIN_Y + 1)
#define LTC_W     (WIN_W - 4)
#define LTC_H     (WIN_H - 2)
#define LTG_P     26                                      // the grid's pitch (across)
#define LTG_PY    32                                      // ... (down)
#define LTG_COLS  5
#define LTG_X     (WIN_X + (WIN_W - (LTG_COLS - 1) * LTG_P - S) / 2)
#define LTG_Y     (WIN_Y + 24)
#define LTR_Y     (WIN_Y + 20)                            // a skill's tool rows
#define LTR_H     22
static void Redraw(void);
static int sTick;                                         // frames since the page opened (flames, breath)
// (Performance the 15th) every cell is taken: the last square borrows the toggle's own (LT_CELL), whose
// square shows just its gold edge while the grid is open (DrawLtSlot)
static const u8 kLtCell[] = { 17, 18, 19, 20, 21, 23, 24, 25, 26, 27, 28, 29, 30, 31, LT_CELL };
_Static_assert(LIFE_COUNT <= sizeof kLtCell && LIFE_COUNT <= 3 * LTG_COLS, "a grid square and a cell per life skill");
static bool sLtOpen;
static s8 sLtSkill = -1;                                  // -1: the grid; else that skill's tools
static u8 sLtN;
static u16 sLtItem[PICK_ROWS];

static void LtPos(int s, int *x, int *y) { *x = LTG_X + (s % LTG_COLS) * LTG_P; *y = LTG_Y + (s / LTG_COLS) * LTG_PY; }

static void LtHideCells(void)
{
    SubGfx_HideCell(LT_CELL);
    for (int s = 0; s < LIFE_COUNT; s++)
        SubGfx_HideCell(kLtCell[s]);
}

static void LtFind(int sk)
{
    sLtN = 0;
    if (Life_ToolOn(sk))                                // the one worn: out of the bag now, listed first
        sLtItem[sLtN++] = Life_ToolOn(sk);
    for (int k = 0; k < gInv.capacity[ITYPE_EQUIP] && k < INV_CAP && sLtN < PICK_ROWS; k++) {
        u16 it = gInv.slot[ITYPE_EQUIP][k].item;
        if (it == ITEM_EMPTY || Life_ToolSkill(it) != sk)
            continue;
        bool dup = false;
        for (int j = 0; j < sLtN; j++)
            dup |= sLtItem[j] == it;
        if (!dup)
            sLtItem[sLtN++] = it;
    }
}

static void DrawLtSlot(void)
{
    u16 it = ITEM_NONE;
    for (int s = 0; s < LIFE_COUNT && it == ITEM_NONE; s++)
        if (Life_ToolOn(s))
            it = Life_ToolOn(s);
    Text_FillRect(LT_X + 2, LT_Y + 2, WELL - 4, WELL - 4, TC_CLEAR);
    Frame(LT_X, LT_Y, WELL, WELL, PC_DARK);
    Frame(LT_X + 1, LT_Y + 1, WELL - 2, WELL - 2, sLtOpen ? TC_GOLD : Edge(it));
    Focus_Add(LT_X, LT_Y, WELL, WELL);
    if (sLtOpen && LIFE_COUNT > 14)
        return;                                   // (its cell is the grid's 15th square now)
    if (it != ITEM_NONE)
        SubGfx_SetCellFit(LT_CELL, it, LT_X + WELL / 2, LT_Y + WELL / 2, WELL - 4);
    else
        SubGfx_SetCellGhost(LT_CELL, gItems[gLifeSkills[LIFE_MINING].icon].icon, LT_X + 5, LT_Y + 5);
}

static void DrawLt(void)
{
    SubGfx_Portrait(PREVIEW_X, PREVIEW_Y, false, false);
    Part_Paper(LTC_X, LTC_Y, LTC_W, LTC_H);
    HideGhosts(LTC_X, LTC_Y, LTC_W, LTC_H);
    Focus_Begin();
    int cx = WIN_X + WIN_W / 2;
    if (sLtSkill < 0) {
        Text_SetPaper(true);
        Text_DrawCentered(cx, LTC_Y + 3, "Life tools", TC_GOLD);
        Text_SetPaper(false);
        for (int s = 0; s < LIFE_COUNT; s++) {
            int x, y;
            LtPos(s, &x, &y);
            u16 on = Life_ToolOn(s);
            Square(x, y, on ? Edge(on) : PC_BRASS);
            Focus_Add(x, y, S, S);
            if (on || gLifeSkills[s].icon != ITEM_NONE)
                { if (on) SubGfx_SetCell(kLtCell[s], on, x + 1, y + 1, false);
                  else SubGfx_SetCellGhost(kLtCell[s], gItems[gLifeSkills[s].icon].icon, x + 1, y + 1); }
        }
        return;
    }
    Text_SetPaper(true);
    Text_DrawCentered(cx, LTC_Y + 3, gLifeSkills[sLtSkill].name, TC_GOLD);
    LtFind(sLtSkill);
    if (!sLtN)
        Text_DrawCentered(cx, LTR_Y + 6, "No tools", TC_MUTED);
    u16 cur = Life_ToolOn(sLtSkill);
    for (int r = 0; r < sLtN; r++) {
        int y = LTR_Y + r * LTR_H;
        bool on = sLtItem[r] == cur;
        Part_Plate(LTC_X + 4, y, LTC_W - 8, LTR_H - 2, PC_PAPER, on ? TC_GREEN : PC_FOLD);
        Focus_Add(LTC_X + 30, y, LTC_W - 34, LTR_H - 2);
        SubGfx_SetCell(PICK_CELL + r, sLtItem[r], LTC_X + 7, y + 2, false);
        Text_Draw(LTC_X + 7 + S + 2, y + 4, gItems[sLtItem[r]].name, on ? TC_GREEN : TC_WHITE);
    }
    Text_SetPaper(false);
}

// a tap while the grid is up: true when it was the grid's
static bool LtTap(const UiTouch *t)
{
    if (!sLtOpen) {
        if (sTip < 0 && sPick < 0 && Ui_In(t->x, t->y, LT_X - 1, LT_Y - 1, WELL + 2, WELL + 2)) {
            sLtOpen = true;
            sLtSkill = -1;
            Redraw();
            return true;
        }
        return false;
    }
    if (!Ui_In(t->x, t->y, LTC_X, LTC_Y, LTC_W, LTC_H)) {
        sLtOpen = false;
        sLtSkill = -1;
        Redraw();
        return true;
    }
    if (sLtSkill < 0) {
        for (int s = 0; s < LIFE_COUNT; s++) {
            int x, y;
            LtPos(s, &x, &y);
            if (Ui_In(t->x, t->y, x - 4, y - 6, S + 8, S + 12)) {
                sLtSkill = (s8)s;
                Redraw();
                return true;
            }
        }
        return true;
    }
    for (int r = 0; r < sLtN; r++) {
        int y = LTR_Y + r * LTR_H;
        if (!Ui_In(t->x, t->y, LTC_X + 4, y, LTC_W - 8, LTR_H - 2))
            continue;
        if (t->x < LTC_X + 7 + S + 2) {                  // the icon: its equipment card
            UiTip_Show(sLtItem[r], LTC_X + 7, y + 2, S, WIN_Y, -1, 0);
            return true;
        }
        if (Life_ToolUse(sLtItem[r]))
            Save_RequestSoon();
        Redraw();
        return true;
    }
    return true;
}

static void Redraw(void)
{
    const char *bd = sTab == TAB_STATS || sTab == TAB_LOADOUT ? "hero_wood" : "hero_hall";
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    Focus_Begin();
    for (int r = 0; r < PICK_ROWS; r++)
        SubGfx_HideCell(PICK_CELL + r);
    LtHideCells();
    if (sBd != bd) {
        for (int i = 0; i < NSLOT; i++)
            SubGfx_HideCell((u8)i);
        SubGfx_Portrait(0, 0, false, false);
        if (bd[5] == 'w')
            SubGfx_PortraitDrop();
        Part_Swap();                              // the old tab's things go before the wall changes
        if (Ui_Backdrop(bd)) {
            sBd = bd;
            if (bd[5] == 'h')
                Banner();
        }
        Text_SetPostLook();
    }
    DrawTabs();
    if (sTab == TAB_STATS || sTab == TAB_LOADOUT) {
        SubGfx_Portrait(PREVIEW_X, PREVIEW_Y, false, false);
        for (int i = 0; i < NSLOT; i++)
            SubGfx_HideCell(i);
        if (sTab == TAB_STATS)
            DrawStats();
        else
            DrawLoadouts();
        if (sMounts)
            DrawMounts();
        Focus_Draw();
        return;
    }
    Torches(sTick);
    DrawSummary();                                // the hero stays: the card draws over him
    for (int i = 0; i < NSLOT; i++)
        DrawCell(i);
    if (!sCosmetic)
        DrawLtSlot();
    if (sMounts)
        DrawMounts();
    else if (sLtOpen && !sCosmetic)
        DrawLt();
    else if (sTip >= 0)
        DrawTooltip(sTip);
    else if (sPick >= 0)
        DrawPicker(sPick);
    Focus_Draw();
}

// ------------------------------------------------------------------ picker: an empty slot's, or a worn piece's Change

static u8 BagTab(void) { return sCosmetic ? ITYPE_CASH : ITYPE_EQUIP; }

static bool Fits(u16 item, u8 slot)
{
    u8 is = gItems[item].slot;
    if (slot == SLOT_RING1 || slot == SLOT_RING2)
        return is == SLOT_RING1 || is == SLOT_RING2;
    return is == slot;
}

static bool AnyPick(int i)
{
    for (int k = 0; k < gInv.capacity[BagTab()]; k++) {
        u16 it = gInv.slot[BagTab()][k].item;
        if (it != ITEM_EMPTY && Fits(it, sLayout[i]))
            return true;
    }
    return false;
}

// the stat a piece is chosen by: a weapon's attack (a caster's M.ATT), armour's DEF, else its first. -1 = it has none
static int MainStat(u16 item, const u8 *st, int n)
{
    const ItemData *it = &gItems[item];
    u8 want = it->slot != SLOT_WEAPON ? STAT_WDEF : gClasses[gPlayer.classId].magic ? STAT_MATK : STAT_WATK;
    for (int k = 0; k < n; k++)
        if (st[k] == want)
            return k;
    return n ? 0 : -1;
}

static s32 PickRank(int k)                       // what can be worn first, then by the main stat
{
    u16 it = gInv.slot[BagTab()][k].item;
    u8 st[ENH_MAX_LINES], up[ENH_MAX_LINES];
    s32 val[ENH_MAX_LINES];
    int n = Enh_ItemStats(it, Inv_Enh(BagTab(), k), st, val, up, ENH_MAX_LINES), m = MainStat(it, st, n);
    return (m >= 0 ? val[m] : 0) + (Player_CanEquip(it) ? 100000 : 0);
}

static void FindPicks(int i)
{
    static s32 rank[INV_CAP];
    sPickN = 0;
    for (int k = 0; k < gInv.capacity[BagTab()] && k < INV_CAP; k++) {
        u16 it = gInv.slot[BagTab()][k].item;
        if (it == ITEM_EMPTY || !Fits(it, sLayout[i]))
            continue;
        s32 r = PickRank(k);
        int p = sPickN++;
        for (; p > 0 && rank[p - 1] < r; p--) {
            rank[p] = rank[p - 1];
            sPickIdx[p] = sPickIdx[p - 1];
        }
        rank[p] = r;
        sPickIdx[p] = (u8)k;
    }
    for (int p = 0; p < sPickN; p++)
        sPickItem[p] = gInv.slot[BagTab()][sPickIdx[p]].item;
    sPickStamp = gInvStamp;
    sList.count = sPickN;
    sList.rows = sPickN < PICK_ROWS ? sPickN : PICK_ROWS;
    UiScroll_Clamp(&sList);
}

// "64 ATT (+12)  +5 DEF  -2 STR": the main stat with its change, then what else changes, as far as it fits
static void DrawPickStats(u16 item, const ItemEnh *enh, int i, int x, int y, int w)
{
    u8 st[ENH_MAX_LINES], up[ENH_MAX_LINES], wst[ENH_MAX_LINES], wup[ENH_MAX_LINES];
    s32 val[ENH_MAX_LINES], wval[ENH_MAX_LINES];
    u16 worn = ItemAt(i);
    int n = Enh_ItemStats(item, enh, st, val, up, ENH_MAX_LINES);
    int wn = worn != ITEM_NONE ? Enh_ItemStats(worn, &gPlayer.equipEnh[sLayout[i]], wst, wval, wup, ENH_MAX_LINES) : 0;
    int m = MainStat(item, st, n), rx = x + w;
    char b[24];
    for (int k = -1; k < n + wn; k++) {
        int j = k < 0 ? m : k;
        if (j < 0 || (k >= 0 && k == m))
            continue;
        u8 s = j < n ? st[j] : wst[j - n];
        s32 d = j < n ? val[j] : 0;
        for (int q = 0; j >= n && q < n; q++)       // (the worn piece's: only what this one lacks)
            if (st[q] == s)
                d = 0x7FFFFFFF;
        if (d == 0x7FFFFFFF)
            continue;
        for (int q = 0; q < wn; q++)
            if (wst[q] == s)
                d -= wval[q];
        const char *pct = Stat_IsPct(s) ? "%" : "";
        if (k < 0) {
            snprintf(b, sizeof b, "%ld%s %s", (long)val[m], pct, gStatLabel[s]);
            x = Text_Draw(x, y, b, TC_WHITE) + 3;
            if (d && wn) {
                snprintf(b, sizeof b, "(%+ld)", (long)d);
                x = Text_Draw(x, y, b, d > 0 ? TC_GREEN : TC_RED);
            }
            x += 4;
            continue;
        }
        if (!d)
            continue;
        snprintf(b, sizeof b, "%+ld%s %s", (long)d, pct, gStatLabel[s]);
        if (x + Text_Width(b) > rx)
            continue;
        x = Text_Draw(x, y, b, d > 0 ? TC_GREEN : TC_RED) + 6;
    }
}

static void PlaceCard(int sx, int sy, int cell, int h)     // a card in the hero's window, beside the slot
{
    sPickH = h;
    UiCard_Place(sx, sy, cell, TIP_W, h, WIN_Y + 1, &sPickX, &sPickY);
    if (sPickX < WIN_X + 1) sPickX = WIN_X + 1;
    if (sPickX > WIN_X + WIN_W - 1 - TIP_W) sPickX = WIN_X + WIN_W - 1 - TIP_W;
    if (sPickY + h > WIN_Y + WIN_H - 1) sPickY = WIN_Y + WIN_H - 1 - h;
    sList.x = (s16)(sPickX + 4);
    sList.y = (s16)(sPickY + PICK_TOP);
    sList.w = TIP_W - 6;
}

static void CardFrame(const char *title)
{
    Part_Paper(sPickX, sPickY, TIP_W, sPickH);
    HideGhosts(sPickX, sPickY, TIP_W, sPickH);
    Focus_Begin();
    Text_SetPaper(true);
    Text_DrawCentered(sPickX + TIP_W / 2, sPickY + 2, title, TC_GOLD);
    Text_FillRect(sPickX + 4, sPickY + PICK_TOP - 3, TIP_W - 8, 1, PC_FOLD);
}

static int RowW(void) { return UiScroll_Needed(&sList) ? UiScroll_RowW(&sList) : TIP_W - 8; }

static void DrawPicker(int i)
{
    int sx, sy;
    CellPos(i, &sx, &sy);
    PlaceCard(sx, sy, WELL, PICK_TOP + (sPickN ? sList.rows * PICK_ROW : TEXT_LINE_H) + 3);
    char b[64];
    snprintf(b, sizeof b, "%s: from your bag", gSlotInfo[sLayout[i]].name);
    CardFrame(b);
    if (!sPickN)
        Text_DrawCentered(sPickX + TIP_W / 2, sPickY + PICK_TOP, "Nothing that fits", TC_MUTED);
    bool small = false;                             // one font for the whole list: the small one if a name needs it
    for (int k = 0; k < sPickN && !small; k++) {
        Enh_Name(b, sizeof b, sPickItem[k], Inv_Enh(BagTab(), sPickIdx[k]));
        small = Text_Width(b) > RowW() - S - 4 - (sCosmetic ? 0 : 68);
    }
    for (int r = 0; r < PICK_ROWS; r++) {
        int k = sList.top + r;
        if (r >= sList.rows || k >= sPickN) {
            SubGfx_HideCell(PICK_CELL + r);
            continue;
        }
        u16 it = sPickItem[k];
        const ItemEnh *enh = Inv_Enh(BagTab(), sPickIdx[k]);
        bool ok = Player_CanEquip(it);
        int x = sList.x, y = UiScroll_RowY(&sList, r), tx = x + S + 4, tw = RowW() - S - 4;
        Square(x, y, ok ? Edge(it) : TC_RED);
        Focus_Add(x, y, RowW(), PICK_ROW - 1);
        SubGfx_SetCell(PICK_CELL + r, it, x + 1, y + 1, false);
        int nw = tw;
        if (gItems[it].ilvl && !sCosmetic) {          // (R4) the item level against the worn piece's
            char il[16];
            GearCmp gc;                             // the piece's own level, and the sign for this hero
            bool sg = Gear_Compare(it, enh, &gc) && gc.dir;
            snprintf(il, sizeof il, "iLvl %d", Gear_Level(it, enh));
            Text_SetSmall(true);
            int iw = Text_Width(il), sw = sg ? UiUpgrade_SignW(&gc) + 3 : 0;
            Text_DrawRight(tx + tw - sw, y + 2, il, TC_MUTED);
            if (sg)
                UiUpgrade_Sign(tx + tw - sw + 3, y + 2, &gc);
            nw = tw - iw - sw - 4;
        }
        Enh_Name(b, sizeof b, it, enh);
        Text_SetSmall(small);
        Text_DrawEllipsis(tx, y + (small ? 2 : 0), nw, b, ok ? Text_RarityColor(gItems[it].rarity) : TC_RED);
        Text_SetSmall(true);
        if (!ok) {
            UiCard_WhyNot(it, b, sizeof b);
            Text_Draw(tx, y + 12, b, TC_RED);
        } else if (gItems[it].type == ITYPE_EQUIP) {
            DrawPickStats(it, enh, i, tx, y + 12, tw);
        } else if (Text_RarityName(gItems[it].rarity)) {
            Text_Draw(tx, y + 12, Text_RarityName(gItems[it].rarity), TC_MUTED);
        }
        Text_SetSmall(false);
    }
    Text_SetPaper(false);
    if (UiScroll_Needed(&sList))
        UiScroll_DrawBar(&sList);
}

static void Wear(int k)                          // row k of the picker -> the hero, into the picked slot
{
    u8 tab = BagTab(), idx = sPickIdx[k], slot = sLayout[sPick];
    ItemStack *st = &gInv.slot[tab][idx];
    u16 it = st->item;
    if (it != sPickItem[k] || it == ITEM_EMPTY)
        return;
    char b[88];
    if (!Player_CanEquip(it)) {
        Ui_Toast(UiCard_WhyNot(it, b, sizeof b), TC_RED);
        return;
    }
    ItemEnh *cell = Inv_Enh(tab, idx);
    ItemEnh mine = cell ? *cell : (ItemEnh){0}, prevEnh = sCosmetic ? (ItemEnh){0} : gPlayer.equipEnh[slot];
    // into the slot that was tapped (a second ring goes where it was asked for), in one step: HP isn't cut to a maximum
    // with neither piece on. A look in the way stays in the Wardrobe.
    u16 prev = Set()[slot];
    if (sCosmetic && Wardrobe_IsLook(prev))
        prev = ITEM_NONE;
    Player_RestoreWorn(slot, it, &mine, sCosmetic);
    Player_RecalcStats();
    *st = prev != ITEM_NONE ? (ItemStack){ prev, 1 } : (ItemStack){ ITEM_EMPTY, 0 };   // a swap never loses it
    if (cell)
        *cell = prev != ITEM_NONE ? prevEnh : (ItemEnh){0};
    gInvStamp++;
    snprintf(b, sizeof b, "%s %s", sCosmetic ? "Wearing" : "Equipped", gItems[it].name);
    Ui_Toast(b, TC_GREEN);
    Save_RequestSoon();
    sPick = sTip = -1;
    sPortraitDirty = true;
    Redraw();
}

// ------------------------------------------------------------------ mounts

static int OwnedMounts(void)                     // fills sPickIdx with gMounts indices
{
    int n = 0;
    for (int m = 0; m < MOUNT_COUNT; m++)
        if (Mount_Owned(m))
            sPickIdx[n++] = (u8)m;
    return n;
}

static bool AnyMount(void)
{
    for (int m = 0; m < MOUNT_COUNT; m++)
        if (Mount_Owned(m))
            return true;
    return false;
}

static void DrawMounts(void)
{
    PlaceCard(RIDE_X, TAB_Y, RIDE_W, PICK_TOP + sList.rows * PICK_ROW + 3);
    CardFrame("Ride");
    for (int r = 0; r < sList.rows && sList.top + r < sPickN; r++) {
        const MountDef *md = &gMounts[sPickIdx[sList.top + r]];
        int x = sList.x + 3, y = UiScroll_RowY(&sList, r);
        char b[48];
        Text_DrawEllipsis(x, y, RowW() - 6, md->name, TC_WHITE);
        snprintf(b, sizeof b, "+%u%% speed  Guard %u%%  HP %u%%", md->speed, md->guard, md->hpPct);
        Text_SetSmall(true);
        Text_Draw(x, y + 12, b, TC_MUTED);
        Text_SetSmall(false);
        Focus_Add(sList.x, y, RowW(), PICK_ROW - 1);
    }
    Text_SetPaper(false);
    if (UiScroll_Needed(&sList))
        UiScroll_DrawBar(&sList);
}

static void RideTap(void)
{
    sTip = sPick = -1;
    if (Mount_Active() >= 0) {                   // get off
        sMounts = false;
        Mount_Ride(-1);
    } else if (sMounts) {
        sMounts = false;
    } else if ((sPickN = (u8)OwnedMounts()) == 1) {
        Mount_Ride(sPickIdx[0]);
    } else {
        sMounts = true;
        sList.count = sPickN;
        sList.rows = sPickN < PICK_ROWS ? sPickN : PICK_ROWS;
        sList.top = sList.sel = 0;
        sList.mode = 0;
        sHeld = false;
    }
    Redraw();
}

// ------------------------------------------------------------------ stats

#define ST_Y     63
#define ST_ROW   11
#define ST_ROWS  9
#define ST_COLW  110
static UiScroll sStatList = { .x = 4, .y = ST_Y, .w = 250, .rowH = ST_ROW, .rows = ST_ROWS, .bg = PC_DARK };
static StatBlock sStatShown;
static s32 sHpShown, sMpShown;
static u32 sPlayShown;
static s32 sDpsShown;
static u32 sDebuffShown;

// the debuffs running, first: two rows each
static int DebuffRows(bool draw)                // cells used (four a debuff)
{
    int n = 0;
    for (int k = 0; k < DEBUFF_COUNT; k++) {
        if (!Debuff_On(k))
            continue;
        int r = n / 2 - sStatList.top;
        n += 4;
        if (!draw)
            continue;
        char b[80];
        if (r >= 0 && r < ST_ROWS) {
            int y = UiScroll_RowY(&sStatList, r), x = 28, s = Debuff_Secs(k);
            if (r + 1 < ST_ROWS)
                Debuff_DrawIcon(k, 9, y + 3);
            x = Text_Draw(x, y, Debuff_Name(k), TC_RED) + 6;
            if (s)
                snprintf(b, sizeof b, "%ds", s);
            else
                snprintf(b, sizeof b, "stays");
            Text_DrawRight(128 + ST_COLW, y, b, TC_MUTED);
            int room = 128 + ST_COLW - Text_Width(b) - 6 - x;
            const char *by = Debuff_Cause(k);
            if (by) {
                snprintf(b, sizeof b, "from %s", by);
                Text_DrawEllipsis(x, y, room, b, TC_GOLD);
            }
        }
        if (r + 1 >= 0 && r + 1 < ST_ROWS) {
            Debuff_Effect(k, true, b, sizeof b);
            Text_DrawFit(28, UiScroll_RowY(&sStatList, r + 1), 128 + ST_COLW - 28, b, TC_WHITE);
        }
    }
    return n;
}

// what each god lends in the final battle, a row each
static int GodRows(bool draw, int n)            // cells used, from cell n on
{
    int from = n;
    char b[40];
    for (u8 g = 0; g < GOD_COUNT; g++) {
        u8 t = Favor_Tier(g);
        if (!t || !Boon_Text(g, t - 1, b, sizeof b))
            continue;
        if (n == from) {
            n += n & 1;
            int r = n / 2 - sStatList.top;
            if (draw && r >= 0 && r < ST_ROWS)
                Text_Draw(8, UiScroll_RowY(&sStatList, r), "Final battle", TC_GOLD);
            n += 2;
        }
        int r = n / 2 - sStatList.top;
        n += 2;
        if (!draw || r < 0 || r >= ST_ROWS)
            continue;
        int y = UiScroll_RowY(&sStatList, r);
        Text_Draw(8, y, gGods[g].name, TC_MUTED);
        Text_DrawRight(128 + ST_COLW, y, b, TC_GREEN);
    }
    return n - from;
}

static void StatHead(bool draw, int row, int x, int w, const char *s)     // red wax letters over a rule
{
    int r = row - sStatList.top;
    if (!draw || r < 0 || r >= ST_ROWS)
        return;
    int y = UiScroll_RowY(&sStatList, r);
    Text_Draw(x, y - 1, s, TC_GOLD);
    Text_FillRect(x, y + 10, w, 1, PC_FOLD);
}

// the weapon skills (weaponskill.h), a row each: the type, how far to the cap, its rank, the ACC it gives; the
// one in hand first, in ink
static int SkillRows(bool draw, int row)                // rows used
{
    u8 type[WSKILL_MAX];
    char b[24];
    int k = WeaponSkill_List(type), cap = WeaponSkill_Cap();
    if (!k)
        return 0;
    StatHead(draw, row, 10, 228, "Weapon skills");
    int r = row - sStatList.top;
    if (draw && r >= 0 && r < ST_ROWS) {
        snprintf(b, sizeof b, "cap %d", cap);
        Part_SmallR(238, UiScroll_RowY(&sStatList, r) + 3, b, TC_MUTED);
    }
    for (int i = 0; i < k; i++) {
        r = row + 1 + i - sStatList.top;
        if (!draw || r < 0 || r >= ST_ROWS)
            continue;
        int y = UiScroll_RowY(&sStatList, r), rank = WeaponSkill_Rank(type[i]);
        Text_DrawEllipsis(10, y, 104, gWeaponTypes[type[i]].name, i ? TC_MUTED : TC_WHITE);
        Text_FillRect(118, y + 4, 56, 5, PC_FOLD);
        Text_FillRect(118, y + 4, 56, 1, TC_MUTED);
        int w = cap ? 56 * (rank < cap ? rank : cap) / cap : 0;
        Text_FillRect(118, y + 4, w, 5, TC_GREEN);
        Part_Dith(118, y + 5, w, 1, TC_UNCOMMON, 2);
        snprintf(b, sizeof b, "%d", rank);
        Part_SmallR(192, y + 4, b, TC_MUTED);
        snprintf(b, sizeof b, "%+ld ACC", (long)WeaponSkill_Acc(type[i]));
        Text_DrawRight(238, y, b, TC_GREEN);
    }
    return k + 1;
}

enum { ST_HP = 200, ST_MP, ST_RANGE, ST_PLAYED, ST_DPS, ST_DTOTAL };

static bool StatItem(u8 c, const char **l, char *b, size_t n, u8 *col)      // false: it is zero, or not his
{
    const StatBlock *st = &gPlayer.stats;
    const ClassData *cl = &gClasses[gPlayer.classId];
    char mx[16];
    s32 lo, hi;
    *col = TC_WHITE;
    switch (c) {
    case ST_HP:
    case ST_MP:
        if (c == ST_MP && !cl->usesMp)
            return false;
        lo = c == ST_HP ? gPlayer.hp : gPlayer.mp;
        Ui_FormatThousands(b, n, lo > 0 ? lo : 0);
        Ui_FormatThousands(mx, sizeof mx, c == ST_HP ? Player_MaxHp() : Player_MaxMp());
        strncat(strncat(b, "/", n - strlen(b) - 1), mx, n - strlen(b) - 1);
        *l = c == ST_HP ? "HP" : "MP";
        return true;
    case ST_RANGE:
        if (cl->magic)
            Combat_MagicRange(st, &lo, &hi);
        else
            Combat_DamageRange(st, Player_WeaponType(), &lo, &hi);
        snprintf(b, n, "%ld-%ld", (long)lo, (long)hi);
        *l = cl->magic ? "Magic" : "Dmg";
        return true;
    case ST_PLAYED: {
        u32 play = Save_PlaySeconds();
        snprintf(b, n, "%lu:%02lu:%02lu", (unsigned long)(play / 3600), (unsigned long)(play / 60 % 60), (unsigned long)(play % 60));
        *l = "Played";
        return true;
    }
    case ST_DPS:                                        // (dps.h) the damage meter: the last 10 s
    case ST_DTOTAL:
        if (Dps_Total() <= 0)
            return false;
        Ui_FormatThousands(b, n, (u32)(c == ST_DPS ? Dps_PerSec() : Dps_Total()));
        *l = c == ST_DPS ? "DPS (10 s)" : "Dmg (10 s)";
        *col = TC_GOLD;
        return true;
    }
    if (!st->v[c])
        return false;
    bool pct = Stat_IsPct(c), total = c <= STAT_LUK || (c >= STAT_WATK && c <= STAT_CRIT_RATE);
    snprintf(b, n, total ? "%ld%s" : "%+ld%s", (long)st->v[c], pct ? "%" : "");
    *l = gStatLabel[c];
    *col = st->v[c] < 0 ? TC_RED : total ? TC_WHITE : TC_GREEN;
    return true;
}

static int StatColumn(bool draw, int row, int x, const u8 *list, int n)     // rows used
{
    char b[32];
    const char *l;
    u8 col;
    int used = 0;
    for (int k = 0; k < n; k++) {
        if (!StatItem(list[k], &l, b, sizeof b, &col))
            continue;
        int r = row + used++ - sStatList.top;
        if (!draw || r < 0 || r >= ST_ROWS)
            continue;
        int y = UiScroll_RowY(&sStatList, r);
        Text_DrawEllipsis(x, y, ST_COLW - 4 - Text_Width(b), l, TC_MUTED);
        Text_DrawRight(x + ST_COLW, y, b, col);
    }
    return used;
}

static int StatRows(bool draw)                          // every total that isn't zero, by what it is for; rows used
{
    static const u8 kAttack[] = { ST_RANGE, STAT_WATK, STAT_MATK, STAT_ACC, STAT_CRIT_RATE, STAT_CRIT_DMG, STAT_BOSS_PCT, STAT_NORMAL_PCT,
                                  STAT_DMG_PCT, STAT_FINAL_PCT, STAT_ATTACK_POWER, STAT_DEF_IGNORE_PCT, STAT_PIERCE, STAT_MASTERY,
                                  ST_DPS, ST_DTOTAL };
    static const u8 kDefence[] = { ST_HP, ST_MP, STAT_WDEF, STAT_MDEF, STAT_EVA, STAT_KB_RESIST, STAT_HP_REGEN, STAT_MP_REGEN };
    static const u8 kHero[] = { STAT_STR, STAT_DEX, STAT_INT, STAT_LUK, STAT_SPEED, STAT_JUMP, ST_PLAYED };
    int row = (DebuffRows(draw) + 1) / 2;
    StatHead(draw, row, 10, ST_COLW, "Attack");
    StatHead(draw, row, 128, ST_COLW, "Defence");
    row++;
    int a = StatColumn(draw, row, 10, kAttack, sizeof kAttack), d = StatColumn(draw, row, 128, kDefence, sizeof kDefence);
    row += a > d ? a : d;
    row += SkillRows(draw, row);
    u8 rest[STAT_COUNT];                                // whatever no list above names
    int n = 0;
    for (int s = 0; s < STAT_COUNT; s++)
        if (s != STAT_MAX_HP && s != STAT_MAX_MP && !memchr(kAttack, s, sizeof kAttack) && !memchr(kDefence, s, sizeof kDefence) &&
            !memchr(kHero, s, sizeof kHero))
            rest[n++] = (u8)s;
    StatHead(draw, row, 10, ST_COLW, "Hero");
    StatHead(draw, row, 128, ST_COLW, "Hunting and crafts");
    row++;
    a = StatColumn(draw, row, 10, kHero, sizeof kHero);
    d = StatColumn(draw, row, 128, rest, n);
    row += a > d ? a : d;
    return row + (GodRows(draw, row * 2) + 1) / 2;
}

static void DrawStats(void)
{
    Part_Paper(4, 60, 240, 108);
    sStatList.count = (u16)StatRows(false);
    UiScroll_Clamp(&sStatList);
    Text_SetPaper(true);
    StatRows(true);
    Text_SetPaper(false);
    if (UiScroll_Needed(&sStatList))
        UiScroll_DrawBar(&sStatList);
    sStatShown = gPlayer.stats;
    sHpShown = gPlayer.hp;
    sMpShown = gPlayer.mp;
    sPlayShown = Save_PlaySeconds();
    sDpsShown = Dps_Total();
    sDebuffShown = Debuff_Stamp();
}

static void UpdateStats(const UiTouch *t)
{
    static u8 sTick;
    if (UiScroll_Touch(&sStatList, t) == UI_SCROLL_MOVED ||
        ((++sTick & 15) == 0 && (sHpShown != gPlayer.hp || sMpShown != gPlayer.mp || sPlayShown != Save_PlaySeconds() ||
                                 sDpsShown != Dps_Total() || sDebuffShown != Debuff_Stamp() ||
                                 memcmp(&sStatShown, &gPlayer.stats, sizeof sStatShown))))
        DrawStats();
}

// ------------------------------------------------------------------ loadouts (whole heroes, loadout.h)
// The page behind the header's 1 2 3: a card each, side by side (the hat, the name, the subclass, On / what it holds /
// what is missing), under each its numbers, only the ones that differ. A tap on a card puts it on. Rename is the one
// that is on; Empty, then a card, empties that one.

#define LO_Y      60
#define LO_H      42
#define LO_X(k)   (63 + (k) * 64)
#define LO_W      60
#define LO_BTN_X  4
#define LO_BTN_W  54
#define LO_REN_Y  61
#define LO_CLR_Y  80
#define LO_ROW_Y  106
#define LO_ROW    11
#define LO_ROWS   5
#define LO_NOTE_Y 177
#define LO_KEYS_Y 46

static bool sLoEmpty;                       // Empty was tapped: which one
static bool sLoKeys;                        // the keyboard is up: the name of loadout sLoWhich
static u8 sLoWhich;
static UiKeys sLoKb = { .paper = true };
static char sLoName[LOADOUT_NAME];

static bool LoCanEmpty(int k) { return k != Loadout_On() && Loadout_Used(k); }

static void LoCentered(int x, int y, int w, const char *s, u8 col)   // in the middle, or cut to fit
{
    if (Text_Width(s) <= w)
        Text_DrawCentered(x + w / 2, y, s, col);
    else
        Text_DrawEllipsis(x, y, w, s, col);
}

// row r's value for one loadout: the number it is compared by, and its text. In the order they are worth reading.
enum { LR_DMG, LR_BOSS, LR_MESO, LR_HP, LR_DEF, LR_DROP, LR_EXP, LR_MOB, LR_CRIT, LR_CDMG, LR_COUNT };
static const char *const kLoRow[LR_COUNT] = { "Damage", "Boss Dmg", "Meso", "HP", "DEF", "Drop", "EXP", "Mob Dmg", "Crit", "Crit Dmg" };

static s32 LoText(int r, const LoadoutFacts *f, char *b, int n)
{
    static const u8 kStat[LR_COUNT] = { 0, STAT_BOSS_PCT, STAT_MESO_RATE, STAT_MAX_HP, STAT_WDEF, STAT_DROP_RATE, STAT_EXP_RATE,
                                        STAT_NORMAL_PCT, STAT_CRIT_RATE, STAT_CRIT_DMG };
    s32 v = r == LR_DMG ? (f->lo + f->hi) / 2 : f->st.v[kStat[r]];      // (the middle of the range: one number to compare)
    if (r == LR_DMG || r == LR_HP || r == LR_DEF)
        (v > 9999999 ? Ui_FormatShort : Ui_FormatThousands)(b, n, (unsigned long)(v > 0 ? v : 0));
    else
        snprintf(b, n, r == LR_CRIT ? "%ld%%" : "%+ld%%", (long)v);
    return v;
}

static void DrawLoFacts(void)
{
    char v[LOADOUT_COUNT][LR_COUNT][16];
    s32 q[LOADOUT_COUNT][LR_COUNT];
    int used = 0, first = -1, rows = 0;
    for (int k = 0; k < LOADOUT_COUNT; k++) {
        if (!Loadout_Used(k))
            continue;
        LoadoutFacts f;
        Loadout_Peek(k, &f);
        for (int r = 0; r < LR_COUNT; r++)
            q[k][r] = LoText(r, &f, v[k][r], sizeof v[k][r]);
        used++;
        if (first < 0)
            first = k;
    }
    Part_Paper(4, 105, 248, 60);
    Text_SetPaper(true);
    for (int r = 0; r < LR_COUNT && rows < LO_ROWS; r++) {
        bool same = used > 1;                       // (one alone: its own numbers)
        s32 best = -0x7FFFFFFF;
        for (int k = 0; k < LOADOUT_COUNT; k++)
            if (Loadout_Used(k)) {
                same &= !strcmp(v[k][r], v[first][r]);
                best = q[k][r] > best ? q[k][r] : best;
            }
        if (same)
            continue;
        int y = LO_ROW_Y + rows++ * LO_ROW;
        if (rows > 1)
            Text_FillRect(9, y, 238, 1, PC_FOLD);
        Text_Draw(10, y + 1, kLoRow[r], TC_MUTED);
        for (int k = 0; k < LOADOUT_COUNT; k++)
            if (Loadout_Used(k))
                Text_DrawCentered(LO_X(k) + LO_W / 2, y + 1, v[k][r], used > 1 && q[k][r] == best ? TC_GREEN : TC_WHITE);
    }
    if (!rows)
        Text_DrawCentered(128, LO_ROW_Y + 22, "The same numbers", TC_MUTED);
    Text_SetPaper(false);
}

static void DrawLoadouts(void)
{
    if (sLoKeys) {
        for (int k = 0; k < LOADOUT_COUNT; k++)
            SubGfx_HideCell((u8)k);
        UiKeys_Draw(&sLoKb, LO_KEYS_Y);
        return;
    }
    Text_FillRect(0, LO_Y - 2, 256, 172 - LO_Y, TC_CLEAR);
    Text_FillRect(4, LO_NOTE_Y - 2, UI_BACKP_X - 8, 12, TC_CLEAR);
    int on = Loadout_On();
    bool can = false;
    for (int k = 0; k < LOADOUT_COUNT; k++)
        can |= LoCanEmpty(k);
    Part_Button(LO_BTN_X, LO_REN_Y, LO_BTN_W, "Rename", on >= 0, 0);
    Part_Button(LO_BTN_X, LO_CLR_Y, LO_BTN_W, "Empty", can, sLoEmpty ? TC_RED : 0);
    Focus_Add(LO_BTN_X, LO_REN_Y, LO_BTN_W, 15);
    Focus_Add(LO_BTN_X, LO_CLR_Y, LO_BTN_W, 15);
    char b[64], nm[20], note[80] = "";
    for (int k = 0; k < LOADOUT_COUNT; k++) {
        int x = LO_X(k);
        bool used = Loadout_Used(k);
        Part_Paper(x, LO_Y, LO_W, LO_H);
        if (k == on)
            Frame(x, LO_Y, LO_W, LO_H, TC_GOLD);
        Focus_Add(x, LO_Y, LO_W, LO_H);
        Text_SetPaper(true);
        Loadout_Name(k, nm, sizeof nm);
        LoCentered(x + 3, LO_Y + 2, LO_W - 6, nm, used ? TC_WHITE : TC_MUTED);
        u16 w = used ? Loadout_Item(k, SLOT_CAP) : ITEM_NONE;
        if (w == ITEM_NONE && used)
            w = Loadout_Item(k, SLOT_WEAPON);
        int sx = x + 2, sy = LO_Y + 16, tx = sx + 24, tw = x + LO_W - 1 - tx;
        if (used) {
            Text_FillRect(sx, sy, 23, 23, PC_DARK);
            Frame(sx, sy, 23, 23, Edge(w));
            Text_FillRect(sx + 2, sy + 2, 19, 19, TC_CLEAR);
        }
        if (w != ITEM_NONE)
            SubGfx_SetCellFit((u8)k, w, sx + 11, sy + 11, 19);
        else
            SubGfx_HideCell((u8)k);
        Text_SetSmall(true);
        const char *spec = used ? Loadout_SpecName(k) : NULL;
        if (spec)
            Text_DrawEllipsis(tx, LO_Y + 20, tw, spec, TC_EPIC);
        u16 miss1 = ITEM_NONE;
        int miss = used ? Loadout_Missing(k, &miss1) : 0, n = used ? Loadout_Pieces(k) : 0;
        if (!used)
            Text_DrawCentered(x + LO_W / 2, LO_Y + 24, "Empty", TC_MUTED);
        else if (sLoEmpty && LoCanEmpty(k))
            Text_Draw(tx, LO_Y + 30, "Empty?", TC_RED);
        else if (k == on)
            Text_Draw(tx, LO_Y + 30, "On", TC_GREEN);
        else {
            snprintf(b, sizeof b, miss ? "%d missing" : n == 1 ? "%d piece" : "%d pieces", miss ? miss : n);
            Text_DrawEllipsis(tx, LO_Y + 30, tw, b, miss ? TC_RED : TC_MUTED);
        }
        Text_SetSmall(false);
        Text_SetPaper(false);
        if (miss && !note[0]) {
            const char *it = miss1 != ITEM_NONE ? gItems[miss1].name : "A piece";
            int o = snprintf(note, sizeof note, "%s: %s %s", nm, it, miss1 != ITEM_NONE && Storage_Has(miss1) ? "is in the vault" : "is missing");
            if (miss > 1 && o < (int)sizeof note)
                snprintf(note + o, sizeof note - o, ", %d more", miss - 1);
        }
    }
    Text_SetSmall(true);
    if (note[0])
        Text_DrawEllipsis(8, LO_NOTE_Y, UI_BACKP_X - 14, note, TC_GOLD);
    Text_SetSmall(false);
    DrawLoFacts();
}

static void LoadoutTap(const UiTouch *t)
{
    char b[64], nm[20];
    bool was = sLoEmpty;
    sLoEmpty = false;
    for (int k = 0; k < LOADOUT_COUNT; k++) {
        if (!Ui_In(t->x, t->y, LO_X(k), LO_Y, LO_W, LO_H))
            continue;
        if (was) {
            if (LoCanEmpty(k)) {
                Loadout_Name(k, nm, sizeof nm);
                Loadout_Clear(k);
                snprintf(b, sizeof b, "%s emptied", nm);
                Ui_Toast(b, TC_GOLD);
                Sfx_Play(SND_MENU_CLOSE);
                Save_RequestSoon();
            }
        } else if (k != Loadout_On() && Ui_LoadoutSwitch(k)) {
            sPortraitDirty = true;
        }
        DrawLoadouts();
        return;
    }
    if (Ui_In(t->x, t->y, LO_BTN_X, LO_REN_Y - 1, LO_BTN_W, 17) && Loadout_On() >= 0) {
        sLoWhich = (u8)Loadout_On();
        Loadout_Name(sLoWhich, nm, sizeof nm);
        snprintf(sLoName, sizeof sLoName, "%.*s", LOADOUT_NAME - 1, nm);
        UiKeys_Open(&sLoKb, sLoName, LOADOUT_NAME - 1, "Loadout name");
        sLoKeys = true;
        Sfx_Play(SND_CONFIRM);
        DrawLoadouts();
        return;
    }
    if (Ui_In(t->x, t->y, LO_BTN_X, LO_CLR_Y - 1, LO_BTN_W, 17) && !was)
        for (int k = 0; k < LOADOUT_COUNT; k++)
            sLoEmpty |= LoCanEmpty(k);
    if (was != sLoEmpty) {
        Sfx_Play(SND_CURSOR);
        DrawLoadouts();
    }
}

static void LoadoutKeys(const UiTouch *t)           // renaming: the keyboard has the page
{
    if (t->down && Ui_BackHit(t)) {                 // Back: the old name stays
        sLoKeys = false;
        Sfx_Play(SND_MENU_CLOSE);
        Redraw();
        return;
    }
    int r = t->down ? UiKeys_Touch(&sLoKb, LO_KEYS_Y, t->x, t->y) : UIKEYS_NONE;
    if (r == UIKEYS_TYPED) {
        Sfx_Play(SND_CURSOR);
        UiKeys_Draw(&sLoKb, LO_KEYS_Y);
    } else if (r == UIKEYS_DONE) {
        Loadout_SetName(sLoWhich, sLoName);         // (nothing typed: its first name again)
        sLoKeys = false;
        Sfx_Play(SND_CONFIRM);
        Save_RequestSoon();
        Redraw();
    }
}

// ------------------------------------------------------------------ unequip (the card's button)

static void Unequip(int i)
{
    u16 it = ItemAt(i);
    if (sCosmetic && Wardrobe_IsLook(it)) {         // a look: off, it never left the Wardrobe
        Wardrobe_LookOff(sLayout[i]);
        sTip = -1;
        sPortraitDirty = true;
        Redraw();
        return;
    }
    if (!Inv_HasRoomFor(it)) {
        Ui_Toast("Bag is full", TC_RED);
        return;
    }
    ItemEnh e;
    it = Player_TakeOffEnh(sLayout[i], sCosmetic, &e);
    Inv_AddEquip(it, &e);
    char b[88];
    snprintf(b, sizeof b, "%s put in bag", gItems[it].name);
    Ui_Toast(b, TC_GREEN);
    Save_RequestSoon();
    sTip = -1;
    sPortraitDirty = true;
    Redraw();
}

// ------------------------------------------------------------------ page interface

static void Open(void)
{
    SubGfx_Acquire();
    Ui_PagePanel();
    SubGfx_UseBig();
    sBd = NULL;
    sTick = 0;
    UpReset();
    Focus_Reset();
    sTip = sPick = -1;
    sMounts = false;
    sLoKeys = sLoEmpty = false;
    sLtOpen = false;
    sLtSkill = -1;
    sPortraitDirty = true;
    Redraw();
}

static void Close(void)
{
    Text_SetPaper(false);
    Text_SetShop(false);
    SubGfx_Release();
}

static s8 sApHold = -1;     // (beta B27) the stat row held down: points keep going in
static u8 sApT;

static void OpenPicker(int i)
{
    sTip = -1;
    sPick = (s8)i;
    sList.top = sList.sel = 0;
    sList.mode = 0;
    sHeld = false;
    FindPicks(i);
}

// the card's list: drag and bar scroll, a tap takes the row, a held row of gear shows its tooltip
static bool UpdateList(const UiTouch *t)
{
    if (sPick >= 0 && sPickStamp != gInvStamp) {    // the bag changed under it (auto-hunt): again, if these did
        u8 idx[INV_CAP], n = sPickN;
        u16 item[INV_CAP];
        memcpy(idx, sPickIdx, n);
        memcpy(item, sPickItem, n * sizeof item[0]);
        FindPicks(sPick);
        if (n != sPickN || memcmp(idx, sPickIdx, n) || memcmp(item, sPickItem, n * sizeof item[0])) {
            sList.mode = 0;
            sHeld = false;
            Redraw();
        }
    }
    int r = UiScroll_Touch(&sList, t);
    if (t->down && sPick >= 0 && Ui_In(t->x, t->y, sList.x, sList.y, RowW(), sList.rows * PICK_ROW)) {
        sHeld = true;
        sHeldT = 0;
    }
    if (!t->held || sList.moved)
        sHeld = false;
    if (r == UI_SCROLL_MOVED) {
        if (sMounts)
            DrawMounts();
        else
            DrawPicker(sPick);
        return true;
    }
    if (r == UI_SCROLL_PICKED) {
        if (sMounts) {
            sMounts = false;
            Mount_Ride(sPickIdx[sList.sel]);
            Redraw();
        } else {
            Wear(sList.sel);
        }
        return true;
    }
    if (sHeld && ++sHeldT >= UIHOLD_FRAMES) {
        int row = (sList.grabY - sList.y) / PICK_ROW, k = sList.top + row;
        sHeld = false;
        sList.mode = 0;                             // (letting go doesn't wear it)
        if (k < sPickN)
            UiTip_ShowEnh(sPickItem[k], Inv_Enh(BagTab(), sPickIdx[k]), sList.x, UiScroll_RowY(&sList, row), S, WIN_Y, -1, 0);
        return true;
    }
    return false;
}

static void Update(const UiTouch *t)
{
    if (sLoKeys) {
        LoadoutKeys(t);
        return;
    }
    bool doll = sTab == TAB_EQUIP || sTab == TAB_COSMETIC, card = sTip >= 0 || sPick >= 0 || sMounts || sLtOpen;
    UiTouch press;
    if (!t->down && !t->held) {                     // the D-pad's cursor, while the hero hunts by himself
        int f = Focus_Nav(gUiNav, &press);
        if (f == FOCUS_PRESS)
            t = &press;
        else if (f == FOCUS_MOVED) {
            Redraw();
            return;
        }
    }
    sTick++;
    if (doll && UpStep() && !card && !sCosmetic)
        for (int i = 0; i < NSLOT; i++)
            DrawCell(i);
    if (doll && !sLtOpen)
        SubGfx_PortraitIdle(PREVIEW_X, PREVIEW_Y, sTick);
    if (doll && !card && sTick % 7 == 0)
        Torches(sTick);
    if ((sPick >= 0 || sMounts) && UpdateList(t))
        return;
    if (sTab == TAB_STATS && !sMounts)
        UpdateStats(t);
    if (sApHold >= 0) {
        if (!t->held || !Ui_In(t->x, t->y, kPlqX[sApHold], kPlqY[sApHold], PLQ_W, PLQ_H)) {
            sApHold = -1;
        } else if (++sApT >= 20 && (sApT & 1) == 0) {   // after a third of a second, 30 a second
            if (Player_ApAdd(sApHold))
                Redraw();
            else
                sApHold = -1;
            if (sApT > 200)
                sApT = 20;
        }
    }
    if (t->down) {
        if (Ui_BackHit(t)) {
            Ui_Back();
            return;
        }
        for (int i = 0; i < TAB_COUNT; i++)
            if (Ui_In(t->x, t->y, kTabX[i], TAB_Y, kTabW[i], 14) && i != sTab) {
                sTab = (u8)i;
                sTip = sPick = -1;
                sMounts = false;
                sLoEmpty = false;
                sLtOpen = false;
                sStatList.top = 0;
                Redraw();
                return;
            }
        if (Ui_In(t->x, t->y, RIDE_X, TAB_Y, RIDE_W, 14) && AnyMount()) {
            RideTap();
            return;
        }
        if (sMounts) {
            if (!Ui_In(t->x, t->y, sPickX, sPickY, TIP_W, sPickH)) {
                sMounts = false;
                Redraw();
            }
            return;
        }
        if (sTab == TAB_LOADOUT) {
            LoadoutTap(t);
            return;
        }
        if (sTab == TAB_STATS)
            return;
        if (!sCosmetic && LtTap(t))
            return;
        if (sTip < 0 && sPick < 0 && Ui_In(t->x, t->y, AP_X, AP_Y - 1, AP_W, 18)) {   // Auto <-> Manual
            gManualAp = !gManualAp;
            if (!gManualAp)
                Player_ApAutoSpend();               // auto again: what's free goes in by the class split
            Ui_Toast(gManualAp ? "AP: spent by hand" : "AP: auto-assigned", TC_GOLD);
            Save_RequestSoon();
            Redraw();
            return;
        }
        for (int k = 0; k < 4 && sTip < 0 && sPick < 0; k++)
            if (Ui_In(t->x, t->y, kPlqX[k], kPlqY[k], PLQ_W, PLQ_H) && Player_ApAdd(k)) {
                sApHold = (s8)k;
                sApT = 0;
                Redraw();
                return;
            }
        if (sTip >= 0 && InUnequip(t->x, t->y)) {
            Unequip(sTip);
            return;
        }
        if (sTip >= 0 && !sCosmetic && InFav(t->x, t->y)) {   // this worn piece a favourite or not
            u16 it = ItemAt(sTip);
            bool on = Fav_Toggle(&gPlayer.equipEnh[sLayout[sTip]], it);
            char b[88];
            snprintf(b, sizeof b, on ? "Favourite: %s" : "Unfavourited: %s", gItems[it].name);
            Ui_Toast(b, on ? TC_GOLD : TC_MUTED);
            Sfx_Play(SND_CURSOR);
            Save_RequestSoon();
            Redraw();
            return;
        }
        if (sTip >= 0 && InChange(t->x, t->y)) {
            if (AnyPick(sTip)) {
                OpenPicker(sTip);
                Redraw();
            }
            return;
        }
        if (sTip >= 0 && Ui_In(t->x, t->y, TIP_X, TIP_Y, TIP_W, TIP_H))
            return;                                 // on the card, not its button
        if (sPick >= 0 && Ui_In(t->x, t->y, sPickX, sPickY, TIP_W, sPickH))
            return;                                 // (UpdateList has its rows)
        int c = CellAt(t->x, t->y);
        int old = sTip, oldPick = sPick;
        sTip = (c >= 0 && ItemAt(c) != ITEM_NONE && c != old) ? c : -1;   // tap again closes
        sPick = -1;
        if (c >= 0 && ItemAt(c) == ITEM_NONE && c != oldPick)
            OpenPicker(c);
        if (old >= 0 || sTip >= 0 || oldPick >= 0 || sPick >= 0)
            Redraw();                             // the card moves with the slot: repaint under it
    }
}

static bool Back(void)                      // B: close the card first
{
    if (sLoKeys || sLoEmpty) {
        sLoKeys = sLoEmpty = false;
        Redraw();
        return true;
    }
    if (sLtOpen) {                          // a skill's tools -> the grid -> closed
        if (sLtSkill >= 0)
            sLtSkill = -1;
        else
            sLtOpen = false;
        Redraw();
        return true;
    }
    if (sTip < 0 && sPick < 0 && !sMounts)
        return false;
    sTip = sPick = -1;
    sMounts = false;
    Redraw();
    return true;
}

const UiPageDef gPageEquip = { Open, Update, Close, Back, false };
