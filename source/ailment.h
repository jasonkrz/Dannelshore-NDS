// Hero ailments.
// Short ailments a monster's hit or a boss's cast leaves on the hero; each runs out on
// its own, and a cure item clears its kinds (items.json use "cures", tools/ailments_2026_12_09.py).
//
//   poison    1 % of MaxHP a second (never below 1 HP)        darkness  a third of your hits miss
//   weakness  WATK / MATK -25 %                               slow      move -35 %, swings take a third longer
//   seal      no skills (basic attacks only)                  curse     MaxHP -20 %
//   stun      no moving, jumping or casting                   rot       1.5 % of MaxHP a second, healing halved
//
// Damage over time comes straight off HP, never through Player_TakeHit: it never kills, never knocks back and never
// sets off Hard Shell or Evasion (Skill_CheatDeath). Not saved: a reload starts clean. Death clears them all.
// Where they come from: mobs.json "inflict" (a monster's ordinary hits), boss_fight "inflict" (keyed by mechanic, a
// boss's casts, bossfight.c Land), and a Spellrotted monster's touch (mob.h rot: ROT_AIL_PCT % a hit, Rot).
// Shown over the hero's head (Fx_Draw hands this the spare effect ids) and in the top-screen buff bar, timer sweep.
#pragma once
#include <nds.h>
#include "data_types.h"
#include "combat.h"

enum AilmentKind { AIL_POISON, AIL_DARK, AIL_WEAK, AIL_SLOW, AIL_SEAL, AIL_CURSE, AIL_STUN, AIL_ROT, AIL_COUNT };
#define AIL_ALL ((1u << AIL_COUNT) - 1)
#define AIL_MECH_HIT  0xFF          // AilmentHitDef.mech: a monster's ordinary hits (mobs.json "inflict")
#define AIL_MECH_ANY  0xFE          // a boss_fight "inflict" "any": every cast without its own row
#define ROT_AIL_SECS  10            // a Spellrotted monster's touch: Rot this long ...
#define ROT_AIL_PCT   4             // ... at this % a hit, + 2 % a plague depth (plague.c Plague_ZoneLevel 1..4)
// (boss ailments "detrimental if not taken care / prepped for") a cast from a boss of BOSS_AIL_LV or
// more lands harder than a field monster's: AIL_BOSS_SECS_PCT % as long, and stronger (ailment.c sPow):
//   poison compounds: 1.5 % MaxHP/s, +0.5 % every second, +1 % each time it lands again, to 5 % (never the last HP; the
//          icon pulses fast past 3 %)
//   darkness half your hits miss   weakness -35 %   slow -45   curse MaxHP -30 %, potions heal half
//   rot 2.5 % MaxHP/s, healing halved and no natural regen   stun 2 s (to Lv 64), 3 s (to Lv 104), 4 s (Lv 105+), then
//   3 s before another can land   seal: only longer
// The same again while it runs deepens it once (rot 3 %, weakness -40 %, slow -50, curse -35 % and potions a quarter;
// toast "Poison worsens"). In such a fight a cure item works once every CURE_WAIT_S seconds (auto-cure too):
// wards and prep food are what keep them off. Bosses under BOSS_AIL_LV and field monsters are as before.
#define BOSS_AIL_LV        40
#define AIL_BOSS_SECS_PCT  150
#define CURE_WAIT_S        10
#define BOSS_TOUCH_AIL_PCT 20      // such a boss's landed touch carries its signature ailment (its casts' most common)

typedef struct {                    // gen/assets.c gAilmentHits (pack_assets.py ailment_rows), by species
    MobId species;
    u8 mech, kind, chance, secs;    // mech: MECH_* (data_types.h), AIL_MECH_HIT or AIL_MECH_ANY
} AilmentHitDef;

extern const char *const gAilmentName[AIL_COUNT];   // "Poison", "Darkness" ...
extern const AilmentHitDef gAilmentHits[];
extern const u32 gAilmentHitCount;

void Ailment_Init(void);                    // once at boot (main.c): the icons' sprite memory

void Ailment_Give(u8 kind, u8 secs);        // starts or tops up an ailment (toast "Poisoned")
u8 Ailment_Cure(u8 mask);                   // clears these kinds; returns the ones it cleared (toast "Poison cured")
void Ailment_EffectText(u8 kind, u8 pow, bool now, char *out, int n);   // "Lose 1% of max HP a second" (debuff.h)
void Ailment_Test(u8 k, MobId by);          // test mode ail=: debuff.h's number k, as from this monster
void Ailment_Clear(void);                   // all of them, quietly (death, a new game, loading a hero)
void Ailment_Update(void);                  // once per frame (skill.c Skill_Update): timers, damage over time
bool Ailment_Has(u8 kind);
u8 Ailment_Mask(void);                      // the kinds the hero has now
u16 Ailment_Ticks(u8 kind, u16 *total);     // frames left (0 = none) and the length it started at
void Ailment_AddMods(StatBlock *s);         // Player_RecalcStats: weakness, slow, curse
s32 Ailment_Heal(s32 hp);                   // a heal after rot (halved)
bool Ailment_Miss(void);                    // a hero's hit lost to darkness (mob.c Mobs_ApplyHit)
s32 Ailment_PotionHeal(s32 hp);              // an item's heal: rot, and a boss's curse (half / a quarter)
bool Ailment_NoRegen(void);                 // a boss's rot: no natural HP regen (skill.c Regen)
u8 Ailment_Pow(u8 kind);                    // 0 none / a field monster's, 1 a boss's, 2 deepened
bool Ailment_HardFight(void);               // a boss of BOSS_AIL_LV or more is engaged (the cure wait applies)
u16 Ailment_CureWait(void);                 // frames before a cure item works again (0 = now)
void Ailment_FromMob(const void *mob);      // a monster's hit landed (mob.c Touch / Shockwave): its "inflict", rot
void Ailment_FromBoss(MobId species, u8 mech);   // a boss's cast landed (bossfight.c Land)
int Ailment_DrawOver(int oamId, int last);  // icons over the hero's head from oamId; returns the next free id
const u8 *Ailment_IconPx(u8 kind);          // 16x16 4bpp, effects palette (SPRITE_PAL_FX), 128 bytes
void Ailment_CureText(u8 mask, char *out, int n);   // "Cures Poison" / "Cures Poison, Rot" / "Cures all ailments"

