// Read-only asset descriptors. Instances live in source/gen/assets.c,
// which tools/pack_assets.py generates. Everything here is const ROM data.
#pragma once
#include <nds.h>

// A monster species id (index into gMobs / MobSpecies). u16 (the mob library outgrew 255).
typedef u16 MobId;
#define MOB_NONE 0xFFFF
// A long text, read from NitroFS when shown (textfile.h): its number, 0 = none
typedef u16 TextId;

typedef struct { u8 first, count; } AnimRange;  // indexes into a seq[] / delay[] table

// ANIM_ATTACK: only a mob whose style names a MapleStory attack anim has one (the Act 2 story bosses;
// count 0 for every other mob): played over a wind-up and the blow (mob.c)
enum MobAnim { ANIM_STAND, ANIM_MOVE, ANIM_HIT, ANIM_DIE, ANIM_JUMP, ANIM_ATTACK, MOB_ANIM_COUNT };

enum PlayerAnim {
    PANIM_STAND, PANIM_WALK, PANIM_JUMP, PANIM_SWING,
    PANIM_ROPE, PANIM_LADDER, PANIM_PRONE, PANIM_ALERT,
    // weapon poses (weapon_types.json stand/walk/anim): bit (anim - PANIM_STAND2) of a layer's
    // 'poses' says it has art for that pose
    PANIM_STAND2, PANIM_WALK2, PANIM_SWING_T1, PANIM_SWING_T2, PANIM_STAB_T1, PANIM_SHOOT1, PANIM_SHOOT2,
    // the rider's pose: MapleStory's one-frame "sit", same 'poses' bit rule (bit 7). Layers without
    // sit art (not rendered yet) make the rider fall back to PANIM_ALERT: Player_PoseAnim
    PANIM_SIT,
    PLAYER_ANIM_COUNT
};

// ---- NitroFS file formats (written by tools/pack_assets.py; all LZ77-compressed)

// mobs/<key>.bin ("MOB2"): then seq[seqLen], delay[seqLen], pad4, u16 chunkOff[frameCount * chunks] (pad4;
// offset / 4 into the file, 0 = an all-clear chunk), then the chunk blocks: u32 mask[2] (bit t = 8x8 tile t has
// pixels) and those tiles (32 bytes each). A chunk is a whole frame, or a 64x64 quarter of a 128x128 one (2 KB).
// npcs/<key>.bin are MOB2 too. "MOB1" (an older SD patch's file) is still read: seq, delay, pad4, then dense frames.
typedef struct {
    char magic[4];          // "MOB2" ("MOB1": the dense frames, tiles + f * frameBytes)
    u8 w, h, originX, originY;
    u8 frameCount, seqLen, strike, pace;  // pace: the same for a council boss whose sheet is longer (0 = 3; mob.c PacedAt); strike: the ANIM_ATTACK step the blow lands on (tools/mob_moves.py); 0 = none
    u16 frameBytes;
    u16 shiftOff4;          // s8 dx, dy per frame, byte offset / 4 into the file; 0 = none (MobGfx.shift)
    AnimRange anims[MOB_ANIM_COUNT];    // (ANIM_ATTACK sits in what were 2 pad bytes: 0, 0 = none)
    u16 pal[16];
} MobFileHeader;            // 60 bytes

// Gear / look layers (gear/<key>.bin, look/<kind>_<id>.bin): "LAY2" (tile-sparse). After the header:
//   u16 pal[variants][16]          palette swaps (skin / eye / hair colours)
//   u16 frameOff[frameCount]       (padded to 4 bytes) frame f's block at file offset frameOff[f] * 4; 0 = empty frame
//   frame blocks                   u32 tileMask[2] (bit t = 8x8 tile t of the cell has pixels), then those tiles
//                                  (32 bytes of 4bpp each) in tile order; identical frames share one block
// Only ~8% of a layer's tiles have pixels, so this is ~1/12 of the old dense 4bpp frames in ROM and RAM.
// Portraits (portrait/<key>.bin): the same with magic "POR2", 96 tiles (64x96) and u32 tileMask[3] (subgfx.c).
typedef struct {
    char magic[4];          // "LAY2" (portraits: "POR2")
    u8 eraseIndex, frameCount;
    u8 poses;               // bit per weapon pose (PANIM_STAND2 + bit) this layer has art for; bit 7 = PANIM_SIT
    u8 variants;            // palette swaps: variants * u16[16] (skin / eye / hair colours)
    u16 pal[16];
} LayerFileHeader;

// Hero appearance (content/appearance.json): indices into the gLook* tables (gen/assets.h).
// The body layer swaps palette by skin, the face layer (look/face_<id>.bin) by eye colour and the hair layer
// (look/hair_<id>.bin) by hair colour; face + hair draw after the shield, before face accessories / hats.
typedef struct { u8 gender, skin, hair, hairColor, face, eyeColor; } PlayerLook;   // gender 0 = m, 1 = f
typedef struct { u32 hash, id; const char *name; u8 gender; bool art; u8 shop; } LookStyle; // gender 0 m, 1 f, 2 any; shop: HairShop
enum HairShop { HAIR_SHOP_CREATION, HAIR_SHOP_ANY, HAIR_SHOP_PERIDOT, HAIR_SHOP_LEIGHWRALDI, HAIR_SHOP_CRESTHILL };   // = content.HAIR_SHOPS
typedef struct { u32 hash; const char *name; } LookColor;          // 40 bytes

typedef struct {            // maps/<key>.bin
    char magic[4];          // "MAP1"
    u16 w, h;               // tiles
    s16 playerX, playerY;
    u8 spawnCount, speciesCount;
    u16 fgOff4;             // foreground map (w*h entries like mapOff's, drawn on BG2 over the sprites), byte offset / 4; 0 = none
    u32 spawnsOff, collOff, mapOff;   // byte offsets from file start
    MobId species[8];       // MobSpecies used on this map (load set)
    // Per-map terrain art (re-rendered reference map / composed town). 0 tiles =
    // procedural theme tiles. Tiles go to BG tile index ART_TILE_BASE+, palettes
    // to BG palettes ART_PAL_BASE.. (map entries already point there).
    u16 artTiles, artPals;
    u32 artTilesOff, artPalOff;
    // a town street's buildings on a layer of their own (BG2 behind the ground, tile base 3): its map
    // (w*h entries, byte offset / 4; 0 = none) and its own tiles (to BG tile base 3; entries 512.. reach the art set's
    // first 511), so a street holds ~1.5x the art. Only with a backdrop (BG2 is the hills without one).
    u16 bldOff4, bldTiles;
    u32 bldTilesOff;
} MapFileHeader;            // 64 bytes

// ---- runtime views of loaded assets

typedef struct {
    bool loaded;
    MobFileHeader hdr;
    u8 seq[64], delay[64];
    SpriteSize size;
    u8 *buf;                // the decompressed MOB2 file (owned): its chunks are expanded into VRAM per sprite
    const u16 *chunkOff;    // MOB2: chunk c of frame f is chunkOff[f * chunks + c] (Gfx_MobChunk); NULL for MOB1
    const u8 *tiles;        // MOB1 (an older SD patch): frame f = tiles + f * hdr.frameBytes
    const s8 *shift;        // px a frame is drawn over by, dx, dy (art faces left): a lunge or a fall that would pass
                            // the cell's edge is stored slid back into it; NULL = none
    u8 chunks;              // per frame: 1, or 4 for a 128x128 monster (its 64x64 quarters)
    u32 bytes;              // the file in RAM (debug page)
    u8 pal;                 // pooled OBJ palette
} MobGfx;

typedef struct {
    u8 *buf;                // decompressed LAY2 file (owned)
    const u16 *frameOff;    // per frame: block offset / 4 into buf (0 = empty); same frame order for every layer
    const u16 *pal;
    u8 eraseIndex;          // pixel value meaning "clear what is below" (0 = none)
    u8 poses;               // LayerFileHeader.poses
} EquipLayerGfx;

typedef struct {
    const u8 *seq;
    const u8 *delay;
    u8 originX, originY;
    u8 frameCount;
    AnimRange anims[PLAYER_ANIM_COUNT];
} PlayerGfx;

// Monster attacks (mobs.json "attacks"). Every attack is telegraphed: the mob stops and
// winds up (Ready), acts (Action), then stands open for a moment (End), like MapleStory DS's boss states.
enum MobAttackKind {
    MATK_NONE,
    MATK_DASH,              // charges along the floor; contact deals power % of touch damage
    MATK_LEAP,              // jumps at the player and lands with a shockwave (jump to dodge)
    MATK_SLAM,              // pounds the ground where it stands: shockwave out to `range`
    MATK_LUNGE,             // a short burst at the player along the floor, its own attack anim playing
    MATK_KIND_COUNT
};
// MobAttackDef.flags: the default kit every walker without "attacks" gets (tools/pack_assets.py
// mob_attacks): no "!" over its head (a field full of them), and an arena boss with only this kit uses kBossKit
#define MATKF_QUIET   1
#define MATKF_DEFAULT 2
#define MATKF_BITE    4   // a slam that is a bite: in front of it only, no quake
#define MATKF_COMBO(f) ((f) >> 4 & 3)   // up to this many more blows straight after it, quicker, then a longer opening
#define MOB_ATTACKS 2
typedef struct {
    u8 kind;                // MobAttackKind
    u8 windup;              // frames of warning before it acts
    u8 range;               // px: starts when the player is this close (slam: shockwave reach)
    u8 flags;               // MATKF_*
    u16 power;              // % of touch damage
    u16 cooldown;           // frames before it attacks again
} MobAttackDef;

