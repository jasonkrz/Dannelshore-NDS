// Where an item comes from: see sources.h.
#include <stdio.h>
#include <string.h>

#include "sources.h"
#include "drops.h"
#include "mob.h"
#include "mount.h"
#include "player.h"
#include "quest.h"
#include "rep.h"
#include "shop.h"
#include "text.h"
#include "world.h"
#include "gristmarket.h"
#include "achieve.h"
#include "gen/assets.h"
#include "gen/tables.h"

static int Find(const u32 *table, int n, u32 h)
{
    if (!h)
        return -1;
    for (int i = 0; i < n; i++)
        if (table[i] == h)
            return i;
    return -1;
}

static int HomeLevel(MobId s)               // the ground a species lives on (a boss: its own arena), -1 none
{
    if (gMobHome[s] != 0xFF)
        return gMobHome[s];
    const LevelInfo *w;
    const BossDef *d;
    if (Boss_Find(s, &w, &d))
        return (int)(w - gLevels);
    return -1;
}

static int sN, sMax;
static Source *sOut;

static void Put(u8 kind, u16 ref, u16 a2)
{
    if (sN >= sMax)
        return;
    for (int i = 0; i < sN; i++)            // one row per source
        if (sOut[i].kind == kind && sOut[i].ref == ref)
            return;
    sOut[sN++] = (Source){ kind, ref, a2 };
}

