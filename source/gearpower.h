// Gear powers (docs/GEAR_POWERS.md). Every piece of gear is worth
// wearing, learning from, or breaking down:
//  - Break down: a piece in the bag becomes Ember Dust, and one of the 65 that teach a power teaches it. Dust and the powers
//    known are the account's (storage.h Storage, the vault file).
//  - Powers: a known power is set on one piece for dust (ItemEnh.pw). The first PW_WORN pieces worn that carry one work, in
//    slot order; the same power twice counts once.
//  - Raise: a piece brought up to the hero's level for dust (ItemEnh.up; the stats: gearlevel.h Gear_BaseStats).
//  - Good against: ItemData.bane, + PW_BANE_PCT % on one slayer group a piece, PW_BANE_MAX % in all.
// content/gear_powers.json (tools/gear_powers_2026_12_28.py) -> gGearPowers (tools/pack_tables.py). What is worn is worked out
// once, in Player_RecalcStats (Pw_Refresh): a hit reads gPw[] and nothing else.
#pragma once
#include "enhance.h"
#include "mob.h"

enum PwFx {                             // content.py GEAR_FX, in capitals; gPw[fx] = its value, 0 = not worn
    PWX_STAT, PWX_FINISH, PWX_FIRST, PWX_CORNERED, PWX_FLIERS, PWX_STREAK, PWX_BEHIND, PWX_DOT_TIME, PWX_POISON, PWX_BURN,
    PWX_SHOCK, PWX_CRIT_CHILL, PWX_CRIT_BLEED, PWX_VS_BURN, PWX_VS_CHILL, PWX_CHAIN, PWX_WILDFIRE, PWX_KILL_HP,
    PWX_SECOND_WIND, PWX_DEFY, PWX_SKIN, PWX_WARD, PWX_THORNS, PWX_REGEN, PWX_IFRAMES, PWX_AILMENT, PWX_POTION, PWX_CLIMB,
    PWX_WIND, PWX_EVADE, PWX_RIPOSTE, PWX_MOUNT, PWX_PET_DMG, PWX_PET_BONUS, PWX_SUMMON_TIME, PWX_MP_COST, PWX_KILL_MP,
    PWX_ECHO, PWX_COFFER, PWX_DUST, PWX_REEL, PWX_GLINT, PWX_CUT, PWX_ZONE, PWX_DISH, PWX_GATHER, PWX_FOOD,
    PWX_HOLY, PWX_COLD, PWX_LIGHTNING, PWX_FIRE, PWX_NECROTIC, PWX_COUNT
};
typedef struct { const char *name, *line; u16 item; u8 fx, stat; s16 v, v2; } GearPower;   // gen/tables.c; saved as index + 1

#define PW_WORN      2
#define PW_BANE_PCT  20
#define PW_BANE_MAX  30
extern s16 gPw[PWX_COUNT], gPw2[PWX_COUNT];

static inline int Pw_Of(const ItemEnh *e) { return e ? e->pw - 1 : -1; }    // the power set on it, -1 = none
int  Pw_Teaches(u16 item);              // the power it teaches, -1 = none
bool Pw_Known(int p);
int  Pw_KnownCount(void);
int  Pw_WornPieces(void);               // worn pieces with a power on them
bool Pw_Working(int slot);              // the power on this worn piece is one of the PW_WORN that work

// ------------------------------------------------------------------ the smith's work (ui_gearpower.c). A const char * is why
// not ("A favourite"), NULL = it can
const char *Pw_WhyNotBreak(int idx);                // the Equip tab's stack
bool Pw_BreakAsk(int idx);                          // rare or better, or upgraded: asked first
int  Pw_Dust(u16 item);                             // Ember Dust it breaks into
bool Pw_Break(int idx, bool *learned);              // false: the vault couldn't be written, nothing changed
int  Pw_SetCost(u16 item);
bool Pw_Set(u16 item, ItemEnh *e, int p);           // p -1: taken off, free
int  Pw_RaiseCost(u16 item, const ItemEnh *e);      // 0 = nothing to raise (Gear_RaiseTo)
bool Pw_Raise(u16 item, ItemEnh *e);

// ------------------------------------------------------------------ at work
void Pw_Refresh(void);                              // what is worn (Player_RecalcStats, before the gear's stats)
void Pw_AddMods(StatBlock *s);                      // powers that are a plain stat, and Wind Runner while it runs
void Pw_Update(void);                               // the timers, one frame
void Pw_Clear(void);                                // another hero: the timers start over
int  Pw_BanePct(MobId sp);                          // what is worn that is good against it, + %
s32  Pw_HitPct(const Mob *m, s32 maxHp, s8 dir);    // + % on this foe, before the blow lands
void Pw_OnHit(Mob *m, s32 dealt, bool crit);        // poison, burn, shock, chill, bleed
s32  Pw_ElemPm(MobId sp, bool boss, u8 element);    // Combat_ElemPm of a blow, part of it turned by the powers worn (thousandths)
u16  Pw_DotTicks(u16 ticks);
void Pw_OnKill(void);
void Pw_OnDodge(void);
bool Pw_Evades(void);                               // this blow misses the hero
s32  Pw_Blow(s32 dmg);                              // a blow on its way in
bool Pw_Defies(void);                               // a deadly one: survived
void Pw_AfterBlow(void);                            // it landed: Second Wind
static inline s32 Pw_Plus(int fx, s32 v) { return gPw[fx] ? v * (100 + gPw[fx]) / 100 : v; }
static inline s32 Pw_Less(int fx, s32 v) { return gPw[fx] ? v * (100 - gPw[fx]) / 100 : v; }
bool Pw_Chance(int fx);
int  Pw_Knob(int skill, int knob);                  // + % on a life skill tool's knob (life.c)