// Flier tunables (mobs.json "flight"). A flier cruises `cruise` px (feet) above the floor,
// patrols `patrol` px either side of its spawn point and, when the player comes within `sight` px, winds
// up and swoops at them (0 = only once hit). Speeds are % of the mob's stats speed.
typedef struct {
    u8 cruise;              // px: feet above the floor below while calm
    u8 sight;               // px: unprovoked swoop radius (0 = never)
    u16 patrol;             // px either side of the spawn point
    u16 cruisePct, chasePct, swoopPct;   // % of speed: calm drift, angry chase, the dive
    u16 swoopPower;         // % of touch damage on a swoop hit
    u16 swoopCd;            // frames between swoops
    u8 windup;              // frames of warning before a swoop
    u8 _p;
} MobFlyDef;

typedef struct {
    s32 maxHp;
    u32 exp;
    u8 level;
    s16 wdef, mdef, eva, acc;
    s16 touchDmg;
    s32 speed;              // 24.8 fixed px/frame
    u8 halfW, h;            // body/hurt box
    bool boss;
    u16 mesoMin, mesoMax;   // currency per kill (before meso_rate)
    bool flier;             // mobs.json "ai": "flier": hovers and swoops, no gravity (mob.c fliers)
    MobAttackDef atk[MOB_ATTACKS];  // kind MATK_NONE = unused (bosses without any get a default kit)
    MobFlyDef fly;          // fliers only (mobs.json "flight", defaults in tools/pack_assets.py)
    u16 drawScale;          // drawn this much bigger than its 64 px sprite (mobs.json "draw_scale", 256 = 1x, up to
                            // 1.75x: the hardware's double-size box is 2x, squash needs the rest); halfW / h follow
} MobStats;

typedef struct { u8 stat; s16 value; } StatMod;      // stat = StatId

// Talent specs (content/talents.json, talent.c): per class three specs + a hidden fourth (Moander's
// corruption; the Necromancer's is Lathander's light). A spec is TALENTS_PER_SPEC talents: tier 0 and 1 two of
// maxRank 5 (tier 1 opens at 5 points spent), tier 2 a one-rank capstone (10 spent).
#define TALENTS_PER_SPEC 5
typedef struct {
    const char *name, *desc;
    u16 icon;               // UiIcon (MapleStory skill icon) (u16: past 255 icons)
    u8 tier, col, maxRank;
    u8 modCount, badCount;
    StatMod mods[3];        // per rank
    StatMod bad[2];         // the price, per rank (hidden specs)
    u8 drain;               // per-mille of max HP lost per regen tick above 25% HP, per rank
} TalentDef;
// God's Favor (content/gods.json, favor.c, the Skills page's Gods view): seven gods, three blessings each.
// Favor is earned per god (quests, choices) and spent on the blessings in order (costs in gods.json "costs").
#define GOD_TIERS 3
typedef struct {
    const char *name, *desc;
    u16 icon; u8 cost;      // UiIcon (a MapleStory skill icon), favor to learn
    u8 modCount, badCount;
    StatMod mods[3];
    StatMod bad[2];         // the price (Moander's, Talona's)
    u8 drain;               // per-mille of max HP bled per regen tick (like a hidden spec's talents)
} BlessingDef;
typedef struct {
    const char *name, *domain;
    u32 hash;               // save key
    bool secret;            // hidden until any of its favor is earned (Moander)
    BlessingDef tier[GOD_TIERS];
} GodDef;
// The skill web (tools/skill_web.py -> content/skill_web.json, talent.c, ui_skills.c): every class's
// skills and talents as one ring of nodes. Skill nodes level with SP (skill.c); the rest cost talent points.
enum { WEB_START, WEB_SKILL, WEB_STAT, WEB_TALENT, WEB_KEYSTONE, WEB_GRIST };   // GRIST: ref = GristUpgradeId (grist.c)
#define WEB_ANYONE 0xFF     // WebNode.cls of a bridge between two classes
typedef struct {
    s16 x, y;               // world px, (0, 0) = the centre
    u8 kind, cls;           // WEB_*; CLASS_* (WEB_ANYONE: a bridge)
    u8 veil;                // QFLAG_* that unveils it (the hidden specs' core; 0xFF none)
    u8 maxRank;             // talents: their max rank; stat / keystone: 1; skills: their max level
    u16 ref;                // SkillId (skill) / gTalents index (talent, keystone) / 0xFFFF
    u8 spec;                // gSpecs index of its branch (0xFF none)
    u16 icon;               // UiIcon (skill / talent / keystone)
    const char *name;       // stat / start nodes (NULL: the ref's name)
    StatMod mod;            // stat nodes: what one rank gives
    u16 linkFirst; u8 linkCount;    // gWebLinks: its neighbours
    u32 hash;               // save key
} WebNode;
// the web's constellations (tools/skill_constellations.py): a figure's faint strokes behind the links
enum { WEB_FIG_BEG, WEB_FIG_BASE, WEB_FIG_SUB, WEB_FIG_CORE };
#define WEB_FIG_BREAK (-32768)  // gWebFigPts: an x of this starts a new polyline
typedef struct {
    s16 x0, y0, x1, y1;     // bounding box (world px)
    s16 lx, ly;             // the label's anchor (world px)
    u16 first, count;       // gWebFigPts[2 * first ..]: count points (x, y)
    u16 node;               // its hub / dark-core gate / class start node (0xFFFF: the Beginner's)
    u8 kind;                // WEB_FIG_*
    const char *name;       // label (subclasses), NULL none
} WebFig;
typedef struct {
    const char *name, *desc;
    u32 hash;               // save key
    u8 cls; u16 icon;
    u8 kind;                // 0 normal, 1 corrupted (Moander), 2 purified (Lathander)
    u8 unlockFlag;          // QFLAG_* that reveals it (0xFF = always shown)
    u16 first;              // gTalents[first .. +TALENTS_PER_SPEC)
    // (subclasses) the spec's rules: weapon families it may wield (bit WeaponType; 0 = the class's own),
    // SPEC_* flags
    u16 weaponMask;
    u8 rules;
    const char *style;      // the card's line: weapons and play style
} SpecDef;
#define SPEC_NO_SHIELD  1       // no shield (the Warlord's two hands on the weapon)
#define SPEC_NO_SHIFT   4       // (QA) a caster subclass (Speaker, Circle of Land): no class shape-shift
#define SPEC_LIFE_COSTS 2       // skills cost HP instead of MP (the Hollowed Husk)

enum AccKind { ACC_BEGINNER, ACC_WARRIOR, ACC_BOWMAN, ACC_THIEF, ACC_MAGICIAN };
enum AttackAction { ACTION_SWING, ACTION_STAB, ACTION_SHOOT, ACTION_COUNT };

#define MAX_CLASS_SKILLS 64         // (8 -> 10 (ultimates, save v48), -> 24 (subclass skills, save v53), -> 48 (they replace the talents; past row 24 they save with the web); -> 64: the filler base skills (the save keeps skills by hash, layout unchanged))

typedef struct {
    const char *name, *shortName, *role, *desc;
    u8 accKind;             // AccKind
    u16 accNeed[13];        // the ACC that always hits a monster of Lv 0, 10 ... 120 (combat.c Combat_AccNeed)
    bool magic;             // spells use the INT/MATK branch
    bool usesMp;            // false = martial class (no MP)
    bool noArmor, noWeapons;    // locked until a passive with that unlock is learned
    u8 apStat[2];           // StatId of auto-assigned AP stats
    u8 apSplit[2];          // AP per level into each
    u8 unarmed;             // WeaponType used with no weapon worn
    MobId form;             // MobSpecies the player is drawn as, MOB_NONE = human
    const StatMod *base;    // starting stats
    u8 baseCount;
    const StatMod *growth;  // per level after 1
    u8 growthCount;
    u16 skills[MAX_CLASS_SKILLS];   // SkillId, display order (u16: past 255 skills)
    u8 skillCount;
    const struct ItemStackDef *kit; // items given when switching to this class
    u8 kitCount;
    u8 startLevel;                  // zone a new character of this class begins in
    u8 armorRefPct;                 // the WDEF this class's gear gives vs the median class (combat.c)
    const s16 *dmgCurve;            // classes.json "dmg_pct_at": (level, damage %) pairs, rising level;
    u8 dmgCurveCount;               // the hero's damage % is read off the line between them (player.c ClassDmgPct)
} ClassData;

// ---- skills (content/skills.json)

typedef struct { s16 lo, hi; } LvScale;                // value at skill level 1 .. maxLevel (linear)
typedef struct { u8 stat; s16 lo, hi; u8 life; } SkillMod;   // passive/buff stat, scaled by level (life: by the
                                                                // total of the life skill levels instead)

enum SkillKind { SK_ATTACK, SK_PASSIVE, SK_BUFF, SK_SUMMON, SK_HEARTH };
enum SkillShape { SHAPE_MELEE, SHAPE_RANGED, SHAPE_PROJECTILE, SHAPE_BREATH, SHAPE_AURA,
                  SHAPE_MAP };   // every monster on the map: the ultimates (bosses take boss_cap_pct)
enum StatusKind { STATUS_NONE, STATUS_STUN, STATUS_BLIND, STATUS_POISON, STATUS_TAUNT,
                  STATUS_EXPOSE,     // exposed: no effect of its own, other skills hit it harder (exploit)
                  // (subclasses) bleed / burn: damage over time that can kill; chill: moves at half speed;
                  // shock: takes SHOCK_PCT % more from your hits; spores: stack up to SPORE_MAX, a little rot each,
                  // a payoff that consumes them hits harder per stack
                  STATUS_BLEED, STATUS_BURN, STATUS_CHILL, STATUS_SHOCK, STATUS_SPORE,
                  // (elements) hold: can't walk, still strikes what is next to it (bosses are only slowed);
                  // slow: half speed, as a chill, with no element
                  STATUS_HOLD, STATUS_SLOW };
