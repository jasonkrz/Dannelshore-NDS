#pragma once
#include "enhance.h"
#include "physics.h"
#include "combat.h"
#include "gen/assets.h"
#include "skill.h"

// Player logic consumes an abstract input, never the hardware keys directly,
// so auto-hunt (idle) can drive the exact same code path as the d-pad.
typedef struct {
    u16 held;
    u16 pressed;
    u8 cast;                    // auto-hunt: class skill index / HOTKEY_BASIC to use now, 0xFF none
} PlayerInput;

enum PlayerState { PS_GROUND, PS_AIR, PS_ROPE, PS_ATTACK, PS_CHANNEL };

typedef struct {
    Body body;
    u8 state;
    s8 facing;                  // -1 left, +1 right
    u8 anim, animStep, animTick;
    u8 curFrame;
    bool frameDirty;            // merged frame must be re-uploaded at vblank
    u8 attackTimer;
    bool attackHitDone;
    u8 invuln;                  // i-frames after being hit (blinks)
    u8 ropeCooldown;            // blocks re-grabbing right after a rope jump
    u32 equipMask;              // bit per EquipSlot (visual layers shown)

    // progression
    u8 classId;                 // ClassId
    u16 level;
    u32 exp;
    // past the level cap EXP fills Mastery: each Mastery
    // level adds a little on a turning track (Player_MasteryMods). Saved in v69 (the old talentSpec bytes).
    u16 mastery;
    u32 masteryExp;
    u16 baseStat[4];            // STR DEX INT LUK incl. assigned AP (before gear)
    u16 equip[SLOT_COUNT];      // ItemId per slot, ITEM_NONE if empty (SLOT_BODY unused)
    u16 cosmetic[SLOT_COUNT];   // CASH items: override the look, no stats, own slots
    StatBlock stats;            // totals: class + AP + level growth + gear + derived
    s32 hp, mp;                 // current; max = stats.v[STAT_MAX_HP/MP]
    u32 meso;                   // currency
    u32 offlineKills;           // lifetime kills made while away (kept apart; unused for now)
    u32 grist;                  // premium currency (difficult quests, bosses, shinies, daily stamps)
    u32 kills;

    // class skills (index = position in gClasses[classId].skills)
    u8 skillLv[MAX_CLASS_SKILLS];
    u8 hotkey[HOTKEY_COUNT];    // the live bar: A Y X, R+A R+Y R+X -> class skill index / HOTKEY_BASIC / HOTKEY_EMPTY
    u8 hotbar;                  // preset in use (0..HOTBAR_PRESETS-1)
    u8 mobPath;                 // the Mob class's evolution path (evolve.c), 0 = none yet (save v46)
    u64 autoOff;                // a bit per class skill auto-hunt leaves alone (Skill_AutoOn); saved per skill
    u8 stance;                  // class skill index + 1 of the stance auto-hunt keeps up (SKF_STANCE), 0 = the first
    u8 barKey[HOTBAR_PRESETS][HOTKEY_COUNT];    // the presets (the live one is written back by Hotbar_Store)
    u16 barItem[HOTBAR_PRESETS][HOTKEY_COUNT];
    u16 skillCd[MAX_CLASS_SKILLS];      // cooldown ticks left
    u16 buffTicks[MAX_CLASS_SKILLS];    // buff ticks left
    s32 shieldHp;               // Armor Up temporary HP
    u8 castIdx;                 // skill being performed in PS_ATTACK
    u8 dashTicks;               // charge skills: frames of dash left
    s32 dashStartX;
    u16 channelTicks;           // PS_CHANNEL (Hearth)
    u8 formAnim, formStep, formTick;    // animation state while drawn as a mob
    u32 mobKills[MOB_SPECIES_COUNT];    // bestiary (Journal)
    u32 mobDropsFound[MOB_SPECIES_COUNT];
    u16 shinyKills[MOB_SPECIES_COUNT];
    ItemEnh equipEnh[SLOT_COUNT];       // scroll upgrades of worn gear  // bestiary: shinies of each species defeated (online only)   // bit i = gMobDropList[listFirst + i] found
    u8 mobSeen[(MOB_SPECIES_COUNT + 7) / 8];
    u8 mobKnown[(MOB_SPECIES_COUNT + 7) / 8];   // heard of it (a rumour, a quest): a Journal entry, nothing more
    u16 hotItem[HOTKEY_COUNT + 1];  // consumable bound to a slot (A Y X R+A R+Y R+X), then L (ITEM_NONE = its skill)
    PlayerLook look;            // skin / hair / face (Player_SetLook)
    char name[16];              // the hero's name (character create; "" = unnamed, older saves)
} Player;

#define HOTITEM_L HOTKEY_COUNT  // index of L in hotItem (the slots before it)
#define ITEM_AUTO 0xFFFE        // hotItem: "Auto potion" = the best item for what's missing (one key; L by default)

extern Player gPlayer;
extern s16 gPlayerShowScale;               // 256 = 1x; character creation shows the hero at 2x (beta B08, charsel.c)

