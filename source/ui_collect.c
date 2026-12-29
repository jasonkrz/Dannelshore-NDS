// The Journal's Log tab: all gear and cosmetics,
// collected or not, in groups: Sets, Slots (weapons by type, then each slot, cosmetics), Zones (their featured gear;
// the dungeons' own loot), Foes (what each can drop). Mine: only what your class can wear. Zones and foes are listed
// once you've been there / met them, as on the map and in the Bestiary.
//
//   in the Journal's open book (ui_book.h): the groups on the left leaf, "n/m" collected; the picked
//   one's pieces on the right, those not found as a shadow; under them the picked piece, how often it was found and where
//   it comes from.
//
// the Mine chip is a filter now: Near (this class, gear near this level), Mine
// (this class), All (every class, sets grouped by class). Each row leads with its level; a set's card says its class,
// levels and zone. What every redraw used to scan (a set complete, Store all's count, a piece's sources) is worked out
// once when the list or the pick changes.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "collect.h"
#include "life.h"
#include "drops.h"
#include "inventory.h"
#include "loadout.h"
#include "npc.h"
#include "player.h"
#include "quest.h"
#include "shop.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_book.h"
#include "ui_collect.h"
#include "ui_keys.h"
#include "ui_parts.h"
#include "ui_scroll.h"
#include "ui_slots.h"
#include "wardrobe.h"
#include "world.h"
#include "gen/assets.h"
#include "gen/tables.h"
#include "gen/wardrobe_gen.h"

#define COLS      6                      // the Log's pieces on the right leaf
#define GROWS     3
#define PER       (COLS * GROWS)
#define STEP      19
#define GRID_X    (LEAF_X + 1)
#define GRID_Y    79
#define INFO_Y    137
#define LOG_CELL  4

enum { MODE_SETS, MODE_SLOTS, MODE_ZONES, MODE_FOES, MODE_COUNT };      // the Log's
#define MODE_REWARDS MODE_ZONES                                          // the Wardrobe's: Sets, Slots, Rewards
static const char *const kMode[MODE_COUNT] = { "Sets", "Slots", "Zones", "Foes" };

// a Slots group: a weapon type, then SLOT_KEY + a slot (rings as one), then the cosmetics
#define SLOT_KEY  0x100
#define COSMETICS 0x200
#define TOOLS     0x201                                 // the life skill tools' group
#define DUNGEON   0x4000            // a Zones group: a dungeon, else a level

typedef struct { u16 key, got, all; u8 lv; } Group;     // lv: the lowest piece shown
#define GROUP_MAX 448
#define ITEM_MAX  512
static Group *sGroup;              // (both lists are in RAM only while the tab is up: UiCollect_Open / Close)
static u16 sGroups;
static bool sTable;                 // the numbers' table is up (collect.c)
static u16 *sItem;                  // the picked group's pieces
static u16 sItems;
static u16 sPage;
static u16 sPick = ITEM_NONE;       // the tapped piece
static u8 sMode;
enum { FIL_NEAR, FIL_MINE, FIL_ALL, FIL_COUNT };
static const char *const kFil[FIL_COUNT] = { "Near", "Mine", "All" };
static u8 sFil;                     // Near by default
#define NEAR_BELOW 15               // Near: gear from 15 levels under to 10 over the hero's
#define NEAR_ABOVE 10

// a set's facts, worked out with the list (Build)
#define ZONE_NONE 0xFFFF
typedef struct { u8 lo, hi; u16 cls, zone; u32 all, kept; } SetInfo;
static SetInfo *sSet;
static int sStoreN = -1;            // Store all's count (-1: not counted yet)
static bool sWard;                  // the Wardrobe (gPageWardrobe) instead of the Log: what is kept, not what was found
#define SURE_STORE 1                // UiSure: its Store was tapped once
static u16 sTop[2][MODE_COUNT], sSelOf[2][MODE_COUNT];      // each mode's place in its list (the Log, the Wardrobe)
static UiScroll sList = BOOK_LIST;

// ------------------------------------------------------------------ groups

static bool Has(u16 item) { return sWard ? Wardrobe_Has(item) : Collect_Has(item); }

// ------------------------------------------------------------------ the Wardrobe's search
// (Meso" it
// should show all gear with meso lines, or with it in the name"). The spyglass by the tabs opens a panel over the
// list: Text (a piece's name, its stat lines, its set and the set's bonus lines, its slot), Stat, Gear, Level, Show
// (kept / missing). The lists and counts show only what matches until it is cleared.
static const u8 kSlots[] = { SLOT_CAP, SLOT_COAT, SLOT_PANTS, SLOT_SHOES, SLOT_GLOVES, SLOT_CAPE, SLOT_SHIELD,
                             SLOT_SHOULDER, SLOT_BELT, SLOT_PENDANT, SLOT_EARRINGS, SLOT_RING1, SLOT_MEDAL,
                             SLOT_FACE_ACC, SLOT_EYE_ACC };
#define GEAR_WEAPON 0                                   // Gear's options: Weapon, the slots, Cosmetics
#define GEAR_COSM   (1 + (int)sizeof kSlots)
#define GEAR_TOOLS  (GEAR_COSM + 1)                     // the life skill tools
#define GEAR_N      (GEAR_TOOLS + 1)
static const u8 kStats[] = { STAT_STR, STAT_DEX, STAT_INT, STAT_LUK, STAT_MAX_HP, STAT_MAX_MP, STAT_WATK, STAT_MATK,
                             STAT_WDEF, STAT_MDEF, STAT_ACC, STAT_EVA, STAT_CRIT_RATE, STAT_BOSS_PCT, STAT_SPEED,
                             STAT_JUMP, STAT_EXP_RATE, STAT_DROP_RATE, STAT_MESO_RATE };
#define LV_BUCKETS 16                                   // Level: Any, 0-9, 10-19 ... 140-149, 150+
static const char *const kHave[3] = { "All", "Kept", "Missing" };
static bool sTyping;                // the search's keyboard is up
static UiKeys sKeys;
static char sText[17];
static s8 sFStat = -1, sFGear = -1; // index into kStats / the Gear options, -1 any
static u8 sFLv, sFHave;             // 0 = any

static bool Filtering(void) { return sText[0] || sFStat >= 0 || sFGear >= 0 || sFLv || sFHave; }

static bool HasText(const char *s, const char *q)      // q in s, any case
{
    if (!s)
        return false;
    for (; *s; s++) {
        int i = 0;
        while (q[i] && s[i] && tolower((unsigned char)s[i]) == tolower((unsigned char)q[i]))
            i++;
        if (!q[i])
            return true;
    }
    return false;
}

static bool ModsHave(const StatMod *m, int n, int stat, const char *q)
{
    for (int i = 0; i < n; i++)
        if (stat >= 0 ? m[i].stat == stat : HasText(gStatLabel[m[i].stat], q))
            return true;
    return false;
}

static bool LinesHave(u16 item, int stat, const char *q)       // its own stat lines, then its set's bonus lines
{
    const ItemData *d = &gItems[item];
    if (ModsHave(d->mods, d->modCount, stat, q))
        return true;
    if (d->set < SET_COUNT)
        for (int t = 0; t < gSets[d->set].tierCount; t++)
            if (ModsHave(gSets[d->set].tierMods[t], gSets[d->set].tierModCount[t], stat, q))
                return true;
    return false;
}

static bool Wanted(u16 item)
{
    if (!sWard || !Filtering())
        return true;
    const ItemData *d = &gItems[item];
    if (sFStat >= 0 && !LinesHave(item, kStats[sFStat], NULL))
        return false;
    if (sFGear >= 0) {
        u8 s = d->slot == SLOT_RING2 ? SLOT_RING1 : d->slot;
        bool tool = Life_ToolSkill(item) >= 0;
        if (sFGear == GEAR_TOOLS ? !tool : tool ? true
            : sFGear == GEAR_COSM ? d->type != ITYPE_CASH
            : sFGear == GEAR_WEAPON ? s != SLOT_WEAPON || d->type == ITYPE_CASH : s != kSlots[sFGear - 1])
            return false;
    }
    if (sFLv && (sFLv < LV_BUCKETS - 1 ? d->reqLevel / 10 != sFLv - 1 : d->reqLevel < (LV_BUCKETS - 2) * 10))
        return false;
    if (sFHave && Has(item) != (sFHave == 1))
        return false;
    if (sText[0]) {
        bool hit = HasText(d->name, sText) || LinesHave(item, -1, sText) ||
                   (d->set < SET_COUNT && HasText(gSets[d->set].name, sText)) ||
                   HasText(Life_ToolSkill(item) >= 0 ? "Tool" : d->type == ITYPE_CASH ? "Cosmetic" : d->slot == SLOT_WEAPON ? gWeaponTypes[d->weaponType].name
                                                                                    : gSlotInfo[d->slot].name, sText);
        if (!hit)
            return false;
    }
    return true;
}

