#pragma once
// Companion pets (content/companions.json).
//
// Every class can own any number of the library's pets (the Croft's menagerie, the Croft's Pet House) and has one of
// them follow at a time. The pet that follows gives its bonuses (scaled by its level, Companion_Level), and the
// collection gives its own at milestones (pets owned). A hunter pet dashes at a monster near you every HUNT_CD
// frames for a part of a basic attack, and never lands the blow that kills (the kill, its EXP and its drops are
// always the hero's). Pets pick nothing up.
//
// Alongside the others that walk with you:
//   - the Hunter's tamed pet and a quest follower (Emberfoot) share OAM_PET; a companion has its own OAM_COMPANION
//     and its own mob slot, and loads last: when the slots or palettes are full it waits, hidden, and comes back
//     once one is free. It never takes a slot the map, a boss or a quest follower needs (Companion_OnMapChange
//     gives its slot back before the map loads; a boss fight sends it home until the fight is over).
//   - Boss fights: the pet steps aside (hidden, no strikes); its bonuses stay.
// Saved in v81 (CompanionSave): owned bits, the one out, and a level + XP byte per pet for Animal Training (a later
// life skill; levels are 1 until then).
#include <nds.h>
#include "data_types.h"
#include "combat.h"

#define COMP_MAX       128                  // save bits
#define HUNT_CD        300                  // frames between a hunter's strikes (5 s)

enum CompSource { CSRC_VENDOR, CSRC_DROP, CSRC_FEAT, CSRC_COLLECTION, CSRC_ENDLESS,
                  CSRC_BATTLE };                // sold for Tamer's Medals (petbattle.h)
enum { COMPF_HUNTER = 1, COMPF_FLIER = 2 };

typedef struct {
    u32 hash;
    const char *name, *desc;
    MobId mob;
    u16 egg;                                // its egg (items.json use.pet)
    u8 rarity;                              // 0 common .. 4 legendary
    u8 flags;                               // COMPF_*
    u8 huntPct;                             // a hunter's strike: % of a basic attack
    const StatMod *mods;
    u8 modCount;
    u8 ailMask, ailPct;                     // ailments it helps you shrug off (bit = AilmentKind), and how often %
    u8 potionPct, wardPct, restedPct;
    u8 source;                              // CompSource
    u8 grantAt;                             // CSRC_COLLECTION: given when you own this many pets
    const char *where;                      // where it comes from, for the Croft ("Drops from Snail")
} CompanionDef;

typedef struct { u8 need; const StatMod *mods; u8 count; } CompMilestone;

typedef struct {
    u8 owned[COMP_MAX / 8];
    u8 active;                              // 0xFF none
    u8 _p[3];
    u8 level[COMP_MAX];                     // Animal Training (later): 0 = 1
    u8 xp[COMP_MAX];
} CompanionSave;                            // 276 B

int Companion_Count(void);                  // pets owned
bool Companion_Owned(int id);
bool Companion_Give(int id, bool toast);    // false: already yours (it stays home until picked)
int Companion_Active(void);                 // -1 none
void Companion_SetActive(int id);           // -1: sends it home
int Companion_Level(int id);                // >= 1 (the Animal Training hook)
s32 Companion_Scale(int id, s32 v);         // a bonus at the pet's level
// Animal Training (petcare.c): pet XP and levels. The cap comes from the skill (petcare.c).
int Companion_XpToNext(int lv);
int Companion_Xp(int id);
bool Companion_GainXp(int id, int xp);       // true = it levelled (stats recalculated)
int Companion_LevelCap(void);                // petcare.c: 2 at Animal Training 1 .. 10 at 49
int Companion_HuntCd(int id);                // a Hunter pet's strike gap in frames, shorter with its level
#define COMP_LEVEL_MAX 10
int Companion_ByEgg(u16 item);              // -1: not an egg
bool Companion_UseEgg(u16 item);            // player.c: the egg's use (it hatches in a nest, not in the bag)

// the Pet House's nests (ui_croft.c, its Nests tab): an egg from the bag warms on the real clock by
// its pet's rarity, then hatches on a tap. The pet joins the menagerie and stays home.
#define PET_NESTS 3
typedef struct { u32 egg, at; } NestSave;   // v90: the egg (item hash, 0 = free), when it was laid in (time)
int Nest_Egg(int slot);                     // the ItemId in it, -1 free
u32 Nest_Left(int slot);                    // seconds until it hatches (0: ready, or free)
u32 Nest_Time(u16 egg);                     // ... from the start
bool Nest_Put(int slot, u16 egg);           // from the bag
int Nest_Hatch(int slot);                   // the new pet's id; -1 = not ready
bool Nest_Holds(u16 egg);
void Nest_Capture(NestSave s[PET_NESTS]);
void Nest_Apply(const NestSave *s);         // NULL: empty
bool Companion_EggWanted(u16 item);         // drops.c: an egg drops only while its pet isn't yours

void Companion_AddMods(StatBlock *s);       // player.c Player_RecalcStats
int Companion_AilResist(u8 kind);           // ailment.c ResistPct
bool Companion_GiveRoom(void);          // its sprite back for a spawn: true = it stepped away (it asks again)
int Companion_PotionPct(void);
int Companion_WardPct(void);
int Companion_RestedPct(void);
int Companion_MilestoneNext(void);          // pets needed for the next collection bonus (0: all reached)

void Companion_OnMapChange(void);           // before Level_Load: gives its slot back
void Companion_Update(void);
void Companion_Draw(void);
bool Companion_Shown(void);

void Companion_Capture(CompanionSave *s);
void Companion_Apply(const CompanionSave *s);
void Companion_Reset(void);