void Player_Init(s32 x, s32 feetY);
void Player_SetEquipMask(u32 mask);   // re-merges layers into 8bpp frames
void Player_Update(const PlayerInput *in);
void Player_Draw(void);
void Player_UploadFrame(void);        // call in vblank
void Player_TakeHit(s32 dmg, s32 fromX);
void Player_Drag(s32 feetY);             // pulled straight down to there, through platforms and off ropes
void Player_Dodge(void);                      // a blinded mob's touch missed
// Hits pass through: i-frames, or a talk / vision / scene is up, or one closed a moment ago (Player_TalkGrace)
bool Player_Untouchable(void);
bool Player_InCombat(void);                      // hit in the last 5 s (no switching heroes)
void Player_CombatClock(void);                   // once a frame (main.c)
void Player_Guarded(void);                    // a summon took a blow for you: a short cooldown
s32 Player_TalkSpot(s32 atX);                  // where the hero would stand to talk to someone at atX (-1: right here)
void Player_TalkStep(s32 atX, s32 to);         // the step there (to -1: none), then facing them
void Player_TalkGrace(void);                  // a talk just closed: a short spell of no hits to step away in
bool Player_RopeAhead(void);                 // Up here would grab a rope / ladder (so Up doesn't talk)
bool Player_KnockHold(void);                  // just knocked back: the NPC you stood by stays in talk range
void Player_AddExp(u32 exp);
u32 Player_ExpToNext(u16 level);
u32 Player_MasteryToNext(u16 mastery);      // Mastery EXP from this Mastery level to the next
#define MASTERY_MAX 999

