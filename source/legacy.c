#include "legacy.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "catchup.h"
#include "achieve.h"
#include "hardcore.h"
#include "player.h"
#include "save.h"
#include "talent.h"
#include "text.h"
#include "ui_common.h"
#include "world.h"
#include "log.h"
#include "onramp.h"
#include "gen/assets.h"
#include "gen/tables.h"
#include "heat.h"
#include "dungeon.h"
#include "life.h"
#include "quest.h"

enum {
    LG_SEASONED, LG_VETERAN, LG_LEGEND, LG_MANY_HANDS, LG_FULL_COMPANY, LG_PATH_CHOSEN, LG_ALL_PATHS, LG_CHARTER,
    LG_LEGENDARY, LG_EXALTED3, LG_IRONBLOOD, LG_UNBROKEN, LG_DEATHLESS, LG_GAUNTLET, LG_UNDYING, LG_REMEMBERED,
    LG_CLASS_LINE, LG_ALL_LINES, LG_LIFE_LEGEND, LG_HEAT20,        // the big account feats
    LG_HEAT10, LG_HEAT_ALL,                                         // the heat feats
};
_Static_assert(LG_HEAT_ALL + 1 == LEGACY_COUNT && LEGACY_COUNT <= 32, "gLegacy rows vs LEGACY_COUNT / the done bits");

const LegacyDef gLegacy[LEGACY_COUNT] = {
    [LG_SEASONED]      = { "First Steel", "A hero reaches Lv 30", NULL, LP_EXP, 2, false, false },
    [LG_VETERAN]       = { "Tried and True", "A hero reaches Lv 60", NULL, LP_MESO, 3, false, false },
    [LG_LEGEND]        = { "Living Legend", "A hero reaches Lv 120", "Living Legend", LP_EXP, 3, false, false },
    [LG_MANY_HANDS]    = { "Many Hands", "Heroes of 3 classes reach Lv 30", NULL, LP_DROP, 2, false, false },
    [LG_FULL_COMPANY]  = { "The Full Company", "Heroes of all 8 classes reach Lv 30", "Captain of the Company", LP_EXP, 5,
                           false, false },
    [LG_PATH_CHOSEN]   = { "Paths Chosen", "Heroes walk 4 different subclasses", NULL, LP_MESO, 2, false, false },
    [LG_ALL_PATHS]     = { "Every Road", "A subclass chosen in all 8 classes", "Pathfinder", LP_DROP, 3, false, false },
    [LG_CHARTER]       = { "The Charter Kept", "A hero finishes the main story", "Charter-Bound", LP_DROP, 3, false, true },
    [LG_LEGENDARY]     = { "Legend in Hand", "A hero wears a Legendary item", NULL, LP_DROP, 2, false, false },
    [LG_EXALTED3]      = { "Beloved", "Exalted with 3 towns, across heroes", "the Beloved", LP_MESO, 3, false, false },
    [LG_IRONBLOOD]     = { "Ironblood", "A Hardcore hero reaches Lv 20", "Ironblood", LP_EXP, 2, true, false },
    [LG_UNBROKEN]      = { "Unbroken", "A Hardcore hero reaches Lv 50", "the Unbroken", LP_DROP, 3, true, false },
    [LG_DEATHLESS]     = { "Deathless", "A Hardcore hero reaches Lv 100", "the Deathless", LP_EXP, 5, true, false },
    [LG_GAUNTLET]      = { "Iron Gauntlet", "A Hardcore hero clears a Hard dungeon", "Gauntlet-Runner", LP_MESO, 3, true,
                           false },
    [LG_UNDYING]       = { "Undying", "A Hardcore hero finishes the main story", "the Undying", LP_DROP, 5, true, true },
    [LG_REMEMBERED]    = { "Remembered", "A Hardcore hero falls at Lv 20 or more", "Keeper of Graves", LP_NONE, 0, true,
                           false },
    [LG_CLASS_LINE]    = { "Sworn to the Calling", "A hero finishes their class quests", NULL, LP_EXP, 2, false, false },
    [LG_ALL_LINES]     = { "Every Calling", "Class quests finished in all 8 classes", "Master of Callings", LP_EXP, 5,
                           false, false },
    [LG_LIFE_LEGEND]   = { "Master's Tool", "A hero takes up a Legendary life tool", NULL, LP_MESO, 3, false, false },
    [LG_HEAT20]        = { "Into the Furnace", "A Hard dungeon cleared at heat 20", "Furnace-Born", LP_DROP, 5, false,
                           false },
    [LG_HEAT10]        = { "Kindled", "A Hard dungeon cleared at heat 10", "the Kindled", LP_DROP, 2, false, false },
    [LG_HEAT_ALL]      = { "Trial by Fire", "Every Hard dungeon cleared at heat 10", "Flamewalker", LP_DROP, 3, false,
                           false },
};