int Sources_Of(u16 item, Source *out, int max)
{
    sN = 0, sMax = max, sOut = out;
    if (item >= ITEM_COUNT)
        return 0;
    const ItemData *d = &gItems[item];
    u32 h = gItemHash[item];
    for (int m = 0; m < MOB_SPECIES_COUNT; m++)             // monster drop lists
        if (Drops_ListIndex((MobId)m, item) >= 0)
            Put(SRC_MOB, (u16)m, 0);
    for (int s = 0; s < SHOP_COUNT; s++)                    // shops
        for (int i = 0; i < gShops[s].count; i++)
            if (gShopLines[gShops[s].first + i].item == h) {
                Put(SRC_SHOP, (u16)s, 0);
                break;
            }
    for (int m = 0; m < MOUNT_COUNT; m++)                   // a mount's deed: its town's Mount Store
        if (gMounts[m].deed && gMounts[m].deed == h && !gMounts[m].grist)
            Put(SRC_MOUNT, (u16)m, 0);
    for (int g = 0; g < GM_OFFER_COUNT; g++) {              // the Free Market's Grist stalls
        const GmOfferDef *o = &gGmOffers[g];
        bool is = o->mount ? false : o->key == h;
        if (o->mount)
            for (int m = 0; m < MOUNT_COUNT && !is; m++)
                is = gMounts[m].hash == o->key && gMounts[m].deed == h;
        if (is)
            Put(SRC_GRIST, (u16)g, 0);
    }
    for (int r = 0; r < RECIPE_COUNT; r++)                  // crafted, and the book that teaches the recipe
        if (gRecipes[r].out == item) {
            Put(SRC_CRAFT, (u16)r, 0);
            if (gRecipes[r].book != ITEM_NONE && gRecipes[r].book < ITEM_COUNT)
                Put(SRC_BOOK, gRecipes[r].book, (u16)r);
        }
    for (int g = 0; g < GATHER_COUNT; g++)                  // fishing / mining / logging pools
        if (gGather[g].item == item)
            Put(SRC_GATHER, (u16)g, 0);
    for (int t = 0; t < TRAP_COUNT; t++) {                  // hunting traps: loot and trophy
        const TrapDef *tr = &gTraps[t];
        bool has = tr->trophy == item;
        for (int i = 0; i < tr->lootCount && !has; i++)
            has = gTrapItems[tr->lootFirst + i].item == item;
        if (has)
            Put(SRC_TRAP, (u16)t, 0);
    }
    for (int c = 0; c < CROP_COUNT; c++) {                  // farm plots; seeds from herb picking
        if (gCrops[c].crop == item)
            Put(SRC_CROP, (u16)c, gCrops[c].seed);
        if (gCrops[c].seed == item && gCrops[c].herbWeight)
            Put(SRC_HERBSEED, (u16)c, 0);
    }
    for (int a = 0; a < ACH_COUNT; a++)                     // a feat's reward
        if (gAchs[a].item == item)
            Put(SRC_FEAT, (u16)a, 0);
    for (int q = 0; q < QUEST_COUNT; q++) {                 // quest rewards
        const QuestDef *qd = &gQuests[q];
        bool has = false;
        for (int i = 0; i < qd->rewCount && !has; i++)
            has = gQuestRewards[qd->rewFirst + i].item == item;
        for (int i = 0; i < qd->pickCount && !has; i++)
            has = gQuestRewards[qd->pickFirst + i].item == item;
        if (has)
            Put(SRC_QUEST, (u16)q, 0);
    }
    for (int k = 0; k < DUNGEON_COUNT; k++) {               // dungeon chests
        bool has = false;
        for (int i = 0; i < gDungeons[k].exCount && !has; i++)
            has = gDungeonExclusive[gDungeons[k].exFirst + i].item == item;
        for (int i = 0; i < gDungeons[k].rareCount && !has; i++)
            has = gDungeonRare[gDungeons[k].rareFirst + i] == item;
        if (has)
            Put(SRC_DUNGEON, (u16)k, 0);
    }
    for (int i = 0; i < PRIZE_SRC_COUNT; i++)               // prize machines (event days)
        if (gPrizeSrc[i].item == item)
            Put(SRC_PRIZE, (u16)i, 0);
    for (int l = 0; l < LEVEL_COUNT; l++) {                 // a zone's featured gear and extra drops; map chests
        if (gLevels[l].dungeon != 0xFF)
            continue;
        const ZoneLoot *z = &gZoneLoot[l];
        bool has = false;
        for (int i = 0; i < z->gearCount && !has; i++)
            has = gZoneGear[z->gearFirst + i] == item;
        for (int i = 0; i < z->extraCount && !has; i++)
            has = gZoneExtras[z->extraFirst + i].item == item;
        if (has)
            Put(SRC_ZONE, (u16)l, 0);
        for (int i = 0; i < gLevels[l].gadgetCount; i++) {
            const GadgetDef *g = &gGadgets[gLevels[l].gadgetFirst + i];
            if (g->kind == GK_CHEST && g->item == item)
                Put(SRC_CHEST, (u16)l, 0);
        }
    }
    if (d->type == ITYPE_EQUIP && !d->dungeonOnly && !d->starter)    // the random gear rolls (drops.c)
        Put(SRC_ROLL, item, 0);
    return sN;
}

int Source_Level(const Source *s)
{
    switch (s->kind) {
    case SRC_MOB: return HomeLevel((MobId)s->ref);
    case SRC_SHOP: {
        int l = Find(gLevelHash, LEVEL_COUNT, gShops[s->ref].map);
        return l;
    }
    case SRC_MOUNT:
        for (int t = 0; t < REP_TOWN_COUNT; t++)
            if (gRepTowns[t].hash == gMounts[s->ref].town)
                return gRepTowns[t].level;
        return -1;
    case SRC_DUNGEON: return gDungeons[s->ref].entrance;
    case SRC_QUEST: return gQuests[s->ref].autoStart ? -1 : Quest_NpcZone(Quest_GiverNpc(s->ref));
    case SRC_ZONE:
    case SRC_CHEST: return s->ref;
    default: return -1;
    }
}

static const char *Region(u8 r)             // a region's name (the first zone in it)
{
    for (int l = 0; l < LEVEL_COUNT; l++)
        if (gLevels[l].regionId == r && gLevels[l].region && gLevels[l].region[0])
            return gLevels[l].region;
    return "?";
}