// (docs/ELEMENTS.md) elements: content.py ELEMENTS; gen/tables.h gMobElem[species] = {weak to, resists}, a bit each
// (ELEM_BIT). combat.h Combat_ElemPm is what a hit of that element is worth.
enum Element { ELEM_NONE, ELEM_FIRE, ELEM_COLD, ELEM_LIGHTNING, ELEM_POISON, ELEM_NECROTIC, ELEM_HOLY, ELEM_BLEED, ELEM_COUNT };
#define ELEM_BIT(e) (1 << ((e) - 1))
#define SHOCK_PCT 25
#define SPORE_MAX 6
#define SPORE_POP 4             // auto-hunt pops spores (Rupture, Melt) once this many are in (skill.c)
enum SummonAi { SAI_GUARD, SAI_DUMB, SAI_PACK, SAI_TANK };   // skills.json summon_ai
enum SummonKind { SUMMON_NONE, SUMMON_UNDEAD, SUMMON_TURRET,
                  SUMMON_ZONE,       // a patch of ground that hits what stands on it (Spike Growth)
                  SUMMON_BEAST };    // the skill's form species fighting beside you (a guard dog, the herd) // a patch of ground that hits what stands on it (Spike Growth)
// SkillData.chomp: how a bite-family skill's jaws land (skill.c BiteCast_)
enum SkillChomp { SCH_NONE, SCH_FRENZY, SCH_SNEAK, SCH_FANG, SCH_FERAL, SCH_CLEAVE, SCH_RUPTURE };
enum UnlockKind { UNLOCK_NONE, UNLOCK_ARMOR, UNLOCK_WEAPONS, UNLOCK_CROFT };
// (skills review) SkillData.flags
#define SKF_STANCE 1            // buff: one stance at a time (casting one ends the others); auto-hunt keeps the chosen one up
#define SKF_DANGER 2            // buff: auto-hunt casts it only when HP is low or several monsters are close
#define SKF_BURST  4            // buff: auto-hunt casts it with 3+ monsters close or a boss in the fight (Bushido)
#define SKF_SHINY  8            // shape map: no damage; every monster on the map (not bosses) turns shiny (Golden Hour)
#define SKF_FORMONLY 32         // (subclasses) castable only in a form (the Feral Druid's cat skills)
#define SKF_SHIELD   64         // ... only with a shield on (the Bastion's slams)
#define SKF_CONSUME  128        // its exploit uses the debuff up (spores pop)
#define SKF_CORPSE 16           // passive (Corpse Explosion): a monster you kill bursts: damage_pct (magic) to
                                // up to `targets` foes within range_px of it (a burst's own kills don't burst again)

typedef struct {
    const char *name, *desc;
    u8 classId, kind, shape, maxLevel;
    u8 action;              // AttackAction, 0xFF = weapon default
    u8 status, summon, unlock;
    u8 hits, speed;         // hit lines per target; projectile px/frame
    u8 sprite, effect;      // FxId (FX_NONE)
    u8 element;             // Element of its damage; for the subclass elemSpec (gSpecs index, 0xFF none) it is elemTo
    u8 elemSpec, elemTo;
    LvScale resistIgnore;   // passive: % of a foe's Necrotic resistance ignored (Necrotic Mastery)
    MobId form;             // MobSpecies for shape-shift buffs, MOB_NONE none
    u8 rune;                // stylus rune glyph (rune.c) + 1, 0 = none: a manual cast opens the rune pad
    bool magic, autoUse;
    u8 ammoCost, ammoCount;
    u16 ammo[4];            // ItemId, first one in the bag is used
    LvScale mp, cooldownDs, damagePct, targets, rangePx, critBonus, lifesteal, chargePx, explodePx, pierce;
    LvScale statusChance, statusDs, statusPower;
    LvScale durationDs, shieldPct, count, everyDs, channelDs;
    LvScale guardPct;       // buff: % less damage taken while it runs
    LvScale cheatPct;       // a killing blow instead leaves this % of MaxHP and starts the skill (its cooldown gates it)
    u8 flags;               // SKF_*
    LvScale bossCapPct;     // SHAPE_MAP: a boss takes at most this % of its max HP (per cast)
    u8 combo;               // combo points this attack builds when it lands (max COMBO_MAX)
    u8 finisherPct;         // a finisher: + this % damage per combo point, and it spends them
    u8 bigFx;               // enchfx.c animation played on the cast + 1 (skills.json "big_effect"), 0 = none
    u8 areaFx;              // areafx.c effect drawn over the skill's hit area + 1 (skills.json "area_fx"), 0 = none
    u8 chomp;               // SkillChomp: the bite family's jaws (skills.json "chomp"), SCH_NONE
    LvScale killHealPct;    // passive (Soul Harvest): every kill heals this % of MaxHP and of MaxMP
    LvScale critHealPct;    // passive (Bloodthirst): a crit of the hero's heals this % of MaxHP (CRIT_HEAL_GAP)
    u8 spec;                // a subclass skill: its gSpecs index (talents.json), 0xFF = the class's own
    u16 weaponMask;         // a mastery passive: only with these weapon families (BIT(WEAPON_*)), 0 any
    u8 killBuffS;           // a passive whose stats last this many s after each kill (0: always on)
    u8 armorPct;            // an attack: + this % of the hero's DEF to its damage % (Power Gauntlet)
    u8 evaPct;              // an attack: + this % of the hero's AVOID to its damage % (Mirage Step)
    u8 critPct;             // an attack: + this % of the hero's crit rate to its damage % (Kill Shot)
    u8 dodgeCombo;          // passive: a dodged blow adds this many combo points (Shadow Feint)
    u8 dodgeBuffS;          // passive: its stats run this many s after a dodged blow (0: always on)
    u8 dodgeCdS;            // passive: a dodged blow takes this many s off the cooldown of the attacks that add
                            // AVOID to their damage (evaPct: Shadow Feint -> Mirage Step)
    bool summonFlies;       // a beast summon that flies (spirits, wraiths, flies); others walk the ground
    u8 construct;           // construct.h ConstructId: drawn as a machine of its own (skills.json "construct"), 0 = none
    u8 summonAi;            // SummonAi: how a walking beast summon fights (skill.c BeastStep)
    LvScale summonHpPct;    // a beast summon's HP, % of the hero's MaxHP (0: it can't be hurt); monsters
                            // touching it wear it down (skill.c SUMMON_TOUCH_TICKS): the Necromancer's skeletons
    u8 exploit, exploitPct; // (rotations) + exploitPct % damage on a foe under StatusKind `exploit`
    // a passive that makes another skill
    // stronger while learned (skills.json "empowers"): its SkillId (0xFFFF none), + damage %, + lifesteal %, + targets
    u16 empowers;
    LvScale empowerDmg, empowerSteal;
    u8 empowerTargets;
    const SkillMod *mods;
    u8 modCount;
    u16 icon;               // UiIcon (32x32, skill tree / buff bar)
    u8 treeRow, treeCol;    // skill tree slot: row = tier (unlocks at Lv 1, then row x 10: 10, 20 ... 120), col 0-2
    u16 reqSkill;           // prerequisite SkillId (0xFFFF none) ...
    u8 reqLv;               // ... at this level
    u8 reqLevel;            // skills.json "req_level": the hero level that opens it (0: the tree row's)
    u8 cheatAbovePct;       // (Hard Shell) a cheat-death skill that only fires when the blow landed with
                            // the hero above this % of MaxHP (0: any HP)
    LvScale airJumpPct;     // passive: a second jump in mid-air, this % of the first one's height
    LvScale scrapBurnPct;   // ... and the chance it burns a scrap plate
} SkillData;

// ---- the Mob class's evolution (classes.json "evolve", source/evolve.c)
typedef struct {
    u8 level, path;         // stage reached at this level; path 0 = every path, else 1..EVOLVE_PATHS
    u16 skill;              // SkillId whose damage it raises (0xFFFF none) ...
    u8 skillPct;            // ... by this %
    MobId form;             // what the hero looks like
    const SkillMod *mods;   // stat bonus while at this stage (lo = the value)
    u8 modCount;
} EvolveDef;
typedef struct { const char *name, *desc; } EvolvePathDef;

// ---- effect sprites (tools/make_fx.py -> fx/fx.bin: "FX01", u16 n, u16, u16 pal[16], frames)
typedef struct { u8 w, h, frames, ticks; u32 off; } FxInfo;     // off: byte offset into the frame data

typedef struct {
    const char *name;
    u8 primary;             // StatId
    u8 secondaryMask;       // bit per base stat (STR..LUK), summed
    u16 multX100[ACTION_COUNT];   // 0 = action not valid
    u8 action;              // default AttackAction
    u16 classMask;          // bit per ClassId
    u8 stand, walk, attack; // hero poses (PlayerAnim) with this weapon
} WeaponTypeData;

typedef struct { const char *name; bool visual; } SlotInfo;
typedef struct ItemStackDef { u16 item; u16 count; } ItemStack;

typedef struct {            // ui/icons.raw: header, then per item: u16 pal[16] + u8 px[16*16 / 2] (2 px a byte,
    char magic[4];          // "ICO2"           even px in the low nibble; 0 = clear)
    u16 count, _p;
} IconFileHeader;
#define ICON_BYTES (32 + 256)   // one icon as Asset_Icon hands it out: pal + one byte per pixel