static LegacySave sLeg;

bool Legacy_Done(int i) { return i >= 0 && i < LEGACY_COUNT && (sLeg.done >> i & 1); }

int Legacy_DoneCount(void)
{
    int n = 0;
    for (int i = 0; i < LEGACY_COUNT; i++)
        n += Legacy_Done(i);
    return n;
}

const char *Legacy_Name(int i) { return gLegacy[i].secret && !Legacy_Done(i) ? "???" : gLegacy[i].name; }
const char *Legacy_Desc(int i) { return gLegacy[i].secret && !Legacy_Done(i) ? "Hidden until it happens" : gLegacy[i].desc; }

static int Bits(u32 v)
{
    int n = 0;
    for (; v; v &= v - 1)
        n++;
    return n;
}

static bool WearsLegendary(void)
{
    for (int s = 0; s < SLOT_COUNT; s++) {
        u16 it = gPlayer.equip[s];
        if (it != ITEM_NONE && it < ITEM_COUNT && gItems[it].rarity == RARITY_LEGENDARY)
            return true;
    }
    return false;
}

static bool LifeLegend(void)
{
    for (int k = 0; k < LIFE_SAVE_SKILLS; k++) {
        u16 it = Life_ToolOn(k);
        if (it && it < ITEM_COUNT && gItems[it].rarity == RARITY_LEGENDARY)
            return true;
    }
    return false;
}

static bool HeatAny(int h)
{
    for (int d = 0; d < DUNGEON_COUNT; d++)
        if (Heat_Best(d) >= h)
            return true;
    return false;
}

static bool HeatEvery(int h)                        // every dungeon with a Hard mode
{
    for (int d = 0; d < DUNGEON_COUNT; d++)
        if (Dungeon_HasHard(d) && Heat_Best(d) < h)
            return false;
    return true;
}

// every class-only quest of this hero's class done (a Beginner's don't count)
static bool ClassLineDone(void)
{
    int n = 0;
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuests[q].classId != gPlayer.classId)
            continue;
        if (gQuest.state[q] != QS_DONE)
            return false;
        n++;
    }
    return n > 0;
}

static bool Met(int i)
{
    u16 lv = gPlayer.level;
    bool hc = Hardcore_On() && !gHardcore.fallen;
    switch (i) {
    case LG_SEASONED:     return lv >= 30;
    case LG_VETERAN:      return lv >= 60;
    case LG_LEGEND:       return lv >= PLAYER_LEVEL_CAP;
    case LG_MANY_HANDS:   return Bits(sLeg.classes30 & ~1u) >= 3;
    case LG_FULL_COMPANY: return Bits(sLeg.classes30 & ~1u) >= CLASS_COUNT - 1;
    case LG_PATH_CHOSEN:  return Bits(sLeg.specs) >= 4;
    case LG_ALL_PATHS:    return Bits(sLeg.specClasses & ~1u) >= CLASS_COUNT - 1;
    case LG_CHARTER:      return World_StoryStep() >= STORY_COUNT;
    case LG_LEGENDARY:    return WearsLegendary();
    case LG_EXALTED3: {
        int n = 0;
        for (int t = 0; t < REP_TOWN_COUNT; t++)
            n += Catchup_AccountExalted(t);
        return n >= 3;
    }
    case LG_IRONBLOOD:    return hc && lv >= 20;
    case LG_UNBROKEN:     return hc && lv >= 50;
    case LG_DEATHLESS:    return hc && lv >= 100;
    case LG_GAUNTLET:     return hc && gFeatCount[FEAT_HARD] > 0;
    case LG_UNDYING:      return hc && World_StoryStep() >= STORY_COUNT;
    case LG_CLASS_LINE:   return sLeg.chains != 0;
    case LG_ALL_LINES:    return Bits(sLeg.chains & ~1u) >= CLASS_COUNT - 1;
    case LG_LIFE_LEGEND:  return LifeLegend();
    case LG_HEAT20:       return HeatAny(20);
    case LG_HEAT10:       return HeatAny(10);
    case LG_HEAT_ALL:     return HeatEvery(10);
    case LG_REMEMBERED:   return Hardcore_On() && gHardcore.fallen && gHardcore.level >= 20;
    }
    return false;
}

