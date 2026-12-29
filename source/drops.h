// Loot on kill (docs/DROPS.md): world table, then the mob's tier cascade
// (legendary -> common, first success wins), then its "always" drops.
// Chances scale with the drop_rate stat. Items go straight into the bag
// (auto-pickup) with a rarity-coloured toast, and each one is marked as
// found in that mob's bestiary entry.
#pragma once
#include <nds.h>
#include "data_types.h"
#include "gen/assets.h"
#ifndef DROP_AUTO_EXP_PCT
#define DROP_AUTO_EXP_PCT 100           // a source tree not re-packed (pack_assets emits it)
#endif

#define DROP_TALLY_MAX 16
typedef struct {            // quiet-mode loot summary (offline progress)
    u16 item[DROP_TALLY_MAX];
    u16 n[DROP_TALLY_MAX];
    u8 count;
    u16 other, lost;        // items past the summary list / lost to a full bag
} DropTally;

// Who made the kill (docs/DROPS.md "Manual-play incentive", user; numbers in content/drops.json
// "play" -> DROP_* in gen/assets.h). Item rolls only: meso and "always" drops never change. EXP: a kill by auto-hunt
// (attended, unattended or offline) pays DROP_AUTO_EXP_PCT % (mob.c / offline.c).
//   MANUAL      auto-hunt off, or the killing attack came from the player's keys: the world table, the
//               legendary / epic / rare tiers and gear rolls x DROP_MANUAL_RARE_PCT %
//   ATTENDED    auto-hunt on, someone touched the DS in the last DROP_ATTENDED_MINUTES: normal
//   UNATTENDED  auto-hunt on, nobody there: every item roll x DROP_UNATTENDED_ITEM_PCT %, no bad-luck protection
//   OFFLINE     offline progress: every item roll x DROP_OFFLINE_ITEM_PCT %, no bad-luck protection
enum { PLAY_MANUAL, PLAY_ATTENDED, PLAY_UNATTENDED, PLAY_OFFLINE };
void Drops_SetPlay(u8 play);          // for the rolls that follow (stays until set again; default ATTENDED)
u16 Drops_PlayPct(u8 play, bool rare);   // the % a roll gets in that mode (rare: world / rare tiers / gear)

// chancePct scales every roll on top of drop_rate (100 = normal; shinies / lucky kills roll higher)
void Drops_OnKill(MobId species, u16 chancePct);
void Drops_Extra(MobId species, u16 item);      // one more item from this kill (a Spellrotted monster's spore)
// Gear in the monster's level range (call right after Drops_OnKill, same chance scaling); bosses also roll
// the corrupted / iconic sets. Drops_BossSetPiece: one such piece within 15 levels of `level`, else a piece of its
// own band (treasure-room spread); it reaches further down only past the top of all gear (ITEM_NONE: none).
void Drops_GearRoll(MobId species, int level, bool boss);
u16 Drops_BossSetPiece(int level);
void Drops_WorldBoss(MobId species, int level, u16 exclusive);   // a world boss: a zone piece for sure (+ its own)
bool Drops_Rolls(u16 item);           // a piece the field's / bosses' gear rolls can give (some level's)
bool Drops_Missing(u16 item);
u16 Drops_Fresh(u16 item, int lo, int hi);   // a legendary the account has already: one it is missing instead // a piece of gear the account hasn't found (this hero's log, the Wardrobe)
u16 Drops_MissingSetPiece(int lo, int hi);   // an epic / legendary field set piece of this level it is missing, or ITEM_NONE
u16 Drops_PickGear(int lo, int hi);   // a gear piece in [lo, hi], 2 in 3 your class's (treasure-room chests)
u16 Drops_PickGearFloor(int lo, int hi, u8 floor);   // the same, rarity `floor` or better where the band has it
u16 Drops_PickGearFloorIn(int lo, int hi, u8 floor, u32 slots, u32 fav);  // ... only pieces for these EquipSlots (a bit
                                                    // each; 0 any), the fav slots weighted far more
// Bad-luck protection on the legendary / epic / rare tiers (tier index 0..2): % bonus per tier.
#define DROP_PITY_TIERS 3
#define DROP_PITY_STEP  2           // +2% of the tier's chance per failed kill ...
#define DROP_PITY_MAX   200         // ... up to triple chance
extern u16 gDropPity[DROP_PITY_TIERS];

// bad-luck protection for the collection (saved, v77):
//   field   field pieces in a row the account already had: each makes the next one FIELD_PITY_STEP % likelier to be a
//           piece of the band it's missing (any rarity, the rarer less likely), and the FIELD_PITY_SURE-th is one;
//   bosses  kills of a boss in a row without a missing piece of its own table: each BOSS_PITY_STEP % likelier to give
//           one of them, the BOSS_PITY_SURE-th for sure. Online kills and attended auto-hunt only, as gDropPity.
#define FIELD_PITY_STEP 8
#define FIELD_PITY_SURE 12
#define BOSS_PITY_STEP  3
#define BOSS_PITY_SURE  20
#define BOSS_PITY_SLOTS 32
typedef struct { MobId species; u8 kills, _p; } BossPity;     // kills 0 = a free slot
typedef struct { u8 field, _p[3]; BossPity boss[BOSS_PITY_SLOTS]; } PitySave;
extern PitySave gPity;
void Drops_BossPity(MobId species);    // a boss's kill, right after Drops_OnKill

// The Endless Barrow's Barrow Talismans (Hu the Grave-Trader's currency). A live kill on an endless dungeon's floor (mob.c, after Drops_BossPity;
// never offline, the Croft or a tally): a monster gives them ENDLESS_TAL_PM per mille of the time, 1 + (depth - 1) /
// ENDLESS_TAL_DEPTH of them (up to ENDLESS_TAL_MAX); its boss always gives ENDLESS_TAL_BOSS + depth / ENDLESS_TAL_BOSS_DEPTH
// (up to ENDLESS_TAL_BOSS_MAX).
#define ENDLESS_TAL_PM         20
#define ENDLESS_TAL_DEPTH      10
#define ENDLESS_TAL_MAX        5
#define ENDLESS_TAL_BOSS       3
#define ENDLESS_TAL_BOSS_DEPTH 5
#define ENDLESS_TAL_BOSS_MAX   15
void Drops_Endless(MobId species, bool boss);
void Drops_Talismans(u32 n, const char *why);   // n into the bag (the rest to the mailbox), with a toast: why + "Barrow Talisman x5"

// Quiet mode: while set, loot goes to the bag without toasts and is counted in *t (NULL = off).
void Drops_SetTally(DropTally *t);
int Drops_ListIndex(MobId species, u16 item);      // index in the mob's bestiary drop list, -1 if absent
void Bestiary_MarkSeen(MobId species);
bool Bestiary_Seen(MobId species);                 // met it (been on a map it spawns on) or killed one
// Heard of:
// rumours and quests name a boss; the Journal lists it by name until it is seen.
void Bestiary_MarkKnown(MobId species);
bool Bestiary_Known(MobId species);                // heard of, seen or killed
bool Bestiary_Secret(MobId species);               // a quest's secret (quests.json "secret") the hero has not met yet
const char *Bestiary_Name(MobId species);          // its name, "???" while it is one