typedef struct { u8 w, h, frames, bank; u32 off; } UiSpriteEntry;   // ui/sprites.raw table (after "SPR2",u16 n,u16); frames 0/1 = still; bank = palette bank 0..47

// Scroll (type USE item with "scroll" in items.json): applied to one equip, uses one of its
// upgrade slots whether it works or not (enhance.c).
#define SCROLL_ANY_ARMOR     0xE0    // cap, top, bottom, shoes, gloves, cape, shield
#define SCROLL_ANY_ACCESSORY 0xE1    // ring, pendant, earrings, belt, medal, shoulder, face, eye
#define SCROLL_ANY_GEAR      0xE2    // both
typedef struct ScrollDef {
    u8 slot;                // EquipSlot it fits, or a SCROLL_ANY_ group
    u8 weaponType;          // weapons: WeaponType it fits (0xFF = any)
    u8 success, destroy;    // % chance to work / % chance a failure destroys the item
    const StatMod *mods;    // stats added on success
    u8 modCount;
    bool restore;           // a Clean Slate scroll: on success it gives back one slot a failed scroll used
} ScrollDef;

#define ITEM_WARP_NEAREST 1
#define ITEM_WARP_ANY     2           // the Teleport Rock: any zone you've visited, picked on the world map
// (memory) what using an item does, apart from ItemData: about 4,000 of the 4,700 items do nothing, and the
// rest share ~590 rows (tools/pack_assets.py writes each distinct one once). ~143 KB less main RAM.
typedef struct {
    s16 useHp, useMp;       // type USE: restores (flat)
    u8 useHpPct, useMpPct;  // ... and % of max
    u8 useCures;            // the hero ailments it clears, a bit each (ailment.h AIL_*; items.json use.cures)
    u8 useBag;              // a Bag Expansion coupon: the tab it grows + 1 (items.json use.bag), 0 = none
    u8 bagUnique;           // a one-of-a-kind bag (boss leathers): its saved 'sewn' bit + 1 (use.unique), 0 = a coupon
    u8 useOpen;             // a Mystery Box (items.json use.open "mystery"; mysterybox.c): 1, 0 = none;
                            // 2 = "reliquary", the Endless Barrow's equipment box (OPEN_RELIQUARY)
    bool useNet;            // a capture net (items.json use.net): thrown at a weakened monster nearby (player.c)
    bool useAmmo;           // ammunition (items.json use.ammo): skills burn it; never used from the bag
    u8 ammoAtt : 4;         //  + ATT of the throw it is spent on (use.att, up to 15)
    u8 ammoShots : 4;           // ... shots one of it is worth (use.shots; 0 = 1): a skill's ammo_cost is in shots
    u32 useWarp;            // a return scroll (items.json use.warp): FNV-1a of the town's zone key,
                            // ITEM_WARP_NEAREST = the nearest town by road, 0 = none
    u16 useKeep;            // not used up: seconds until it works again (items.json use.keep), 0 = used up
    u16 useRecipe;          // a recipe book (items.json use.recipe): the gRecipes index it teaches, 0xFFFF none
    u8 buffStat[2];         // food / tonic buff (items.json use.buff): StatId, 0xFF = none
    s16 buffAmt[2];         // ... how much
    u16 buffSec;            // ... for this many seconds (0 = no buff)
    MobId costume;          // a festival costume (items.json use.costume, a mobs.json key): you are drawn as
                            // that monster for use.sec seconds (festival.c); MOB_NONE = none
    u16 costumeSec;
    const ScrollDef *scroll;    // non-NULL: this item is a scroll
} ItemUse;

typedef struct {
    const char *name;
    u8 slot;                // EquipSlot (equip/cash)
    u8 type;                // ItemType = bag tab
    u8 rarity;              // Rarity
    u8 ilvl;                // (R4) item level (tools/item_level.py; 0 = not gear): the padding byte after rarity
    u16 price;              // sell value (meso)
    u16 maxStack;
    u16 icon;               // index into ui/icons.bin
    // in the 2 padding bytes after icon: placed before `mods` they pushed that pointer to the next word,
    // 4 bytes on each of ~4,400 rows (17 KB of main RAM; Oakhaven's map then had no block to load into)
    u8 reqRepTown, reqRep;  // (items.json "req_rep") rep town index + 1 (0 = none), rep.h Rep_Meets code
    TextId desc;            // (memory) text/lines.bin (textfile.h), 0 = none: ~97 KB of strings out of main RAM
    u16 bonusSkill;         // worn: "+N <skill>" (gear "skill_bonus"), SkillId, 0xFFFF = none (N: bonusLevels)
    const char *layerFile;  // the gear layer's key, or NULL (no visual): nitrofs gear/<key>.bin (memory: the
                            // "gear/" and ".bin" on each of 2,900 were 28 KB)
    u8 weaponType;          // WeaponType (weapons only)
    u8 reqLevel;
    u16 reqStat[4];         // STR, DEX, INT, LUK
    u16 reqClassMask;       // 0 = any class
    const StatMod *mods;
    u8 modCount;
    u8 starter;                 // 1: worn at a new game; 2: a starter-outfit piece (chosen at creation)
    u8 upgrades;            // scroll upgrade slots (equips)
    u8 stars;               // life-skill quality: 0 plain, 1..3 = a starred variant of `base`
    u8 bonusLevels;         // worn: N added to bonusSkill's level while worn, if it has a learned level (skill.c)
    u16 base;               // the plain item (itself when stars == 0)
    u16 starFirst;          // plain item with variants: its 1-star variant (2, 3 follow), else ITEM_NONE
    u8 set;                 // item set (gSets index), 0xFF = none
    bool dungeonOnly : 1;       // a dungeon's named loot (gear "dungeon": key): only its treasure chest gives
    bool skin : 1;              // (plan 2.5) a festival weapon skin: its look shows over a weapon of any type
                            // (the real weapon's stats and attack stay); gear "skin": true
    u8 bane : 5;                // good against this slayer group (tables.h gSlayOne, 0 = none): gearpower.h
    bool marketBan : 1;         // a unique reward (quest, reputation, dungeon, boss, feat, event, prize): never in the Free Market (tools/market_ban.py)
                            // it, never a field drop or the Market. Also a quest chain's reward (gear "quest": key):
                            // only that quest gives it
    const ItemUse *use;     // what using it does; never NULL (gear and the like share one row that does nothing)
} ItemData;
_Static_assert(__builtin_offsetof(ItemData, price) == 8, "ItemData.ilvl must stay in the padding after rarity");
_Static_assert(sizeof(ItemData) == 56, "ItemData grew: a byte on each of ~4,500 rows is ~4.5 KB of main RAM");

#define SET_TIERS 5
typedef struct {            // content/sets.json: bonuses for wearing N pieces (distinct slots) of a set
    const char *name;
    u8 kind;                // 0 class, 1 corrupted, 2 iconic, 3 stat, 4 dungeon
    u8 slots;               // distinct slots its pieces cover (the "n/slots" on cards)
    u8 aura;                // the full set's particle aura (aura.c, tools/aura_fx.py), 0xFF = none
    const char *auraName;   // its name on the set card ("Snowfall"), NULL = none
    u8 tierCount;
    u8 tierN[SET_TIERS];
    const StatMod *tierMods[SET_TIERS];
    u8 tierModCount[SET_TIERS];
    u16 outfit[3];          // the full set's look (sets.json "outfit": cash items, worn over the gear
                            // while every piece is on; player.c), ITEM_NONE = none
} SetData;

// Collision byte (docs/MAP_TEMPLATES.md s5.2): low nibble = TileColl, high nibble = flags read per type
// (Level_FlagsAt returns them shifted down). Read the type through Level_CollAt / COLL_TYPE, never the raw byte.
enum TileColl { COLL_NONE, COLL_SOLID, COLL_ONEWAY, COLL_ROPE };
#define COLL_TYPE(c) ((c) & 0x0F)
enum { COLL_F_LADDER = 0x1, COLL_F_VINE = 0x2 };    // ROPE flags (packer: ':' ladder = 0x13, '!' vine = 0x23)
enum { COLL_F_SLOPE_R = 0x1, COLL_F_SLOPE_L = 0x2 }; // SOLID flags: '/' rises right = 0x11, '\' left = 0x21

typedef struct { MobId species; s16 x, y; } MobSpawn;  // x,y = feet, pixels

