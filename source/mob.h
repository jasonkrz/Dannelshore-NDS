#pragma once
#include "physics.h"
#include "data_types.h"

// Alive states come before MS_DIE (Mobs_Alive). Attacks (mobs.json "attacks"): MS_WINDUP (the
// telegraph) -> MS_ACTION -> MS_RECOVER (open to punishment), then back to walking.
enum MobState { MS_IDLE, MS_WALK, MS_HIT, MS_WINDUP, MS_ACTION, MS_RECOVER, MS_DIE, MS_DEAD };

typedef struct {
    Body body;
    MobId species;
    u8 state;
    s8 dir;                 // -1 left, +1 right
    u8 anim, animStep, animTick;
    u16 timer;              // state timer / respawn countdown
    u16 aggro;              // ticks left chasing the player
    s32 hp;
    s16 spawnX, spawnY;
    // status effects (skills)
    u16 stun;               // ticks frozen
    u16 blind;              // ticks; touch attacks miss blindPct %
    u8 blindPct;
    u16 poison;             // ticks left
    u16 expose;             // ticks exposed: skills with exploit expose hit harder
    // (subclasses) bleed / burn (ticks left, frame counter, damage a second), chill, shock, spores
    u16 bleed, burn, chill, shock, sporeTicks;
    u16 hold, slow;         // ticks held (can't walk; a boss is only slowed) / slowed (no element)
    u8 bleedTick, burnTick, sporeTick, spores;
    s32 bleedDmg, burnDmg, sporeDmg;
    u8 poisonTick;
    s32 poisonDmg;          // per second
    u8 lured;               // trapping: trap index + 1 (never respawns, gives that trap's loot); 0 = normal
    bool shiny;             // rare recoloured variant: tougher, pays more (rates below)
    bool rot;               // a Spellrotted variant in a plagued zone (ROT_* below; never a boss)
    u8 lv;                  // zone mob level rolled at (re)spawn; 0 = the species' own stats
    bool boss;              // a boss arena's boss (Boss_Update): boss stats, never respawns by itself
    u8 phase;               // a boss's fight phase (mobs.json boss_fight): 0, then 1 from phaseAt % HP down
    bool add;               // called in by a boss (its phase change): never respawns, leaves when the boss falls
    // attacks (MS_WINDUP .. MS_RECOVER)
    u8 atk;                 // attack being performed (index into its kit)
    u8 combo;               // blows struck in a row already (MATKF_COMBO)
    u16 atkCd;              // frames until it may attack again
    bool airborne;          // leap: has left the ground
    s16 flyTx, flyTy;       // fliers: where the swoop under way is diving to (feet, px)
    // squash & stretch (feel.c), counts down
    u8 squash, squashTotal, squashKind;
    u16 steady;             // a story boss: ticks in which no stun takes hold (mob.c LoreStun)
    u16 stagger;            // a story boss that shrugged a stun off counts as stunned for a moment for the skills
                            // that hit stunned foes harder (mob.c LoreStun, Mob_Staggered); it acts as ever
    u8 poise;               // ticks after a stagger in which a plain mob's hits only make it flinch
    u8 world;               // a world boss: its roster index + 1 (worldboss.h), 0 = not one
    bool enraged;           // a Hard dungeon boss under DUNGEON_ENRAGE_PCT % HP (dungeon.h)
    bool festBoss;          // a festival's boss of the day (festival.c): fought like a world boss
    MobId festHome;         // a festival monster standing in for this spawn: the spawn's own species + 1
                            // (it goes back to it on the next respawn); 0 = the spawn's own monster
    bool guard;             // (hostile.c) a town's guard out for you (Hostile / Hated): never respawns,
                            // comes at you on sight, costs that town's standing when cut down
    bool totem;             // (bossfight.c MECH_TOTEM) a boss's totem: an add that stands still, takes one
                            // point a landed blow (TOTEM_HITS), no statuses, no knockback, no reward
    bool staged;            // a scene's (scene.c SC_RISE): it only stands there; MS_DIE, so nothing can touch it
    u8 under, underT;       // (the Abomination) UND_*: melting into the ground, under it, rising, turning; ticks
    bool dummy;             // (dps.h) the training dummy: stands, never strikes, fills up, no reward
} Mob;

