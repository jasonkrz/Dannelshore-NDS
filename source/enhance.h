// Per-item upgrades that travel with one equip:
//
// Scrolling (MapleStory-style). Every equip has upgrade slots (items.json "upgrades",
// default by slot); each scroll used on it takes one slot, works with its success %
// (+ scroll_bonus) and then adds its stats. Some scrolls can destroy the item when
// they fail (ScrollDef.destroy).
//
// Crafted bonus stats. Gear made at a station rolls 0-4 bonus stats: the better the
// recipe score (plus craft_success) and craft_quality (Tailor), the more and the
// better. 1 = Fine, 2 = Superior, 3 = Exquisite, 4 = Masterwork.
// One of them may instead be "+1 <skill>": a skill the crafter has learned. It is kept in the same
// saved pair: bs = ENH_SKILL_MARK | high bits of the skill's permanent number (content/skill_ids.json,
// gSkillStableId), bv = 1 + its low 6 bits. So the save layout, the post and the market carry it unchanged.
//
// The record lives on the item itself (ItemEnh): gInv.enh[] for the Equip tab of the
// bag, gPlayer.equipEnh[] for worn gear, MarketListing.enh for gear in your shop.
// the favourite star rides along in it too (ItemEnh.fav), so it follows the exact piece.
#pragma once
#include <nds.h>
#include "combat.h"
#include "gen/assets.h"

#define ENH_STATS 14
#define ENH_BONUS 4
extern const u8 kEnhStat[ENH_STATS];        // StatId of each ItemEnh.v[] entry

typedef struct {
    u8 used;                // upgrade slots spent (success or not)
    u8 ok;                  // successful scrolls ("+N" after the name)
    s16 v[ENH_STATS];       // stats gained from scrolls
    u8 bs[ENH_BONUS];       // crafted bonus stats: StatId ...
    s8 bv[ENH_BONUS];       // ... and value (0 = none; filled from index 0)
    u8 tier;                // (R8) each bonus line's tier, 2 bits a line (line k at bits 2k): 0 = T1, 1 = T2, 2 = T3
    u8 rf;                  // (save v79) reforges since a line on this piece last rose a tier (price + pity)
    u8 fav : 1, up : 7;     // (save v91 / vault v11) fav 1 = a favourite: no bulk action stores, sells or
                            // drops it (lootfilter.h Fav_*). Not an upgrade: Enh_Empty and Loadout_Print ignore it.
                            // up (save v96 / vault v12): the level it was raised to, 0 = never
    u8 pw;                  // the power set on it + 1, 0 = none (gearpower.h); up and pw are upgrades
} ItemEnh;                  // 42 B
static inline bool Enh_Fav(const ItemEnh *e) { return e && e->fav; }
#define ENH_SKILL_MARK 0x80                 // bs[k] with this bit: a "+1 <skill>" bonus (see above)
// a secondary stat from a scroll (Boss Dmg, Drop, Meso...: no place of its own in v[]) takes one of the same
// saved pairs: bs = ENH_SEC_MARK | StatId, bv = its total. One pair a stat; the pairs are shared with the crafted bonuses.
#define ENH_SEC_MARK 0x40
static inline bool Enh_IsSkill(const ItemEnh *e, int k) { return e->bv[k] && (e->bs[k] & ENH_SKILL_MARK); }
static inline bool Enh_IsSec(const ItemEnh *e, int k) { return e->bv[k] && (e->bs[k] & 0xC0) == ENH_SEC_MARK; }
int Enh_Secs(const ItemEnh *e);             // secondary stats scrolled on (0-4)
u16 Enh_SkillOf(const ItemEnh *e, int k);   // that bonus's SkillId (gSkills index), 0xFFFF = none / unknown
u8 Enh_SkillLevels(const ItemEnh *e, u16 skillId);   // crafted "+N" to this skill (0 = none)
int Enh_BonusLabel(const ItemEnh *e, int k, char *b, int n);   // "+3 STR" / "+1 Life Tap" (returns length)

// rnd(n) -> 0..n-1. Rng_Range for real rolls; the Free Market passes its seeded one.
typedef u32 (*EnhRnd)(u32 n);

// save layout (v18 scroll part + v19 crafted part)
typedef struct { u8 used, ok; s16 v[ENH_STATS]; } ItemEnhSave;    // 30 B
typedef struct { u8 bs[ENH_BONUS]; s8 bv[ENH_BONUS]; } CraftSave;  // 8 B
// (save v96 / vault v12) ItemEnh.up and .pw go in bits these rows never used, so every place a piece is kept (bag,
// worn, vault, Wardrobe, post, Free Market) carries them: used bits 4-7 = up bits 0-3, ok bits 4-6 = up bits 4-6; ok bit 7:
// a power is on it, in the top 4 bits of v[0] (its low half) and v[1]. A piece with neither saves as it always did.
void Enh_ToSave(const ItemEnh *e, ItemEnhSave *s, CraftSave *c);    // (the tier byte: e->tier, saved beside it)
// tier = the saved tier byte (0 where an older save had none: every line T1); it follows the lines as they close up
void Enh_FromSave(ItemEnh *e, const ItemEnhSave *s, const CraftSave *c, u8 tier);