typedef struct {            // content/npcs.json
    const char *name;
    const char *file;       // npcs/<key>.bin (MobFileHeader format, stand anim only)
    u16 firstLine;          // dialogue: gNpcLines[firstLine .. firstLine+lineCount)
    u8 lineCount;
    u8 opens;               // NpcOpens: talking opens a page instead of the speech bubble
    bool vision;            // never placed: speaks through vision.c (mist, no name over the bubble)
    bool tag;               // a name plate under the feet (nametag.c): people, not objects
    // Mischief Night (festival.c Festival_ThrowEgg): their line when egged (NULL: a stock line), the
    // "not now" of the grey-ribbon cast (never egged), and their short name on the Mischief List (NULL: not on it)
    const char *egged, *noEgg, *prank;
    bool artRight;          // their drawing looks to the right (tools/npc_walk.py FACES_RIGHT), all others left
    bool scenery;           // a thing in the picture: nobody talks to it, and everybody stands in front of it
} NpcData;
// (npcs.json "frames") a thing that changes with the story: the last row that holds says which frame it stands in
typedef struct { u16 npc; u8 frame, flag; u16 quest; } NpcFrame;     // flag 0xFF / quest 0xFFFF: none; quest: done
// When a small-talk line may be said ("lived-in": NPCs remember what you did): a story flag set /
// not set, a quest done / under way, your class. 0xFF / 0xFFFF = no condition. gNpcLineCond[i] for gNpcLines[i].
typedef struct { u8 flagIf, flagNot; u16 questDone, questActive; u8 classId, flagNot2; } NpcLineCond;   // flagNot2: "unless2"
enum NpcOpens { NPC_OPENS_TALK, NPC_OPENS_MAIL, NPC_OPENS_ARMORY, NPC_OPENS_SHOP, NPC_OPENS_STORAGE, NPC_OPENS_SALON,
                NPC_OPENS_BOARD,       // a bulletin board: its notices pinned as parchment sheets (ui_talk.c)
                NPC_OPENS_PUNCH,       // event minigames (eventgame.c): the carnival's Punch King machine
                NPC_OPENS_TEAM_PIE, NPC_OPENS_TEAM_CAKE,     // ... and the Pie vs Cake captains (ui_piecake.c)
                NPC_OPENS_CROFT,       // the Croft Ledger (ui_croft.c)
                NPC_OPENS_RESPEC,      // the Memory Keeper's resets (ui_respec.c)
                NPC_OPENS_CLAW,        // the launch event's UFO Catcher: its claw machine (mg_claw.c)
                NPC_OPENS_STABLE,      // a town's Mount Store: its mount (ui_stable.c)
                NPC_OPENS_SCROLLS,     // the Scrollkeeper's scroll case (ui_storage.c)
                NPC_OPENS_WARDROBE,    // the Croft's armour stand: the Wardrobe (ui_wardrobe.c)
                NPC_OPENS_VAULT,       // a town's Vault Chest: the weekly dungeon chest (ui_vault.c)
                NPC_OPENS_HERALD,      // the Festival Herald: the running festival's page (ui_herald.c)
                NPC_OPENS_FESTOBJ,     // a festival object: bonfire / shrine / door / egg cache (festival.c)
                NPC_OPENS_BELL,        // the Pantheon Bell: Mischief Night's bell prank (festival.c)
                NPC_OPENS_DARTS, NPC_OPENS_RINGS,     // the Carnival's Dart Toss / Ring Toss booths (mg_midway.c)
                NPC_OPENS_PETS,        // the Croft's Pet House: the menagerie (ui_croft.c UiCroft_Open)
                NPC_OPENS_PETBATTLE, NPC_OPENS_WILDPET,    // a pet tamer / a wild pet (ui_petbattle.c)
                NPC_OPENS_LIQUIDATE,   // Odette the Appraiser buys cosmetics for Grist (ui_liquid.c)
                NPC_OPENS_PAST,
                NPC_OPENS_PROP };      // scenery a scene moves: nobody talks to it // Leira: the story bosses beaten, to fight again (ui_respec.c)
#define NPC_EVENT_OFFSEASON 0xFF   // NpcPlace.event: shown only while no festival runs (the off-season Herald)
// The launch event's prize machines (content/prize_machines.json; mysterybox.c, mg_claw.c)
typedef struct { u16 item, n, w; } PrizeRow;              // n of item, weight w among its capsule's rows
typedef struct { const char *name; u8 weight, grip, prizeFirst, prizeCount; } ClawCapsule;   // into gClawPrizes

// ---- drops (docs/DROPS.md)
typedef struct { u16 item, weight; } DropEntry;
typedef struct { u32 chancePpm; u16 first; u8 count, _p; } DropTier;         // into gDropEntries
typedef struct {
    DropTier tier[5];                   // legendary, epic, rare, uncommon, common (cascade order)
    u16 alwaysFirst; u8 alwaysCount;    // into gDropAlways
    u16 listFirst; u8 listCount;        // bestiary drop list (gMobDropList), rarest first, <= 32
} MobDrops;
typedef struct { u16 item; u32 chancePpm; } WorldDrop;
// per-zone loot (drops.json "zones"), indexed like gLevels: the gear band, the zone's featured gear
// (gZoneGear[gearFirst ..]) and its extra drops (gZoneExtras[extraFirst ..]: potions, scrolls, local materials).
// flags ZLOOT_SCALE = the band follows the player's level (future level scaling).
typedef struct { u8 gearLo, gearHi, flags, gearCount; u16 gearFirst, extraFirst; u8 extraCount; } ZoneLoot;
#define ZLOOT_SCALE 1

// Dungeons (content/dungeons.json, tools/dungeons.py): floors are extra levels after the zones.
typedef struct {
    const char *name;
    u32 hash;               // save key
    u8 floors;
    u16 firstLevel;         // level index of floor 1 (floors are consecutive)
    u16 entrance;           // level index of the zone with the door
    bool endless;           // the floors loop; each pass deeper adds levelStep to mob levels
    u8 levelStep;
    u16 rareFirst;          // gDungeonRare[rareFirst .. +rareCount): boss rare drops
    u8 rareCount;
    u16 lootLevel;          // the treasure room's level index (0xFFFF = none: endless dungeons)
    u8 lootLo, lootHi;      // the chest's gear band
    u16 exFirst;            // gDungeonExclusive[exFirst .. +exCount): {item, chance %} only this chest gives
    u8 exCount;
} DungeonDef;

// Backdrop file (tools/pack_assets.py pack_backdrop): header, pals x 16 palette (BG banks 8-11, 13-15, 1-2 in that
// order), 4bpp tiles (to tile base 6), w*h map (banks already in the entries).
typedef struct {
    char magic[4];          // "BKD2"
    u8 w, h;                // tiles
    u16 tiles;              // incl. the blank tile 0 (up to 1024)
    u16 sky;                // colour behind it (BG backdrop)
    u8 pals, _p;
} BackdropHeader;

// (unique people: more than 255 NPCs) an NPC's number is a u16 everywhere, 0xFFFF nobody (BossDef.npc: a byte)
typedef struct { u16 npc; s16 x, y; u16 look; u8 flagIf, flagNot, event, rotK, rotN, rare, away, notAlso, stay, stayFlag; u16 stayQuest; } NpcPlace;   // stay: 1 = here also while stayFlag - 1 is set or stayQuest - 1 is under way, whatever flagNot says; 2 = not here then // notAlso: 1 + a second flagNot // rotN:
                                    // here only on day % rotN == rotK (a travelling NPC); rare: here 1 time in `rare` (rolled
                                    // per two-hour window: a rare visitor; rotK = which of their places it is, so never two at once); away: 1 + an event that takes it off this
                                    // spot while it runs (Maren at the Minstrels' Fair)   // x,y = feet, pixels; shown only while story
                                                      // flag flagIf is set / flagNot is not (0xFF = no condition);
                                                      // event = 1 + the events.json event that must be running (0 = any time)
                                                      // look = 1 + the NPC whose sprite it wears (0 = its own;
                                                      // Leira in Father Ambrose's face)
typedef struct { u16 dest; u8 flag, door : 1, hide : 1, hoist : 1; s16 x, y; } Portal;   // hoist: the Unsteady Tower's basket (portal.c) // hide: not there at all until its flag is set // to level `dest` (u16: past 255
                                                      // levels); x,y = feet, pixels; flag: QFLAG_* that
                                                      // unseals it (maps.json "gates"), 0xFF = always open

// Map gadgets (maps.json "gadgets", gadget.c, after MapleStory DS's GimmickFactory).
enum GadgetKind { GK_PLATFORM, GK_CONVEYOR, GK_SWITCH, GK_DOOR, GK_CHEST, GK_KIND_COUNT };
typedef struct {
    u8 kind;                // GadgetKind
    s16 x, y;               // left edge / feet line in px (platform: start; door, switch, chest: left, bottom)
    s16 x2, y2;             // platform: the other end of its run
    u8 w, h;                // px: platform / conveyor width, door height
    s8 speed;               // 1/16 px per frame: platform travel, conveyor push (sign = direction)
    u8 flag;                // story flag (QFLAG_*): switch sets it, door opens on it, chest = opened; 0xFF none
    u16 item;               // chest: item (ITEM_NONE = meso only)
    u8 count;
    u16 meso;
} GadgetDef;

#define BOSS_MAX 5          // (3, the Ossuary Garden's King August beside its two; fields packed to 20 bytes)
#define BOSSQ_AFTER_KILLS 1 // (Moander's Tree) it comes once the quest's kill goals are met (maps.json "after_kills")
#define BOSSQ_NPC_DIES 2    // beaten, the story NPC it is doesn't come back ("npc_dies")
#define BOSSQ_NPC_AFTER 8   // its NPC only comes once it's beaten, and it doesn't rise where they stand ("npc_after")
#define BOSSQ_ALONE 4       // the map's monsters stay down while it's up or about to be ("alone")
typedef struct {            // a boss arena's boss (maps.json "bosses")
    MobId species;          // MOB_NONE = none
    u8 spawn;               // BossSpawn: when it appears
    u8 reqFeat;             // requires: feat done (gAchs index, 0xFF = none)
    u8 reqLife, reqLifeLv;  // ... life skill index + level (0xFF = none)
    u8 level;               // its level (maps.json bosses "level": Pier Landing's Leviathan); 0 = the zone's
    u8 npc;                 // the story NPC it is (npcs index, 0xFF none): it rises where they stand, and they step
                            // aside while it's up (npc.c); after the fight they're back to talk
    u16 arg;                // BOSS_TIMER: minutes since it died; BOSS_KILLS: kills of this map's mobs; BOSS_MINES: ore mined here;
                            // BOSS_QUEST: BOSSQ_* bits
    u16 item;               // BOSS_USE / BOSS_TRASH: the item that summons it here
    u16 reqQuest;           // requires (QUEST_NONE = none): quest done (gQuests index)
    u16 quest;              // BOSS_QUEST: up while this quest is under way and its boss goal isn't met (QUEST_NONE)
    u32 reqKills;           // lifetime kills (0 = none)
} BossDef;