static bool Shown(u16 item)
{
    if (!Wanted(item))
        return false;
    if (sWard && (!Wardrobe_Storable(item) || (sMode == MODE_SETS && !Wardrobe_Counted(item))))
        return false;
    if (item >= ITEM_COUNT || !Collect_Logged(item))
        return false;
    if (sFil != FIL_ALL && Life_ToolSkill(item) < 0 &&      // (a life skill tool: every class's)
        !((Player_ItemClassMask(item) >> gPlayer.classId) & 1))
        return false;
    int lv = gItems[item].reqLevel, pl = gPlayer.level;
    return sFil != FIL_NEAR || gItems[item].type != ITYPE_EQUIP || (lv <= pl + NEAR_ABOVE && lv + NEAR_BELOW >= pl);
}

// The classes a set is for, past those who wear anything (Beginner, Homesteader, the Mob)
static u16 Named(u16 m)
{
    return (u16)(m & ~((1u << CLASS_BEGINNER) | (1u << CLASS_HOMESTEADER) | (1u << CLASS_MOB)));
}

static int Bits(u32 m)
{
    int n = 0;
    for (; m; m &= m - 1)
        n++;
    return n;
}

static int ClassRank(u8 set)        // All's order: each class's sets, then the shared ones, then anyone's
{
    u16 m = Named(sSet[set].cls);
    int n = Bits(m);
    if (n == 1)
        for (int c = 0; c < CLASS_COUNT; c++)
            if (m & (1u << c))
                return c;
    return n && n < 4 ? CLASS_COUNT : CLASS_COUNT + 1;
}

static void ClassName(u8 set, char *b, int cap)
{
    u16 m = Named(sSet[set].cls);
    int n = Bits(m), k = 0;
    if (!n || n >= 4) {
        snprintf(b, cap, "Any class");
        return;
    }
    b[0] = 0;
    for (int c = 0; c < CLASS_COUNT; c++)
        if (m & (1u << c))
            k += snprintf(b + k, cap > k ? cap - k : 0, "%s%s", k ? "/" : "", n == 1 ? gClasses[c].name : gClasses[c].shortName);
}

static void BuildSets(void)         // levels, classes, zone; and (the Wardrobe) the slots covered and kept
{
    for (int s = 0; s < SET_COUNT; s++)
        sSet[s] = (SetInfo){ 0xFF, 0, 0, ZONE_NONE, 0, 0 };
    for (int i = 0; i < ITEM_COUNT; i++) {
        const ItemData *d = &gItems[i];
        if (d->type != ITYPE_EQUIP || d->set >= SET_COUNT)
            continue;
        SetInfo *si = &sSet[d->set];
        if (d->reqLevel < si->lo)
            si->lo = d->reqLevel;
        if (d->reqLevel > si->hi)
            si->hi = d->reqLevel;
        si->cls |= Player_ItemClassMask((u16)i);
        if (sWard && Wardrobe_Counted((u16)i)) {
            u32 b = BIT(d->slot == SLOT_RING2 ? SLOT_RING1 : d->slot);
            si->all |= b;
            if (Wardrobe_Has((u16)i))
                si->kept |= b;
        }
    }
    for (int l = 0; l < LEVEL_COUNT; l++) {            // the zone that features it (the lowest), else a dungeon
        if (gLevels[l].dungeon != 0xFF)
            continue;
        for (int k = 0; k < gZoneLoot[l].gearCount; k++) {
            u8 s = gItems[gZoneGear[gZoneLoot[l].gearFirst + k]].set;
            if (s < SET_COUNT && (sSet[s].zone == ZONE_NONE || gZoneLoot[l].gearLo < gZoneLoot[sSet[s].zone].gearLo))
                sSet[s].zone = (u16)l;
        }
    }
    for (int dg = 0; dg < DUNGEON_COUNT; dg++) {
        const DungeonDef *d = &gDungeons[dg];
        for (int k = 0; k < d->exCount + d->rareCount; k++) {
            u16 it = k < d->exCount ? gDungeonExclusive[d->exFirst + k].item : gDungeonRare[d->rareFirst + k - d->exCount];
            u8 s = it < ITEM_COUNT ? gItems[it].set : 0xFF;
            if (s < SET_COUNT && sSet[s].zone == ZONE_NONE)
                sSet[s].zone = (u16)(DUNGEON | dg);
        }
    }
}

static bool SetDone(u8 set) { return sSet && set < SET_COUNT ? sSet[set].all && sSet[set].all == sSet[set].kept : Wardrobe_SetDone(set); }

static u16 SlotKey(u16 item)
{
    const ItemData *d = &gItems[item];
    if (Life_ToolSkill(item) >= 0)
        return TOOLS;
    if (d->type == ITYPE_CASH)
        return COSMETICS;
    if (d->slot == SLOT_WEAPON)
        return d->weaponType;
    return (u16)(SLOT_KEY + (d->slot == SLOT_RING2 ? SLOT_RING1 : d->slot));
}

static void Add(u16 key)
{
    if (sGroups < GROUP_MAX)
        sGroup[sGroups++] = (Group){ key, 0, 0, 0xFF };
}

static Group *Find(u16 key)
{
    for (int g = 0; g < sGroups; g++)
        if (sGroup[g].key == key)
            return &sGroup[g];
    return NULL;
}

static void Count(Group *g, u16 item)
{
    if (g && Shown(item)) {
        g->all++;
        g->got = (u16)(g->got + Has(item));
        if (gItems[item].reqLevel < g->lv)
            g->lv = gItems[item].reqLevel;
    }
}

static const char *GroupName(u16 key)
{
    switch (sMode) {
    case MODE_SETS:  return gSets[key].name;
    case MODE_ZONES: return key & DUNGEON ? gDungeons[key & ~DUNGEON].name : gLevels[key].name;
    case MODE_FOES:  return gMobNames[key];
    default:
        return key == TOOLS ? "Life tools" : key == COSMETICS ? "Cosmetics" : key >= SLOT_KEY ? gSlotInfo[key - SLOT_KEY].name : gWeaponTypes[key].name;
    }
}

static int GroupLevel(u16 key)              // the list's order
{
    switch (sMode) {
    case MODE_SETS:  return sSet[key].lo == 0xFF ? 0 : sSet[key].lo;
    case MODE_ZONES: return key & DUNGEON ? gDungeons[key & ~DUNGEON].lootLo : gZoneLoot[key].gearLo;
    case MODE_FOES:  return gMobStats[key].level;
    }
    return 0;
}

static void Build(void)
{
    sGroups = 0;
    sStoreN = -1;
    if (!sGroup)
        return;
    if (sMode == MODE_SETS) {
        BuildSets();
        for (int s = 0; s < SET_COUNT; s++)
            Add((u16)s);
        for (int i = 0; i < ITEM_COUNT; i++)
            if (gItems[i].type == ITYPE_EQUIP && gItems[i].set < SET_COUNT)
                Count(&sGroup[gItems[i].set], (u16)i);
    } else if (sMode == MODE_SLOTS) {
        for (int w = 1; w < WEAPON_TYPE_COUNT; w++)
            Add((u16)w);
        for (u32 k = 0; k < sizeof kSlots; k++)
            Add((u16)(SLOT_KEY + kSlots[k]));
        Add(COSMETICS);
        Add(TOOLS);
        for (int i = 0; i < ITEM_COUNT; i++)
            if (Collect_Kind((u16)i))
                Count(Find(SlotKey((u16)i)), (u16)i);
    } else if (sWard) {
        ;                                           // Rewards: no list
    } else if (sMode == MODE_ZONES) {
        for (int d = 0; d < DUNGEON_COUNT; d++) {
            if (!World_Visited(gDungeons[d].entrance))
                continue;
            Add((u16)(DUNGEON | d));
            Group *g = &sGroup[sGroups - 1];
            for (int i = 0; i < gDungeons[d].exCount; i++)
                Count(g, gDungeonExclusive[gDungeons[d].exFirst + i].item);
            for (int i = 0; i < gDungeons[d].rareCount; i++)
                Count(g, gDungeonRare[gDungeons[d].rareFirst + i]);
        }
        for (int l = 0; l < LEVEL_COUNT; l++) {
            if (!gZoneLoot[l].gearCount || gLevels[l].dungeon != 0xFF || !World_Visited((u32)l))
                continue;
            Add((u16)l);
            for (int i = 0; i < gZoneLoot[l].gearCount; i++)
                Count(&sGroup[sGroups - 1], gZoneGear[gZoneLoot[l].gearFirst + i]);
        }
    } else {
        for (int m = 0; m < MOB_SPECIES_COUNT && sGroups < GROUP_MAX; m++) {
            if (!Bestiary_Seen((MobId)m))
                continue;
            Add((u16)m);
            for (int i = 0; i < gMobDrops[m].listCount; i++)
                Count(&sGroup[sGroups - 1], gMobDropList[gMobDrops[m].listFirst + i]);
        }
    }
    int n = 0;                                      // the groups with nothing to show go
    for (int g = 0; g < sGroups; g++)
        if (sGroup[g].all)
            sGroup[n++] = sGroup[g];
    sGroups = (u16)n;
    if (sMode != MODE_SLOTS) {                      // by level (All's sets: by class, then level)
        static u16 lv[GROUP_MAX];
        bool byClass = sMode == MODE_SETS && sFil == FIL_ALL;
        for (int g = 0; g < n; g++)
            lv[g] = (u16)((byClass ? ClassRank((u8)sGroup[g].key) << 8 : 0) |
                          ((sMode == MODE_SETS ? sGroup[g].lv : GroupLevel(sGroup[g].key)) & 0xFF));
        for (int i = 1; i < n; i++) {
            Group v = sGroup[i];
            u16 l = lv[i];
            int j = i - 1;
            for (; j >= 0 && lv[j] > l; j--) {
                sGroup[j + 1] = sGroup[j];
                lv[j + 1] = lv[j];
            }
            sGroup[j + 1] = v;
            lv[j + 1] = l;
        }
    }
    sList.count = sGroups;
    sList.sel = sSelOf[sWard][sMode];
    sList.top = sTop[sWard][sMode];
    UiScroll_Clamp(&sList);
}

