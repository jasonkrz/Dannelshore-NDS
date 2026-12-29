// Two-screen boss fights: boss panel on the bottom screen, interruptible Slam casts (bossfight.c).
#pragma once
#include "ui_common.h"

extern const UiPageDef gPageBoss;
void BossFight_Update(void);
bool BossFight_Sways(void);                 // the ground sways: Moander's avatar stares, or dooms
// a cast is winding up: no way off the map, no
// talk, no page over the runes until it lands or is interrupted. False once dead.
bool BossFight_Unshaken(void);              // casting something a stun does not break
bool BossFight_Casting(void);
u16 BossFight_Planted(int mob);          // its crushing blow is on the way: it stands still; frames left
bool BossFight_Spent(int mob);           // ... and has landed: it is open for a second
bool BossFight_NoSlow(void);             // a crushing blow is on the way: no Slow lands till it has (a touch can leave one too)
bool BossFight_CastBy(int mob);          // this one is casting
u8 BossFight_CastMech(int mob);          // ... this (MECH_*; MECH_NONE: nothing)
// the panel is put away (or a page is over
// it) while the fight is on: the header's Boss chip (ui_sub.c) brings it back, over any plain page
bool BossFight_CanOpen(void);
void BossFight_Reopen(void);
int BossFight_Current(void);
// a cheat-death save (Hard Shell, Evasion...) once per boss: true while the engaged boss already took one
// (skill.c Skill_CheatDeath then lets the blow kill); SaveUsed marks it, named on the panel ("Iron Hide: Used")
bool BossFight_SaveSpent(void);
void BossFight_SaveUsed(const char *skill);
// A boss's phase change (mob.c, mobs.json boss_fight): a 4-rune cast now, power % of its touch damage, named
// (NULL = "Slam"). Interrupt it like any Slam.
void BossFight_PhaseCast(int mob, u16 power, const char *name);
// (beta B9) what a Slam would do to the hero now (before guards / shields)
s32 BossFight_SlamDamage(int mob);   // gMobs index
            // gMobs index of the boss you are fighting, -1 = none            // once per frame, after the mobs
// (boss mechanics) a skill landed on gMobs[mob] (mob.c Mobs_ApplyHit): breaks a cast that can be broken
void BossFight_OnSkillHit(int mob);
bool BossFight_Warded(int mob);       // its totems stand (MECH_TOTEM): it takes half damage
// the cast under way, for the top screen's bar under the boss bar (hud.c): frames done of len; false = none
bool BossFight_CastBar(u16 *done, u16 *len);