// Boss mechanics (bossfight.c; mobs.json boss_fight "mechanics" / world_bosses.json "mechanics"):
//   slam    the runes (tap 2-4 in order: interrupted)          circle  the ground round it (move out)
//   line    a strip where you stand (step aside)               donut   all but close in (get under it)
//   cleave  its whole side of the room (cross over)            buster  a heavy blow at the marked hero (brace or leave)
//   cast    a cast any skill hit or stun breaks                trace   a sigil traced on the bottom screen
//   gaze    its stare (face away)
// (batch 2) react a button on the panel for a moment (tap it: countered)
//   tether  a line ties it to the hero (get far enough away: snapped)  doom  a countdown on the hero (stand in the light)
//   simon   runes flash in turn (tap them back in that order)          scrub rot spatters the panel (rub it all off)
// (set 3) stagger a gauge on the panel: hit it hard enough in time (staggered), else it rampages
//   erupt   its whole floor glows (be on a ledge or in the air)
//   rhythm  beats slide to a ring on the panel (tap each as it lands)
// totem 1-2 totems rise beside it; while one stands it takes half damage (break them: TOTEM_HITS blows
//                      each), else it heals and strikes (tools/boss_totem_2026_12_09.py)
// burrow it melts into the ground, its pool creeps under the hero and it bursts up there (get clear of
//                      the glow); under 60 % HP root hands strike twice first (tools/abomination_fight_2026_12_23.py)
// (the council of Ankh's mages) polymorph a cast POLY_HITS skill hits break, else the hero is a sheep for a while
//   surge   wild magic: one of SURGE_*, picked as it starts and named at once (some are blows, some aren't)
enum { MECH_NONE, MECH_SLAM, MECH_CIRCLE, MECH_LINE, MECH_DONUT, MECH_CLEAVE, MECH_BUSTER, MECH_CAST, MECH_TRACE,
       MECH_GAZE, MECH_REACT, MECH_TETHER, MECH_DOOM, MECH_SIMON, MECH_SCRUB,
       MECH_STAGGER, MECH_ERUPT, MECH_RHYTHM, MECH_TOTEM, MECH_BURROW, MECH_POLY, MECH_SURGE, MECH_COUNT };   // (set 3)
// a boss's look (set 3: tools/boss_mechanics2_2026_12_09.py): its ground blows' names and impacts
enum { BTHEME_NONE, BTHEME_ROT, BTHEME_ICE, BTHEME_TIDAL, BTHEME_MOANDER,
       BTHEME_STONE, BTHEME_STEEL, BTHEME_WILD, BTHEME_STORM, BTHEME_COUNT };
enum { SIGIL_CIRCLE, SIGIL_ZIGZAG, SIGIL_STAR, SIGIL_LOOP, SIGIL_CROWN, SIGIL_WAVE, SIGIL_SPIRAL, SIGIL_HOURGLASS,
       SIGIL_COUNT };
#define BOSS_MECHS 5

// A boss's fight (mobs.json "boss_fight", the Act 2 story bosses; mob.c): what it says when it appears,
// and its second phase at phaseAt % HP: a line across the top screen, a big rune cast at once (bossfight.c, castPower %
// of touch damage, the cast's name), addN of `add` called in beside it, and a new kit.
typedef struct {
    MobId species;
    u8 phaseAt, addN;       // % HP (0 = no phase change); adds called in
    MobId add;              // MOB_NONE = none
    u16 castPower;          // % of touch damage (0 = no cast)
    MobAttackDef atk[MOB_ATTACKS];   // phase 2 kit (kind MATK_NONE = keep the first kit)
    const char *intro, *say, *cast;  // under its name when it appears, the phase line, the cast's name (NULL: "Slam")
    MobId becomes;          // (King August's borrowed faces; mobs.json boss_fight "phase_becomes") at the
                            // phase change it turns into this species (its art, kit and own boss_fight), keeping its
                            // share of HP; a quest's boss goal for the first counts its fall. MOB_NONE = none
} BossFightDef;

// (boss mechanics; mobs.json boss_fight "mechanics" ..., tools/boss_mechanics_2026_12_09.py, bossfight.c)
// a boss's casts in turn (MECH_NONE ends the list; no row = the Slam only), the sigil its traces draw, the phase cast's
// own mechanic (MECH_NONE = the Slam's runes) and its enrage timer in 10 s steps (0 = none). Its own small table: a
// BossFightDef row for each of the 70 bosses cost 3 KB of the heap (the ARM9 binary sits in main RAM)
typedef struct {
    MobId species;
    u8 mech[BOSS_MECHS];
    u8 sigil, phaseMech, enrage10;
    u8 theme;               // BTHEME_* (set 3)
    u16 dmgPct;             // its own blows %, on top of mob.c kBossDmgPct (0 = 100; mobs.json boss_fight
                            // "dmg_pct", tools/boss_danger_2026_12_10.py: the bosses too gentle for their level)
    u8 marks;               // killing blows it takes back, a Mark of Moander each (boon.h); + MARKS_MOANDER: it raises the hero, not the gods
#define MARKS_MOANDER 0x80
    const char *const *spells;   // its own names for its mechanics, BOSS_MECHS of them in the same order (NULL: the theme's)
    u8 hpX10;               // its own HP, tenths (0 = x1; mobs.json boss_fight "hp_x"): a long last fight
} BossMechDef;

typedef struct {
    const char *name;
    const char *file;       // NitroFS map file
    u16 zone;               // zone number R NN (maps.json key): quests / lore refer to it
    u16 npcFirst;           // gNpcPlaces[npcFirst .. +npcCount)
    u8 npcCount;
    u16 portalFirst;        // gPortals[portalFirst .. +portalCount)
    u8 portalCount;
    u16 gadgetFirst;        // gGadgets[gadgetFirst .. +gadgetCount)
    u8 gadgetCount;
    u8 type;                // ZoneType
    u8 theme;               // background palette set (enum Theme)
    bool town;              // merchants (selling) available (cities + towns)
    u8 icon;                // world map town icon (WorldIcon)
    u8 reveal;              // fog cleared around the dot on first visit (world px)
    s16 wx, wy;             // world-map dot (world px, 512x384); wx < 0 = not on the map
    const char *region;
    u8 nodes;               // life-skill gathering spot types that can turn up here: bit LifeNode (today's: Node_Types)
    u8 stations;            // workstations here: bit Station (towns: all)
    u8 kind;                // ZoneKind (maps.json kind)
    u8 regionId;            // 1..5 (first digit of the zone number)
    u16 nodeFirst;          // gNodeSpots[nodeFirst .. +nodeCount): gathering spots on the map
    u8 nodeCount;
    u8 nodeDaily[6];        // per LifeNode: spots of that type out on a given day x100 (255 = all, always; node.c)
    bool safe;              // no mobs (dedicated gathering / fishing zones)
    bool noFolk;            // no townsfolk strolling about (maps.json "folk": false)
    u8 mobLvMin, mobLvMax;  // maps.json "level" (n or [min, max]): each spawn rolls a level in it (0 = own stats)
    BossDef bosses[BOSS_MAX];   // boss arenas: up to 3 bosses, each with its own spawn condition
    const char *backdrop;   // NitroFS area backdrop (maps.json area), NULL = the generated sky + hills
    u8 dungeon;             // dungeon floors: gDungeons index (0xFF = not a dungeon floor)
    u8 dungeonFloor;        // 1-based
    u8 expPct;              // EXP a kill, % (0 = 100): dungeon floors pay less for their denser spawns (pack_assets)
    u8 rep;                 // gRepTowns index whose standing this ground raises (0xFF = none)
} LevelInfo;

// Reputation towns (rep.c): every town zone, sorted by key.
typedef struct {
    const char *name;
    u32 hash;               // save key (FNV-1a of the zone key)
    u16 level;              // the town's level index
    const char *areas;      // where its standing is earned (area names)
    const char *payFrom, *paySubject, *payBody;   // the letter when its whole arc is done (NULL none)
    u16 payAltFirst;        // gPayAlts: the letter's other versions, the first whose flag is set
    u8 payAltCount;
    u8 endScene;            // the scene when the arc finishes (0xFF none)
} RepTown;
typedef struct { u8 flag; const char *body; } PayAlt;

typedef struct { u8 type; s16 x, y; } NodeSpot;     // LifeNode, feet position in px

enum LifeNode { NODE_MINE, NODE_LOG, NODE_HERB, NODE_FISH, NODE_TRAP, NODE_FARM };
enum Station { STATION_COOK, STATION_ALCHEMY, STATION_FORGE, STATION_LOOM, STATION_WORKBENCH };
enum BossSpawn { BOSS_TIMER, BOSS_KILLS, BOSS_NIGHT, BOSS_FULL_MOON, BOSS_NEW_MOON, BOSS_USE, BOSS_TRASH, BOSS_MINES, BOSS_QUEST };   // = content.BOSS_SPAWNS
enum ZoneKind { ZKIND_FIELD, ZKIND_GATHER, ZKIND_FISH, ZKIND_HOMESTEAD, ZKIND_JUMP, ZKIND_SECRET, ZKIND_RARE, ZKIND_CHALLENGE, ZKIND_BOSS, ZKIND_DUNGEON, ZKIND_INTERIOR,
                ZKIND_DISTRICT };  // interior: a house / shop behind a town door (tools/interiors.py); district: another
                                   // street of a town, off the world map (content.py)