static int Rank(u16 item) { return gItems[item].reqLevel * 8 + gItems[item].rarity; }

static void PutItem(u16 item)                       // in order: level, then rarity
{
    if (!Shown(item) || sItems >= ITEM_MAX)
        return;
    for (int i = 0; i < sItems; i++)
        if (sItem[i] == item)
            return;
    int key = Rank(item), j = sItems;
    while (j > 0 && Rank(sItem[j - 1]) > key) {
        sItem[j] = sItem[j - 1];
        j--;
    }
    sItem[j] = item;
    sItems++;
}

static void BuildItems(void)
{
    sItems = 0;
    sPage = 0;
    sPick = ITEM_NONE;
    if (sList.sel >= sGroups || !sItem)
        return;
    u16 key = sGroup[sList.sel].key;
    if (sMode == MODE_FOES) {
        for (int i = 0; i < gMobDrops[key].listCount; i++)
            PutItem(gMobDropList[gMobDrops[key].listFirst + i]);
    } else if (sMode == MODE_ZONES && (key & DUNGEON)) {
        const DungeonDef *d = &gDungeons[key & ~DUNGEON];
        for (int i = 0; i < d->exCount; i++)
            PutItem(gDungeonExclusive[d->exFirst + i].item);
        for (int i = 0; i < d->rareCount; i++)
            PutItem(gDungeonRare[d->rareFirst + i]);
    } else if (sMode == MODE_ZONES) {
        for (int i = 0; i < gZoneLoot[key].gearCount; i++)
            PutItem(gZoneGear[gZoneLoot[key].gearFirst + i]);
    } else {
        for (int i = 0; i < ITEM_COUNT; i++) {
            u8 type = gItems[i].type;
            if (!Collect_Kind((u16)i))
                continue;
            if (sMode == MODE_SETS ? type == ITYPE_EQUIP && gItems[i].set == key : SlotKey((u16)i) == key)
                PutItem((u16)i);
        }
    }
}

// ------------------------------------------------------------------ where a piece comes from

#define SRC_LINES 3
static char sSrc[SRC_LINES][64];
static int sSrcN;

static void Src(const char *what, const char *name, int more)
{
    if (sSrcN >= SRC_LINES)
        return;
    char m[16] = "";
    if (more > 0)
        snprintf(m, sizeof m, " +%d", more);
    snprintf(sSrc[sSrcN++], sizeof sSrc[0], "%s%.46s%s", what, name, m);
}

static u16 sSrcOf = ITEM_NONE;     // the piece sSrc is for

static void Sources(u16 item)
{
    char b[48];
    if (item == sSrcOf)
        return;
    sSrcOf = item;
    const ItemData *d = &gItems[item];
    sSrcN = 0;
    int n = 0, first = -1;
    for (int m = 0; m < MOB_SPECIES_COUNT; m++)             // a monster's own list
        if (Drops_ListIndex((MobId)m, item) >= 0) {
            if (first < 0 || (!Bestiary_Seen((MobId)first) && Bestiary_Seen((MobId)m)))
                first = m;
            n++;
        }
    if (n) {
        if (gPlayer.mobKills[first])
            snprintf(b, sizeof b, "%s (%lu kills)", gMobNames[first], (unsigned long)gPlayer.mobKills[first]);
        else
            snprintf(b, sizeof b, "%s", Bestiary_Known((MobId)first) ? gMobNames[first] : "???");
        Src("", b, n - 1);
    }
    n = 0;
    for (int k = 0; k < DUNGEON_COUNT; k++) {               // a dungeon's chest
        bool has = false;
        for (int i = 0; i < gDungeons[k].exCount; i++)
            has |= gDungeonExclusive[gDungeons[k].exFirst + i].item == item;
        for (int i = 0; i < gDungeons[k].rareCount; i++)
            has |= gDungeonRare[gDungeons[k].rareFirst + i] == item;
        if (has && !n++)
            first = k;
    }
    if (n)
        Src("\x81 ", gDungeons[first].name, n - 1);
    n = 0;
    for (int l = 0; l < LEVEL_COUNT; l++) {                 // a zone's featured gear
        if (gLevels[l].dungeon != 0xFF)
            continue;
        bool has = false;
        for (int i = 0; i < gZoneLoot[l].gearCount && !has; i++)
            has = gZoneGear[gZoneLoot[l].gearFirst + i] == item;
        if (!has)
            continue;
        if (!n || (!World_Visited((u32)first) && World_Visited((u32)l)))
            first = l;
        n++;
    }
    if (n)
        Src("\x81 ", World_Visited((u32)first) ? gLevels[first].name : "???", n - 1);
    for (int q = 0; q < QUEST_COUNT && sSrcN < SRC_LINES; q++) {    // a quest's reward
        const QuestDef *qd = &gQuests[q];
        bool has = false;
        for (int i = 0; i < qd->rewCount; i++)
            has |= gQuestRewards[qd->rewFirst + i].item == item;
        for (int i = 0; i < qd->pickCount; i++)
            has |= gQuestRewards[qd->pickFirst + i].item == item;
        if (has) {
            Src("Quest: ", gQuest.state[q] != QS_NONE || Quest_Available(q) ? qd->name : "???", 0);
            break;
        }
    }
    for (int i = 0; i < PRIZE_SRC_COUNT; i++)               // a prize machine: which, the event, its days
        if (gPrizeSrc[i].item == item) {
            Src("", gPrizeSrc[i].what, 0);
            Src("", gPrizeSrc[i].when, 0);
            break;
        }
    for (int r = 0; r < RECIPE_COUNT; r++)                  // made at a station
        if (gRecipes[r].out == item) {
            snprintf(b, sizeof b, "%s Lv %u", gLifeSkills[gRecipes[r].skill].name, gRecipes[r].lv);
            Src("", b, 0);
            break;
        }
    n = 0;
    for (int s = 0; s < SHOP_COUNT; s++)                    // a shop's line
        for (int i = 0; i < gShops[s].count; i++)
            if (gShopLines[gShops[s].first + i].item == gItemHash[item]) {
                if (!n++)
                    first = s;
                break;
            }
    if (n)
        Src("", gShops[first].name, n - 1);
    u8 kind = d->set < SET_COUNT ? gSets[d->set].kind : 0xFF;
    if (d->type == ITYPE_EQUIP && !d->dungeonOnly && !d->starter) {    // the gear rolls (drops.c)
        if (kind == 1 || kind == 2)
            snprintf(b, sizeof b, "Bosses Lv %d-%d", d->reqLevel > 5 ? d->reqLevel - 5 : 1, d->reqLevel + 15);
        else
            snprintf(b, sizeof b, "Monsters Lv %d-%d", d->reqLevel > 1 ? d->reqLevel - 1 : 1, d->reqLevel + 6);
        Src("", b, 0);
        if (kind == 0)
            Src("", "The Armorer", 0);
    }
}

// ------------------------------------------------------------------ drawing

// ------------------------------------------------------------------ the Log on the Journal's open book (ui_book.h)

enum { L_MODE = BK_LOG, L_FILTER, L_WARD, L_PAGE };

static int Pages(void) { return sItems ? (sItems + PER - 1) / PER : 1; }
static void CellPos(int c, int *x, int *y) { *x = GRID_X + (c % COLS) * STEP; *y = GRID_Y + (c / COLS) * STEP; }

