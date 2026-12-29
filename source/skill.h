// Class skills: one data-driven executor for every skill in content/skills.json.
//   attack  : melee / ranged / projectile / breath / aura shapes, multi-hit,
//             charge, explode, pierce, lifesteal, crit bonus, status effects
//   buff    : timed stat mods, shape-shift forms, temporary HP shields
//   summon  : raised undead (map's own mob sprites, translucent) / turrets
//   hearth  : channel, then travel to the nearest town
//   passive : stat mods by level + unlocks (armor / weapons / croft)
// Skill state lives in gPlayer (levels, hotkeys, cooldowns, buffs); this
// module also owns projectiles and summons.
#pragma once
#include <stddef.h>
#include "data_types.h"
#include <nds.h>
#include "combat.h"
#include "gen/assets.h"

// The hot-bar:
// six slots, A Y X and, while R is held, R+A R+Y R+X. Three presets, picked on the
// bottom screen's header; the live one is gPlayer.hotkey / hotItem.
#define HOTKEY_KEYS   3         // the keys that cast: A, Y, X
#define HOTKEY_ROW    3         // slots per row
#define HOTKEY_COUNT  6         // slots: A Y X, then R+A R+Y R+X
#define HOTKEY_SHIFT  KEY_R     // held: the second row
#define HOTBAR_PRESETS 3
#define KILL_MP_PCT 34          // a kill_heal passive's MP: this % of the HP share it gives
#define SKILL_LIFE_COST_X 2     // a life-cost subclass pays its skills' MP price x this in HP
#define AUTO_LIFE_FLOOR_PCT 40  // ... and auto-hunt stops paying it under this % of MaxHP (it attacks plainly)
#define HOTKEY_BASIC 0xFE       // the weapon's basic attack
#define HOTKEY_EMPTY 0xFF
#define SKILL_SP_PER_LEVEL 1    // SP total = level (3 -> 2 -> 1; MapleStory caps 5/10/20/30, tools/skill_caps_2026_11_15.py)
#define SKILL_SP_BEGINNER  2    // a Beginner: 2 a level (Skill_SpTotal; tools/make_test_save.py, balance_sim.py)
#define BEGINNER_ROWS 9         // a Beginner's tree rows open at Lv 1, 3, 6, 9, 12, 20, 35, 50, 70 (Skill_TierLevel)

typedef enum {
    CAST_OK, CAST_EMPTY, CAST_NOT_LEARNED, CAST_PASSIVE, CAST_COOLDOWN,
    CAST_NO_MP, CAST_NO_AMMO, CAST_IN_TOWN, CAST_NO_TOWN,
    CAST_NO_FORM, CAST_NO_SHIELD, CAST_NO_HP,       // (subclasses)
    CAST_FORM_TAKEN,
    CAST_SEALED,                                    // the Seal ailment: basic attacks only
} CastResult;

extern const u16 gHotkeyKeys[HOTKEY_KEYS];
extern const char *const gHotkeySlotName[HOTKEY_COUNT + 1];   // "A" .. "R+X", "L"
extern const char *const gCastResultText[];

const SkillData *Skill_Def(u8 idx);             // class skill index -> data (NULL if none)
u8 Skill_Count(void);                           // skills of the current class
s32 Skill_Val(const LvScale *v, u8 lv, u8 maxLv);
u8  Skill_Element(const SkillData *s);          // its element for this hero (a subclass may turn it), ELEM_NONE
static inline s32 Skill_At(const SkillData *s, const LvScale *v, u8 lv) { return Skill_Val(v, lv, s->maxLevel); }
u8 Skill_GearBonus(u8 idx);                     // worn gear's "+N" to class skill idx (counts only once it's learned)
u8 Skill_EffLv(u8 idx);                         // learned level + gear bonus (0 if unlearned): what effects use
bool Skill_Granted(u8 idx);                      // another subclass's skill, granted by worn gear ("+N")

