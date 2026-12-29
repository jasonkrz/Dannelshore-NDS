// The Croft Ledger (croft.c): the deed, then four tabs on a log house's living room (ui_backdrops.py
// "croft": MapleStory's Utah's house):
//   Build  one row per upgrade (two pages): its tier, what it gives now, the next tier's price (up to three materials
//          with have / need, meso) and Build (tap twice: price, then pay).
//   Hunt   the grounds' monster slots (tap one: pick from the monsters you've killed enough of; a swap costs meso)
//          and the lures (Glimmer / Stampede / Bounty, 30 minutes on the grounds).
//   Yard   rested EXP waiting, the livestock's goods (Collect), the paddock's errands (send a creature you've trapped
//          foraging for 1 / 4 / 8 h, collect what it brings back).
//   Decor  six places for cosmetics and rare+ gear; their comfort raises rested EXP (and a Homesteader's grounds EXP).
//   Pets (its own place, the Pet House by the cottage: UiCroft_Open(true)) the menagerie (companion.h): every pet in the library as a square portrait (the
//          ones not yet yours as a silhouette); tap one to have it follow you (tap the one out to leave it home).
//          Its name and where it comes from show under the grid, its bonuses on the bottom line.
#include <stdio.h>
#include <string.h>

#include "companion.h"
#include "petcare.h"
#include "croft.h"
#include "dps.h"
#include "inventory.h"
#include "life.h"
#include "node.h"
#include "npc.h"
#include "player.h"
#include "save.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_slots.h"
#include "vault.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define BTN_Y    41
#define TAB_X    4
#define TAB_W    44
#define ROW_Y0   60
#define ROW_H    29
#define ROWS_PER 4
#define BUILD_X  200
#define BUILD_W  50
#define INFO_Y   180
#define SLOT_Y0  76
#define SLOT_H   17
#define PICK_ROWS 5
#define PICK_MAX  96
#define LURE_Y   127
#define DEED_BTN_Y 172          // the deed's Buy, on the Back row
#define SURE_DEED 100           // UiSure keys: an upgrade's row, 10 + a lure, the deed

enum { TAB_BUILD, TAB_HUNT, TAB_YARD, TAB_DECOR, TAB_PETS, TAB_COUNT };
static const char *const kTab[TAB_COUNT] = { "Build", "Hunt", "Yard", "Decor", "Pets" };
static u8 sPetPage;
// the Pet House
// (npc croft_pet_house, opens "pets") shows this page on the Pets tab alone (and again after the care scene); the Ledger
// keeps the other four tabs
static bool sPetHouse;
// the Pet House's two tabs: the menagerie, and the nests eggs hatch in (companion.h)
static bool sNests;
// the Pets tab alone, anywhere, deed or not
static bool sAway;
static bool Mine(void) { return sAway || Croft_Owned(); }
#define NEST_W     78
#define NEST_X(k)  (7 + (k) * 82)
#define NEST_Y     62
#define EGG_Y      134
#define EGG_PITCH  24
#define EGG_MAX    10
static u16 sEgg[EGG_MAX], sEggN;
#define LEDGER_TABS TAB_PETS
enum { PICK_NONE, PICK_MOB, PICK_CREATURE, PICK_DECOR };
static u8 sTab, sBuildPage;
static u8 sPickMode, sPickSlot, sPickPage, sHours;      // a picker list over the tab (sHours: the errand length index)
static u16 sPick[PICK_MAX], sPickN;
static char sInfo[96];
static u8 sInfoInk = TC_MUTED;
static u16 sTick;

static const char *const kNodeName[6] = { "Ore", "Timber", "Herbs", "Fish", "Trails", "Farm" };   // = LifeNode
static const char *const kStationName[5] = { "Hearth", "Alchemy", "Forge", "Loom", "Bench" };    // = content.STATIONS
static const u8 kHours[3] = { CROFT_ERRAND_H0, CROFT_ERRAND_H1, CROFT_ERRAND_H2 };

static int FindHash(const u32 *table, int n, u32 h)
{
    for (int i = 0; h && i < n; i++)
        if (table[i] == h)
            return i;
    return -1;
}

static void Info(u8 ink, const char *s)
{
    snprintf(sInfo, sizeof sInfo, "%s", s);
    sInfoInk = ink;
    if (ink == TC_RED)                              // refused: heard as well as read
        Sfx_Play(SND_MENU_CLOSE);
}

