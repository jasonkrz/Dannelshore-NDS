// Weapon Skills (the ACC part only): a rank per weapon type, raised
// by hitting monsters with that type in hand, up to WSKILL_PER_LEVEL a hero level. A rank gives ACC, nothing else yet (the
// spec's damage, crit and wearing requirement are left out for now).
#pragma once
#include "data_types.h"

#define WSKILL_MAX       16             // types a save holds (WEAPON_TYPE_COUNT of them used), and the most WeaponSkill_List gives
#define WSKILL_PER_LEVEL 5              // cap = 5 x hero level
#define WSKILL_PER_ACC   40             // ranks for 1 ACC
#define WSKILL_NEAR      10             // a monster more than this many levels below the hero teaches nothing
#define WSKILL_OLD_PCT   80             // a save from before v95: % of the cap in every type the hero can wield

int WeaponSkill_List(u8 types[WSKILL_MAX]);     // the types this hero can wield, the one in hand first
u16 WeaponSkill_Rank(int type);
u16 WeaponSkill_Cap(void);
s32 WeaponSkill_Acc(int type);                  // the ACC its rank gives
void WeaponSkill_OnHit(int mobLevel);           // the hero's own attack landed on one monster (mob.c Mobs_ApplyHit)
void WeaponSkill_Reset(void);                   // a new hero
void WeaponSkill_FillOld(void);                 // an older save, once class, level and subclass are loaded
void WeaponSkill_Capture(u16 out[WSKILL_MAX]);
void WeaponSkill_Apply(const u16 in[WSKILL_MAX]);