static void SetCard(u8 set, int y)      // nothing picked: the set's class, levels, where it comes from
{
    char b[56], c[40];
    const SetInfo *si = &sSet[set];
    ClassName(set, c, sizeof c);
    if (si->lo == si->hi)
        snprintf(b, sizeof b, "Lv %u  %s", si->lo, c);
    else
        snprintf(b, sizeof b, "Lv %u-%u  %s", si->lo, si->hi, c);
    Text_DrawEllipsis(LEAF_X, y, LEAF_W, b, PC_INK);
    if (si->zone == ZONE_NONE)
        snprintf(b, sizeof b, "Monsters Lv %u-%u", si->lo > 1 ? si->lo - 1 : 1, si->hi + 6);
    else if (si->zone & DUNGEON)
        snprintf(b, sizeof b, "%.40s", World_Visited(gDungeons[si->zone & ~DUNGEON].entrance) ?
                 gDungeons[si->zone & ~DUNGEON].name : "A dungeon not explored yet");
    else
        snprintf(b, sizeof b, "%.40s", World_Visited(si->zone) ? gLevels[si->zone].name : "A zone not explored yet");
    Text_DrawEllipsis(LEAF_X, y + 8, LEAF_W, b, TC_RARE);
    if (gSets[set].auraName) {
        snprintf(b, sizeof b, "Aura: %s", gSets[set].auraName);
        Text_DrawEllipsis(LEAF_X, y + 16, LEAF_W, b, TC_MUTED);
    }
}

static void DrawLeaf(void)
{
    char b[24];
    if (sList.sel >= sGroups) {
        Text_DrawCentered(LIST_X + LIST_W / 2, 100, "Nothing yet", TC_MUTED);
        return;
    }
    const Group *g = &sGroup[sList.sel];
    const char *gn = GroupName(g->key);
    snprintf(b, sizeof b, "%u/%u", g->got, g->all);
    int cw;
    Text_SetSmall(true);
    cw = Text_Width(b) + 4;
    Text_DrawRight(LEAF_X + LEAF_W + 2, 66, b, g->got >= g->all ? TC_GREEN : TC_MUTED);
    Text_SetSmall(false);
    bool small = Text_Width(gn) > LEAF_W - cw;
    Text_SetSmall(small);
    Text_DrawEllipsis(LEAF_X, small ? 66 : 63, LEAF_W - cw, gn, PC_INK);
    Text_SetSmall(false);
    Text_FillRect(LEAF_X, 76, LEAF_W + 2, 1, PC_FOLD);
    for (int c = 0; c < PER && sPage * PER + c < sItems; c++) {
        int x, y;
        u16 item = sItem[sPage * PER + c];
        CellPos(c, &x, &y);
        if (item == sPick) {
            Text_FillRect(x - 1, y - 1, 18, 18, PC_WAX);
            Text_FillRect(x, y, 16, 16, PC_FOLD);
        }
        if (Has(item))
            SubGfx_SetCell((u8)(LOG_CELL + c), item, x, y, false);
        else
            SubGfx_SetCellGhost((u8)(LOG_CELL + c), gItems[item].icon, x, y);
        Hot_Add(x, y, 16, 16, BK_PIECE, c);
    }
    Hot_Leaves(LEAF_X + LEAF_W - 38, INFO_Y - 1, sPage, Pages(), L_PAGE);
    int y = INFO_Y, room = LEAF_W - (Pages() > 1 ? 42 : 0);
    Text_SetSmall(true);
    if (sPick == ITEM_NONE) {
        snprintf(b, sizeof b, "%u missing", g->all - g->got);
        Text_Draw(LEAF_X, y, g->got >= g->all ? "All found" : b, g->got >= g->all ? TC_GREEN : TC_MUTED);
        if (sMode == MODE_SETS && sSet)
            SetCard((u8)g->key, y + 9);
        Text_SetSmall(false);
        return;
    }
    int drops = Collect_Drops(sPick);
    u8 col = Has(sPick) ? TC_GREEN : TC_MUTED;
    if (Wardrobe_Has(sPick)) {                          // the piece itself: in the Wardrobe, a better one in the bag
        bool up = Wardrobe_UpgradeSlot(sPick) >= 0;
        snprintf(b, sizeof b, Wardrobe_Wearing(sPick) ? "Worn look" : up ? "Better in the bag" : "In the Wardrobe");
        col = up ? TC_GREEN : TC_RARE;
    } else if (drops)
        snprintf(b, sizeof b, drops >= COLLECT_DROPS_MAX ? "%d+ found" : "%d found", drops);
    else
        snprintf(b, sizeof b, "%s", Collect_Has(sPick) ? "Collected" : "Missing");
    Text_DrawEllipsis(LEAF_X, y, room, b, col);
    Text_DrawEllipsis(LEAF_X, y + 8, LEAF_W + 2, gItems[sPick].name, Part_Rarity(gItems[sPick].rarity, true));
    Hot_Add(LEAF_X, y + 7, LEAF_W, 8, BK_ITEM, sPick);
    Sources(sPick);
    for (int i = 0; i < sSrcN && i < 2; i++)
        Text_DrawEllipsis(LEAF_X, y + 16 + i * 8, LEAF_W + 2, sSrc[i], TC_RARE);
    Text_SetSmall(false);
}

void UiCollect_Draw(void)
{
    char b[16], lv[8];
    Book_Head(&sList, kMode[sMode]);
    for (int r = 0; r < ROWS && sList.top + r < sGroups; r++) {
        const Group *g = &sGroup[sList.top + r];
        u8 col = g->got >= g->all ? TC_GREEN : g->got ? PC_INK : TC_MUTED;
        snprintf(b, sizeof b, "%u/%u", g->got, g->all);
        snprintf(lv, sizeof lv, "%d", sMode == MODE_SETS ? g->lv : GroupLevel(g->key));
        Book_Line(&sList, sList.top + r, sMode == MODE_SLOTS ? NULL : lv, GroupName(g->key), col, b, col);
    }
    DrawLeaf();
    Text_SetFlat(false);
    static const u8 kX[MODE_COUNT] = { 3, 29, 57, 87 }, kW[MODE_COUNT] = { 24, 26, 28, 26 };
    for (int m = 0; m < MODE_COUNT; m++)
        Hot_Small(kX[m], BAR_Y, kW[m], kMode[m], m == sMode, 0, L_MODE, m);
    Hot_Small(119, BAR_Y, 28, kFil[sFil], true, sFil == FIL_ALL ? 0 : TC_GREEN, L_FILTER, 0);
    Hot_Small(149, BAR_Y, 44, "Wardrobe", true, 0, L_WARD, 0);
}

u16 UiCollect_Pick(void) { return sPick; }
UiScroll *UiCollect_List(void) { return &sList; }

void UiCollect_Picked(void)
{
    sTop[0][sMode] = sList.top;
    sSelOf[0][sMode] = sList.sel;
    BuildItems();
}

bool UiCollect_Act(const UiHot *h, bool quiet)
{
    if (quiet && h->kind != BK_PIECE)
        return false;
    switch (h->kind) {
    case L_MODE:
        sTop[0][sMode] = sList.top;
        sMode = (u8)h->arg;
        UiCollect_Open();
        return true;
    case L_FILTER:
        sFil = (u8)((sFil + 1) % FIL_COUNT);
        sSelOf[0][sMode] = sTop[0][sMode] = 0;
        UiCollect_Open();
        return true;
    case L_WARD:
        Ui_PushPage(&gPageWardrobe);
        return false;
    case L_PAGE:
        sPage = (u16)((sPage + Pages() + h->arg) % Pages());
        return true;
    case BK_PIECE:
        sPick = sItem[sPage * PER + h->arg];
        return true;
    }
    return false;
}

void UiCollect_Close(void)
{
    free(sGroup);
    free(sItem);
    free(sSet);
    sGroup = NULL;
    sItem = NULL;
    sSet = NULL;
    sSrcOf = ITEM_NONE;
    sGroups = sItems = 0;
    if (sTable)
        Collect_Table(false);
    sTable = false;
}

void UiCollect_Open(void)
{
    if (!sGroup)
        sGroup = malloc(GROUP_MAX * sizeof *sGroup);
    if (!sItem)
        sItem = malloc(ITEM_MAX * sizeof *sItem);
    if (!sSet)
        sSet = malloc(SET_COUNT * sizeof *sSet);
    if (!sTable)
        sTable = Collect_Table(true);
    if (!sGroup || !sItem || !sSet || !sTable)                   // (no memory: an empty list)
        UiCollect_Close();
    Build();
    BuildItems();
}

// ---- the Wardrobe itself
// (tools/quest_art.py). Open: the picked set (or kind of gear) on its shelves, eight pieces at a time, as they are drawn, what isn't kept a
// shadow, and the hero on the stand in it: a set as "Wear set" would dress them, or the piece picked. Drawers: every set or
// kind, a drawer each. Its door from the inside: the rewards, the bag's pieces to put in, the search.
enum { W_OPEN, W_DRAWERS, W_STORE, W_SEARCH, W_REWARDS };
enum { H_BACK, H_MODE, H_FILTER, H_SPY, H_SETS, H_STORE, H_ALL, H_ACT, H_FLIP, H_LEAF, H_PIECE, H_NOTE, H_DRAWER, H_PUT, H_STEP,
       H_CLEAR, H_DONE };
