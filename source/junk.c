// Etc items nothing needs: see junk.h. The second opinion is tools/junk_report.py (it reads content/ instead).
#include "junk.h"
#include <string.h>
#include <time.h>

#include "croft.h"
#include "event.h"
#include "festival.h"
#include "inventory.h"
#include "life.h"
#include "quest.h"
#include "gen/assets.h"
#include "gen/tables.h"

static u32 sNeed[(ITEM_COUNT + 31) / 32];       // needed whatever the hero has done (built once)
static bool sBuilt;
static u32 sQuest[(ITEM_COUNT + 31) / 32], sAt;  // wanted by a quest not done yet, as of sAt

static void Mark(u32 *set, u16 item)
{
    if (item < ITEM_COUNT)
        set[item >> 5] |= 1u << (item & 31);
}

static void MarkHash(u32 h)
{
    for (int i = 0; h && i < ITEM_COUNT; i++)
        if (gItemHash[i] == h) {
            Mark(sNeed, (u16)i);
            return;
        }
}

static void Build(void)
{
    sBuilt = true;
    for (int r = 0; r < RECIPE_COUNT; r++)
        for (int i = 0; i < gRecipes[r].inCount; i++)
            Mark(sNeed, gRecipeIn[gRecipes[r].inFirst + i].item);
    for (int s = 0; s < LIFE_COUNT; s++)
        Mark(sNeed, gLifeSkills[s].kit);
    for (int t = 0; t < TRAP_COUNT; t++)
        for (int i = 0; i < gTraps[t].baitCount; i++)
            Mark(sNeed, gTrapItems[gTraps[t].baitFirst + i].item);
    for (int c = 0; c < CROP_COUNT; c++)
        Mark(sNeed, gCrops[c].seed);
    for (int k = 0; k < CROFT_TIER_ROWS; k++)
        for (int i = 0; i < 3; i++)
            MarkHash(gCroftTiers[k].item[i]);
    for (int l = 0; l < LEVEL_COUNT; l++)               // a boss summoned with one
        for (int b = 0; b < BOSS_MAX; b++) {
            const BossDef *d = &gLevels[l].bosses[b];
            if (d->species != MOB_NONE && (d->spawn == BOSS_USE || d->spawn == BOSS_TRASH))
                Mark(sNeed, d->item);
        }
    for (int e = 0; e < EVENT_COUNT; e++)               // event tokens (the pie and cake slices, UFO Tokens)
        for (int k = 0; k < gEvents[e].dropCount; k++)
            MarkHash(gEvents[e].drops[k].item);
    for (int f = 0; f < FESTIVAL_COUNT; f++)            // what a festival's daily hand-in asks for (the band's instruments)
        for (int t = 0; t < gFestivals[f].taskCount; t++)
            for (int k = 0; k < gFestivals[f].tasks[t].pickCount; k++)
                MarkHash(gFestivals[f].tasks[t].pick[k]);
    Mark(sNeed, gClawToken);
    Mark(sNeed, ITEM_SCRAP_PLATE);                      // the workshop's gadgets (ui_workshop.c)
    // what only the code spends: the rock's charge (player.c), the
    // coffer keys (mysterybox.c), a pet's food (ui_petcare.c)
    static const u16 kSpent[] = { ITEM_TELEPORT_CHARGE, ITEM_BRASS_SKELETON_KEY, ITEM_SILVER_SKELETON_KEY,
                                  ITEM_GOLDEN_SKELETON_KEY, ITEM_PET_FOOD, ITEM_DRY_TREAT, ITEM_PET_SNACK };
    for (u32 i = 0; i < sizeof kSpent / sizeof kSpent[0]; i++)
        Mark(sNeed, kSpent[i]);
    for (int s = 0; s < SKILL_COUNT; s++)               // what skills burn
        for (int a = 0; a < gSkills[s].ammoCount; a++)
            Mark(sNeed, gSkills[s].ammo[a]);
}

// What the quests not done yet want, in one pass, at most once a second (the Sell page asks for every stack)
static void Quests(u32 now)
{
    sAt = now;
    memset(sQuest, 0, sizeof sQuest);
    for (int q = 0; q < QUEST_COUNT; q++) {
        if (gQuest.state[q] == QS_DONE)
            continue;
        const QuestDef *d = &gQuests[q];
        for (int g = 0; g < d->goalCount; g++) {
            const QuestGoal *go = &gQuestGoals[d->goalFirst + g];
            if (go->kind == QGOAL_ITEM || go->kind == QGOAL_USE)
                Mark(sQuest, go->target);
        }
        for (int c = 0; c < d->choiceCount; c++)
            Mark(sQuest, gQuestChoices[d->choiceFirst + c].takeItem);
    }
}

bool Junk_Needed(u16 item)
{
    if (item >= ITEM_COUNT)
        return true;
    if (!sBuilt)
        Build();
    u16 it = gItems[item].stars && gItems[item].base < ITEM_COUNT ? gItems[item].base : item;   // starred: as the plain
    if ((sNeed[it >> 5] >> (it & 31)) & 1)
        return true;
    u32 now = (u32)time(NULL);
    if (now != sAt)
        Quests(now);
    return (sQuest[it >> 5] >> (it & 31)) & 1;
}

// What a leftover with no price is worth: what a trophy of its quests' level fetches (level x 0.3, x its rarity), at
// least LEFTOVER_MIN. A use goal's item is always that least: its quest hands it out again when it runs short.
#define LEFTOVER_MIN 10
static u32 Leftover(u16 item)
{
    static const u8 kRarity[3] = { 10, 13, 20 };            // tenths
    u32 lv = 0;
    for (int q = 0; q < QUEST_COUNT; q++) {
        const QuestDef *d = &gQuests[q];
        bool its = false;
        for (int i = 0; i < d->rewCount; i++)
            its |= gQuestRewards[d->rewFirst + i].item == item;
        for (int g = 0; g < d->goalCount; g++) {
            const QuestGoal *go = &gQuestGoals[d->goalFirst + g];
            if (go->kind == QGOAL_USE && go->target == item)
                return LEFTOVER_MIN;
            its |= go->kind == QGOAL_ITEM && go->target == item;
        }
        if (its && d->lv > lv)
            lv = d->lv;
    }
    u32 p = lv * 3 * kRarity[gItems[item].rarity < 3 ? gItems[item].rarity : 2] / 100;
    return p > LEFTOVER_MIN ? p : LEFTOVER_MIN;
}

u32 Junk_Price(u16 item)
{
    if (item >= ITEM_COUNT)
        return 0;
    const ItemData *d = &gItems[item];
    if (d->price || d->type != ITYPE_ETC || d->rarity >= RARITY_EPIC)
        return d->price;
    return Junk_Needed(item) ? 0 : Leftover(item);
}

bool Junk_Is(u16 item)
{
    return item < ITEM_COUNT && gItems[item].type == ITYPE_ETC && gItems[item].rarity < RARITY_EPIC && gItems[item].price &&
           !Inv_LifeCat(item) && !Junk_Needed(item);
}
