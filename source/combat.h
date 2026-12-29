// Combat math: MS Classic formulas (per MeowDB's published reference) with
// modern multiplier layers (dmg%, boss/normal%, final%, def ignore) on top.
// Integer/fixed-point only. tools/combat_ref.py is the executable reference
// and the source of truth for the rules; keep both in sync.
#pragma once
#include <nds.h>
#include "data_types.h"
#include "gen/assets.h"

typedef struct { s32 v[STAT_COUNT]; } StatBlock;

typedef struct AttackSpec {
    s16 skillPct;           // 100 = basic attack; 0 = no damage (status only)
    u8 action;              // AttackAction; 0xFF = weapon default
    bool magic;             // spell (uses MATK/INT branch)
    u8 hits;                // damage lines per target (0 treated as 1)
    s8 critBonus;           // + crit rate %
    u8 status;              // StatusKind applied on hit
    u8 statusChance;        // %
    u16 statusTicks;
    s16 statusPower;        // blind: miss %; poison: % of the hit per second
    u8 lifestealPct;        // % of damage dealt returned as HP
    u8 hitFx;               // FxId on each target hit (FX_NONE)
    u8 bossCapPct;          // a boss takes at most this % of its max HP from the whole attack (0 = no cap)
    u8 exploit, exploitPct; // (rotations) + exploitPct % on a foe under StatusKind exploit
    bool consume;           // ... and the debuff is used up (spores: + exploitPct per stack)
    bool groundOnly;        // a dash along the ground (charge skills): fliers aren't hit
    u8 ammoAtt;             // + ATT of the star thrown (items.json use.att)
    u8 element;             // Element, ELEM_NONE = plain
    bool noKill;            // a companion pet's strike: leaves the monster at 1 HP at least
} AttackSpec;

typedef struct {
    s32 damage;             // 0 on miss
    bool miss, crit;
} HitResult;

void Stats_Add(StatBlock *s, const StatMod *mods, u8 count);

// Stat-window style range for a basic attack (no defense/level/crit).
s32 Combat_Might(const StatBlock *s, u8 weaponType, bool magic);
void Combat_DamageRange(const StatBlock *s, u8 weaponType, s32 *minOut, s32 *maxOut);
void Combat_MagicRange(const StatBlock *s, s32 *minOut, s32 *maxOut);   // a 100 % spell, before the mob's defence

HitResult Combat_PlayerHitsMob(const StatBlock *s, u16 playerLevel, u8 weaponType,
                               const AttackSpec *atk, const MobStats *mob, s32 elemPm);

// (docs/ELEMENTS.md) what a hit of this element is worth on that monster, in thousandths: weak +25 %, resisted
// -25 %, half of that on a boss, never immune. gNecroPierce: % of a Necrotic resistance the hero ignores (Necrotic Mastery).
#define ELEM_PM      250
#define ELEM_PM_BOSS 125
extern u8 gNecroPierce;
s32 Combat_ElemPm(MobId species, bool boss, u8 element);
u8  Combat_StatusElem(u8 status);           // the element of a status by itself (burn: fire ...), ELEM_NONE = none

// Contact damage a mob deals to the player after the player's WDEF and the level gap (combat.c: from Lv 30 a gear
// check against the WDEF a hero of the monster's level should wear).
s32 Combat_MobTouch(const MobStats *mob, const StatBlock *s, u16 playerLevel, u8 armorRefPct);

// The WDEF a hero of level L should wear, for the median class:
// between a green and a blue loadout (4.5 L, + 0.5 a level past 40). combat.c scales it by the
// class's armour (classes.json armor_ref_pct: a Barbarian's plate 155 %, a Tinkerer's coat 66 %) and squares the gap,
// so the check measures the gear's tier, not its weight: greens ~1.1-1.4x, blues ~0.85x, purples ~0.75x.
#define MOB_DEF_REF(L) ((9 * (L) + ((L) > 40 ? (L) - 40 : 0)) / 2)

// A touch the hero avoids (EVA vs the monster's ACC, MapleStory avoidability): mob.c shows MISS.
#define AVOID_MAX_PCT 35
s32 Combat_HitPct(s32 acc, s32 playerLevel, s32 mobLevel, bool boss);   // the hero's chance to hit, %
s32 Combat_AccNeed(s32 level);     // the ACC that always hits a monster of this level (this hero's class)
s32 Combat_HitZone(int level);   // the same against the highest monsters of gLevels[level] (the world map's zone card)
bool Combat_MobMisses(const MobStats *mob, const StatBlock *s);

// Derived combat stats (ACC, EVA, WDEF, MDEF) for a class at a level, added into s.
void Combat_AddDerived(StatBlock *s, u8 accKind, u16 level);