enum LifeGame { LGAME_NONE, LGAME_STEPS, LGAME_FISH, LGAME_TRAP, LGAME_MINE, LGAME_LOG, LGAME_HERB, LGAME_FARM, LGAME_CARE, LGAME_LOCK,
                LGAME_PERFORM };   // PERFORM: Performance, mg_perform.c // CARE: Animal Training (petcare.c)
enum LifeStep { STEP_CHOP, STEP_HEAT, STEP_STIR, STEP_GRIND, STEP_POUR, STEP_HAMMER, STEP_FORGE, STEP_STITCH, STEP_PRY,
                STEP_FACET, STEP_NONE = 0xFF };   // (STEP_FACET: Jewelcrafting, mg_jewel.c)

typedef struct {            // content/life.json skills (Life page tabs)
    const char *name, *desc;
    u8 game;                // LifeGame
    u8 station;             // Station, 0xFF = none
    u8 node;                // LifeNode, 0xFF = none
    u16 kit;                // item that works anywhere, ITEM_NONE = none
    u16 icon;               // item whose icon stands for the skill
    const char *tool;       // what its tool is called: "Needs a fishing rod" (life.c LWHERE_NO_TOOL)
} LifeSkillDef;

typedef struct {
    u8 skill, lv;
    u16 out, fail;
    u8 yieldMin, yieldMax;
    u16 exp;
    u8 steps[3];            // LifeStep, STEP_NONE = unused
    u16 inFirst;            // gRecipeIn[inFirst .. +inCount)
    u8 inCount;
    u16 classMask;          // 0 = any class, else only these (bit ClassId)
    u16 book;               // a learned recipe: the item that teaches it (ITEM_NONE = known by level)
    u32 hash;               // ... FNV-1a of its life.json "id" (the save keeps learned recipes by it), 0 = none
} RecipeDef;

typedef struct { u16 item, weight; u8 lv, difficulty, regionMask, skill, zoneLv; } GatherDef;   // fishing / mining pools; regionMask bit r = region r;
                            // zoneLv: only in zones whose monsters are at least this level (0 = any)

// = tools/content.py QUEST_GOALS. target: MobSpecies (kill, boss) / ItemId (item, use) / life skill / dungeon
// index / NPC index (talk). where: level index (visit, use) / floor (dungeon).
// capture: net a weakened monster (target species; where = level index | QCAP_SHINY for a shiny only).
// class: be anything but a Beginner (a trainer's class), counted live.
enum QuestGoalKind { QGOAL_KILL, QGOAL_ITEM, QGOAL_BOSS, QGOAL_VISIT, QGOAL_USE, QGOAL_LIFE, QGOAL_DUNGEON, QGOAL_TALK,
                     QGOAL_CAPTURE, QGOAL_CLASS, QGOAL_SKILL, QGOAL_SONG,
                     QGOAL_MASTERY };   // MASTERY (the legendary chains): a life skill at level n (target = skill) // SONG: play a song
                                    // (target = song | min score << 8, 0xFF = any song; where = level or QCAP_ANYWHERE)   // SKILL: cast a skill (target = SkillId) n times
#define QCAP_SHINY 0x8000
#define QCAP_ANYWHERE 0x7FFF
typedef struct { u8 kind; u16 target; u16 n; u16 where; u16 was; } QuestGoal;
// was (quests.json "was"): what the goal asked for before 1.0.23's ramp, 0 = the same; QGOAL_NEW = it wasn't
// there (a hunt's). Saves from before it keep what they had finished (quest.c Quest_FinishOld).
// (content/steward.json; quest.c) a quest someone else takes over once a story flag is set: their words
// (0 = the quest's own); noScene: its turn-in scene has the one who left in it, so it doesn't play
// ask, said (its choice: gStewardOpts[said + option], a reply / label not given = the option's own; said 0xFF none)
typedef struct { u16 quest; TextId text, talkText, done, ask; u8 said; bool noScene; } StewardQuest;
typedef struct { const char *label; TextId said; } StewardOpt;
// (quests.json option "while") an option's other reply while flagIf is set and flagNot isn't
typedef struct { u16 choice; u8 flagIf, flagNot; TextId said; } SaidWhile;     // choice: gQuestChoices index
typedef struct { u16 npc, forNpc; u8 flag, flag2, count; } StewardDef;     // flag, or flag2: QFLAG_*
#define QGOAL_NEW 0xFFFF
#define QUEST_NONE 0xFFFF   // "no quest" in u16 quest indices (quest indices are u16, past 255 quests)
// A choice's requirement (skill checks + "reputation check quests ... embed throughout"; no dice):
// your total stat checkStat (StatId, 0xFF = none) at least `need`, and / or standing with town repTown (rep index,
// 0xFF = none) at least repTier. An option you don't meet shows dimmed with its requirement and can't be picked.
typedef struct { const char *label; u8 flagFirst, flagCount; u16 next; TextId done; u8 favorGod, favorN;
                 u8 checkStat; u16 need; u8 repTown, repTier;
                 u16 takeItem; u8 takeN; u8 lossTown; u16 lossPts;
                 u16 ifFlag; u32 payMeso; u8 lossTown2; u16 lossPts2; } QuestChoice;   // flags in
    // (the Wyrmbinder Net) ifFlag: a story flag (QFLAG_*, 0xFFFF none). Set, this option is the turn-in's
    // outcome with no question asked (the dragon netted alive: The Last Legend ends Spared); unset, it isn't offered.
    // The packer puts such options after the plain ones. payMeso: meso paid when picked (Ilse weaves the net);
    // lossTown2 / lossPts2: standing lost in a second town (0xFF none)
    // gQuestFlagRefs; done = what is said after this option (NULL: the quest's own done text)
    // takeItem: given away when picked (ITEM_NONE none, CHOICE_TAKE_WEAPON the weapon you wear;
    // you need it to pick the option); lossTown / lossPts: standing lost in that town (rep index, 0xFF none)
#define CHOICE_TAKE_WEAPON 0xFFFE

typedef struct {
    const char *name;
    TextId text, done;
    u16 giver;              // NPC index (gNpcs), 0xFFFF none
    u16 reqFirst; u8 lv, reqCount;      // gQuestLinks: quests that must ALL be done first (branches join here)
    bool reqAny;            // ... or ANY one of them (a chain step started by several quests' next; pack_assets)
    bool choiceOnly;        // only a choice's next starts it: its giver never offers it (pack_assets)
    bool hard;
    u8 goalCount;
    u16 goalFirst;          // gQuestGoals[goalFirst .. +goalCount)
    u32 exp, meso;
    u16 grist;              // premium currency (Hard quests)
    u16 rewFirst;           // gQuestRewards[rewFirst .. +rewCount)
    u16 pickFirst;          // quest-chain gear: ONE of gQuestRewards[pickFirst .. +pickCount), picked at
    u8 rewCount, pickCount; // the turn-in (quests.json reward "pick"), 0 = none
    // quest chains
    u16 turnIn;             // NPC you hand it in to (= giver unless quests.json turn_in)
    u16 nextFirst; u8 classId;      // only this class gets it (0xFF = anyone)
    u8 nextCount;                   // gQuestLinks: follow-ups accepted the moment this one is turned in
    bool autoStart;         // no giver: starts by itself once available
    bool early;             // its level is shown, not waited for
    u16 flagIf;  u8 flagIfCount;    // gQuestFlagRefs: story flags that must be set ...
    u16 flagNot; u8 flagNotCount;   // ... and must not be
    u16 sets;    u8 setCount;       // flags set when it's turned in
    u8 choiceFirst, choiceCount;    // gQuestChoices: what you decide at the turn-in (instead of "Complete")
    TextId ask;                     // the question the choice answers
    TextId talkText;                // what the NPC of a talk goal says
    const char *letterFrom, *letterSubject; TextId letterBody;   // story mail sent when it's turned in (NULL none)
    u8 letterSeal;                  // UiIcon pressed on that letter (ui_icons.json seals), 0xFF none
    u8 scene;                       // cutscene played after the turn-in (scenes.json), 0xFF none
    u8 favorGod, favorN;            // God's Favor earned on turn-in (quests.json "favor"), favorGod 0xFF none
    u8 lossTown; u16 lossPts;       // standing lost at the turn-in (quests.json reward "rep_loss" {town,
                                    // points}; rep index, 0xFF none): the hand-in line shows it, as a choice's does
    u16 acceptSets; u8 acceptSetCount;      // gQuestFlagRefs: story flags set / cleared the moment it's
    u16 acceptClears; u8 acceptClearCount;  // accepted (quests.json "accept_sets" / "accept_clears": Hale off watch)
    u16 clears; u8 clearCount;      // gQuestFlagRefs: story flags cleared at the turn-in (quests.json
                                    // "clears": the Highest Morning gives back the name the Toll took)
    u16 follower;                   // MobId walking with you while it's active (quests.json "follower"), MOB_NONE none
    u8 visionScene;                 // a vision quest: this scene plays before the mist talk (vision.c)
    u8 arriveScene;                 // cutscene played the moment its visit goal is reached (quests.json
                                    // "arrive_scene"), 0xFF none
    u8 acceptScene;                 // (the story films) played when it's accepted ("accept_scene"), 0xFF none
    u8 bossScene;                   // played the moment its boss goal is done ("boss_scene"), 0xFF none
    u16 boardZone;                  // a bulletin board notice: the zone whose board pins it (quests.json "board"),
                                    // 0 = every board
    bool dawn;                      // (STORY.md 4b) its goals count only at dawn on the DS clock
                                    // (calendar.h Cal_Dawn; quests.json "dawn": true)
    u16 huntItem, huntMob, huntKills;   // (quests.json "hunt") an item goal's piece only this monster
                                    // carries, about once in huntKills while the quest is under way; huntKills 0 = none
    u8 type;                        // QuestType (pack_assets.py quest_type): its icon; a main quest can't be abandoned
    u8 repeat;                      // (quests.json "repeat") a board notice that comes back: 0 once,
                                    // 1 daily, 2 weekly (quest.c Quest_RepeatCheck; the standing is REP_REPEAT)
    bool arcSkip;                   // (quests.json "arc": false) doesn't hold its town's ending (quest.c
                                    // Quest_ZoneCheck): an end-game errand handed out in an early town
    // (seasonal notices + work orders) all 0 = none
    u8 season;                      // quests.json "season": 1 + the gEvents index of its event: offered only while it runs
    u8 workSkill;                   // "work": a work order, 1 + the life skill whose level picks it ...
    u8 workMin, workMax;            // ... posted for these life levels of it ...
    u8 rotaI, rotaN;                // ... on the days where (day + its board's zone) % rotaN == rotaI (rotaN < 2: daily)
    u8 lifeSkill;                   // "life_exp": 1 + the life skill it pays EXP in ...
    u16 lifePm;                     // ... per mille of that skill's current level
    u16 expPm;                      // "exp_pm": EXP as per mille of the hero's current level (instead of exp)
} QuestDef;
// (quests.json "secret") a boss nobody has seen yet: drops.c Bestiary_Secret, quest.c
typedef struct { u16 quest, mob, item; const char *how, *what, *again; } QuestSecret;
// what kind of quest: the Quests page's and the tracker's icons (ui_icons.json "quest")
enum QuestType { QTYPE_SIDE, QTYPE_MAIN, QTYPE_CLASS, QTYPE_NOTICE, QTYPE_DELVE, QTYPE_COUNT };