#define WBAR_Y   173
#define SHELF_N  8
#define DRAWERS  6
#define WP_X     98                     // the sheet under the shelves
#define WP_Y     135
#define WP_W     136
#define WP_H     34
#define PUT_COLS 8
#define PUT_N    24                     // the bag's pieces, 8 x 3
#define SRCH_ROWS 5
static u8 sView, sPkPage;
static const char *sWBd;                // the backdrop on the screen
static u32 sShelfSig, sStandSig;        // what the shelves and the stand show: drawn again only as they change
static u16 sPk[INV_CAP * 3];
static u16 sPkN;
static u16 sWTick;

static u8 CurSet(void)                  // the picked group's set (Sets), 0xFF none
{
    return sMode == MODE_SETS && sList.sel < sGroups ? (u8)sGroup[sList.sel].key : 0xFF;
}

enum { ACT_NONE, ACT_STORE, ACT_TAKE, ACT_WEAR, ACT_OFF, ACT_WEARSET, ACT_SETOFF };
static const char *const kAct[] = { "", "Store it", "Take out", "Wear", "Take off", "Wear set", "Take off" };

static int Act1(void)                   // the picked piece: in or out
{
    if (sPick == ITEM_NONE)
        return ACT_NONE;
    return Wardrobe_Has(sPick) ? ACT_TAKE : Wardrobe_InBag(sPick) || Wardrobe_InVault(sPick) ? ACT_STORE : ACT_NONE;
}

static int Act2(void)                   // looks: the picked piece's, else the whole set's
{
    if (sPick != ITEM_NONE && Wardrobe_CanLook(sPick) && CurSet() == 0xFF)
        return Wardrobe_Wearing(sPick) ? ACT_OFF : ACT_WEAR;
    u8 set = CurSet();
    if (set == 0xFF || !SetDone(set))
        return ACT_NONE;
    if (sPick != ITEM_NONE && Wardrobe_CanLook(sPick) && Wardrobe_WearingSet(set) && !Wardrobe_Wearing(sPick))
        return ACT_WEAR;                // (a set with several for a slot: that one instead)
    return Wardrobe_WearingSet(set) ? ACT_SETOFF : ACT_WEARSET;
}

static void PkBuild(void)               // the bag's gear, cosmetics and tools the Wardrobe can keep, one of each
{
    static const u8 kTabs[3] = { ITYPE_EQUIP, ITYPE_CASH, ITYPE_USE };
    sPkN = 0;
    for (int t = 0; t < 3; t++)
        for (int i = 0; i < gInv.capacity[kTabs[t]] && sPkN < (int)(sizeof sPk / sizeof *sPk); i++) {
            u16 it = gInv.slot[kTabs[t]][i].item;
            if (it == ITEM_EMPTY || !Wardrobe_Storable(it) || Collect_Id(it) < 0 ||
                (kTabs[t] == ITYPE_EQUIP && (gInv.enh[i].fav || Loadout_Holds(it, &gInv.enh[i]) >= 0)))   // a favourite isn't offered
                continue;
            bool dup = false;
            for (int k = 0; k < sPkN && !dup; k++)
                dup = sPk[k] == it;
            if (!dup)
                sPk[sPkN++] = it;
        }
    int pages = sPkN ? (sPkN + PUT_N - 1) / PUT_N : 1;
    if (sPkPage >= pages)
        sPkPage = (u8)(pages - 1);
}

// ---- the stand
static u8 LookAt(u16 item) { return gItems[item].slot == SLOT_RING2 ? SLOT_RING1 : gItems[item].slot; }

static void Stand(void)
{
    u16 looks[SLOT_COUNT];
    u8 set = CurSet();
    for (int s = 0; s < SLOT_COUNT; s++)                // a set stands alone, only its pieces kept; else what the hero shows
        looks[s] = set == 0xFF ? Player_ShownItem((u8)s) : ITEM_NONE;
    bool coats = false, pants = false;                  // what the set has
    if (set != 0xFF) {                                  // as Wardrobe_WearSet: the highest piece for a slot
        for (int i = 0; i < ITEM_COUNT; i++) {
            if (gItems[i].type != ITYPE_EQUIP || gItems[i].set != set)
                continue;
            coats |= gItems[i].slot == SLOT_COAT;
            pants |= gItems[i].slot == SLOT_PANTS;
            if (Wardrobe_Has((u16)i)) {
                u8 s = LookAt((u16)i);
                if (looks[s] == ITEM_NONE || gPlayer.cosmetic[s] == i ||
                    (gPlayer.cosmetic[s] != looks[s] && gItems[i].reqLevel > gItems[looks[s]].reqLevel))
                    looks[s] = (u16)i;
            }
        }
    }
    if (sPick != ITEM_NONE && Life_ToolSkill(sPick) < 0 && gSlotInfo[gItems[sPick].slot].visual)
        looks[LookAt(sPick)] = sPick;
    if (sPick != ITEM_NONE && gItems[sPick].slot == SLOT_SHIELD && looks[SLOT_WEAPON] != ITEM_NONE &&
        gWeaponTypes[gItems[looks[SLOT_WEAPON]].weaponType].stand == PANIM_STAND2)
        looks[SLOT_WEAPON] = ITEM_NONE;                 // a shield looked at: not behind a weapon held in both hands
    if (set != 0xFF) {                                  // never bare: the same plain linen where the set has nothing on
        // a set with a coat and no trousers has an overall, but for these two
        u16 c = looks[SLOT_COAT];
        bool whole = c != ITEM_NONE && coats && !pants && c != ITEM_COURIER_S_SHIRT && c != ITEM_WOLFKIN_JERKIN;
        if (c == ITEM_NONE)
            looks[SLOT_COAT] = ITEM_SO_LINEN_SHIRT;
        if (looks[SLOT_PANTS] == ITEM_NONE && !whole)
            looks[SLOT_PANTS] = ITEM_SO_LINEN_TROUSERS;
    }
    u32 sig = 1;
    for (int s = 0; s < SLOT_COUNT; s++)
        sig = sig * 131 + looks[s];
    if (sig == sStandSig)
        return;
    sStandSig = sig;
    SubGfx_PortraitIn(25, 57, looks);
}

static void StandHide(void)
{
    sStandSig = 0;
    SubGfx_Portrait(0, 0, false, false);
}

// ---- the shelves
static int ShelfPages(void) { return sItems ? (sItems + SHELF_N - 1) / SHELF_N : 1; }

static void Shelves(void)
{
    u32 sig = sPage + 1;
    for (int c = 0; c < SHELF_N && sPage * SHELF_N + c < sItems; c++) {
        u16 it = sItem[sPage * SHELF_N + c];
        sig = sig * 8209 + it * 2 + (Has(it) || Wardrobe_InBag(it) || Wardrobe_InVault(it));
    }
    for (int c = 0; c < SHELF_N; c++) {
        int k = sPage * SHELF_N + c, cx = 115 + c % 4 * 34, top = c < 4 ? 66 : 102;
        if (k >= sItems) {
            if (sig != sShelfSig)
                SubGfx_HideCell((u8)c);
            continue;
        }
        u16 it = sItem[k];
        bool has = Has(it), near = !has && (Wardrobe_InBag(it) || Wardrobe_InVault(it));
        if (sig != sShelfSig) {
            SubGfx_SetCellFit((u8)c, it, cx, top + 15, 32);     // (never scaled)
            if (!has && !near)
                SubGfx_CellShadow((u8)c, RGB15(11, 7, 5));
        }
        if (near || (has && Wardrobe_UpgradeSlot(it) >= 0)) {   // waits in the bag or the vault; a better one does: green
            Text_FillRect(cx + 9, top, 6, 6, PC_DARK);
            Text_FillRect(cx + 10, top + 1, 4, 4, TC_GREEN);
        }
        if (it == sPick)
            Text_FillRect(cx - 12, top + 31, 25, 2, TC_GOLD);
        Hot_Add(cx - 17, top - 1, 34, 32, H_PIECE, k);
    }
    sShelfSig = sig;
}

