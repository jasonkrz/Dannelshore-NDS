// The Bag's loot filter page (see lootfilter.h): what is ticked is kept; what is crossed out is thrown away before
// it reaches the bag. Opened by the Bag's Filter button; Back returns to the Bag.
// A sorting bench (tools/options_art.py), a tray each, what is thrown away a shadow in it.
//   Drops   quality; kind (the Bag's tabs); level: any, within 10 / 20 / 30 of you; only my class; only upgrades
//   Gear    the weapon types some item is (12: not the Mob's bare-handed Hooves); classes: gear only one class wears is kept
//           if one of its classes is ticked
#include <stdio.h>

#include "inventory.h"
#include "lootfilter.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "gen/assets.h"

enum { H_TAB, H_BACK, H_ALL, H_QUAL, H_KIND, H_LEVEL, H_MINE, H_BETTER, H_WEAPON, H_CLASS };
#define BAR_Y   175
#define QX(k)   (8 + (k) * 49)          // the five trays' left edges, 44 wide
#define WX(k)   (8 + (k) % 6 * 41)      // the twelve, 36 wide
#define WY(k)   (64 + (k) / 6 * 36)
#define CX(k)   (8 + (k) * 27)          // the nine classes' icons, 24 px
#define CLS_Y   137
#define SHADOW  RGB15(11, 7, 5)
static bool sGear;                      // the tab
static u8 sCls;                         // whose name stands at the foot: a class, or 16 + a weapon's place
static const char *sBd;
static u8 sWpn[WEAPON_TYPE_COUNT], sWpnN;
static u16 sWpnItem[WEAPON_TYPE_COUNT];

static const char *const kWeapon[WEAPON_TYPE_COUNT] = {
    "", "Sword", "Greatsword", "Axe", "Spear", "Polearm", "Wand", "Staff", "Bow", "Crossbow", "Dagger", "Claw",
    "Hooves", "Katana",
};

// only the types some item is, each shown by its lowest plain one
static void FindWeaponTypes(void)
{
    u8 lv[WEAPON_TYPE_COUNT];
    for (int w = 0; w < WEAPON_TYPE_COUNT; w++)
        sWpnItem[w] = ITEM_NONE;
    for (int i = 0; i < ITEM_COUNT; i++) {
        const ItemData *d = &gItems[i];
        u8 w = d->weaponType;
        if (d->type != ITYPE_EQUIP || !w || w >= WEAPON_TYPE_COUNT || !d->icon)
            continue;
        if (sWpnItem[w] == ITEM_NONE || (!d->rarity && d->reqLevel < lv[w])) {
            sWpnItem[w] = (u16)i;
            lv[w] = d->rarity ? 255 : (u8)d->reqLevel;
        }
    }
    sWpnN = 0;
    for (int w = 1; w < WEAPON_TYPE_COUNT; w++)
        if (sWpnItem[w] != ITEM_NONE && sWpnN < 12)
            sWpn[sWpnN++] = (u8)w;
}

static void Tick(int x, int y, bool on)
{
    Text_FillRect(x, y, 9, 9, PC_DARK);
    Text_FillRect(x + 1, y + 1, 7, 7, on ? TC_GREEN : PC_WOOD);
    for (int k = 0; k < 5; k++)
        if (on)
            Text_FillRect(x + 2 + k, y + (k < 2 ? 4 + k : 6 - k + 0), 1, 2, TC_WHITE);
        else {
            Text_FillRect(x + 2 + k, y + 2 + k, 1, 1, TC_RED);
            Text_FillRect(x + 6 - k, y + 2 + k, 1, 1, TC_RED);
        }
}

static void Gem(int cx, int cy, u8 col, bool on)
{
    for (int d = -9; d <= 9; d++) {
        int w = d < -3 ? 9 + (d + 3) * 11 / 10 : 9 - (d + 3) * 3 / 4;
        Text_FillRect(cx - w, cy + d, 2 * w + 1, 1, on ? col : PC_DARK);
        if (on && w > 1)
            Text_FillRect(cx + w / 2, cy + d, w - w / 2 + 1, 1, d < -3 ? col : PC_WOOD);
    }
    if (on) {
        Text_FillRect(cx - 4, cy - 7, 4, 1, TC_WHITE);
        Text_FillRect(cx - 6, cy - 5, 1, 3, TC_WHITE);
    }
}