s32 Player_Might(void);                 // Combat_Might of the gear and stats on, buffs left out
// Cooldown Cut and Buff Time on gear and sets (not from skills or pets)
// also hit: every skill +1 % damage a point of Cooldown Cut, and +0.4 % damage a point of Buff Time while a buff runs (a skill, a dish, a tonic)
#define GEAR_SKILL_PCT_MAX 20
#define GEAR_BUFF_PCT_MAX  15
s32 Player_GearSkillPct(s32 cooldownCut);    // % for that much Cooldown Cut
s32 Player_GearBuffPct(s32 buffTime);        // % for that much Buff Time
bool Player_GearStatNote(u8 stat, s32 value, char *b, size_t n);   // "Skill Dmg +4%", "Dmg +4% while buffed"; false = no such stat
extern u8 gGearSkillPct;                     // worn now (skill.c SpecFor)
void Player_RecalcStats(void);                // after level/AP/equip changes
bool Player_CanEquip(u16 itemId);
bool Player_ItemRepOk(u16 itemId);    // its req_rep standing is met (else: worn, stats off)
// Which classes can wear it (bit per class): the item's class list (none = everyone), narrowed by the
// weapon type's (item cards draw it with UiCard_ClassRow).
u16 Player_ItemClassMask(u16 itemId);
int Player_SetWorn(u8 set);               // pieces of item set `set` worn now (equipment, not cosmetics)             // level, stat and class requirements
u16 Player_ReqStat(u16 itemId, int stat);     // effective STR..LUK requirement (after req cuts)
// Become another class: stats re-rolled for the level, skills reset (SP refunded),
// gear the class can't wear goes to the bag, the class kit is added.
void Player_SetClass(u8 classId);
// Ability points: AP_PER_LEVEL a level. Auto (the default) puts them into the class's two stats by its
// split at each level up; manual leaves them free to spend on the Hero page. Free = earned - assigned.
#define AP_PER_LEVEL 5
extern bool gManualAp;                          // saved: SAVEOPT_MANUAL_AP
u16 Player_ApFree(void);
bool Player_ApAdd(int stat);                    // stat 0..3 = STR..LUK: one free AP into it
void Player_ApAutoSpend(void);                  // every free AP by the class split (switching auto back on)
u32 Player_ApResetCost(void);
bool Player_ApReset(void);                      // every assigned AP back to free (meso)
void Player_ApplyClassLook(void);             // after loading a save
// Wear an item (equip or cash -> cosmetic). Returns false if requirements
// fail. *prev gets the item that was in the slot (ITEM_NONE if empty).
// Wear an item carrying scroll upgrades; the replaced item (and its upgrades) come back in prev / prevEnh.
bool Player_WearEnh(u16 itemId, const ItemEnh *enh, u16 *prev, ItemEnh *prevEnh);
u8 Player_SlotFor(u16 itemId);
#define GEAR_PATH 80
const char *Gear_Path(const char *key, char out[GEAR_PATH]);   // an ItemData.layerFile's file; a path stays as it is
const char *Player_VisualFile(u8 slot);   // the gear layer key (ItemData.layerFile; the body: its path) the slot shows now (cosmetic over equip), or NULL      // the equip slot wearing it would use (rings: ring1, then ring2)
u16 Player_TakeOffEnh(u8 slot, bool cosmetic, ItemEnh *out);
bool Player_Wear(u16 itemId, u16 *prev);
void Player_WearOutfit(u8 k);
void Player_SkinFixPal(u16 *pal);               // a face palette's skin-coloured entries -> the current skin                  // starter outfit k (gStarterOutfits), creation
void Player_RestoreWorn(u8 slot, u16 itemId, const ItemEnh *enh, bool cosmetic);   // save load: no checks
// Take off whatever is in slot (equipment or cosmetic set). Returns the item.
u16 Player_TakeOff(u8 slot, bool cosmetic);     // (a look worn from the Wardrobe: ITEM_NONE, it stays there)
void Player_RefreshLooks(u32 slots);            // cosmetic[] changed in these slots (wardrobe.c): the hero redrawn once
void Player_AsPerson(bool on);                  // in a scene: the pig as the person they were (look, plain clothes); nothing saved
bool Player_IsPerson(void);
u16 Player_ShownItem(u8 slot);                  // what that slot shows: a cosmetic or look, a full set's outfit, the gear
// Consumables (type USE): drink / eat one from the bag. False if nothing to gain.
bool Player_UseItem(u16 itemId);
void Player_TeleportDone(u16 item, int to);   // the Teleport Rock went: a charge, then the map change
void Player_UseText(u16 itemId, char *out, int n);     // "Restores 120 HP"
// Best item in the bag for what's missing (HP when hp, else MP), used by L and auto-hunt.
bool Player_QuickUse(bool hp);
bool Player_AutoCure(void);             // Settings "Use cures on ailments": the cure for what the hero has
bool Player_AutoMp(void);               // auto-hunt's MP potion: a plain one for an eighth of MaxMP
s32 Player_OfflineDrink(s32 missing);  // away hunting: drinks the HP item auto-hunt would, quietly; HP given (0 = none)
u16 Player_KeyItem(int key, bool *ready); // HUD: item that key would use (ITEM_NONE = none / its skill); *ready = right now
void Player_TickUse(void);          // once per frame
u16 Player_AutoSupply(void);        // the HP item auto-hunt will use next (header box), ITEM_NONE = none
u32 Player_MpItemCount(void);       // MP-restoring items in the bag, every stack counted (auto-hunt's reserve)
// Bound consumables: Y / X / R / L can each hold a potion or food. When the
// stack runs out the key uses the closest remaining item of the same kind (HP / MP), so you work
// through everything you carry; the binding itself stays.
void Player_SipArm(void);           // (report.c) L's next plain potion can be put back: Player_SipUndo
void Player_SipDisarm(void);
bool Player_SipPlain(void);
void Player_SipUndo(void);
bool Player_UseHotItem(int key);    // key: a hot-bar slot, or HOTITEM_L
void Player_BindItem(int key, u16 item);    // ITEM_NONE unbinds; one key per item
void Player_NewGameBag(void);                 // starter bag contents
// Merged 8bpp 32x32 frame + its 256-colour palette (for UI previews)
const u8 *Player_MergedFrame(u8 frame);
u8 Player_PoseAnim(u8 anim);
void Player_HoldPose(u8 anim);                 // the camp: this pose, animated, no physics
void Player_SetLook(const PlayerLook *look);   // reloads the skin / face / hair layers and re-merges
void Player_HoldGear(bool on);                 // the salon: keep the gear files read between merges until off
void Player_PreviewOutfit(const u16 *equip, const u16 *cosmetic, const PlayerLook *look, u8 classId);
// Appearance layer k (0 = face, 1 = hair) for the portrait: its key ("look_face_20000"), or NULL if none,
// and the palette variant to use. Player_SkinVariant: the body layer's palette variant.
const char *Player_LookKey(u8 k, u8 *variant);
bool Player_RiderInFront(void);     // riding, drawn over the mount: the rider is in OAM_MOUNT, the creature in OAM_PLAYER
u8 Player_SkinVariant(void);        // PANIM_STAND / WALK / SWING -> the held weapon's pose (others unchanged)
void Player_PaletteInto(u16 *dst256);
// The hero's loaded look layers (0 = body / skin, 1 = face, 2 = hair: tiles + palette variant as worn), NULL if
// not loaded. For the Class page preview (classprev.c).
const EquipLayerGfx *Player_LookLayer(u8 k);
u8 Player_WeaponType(void);
extern bool gStatsPeek;     // Player_RecalcStats: the numbers alone, no aura or outfit loaded (Loadout_Peek)
static inline s32 Player_MaxHp(void) { return gPlayer.stats.v[STAT_MAX_HP]; }
static inline s32 Player_MaxMp(void) { return gPlayer.stats.v[STAT_MAX_MP]; }

// Hurtbox (pixels): [l, r) x [t, b)
void Player_Bounds(s32 *l, s32 *t, s32 *r, s32 *b);    // half height while prone
bool Player_ProneAttacking(void);              // the attack under way is a prone stab
bool Player_LastCastManual(void);              // the last attack started came from the player's keys / rune