static void Sheet(void)                 // what is picked, else the set
{
    char b[64], c[40];
    int cx = WP_X + 5, y = WP_Y + 3, w = WP_W - 10;
    Part_Paper(WP_X, WP_Y, WP_W, WP_H);
    Text_FillRect(WP_X + 2, WP_Y + 2, WP_W - 4, WP_H - 4, PC_PAPER);
    Text_SetFlat(true);
    if (ShelfPages() > 1) {
        Hot_Leaves(WP_X + WP_W - 44, WP_Y + 2, sPage, ShelfPages(), H_LEAF);
        w -= 42;
    }
    Text_SetSmall(true);
    if (sPick != ITEM_NONE) {
        bool has = Wardrobe_Has(sPick), better = has && Wardrobe_UpgradeSlot(sPick) >= 0;
        bool bag = Wardrobe_InBag(sPick), vault = !bag && Wardrobe_InVault(sPick);
        Text_DrawEllipsis(cx, y, w, gItems[sPick].name, Part_Rarity(gItems[sPick].rarity, true));
        Text_Draw(cx, y + 8, Wardrobe_Wearing(sPick) ? "Worn look" : better ? "Kept. A better one is in the bag" : has ? "In the Wardrobe" :
                  bag ? "In the bag" : vault ? "In the vault" : "Missing",
                  has || bag || vault ? TC_GREEN : PC_WAX);
        Sources(sPick);
        for (int i = 0; i < sSrcN && i < 2; i++)
            Text_DrawEllipsis(cx, y + 16 + i * 8, WP_W - 10, sSrc[i], TC_MUTED);
        Hot_Add(WP_X, WP_Y, w, 12, H_NOTE, 0);
    } else if (CurSet() != 0xFF) {
        u8 set = CurSet();
        const SetInfo *si = &sSet[set];
        ClassName(set, c, sizeof c);
        if (si->lo == si->hi)
            snprintf(b, sizeof b, "Lv %u   %s", si->lo, c);
        else
            snprintf(b, sizeof b, "Lv %u-%u   %s", si->lo, si->hi, c);
        Text_DrawEllipsis(cx, y, w, b, PC_INK);
        if (si->zone == ZONE_NONE)
            snprintf(b, sizeof b, "From monsters Lv %u-%u", si->lo > 1 ? si->lo - 1 : 1, si->hi + 6);
        else if (si->zone & DUNGEON)
            snprintf(b, sizeof b, "Dungeon: %.32s", World_Visited(gDungeons[si->zone & ~DUNGEON].entrance) ?
                     gDungeons[si->zone & ~DUNGEON].name : "unexplored");
        else
            snprintf(b, sizeof b, "Zone: %.36s", World_Visited(si->zone) ? gLevels[si->zone].name : "unexplored");
        Text_DrawEllipsis(cx, y + 9, WP_W - 10, b, TC_MUTED);
        if (Wardrobe_WearingSet(set))
            Text_Draw(cx, y + 18, "Worn look", TC_GREEN);
        else if (gSets[set].auraName) {
            snprintf(b, sizeof b, "Aura: %s", gSets[set].auraName);
            Text_DrawEllipsis(cx, y + 18, WP_W - 10, b, TC_MUTED);
        }
    } else if (sItems) {                                // a slot's or a type's pieces: their levels, what is still missing
        int lo = 999, hi = 0, miss = 0;
        for (int i = 0; i < sItems; i++) {
            int lv = gItems[sItem[i]].reqLevel;
            lo = lv < lo ? lv : lo;
            hi = lv > hi ? lv : hi;
            miss += !Has(sItem[i]);
        }
        snprintf(b, sizeof b, lo == hi ? "Lv %d" : "Lv %d-%d", lo, hi);
        Text_Draw(cx, y, b, PC_INK);
        snprintf(b, sizeof b, miss ? "%d missing" : "All kept", miss);
        Text_Draw(cx, y + 9, b, miss ? PC_WAX : TC_GREEN);
    }
    Text_SetSmall(false);
    Text_SetFlat(false);
}

static const char *StoreLabel(char *b, int n)
{
    if (sStoreN < 0)
        sStoreN = Wardrobe_All(false, NULL);
    snprintf(b, n, sStoreN ? "Store %d" : "Store", sStoreN);
    return b;
}

static void DrawOpen(void)
{
    char b[24];
    Hot_Arrow(3, 42, false, H_FLIP);
    Hot_Arrow(239, 42, true, H_FLIP);
    if (sList.sel < sGroups) {
        const Group *g = &sGroup[sList.sel];
        snprintf(b, sizeof b, "%u/%u", g->got, g->all);
        Text_DrawRight(235, 43, b, g->got >= g->all ? TC_GREEN : TC_WHITE);
        Text_DrawEllipsis(22, 43, 208 - Text_Width(b), GroupName(g->key), TC_GOLD);
        Shelves();
        Sheet();
        Stand();
    } else {
        Text_DrawCentered(166, 74, Filtering() ? "No match" : "Nothing here", PC_FOLD);
        StandHide();
    }
    Hot_Small(3, WBAR_Y, 28, sMode == MODE_SETS ? "Sets" : "Slots", true, 0, H_SETS, 0);
    Hot_Small(33, WBAR_Y, 38, StoreLabel(b, sizeof b), Wardrobe_Here(), 0, H_STORE, 0);
    if (Act1())
        Hot_Button(73, WBAR_Y, 59, kAct[Act1()], Wardrobe_Here(), 0, H_ACT, Act1());
    if (Act2())
        Hot_Button(134, WBAR_Y, 59, kAct[Act2()], true, TC_GREEN, H_ACT, Act2());
}

// ---- drawers, tabs
static void DrawWTabs(void)
{
    static const char *const kT[3] = { "Sets", "Slots", "Rewards" };
    static const u8 kX[4] = { 3, 38, 76, 130 }, kW[4] = { 33, 36, 52, 34 };
    char b[32];
    for (int m = 0; m < 3; m++)
        Hot_Tab(kX[m], kW[m], kT[m], m == sMode, H_MODE, m);
    if (sMode != MODE_REWARDS)
        Hot_Tab(kX[3], kW[3], kFil[sFil], sFil != FIL_ALL, H_FILTER, 0);
    snprintf(b, sizeof b, "%d%%  %d/%d", Wardrobe_Pct(), Wardrobe_Kept(), Wardrobe_Total());
    Part_SmallR(252, 46, b, TC_WHITE);
}

static void DrawDrawers(void)
{
    char b[16];
    int page = sList.sel / DRAWERS;
    DrawWTabs();
    for (int k = 0; k < DRAWERS && page * DRAWERS + k < sGroups; k++) {
        int i = page * DRAWERS + k, x = 4 + k % 2 * 125, y = 63 + k / 2 * 36;
        const Group *g = &sGroup[i];
        bool set = sMode == MODE_SETS, done = set ? SetDone((u8)g->key) : g->got >= g->all;
        Text_FillRect(x + 11, y + 4, 102, 27, PC_DARK);
        Text_FillRect(x + 10, y + 3, 102, 27, PC_PAPER);
        Text_FillRect(x + 10, y + 29, 102, 1, PC_FOLD);
        Text_SetFlat(true);
        bool small = Text_Width(GroupName(g->key)) > 95;    // a long name whole, in the small font
        Text_SetSmall(small);
        Text_DrawEllipsis(x + 14, y + (small ? 8 : 5), 95, GroupName(g->key), PC_INK);
        Text_SetSmall(false);
        snprintf(b, sizeof b, "%u/%u", g->got, g->all);
        Text_DrawRight(x + 109, y + 17, b, done ? TC_GREEN : PC_INK);
        if (set) {
            snprintf(b, sizeof b, "Lv %u", g->lv);
            Part_Small(x + 14, y + 20, b, TC_RARE);
        }
        Text_SetFlat(false);
        Part_Bar(x + (set ? 40 : 14), y + 22, set ? 38 : 48, 3, g->got, g->all);
        if (set && Wardrobe_WearingSet((u8)g->key))
            Part_BrassSeal(x + 108, y + 4, 4);          // worn now
        Hot_Add(x, y, 122, 34, H_DRAWER, i);
    }
    if (!sGroups)
        Text_DrawCentered(128, 96, Filtering() ? "No match" : "Nothing here", TC_WHITE);
    Hot_Button(4, WBAR_Y, 50, StoreLabel(b, sizeof b), Wardrobe_Here(), 0, H_STORE, 0);
    Hot_Button(57, WBAR_Y, 50, "Search", true, Filtering() ? TC_GREEN : 0, H_SPY, 0);
    int pages = (sGroups + DRAWERS - 1) / DRAWERS;
    if (pages > 1) {
        Hot_Arrow(112, WBAR_Y, false, H_LEAF);
        Hot_Arrow(172, WBAR_Y, true, H_LEAF);
        snprintf(b, sizeof b, "%d/%d", page + 1, pages);
        Text_DrawCentered(149, WBAR_Y + 1, b, PC_PAPER);
    }
}