static const char *PerkText(const LegacyDef *d, char *b, int n)
{
    static const char *const kPerk[] = { "", "EXP", "Drop rate", "Meso" };
    if (d->perk == LP_NONE)
        snprintf(b, n, "%s", d->title ? d->title : "");
    else
        snprintf(b, n, "All heroes: %s +%u%%", kPerk[d->perk], d->pct);
    return b;
}

void Legacy_Tick(void)
{
    if (Demo_Active() || !gPlayer.level)
        return;
    u16 cls = (u16)(1u << gPlayer.classId);         // the account's record of this hero
    bool rec = false;
    if (gPlayer.level >= 30 && !(sLeg.classes30 & cls))
        sLeg.classes30 |= cls, rec = true;
    u8 spec = Talent_SpecIdx();
    if (spec < SPEC_COUNT && !(sLeg.specs >> spec & 1))
        sLeg.specs |= 1u << spec, sLeg.specClasses |= cls, rec = true;
    if (gPlayer.classId && !(sLeg.chains & cls) && ClassLineDone())
        sLeg.chains |= cls, rec = true;
    bool any = false;
    for (int i = 0; i < LEGACY_COUNT; i++) {
        if (Legacy_Done(i) || !Met(i))
            continue;
        sLeg.done |= 1u << i;
        if (i < LEGACY_AT)
            sLeg.at[i] = (u32)time(NULL);
        any = true;
        char b[64], p[40];
        snprintf(b, sizeof b, "Legacy: %s. %s", gLegacy[i].name, PerkText(&gLegacy[i], p, sizeof p));
        if (Onramp_Told(ONRAMP_LEGACY))             // earned all the same; told at Lv 9
            Ui_ToastFor(b, TC_GOLD, 300);
        Log("legacy: %s", gLegacy[i].name);
    }
    if (any)
        Player_RecalcStats();
    if (any || rec)
        Save_VaultChanged(true);                    // (the vault is the account's)
}

int Legacy_PerkTotal(u8 perk)
{
    int n = 0;
    for (int i = 0; i < LEGACY_COUNT; i++)
        if (Legacy_Done(i) && gLegacy[i].perk == perk)
            n += gLegacy[i].pct;
    return n;
}

void Legacy_AddMods(StatBlock *s)
{
    s->v[STAT_EXP_RATE] += Legacy_PerkTotal(LP_EXP);
    s->v[STAT_DROP_RATE] += Legacy_PerkTotal(LP_DROP);
    s->v[STAT_MESO_RATE] += Legacy_PerkTotal(LP_MESO);
    if (Hardcore_On() && !gHardcore.fallen) {       // a living Hardcore hero
        s->v[STAT_EXP_RATE] += HC_EXP_PCT;
        s->v[STAT_DROP_RATE] += HC_DROP_PCT;
    }
}

u32 Legacy_Heirlooms(void) { return sLeg.heirlooms; }

void Legacy_OwnHeirloom(int h)
{
    if (h < 0 || h >= 32 || (sLeg.heirlooms >> h & 1))
        return;
    sLeg.heirlooms |= 1u << h;
    Save_VaultChanged(true);                        // (the account's, at once)
}

void Legacy_Capture(LegacySave *s) { *s = sLeg; }
void Legacy_Apply(const LegacySave *s) { sLeg = *s; }