u16 Skill_SpTotal(void);
u16 Skill_SpFree(void);
u16 Skill_SpSpent(void);                        // the class's own skills' learned levels (SP)
u32 Skill_RespecCost(void);                     // meso to take every SP back (the Memory Keeper, ui_respec.c)
bool Skill_RespecSp(void);
bool Skill_LevelUp(u8 idx);                     // spend 1 SP
u16 Skill_TierLevel(u8 row);                    // player level that opens a tree row
bool Skill_BuffTimer(u8 idx, u32 *left, u32 *total);   // running buff: ticks left / full duration
bool Skill_CdTimer(u8 idx, u32 *left, u32 *total);     // on cooldown: ticks left / full cooldown
u8 Skill_IndexOf(u16 skillId);                   // class skill index, 0xFF if not in this class
const char *Skill_Locked(u8 idx, char *buf, size_t n);  // reason it can't be learned yet, NULL if it can
bool Skill_Unlocked(u8 unlock);                 // any learned passive with this unlock
bool Skill_BuffRunning(void);       // a buff skill of the hero's, a dish or a tonic is on
void Skill_AddMods(StatBlock *s);               // passives + running buffs (Player_RecalcStats)
u16 Skill_LifeTotal(void);                      // life levels earned past 1, every life skill (Handyman)
s32 Skill_LifeVal(const SkillMod *m);           // a life_stats mod at the current life total
void Skill_ResetForClass(void);                 // after a class change: levels 0, timers clear, default hotkeys
void Skill_AutoBind(u8 idx);                    // put a newly learned active on a free hotkey

CastResult Skill_Check(u8 idx);                 // idx = class skill index or HOTKEY_BASIC
void Skill_Begin(u8 idx);                       // pay MP/ammo, start cooldown
void Skill_Execute(u8 idx);                     // at the hit frame
void Skill_BasicAttack(void);
u8 Skill_ChargePx(u8 idx);                      // dash distance for charge skills (0 = none)
bool Skill_HotkeyReady(int k);
int Hotkey_Slot(int key, u16 held);             // key 0..2 (A Y X) -> slot, R held: the second row
void Hotbar_Store(void);                        // the live bar -> its preset
void Skill_SetChanged(void);                    // (loadout.h) other points or gear: the buffs, summons and stance of
                                                // skills the hero no longer has end
void Hotbar_Select(u8 n);
bool Hotbar_Empty(u8 n);                        // preset n as a new hero's: the basic attack alone
void Hotbar_Copy(u8 n);                         // the bar in use, into preset n                       // switch preset (stores the live one first)

// Auto-hunt: best thing to do against a target `dist` px away on this floor.
// Returns class skill index or HOTKEY_BASIC; *reach = distance it works from.
u8 Skill_AutoPick(s32 dist, s32 *reach);
// auto-hunt leaves this attack alone for a while: it hasn't been hitting anything (autohunt.c NOHIT_*)
void Skill_AutoAvoid(u8 skill, u16 frames);
// auto-hunt picks from every learned skill, on the bar or
// not; the skill card's Auto switch takes one out of its choices
bool Skill_AutoOn(u8 idx);
void Skill_AutoToggle(u8 idx);
// MP the skills auto-hunt wants next would cost (MP ignored when choosing; 0 = none needs MP).
s32 Skill_AutoMpNeed(void);