// (affix tiers) Every bonus line has a tier, T1-T3. Dropped gear rolls it (T3 the rarest,
// about 1 line in 20; bosses, Hard and deep floors more), then its value inside the tier's band of the line's range (T1
// 50-80 %, T2 80-95 %, T3 100-115 %). Crafted, scrolled and older lines are T1.
static inline int Enh_Tier(const ItemEnh *e, int k) { return 1 + ((e->tier >> (2 * k)) & 3); }   // 1-3
static inline void Enh_SetTier(ItemEnh *e, int k, int t)
{
    e->tier = (u8)((e->tier & ~(3 << (2 * k))) | (((t < 1 ? 1 : t > 3 ? 3 : t) - 1) << (2 * k)));
}
int Enh_StatTier(const ItemEnh *e, int stat);   // the best tier among the bonus lines on this StatId (0 = no line)
// Reforging (the Scrollkeeper, ui_reforge.c): one bonus line rolled again from the piece's own pool at the reforge
// odds (T3 rarer than any drop); the hero keeps it or the old line. Skill bonuses ("+1 Rend") don't reforge.
// Each reforge on a piece costs 1 % more (up to 2x) until a line on it rises a tier (ItemEnh.rf, then 0 again).
// At ENH_PITY_T2 / ENH_PITY_T3 reforges a T1 / T2 line's first fresh line is its own stat one tier up.
#define ENH_PITY_T2 15
#define ENH_PITY_T3 130
static inline int Enh_PityAt(int tier) { return tier == 1 ? ENH_PITY_T2 : tier == 2 ? ENH_PITY_T3 : 0; }   // 0: none (T3)
bool Enh_CanReforge(const ItemEnh *e, int k);
// a fresh line for line k: its pair and tier (the other lines' stats excluded); pity: line k's own stat a tier up
// other: the fresh line already rolled (NULL = none); the new one never equals it, nor the old line
bool Enh_ReforgeRoll(u16 equip, const ItemEnh *e, int k, bool pity, const ItemEnh *other, u8 *bs, s8 *bv, u8 *tier, EnhRnd rnd);
u32 Enh_ReforgePrice(u16 equip, u8 rf);         // meso a reforge of this piece costs at rf reforges (shop_discount counted)

enum { ENH_OK, ENH_FAIL, ENH_DESTROYED };

int Enh_Bonuses(const ItemEnh *e);          // crafted bonus stats (0-4)
static inline bool Enh_Empty(const ItemEnh *e) { return !e || (!e->used && !e->bv[0] && !e->pw && !e->up); }
const char *Enh_QualityName(const ItemEnh *e);  // NULL = not crafted with bonuses
u8 Enh_QualityColor(const ItemEnh *e);

bool Enh_Fits(u16 scroll, u16 equip);       // right slot (and weapon type)
bool Enh_HasRoom(u16 scroll, const ItemEnh *e);  // a secondary scroll: a bonus place free, or its stat already there
const char *Enh_ScrollFor(u16 scroll);      // "Cap", "Claw", "Any armor"...
int Enh_SlotsLeft(u16 equip, const ItemEnh *e);
// Clean Slate scrolls (items.json scroll "restore": true): fit any gear with upgrade slots; on success the
// item gets back one slot a failed scroll used (used - 1); on failure nothing changes but the scroll is spent.
bool Enh_IsRestore(u16 scroll);
int Enh_Failed(const ItemEnh *e);          // slots spent by failed scrolls (used - ok)
int Enh_Chance(u16 scroll);                 // success %, scroll_bonus included (max 100)
// Roll it: spends the slot, adds the stats on success. Doesn't touch the bag or the scroll.
int Enh_Roll(u16 scroll, u16 equip, ItemEnh *e);

// Crafted gear: roll bonus stats into e (cleared first). score 0-100, quality = craft_quality.
void Enh_CraftRoll(u16 equip, int score, int quality, ItemEnh *e, EnhRnd rnd);
// Dropped gear rolls bonus lines too, Diablo-style: how many follows its rarity (a common seldom has one, a
// legendary three or four), each a main stat or a secondary one (Crit, Boss, Drop, Meso, EXP; rarely Spawn Rate,
// Shiny, Cooldown, Summon / DoT %, Final Dmg). Values grow with the item's level and rarity. boost (0 field, 1 boss
// or dungeon, 2 Hard / treasure room, 3 deep endless) adds lines and value. Main stats lean to the class that wears
// it; an any-class piece leans to the finder's class. Stored in the crafted pairs (secondaries with ENH_SEC_MARK),
// so saves, the post and the Market carry them unchanged. e is cleared first.
void Enh_DropRoll(u16 equip, int boost, ItemEnh *e, EnhRnd rnd);
// Someone else used a few scrolls on it (Free Market offers): chance = the scroll's own %.
void Enh_SimulateScrolls(u16 equip, int tries, ItemEnh *e, EnhRnd rnd);

s32 Enh_Stat(const ItemEnh *e, int stat);       // scroll bonus to one StatId
s32 Enh_CraftStat(const ItemEnh *e, int stat);  // crafted bonus to one StatId
void Enh_AddMods(StatBlock *s, const ItemEnh *e);

// Every stat of an item with its upgrades, merged: base stats first (in items.json
// order), then ones only upgrades gave. up[i]: 1 = scrolled, 2 = crafted, 3 = both.
#define ENH_MAX_LINES 24
int Enh_ItemStats(u16 item, const ItemEnh *e, u8 stat[], s32 val[], u8 up[], int max);
s32 Enh_ItemStat(u16 item, const ItemEnh *e, int stat);
// Name with "+N" for successful scrolls.
void Enh_Name(char *b, int n, u16 item, const ItemEnh *e);
// Market value multiplier for an upgraded item, in %.
u32 Enh_ValuePct(const ItemEnh *e);