static void Regions(u8 mask, char *out, int n)  // "Every region", "<first> +N" or the one region
{
    int k = 0, first = -1;
    for (u8 r = 1; r <= 5; r++)
        if ((mask >> r) & 1) {
            if (first < 0)
                first = r;
            k++;
        }
    if (k >= 5)
        snprintf(out, n, "Every region");
    else if (k > 1)
        snprintf(out, n, "%s +%d", Region((u8)first), k - 1);
    else if (k)
        snprintf(out, n, "%s", Region((u8)first));
}

void Source_Text(const Source *s, char *what, int whatN, char *where, int whereN, char *note, int noteN)
{
    what[0] = where[0] = note[0] = 0;
    int lv = Source_Level(s);
    const char *place = lv >= 0 ? (World_Visited((u32)lv) || gLevels[lv].town ? gLevels[lv].name : "???") : "";
    switch (s->kind) {
    case SRC_MOB: {
        MobId m = (MobId)s->ref;
        snprintf(what, whatN, "%s", Bestiary_Known(m) ? gMobNames[m] : "???");
        snprintf(where, whereN, "%s", lv >= 0 ? gLevels[lv].name : "Unknown");
        const LevelInfo *hl = lv >= 0 ? &gLevels[lv] : NULL;
        int lo = hl && hl->mobLvMin ? hl->mobLvMin : gMobStats[m].level;
        int hi = hl && hl->mobLvMin ? hl->mobLvMax : gMobStats[m].level;
        if (hi > lo)
            snprintf(note, noteN, "Lv %d-%d", lo, hi);
        else
            snprintf(note, noteN, "Lv %d", lo);
        break;
    }
    case SRC_SHOP: {
        const ShopDef *sh = &gShops[s->ref];
        snprintf(what, whatN, "%s", sh->name);
        snprintf(where, whereN, "%s", lv >= 0 ? place : "Event");
        int tok = sh->currency ? Find(gItemHash, ITEM_COUNT, sh->currency) : -1;
        snprintf(note, noteN, "%s", tok >= 0 ? gItems[tok].name : sh->grist ? "Grist" : "Shop");
        break;
    }
    case SRC_MOUNT:
        snprintf(what, whatN, "Mount Store");
        snprintf(where, whereN, "%s", place);
        snprintf(note, noteN, "%s", Rep_TierName(gMounts[s->ref].tier));
        break;
    case SRC_GRIST:
        snprintf(what, whatN, "Free Market");
        snprintf(where, whereN, "Grist stall");
        snprintf(note, noteN, "%u Grist", (unsigned)gGmOffers[s->ref].grist);
        break;
    case SRC_CRAFT: {
        const RecipeDef *r = &gRecipes[s->ref];
        snprintf(what, whatN, "Crafted");
        snprintf(where, whereN, "%s Lv %u", gLifeSkills[r->skill].name, r->lv);
        snprintf(note, noteN, "%s", r->book != ITEM_NONE ? "Needs recipe" : "");
        break;
    }
    case SRC_BOOK:
        snprintf(what, whatN, "Taught by");
        snprintf(where, whereN, "%s", gItems[s->ref].name);
        break;
    case SRC_QUEST: {
        int q = s->ref;
        bool seen = gQuest.state[q] != QS_NONE || Quest_Available(q);
        snprintf(what, whatN, "Quest");
        if (seen || lv < 0)
            snprintf(where, whereN, "%s", seen ? gQuests[q].name : "???");
        else                                // not offered yet: where its giver is
            snprintf(where, whereN, "???, %s", place);
        snprintf(note, noteN, "%s", gQuest.state[q] == QS_DONE ? "Done" : "");
        break;
    }
    case SRC_DUNGEON:
        snprintf(what, whatN, "Dungeon chest");
        snprintf(where, whereN, "%s", gDungeons[s->ref].name);
        break;
    case SRC_ZONE: {
        snprintf(what, whatN, "Zone loot");
        snprintf(where, whereN, "%s", place);
        const LevelInfo *l = &gLevels[s->ref];
        if (l->mobLvMin && l->mobLvMax > l->mobLvMin)
            snprintf(note, noteN, "Lv %d-%d", l->mobLvMin, l->mobLvMax);
        else if (l->mobLvMin)
            snprintf(note, noteN, "Lv %d", l->mobLvMin);
        break;
    }
    case SRC_CHEST:
        snprintf(what, whatN, "Chest");
        snprintf(where, whereN, "%s", place);
        break;
    case SRC_GATHER: {
        const GatherDef *g = &gGather[s->ref];
        snprintf(what, whatN, "%s Lv %u", gLifeSkills[g->skill].name, g->lv);
        Regions(g->regionMask, where, whereN);
        snprintf(note, noteN, "Gathered");
        break;
    }
    case SRC_TRAP: {
        const TrapDef *t = &gTraps[s->ref];
        snprintf(what, whatN, "%s Lv %u", gLifeSkills[LIFE_TRAPPING].name, t->lv);
        Regions(t->regionMask, where, whereN);
        snprintf(note, noteN, "Trap");
        break;
    }
    case SRC_CROP:
        snprintf(what, whatN, "%s Lv %u", gLifeSkills[LIFE_FARMING].name, gCrops[s->ref].lv);
        snprintf(where, whereN, "%s", gItems[gCrops[s->ref].seed].name);
        snprintf(note, noteN, "Grown");
        break;
    case SRC_HERBSEED:
        snprintf(what, whatN, "%s", gLifeSkills[LIFE_HERBS].name);
        snprintf(where, whereN, "Herb picking");
        snprintf(note, noteN, "Seed");
        break;
    case SRC_FEAT:
        snprintf(what, whatN, "Feat");
        snprintf(where, whereN, "%s", gAchs[s->ref].name);
        snprintf(note, noteN, "%s", Ach_Claimed(s->ref) ? "Claimed" : Ach_Done(s->ref) ? "Done" : "");
        break;
    case SRC_PRIZE:
        snprintf(what, whatN, "%s", gPrizeSrc[s->ref].what);
        snprintf(where, whereN, "%s", gPrizeSrc[s->ref].when);
        break;
    case SRC_ROLL: {
        const ItemData *d = &gItems[s->ref];
        u8 kind = d->set < SET_COUNT ? gSets[d->set].kind : 0xFF;
        if (kind == 1 || kind == 2) {
            snprintf(what, whatN, "Bosses");
            snprintf(note, noteN, "Lv %d-%d", d->reqLevel > 5 ? d->reqLevel - 5 : 1, d->reqLevel + 15);
        } else {
            snprintf(what, whatN, "Any monster");
            snprintf(note, noteN, "Lv %d-%d", d->reqLevel > 1 ? d->reqLevel - 1 : 1, d->reqLevel + 6);
        }
        snprintf(where, whereN, "%s", kind == 0 ? "Gear drop, the Armorer" : "Gear drop");
        break;
    }
    }
}

u8 Source_Ink(const Source *s, u16 item)
{
    switch (s->kind) {
    case SRC_MOB: {
        MobId m = (MobId)s->ref;
        int i = Drops_ListIndex(m, item);
        if (i >= 0 && ((gPlayer.mobDropsFound[m] >> i) & 1))
            return TC_GREEN;
        return Bestiary_Known(m) ? TC_WHITE : TC_MUTED;
    }
    case SRC_QUEST:
        return gQuest.state[s->ref] == QS_DONE ? TC_GREEN : TC_WHITE;
    case SRC_MOUNT:
        return Mount_Owned(s->ref) ? TC_GREEN : TC_WHITE;
    case SRC_BOOK:
    case SRC_CROP:
        return TC_GOLD;
    case SRC_FEAT:
        return Ach_Claimed(s->ref) ? TC_GREEN : TC_WHITE;
    default:
        return TC_WHITE;
    }
}

u16 Source_Follow(const Source *s)
{
    if (s->kind == SRC_BOOK)
        return s->ref;
    if (s->kind == SRC_CROP)
        return s->a2;
    return ITEM_NONE;
}