// Shinies (occasional stronger variants in every zone). A shiny is the same
// sprite with a hue-rotated palette (gfx.c), rolled on every spawn, scaled by shiny_rate.
#ifdef DEBUG_SHINY                  // test builds: every spawn is shiny
#define SHINY_BASE_PPM    1000000
#else
#define SHINY_BASE_PPM    2000      // 1 in 500 spawns at shiny_rate 0
#endif
#define SHINY_HP_MULT     4
// in a zone the plague has reached
// (plague.c Plague_ZoneLevel 1..4), a share of the field spawns come up Spellrotted: the same monster in the rot
// palette (gfx.c Gfx_RotPal), "Spellrotted <name>", tougher and paying as much more (EXP an hour stays put). Kills
// count as the species itself (quests, bounties, the bestiary, feats, the slayer). tools/plague_mobs_2026_12_09.py.
#define ROT_HP_PCT     112          // HP, touch and skill damage
#define ROT_REWARD_PCT 112          // EXP and meso
#define ROT_SPORE_PCT  25           // chance of a Rot Spore on top of its drops
extern const u8 kRotSharePct[5];    // [depth 0..4] % of spawns
#define SHINY_REWARD_MULT 3         // EXP and meso
#define SHINY_DROP_PCT    300       // x3 on every drop chance
// Bosses: HP x16 (mob.c BOSS_HP,
// was x12), EXP x14 (was x10), meso x8 (was x5), their own drop table's chances x2; drops.c: gear x5 a kill, sets 45 %
#define BOSS_EXP_MULT     14
#define BOSS_MESO_MULT    3         // (x3 of the x3 field meso: x9 of the old)
// Zone monsters' HP:
// x3 the old curve; meso x3 with it
// (mob.c ScaleTo), EXP per kill unchanged, so a level takes longer to grind; the ultimates' damage x3 (skills.json)
#define MOB_HP_MULT       3
#define BOSS_DROP_PCT     200
// Lucky kills (luck_event stat): a kill that pays x5 meso and rolls loot at x2.
#define LUCK_BASE_PPM     5000      // 0.5% of kills at luck_event 0
#define MESO_AWAY_PCT     50        // auto-hunt with nobody there, and offline: this share of a kill's meso
#define LUCKY_MESO_MULT   5
#define LUCKY_DROP_PCT    200

bool Mob_RollShiny(void);
bool Mob_RollLucky(void);
// EXP (exp_rate) and meso (meso_rate) for one kill; shared with offline progress.
// Zone mob levels (maps.json "level": n or [min, max]): each spawn rolls a level in the range and
// takes its fighting numbers from one level curve. Mob_ZoneLevel rolls one (0 = no zone level).
u8 Mob_ZoneLevel(void);
void Mob_Stagger(int i);            // a boss thrown off its cast: rocked back, its hit frame (looks only)
void Boss_OnMapChange(void);        // boss arenas: start counting toward the boss
void Boss_Preload(void);
void Boss_DebugText(char *out, int n);   // debug page: the first boss's kills / ticks / state            // the map's bosses' art, right after Level_Load (before the palettes run out)
void Boss_Update(void);
// boss signs: where a boss lives (a field / arena before a dungeon floor) and when it comes
bool Boss_Find(MobId s, const LevelInfo **where, const BossDef **def);
void Boss_When(const BossDef *d, bool brief, char *out, int n);   // brief: "New moon"; else "on new-moon nights"
void Boss_OnMine(void);             // a mining job finished on this map (BOSS_MINES)
bool Boss_Out(MobId s);              // a boss of this kind is up on this map
void Mob_Blow(int mob, u8 mech);     // its cast lands now: the pose of the blow, then it stands open (mob.c kBeast)
bool Boss_SummonItemHere(u16 item);  // a boss here is summoned by using this item
bool Boss_OnItem(u16 item, bool used);
// Story bosses (BOSS_QUEST): a boss standing in for this story NPC is up on this map (npc.c hides them)
bool Boss_HidesNpc(int npc);
bool Mob_IsLore(const Mob *m);              // a story boss (mob.c LoreStun)
void Mob_Steady(Mob *m, u16 held);
const BossFightDef *Mob_BossFight(MobId species);   // mobs.json boss_fight, NULL = none   // used / trashed here: true = it summoned a boss             // once per frame: spawns the boss when its condition is met
const MobStats *Mob_StatsAt(MobId species, u8 lv, bool boss);   // lv 0 = the species' mobs.json stats
void Mob_Reward(MobId species, u8 lv, bool boss, bool shiny, bool lucky, u32 *exp, u32 *meso);
u16 Mob_DropPct(bool shiny, bool lucky);