static void Plate(int x, int y, int w, const char *s, bool on, u8 kind, int arg)
{
    Part_Plate(x, y, w, 13, on ? PC_PAPER : PC_WOOD, on ? TC_GOLD : PC_BRASS);
    Text_SetFlat(on);
    Part_SmallC(x + w / 2, y + 4, s, on ? PC_INK : PC_FOLD);
    Text_SetFlat(false);
    Hot_Add(x, y, w, 13, kind, arg);
}

static void DrawDrops(void)
{
    static const char *const kQ[5] = { "Common", "Uncommon", "Rare", "Epic", "Legendary" };
    static const char *const kK[5] = { "Equip", "Use", "Etc", "Cash", "Life" };
    static const u16 kPic[5] = { ITEM_IRON_DAGGER_OF_THE_WHALE, ITEM_ORANGE_POTION, ITEM_IRON_ORE, ITEM_AVIATOR_SHADES, ITEM_PUMPKIN };   // (small enough as drawn)
    const LootFilter *f = &gLootFilter;
    for (int r = 0; r < 5; r++) {
        bool on = !((f->rarityOff >> r) & 1);
        Gem(QX(r) + 20, 79, r ? Part_Rarity((u8)r, false) : TC_WHITE, on);
        Part_SmallC(QX(r) + 22, 91, kQ[r], on ? TC_WHITE : PC_FOLD);
        Tick(QX(r) + 34, 65, on);
        Hot_Add(QX(r), 64, 44, 34, H_QUAL, r);
    }
    for (int i = 0; i < INV_TABS && i < 5; i++) {       // in the Bag's tab order
        u8 t = Inv_TabAt(i), k = t == ITYPE_EQUIP ? 0 : t == ITYPE_USE ? 1 : t == ITYPE_ETC ? 2 : t == ITYPE_CASH ? 3 : 4;
        bool on = !((f->typeOff >> t) & 1);
        SubGfx_SetCellFit((u8)i, kPic[k], QX(i) + 20, 117, 32);
        if (!on)
            SubGfx_CellShadow((u8)i, SHADOW);
        Part_SmallC(QX(i) + 22, 132, kK[k], on ? TC_WHITE : PC_FOLD);
        Tick(QX(i) + 34, 104, on);
        Hot_Add(QX(i), 103, 44, 36, H_KIND, t);
    }
    for (int r = 0; r < LOOT_RANGES; r++)
        Plate(8 + r * 61, 143, 58, LootFilter_RangeName((u8)r), f->range == r, H_LEVEL, r);
    Plate(8, 159, 119, "Only my class", f->myClassOnly, H_MINE, 0);
    Plate(130, 159, 119, "Only upgrades", f->upgradesOnly, H_BETTER, 0);
}

static void Named(int x, int y, int w, const char *s, bool on)     // the one touched last: a gold line, its name at the foot
{
    int n = Text_Width(s), tx = x + w / 2 - n / 2;
    Text_FillRect(x + 1, y, w - 2, 1, TC_GOLD);
    Text_Draw(tx < 6 ? 6 : tx + n > 250 ? 250 - n : tx, CLS_Y + 27, s, on ? TC_WHITE : PC_FOLD);
}

static void DrawGear(void)
{
    static const u16 kIcon[] = { UI_ICON_SKILL_BEGINNERS_LUCK, UI_ICON_SKILL_BERSERK, UI_ICON_SKILL_SHIFT, UI_ICON_SKILL_KESAGIRI,
                                 UI_ICON_SKILL_HUNTERS_MARK, UI_ICON_SKILL_MULTIHIT, UI_ICON_SKILL_RAISE_DEAD,
                                 UI_ICON_SKILL_PITCHFORK_SWEEP, UI_ICON_SKILL_ASSEMBLE_TURRET };
    _Static_assert(sizeof kIcon / sizeof *kIcon == CLASS_COUNT, "an icon for each class, in class order");
    const LootFilter *f = &gLootFilter;
    for (int k = 0; k < sWpnN; k++) {
        int w = sWpn[k], x = WX(k), y = WY(k);
        bool on = !((f->weaponOff >> w) & 1);
        SubGfx_SetCellFit((u8)k, sWpnItem[w], x + 18, y + 16, 32);
        if (!on)
            SubGfx_CellShadow((u8)k, SHADOW);
        if (sCls == 16 + k)
            Named(x, y + 32, 36, kWeapon[w], on);
        Tick(x + 27, y, on);
        Hot_Add(x, y, 36, 33, H_WEAPON, k);
    }
    for (int c = 0; c < CLASS_COUNT; c++) {
        bool on = !((f->classOff >> c) & 1);
        int x = CX(c);
        SubGfx_TreeIconPx((u8)(12 + c), kIcon[c], x, CLS_Y, on ? TREE_TONE_NORMAL : TREE_TONE_DARK, 2, 24, true);   // (0-11: the weapons)
        if (c == sCls)
            Named(x, CLS_Y + 25, 24, gClasses[c].name, on);
        Tick(x + 16, CLS_Y - 1, on);
        Hot_Add(x, CLS_Y, 24, 24, H_CLASS, c);
    }
}