// ---- Lingering afflictions. A boss's signature cast leaves one when it lands (boss_fight / world
// bosses' "leaves": {mechanic, affliction}), at most once a fight. They never wear off and never kill; they ride
// along across maps and are saved (save.h v75 afflictions). One remedy cures each (items.json use "remedy"); the
// ordinary cures and All-Cure don't. Shown as a row of icons under the buff bar, no timer.
//
//   Sporesick    attack speed -5 %               Bitten       MaxHP -5 %
//   Thorned      move -5 %                       Grave Chill  healing -10 %
//   Frostbite    move -10 %, attack speed -10 %  Wyrm Venom   0.5 % MaxHP every 2 s outside towns (never below 1)
//   Mark of the Mist  EXP -15 %                  Cracked Bones  MaxHP -8 %, jump -10 %
//   Spellrot     MaxHP -10 %, healing -25 %
enum AfflictionKind { AFF_SPORESICK, AFF_BITTEN, AFF_THORNED, AFF_GRAVECHILL, AFF_FROSTBITE, AFF_WYRMVENOM, AFF_MIST,
                      AFF_CRACKED, AFF_SPELLROT, AFF_COUNT };
#define AFF_ALL ((1u << AFF_COUNT) - 1)

typedef struct {                    // gen/ailhits.c gAfflictHits (pack_assets.py ailment_rows): what a boss leaves
    MobId species;
    u8 mech, aff;                   // mech: MECH_* or AIL_MECH_ANY
} AfflictHitDef;
typedef struct {                    // gen/ailhits.c gAilItems: remedies, wards and prep food, by item
    u16 item;
    u16 remedy;                     // the afflictions it cures (AFF bits)
    u16 wardAff;                    // (boss prep) a ward: the afflictions it keeps off (AFF bits) ...
    u8 wardAil;                     // ... and the ailments (AIL bits)
    u8 resAil;                      // prep food: while its buff runs, these ailments (AIL bits) ...
    u8 resPct;                      // ... are shrugged off this % of the time, and last half this % less
    u16 wardSec;                    // a ward: how long it holds (0 = not a ward)
} AilItemDef;

extern u16 gAfflictions;            // the afflictions the hero carries (AFF bits; save.c)
extern const char *const gAfflictionName[AFF_COUNT];   // "Sporesick", "Bitten" ...
extern const AfflictHitDef gAfflictHits[];
extern const u32 gAfflictHitCount;
extern const AilItemDef gAilItems[];
extern const u32 gAilItemCount;

bool Affliction_FromBoss(MobId species, u8 mech);   // a boss's cast landed: what it leaves (true = one was given)
void Affliction_Give(u8 kind);              // toast "Sporesick"
bool Affliction_Has(u8 kind);
void Affliction_Update(void);               // once per frame: Wyrm Venom's sting outside towns
u32 Affliction_Exp(u32 exp);                // Mark of the Mist: EXP -15 %
int Affliction_AtkPct(void);                // extra % on the swing's recovery (Sporesick, Frostbite)
int Affliction_JumpPct(void);               // 100, or 90 with Cracked Bones
const AilItemDef *Affliction_ItemDef(u16 item);   // its remedy row, NULL = none
bool Affliction_UseRemedy(u16 item);        // false = nothing it cures (toast "Nothing to cure")
void Affliction_RemedyText(u16 mask, char *out, int n);   // "Cures Sporesick"
int Affliction_DrawRow(int oamId, int last);   // the icons in the top right corner; returns the next free id
int Affliction_Shown(void);                    // how many of them (the buff bar starts left of them)

// ---- Boss prep. A ward (items.json use "ward") keeps its afflictions and ailments off for its minutes:
// they don't land at all (a muted "Darkness warded"). Up to WARD_SLOTS run at once; the same ward again starts it over,
// a fourth replaces the one closest to running out. Shown in the buff bar with their item icon and timer sweep. Not
// saved (like food buffs): a reload starts without. Prep food (use "resist", life.c buffs) shrugs off its ailments
// resPct % of the time, and those that land last half that % less.
#define WARD_SLOTS 3
bool Ward_Use(u16 item);                    // false = not a ward
void Ward_Update(void);                     // once per frame
void Ward_Clear(void);                      // death, a new game, loading a hero (with the food buffs)
bool Ward_Slot(int i, u16 *item, u32 *left, u32 *total);   // the i-th running ward (false = none there)
void Ward_EffectText(const AilItemDef *d, char *out, int n); // "Blocks Sporesick, Poison, 10m"
void Ward_ResistText(const AilItemDef *d, char *out, int n); // "Darkness resist 50%"
// a boss's facts for the boss panel, the dungeon door and the bestiary: "Inflicts: Darkness, Seal" / "Leaves:
// Sporesick" (false = it has none)
bool Ailment_BossInflicts(MobId species, char *out, int n);
bool Ailment_BossLeaves(MobId species, char *out, int n);
bool Ailment_BossInfo(MobId species, char *out, int n);     // both on one line: "Inflicts: Darkness. Leaves: Sporesick"