// ---- the bag's pieces: a tap puts one in; a better copy trades places with the kept one
static void DrawStore(void)
{
    char b[24];
    Text_Draw(8, 43, "From the bag", TC_GOLD);
    snprintf(b, sizeof b, "%d", sPkN);
    Text_DrawRight(249, 43, b, TC_WHITE);
    for (int c = 0; c < PUT_N; c++) {
        int k = sPkPage * PUT_N + c, x = 8 + c % PUT_COLS * 30, y = 78 + c / PUT_COLS * 30;
        if (k >= sPkN) {
            SubGfx_HideCell((u8)c);
            continue;
        }
        bool up = Wardrobe_UpgradeSlot(sPk[k]) >= 0, kept = Wardrobe_Has(sPk[k]) && !up;
        UiSlot_Ring(x - 1, y - 1, 30, up ? TC_GREEN : PC_BRASS);
        SubGfx_SetCellBigEx((u8)c, sPk[k], x + 3, y + 3, 2, kept);
        if (up)
            Text_Draw(x + 16, y - 2, GLY_SWAP, TC_GREEN);
        else if (kept)
            UiSlot_Badge(x + 19, y + 1, true);
        Hot_Add(x, y, 28, 28, H_PUT, k);
    }
    if (!sPkN)
        Text_DrawCentered(128, 100, "No gear in your bag", TC_WHITE);
    sStoreN = Wardrobe_All(false, NULL);
    bool sure = sStoreN && UiSure_On(SURE_STORE);
    snprintf(b, sizeof b, sure ? "Sure?" : sStoreN ? "Store all %d" : "Store all", sStoreN);
    Hot_Button(4, WBAR_Y, 76, b, Wardrobe_Here() && sStoreN, sure ? TC_RED : 0, H_ALL, 0);
    int pages = (sPkN + PUT_N - 1) / PUT_N;
    if (pages > 1) {
        Hot_Arrow(98, WBAR_Y, false, H_LEAF);
        Hot_Arrow(158, WBAR_Y, true, H_LEAF);
        snprintf(b, sizeof b, "%d/%d", sPkPage + 1, pages);
        Text_DrawCentered(135, WBAR_Y + 1, b, PC_PAPER);
    }
}

// ---- the search: a plate a row, < and > step it
static void SearchValue(int r, char *b, int n)
{
    switch (r) {
    case 0: snprintf(b, n, "%s", sText[0] ? sText : "Any"); break;
    case 1: snprintf(b, n, "%s", sFStat >= 0 ? gStatLabel[kStats[sFStat]] : "Any stat"); break;
    case 2: snprintf(b, n, "%s", sFGear < 0 ? "Any gear" : sFGear == GEAR_WEAPON ? "Weapon"
                                 : sFGear == GEAR_COSM ? "Cosmetics" : sFGear == GEAR_TOOLS ? "Life tools" : gSlotInfo[kSlots[sFGear - 1]].name); break;
    case 3:
        if (!sFLv)
            snprintf(b, n, "Any level");
        else if (sFLv < LV_BUCKETS - 1)
            snprintf(b, n, "Lv %d-%d", (sFLv - 1) * 10, (sFLv - 1) * 10 + 9);
        else
            snprintf(b, n, "Lv %d+", (LV_BUCKETS - 2) * 10);
        break;
    default: snprintf(b, n, "%s", kHave[sFHave]); break;
    }
}

static int SearchCount(void)
{
    int n = 0;
    for (int i = 0; i < ITEM_COUNT; i++)
        if (Collect_Kind((u16)i) && Shown((u16)i))
            n++;
    return n;
}

#define KEYS_Y 62
static void DrawSearch(void)
{
    static const char *const kRow[SRCH_ROWS] = { "Text", "Stat", "Gear", "Level", "Show" };
    char b[32];
    Text_Draw(8, 43, "Search", TC_GOLD);
    if (sTyping) {
        UiKeys_Draw(&sKeys, KEYS_Y);
        return;
    }
    snprintf(b, sizeof b, "%d found", SearchCount());
    Text_DrawRight(249, 43, b, TC_WHITE);
    for (int r = 0; r < SRCH_ROWS; r++) {
        int y = 66 + r * 20;
        bool set = r == 0 ? sText[0] : r == 1 ? sFStat >= 0 : r == 2 ? sFGear >= 0 : r == 3 ? sFLv : sFHave;
        Text_Draw(10, y + 1, kRow[r], TC_WHITE);
        Part_Plate(66, y, 154, 14, PC_PAPER, set ? TC_GOLD : PC_FOLD);
        SearchValue(r, b, sizeof b);
        Text_SetFlat(true);
        Text_DrawCentered(143, y + 1, b, set ? PC_INK : TC_MUTED);
        Text_SetFlat(false);
        if (!r)
            Hot_Add(66, y, 154, 14, H_STEP, 0);
        for (int k = 0; r && k < 2; k++) {
            int x = k ? 223 : 49;
            Part_Plate(x, y, 14, 14, PC_WOOD, TC_GOLD);
            Text_DrawCentered(x + 7, y + 1, k ? ">" : "<", TC_WHITE);
            Hot_Add(x, y, 14, 14, H_STEP, r * 2 + k);
        }
    }
    Hot_Button(4, WBAR_Y, 50, "Clear", Filtering(), 0, H_CLEAR, 0);
    Hot_Button(57, WBAR_Y, 50, "Show", true, TC_GREEN, H_DONE, 0);
}

// ---- the rewards, highest first, beside a brass rule that fills as pieces come in
static void DrawRewards(void)
{
    char b[120], t[16];
    int kept = Wardrobe_Kept(), total = Wardrobe_Total();
    DrawWTabs();
    Text_FillRect(11, 64, 10, 104, PC_DARK);
    Text_FillRect(12, 65, 8, 102, PC_BRASS);
    Text_FillRect(14, 66, 4, 100, PC_WOOD);
    int f = total ? 100 * kept / total : 0;
    Text_FillRect(14, 166 - f, 4, f, TC_GREEN);
    for (int i = 0; i < WARDROBE_TIERS; i++) {
        const WardrobeTier *w = &gWardrobeTiers[i];
        bool on = total && kept * 100 >= w->pct * total;
        int y = 151 - i * 17, n = 0;
        Text_FillRect(18, 165 - w->pct, 6, 1, on ? TC_WHITE : PC_DARK);
        Text_FillRect(33, y + 2, 216, 15, PC_DARK);
        Text_FillRect(31, y, 216, 15, on ? PC_PAPER : PC_WOOD);
        Text_FillRect(31, y, 216, 1, on ? TC_WHITE : PC_BRASS);
        Text_SetFlat(on);
        if (on)
            Part_BrassSeal(39, y + 7, 5);
        snprintf(t, sizeof t, "%u%%", w->pct);
        Text_DrawRight(74, y + 1, t, on ? PC_INK : PC_FOLD);
        b[0] = 0;
        for (int m = 0; m < w->modCount && n < (int)sizeof b - 24; m++)
            n += snprintf(b + n, sizeof b - n, "%s%s +%d%s", m ? ", " : "", gStatLabel[w->mods[m].stat], w->mods[m].value,
                          Stat_IsPct(w->mods[m].stat) ? "%" : "");
        Text_SetSmall(true);
        const char *rest = Text_WrapSkip(b, 164, 1);
        Text_DrawWrappedN(80, y + (rest && *rest ? 1 : 5), 164, b, on ? TC_GREEN : PC_FOLD, 2);
        Text_SetSmall(false);
        Text_SetFlat(false);
    }
    Hot_Button(4, WBAR_Y, 50, StoreLabel(t, sizeof t), Wardrobe_Here(), 0, H_STORE, 0);
    if (Wardrobe_LookSet() != 0xFF)
        Hot_Button(57, WBAR_Y, 56, "Take off", true, 0, H_ACT, ACT_SETOFF);
}

// ---- the page
static void WardDraw(void)
{
    static u8 was = 0xFF;
    const char *bd = sView == W_OPEN ? "wardrobe" : sView == W_DRAWERS ? "drawers" : sView == W_STORE ? "vault_bag" : "wardrobe_door";
    bool swap = bd != sWBd;
    Hot_Begin();
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    if (swap || was != sView) {                         // another view: its pictures go first
        for (int c = 0; c < PUT_N; c++) {
            SubGfx_SetWell((u8)c, 0, 0, WELL_HIDE);
            SubGfx_HideCell((u8)c);
        }
        sShelfSig = 0;
        StandHide();
        was = sView;
    }
    if (swap) {
        Part_Swap();
        Ui_Backdrop(bd);
        sWBd = bd;
    }
    if (sView == W_OPEN)
        DrawOpen();
    else if (sView == W_DRAWERS)
        DrawDrawers();
    else if (sView == W_STORE)
        DrawStore();
    else if (sView == W_SEARCH)
        DrawSearch();
    else
        DrawRewards();
    if (!sTyping)
        Hot_Button(UI_BACKP_X, WBAR_Y, UI_BACKP_W, "Back", true, TC_RED, H_BACK, 0);
    Focus_Draw();
}

static void Say(int r, const char *done)
{
    static const char *const kNo[] = { "", "One is kept already", "The Wardrobe is out of room",
                                       "In towns and at the Croft", "Bag is full", "Favourite: not stored" };
    Ui_Toast(r == WARD_OK ? done : kNo[r], r == WARD_OK ? TC_GREEN : TC_RED);
}

static void Regroup(void)               // another list (a tab, a filter, a search): from its top
{
    sSelOf[1][sMode] = sTop[1][sMode] = 0;
    Build();
    BuildItems();
}

static void Recount(void)               // something went in or out, on or off: the counts, the same place
{
    u16 pick = sPick, page = sPage;
    sSelOf[1][sMode] = sList.sel;
    Build();
    BuildItems();
    sPick = pick;
    sPage = page < ShelfPages() ? page : 0;
}