void Skill_Update(void);                        // per frame: timers, regen, projectiles, summons
void Skill_UltContinue(void);                   // the map ultimate's remaining hits, a few kills a frame
void Skill_Draw(void);
void Skill_OnMapChange(void);
// a pet's / the dog's strike as a nip: small jaws on `mob`, the blow when they shut
void Skill_PetBite(int mob, const struct AttackSpec *a, s8 dir);
s32 Skill_AbsorbShield(s32 dmg);                // Armor Up: returns damage left over
u16 Skill_UltimateCdSeconds(void);             // the map-wide ultimate's cooldown left (save v48)
void Skill_SetUltimateCdSeconds(u16 s);
void Skill_RefundIfOverspent(void);             // after a load: more SP spent than earned -> every skill back to 0
u8 Skill_Combo(void);                           // Samurai combo points (0..COMBO_MAX)
#define COMBO_MAX 5
s32 Skill_GuardPct(void);                       // % less damage taken from running buffs (guard_pct), max 75
int Skill_AirJump(void);                       // the learned double jump's height %, its scrap burned; 0 = none
bool Skill_CheatDeath(s32 hpBefore);           // a killing blow: a ready cheat_death_pct / Hard Shell skill saves you (true)
void Skill_SetRuneBonus(u8 pct);                  // next Skill_Execute: +pct% power (stylus rune)
u32 Skill_ConstructsWanted(void);   // construct.h: the machines this hero's skills place, a bit each
void Skill_MoanderNear(s32 x);      // his dead rise at x: a Flesh Construct looks up (drawn only)
bool Skill_ConstructOut(u8 id);     // one of them stands on this map
bool Skill_OamLent(int oam);        // a node's sprite a construct has now
int Skill_FreeSummonOam(void);                  // the last free summon sprite, -1 = all out (a seated mount borrows it)
MobId Skill_FormSpecies(void);
bool Skill_IsSheep(void);                    // ... now: no weapon, no skills
bool Skill_Polymorph(MobId as, u16 ticks);   // (bossfight.c MECH_POLY) the hero looks like this for a while (its art loaded); 0 ticks: over // MobSpecies the player looks like, MOB_NONE = human
u8 Skill_FormsWanted(MobId *out, u8 max);       // the forms this hero can take (kept loaded on every map)
bool Skill_RaisesDead(void);                    // this class's ghosts wear the map's own monsters
bool Skill_SummonUses(MobId s);                 // a summon out wears this species
bool Skill_IsFormSpecies(MobId s);              // one of them
void Skill_HearthArrive(void);                  // channel finished

// Tinkerer gadgets: turret cap, turret HP, detonate, overcharge, scrap workshop tiers.
#define GADGET_TIER_MAX  5
#define GADGET_TIER_DMG  15             // % turret damage per tier
#define GADGET_TIER_TIME 10             // % turret duration per tier
#define GADGET_TIER_HP   20             // % turret HP per tier
u8 Skill_GadgetTier(void);
void Skill_SetGadgetTier(u8 tier);
u16 Skill_GadgetTierCost(u8 tier);      // scrap for tier -> tier + 1
// The key of a turret skill pressed while it recharges: blow up every turret out. True if any.
bool Skill_Detonate(u8 idx);
void Skill_OnKillScrap(void);           // a Tinkerer's kill: sometimes scrap
void Skill_OnKill(s32 x, s32 y, bool boss);   // Soul Harvest's heal, Corpse Explosion's burst
bool Skill_GhostIntercept(void);        // a ghost takes this touch (Raise Dead's guard_pct)
void Skill_OnDodge(void);               // a dodged blow: dodge_combo / dodge_buff_s passives
void Skill_OnHeroCrit(void);            // the hero landed a crit: crit_heal_pct passives

// summons with HP (the Necromancer's skeletons, turrets): monsters' threat targets (mob.c), HP bars
bool Skill_SummonTarget(int slot, s32 *x, s32 *y);   // slot is a summon with HP up: its feet
bool Skill_SummonTakeHit(int slot, s32 dmg, bool miss);   // a monster's blow / miss; false = in its i-frames
int Skill_SummonAt(s32 x0, s32 y0, s32 x1, s32 y1);  // a summon with HP overlapping that box, -1 none
int Skill_SummonThreatMul(int slot);                  // its damage counts this many times (golems more)
s32 Skill_SummonTaunt(int slot, s32 mx, s32 my);      // a golem near (mx, my): threat it draws each threat tick
void Skill_BarsInit(void);                            // their HP bars' sprite tiles (main.c, by MobBar_Init)