extern Mob gMobs[];
extern u8 gMobCount;

// Full HP of this monster as it stands (level, boss and shiny scaling).
s32 Mob_MaxHp(const Mob *m);
u32 Mob_BossHpPct(s32 L);              // the boss pass: HP % by the boss's level (mob.c)
u32 Mob_BossDmgPct(s32 L);             // ... and its blows' %
bool Mob_BossPassSkips(const Mob *m);   // world / festival bosses: left out of the boss pass
u32 Mob_BossOwnDmgPct(MobId species);   // a gentle boss's own blows % (100 = none)
s32 Mob_BossPassUndo(const Mob *m, s32 d);   // a blow from such a boss, without the pass's %
bool Mobs_MakeShiny(int i);                     // Golden Hour: an ordinary monster turns shiny (false if it can't)

void Mobs_Spawn(void);    // from gLevel's spawn list
// delve floors with no boss: no respawns; the way down opens at 0 left (portal.c)
bool Mobs_ClearFloor(void);
int Mobs_FloorLeft(void);
// Trapping: a snared creature walks onto the current map near the player. False if
// the map can't take it (town, no free mob slot or sprite VRAM, mob list full).
// Gfx_AddMob for something that comes
// out while you play: short of a sprite slot, palette or memory, this map gives some up (the furthest monsters first)
bool Mobs_LoadArt(MobId species);
bool Mobs_SpawnLured(MobId species, u8 trap);
int Mobs_SpawnGuard(MobId species, u8 lv, s16 x, s16 y);   // hostile.c: a town's guard (town maps too)
// a world boss (worldboss.c): a giant `species` at level lv somewhere on the floors, away from the hero.
// The gMobs index, or -1 (a town, no slot / sprite VRAM).
int Mobs_SpawnWorldBoss(MobId species, u8 lv, u8 wb);
void Mobs_Dismiss(int i);
#define TOTEM_HITS(lv) ((lv) >= 80 ? 5 : 4)   // blows a boss's totem takes (its boss's level)
int Mobs_SpawnTotem(const Mob *boss, s16 x, s16 y);   // bossfight.c MECH_TOTEM: -1 = no slot or no art
// (festival.c) the boss of the day: a world-boss-style giant of `species` at lv; slot or -1
int Mobs_SpawnFestBoss(MobId species, u8 lv);           // it leaves the map (no reward, no death)
const char *Mob_Name(const Mob *m); // a world boss's own name, else its species'
void Mobs_Update(void);
void Mobs_Draw(void);

struct AttackSpec;
// Attack up to maxTargets living mobs overlapping the box, nearest to fromX
// first. Damage is rolled per target and per hit line (combat.c). Kills award
// EXP. Returns targets hit; *dmgOut (optional) = total damage dealt.
int Mobs_HitBox(s32 l, s32 t, s32 r, s32 b, s32 fromX, const struct AttackSpec *atk, s8 dir,
                int maxTargets, s32 *dmgOut);