// cutscenes (content/scenes.json, placeholder runner scene.c)
// camera: a = mob species to look at (-1 = back to the hero); mist: a = 0..16 white mist on the top screen; npcs: the
// map's NPCs re-placed (after a set flag shows / hides some: the priest who becomes Leira)
enum { SC_SAY, SC_WAIT, SC_FADE_OUT, SC_FADE_IN, SC_SET, SC_CAMERA, SC_MIST, SC_NPCS,
       SC_HERO, SC_HURT, SC_USE, SC_AUTO, SC_TIP, SC_FOLLOW, SC_LEAVE,     // (Emberfoot's drill, cameos)
       // (the King's audience) pace: s1 = (npc index), a = px either side (0: home, the scene waits for it).
       // ask: a = option count, s1 = speaker, s2 = the prompt; then per option an OPT (s1 = label, a = how many rows
       // its answer takes, which follow it), then ASKEND (s1 = the way out, s2 = the line before an answer said again)
       SC_PACE, SC_ASK, SC_OPT, SC_ASKEND,
       SC_DEMO,        // (Brann's classes) a = ClassId (-1: the demo ends), s1 = (the level); demo.c
       // Cutscenes: s1 = who (SCENE_WHO: an NPC index, an actor
       // slot SCENE_ACTOR + k, the hero SCENE_HERO). walk: a = dx px (the scene waits); face: a = -1 / 1 / 0 the hero;
       // pan: the camera on who; emote: a = the glyph; hide: a = 1 hide / 0 show; music: a = gSceneSongs index (-1:
       // the map's); bars: a = on; if: a = flag, s1 = rows to skip when it isn't set (else: s1 = rows to skip);
       // actor: a = look (NPC index), s1 = slot + 16 * (dx from the hero + 1024); actor_at: s1 = slot + 16 * NPC index
       // (stands in their place, they hide); look: a = look, s1 = slot; actor_off; mist_hold: the mist stays for a
       // vision that follows (vision.c)
       SC_WALK, SC_FACE, SC_PAN, SC_EMOTE, SC_HIDE, SC_MUSIC, SC_BARS, SC_IF, SC_ELSE, SC_ACTOR, SC_ACTOR_AT,
       SC_LOOK, SC_ACTOR_OFF, SC_MIST_HOLD,
       SC_RISE,        // (Moander's Tree) a = a monster (-1: gone), s1 = dx from the hero: it stands there, no fight
       // s1 = who. step: a px towards the hero
       // (a < 0: backing away, still facing them); leave: a px away, turned round; exit: off past the screen's edge,
       // then hidden (a = -1 / 1 the way, 0: away from the hero, 2: past the hero, 3: that, running)
       SC_STEP, SC_LEAVE_PX, SC_EXIT,
       SC_FILM,        // s1 = a story film (nitrofs film/<s1>.flm): saved, played full screen, the map back (film.c)
       SC_GESTURE,     // s1 = who, a = which of their two gestures (tools/npc_cast.py)
       // (the Unsteady Tower) s1 = who. climb: a px up (< 0: down); topple: falls over on its foot to a = -1 left /
       // 1 right (a ladder kicked away); drop: a px down, turning as it goes (a beam cut loose)
       SC_CLIMB, SC_TOPPLE, SC_DROP,
       // pose: s1 = who, a = its steps in their file (first | count << 6 | round and round << 12; 0 = standing again); feel: a = a
       // sound | shake << 8; puff: dust or snow at s1's feet, a px to the side; hero_at: the hero to x = a, y = s1 (in the dark)
       // hero_to: the hero walks to x = a; actor_in: a = look, s1 = slot | from the right << 4 | their x << 5: they walk on from that side
       SC_POSE, SC_FEEL, SC_PUFF, SC_HERO_AT, SC_HERO_TO, SC_ACTOR_IN,
       SC_PERSON,      // a = 1 / 0: a hero who is a creature stands there as the person made in the creator (Player_AsPerson)
       SC_MARK, SC_MEET };      // s1 = up to three places from the hero (4 px units, a signed byte each) an actor will stand on
// a story film the Journal's Story tab lists (content/films.json): it shows once quest has reached when
// (0 accepted, 1 its boss down, 2 turned in), flagIf set (0xFF: none) and neither flagNot set
typedef struct { const char *key, *title, *summary; u16 quest; u8 when, chapter, flagIf, flagNot[2]; } FilmDef;
// (content/late_scenes.json) a scene that waits on a map for its flags (so also for a hero already past the
// quest that plays it), and a flag an older save gets from the quests it has done
typedef struct { u8 scene; u16 level; u8 need[3], not[5]; } LateScene;      // flags; 0xFF: none
typedef struct { u8 flag, unless; u16 quest, orQuest; } LateFlag;           // quest done, and unless not set or orQuest done
typedef struct { MobId species; const char *text; } KeeperLine;             // (content/keeper_lines.json) the Memory Keeper on a boss
#define SCENE_HERO  999
#define SCENE_ACTOR 1000
enum { SCH_IDLE, SCH_LEFT, SCH_RIGHT, SCH_JUMP, SCH_ATTACK, SCH_DOWN };                   // SC_HERO: what the hero does
typedef struct { u8 op; s16 a; const char *s1; TextId s2; } SceneCmd;
typedef struct { u16 first; u8 count; } SceneDef;

// DAILY_SKILL + a LIFE_*: that life skill's own sessions
enum DailyKind { DAILY_KILL, DAILY_DROP, DAILY_LIFE, DAILY_DANCE, DAILY_FEED, DAILY_BRUSH, DAILY_TRICK, DAILY_PETBATTLE,
                 DAILY_NET, DAILY_FLOOR, DAILY_GEAR, DAILY_MARKET, DAILY_CROFT, DAILY_NOTICE, DAILY_SKILL = 32 };
typedef struct { u8 kind; u16 n; const char *text; u8 most; const char *one; } DailyTask;    // most: a day's amount is n..most, %u in text (one: the text for 1)
typedef struct { u8 stamps; u32 meso; u16 itemFirst; u8 itemCount; u16 grist; } DailyReward;   // items in gQuestRewards

typedef struct {            // farming: seed -> crop, grows in real time
    u16 seed, crop;
    u8 lv;
    u16 minutes;
    u8 yieldMin, yieldMax, backMin, backMax;
    u16 exp;
    u8 herbWeight;          // weight among the seeds herb picking turns up (0 = never)
} CropDef;

typedef struct {
    MobId species;
    u8 lv, regionMask;
    u16 cooldownMin;
    u16 baitFirst, lootFirst;  // into gTrapItems
    u8 baitCount, lootCount;
    u8 zoneLv;                 // tracks only where the zone's monsters are at least this level (0 = any)
    u8 trophyPct;              // chance of the trophy on top of the loot
    u16 trophy;                // ITEM_NONE = none
} TrapDef;

enum WorldIcon { WICON_VILLAGE, WICON_CASTLE };
enum ZoneType { ZONE_CITY, ZONE_TOWN, ZONE_FIELD };

typedef struct {            // main story chapter (done when the act quest `until` is turned in; world.c)
    u16 goal;               // level id: the chapter's home town (the map's pin when no main quest has a place)
    u16 minLevel;           // (world.c's live step: the main quest's level)
    u16 until;              // gQuests index
    u16 orUntil;            // or this one: the evil route's (0xFFFF none)
    const char *title, *text;
} StoryStep;
