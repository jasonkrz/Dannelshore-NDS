#include "rep.h"
#include "world.h"
#include "quest.h"
#include <stdio.h>
#include <string.h>
#include "player.h"
#include "save.h"
#include "text.h"
#include "ui_common.h"

_Static_assert(LEVEL_COUNT <= WORLD_SAVE_MAPS, "raise WORLD_SAVE_MAPS (and SAVE_VERSION)");

static bool sVisited[LEVEL_COUNT];
static u8 sStory = 0xFF;                // the chapter last seen (0xFF: not yet looked at since a load)
static u32 sVisitStamp;                 // bumps whenever sVisited changes (World_NearestTown's cache)

void World_Reset(void)
{
    sVisitStamp++;
    memset(sVisited, 0, sizeof sVisited);
    sStory = 0xFF;
}

bool World_Visited(u32 level) { return level < LEVEL_COUNT && sVisited[level]; }

bool World_Linked(u32 a, u32 b)
{
    for (int i = 0; i < LEVEL_LINK_COUNT; i++)
        if ((gLevelLinks[i][0] == a && gLevelLinks[i][1] == b) || (gLevelLinks[i][0] == b && gLevelLinks[i][1] == a))
            return true;
    return false;
}

bool World_Frontier(u32 level)
{
    if (level >= LEVEL_COUNT || sVisited[level])
        return false;
    for (int i = 0; i < LEVEL_LINK_COUNT; i++) {
        u16 a = gLevelLinks[i][0], b = gLevelLinks[i][1];
        if ((a == level && sVisited[b]) || (b == level && sVisited[a]))
            return true;
    }
    return false;
}

void World_OnArrive(u32 level)
{
    if (level >= LEVEL_COUNT)
        return;
    sVisited[level] = true;
    sVisitStamp++;
    World_CheckStory(level);
    Quest_OnVisit(level);                           // quest visit goals
}

// The main story was three steps done by arriving in a zone, apart from the quests: reaching
// Leighwraldi put "Return to Cresthill" up while Act 1 still had Fergus to find. Now the chapters (world.json story)
// are done by the act quests (StoryStep.until turned in), and the step the map, the Journal and the quest card show
// is the main quest you are on (quest.c Quest_MainNow): its name, its level, where it wants you.
u8 World_StoryStep(void)
{
    int i = 0;
    while (i < STORY_COUNT && (gQuest.state[gStory[i].until] == QS_DONE ||
                               (gStory[i].orUntil < QUEST_COUNT && gQuest.state[gStory[i].orUntil] == QS_DONE)))
        i++;
    return (u8)i;
}

bool World_StoryLocked(void)
{
    int q = Quest_MainNow();
    return q >= 0 && gQuest.state[q] != QS_ACTIVE && gPlayer.level < gQuests[q].lv;
}

void World_CheckStory(u32 level)                // (main.c, each second) a chapter closed: its toast
{
    (void)level;
    u8 now = World_StoryStep();
    if (sStory != 0xFF && now > sStory) {
        char buf[48];
        if (now < STORY_COUNT)
            snprintf(buf, sizeof buf, "Story: %s", gStory[now].title);
        else
            snprintf(buf, sizeof buf, "Main story complete!");
        Ui_Toast(buf, TC_GOLD);
    }
    sStory = now;
}

const StoryStep *World_StoryGoal(void)
{
    static StoryStep s;
    u8 ch = World_StoryStep();
    if (ch >= STORY_COUNT)
        return NULL;
    int q = Quest_MainNow(), at = Quest_MainLevel(q);
    s = gStory[ch];
    if (q >= 0) {
        s.title = gQuests[q].name;
        s.minLevel = gQuests[q].lv;
        if (at >= 0 && at < LEVEL_COUNT && gLevels[at].wx >= 0)
            s.goal = (u16)at;
    }
    return &s;
}

int World_MapLevel(int level)
{
    // a room inside a room inside a district: up to 4 steps out; doors lead further in, never out
    for (int hop = 0; hop < 5 && level >= 0 && level < LEVEL_COUNT && gLevels[level].wx < 0; hop++) {
        const LevelInfo *l = &gLevels[level];
        int out = -1;
        for (int p = 0; p < l->portalCount && out < 0; p++) {
            int d = gPortals[l->portalFirst + p].dest;
            if (d < LEVEL_COUNT && d != level && !gPortals[l->portalFirst + p].door)
                out = d;
        }
        for (int p = 0; p < l->portalCount; p++)     // the Unsteady Tower's floors: down its hoist to the road
            if (gPortals[l->portalFirst + p].hoist)
                out = gPortals[l->portalFirst + p].dest;
        level = out;
    }
    return level >= 0 && level < LEVEL_COUNT && gLevels[level].wx >= 0 ? level : -1;
}

int World_NearestTown(u32 from)
{
    // Cached per (from, visited set) (perf): a Hearth skill on a hotkey asks every frame (the HUD's key
    // readiness, auto-hunt's skill pick, Skill_Check), and each answer walked all LEVEL_COUNT LevelInfos.
    static u32 sFrom = 0xFFFFFFFF, sAt, sRepAt;
    static int sBest;
    if (from == sFrom && sAt == sVisitStamp && sRepAt == Rep_Epoch())
        return sBest;
    const LevelInfo *f = &gLevels[from];
    int out = World_MapLevel((int)from);             // inside a house / a district: measure from its town
    if (out >= 0)
        f = &gLevels[out];
    int best = -1;
    s32 bestD = 0x7FFFFFFF;
    for (int i = 0; i < LEVEL_COUNT; i++) {
        const LevelInfo *l = &gLevels[i];
        if (!l->town || l->wx < 0 || (u32)i == from || !sVisited[i] || Rep_HostileLevel(i))   // (rooms and districts:
            continue;                                                                       // their town's dot:
                                                                                            // not a town out for you)
        s32 dx = l->wx - f->wx, dy = l->wy - f->wy;
        s32 d = f->wx < 0 || l->wx < 0 ? 0x7FFFFFF0 : dx * dx + dy * dy;
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    sFrom = from;
    sAt = sVisitStamp;
    sRepAt = Rep_Epoch();
    sBest = best;
    return best;
}

void World_Capture(u32 visited[WORLD_SAVE_MAPS], u8 *storyStep)
{
    int n = 0;
    for (int i = 0; i < LEVEL_COUNT; i++)
        if (sVisited[i])
            visited[n++] = gLevelHash[i];
    *storyStep = World_StoryStep();           // (the hero card's chapter)
}

void World_Apply(const u32 visited[WORLD_SAVE_MAPS], u8 storyStep)
{
    World_Reset();
    for (int k = 0; k < WORLD_SAVE_MAPS; k++)
        for (int i = 0; i < LEVEL_COUNT && visited[k]; i++)
            if (gLevelHash[i] == visited[k])
                sVisited[i] = true;
    sVisitStamp++;
    (void)storyStep;                            // the chapter comes from the quests now
    sStory = 0xFF;
}
