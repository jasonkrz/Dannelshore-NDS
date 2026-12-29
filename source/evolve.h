// The Mob class's evolution:
// stages by level (classes.json "evolve", gEvolve). Everyone starts a Ribbon Pig and grows into
// a Wild Boar; at EVOLVE_BRANCH_LV the hero picks a path (Hide / Fang / Brute: boars and bears, wolves and wolfmen, golems and a yeti)
// on the Evolve page (ui_evolve.c), and each later stage of that path is a bigger monster with its own stat bonus and
// a signature skill that hits harder. The stage is the hero's form (skill.c Skill_FormSpecies); reaching one plays a
// short transformation. The path is saved (v46).
#pragma once
#include <nds.h>
#include "combat.h"
#include "gen/assets.h"

int Evolve_Stage(void);                 // gEvolve index of the hero's stage, -1 = not the evolving class
MobId Evolve_Form(void);                // its form, MOB_NONE = not the evolving class
int Evolve_NextStage(u8 path);          // the next stage on this path (0 = the hero's own), -1 = none
void Evolve_AddMods(StatBlock *s);      // the stage's stat bonus (Player_RecalcStats, via Skill_AddMods)
s32 Evolve_SkillPct(u16 skillId);        // the stage's +% damage for this skill
bool Evolve_PathOpen(void);             // the evolving class at the branch level with no path yet
u32 Evolve_ChangeCost(void);            // meso to switch to another path once one is taken
bool Evolve_SetPath(u8 path);           // 1..EVOLVE_PATHS (pays the change cost if a path was set); true if done
void Evolve_Sync(void);                 // after a load / class change: take the stage as it is, no transformation
void Evolve_Update(void);               // per frame: a new stage plays the transformation
