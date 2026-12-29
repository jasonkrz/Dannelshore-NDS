// The skill web:
// every
// class's skills and talents as one ring of nodes (gWebNodes, tools/skill_web.py, data_types.h WebNode). Your class
// owns a slice: its start node (free), its skills (levelled with SP, skill.c's rules: tier level + prerequisite),
// and three spec branches of stat nodes, talents and a capstone; bridges reach the neighbouring classes' branches;
// Moander's core (each class's hidden spec) is veiled ("???") until its story flag is set and a third of the
// talent points earned. A node other than a skill costs
// one talent point per rank and must touch one you have. Talent points come from your level. The page: ui_skills.c.
#pragma once
#include <nds.h>
#include <stddef.h>
#include "data_types.h"
#include "combat.h"
#include "gen/assets.h"

#define TALENT_POINTS_MAX    60
#define TALENT_FIRST_LEVEL   20         // no talent points (none shown) before this level
#define TALENT_REVEAL_POINTS 7          // a third of the first 21: the core shows itself (with its story flag)
#define WEB_NONE             0xFFFF
#define WEB_SAVE_MAX         128        // web nodes with a rank, by hash (save v37)

u8 Talent_Points(void);                 // earned at this level (0 for the Beginner)
u8 Talent_Spent(void);
u8 Talent_Left(void);
u16 Web_Start(void);                    // your class's start node (WEB_NONE for the Beginner)
bool Web_Mine(u16 n);                   // your class's node or a bridge (others' are only to look at)
u8 Web_Rank(u16 n);                     // talents / stats: ranks taken; skills: the skill's level
bool Web_Have(u16 n);                   // taken (your start always)
bool Web_Veiled(u16 n);                 // the core, still "???"
bool Web_Linked(u16 n);                 // touches a node you have
const char *Web_Why(u16 n, char *buf, size_t sz);   // why it can't take a point now, NULL = it can
bool Web_Learn(u16 n);                  // one more rank / level (toast on why not)
const char *Web_Name(u16 n);
u16 Web_Icon(u16 n);
bool Web_IsHub(u16 n);                  // a subclass's first node: its icon and card
bool Web_OtherSpec(u16 n);              // a node of a subclass the hero didn't pick (dim)                     // UiIcon (skill / talent / keystone / Grist skill)
u8 Web_MaxRank(u16 n);                  // its max rank / level
bool Web_Unbought(u16 n);               // a Grist skill not bought yet: off the web (ui_skills.c)
u8 Web_SkillIndex(u16 n);               // a skill node of your class: its class skill index, else 0xFF
u32 Talent_RespecCost(void);            // meso to take back every talent point
// (R6) the reset's price rises with each one (Talent_RespecCounted) and falls a step a week
u32 Talent_RespecFull(void);            // skills + talents together, at this step
u8 Talent_RespecStep(void);             // the price's multiplier now (1, 2, 4 ...)
void Talent_RespecCounted(void);        // a reset was paid (once for skills + talents together)
void Talent_RespecGet(u8 *uses, u32 *week);   // save.c (v77)
void Talent_RespecSet(u8 uses, u32 week);
bool Talent_Reset(void);
void Talent_ResetForClass(void);        // class change: nothing taken
void Talent_AddMods(StatBlock *s);      // Player_RecalcStats
u16 Talent_DrainPerMille(void);         // HP lost per regen tick (per-mille of max HP), the core's price
// (subclasses) the spec a point has gone into (gSpecs index, 0xFF none yet): it's the hero's subclass,
// the other branches are closed until a talent reset; its rules (SPEC_*) and weapon families (0 = any of the class's)
u8 Talent_SpecIdx(void);
u8 Talent_SpecRules(void);
bool Talent_WeaponOk(u16 item);
bool Talent_SpecGrants(u8 weaponType);  // a weapon family the subclass brings (Blademaster: greatswords)          // an item the subclass may hold (weapon family, shield)

typedef struct { u32 hash; u8 rank, _p[3]; } WebSave;
void Talent_Capture(WebSave out[WEB_SAVE_MAX]);
void Talent_Apply(const WebSave in[WEB_SAVE_MAX]);
void Talent_AutoLoad(const WebSave in[WEB_SAVE_MAX]);
// Loadouts: a snapshot of n rows (Talent_Capture's): the same as now / its subclass (gSpecs, 0xFF none) /
// put it on, free (talents, a subclass's skill levels); false = it needs more points than this level gives (unchanged)
bool Talent_Same(const WebSave *in, int n);
u8 Talent_SnapSpec(const WebSave *in, int n);
bool Talent_Switch(const WebSave *in, int n);
// Talent_Switch: false = the rows held more points than this level gives: none taken, all of them free. The gear
// goes on after it (loadout.c), then Talent_SettleGear: a piece the subclass can't hold goes in the bag (the slots, as bits)
u32 Talent_SettleGear(void);
void Talent_Stash(u8 *out);             // the ranks kept aside (WEB_NODE_COUNT bytes: Loadout_Peek reads another loadout's
void Talent_Unstash(const u8 *in);      // numbers) and back
