// World: which zones you've visited (the world map's fog of war) and the
// main questline. Zones/links/story are data (content/maps.json, world.json).
#pragma once
#include <nds.h>
#include "gen/assets.h"

void World_Reset(void);                 // new game: nothing visited, story step 0
void World_OnArrive(u32 level);         // mark visited; finishing a story step shows a toast
bool World_Visited(u32 level);
bool World_Frontier(u32 level);         // not visited, but linked to a visited zone (travel target)
bool World_Linked(u32 a, u32 b);
// Completes the current story step if `level` is its goal and the player meets its minLevel.
// Called on arrival and once a second (so levelling up inside the goal zone completes it).
void World_CheckStory(u32 level);
bool World_StoryLocked(void);           // current step needs a higher player level

u8 World_StoryStep(void);               // == STORY_COUNT when the main story is done
const StoryStep *World_StoryGoal(void); // NULL when done

// Closest visited town to `from` on the world map (excluding `from`), -1 if none.
int World_NearestTown(u32 from);
// the level whose world-map dot stands for `level`: itself, or for a room / interior (no dot) the zone its door
// leads out to (the Staffing Agency -> Peridot); -1 if none is found
int World_MapLevel(int level);

// save glue (hash lists keep saves valid when maps are added/reordered)
#define WORLD_SAVE_MAPS 512    // save: visited[64] + visitedExt[192] + visitedMore[256] (v55)
void World_Capture(u32 visited[WORLD_SAVE_MAPS], u8 *storyStep);
// (ui_journal.c) the Journal's story road: how many of its flags the hero has walked to, + 1, for the save
u8 Road_Save(void);
void Road_Load(u8 saved);                       // after the quests; 0 (or more than there are) = never written
void Road_Reset(void);                          // a new hero
void World_Apply(const u32 visited[WORLD_SAVE_MAPS], u8 storyStep);