// Apply one attack to one mob (projectiles, summons). Returns damage dealt.
// (bossfight.c MECH_BURROW) a 128x128 monster melts into the ground (the melt is its death frames) and comes
// up again where it's told, arms first. Under the ground nothing touches it and it touches nothing. Left under with no
// word from the fight for half a second, it comes up by itself.
enum { UND_NONE, UND_SINK, UND_GONE, UND_RISE, UND_TURN };
bool Mob_Heavy(const Mob *m);           // a 128x128 one: it drags itself, and turns by melting and re-forming
#define KING_STEP 18                    // ticks King August's step back takes
void Mob_StepBack(int i);               // King August, either face: a step back from the hero, if there is floor
void Mob_BreakOff(Mob *m);              // ends the attack it is in: it stands
bool Mob_Gone(const Mob *m);            // under the ground
void Mobs_Sink(int i);
void Mobs_KeepUnder(int i);             // once a frame while the fight wants it down
s32 Mobs_RoomNear(int i, s32 x);        // the nearest spot to x on its floor with room for it
void Mobs_RiseAt(int i, s32 x);         // on its own floor, the nearest spot with room for it
s32 Mobs_ApplyHit(int i, const struct AttackSpec *atk, s8 dir);
// the last Mobs_ApplyHit: a line landed / one of them crit (the Bite's chomp: its flash, a crit's second)
bool Mobs_LastHitLanded(void);
bool Mobs_LastHitCrit(void);
// the living mob Mobs_HitBox would hit first (nearest fromX), -1 = none (the Bite picks its target, then
// lands the blow when the jaws shut)
int Mobs_NearestInBox(s32 l, s32 t, s32 r, s32 b, s32 fromX, bool groundOnly);
// up to max living mobs Mobs_HitBox would hit, in its order, into out; returns how many (the bite
// family picks its targets, then lands each blow when its jaws shut)
int Mobs_PickInBox(s32 l, s32 t, s32 r, s32 b, s32 fromX, bool groundOnly, int max, s8 *out);
bool Mobs_Overlaps(int i, s32 l, s32 t, s32 r, s32 b);
// Living mobs an attack box would touch (auto-hunt weighs multi-target skills by it).
int Mobs_CountInBox(s32 l, s32 t, s32 r, s32 b);
bool Mob_Staggered(const Mob *m);
void Mobs_Hold(MobId sp);                      // tower.c: the watchmen in the ice
bool Mobs_Release(MobId sp, s32 x, s32 y);
bool Mob_HasStatus(const Mob *m, u8 status);   // StatusKind: stunned, blinded, poisoned, chasing (taunt), exposed
int Mobs_CountCalmInBox(s32 l, s32 t, s32 r, s32 b);   // ... not chasing the hero yet (Taunt would pull them)
static inline bool Mobs_Alive(int i);

// Nearest living mob to (x,y), or -1. Used by auto-hunt.
int Mobs_FindNearest(s32 x, s32 y);
// Nets (items.json use.net): the nearest monster in reach (-1 none); *weak = at or under NET_HP_PCT % HP, not a boss.
#define NET_REACH_X 72
#define NET_REACH_Y 40
#define NET_HP_PCT  30
int Mobs_NetTarget(s32 x, s32 y, bool *weak);
void Mobs_Capture(int i);           // into the net: no loot, kill EXP, counts toward capture quests
// the Wyrmbinder Net: only that boss species in reach (-1 none; its body counts, it's big); *weak as above
// but for a boss. Mobs_Bind: held alive, a boss's EXP and standing, no loot; its boss goal counts as a kill
int Mobs_BindTarget(s32 x, s32 y, MobId species, bool *weak);
void Mobs_Bind(int i);
// Fliers (mobs.json "ai": "flier"): no gravity, cruise overhead and swoop (mob.c).
bool Mob_IsFlier(const Mob *m);
#define MOB_FLY_HURT_PAD 20     // px below a flier that the player's attacks still reach (mob.c HurtOverlaps)

static inline bool Mobs_Alive(int i) { return gMobs[i].state < MS_DIE; }

// threat: who a walking monster goes for (mob.c)
void Mob_SetHitSource(int slot);        // the next Mobs_ApplyHit is summon slot's (-1: the hero's)
int Mob_TargetOf(int i);                // -1 the hero, else the summon slot it's after
void Mobs_Stage(MobId sp, s32 dx);       // a scene's monster, dx px from the hero (MOB_NONE: gone)
int Mobs_OamOf(int i);                    // the sprite (OAM id) monster i draws in this frame, -1 none