static void Pill(int x, int y, int w, const char *s, bool on, u8 ink)
{
    Text_Pill(x, y, w, 15, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(x + w / 2, y + 2, s, ink);
}

static void Meso(char *b, size_t n, u32 v)
{
    char t[16];
    Ui_FormatThousands(t, sizeof t, v);
    snprintf(b, n, "\x80%s", t);
}

static void Clock(char *b, size_t n, u32 secs)
{
    if (secs >= 3600) snprintf(b, n, "%luh %02lum", (unsigned long)(secs / 3600), (unsigned long)(secs / 60 % 60));
    else              snprintf(b, n, "%lum %02lus", (unsigned long)(secs / 60), (unsigned long)(secs % 60));
}

static void Changed(void)
{
    Ui_HeaderDirty();
    Save_RequestSoon();
}

// ------------------------------------------------------------------ the deed

// a parchment with the cottage painted on it and a
// seal (tools/pages_art.py "croft_deed", in Text_SetPostLook's colours); bought, the ledger's own room comes back (Look)
void ScrollPlate(int x, int y, int w, const char *s, bool on, u8 col);     // ui_enhance.c
static bool sDeedLook;

static const char *DeedWhy(void)
{
    return gPlayer.level < CROFT_DEED_LEVEL ? "Level too low" : gPlayer.meso < CROFT_DEED_MESO ? "Not enough meso" : NULL;
}

static void DrawDeed(void)
{
    static const char *const kComes[5] = {              // what the deed opens
        "Croft Chest", "Farm and harvest spots", "Your own hunting grounds", "Rested EXP while away", "Decor and a pet house",
    };
    char b[32], m[20];
    const char *why = DeedWhy();
    bool sure = !why && UiSure_On(SURE_DEED);
    Text_Draw(8, 43, "Your Croft", TC_WHITE);
    Text_DrawRight(248, 43, "Wayfarer's Rest", PC_FOLD);
    Text_SetFlat(true);
    Text_Draw(128, 71, "Deed to a plot", PC_INK);
    for (int i = 0; i < 5; i++) {
        Text_FillRect(129, 89 + i * 11, 3, 3, PC_BRASS);
        Part_Small(136, 87 + i * 11, kComes[i], PC_INK);
    }
    Meso(m, sizeof m, CROFT_DEED_MESO);
    Text_Draw(17, 147, m, gPlayer.meso >= CROFT_DEED_MESO ? PC_INK : PC_WAX);
    snprintf(b, sizeof b, "Level %d", CROFT_DEED_LEVEL);
    Part_Small(17 + Text_Width(m) + 8, 150, b, gPlayer.level >= CROFT_DEED_LEVEL ? TC_MUTED : PC_WAX);
    if (why)
        Text_DrawRight(211, 147, why, PC_WAX);
    Text_SetFlat(false);
    ScrollPlate(4, 174, 110, sure ? "Sure?" : "Buy the deed", !why, sure ? TC_GOLD : 0);
    ScrollPlate(UI_BACKP_X, 174, UI_BACKP_W, "Back", true, 0);
}

static void Look(void)                          // the deed's parchment, or the ledger's room
{
    sDeedLook = !Mine();
    if (sDeedLook) {
        Ui_Backdrop("croft_deed");
        Text_SetPostLook();
    } else {
        Text_SetShop(false);
        Ui_BackdropDark("croft");
    }
}

// ------------------------------------------------------------------ build

static void List(char *b, size_t n, int count, const char *const *names, const u8 *order, bool (*on)(u8))
{
    b[0] = 0;
    for (int i = 0; i < count; i++)
        if (on(order[i])) {
            size_t l = strlen(b);
            snprintf(b + l, n - l, "%s%s", l ? ", " : "", names[order[i] % 6]);
        }
}

static bool NodeOn(u8 k) { return Croft_NodeOpen(k); }
static bool StationOn(u8 k) { return Croft_StationBuilt(k); }

static void Gives(u8 kind, char *b, size_t n)
{
    switch (kind) {
    case CROFT_STORAGE:   snprintf(b, n, "Storage +%d", Croft_StorageBonus()); break;
    case CROFT_BEDS:      snprintf(b, n, "%d bed%s", Croft_Beds(), Croft_Beds() == 1 ? "" : "s"); break;
    case CROFT_GROUNDS:   snprintf(b, n, "%d monster%s", Croft_MobSlots(), Croft_MobSlots() == 1 ? "" : "s"); break;
    case CROFT_NODES:     List(b, n, CROFT_NODE_KINDS, kNodeName, gCroftNodeOrder, NodeOn); break;
    case CROFT_STATIONS:  List(b, n, CROFT_STATION_KINDS, kStationName, gCroftStationOrder, StationOn); break;
    case CROFT_PADDOCK:   snprintf(b, n, "%d errand%s", Croft_ErrandSlots(), Croft_ErrandSlots() == 1 ? "" : "s"); break;
    case CROFT_DUMMY:     snprintf(b, n, "%s", Croft_Tier(CROFT_DUMMY) ? "Training Dummy" : ""); break;
    default:
        b[0] = 0;
        for (int a = 0; a < Croft_Tier(CROFT_LIVESTOCK) && a < CROFT_STOCK_KINDS; a++) {
            size_t l = strlen(b);
            snprintf(b + l, n - l, "%s%s", l ? ", " : "", gCroftStock[a].name);
        }
    }
    if (!b[0])
        snprintf(b, n, "none");
}

static void DrawRow(u8 kind, int r)
{
    int y = ROW_Y0 + r * ROW_H;
    char b[48], g[40];
    int x = Text_Draw(6, y, gCroftKindName[kind], TC_GOLD);
    snprintf(b, sizeof b, " %d/%d", Croft_Tier(kind), Croft_MaxTier(kind));
    x = Text_Draw(x, y, b, TC_MUTED);
    Gives(kind, g, sizeof g);
    Text_DrawFit(x + 8, y, BUILD_X - x - 12, g, TC_WHITE);
    const CroftTier *t = Croft_Next(kind);
    if (!t) {
        Text_Draw(6, y + 13, "Built", TC_GREEN);
        return;
    }
    // the materials: icon, then as the life skills' recipes show them (ui_life.c DrawIngRow):
    // "x30 (12)" = 30 needed, 12 in the bag, green
    // when there's enough, red when not
    Text_SetSmall(true);
    for (int i = 0; i < 3; i++) {
        int it = FindHash(gItemHash, ITEM_COUNT, t->item[i]);
        if (it < 0)
            continue;
        int ix = 6 + i * 48;
        UiSlot_Icon((u8)(r * 3 + i), (u16)it, ix, y + 11, false);
        u32 have = Inv_Count((u16)it);
        snprintf(b, sizeof b, "x%u (%lu)", t->count[i], (unsigned long)(have > 999 ? 999 : have));
        Text_DrawFit(ix + 17, y + 16, 48 - 17, b, have >= t->count[i] ? TC_GREEN : TC_RED);
    }
    Text_SetSmall(false);
    Meso(b, sizeof b, t->meso);
    Text_DrawRight(BUILD_X - 4, y + 14, b, gPlayer.meso >= t->meso ? TC_GOLD : TC_RED);
    bool on = UiSure_On(kind);
    Pill(BUILD_X, y + 6, BUILD_W, on ? "Sure?" : "Build", on, Croft_CanAfford(kind) ? TC_WHITE : TC_MUTED);
}

static int BuildPages(void) { return (CROFT_KIND_COUNT + ROWS_PER - 1) / ROWS_PER; }

static void DrawBuild(void)
{
    for (int r = 0; r < ROWS_PER; r++) {
        int k = sBuildPage * ROWS_PER + r;
        if (k < CROFT_KIND_COUNT)
            DrawRow((u8)k, r);
    }
    char b[8];
    snprintf(b, sizeof b, "%d/%d", sBuildPage + 1, BuildPages());
    Pill(BUILD_X, BTN_Y, BUILD_W, b, false, TC_GOLD);
}

// ------------------------------------------------------------------ pickers (monsters, creatures, decor)

static void BuildPick(u8 mode)
{
    sPickMode = mode;
    sPickPage = 0;
    sPickN = 0;
    if (mode == PICK_MOB) {
        for (int sp = 0; sp < MOB_SPECIES_COUNT && sPickN < PICK_MAX; sp++)
            if (Croft_Eligible((MobId)sp))
                sPick[sPickN++] = (u16)sp;
        for (int i = 1; i < sPickN; i++)            // the ones you hunted most first
            for (int j = i; j > 0 && gPlayer.mobKills[sPick[j]] > gPlayer.mobKills[sPick[j - 1]]; j--) {
                u16 tmp = sPick[j];
                sPick[j] = sPick[j - 1];
                sPick[j - 1] = tmp;
            }
    } else if (mode == PICK_CREATURE) {
        for (int t = 0; t < TRAP_COUNT; t++)
            if (Croft_CanForage(t))
                sPick[sPickN++] = (u16)t;
    } else if (mode == PICK_DECOR) {
        static const u8 tabs[2] = { ITYPE_CASH, ITYPE_EQUIP };
        for (int k = 0; k < 2; k++)
            for (int i = 0; i < gInv.capacity[tabs[k]] && sPickN < PICK_MAX; i++) {
                u16 it = gInv.slot[tabs[k]][i].item;
                if (it == ITEM_EMPTY || !Croft_DecorOk(it))
                    continue;
                bool dup = false;
                for (int j = 0; j < sPickN; j++)
                    dup |= sPick[j] == it;
                if (!dup)
                    sPick[sPickN++] = it;
            }
    }
}

static const char *PickName(int i, char *b, size_t n)
{
    switch (sPickMode) {
    case PICK_MOB:      snprintf(b, n, "%lu kills", (unsigned long)gPlayer.mobKills[sPick[i]]); return gMobNames[sPick[i]];
    case PICK_CREATURE: snprintf(b, n, "%u caught", gLife.trapCatches[sPick[i]]); return gMobNames[gTraps[sPick[i]].species];
    default: {
        const ItemData *it = &gItems[sPick[i]];
        int c = it->type == ITYPE_CASH ? gCroftComfort[5] : gCroftComfort[it->rarity < 5 ? it->rarity : 4];
        snprintf(b, n, "+%d", c);
        return it->name;
    }
    }
}

static void DrawPick(void)
{
    char b[48];
    if (!sPickN)
        Text_Draw(6, 78, sPickMode == PICK_MOB ? "No monster with enough kills yet"
                       : sPickMode == PICK_CREATURE ? "Nothing trapped yet" : "No cosmetics or rare gear in the bag",
                  TC_MUTED);
    for (int r = 0; r < PICK_ROWS; r++) {
        int i = sPickPage * PICK_ROWS + r;
        if (i >= sPickN)
            break;
        int y = 78 + r * SLOT_H;
        Text_Pill(6, y - 2, 186, 15, TC_CHIP_OFF, TC_CHIP_EDGE);
        const char *name = PickName(i, b, sizeof b);
        Text_DrawFit(12, y, 120, name, TC_WHITE);
        Text_DrawRight(188, y, b, TC_MUTED);
    }
    int pages = (sPickN + PICK_ROWS - 1) / PICK_ROWS;
    if (pages > 1) {
        snprintf(b, sizeof b, "%d/%d", sPickPage + 1, pages);
        Pill(BUILD_X, 78, BUILD_W, b, false, TC_GOLD);
    }
    if (sPickMode == PICK_CREATURE) {
        snprintf(b, sizeof b, "%u h", kHours[sHours]);
        Pill(BUILD_X, 98, BUILD_W, b, true, TC_GOLD);
    }
    Pill(BUILD_X, 118, BUILD_W, "Cancel", false, TC_WHITE);
}

// ------------------------------------------------------------------ hunt: monsters + lures

static void DrawHunt(void)
{
    char b[56], m[20];
    Meso(m, sizeof m, Croft_SwapCost());
    snprintf(b, sizeof b, "At your level. A swap: %s", m);
    Text_Draw(6, 60, b, TC_GOLD);
    for (int s = 0; s < CROFT_MOBS; s++) {
        int y = SLOT_Y0 + s * SLOT_H;
        snprintf(b, sizeof b, "%d", s + 1);
        Text_Draw(10, y, b, TC_MUTED);
        if (s >= Croft_MobSlots()) {
            Text_Draw(26, y, "Locked", TC_MUTED);
            continue;
        }
        int sp = Croft_MobAt(s);
        Text_Pill(22, y - 2, 170, 15, TC_CHIP_OFF, TC_CHIP_EDGE);
        Text_Draw(28, y, sp >= 0 ? gMobNames[sp] : "Empty", sp >= 0 ? TC_WHITE : TC_MUTED);
    }
    int left = Croft_LureLeft();
    if (left) {
        char c[16];
        Clock(c, sizeof c, (u32)left);
        snprintf(b, sizeof b, "%s: %s left", gCroftLures[gCroftMore.lure].name, c);
        Text_Draw(6, LURE_Y, b, TC_GREEN);
    } else {
        Text_Draw(6, LURE_Y, "Lures (30 min on the grounds)", TC_GOLD);
    }
    for (int l = 0; l < CROFT_LURES; l++) {         // three across: name pill, price under
        int x = 6 + l * 82;
        bool on = UiSure_On(10 + (u32)l);
        Pill(x, LURE_Y + 13, 78, on ? "Sure?" : gCroftLures[l].name, on, left ? TC_MUTED : TC_WHITE);
        Meso(m, sizeof m, Croft_LureCost(l));
        Text_DrawCentered(x + 39, LURE_Y + 30, m, gPlayer.meso >= Croft_LureCost(l) ? TC_GOLD : TC_RED);
    }
}

// ------------------------------------------------------------------ yard: rested, livestock, errands

static void DrawYard(void)
{
    char b[56], c[16];
    Ui_FormatThousands(c, sizeof c, gCroftMore.rested);
    snprintf(b, sizeof b, "Rested: %s bonus EXP", c);
    Text_Draw(6, 60, b, gCroftMore.rested ? TC_GREEN : TC_MUTED);
    int y = 76, any = 0;
    if (!Croft_Tier(CROFT_LIVESTOCK))
        Text_Draw(6, y, "Livestock: none", TC_MUTED);
    else {
        b[0] = 0;
        for (int a = 0; a < Croft_Tier(CROFT_LIVESTOCK) && a < CROFT_STOCK_KINDS; a++) {
            int n = Croft_StockReady(a);
            any += n;
            size_t l = strlen(b);
            snprintf(b + l, sizeof b - l, "%s%s %d", l ? ", " : "", gCroftStock[a].name, n);
        }
        Text_SetSmall(strlen(b) > 26);              // four kinds with the Cows: the small font fits them
        Text_DrawFit(6, y, BUILD_X - 10, b, TC_WHITE);
        Text_SetSmall(false);
        Pill(BUILD_X, y - 2, BUILD_W, "Collect", any > 0, any ? TC_WHITE : TC_MUTED);
    }
    Text_Draw(6, 98, "Paddock errands", TC_GOLD);
    for (int s = 0; s < CROFT_ERRANDS; s++) {
        int ry = 114 + s * 20;
        if (s >= Croft_ErrandSlots()) {
            Text_Draw(10, ry, "Locked", TC_MUTED);
            continue;
        }
        const CroftErrand *e = &gCroftMore.errand[s];
        Text_Pill(6, ry - 2, 186, 15, TC_CHIP_OFF, TC_CHIP_EDGE);
        if (!e->trap) {
            Text_Draw(12, ry, "Free", TC_MUTED);
            Pill(BUILD_X, ry - 2, BUILD_W, "Send", false, TC_WHITE);
            continue;
        }
        Text_DrawFit(12, ry, 100, gMobNames[gTraps[e->trap - 1].species], TC_WHITE);
        u32 left = Croft_ErrandLeft(s);
        if (left) {
            Clock(c, sizeof c, left);
            Text_DrawRight(188, ry, c, TC_MUTED);
        } else {
            Text_DrawRight(188, ry, "Back", TC_GREEN);
            Pill(BUILD_X, ry - 2, BUILD_W, "Collect", true, TC_WHITE);
        }
    }
}

// ------------------------------------------------------------------ decor

static void DrawDecor(void)
{
    char b[56];
    int c = Croft_Comfort();
    snprintf(b, sizeof b, "Comfort %d: rested EXP +%d%%", c, c * CROFT_RESTED_PER_COMFORT);
    Text_Draw(6, 60, b, TC_GOLD);
    if (gPlayer.classId == CLASS_HOMESTEADER) {
        snprintf(b, sizeof b, "Grounds EXP +%d%%", CROFT_HS_EXP_PCT + c * CROFT_HS_EXP_PER_COMFORT);
        Text_Draw(6, 74, b, TC_GREEN);
    }
    for (int s = 0; s < CROFT_DECOR_SLOTS; s++) {
        int x = 10 + (s % 3) * 80, y = 94 + (s / 3) * 40;
        Text_Pill(x, y, 72, 34, TC_CHIP_OFF, TC_CHIP_EDGE);
        int it = Croft_DecorAt(s);
        if (it < 0) {
            Text_DrawCentered(x + 36, y + 11, "Empty", TC_MUTED);
            continue;
        }
        UiSlot_Icon((u8)s, (u16)it, x + 4, y + 9, false);
        Text_DrawFit(x + 22, y + 4, 48, gItems[it].name, Text_RarityColor(gItems[it].rarity));
        int cc = gItems[it].type == ITYPE_CASH ? gCroftComfort[5] : gCroftComfort[gItems[it].rarity < 5 ? gItems[it].rarity : 4];
        snprintf(b, sizeof b, "+%d", cc);
        Text_Draw(x + 22, y + 18, b, TC_GREEN);
    }
}

// ------------------------------------------------------------------ the page

static void Draw(void);
// ------------------------------------------------------------------ pets: the menagerie (companion.h)

static const u8 kRarInk[5] = { TC_WHITE, TC_GREEN, TC_BLUE, TC_GOLD, TC_GOLD };

// a grid of square portraits, 8 x 3 a page: yours in colour, the rest as a silhouette. Tap one:
// its name and where it comes from (and its bonuses when it's yours) under the grid; tap one of yours to have it
// follow you, the one out again to leave it home. The portraits are UI icons (UI_ICON_PET_FIRST + id), sprites in
// the tree icon slots while the tab is open.
#define PET_COLS  8
#define PET_GRID_ROWS 3
#define PET_PER   (PET_COLS * PET_GRID_ROWS)
#define PET_PITCH 30
#define PET_TILE  28
#define PET_X0    9
#define PET_Y0    74
#define PET_LINE_Y 166
static s8 sPetSel = -1;

// the pet on tile n: the library's order, or (the collection from Training) yours first
static int PetAt(int n)
{
    if (!sAway || n >= COMPANION_COUNT)
        return n;
    for (int own = 1; own >= 0; own--)
        for (int i = 0; i < COMPANION_COUNT; i++)
            if (Companion_Owned(i) == own && n-- == 0)
                return i;
    return COMPANION_COUNT;
}

static void PetTileXY(int k, int *x, int *y)
{
    *x = PET_X0 + (k % PET_COLS) * PET_PITCH;
    *y = PET_Y0 + (k / PET_COLS) * PET_PITCH;
}

static void DrawPetLine(void)
{
    // left of the Back pill: the line (y 166..177) cleared and wrote across the pill's top (y 172)
    Text_FillRect(0, PET_LINE_Y, UI_BACKP_X - 2, 12, TC_CLEAR);
    if (sPetSel < 0 || sPetSel >= COMPANION_COUNT)
        return;
    const CompanionDef *d = &gCompanions[sPetSel];
    bool own = Companion_Owned(sPetSel);
    if (!own) {
        Text_DrawFit(6, PET_LINE_Y, UI_BACKP_X - 14, d->where, TC_MUTED);
        return;
    }
    int x = Text_Draw(6, PET_LINE_Y, d->name, kRarInk[d->rarity]);
    if (Companion_Level(sPetSel) > 1) {
        char b[12];
        snprintf(b, sizeof b, "Lv %d", Companion_Level(sPetSel));
        x = Text_Draw(x + 6, PET_LINE_Y, b, TC_WHITE);
    }
    if (x + 8 < UI_BACKP_X - 8)
        Text_DrawFit(x + 8, PET_LINE_Y, UI_BACKP_X - 8 - x - 8, d->where, TC_MUTED);
}

static void DrawPets(void)
{
    char b[56];
    int next = Companion_MilestoneNext();
    if (next)
        snprintf(b, sizeof b, "Pets %d/%d  Bonus at %d", Companion_Count(), COMPANION_COUNT, next);
    else
        snprintf(b, sizeof b, "Pets %d/%d", Companion_Count(), COMPANION_COUNT);
    Text_DrawFit(6, 60, Companion_Active() >= 0 && !sAway ? 140 : 186, b, TC_GOLD);   // (the Care pill beside it)
    int pages = (COMPANION_COUNT + PET_PER - 1) / PET_PER;
    snprintf(b, sizeof b, "%d/%d", sPetPage + 1, pages);
    if (Companion_Active() >= 0 && !sAway)          // Training: the care scene
        Pill(150, 57, 34, "Care", false, TC_GOLD);
    Pill(196, 57, 14, "<", false, TC_WHITE);
    Text_DrawCentered(225, 60, b, TC_MUTED);
    Pill(238, 57, 14, ">", false, TC_WHITE);
    int out = Companion_Active();
    for (int k = 0; k < PET_PER; k++) {
        int id = PetAt(sPetPage * PET_PER + k), x, y;
        PetTileXY(k, &x, &y);
        if (id >= COMPANION_COUNT) {
            SubGfx_TreeIcon((u8)k, 0, 0, 0, TREE_TONE_NORMAL, 0, false);
            continue;
        }
        bool own = Companion_Owned(id);
        u8 edge = id == sPetSel ? TC_WHITE : own ? kRarInk[gCompanions[id].rarity] : TC_CHIP_EDGE;
        Text_Pill(x, y, PET_TILE, PET_TILE, id == out ? TC_CHIP_ON : TC_CHIP_OFF, edge);
        // unscaled: the portrait's art is 24 px in the middle of its 32 px cell
        // (tools/pet_look_2026_12_11.py), so the cell 2 px over each side puts it 2 px inside the 28 px tile
        SubGfx_TreeIconPx((u8)k, (u16)(UI_ICON_PET_FIRST + id), x - 2, y - 2, own ? TREE_TONE_NORMAL : TREE_TONE_SIL,
                          0, 32, true);
    }
    DrawPetLine();
}

static void DrawNests(void)
{
    char b[24];
    for (int s = 0; s < PET_NESTS; s++) {
        int x = NEST_X(s), egg = Nest_Egg(s);
        u32 left = Nest_Left(s);
        Text_Pill(x, NEST_Y, NEST_W, 50, egg >= 0 && !left ? TC_CHIP_ON : TC_CHIP_OFF,
                  egg >= 0 && !left ? TC_GOLD : TC_CHIP_EDGE);
        if (egg < 0) {
            Text_DrawCentered(x + NEST_W / 2, NEST_Y + 19, "Empty", TC_MUTED);
            continue;
        }
        UiSlot_Icon((u8)s, (u16)egg, x + NEST_W / 2 - 8, NEST_Y + 4, false);
        Text_SetSmall(true);
        Text_DrawFit(x + 4, NEST_Y + 23, NEST_W - 8, gItems[egg].name, Text_RarityColor(gItems[egg].rarity));
        Text_SetSmall(false);
        if (left) {
            Clock(b, sizeof b, left);
            Text_DrawCentered(x + NEST_W / 2, NEST_Y + 34, b, TC_MUTED);
        } else {
            Text_DrawCentered(x + NEST_W / 2, NEST_Y + 34, "Hatch", TC_GREEN);
        }
    }
    sEggN = 0;
    for (int i = 0; i < COMPANION_COUNT && sEggN < EGG_MAX; i++)
        if (gCompanions[i].egg != ITEM_NONE && Inv_Count(gCompanions[i].egg))
            sEgg[sEggN++] = gCompanions[i].egg;
    Text_Draw(7, EGG_Y - 16, "Eggs in the bag", TC_GOLD);
    if (!sEggN)
        Text_Draw(7, EGG_Y + 3, "None", TC_MUTED);
    for (int i = 0; i < sEggN; i++) {
        int x = 7 + i * EGG_PITCH;
        Text_Pill(x, EGG_Y, 22, 22, TC_CHIP_OFF, Text_RarityColor(gItems[sEgg[i]].rarity));
        UiSlot_Icon((u8)(PET_NESTS + i), sEgg[i], x + 3, EGG_Y + 3, false);
    }
}

static void TapNests(const UiTouch *t)
{
    char b[64], c[16];
    for (int s = 0; s < PET_NESTS; s++) {
        if (!Ui_In(t->x, t->y, NEST_X(s), NEST_Y, NEST_W, 50) || Nest_Egg(s) < 0)
            continue;
        int id = Nest_Hatch(s);
        if (id >= 0) {
            snprintf(b, sizeof b, "%s hatched", gCompanions[id].name);
            Info(TC_GREEN, b);
            Sfx_Play(SND_QUEST_DONE);
            sPetSel = (s8)id;
            sPetPage = (u8)(id / PET_PER);
            Changed();
        } else {
            Info(TC_MUTED, gItems[Nest_Egg(s)].name);
        }
        Draw();
        return;
    }
    for (int i = 0; i < sEggN; i++) {
        if (!Ui_In(t->x, t->y, 6 + i * EGG_PITCH, EGG_Y - 1, EGG_PITCH, 24))
            continue;
        u16 egg = sEgg[i];
        int s = 0;
        while (s < PET_NESTS && Nest_Egg(s) >= 0)
            s++;
        if (Companion_Owned(Companion_ByEgg(egg))) {
            Info(TC_MUTED, "Already in your menagerie");
        } else if (Nest_Holds(egg)) {
            Info(TC_MUTED, "One is in a nest already");
        } else if (s == PET_NESTS) {
            Info(TC_RED, "Every nest is taken");
        } else if (Nest_Put(s, egg)) {
            Clock(c, sizeof c, Nest_Time(egg));
            snprintf(b, sizeof b, "%s: %s", gItems[egg].name, c);
            Info(TC_GREEN, b);
            Sfx_Play(SND_PICKUP);
            Changed();
        }
        Draw();
        return;
    }
}

static void TapPets(const UiTouch *t)
{
    int pages = (COMPANION_COUNT + PET_PER - 1) / PET_PER;
    if (Companion_Active() >= 0 && !sAway && Ui_In(t->x, t->y, 146, 54, 42, 19)) {
        if (!Life_ToolReady(LIFE_TRAINING)) {       // care needs Training's tool
            char b[40];
            snprintf(b, sizeof b, "Needs a %s", gLifeSkills[LIFE_TRAINING].tool);
            Info(TC_RED, b);
            Draw();
            return;
        }
        Ui_PushPageOver(&gPagePetCare);
        return;
    }
    if (Ui_In(t->x, t->y, 192, 54, 22, 19) || Ui_In(t->x, t->y, 234, 54, 22, 19)) {
        sPetPage = (u8)((sPetPage + (t->x < 220 ? pages - 1 : 1)) % pages);
        Draw();
        return;
    }
    for (int k = 0; k < PET_PER; k++) {
        int id = PetAt(sPetPage * PET_PER + k), x, y;
        PetTileXY(k, &x, &y);
        if (id >= COMPANION_COUNT || !Ui_In(t->x, t->y, x - 1, y - 1, PET_PITCH, PET_PITCH))
            continue;
        char b[56];
        sPetSel = (s8)id;
        if (!Companion_Owned(id)) {
            Info(TC_MUTED, "Not found yet");
        } else if (Companion_Active() == id) {
            Companion_SetActive(-1);
            snprintf(b, sizeof b, "%s stays home", gCompanions[id].name);
            Info(TC_MUTED, b);
        } else {
            Companion_SetActive(id);
            Info(TC_GREEN, gCompanions[id].desc);
        }
        Draw();
        return;
    }
}

static void Draw(void)
{
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    SubGfx_TreeIconsFree();                         // the Pets tab's portraits
    for (int c = 0; c < PET_NESTS + EGG_MAX; c++)   // (12 left the last egg's icon up on the next tab)
        SubGfx_HideCell((u8)c);
    if (sAway) {
        Text_Draw(TAB_X + 2, BTN_Y + 2, "Pet collection", TC_GOLD);
    } else if (Mine() && sPetHouse) {
        Ui_TabPill(TAB_X, BTN_Y, TAB_W, 15, "Pets", !sNests);
        Ui_TabPill(TAB_X + TAB_W + 3, BTN_Y, TAB_W, 15, "Nests", sNests);
    } else if (Mine()) {
        for (int k = 0; k < LEDGER_TABS; k++)
            Ui_TabPill(TAB_X + k * (TAB_W + 3), BTN_Y, TAB_W, 15, kTab[k], sTab == k);
    }
    // the weekly chest is the Vault Chest by the Ledger now (npc vault_chest, tools/croft_house_2026_12_05.py)
    if (!Mine()) {
        DrawDeed();
        return;
    }
    if (sPickMode)
        DrawPick();
    else if (sTab == TAB_BUILD)
        DrawBuild();
    else if (sTab == TAB_HUNT)
        DrawHunt();
    else if (sTab == TAB_YARD)
        DrawYard();
    else if (sTab == TAB_PETS && sNests)
        DrawNests();
    else if (sTab == TAB_PETS)
        DrawPets();
    else
        DrawDecor();
    Text_DrawFit(6, INFO_Y, UI_BACKP_X - 12, sInfo, sInfoInk);
    Ui_BackPill();                                  // last: nothing a tab draws covers it
}

static void Open(void)
{
    SubGfx_Acquire();
    Ui_PagePanel();
    Look();
    sTab = sPetHouse ? TAB_PETS : TAB_BUILD;
    sBuildPage = 0;
    UiSure_Clear();
    sPickMode = PICK_NONE;
    sInfo[0] = 0;
    Draw();
}

static void Close(void)
{
    SubGfx_TreeIconsFree();
    SubGfx_Release();
    if (sDeedLook)
        Text_SetShop(false);
    sDeedLook = false;
    Npc_EndTalk();
}

static void TapDeed(const UiTouch *t)
{
    if (!Ui_In(t->x, t->y, 4, DEED_BTN_Y - 1, 110, 19))
        return;
    if (DeedWhy()) {                                // (the parchment says which)
        Sfx_Play(SND_MENU_CLOSE);
        return;
    }
    if (UiSure_Tap(SURE_DEED)) {
        if (Croft_BuyDeed()) {
            Look();
            Info(TC_GREEN, "The Croft is yours");
            Sfx_Play(SND_QUEST_DONE);
            if (Croft_IsHome())
                Node_Refresh();
            Changed();
            Save_Write();                           // (at once: 250,000 meso)
        } else {
            Info(TC_RED, gPlayer.level < CROFT_DEED_LEVEL ? "Level too low" : "Not enough meso");
        }
    }
    Draw();
}

static bool sCard;          // (beta B62) a material's item card is up (the next tap closes it)

static void TapBuild(const UiTouch *t)
{
    for (int r = 0; r < ROWS_PER; r++) {            // a material icon: its card (name, bag count), like a quest's item
        int k = sBuildPage * ROWS_PER + r, y = ROW_Y0 + r * ROW_H;
        const CroftTier *ct = k < CROFT_KIND_COUNT ? Croft_Next((u8)k) : NULL;
        for (int i = 0; ct && i < 3; i++) {
            int it = FindHash(gItemHash, ITEM_COUNT, ct->item[i]);
            if (it >= 0 && Ui_In(t->x, t->y, 6 + i * 48 - 2, y + 9, 46, 20)) {
                UiTip_Show((u16)it, 6 + i * 48, y + 9, 20, 44, -1, 0);
                return;
            }
        }
    }
    if (Ui_In(t->x, t->y, BUILD_X, BTN_Y - 1, BUILD_W, 18)) {
        sBuildPage = (u8)((sBuildPage + 1) % BuildPages());
        UiSure_Clear();
        Draw();
        return;
    }
    for (int r = 0; r < ROWS_PER; r++) {
        int k = sBuildPage * ROWS_PER + r, y = ROW_Y0 + r * ROW_H;
        if (k >= CROFT_KIND_COUNT || !Croft_Next((u8)k) || !Ui_In(t->x, t->y, BUILD_X, y + 4, BUILD_W, 19))
            continue;
        if (UiSure_Tap((u32)k)) {
            if (Croft_Build((u8)k)) {
                char b[48];
                snprintf(b, sizeof b, "%s: tier %d built", gCroftKindName[k], Croft_Tier((u8)k));
                Info(TC_GREEN, b);
                Sfx_Play(SND_QUEST_DONE);
                if (Croft_IsHome() && (k == CROFT_BEDS || k == CROFT_NODES))
                    Node_Refresh();                 // the new bed / harvest kind shows now
                if (Croft_IsHome() && k == CROFT_DUMMY)
                    Dps_OnMapChange();              // the dummy stands up now
                Changed();
            } else {
                Info(TC_RED, "Missing materials or meso");
            }
        }
        Draw();
        return;
    }
}

static void TapPick(const UiTouch *t)
{
    int pages = (sPickN + PICK_ROWS - 1) / PICK_ROWS;
    if (pages > 1 && Ui_In(t->x, t->y, BUILD_X, 76, BUILD_W, 19)) {
        sPickPage = (u8)((sPickPage + 1) % pages);
        Draw();
        return;
    }
    if (sPickMode == PICK_CREATURE && Ui_In(t->x, t->y, BUILD_X, 96, BUILD_W, 19)) {
        sHours = (u8)((sHours + 1) % 3);
        Draw();
        return;
    }
    if (Ui_In(t->x, t->y, BUILD_X, 116, BUILD_W, 19)) {
        sPickMode = PICK_NONE;
        Draw();
        return;
    }
    for (int r = 0; r < PICK_ROWS; r++) {
        int i = sPickPage * PICK_ROWS + r;
        if (i >= sPickN || !Ui_In(t->x, t->y, 6, 78 + r * SLOT_H - 3, 186, 17))
            continue;
        char b[56];
        if (sPickMode == PICK_MOB) {
            MobId sp = (MobId)sPick[i];
            if (Croft_MobAt(sPickSlot) == (int)sp) {
                sPickMode = PICK_NONE;
            } else if (Croft_SetMob(sPickSlot, sp)) {
                snprintf(b, sizeof b, "%s moves into the grounds", gMobNames[sp]);
                Info(TC_GREEN, b);
                sPickMode = PICK_NONE;
                Changed();
            } else {
                Info(TC_RED, gPlayer.meso < Croft_SwapCost() ? "Not enough meso" : "Already in the grounds");
            }
        } else if (sPickMode == PICK_CREATURE) {
            if (Croft_SendErrand(sPickSlot, sPick[i], kHours[sHours])) {
                snprintf(b, sizeof b, "%s goes foraging (%u h)", gMobNames[gTraps[sPick[i]].species], kHours[sHours]);
                Info(TC_GREEN, b);
                sPickMode = PICK_NONE;
                Changed();
            } else {
                Info(TC_RED, "Already out foraging");
            }
        } else {
            u16 it = sPick[i];
            if (Croft_Place(sPickSlot, it)) {
                snprintf(b, sizeof b, "%s placed", gItems[it].name);
                Info(TC_GREEN, b);
                sPickMode = PICK_NONE;
                Changed();
            }
        }
        Draw();
        return;
    }
}

static void TapHunt(const UiTouch *t)
{
    for (int s = 0; s < Croft_MobSlots() && s < CROFT_MOBS; s++)
        if (Ui_In(t->x, t->y, 22, SLOT_Y0 + s * SLOT_H - 3, 170, 17)) {
            sPickSlot = (u8)s;
            BuildPick(PICK_MOB);
            Draw();
            return;
        }
    if (Croft_LureLeft())
        return;
    for (int l = 0; l < CROFT_LURES; l++)
        if (Ui_In(t->x, t->y, 6 + l * 82, LURE_Y + 11, 78, 19)) {
            if (UiSure_Tap(10 + (u32)l)) {
                if (Croft_BuyLure(l)) {
                    char b[48];
                    snprintf(b, sizeof b, "%s: 30 minutes", gCroftLures[l].name);
                    Info(TC_GREEN, b);
                    Sfx_Play(SND_QUEST_ACCEPT);
                    Changed();
                } else {
                    Info(TC_RED, "Not enough meso");
                }
            }
            Draw();
            return;
        }
}

static void TapYard(const UiTouch *t)
{
    char b[48];
    if (Croft_Tier(CROFT_LIVESTOCK) && Ui_In(t->x, t->y, BUILD_X, 74, BUILD_W, 18)) {
        int n = Croft_StockCollect();
        if (n) {
            snprintf(b, sizeof b, "Collected %d", n);
            Info(TC_GREEN, b);
            Sfx_Play(SND_PICKUP);
            Changed();
        }
        Draw();
        return;
    }
    for (int s = 0; s < Croft_ErrandSlots() && s < CROFT_ERRANDS; s++) {
        int ry = 114 + s * 20;
        if (!Ui_In(t->x, t->y, BUILD_X, ry - 3, BUILD_W, 18))
            continue;
        if (!gCroftMore.errand[s].trap) {
            sPickSlot = (u8)s;
            BuildPick(PICK_CREATURE);
        } else if (!Croft_ErrandLeft(s)) {
            int n = Croft_ErrandCollect(s);
            snprintf(b, sizeof b, "Brought back %d items", n);
            Info(TC_GREEN, b);
            Sfx_Play(SND_PICKUP);
            Changed();
        }
        Draw();
        return;
    }
}

static void TapDecor(const UiTouch *t)
{
    for (int s = 0; s < CROFT_DECOR_SLOTS; s++) {
        int x = 10 + (s % 3) * 80, y = 94 + (s / 3) * 40;
        if (!Ui_In(t->x, t->y, x, y, 72, 34))
            continue;
        if (Croft_DecorAt(s) >= 0 && UiTip_Tap(t, (u16)Croft_DecorAt(s), x + 2, y + 7, 20, 20, 44))
            return;                                 // its icon: the tooltip (the rest of the tile takes it down)
        if (Croft_DecorAt(s) >= 0) {
            if (Croft_Unplace(s)) {
                Info(TC_WHITE, "Back in the bag");
                Changed();
            } else {
                Info(TC_RED, "No room in the bag");
            }
        } else {
            sPickSlot = (u8)s;
            BuildPick(PICK_DECOR);
        }
        Draw();
        return;
    }
}

static void SetTab(int k)
{
    sTab = (u8)k;
    UiSure_Clear();
    sPickMode = PICK_NONE;
    sInfo[0] = 0;
    Draw();
}

static void Update(const UiTouch *t)
{
    if (sCard) {                                    // the material card: any tap / button closes it
        if (t->down || (gUiKeysDown & (KEY_A | KEY_B))) {
            sCard = false;
            Ui_HideItemCard();
            Draw();
        }
        return;
    }
    if (UiSure_Lapsed())
        Draw();
    if (++sTick >= 60) {                            // clocks (errands, the lure) tick on screen
        sTick = 0;
        if (Mine() && !sPickMode && (sTab == TAB_YARD || (sPetHouse && sNests) || (sTab == TAB_HUNT && Croft_LureLeft())))
            Draw();
    }
    if (Mine() && !sPickMode && !sPetHouse) {   // menu mode: Left / Right turn the tabs
        int k = Ui_NavTab(gUiNav, sTab, LEDGER_TABS);
        if (k >= 0) {
            SetTab(k);
            return;
        }
    }
    if (Mine() && sPetHouse && !sAway) {     // Pets | Nests
        int k = Ui_NavTab(gUiNav, sNests, 2);
        for (int i = 0; t->down && i < 2; i++)
            if (Ui_In(t->x, t->y, TAB_X + i * (TAB_W + 3), BTN_Y - 1, TAB_W, 18))
                k = i;
        if (k >= 0) {
            sNests = k;
            sInfo[0] = 0;
            Draw();
            return;
        }
    }
    if (!t->down)
        return;
    if (Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (!Mine()) {
        TapDeed(t);
        return;
    }
    for (int k = 0; k < (sPetHouse ? 0 : LEDGER_TABS); k++)
        if (Ui_In(t->x, t->y, TAB_X + k * (TAB_W + 3), BTN_Y - 1, TAB_W, 18)) {
            if (sTab != k || sPickMode)
                SetTab(k);
            return;
        }
    if (sPickMode)
        TapPick(t);
    else if (sTab == TAB_BUILD)
        TapBuild(t);
    else if (sTab == TAB_HUNT)
        TapHunt(t);
    else if (sTab == TAB_YARD)
        TapYard(t);
    else if (sTab == TAB_PETS && sNests)
        TapNests(t);
    else if (sTab == TAB_PETS)
        TapPets(t);
    else
        TapDecor(t);
}

static bool Back(void)                              // the material card (Update closes it), then a pick list
{
    if (sCard || !sPickMode)
        return sCard;
    sPickMode = PICK_NONE;
    Draw();
    return true;
}

const UiPageDef gPageCroft = { Open, Update, Close, Back, false };

// the Croft Ledger (petHouse false) or the Pet House (true: the Pets tab alone), npc.c
void UiCroft_Open(bool petHouse)
{
    sPetHouse = petHouse;
    sNests = sAway = false;
    Ui_PushPage(&gPageCroft);
}

void UiCroft_OpenPets(void)
{
    if (Ui_PushedOver()) {                          // the care scene opened from the Pet House: back to it
        Ui_PopPage();
        return;
    }
    sPetHouse = sAway = true;
    sNests = false;
    Ui_PushPageOver(&gPageCroft);
}

// test mode croft=1 (dungeon.c): the Pet House (was the ledger's Pets tab)
void UiCroft_TestPets(void)
{
    UiCroft_Open(true);
}