static void Draw(void)
{
    char b[32];
    const char *bd = sGear ? "bench_gear" : "bench_drops";
    Hot_Begin();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    if (bd != sBd) {                                    // the other tab: its pictures go first
        for (int c = 0; c < 12; c++)
            SubGfx_HideCell((u8)c);
        for (int c = 0; c < CLASS_COUNT; c++)
            SubGfx_TreeIconPx((u8)(12 + c), 0, 0, 0, TREE_TONE_NORMAL, 1, 24, false);
        Part_Swap();
        Ui_Backdrop(bd);
        sBd = bd;
    }
    Hot_Tab(3, 44, "Drops", !sGear, H_TAB, 0);
    Hot_Tab(49, 40, "Gear", sGear, H_TAB, 1);
    snprintf(b, sizeof b, "Thrown away: %u", gLootFilter.count);
    Part_SmallR(251, 46, b, TC_WHITE);
    if (sGear)
        DrawGear();
    else
        DrawDrops();
    Hot_Button(4, BAR_Y, 62, "Keep all", LootFilter_Any(), 0, H_ALL, 0);
    Hot_Button(UI_BACKP_X, BAR_Y, UI_BACKP_W, "Back", true, TC_RED, H_BACK, 0);
    Focus_Draw();
}

static void Open(void)
{
    FindWeaponTypes();
    SubGfx_Acquire();
    SubGfx_UseBig();
    Ui_PagePanel();
    Part_Swap();
    sGear = false;
    sCls = gPlayer.classId;
    sBd = NULL;
    Text_SetPostLook();
    Focus_Reset();
    Draw();
}

static void Close(void)
{
    SubGfx_TreeIconsFree();
    Text_SetShop(false);
    SubGfx_Release();
    Save_RequestSoon();
}

static void Update(const UiTouch *t)
{
    LootFilter *f = &gLootFilter;
    UiTouch press = *t;
    int nav = gUiNav ? Focus_Nav(gUiNav, &press) : FOCUS_NONE;
    if (nav == FOCUS_MOVED) {
        int fx, fy;
        Focus_Where(&fx, &fy);
        const UiHot *at = fx >= 0 ? Hot_At(fx, fy) : NULL;
        if (at && at->kind == H_CLASS)
            sCls = (u8)at->arg;
        else if (at && at->kind == H_WEAPON)
            sCls = (u8)(16 + at->arg);
        Draw();
        return;
    }
    if (nav == FOCUS_PRESS)
        t = &press;
    const UiHot *h = t->down ? Hot_At(t->x, t->y) : NULL;
    if (!h)
        return;
    switch (h->kind) {
    case H_BACK:   Ui_Back(); return;
    case H_TAB:
        if (sGear == (bool)h->arg)
            return;
        sGear = h->arg;
        Sfx_Play(SND_CURSOR);
        break;
    case H_ALL:    LootFilter_Reset(); break;
    case H_QUAL:   f->rarityOff ^= (u8)(1 << h->arg); break;
    case H_KIND:   f->typeOff ^= (u8)(1 << h->arg); break;
    case H_LEVEL:  f->range = (u8)h->arg; break;
    case H_MINE:   f->myClassOnly ^= 1; break;
    case H_BETTER: f->upgradesOnly ^= 1; break;
    case H_WEAPON: f->weaponOff ^= (u16)(1 << sWpn[h->arg]); sCls = (u8)(16 + h->arg); break;
    default:       f->classOff ^= (u16)(1 << h->arg); sCls = (u8)h->arg; break;
    }
    Draw();
}

const UiPageDef gPageLootFilter = { Open, Update, Close, NULL, false, true };