static void Flip(int i)
{
    if (!sGroups)
        return;
    sList.sel = (u16)((i + sGroups) % sGroups);
    sSelOf[1][sMode] = sList.sel;
    BuildItems();
}

// Store all: every missing piece in the bag, once sure
static void StoreAll(void)
{
    char b[48];
    int fine, all = Wardrobe_All(false, &fine);
    if (!Wardrobe_Here()) {
        Say(WARD_AWAY, "");
    } else if (!all) {
        Ui_Toast("Nothing new in your bag", TC_WHITE);
    } else if (!UiSure_Tap(SURE_STORE)) {
        if (fine) {
            snprintf(b, sizeof b, "%d of %d better than worn, or upgraded", fine, all);
            Ui_Toast(b, TC_GOLD);
        }
    } else {
        int had = Wardrobe_Kept(), n = Wardrobe_All(true, NULL), sets = Wardrobe_Kept() - had;
        if (sets == n)                              // (the count over the list is set pieces only)
            snprintf(b, sizeof b, "%d put in the Wardrobe", n);
        else
            snprintf(b, sizeof b, "%d put in the Wardrobe (%d set pieces)", n, sets);
        Ui_Toast(b, TC_GREEN);
        Recount();
    }
}

static void Put(u16 it, const UiHot *h)
{
    char b[48];
    if (Wardrobe_UpgradeSlot(it) >= 0) {            // the better copy goes in, the kept one comes out
        snprintf(b, sizeof b, "%.22s upgraded in the Wardrobe", gItems[it].name);
        Say(Wardrobe_Upgrade(it), b);
    } else if (Wardrobe_Has(it)) {
        UiTip_Show(it, h->x + 3, h->y + 3, 24, 60, -1, 0);   // kept already: its card
        return;
    } else {
        snprintf(b, sizeof b, "%.24s put in the Wardrobe", gItems[it].name);
        Say(Wardrobe_Store(it), b);
    }
    Recount();
    PkBuild();
    WardDraw();
}

static void Do(int a)                   // in or out, a look on or off
{
    char b[48];
    u8 set = CurSet();
    const char *nm = sPick != ITEM_NONE ? gItems[sPick].name : "";
    switch (a) {
    case ACT_STORE:
        snprintf(b, sizeof b, "%.28s put away", nm);
        Say(Wardrobe_Store(sPick), b);
        break;
    case ACT_TAKE:
        snprintf(b, sizeof b, "%.28s in the bag", nm);
        Say(Wardrobe_Take(sPick), b);
        break;
    case ACT_WEAR:
        snprintf(b, sizeof b, "Wearing the look: %.24s", nm);
        Say(Wardrobe_WearPiece(sPick), b);
        break;
    case ACT_WEARSET:
        snprintf(b, sizeof b, "Wearing the look: %.24s", gSets[set].name);
        Say(Wardrobe_WearSet(set), b);
        break;
    case ACT_OFF:    Wardrobe_LookOff(gItems[sPick].slot); break;
    case ACT_SETOFF: Wardrobe_LooksOff(); break;
    }
    Recount();
}

static int Cycle(int v, int lo, int n, int d) { v += d; return v < lo ? n - 1 : v >= n ? lo : v; }

static u8 Home(void) { return sMode == MODE_REWARDS ? W_REWARDS : W_DRAWERS; }

static bool WardBack(void)              // the drawers under the shelves' set, the bag and the search; from there out
{
    if (sTyping) {
        sTyping = false;
    } else if (sView == W_STORE || sView == W_SEARCH) {
        if (sView == W_SEARCH)
            Regroup();
        sView = Home();
    } else
        return false;
    WardDraw();
    return true;
}

static void WardAct(const UiHot *at)
{
    const UiHot h = *at;                                // (a redraw writes the list anew)
    int a = h.arg, d;
    if (h.kind != H_ALL)
        UiSure_Clear();
    switch (h.kind) {
    case H_BACK:
        if (!WardBack())
            Ui_Back();
        return;
    case H_MODE:
        sMode = (u8)a;
        sView = Home();
        Build();
        BuildItems();
        break;
    case H_FILTER:
        sFil = (u8)((sFil + 1) % FIL_COUNT);
        Regroup();
        break;
    case H_SPY:    sView = W_SEARCH; break;
    case H_SETS:   sView = W_DRAWERS; break;
    case H_STORE:
        if (!Wardrobe_Here()) {
            Say(WARD_AWAY, "");
            return;
        }
        sView = W_STORE;
        sPkPage = 0;
        PkBuild();
        break;
    case H_ALL:
        StoreAll();
        PkBuild();
        break;
    case H_ACT:    Do(a); break;
    case H_FLIP:   Flip(sList.sel + a); break;
    case H_LEAF:
        if (sView == W_OPEN) {
            sPage = (u16)((sPage + ShelfPages() + a) % ShelfPages());
        } else if (sView == W_STORE) {
            int n = (sPkN + PUT_N - 1) / PUT_N;
            sPkPage = (u8)((sPkPage + n + a) % n);
        } else {
            int n = (sGroups + DRAWERS - 1) / DRAWERS;
            Flip((sList.sel / DRAWERS + n + a) % n * DRAWERS);
        }
        break;
    case H_PIECE:
        if (sPick == sItem[a]) {                        // again: its card
            UiTip_ShowEnh(sPick, Wardrobe_Enh(sPick), h.x, h.y, 26, 60, -1, 0);
            return;
        }
        sPick = sItem[a];
        break;
    case H_NOTE:
        UiTip_ShowEnh(sPick, Wardrobe_Enh(sPick), h.x, h.y, 16, 60, -1, 0);
        return;
    case H_DRAWER:
        Flip(a);
        sView = W_OPEN;
        break;
    case H_PUT:    Put(sPk[a], &h); return;
    case H_STEP:
        d = a & 1 ? 1 : -1;
        switch (a >> 1) {
        case 0:
            sKeys.paper = true;
            UiKeys_Open(&sKeys, sText, sizeof sText - 1, "Names and stat lines");
            sTyping = true;
            break;
        case 1: sFStat = (s8)Cycle(sFStat, -1, (int)sizeof kStats, d); break;
        case 2: sFGear = (s8)Cycle(sFGear, -1, GEAR_N, d); break;
        case 3: sFLv = (u8)Cycle(sFLv, 0, LV_BUCKETS, d); break;
        default: sFHave = (u8)Cycle(sFHave, 0, 3, d); break;
        }
        break;
    case H_CLEAR:
        sText[0] = 0;
        sFStat = sFGear = -1;
        sFLv = sFHave = 0;
        break;
    case H_DONE:
        Regroup();
        sView = Home();
        break;
    }
    Sfx_Play(SND_CURSOR);
    WardDraw();
}

static void WardOpen(void)
{
    Ui_PagePanel();
    SubGfx_Acquire();
    SubGfx_UseBig();
    SubGfx_WellColours(RGB15(8, 4, 2));
    Text_SetPostLook();
    Focus_Reset();
    sWard = true;
    sMode = MODE_SETS;
    sTyping = false;                    // (a new visit: no search)
    sText[0] = 0;
    sFStat = sFGear = -1;
    sFLv = sFHave = 0;
    sWBd = NULL;
    sView = W_OPEN;
    UiCollect_Open();
    u8 worn = Wardrobe_LookSet();       // on the set worn, else the one looked at last
    for (int g = 0; g < sGroups; g++)
        if (sGroup[g].key == worn)
            Flip(g);
    WardDraw();
}

static void WardClose(void)
{
    UiCollect_Close();
    StandHide();
    Text_SetShop(false);
    SubGfx_Release();
    sWard = false;
    sMode = MODE_SETS;
    Npc_EndTalk();                      // (opened at the Croft's armour stand)
}

static void WardUpdate(const UiTouch *t)
{
    if (sTyping) {
        int r = t->down ? UiKeys_Touch(&sKeys, KEYS_Y, t->x, t->y) : UiKeys_Nav(&sKeys, gUiNav & ~KEY_B);
        if (r == UIKEYS_DONE)
            sTyping = false;
        if (r != UIKEYS_NONE)
            WardDraw();
        return;
    }
    UiTouch press = *t;
    int f = gUiNav ? Focus_Nav(gUiNav, &press) : FOCUS_NONE;
    if (f == FOCUS_MOVED) {
        UiSure_Clear();
        WardDraw();
        return;
    }
    if (f == FOCUS_PRESS)
        t = &press;
    if (UiSure_Lapsed())
        WardDraw();
    if (sView == W_OPEN && ++sWTick)
        SubGfx_PortraitIdle(25, 57, sWTick);
    if (!t->down)
        return;
    const UiHot *h = Hot_At(t->x, t->y);
    if (h) {
        WardAct(h);
    } else if (UiSure_Any()) {
        UiSure_Clear();
        WardDraw();
    }
}

const UiPageDef gPageWardrobe = { WardOpen, WardUpdate, WardClose, WardBack, false, true };
