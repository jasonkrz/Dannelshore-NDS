#include "areafx.h"
#include "gearpower.h"
#include "borrow.h"
#include "festival.h"
#include "talent.h"
#include "favor.h"
#include <stdio.h>
#include "bossfight.h"
#include "death.h"
#include "evolve.h"
#include "skill.h"
#include "scene.h"
#include "heat.h"
#include "enhance.h"
#include "quest.h"
#include "mount.h"
#include "hfx.h"
#include "sfx.h"
#include "feel.h"
#include <string.h>

#include "dmgnum.h"
#include "enchfx.h"
#include "fx.h"
#include "game.h"
#include "construct.h"
#include "lootroom.h"
#include "spellfx.h"
#include "node.h"
#include "gfx.h"
#include "inventory.h"
#include "level.h"
#include "life.h"
#include "log.h"
#include "testmode.h"
#include "mob.h"
#include "nav.h"
#include "gadget.h"
#include "player.h"
#include "save.h"
#include "ui_common.h"
#include "world.h"
#include "text.h"
#include "ailment.h"

#define TICKS_PER_DS 6              // 60 fps: 1 decisecond = 6 frames
#define REGEN_TICKS  300            // HP/MP regen every 5 s
#define MAX_PROJ     (OAM_PROJ_LAST - OAM_PROJ_FIRST + 1)
#define MAX_SUMMONS  (OAM_SUMMON_LAST - OAM_SUMMON_FIRST + 1)
#define BASIC_SHOOT_RANGE 165
#define BASIC_MELEE_RANGE 33
#define PROJ_Y       15        // projectiles fly this far above the feet
#define PROJ_GRAVITY      FX(0.225)

const u16 gHotkeyKeys[HOTKEY_KEYS] = { KEY_A, KEY_Y, KEY_X };
const char *const gHotkeySlotName[HOTKEY_COUNT + 1] = { "A", "Y", "X", "R+A", "R+Y", "R+X", "L" };

int Hotkey_Slot(int key, u16 held) { return key + ((held & HOTKEY_SHIFT) ? HOTKEY_ROW : 0); }

void Hotbar_Store(void)
{
    Player *p = &gPlayer;
    u8 n = p->hotbar < HOTBAR_PRESETS ? p->hotbar : 0;
    memcpy(p->barKey[n], p->hotkey, sizeof p->hotkey);
    memcpy(p->barItem[n], p->hotItem, sizeof p->barItem[n]);
}

bool Hotbar_Empty(u8 n)
{
    for (int k = 0; k < HOTKEY_COUNT; k++)
        if ((gPlayer.barItem[n][k] != ITEM_NONE && gPlayer.barItem[n][k] != ITEM_AUTO) || (gPlayer.barKey[n][k] != HOTKEY_EMPTY && gPlayer.barKey[n][k] != HOTKEY_BASIC))
            return false;
    return true;
}

void Hotbar_Copy(u8 n)
{
    memcpy(gPlayer.barKey[n], gPlayer.hotkey, sizeof gPlayer.barKey[n]);
    memcpy(gPlayer.barItem[n], gPlayer.hotItem, sizeof gPlayer.barItem[n]);
}

void Hotbar_Select(u8 n)
{
    Player *p = &gPlayer;
    if (n >= HOTBAR_PRESETS || n == p->hotbar)
        return;
    Hotbar_Store();
    p->hotbar = n;
    memcpy(p->hotkey, p->barKey[n], sizeof p->hotkey);
    memcpy(p->hotItem, p->barItem[n], sizeof p->barItem[n]);
}
const char *const gCastResultText[] = {
    "", "No skill on that button", "Skill not learned", "That skill is passive",
    "Still cooling down", "Not enough MP", "Out of materials", "Already in town",
    "Visit a town first", "Only in your animal form", "Needs a shield", "Not enough HP",
    "Not in this subclass", "Sealed",
};

typedef struct {
    bool active, gravity;
    u8 sprite, targets, explodePx;
    s8 dir;
    fx x, y, vx, vy;
    s16 left;                       // px of flight remaining
    u32 hitMask;
    AttackSpec atk;
    u8 chomp;                       // SkillChomp: Fanged Rupture's burst bites (Explode)
} Proj;

typedef struct {
    bool active;
    u8 kind, skill;                 // SummonKind, class skill index
    // (bughunt) was a u8 next to kind: MobId is u16, so Raise Dead on a map whose monsters
    // are species 256+ (97 of 250 maps) cut the species down to an unloaded one: Gfx_Mob() NULL, read through
    // in UpdateSummons / Skill_Draw (garbage ghost sprites or a crash)
    MobId species;                  // MobSpecies (undead)
    u8 animStep, animTick, flash;
    s8 dir;
    s32 x, y;                       // feet (undead float), px
    u16 ticks, cd, every;
    s16 range;
    s32 hp, maxHp;                  // turrets: monsters can wreck them
    u8 bump;                        // turrets: frames until the next monster contact counts
    u8 swing, swingLen;             // ticks left of the attack under way / its length
    // a skeleton's own AI (summons with HP): its foe (gMobs index, -1 none), the nav edge it is taking,
    // a hop under way (from hx0,hy0 to hx1,hy1 over hopLen frames) and when it next re-plans
    s8 foe;
    s16 edge;
    u8 hop, hopLen, replan;
    s16 hx0, hy0, hx1, hy1;
    u8 stuck;                       // frames it wanted to walk and didn't move (or stood in a wall)
    AttackSpec atk;
} Summon;

#define SUMMON_TOUCH_TICKS 45   // a skeleton takes the touching monsters' chips this often
static Proj sProj[MAX_PROJ];
static Summon sSummons[MAX_SUMMONS];
// (skills review) a status aura's effect still on the foes it caught: auto-hunt doesn't recast it until
// it wears off (the Barbarian spent a quarter of its swings re-shouting Taunt every 5 s)
static u16 sStatusLeft[MAX_CLASS_SKILLS];
// the Samurai's combo points: builders add, a finisher spends them all for +finisherPct % each;
// they fade COMBO_TICKS after the last builder
#define COMBO_TICKS (60 * 8)
static u8 sCombo;
static u16 sComboTicks;
static u8 sUltFlash;                    // the map-wide ultimate's white flash, frames left (top screen brightness)
static bool sRefunded;                  // a load refunded the skill points: say so once

static bool Skill_SlotShown(int i);      // a wreck still lying in it
// the last free summon sprite (summons fill from the first), -1 = all six out: a seated rider's mount draws there,
// right behind the rider and still behind the effects / projectiles / quest marks (mount.c)
int Skill_FreeSummonOam(void)
{
    for (int i = MAX_SUMMONS - 1; i >= 0; i--)
        if (!sSummons[i].active && !Skill_SlotShown(i))
            return OAM_SUMMON_FIRST + i;
    return -1;
}
static u16 sRegenTick;
_Static_assert(MAX_MOBS <= 32, "projectile hit mask is 32 bits");

static int NearestMob(s32 x, s32 y, s32 maxDx, s32 maxDy);   // (below: Death and Decay / Spike Growth aim with it)

// ------------------------------------------------------------------ data helpers

u8 Skill_Count(void) { return gClasses[gPlayer.classId].skillCount; }

const SkillData *Skill_Def(u8 idx)
{
    if (idx >= Skill_Count())
        return NULL;
    const SkillData *b = Borrow_Def(idx);          // a Beginner's borrowed technique: its frozen copy
    return b ? b : &gSkills[gClasses[gPlayer.classId].skills[idx]];
}

// Past maxLevel (gear's "+N <skill>" lifts the level over the cap) a value keeps its per-level step
// only while it grows away from zero (damage, targets, duration, a capstone's penalty, MP cost); values that shrink
// (cooldowns, a fading penalty) stop at their max-level value, so a bonus never zeroes a cooldown or flips a sign.
s32 Skill_Val(const LvScale *v, u8 lv, u8 maxLv)
{
    if (lv <= 1 || maxLv <= 1)
        return v->lo;
    if (lv == maxLv || (lv > maxLv && (v->hi < 0 ? -v->hi : v->hi) <= (v->lo < 0 ? -v->lo : v->lo)))
        return v->hi;
    return v->lo + (v->hi - v->lo) * (lv - 1) / (maxLv - 1);
}

// Gear skill bonuses (Diablo-style "+2 to Rend"): each worn piece's skill_bonus adds its levels
// to that skill, only if it has a learned level. LV = the effective level every effect is computed from; RAWLV =
// the learned level, which SP / talent points, refunds, prerequisites and the save count (talent.c, save.c too).
// (perf) auto-hunt scoring every skill asked for each one's level a dozen times, and each answer went through
// every worn piece and its enchants: up to 12 ms in one frame of a Lv 118 fight. While it scores (Lv_Hold .. Lv_Free; it
// changes nothing), each level is worked out once, from the few pieces that have a "+N" at all.
static bool sHold;
static u8 sHoldLv[MAX_CLASS_SKILLS];
static u64 sHoldHave;                               // bit i: sHoldLv[i] is worked out
static u8 sHoldGear[SLOT_COUNT], sHoldGearN;        // the worn slots with a skill bonus
static u8 sHoldEmp[MAX_CLASS_SKILLS], sHoldEmpN;    // the class's skills that empower another

static void Lv_Hold(void)
{
    sHoldHave = 0;
    sHoldGearN = sHoldEmpN = 0;
    for (int slot = 0; slot < SLOT_COUNT; slot++) {
        u16 e = gPlayer.equip[slot];
        if (e == ITEM_NONE)
            continue;
        bool has = gItems[e].bonusLevels != 0;
        const ItemEnh *n = &gPlayer.equipEnh[slot];
        for (int k = 0; k < ENH_BONUS && n->bv[k] && !has; k++)
            has = (n->bs[k] & ENH_SKILL_MARK) != 0;
        if (has)
            sHoldGear[sHoldGearN++] = (u8)slot;
    }
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->empowers != 0xFFFF)
            sHoldEmp[sHoldEmpN++] = i;
    sHold = true;
}
static void Lv_Free(void) { sHold = false; }

u8 Skill_GearBonus(u8 idx)
{
    if (idx >= Skill_Count())
        return 0;
    u16 id = gClasses[gPlayer.classId].skills[idx], n = 0;
    if (sHold) {
        for (int k = 0; k < sHoldGearN; k++) {
            int slot = sHoldGear[k];
            const ItemData *it = &gItems[gPlayer.equip[slot]];
            if (it->bonusSkill == id)
                n += it->bonusLevels;
            n += Enh_SkillLevels(&gPlayer.equipEnh[slot], id);
        }
        return n > 30 ? 30 : (u8)n;
    }
    for (int slot = 0; slot < SLOT_COUNT; slot++) {
        u16 e = gPlayer.equip[slot];
        if (e != ITEM_NONE && gItems[e].bonusSkill == id)
            n += gItems[e].bonusLevels;
        const u8 *bs = gPlayer.equipEnh[slot].bs;                // (most pieces have none; no call for those)
        if (e != ITEM_NONE && ((bs[0] | bs[1] | bs[2] | bs[3]) & ENH_SKILL_MARK))
            n += Enh_SkillLevels(&gPlayer.equipEnh[slot], id);   // crafted "+1 <skill>"
    }
    return n > 30 ? 30 : (u8)n;
}

// gear's "+N <skill>" on a skill
// of another subclass of your class (one you can't learn) grants it at level N (pieces stack, past its max too)
// a hidden branch's skill (Moander's
// corruption, Lathander's light) is granted once Act 1 is over (act1_done, The King's Answer) and that god's first
// blessing is learned
#define GRANT_GOD_TIER 1
static bool GodTierFor(u8 specKind)
{
    if (!Quest_Flag(QFLAG_ACT1_DONE))
        return false;
    const char *god = specKind == 1 ? "Moander" : "Lathander";
    for (u8 g = 0; g < GOD_COUNT; g++)
        if (!strcmp(gGods[g].name, god))
            return Favor_Tier(g) >= GRANT_GOD_TIER;
    return false;
}

bool Skill_Granted(u8 idx)
{
    const SkillData *s = Skill_Def(idx);
    if (!s || s->spec == 0xFF || s->spec == Talent_SpecIdx() || gPlayer.skillLv[idx] || !Skill_GearBonus(idx))
        return false;
    return !gSpecs[s->spec].kind || GodTierFor(gSpecs[s->spec].kind);
}

static u8 EffLvNow(u8 idx);
u8 Skill_EffLv(u8 idx)
{
    if (!sHold || idx >= MAX_CLASS_SKILLS)
        return EffLvNow(idx);
    if (!(sHoldHave >> idx & 1)) {
        sHoldLv[idx] = EffLvNow(idx);
        sHoldHave |= 1ull << idx;
    }
    return sHoldLv[idx];
}

static u8 EffLvNow(u8 idx)
{
    u8 raw = idx < Skill_Count() ? gPlayer.skillLv[idx] : 0;
    if (raw)
        return (u8)(raw + Skill_GearBonus(idx));
    if (Skill_Granted(idx))                     // ("if people can do it then apply that onto the
        return Skill_GearBonus(idx);            // skill, even if its beyond the max level") past max too (GearBonus caps 30)
    return 0;
}

#define RAWLV(i) gPlayer.skillLv[i]
#define LV(i) Skill_EffLv(i)
#define VAL(sk, field, lv) Skill_At(sk, &(sk)->field, lv)

// a Beginner gets
// SKILL_SP_BEGINNER a level: its skills are spread thin over Lv 1-12, and a class change resets them all anyway
// (Skill_ResetForClass), so the new class starts at SKILL_SP_PER_LEVEL x level like everyone else
// a class starts at 1 SP at Lv 10 instead of 10; the 9 behind come back as one extra every 5 levels, so
// from Lv 55 the total is the level again (tools/make_test_save.py, balance_sim.py: class_sp)
u16 Skill_SpTotal(void)
{
    if (gPlayer.classId == CLASS_BEGINNER)
        return (u16)(SKILL_SP_BEGINNER * gPlayer.level);
    int L = gPlayer.level, lag = L < 10 ? 9 : 9 - (L - 10) / 5;
    int t = L - (lag > 0 ? lag : 0);
    return (u16)(t < 1 ? 1 : t) * SKILL_SP_PER_LEVEL;
}

u16 Skill_SpSpent(void)
{
    u16 n = 0;
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->spec == 0xFF)
            n += RAWLV(i);
    return n;
}

u32 Skill_RespecCost(void) { return Skill_SpSpent() ? Talent_RespecFull() * 60 / 100 : 0; }   // (R6: talent.c)

// Every SP back: the class's own skills to 0 (their buffs end); the subclass's skills are talent points
// (Talent_Reset). Hot-bar slots stay: they work again once relearned.
bool Skill_RespecSp(void)
{
    u32 cost = Skill_RespecCost();
    if (!cost)
        return false;
    if (cost > gPlayer.meso) {
        Ui_Toast("Not enough meso to reset skills", TC_RED);
        return false;
    }
    gPlayer.meso -= cost;
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->spec == 0xFF) {
            gPlayer.skillLv[i] = 0;
            gPlayer.buffTicks[i] = 0;
        }
    Player_RecalcStats();
    Save_RequestSoon();
    Ui_Toast("Skill points back", TC_GOLD);
    return true;
}

u16 Skill_SpFree(void)
{
    u16 spent = 0;
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->spec == 0xFF)             // (a subclass's skills take talent points)
            spent += RAWLV(i);
    u16 total = Skill_SpTotal();
    return spent >= total ? 0 : total - spent;
}

static bool IsActive(const SkillData *s) { return s->kind != SK_PASSIVE; }

void Skill_AutoBind(u8 idx)
{
    const SkillData *s = Skill_Def(idx);
    if (!s || !IsActive(s))
        return;
    for (int k = 0; k < HOTKEY_COUNT; k++)
        if (gPlayer.hotkey[k] == idx)
            return;                                 // already bound
    for (int k = 1; k < HOTKEY_COUNT; k++)          // Y, X, then R+A R+Y R+X (A keeps the basic attack)
        if (gPlayer.hotkey[k] == HOTKEY_EMPTY) {
            gPlayer.hotkey[k] = idx;
            return;
        }
}

// the Beginner's rows: Lv 1-12 three levels apart (it plays Lv 1-12, where a row a decade would leave it
// one row), then the Borrowed Techniques at 20 / 35 / 50 (borrow.h) and Golden Hour at 70
u16 Skill_TierLevel(u8 row)
{
    static const u8 kBeginnerRowLv[BEGINNER_ROWS] = { 1, 3, 6, 9, 12, 20, 35, 50, 70 };
    if (gPlayer.classId == CLASS_BEGINNER && row < BEGINNER_ROWS)
        return kBeginnerRowLv[row];
    return row ? row * 10 : 1;
}

bool Skill_BuffTimer(u8 idx, u32 *left, u32 *total)
{
    const SkillData *s = Skill_Def(idx);
    if (!s || s->kind != SK_BUFF || !gPlayer.buffTicks[idx] || !LV(idx))
        return false;
    *left = gPlayer.buffTicks[idx];
    *total = (u32)VAL(s, durationDs, LV(idx)) * TICKS_PER_DS;
    if (*total < *left)
        *total = *left;
    return true;
}

// Class skill index of a SkillId, 0xFF if the class doesn't have it.
u8 Skill_IndexOf(u16 skillId)
{
    for (u8 i = 0; i < Skill_Count(); i++)
        if (gClasses[gPlayer.classId].skills[i] == skillId)
            return i;
    return 0xFF;
}

// Why idx can't be learned yet (tier level or prerequisite), NULL if it can.
const char *Skill_Locked(u8 idx, char *buf, size_t n)
{
    const SkillData *s = Skill_Def(idx);
    if (!s)
        return "";
    if (s->spec != 0xFF && Talent_SpecIdx() != s->spec) {   // a subclass's own skill
        snprintf(buf, n, "Needs the %s subclass", gSpecs[s->spec].name);
        return buf;
    }
    u16 need = s->reqLevel ? s->reqLevel : Skill_TierLevel(s->treeRow);   // req_level: Hard Shell at 25
    if (gPlayer.level < need) {
        snprintf(buf, n, "Needs Lv %u", need);
        return buf;
    }
    if (s->reqSkill != 0xFFFF) {
        u8 r = Skill_IndexOf(s->reqSkill);
        if (r != 0xFF && RAWLV(r) < s->reqLv) {     // (learned levels: gear bonuses don't open skills)
            snprintf(buf, n, "Needs %s %u", gSkills[s->reqSkill].name, s->reqLv);
            return buf;
        }
    }
    return NULL;
}

void Skill_RefundIfOverspent(void)
{
    u16 spent = 0;
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->spec == 0xFF)
            spent += RAWLV(i);
    // bound by the old 1 a level: a hero saved before the slow start keeps its skills (no new SP until
    // Skill_SpTotal catches up)
    if (spent <= (gPlayer.classId == CLASS_BEGINNER ? Skill_SpTotal() : (u16)(SKILL_SP_PER_LEVEL * gPlayer.level)))
        return;
    for (u8 i = 0; i < Skill_Count(); i++)          // (hot-bar slots stay: they work again once relearned)
        if (Skill_Def(i)->spec == 0xFF)
            gPlayer.skillLv[i] = 0;
    sRefunded = true;
}

static int UltimateIndex(void)
{
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->kind == SK_ATTACK && Skill_Def(i)->shape == SHAPE_MAP)
            return i;
    return -1;
}

u16 Skill_UltimateCdSeconds(void)
{
    int u = UltimateIndex();
    return u >= 0 ? (u16)((gPlayer.skillCd[u] + 59) / 60) : 0;
}

void Skill_SetUltimateCdSeconds(u16 s)
{
    int u = UltimateIndex();
    if (u >= 0)
        gPlayer.skillCd[u] = (u16)(s > 1000 ? 60000 : s * 60);
}

bool Skill_LevelUp(u8 idx)
{
    const SkillData *s = Skill_Def(idx);
    char why[32];
    if (!s || RAWLV(idx) >= s->maxLevel || Skill_Locked(idx, why, sizeof why))
        return false;
    if (s->spec != 0xFF ? !Talent_Left() : !Skill_SpFree())     // a subclass's skill: a talent point a level
        return false;
    RAWLV(idx)++;
    if (RAWLV(idx) == 1)
        Skill_AutoBind(idx);
    Player_RecalcStats();
    return true;
}

bool Skill_Unlocked(u8 unlock)
{
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->unlock == unlock && LV(i))
            return true;
    return false;
}

// Life levels earned past the first in every life skill, and the most there are (Handyman)
u16 Skill_LifeTotal(void)
{
    u16 n = 0;
    for (int s = 0; s < LIFE_COUNT; s++)
        if (s != LIFE_TRAINING)             // Animal Training isn't a trade: Handyman reads the eleven
            n += gLife.level[s] > 1 ? gLife.level[s] - 1 : 0;
    return n;
}

// A life-scaled stat (skills.json life_stats): lo with no life levels .. hi with every life skill maxed
s32 Skill_LifeVal(const SkillMod *m)
{
    s32 max = (LIFE_COUNT - 1) * (LIFE_MAX_LEVEL - 1);   // (Animal Training aside)
    return m->lo + (s32)(m->hi - m->lo) * Skill_LifeTotal() / max;
}

bool Skill_BuffRunning(void)            // a buff skill, a dish or a tonic is on (Buff Time's damage, player.c)
{
    for (int i = 0; i < LIFE_BUFFS; i++)
        if (gLifeBuff[i].ticks)
            return true;
    for (u8 i = 0; i < Skill_Count(); i++)
        if (gPlayer.buffTicks[i] && Skill_Def(i)->kind == SK_BUFF && LV(i))
            return true;
    return false;
}

void Skill_AddMods(StatBlock *st)
{
    Lv_Hold();                                      // (perf) at each buff's start and end
    gNecroPierce = 0;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        if (!(s->kind == SK_PASSIVE || (s->kind == SK_BUFF && gPlayer.buffTicks[i])) || !LV(i))
            continue;
        if (s->kind == SK_PASSIVE && s->weaponMask && !(s->weaponMask & BIT(Player_WeaponType())))
            continue;                               // a weapon mastery: only with its weapons
        if (s->kind == SK_PASSIVE && (s->killBuffS || s->dodgeBuffS) && !gPlayer.buffTicks[i])
            continue;                               // (an on-kill / on-dodge passive: only while it runs)
        if (s->kind == SK_PASSIVE && (s->flags & SKF_SHIELD) && gPlayer.equip[SLOT_SHIELD] == ITEM_NONE)
            continue;                               // (Shield Mastery)
        if (s->resistIgnore.hi)
            gNecroPierce = (u8)VAL(s, resistIgnore, LV(i));
        for (u8 m = 0; m < s->modCount; m++)
            st->v[s->mods[m].stat] += s->mods[m].life ? Skill_LifeVal(&s->mods[m])
                                    : Skill_Val(&(LvScale){ s->mods[m].lo, s->mods[m].hi }, LV(i), s->maxLevel);
    }
    Lv_Free();
    Evolve_AddMods(st);                             // the Mob class's evolution stage
}

void Skill_ResetForClass(void)
{
    Player *p = &gPlayer;
    Talent_ResetForClass();                         // a new class: no spec
    Pw_Clear();
    Borrow_Reset();                                 // the Beginner's borrowed techniques go with it
    memset(p->skillLv, 0, sizeof p->skillLv);
    memset(p->skillCd, 0, sizeof p->skillCd);
    memset(p->buffTicks, 0, sizeof p->buffTicks);
    memset(sStatusLeft, 0, sizeof sStatusLeft);
    sCombo = 0;
    p->autoOff = 0;
    p->stance = 0;
    p->shieldHp = 0;
    p->hotkey[0] = HOTKEY_BASIC;
    for (int k = 1; k < HOTKEY_COUNT; k++)
        p->hotkey[k] = HOTKEY_EMPTY;
    for (int n = 0; n < HOTBAR_PRESETS; n++)        // every preset: the new class's skills are other skills
        memcpy(p->barKey[n], p->hotkey, sizeof p->hotkey);
    Skill_OnMapChange();                            // drop summons/projectiles
}

static void PickForget(void);

void Skill_SetChanged(void)
{
    Player *p = &gPlayer;
    PickForget();                                   // auto-hunt chooses afresh
    for (u8 i = 0; i < Skill_Count(); i++) {
        if (Skill_EffLv(i))
            continue;
        if (p->buffTicks[i] && Skill_Def(i)->shieldPct.lo)
            p->shieldHp = 0;
        p->buffTicks[i] = 0;
        sStatusLeft[i] = 0;
        if (p->stance == i + 1)
            p->stance = 0;
    }
    for (int i = 0; i < MAX_SUMMONS; i++)
        if (sSummons[i].active && !Skill_EffLv(sSummons[i].skill))
            sSummons[i].active = false;
}

// The shape the hero's subclass brings (Feral's jaguar, Plaguebringer's ghoul): it replaces the class's
// own shape-shift (the Druid's boar), and the subclass's form-only skills want it. MOB_NONE: none.
static MobId SpecForm(void)
{
    u8 sp = Talent_SpecIdx();
    if (sp == 0xFF)
        return MOB_NONE;
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->spec == sp && Skill_Def(i)->form != MOB_NONE && Skill_Def(i)->kind == SK_BUFF)
            return Skill_Def(i)->form;
    return MOB_NONE;
}

// a form skill this hero can use: its own subclass's, or the class's when the subclass brings none
static bool FormUsable(const SkillData *s)
{
    if (s->form == MOB_NONE)
        return false;
    if (s->kind == SK_SUMMON)                       // a beast summon's species (its subclass's)
        return s->spec == 0xFF || s->spec == Talent_SpecIdx();
    if (s->spec != 0xFF)
        return s->spec == Talent_SpecIdx();
    if (Talent_SpecRules() & SPEC_NO_SHIFT)         // the casters stay themselves (no boar)
        return false;
    return SpecForm() == MOB_NONE;
}

// polymorphed by a boss: over every other look. Its harm is the Seal and the Slow that come with it
static MobId sPoly = MOB_NONE;
static u16 sPolyT;

bool Skill_IsSheep(void) { return sPoly != MOB_NONE && Skill_FormSpecies() == sPoly && sPoly != MOB_NONE; }

bool Skill_Polymorph(MobId as, u16 ticks)
{
    sPoly = ticks && as < MOB_SPECIES_COUNT && Gfx_AddMob(as) ? as : MOB_NONE;     // (no monster of this map: its art comes in now)
    sPolyT = ticks;
    return sPoly != MOB_NONE;
}

MobId Skill_FormSpecies(void)
{
    if (Player_IsPerson())                          // a scene shows the person
        return MOB_NONE;
    if (sPoly != MOB_NONE) {
        if (sPolyT && gPlayer.hp > 0 && Gfx_Mob(sPoly))
            return sPoly;
        sPoly = MOB_NONE;
    }
    MobId co = Festival_Costume();                  // a festival costume, over any form
    if (co != MOB_NONE && Gfx_Mob(co))
        return co;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        if (s->form != MOB_NONE && s->kind == SK_BUFF && gPlayer.buffTicks[i])
            return s->form;
    }
    MobId ev = Evolve_Form();                       // the Mob class: its evolution stage (evolve.c), once loaded
    return ev != MOB_NONE && Gfx_Mob(ev) ? ev : gClasses[gPlayer.classId].form;
}

// The forms this hero can take (its class form / evolution stage, its buff forms): the only player
// forms kept loaded on every map (gfx.c; they were every class's, a sprite slot each).
u8 Skill_FormsWanted(MobId *out, u8 max)
{
    u8 n = 0;
    MobId ev = Evolve_Form(), cf = gClasses[gPlayer.classId].form;
    if (cf != MOB_NONE && n < max)
        out[n++] = cf;                              // the class form (the equip page's portrait falls back to it)
    if (ev != MOB_NONE && ev != cf && n < max)
        out[n++] = ev;                              // + the Mob's evolution stage
    for (u8 i = 0; i < Skill_Count() && n < max; i++)       // + a beast summon worn gear grants
        if ((FormUsable(Skill_Def(i)) || (Skill_Def(i)->kind == SK_SUMMON && Skill_Def(i)->form != MOB_NONE &&
                                          Skill_Granted(i))) && Skill_Def(i)->form != cf && !Skill_Def(i)->construct)
            out[n++] = Skill_Def(i)->form;
    return n;
}

bool Skill_SummonUses(MobId s)
{
    for (int i = 0; i < MAX_SUMMONS; i++)
        if (sSummons[i].active && sSummons[i].species == s)
            return true;
    return false;
}

bool Skill_RaisesDead(void)
{
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->kind == SK_SUMMON && Skill_Def(i)->summon == SUMMON_UNDEAD)
            return true;
    return false;
}

bool Skill_IsFormSpecies(MobId s)
{
    MobId f[4];
    u8 n = Skill_FormsWanted(f, 4);
    for (u8 i = 0; i < n; i++)
        if (f[i] == s)
            return true;
    return false;
}

u8 Skill_ChargePx(u8 idx)
{
    const SkillData *s = Skill_Def(idx);
    return (s && LV(idx)) ? (u8)VAL(s, chargePx, LV(idx)) : 0;
}

// ------------------------------------------------------------------ cast checks

// (the Tinkerer's scrap should cost about what the Samurai's Kunai and the Hunter's Arrows do) an
// ammo item is worth items.json use.shots shots; a skill's ammo_cost is in shots. The plate being used up is kept
// here (lost on a reload or a switch to the other ammo: at most a plate).
static u16 sAmmoOpen = ITEM_NONE;
static u8 sAmmoLeft;

static u32 AmmoShots(u16 it) { return it < ITEM_COUNT && gItems[it].use->ammoShots ? gItems[it].use->ammoShots : 1; }

static u32 AmmoCharges(u16 it)
{
    return (u32)Inv_Count(it) * AmmoShots(it) + (it == sAmmoOpen ? sAmmoLeft : 0);
}

static void AmmoBurn(u16 it, u32 cost)
{
    if (it != sAmmoOpen) {
        sAmmoOpen = it;
        sAmmoLeft = 0;
    }
    while (cost) {
        if (!sAmmoLeft) {
            Inv_Take(it, 1);
            sAmmoLeft = (u8)AmmoShots(it);
        }
        u32 t = cost < sAmmoLeft ? cost : sAmmoLeft;
        sAmmoLeft -= (u8)t;
        cost -= t;
    }
}

static int AmmoItem(const SkillData *s)
{
    for (u8 a = 0; a < s->ammoCount; a++)
        if (AmmoCharges(s->ammo[a]) >= s->ammoCost)
            return s->ammo[a];
    return -1;
}

// the kind a cast just burned: its ATT goes into the throw, and it is what flies
static u16 sShot = ITEM_NONE;

static u8 ShotSprite(u8 own)
{
    return own != FX_KUNAI ? own : sShot == ITEM_TOBI ? FX_STAR_TOBI : sShot == ITEM_STEELY ? FX_STAR_STEELY
                                 : sShot == ITEM_ILBI ? FX_STAR_ILBI : own;
}

static s32 MpCost(const SkillData *s, u8 lv)
{
    if (Talent_SpecRules() & SPEC_LIFE_COSTS)       // the Hollowed Husk pays in HP (HpCost)
        return 0;
    return gClasses[gPlayer.classId].usesMp ? Pw_Less(PWX_MP_COST, VAL(s, mp, lv)) : 0;
}

// a life-cost subclass (Hollowed Husk): the MP price, paid in HP at LIFE_COST_X times
static s32 HpCost(const SkillData *s, u8 lv)
{
    if (!(Talent_SpecRules() & SPEC_LIFE_COSTS))
        return 0;
    s32 cut = gPlayer.stats.v[STAT_HP_COST_CUT];   // gear: HP Cost Cut, at most 60 %
    cut = cut < 0 ? 0 : cut > 60 ? 60 : cut;
    return Pw_Less(PWX_MP_COST, VAL(s, mp, lv) * SKILL_LIFE_COST_X * (100 - cut) / 100);
}

// (subclass gear stats) a cooldown after Cooldown Cut (at most 40 %), a buff's time after Buff Time
static u16 CdTicks(const SkillData *s, u8 lv)
{
    s32 cut = gPlayer.stats.v[STAT_COOLDOWN_CUT];
    cut = cut < 0 ? 0 : cut > 40 ? 40 : cut;
    return (u16)(VAL(s, cooldownDs, lv) * TICKS_PER_DS * (100 - cut) / 100);
}

// a skill on its cooldown: ticks left, the full cooldown (hud.c's key icons)
bool Skill_CdTimer(u8 idx, u32 *left, u32 *total)
{
    const SkillData *s = Skill_Def(idx);
    if (!s || !gPlayer.skillCd[idx])
        return false;
    *left = gPlayer.skillCd[idx];
    *total = CdTicks(s, LV(idx));
    if (*total < *left)
        *total = *left;
    return true;
}

// a burst buff (its own time shorter than its cooldown) keeps a gap: Buff Time stretches it to at most
// BURST_WINDOW_PCT % of the cooldown after Cooldown Cut, never below its own time. Always-on buffs are untouched.
#define BURST_WINDOW_PCT 85
static u16 BuffTicks(const SkillData *s, u8 lv)
{
    s32 base = VAL(s, durationDs, lv) * TICKS_PER_DS;
    s32 t = base * (100 + gPlayer.stats.v[STAT_BUFF_DUR]) / 100;
    s32 cd = CdTicks(s, lv);
    if (cd > base) {
        s32 win = cd * BURST_WINDOW_PCT / 100;
        if (t > win)
            t = win > base ? win : base;
    }
    return (u16)(t > 65000 ? 65000 : t);
}

static int FindTown(void)
{
    return World_NearestTown((u32)(gLevel.info - gLevels));    // nearest visited town on the world map
}

CastResult Skill_Check(u8 idx)
{
    if (idx == HOTKEY_BASIC)
        return CAST_OK;
    const SkillData *s = Skill_Def(idx);
    if (!s)
        return CAST_EMPTY;
    if (!LV(idx) || (s->spec != 0xFF && s->spec != Talent_SpecIdx() && !Skill_Granted(idx)))
        return CAST_NOT_LEARNED;                    // (another subclass's: not yours, unless gear grants it)
    if (!IsActive(s))
        return CAST_PASSIVE;
    if (Ailment_Has(AIL_SEAL) && s->kind != SK_HEARTH)
        return CAST_SEALED;                                  // sealed: basic attacks only
    if (gPlayer.skillCd[idx])
        return CAST_COOLDOWN;
    if (gPlayer.mp < MpCost(s, LV(idx)))
        return CAST_NO_MP;
    if (HpCost(s, LV(idx)) && gPlayer.hp <= HpCost(s, LV(idx)))
        return CAST_NO_HP;                                   // (it never kills you)
    if ((s->flags & SKF_FORMONLY) && (Skill_FormSpecies() == MOB_NONE ||
                                      (SpecForm() != MOB_NONE && Skill_FormSpecies() != SpecForm())))
        return CAST_NO_FORM;
    if (s->form != MOB_NONE && s->kind == SK_BUFF && !FormUsable(s))
        return CAST_FORM_TAKEN;
    if ((s->flags & SKF_SHIELD) && gPlayer.equip[SLOT_SHIELD] == ITEM_NONE)
        return CAST_NO_SHIELD;
    if (s->ammoCount && AmmoItem(s) < 0)
        return CAST_NO_AMMO;
    if (s->kind == SK_HEARTH && gLevel.info->town)
        return CAST_IN_TOWN;
    if (s->kind == SK_HEARTH && FindTown() < 0)
        return CAST_NO_TOWN;
    return CAST_OK;
}

bool Skill_HotkeyReady(int k)
{
    u8 h = gPlayer.hotkey[k];
    return h != HOTKEY_EMPTY && Skill_Check(h) == CAST_OK;
}

static void PickForget(void);
static u64 sTestCast;

void Skill_Begin(u8 idx)
{
    PickForget();                                   // a cast: auto-hunt chooses afresh (Skill_AutoPick)
    if (idx < MAX_CLASS_SKILLS)
        sTestCast |= 1ull << idx;
    const SkillData *s = Skill_Def(idx);
    if (!s)
        return;
    u8 lv = LV(idx);
    gPlayer.mp -= MpCost(s, lv);
    gPlayer.hp -= HpCost(s, lv);
    Quest_OnSkill(Skill_IdAt(idx));     // practice goals (the Academy's trial)
    int ammo = AmmoItem(s);
    sShot = s->ammoCount && ammo >= 0 ? (u16)ammo : ITEM_NONE;
    if (sShot != ITEM_NONE)
        AmmoBurn(sShot, s->ammoCost);
    gPlayer.skillCd[idx] = CdTicks(s, lv);
    if (s->areaFx && !s->chomp && s->effect != FX_BITE)
        AreaFx_Ready(s->areaFx - 1);
}

// ------------------------------------------------------------------ attacks

static u8 sRunePct;                     // set while Skill_Execute runs a rune-powered cast

// "enhanced" late versions of strong early skills: what the learned passives that empower `s` add
typedef struct { s32 dmg, steal, targets; } Empower;

static Empower EmpowerOf(const SkillData *s)
{
    Empower e = { 0, 0, 0 };
    u16 me = Skill_IdOf(s);                         // (a borrowed technique: its own skill, borrow.c)
    for (u8 k = 0, n = sHold ? sHoldEmpN : Skill_Count(); k < n; k++) {
        u8 i = sHold ? sHoldEmp[k] : k;
        const SkillData *p = Skill_Def(i);
        u8 lv;
        if (p->empowers != me || !(lv = LV(i)))
            continue;
        e.dmg += VAL(p, empowerDmg, lv);
        e.steal += VAL(p, empowerSteal, lv);
        e.targets += p->empowerTargets;
    }
    return e;
}

static s32 TargetsOf(const SkillData *s, u8 lv) { return VAL(s, targets, lv) + EmpowerOf(s).targets; }

// (tools/filler_skills_2026_12_20.py) the Avoid and Crit builds' payoffs: eva_pct adds that % of the hero's
// AVOID to the skill's damage %, crit_pct that % of the crit rate (0-100)
static s32 StatBonusPct(const SkillData *s)
{
    s32 b = 0;
    if (s->evaPct) {
        s32 eva = gPlayer.stats.v[STAT_EVA];
        b += (eva > 0 ? eva : 0) * s->evaPct / 100;
    }
    if (s->critPct)
        b += clamp_s32(gPlayer.stats.v[STAT_CRIT_RATE], 0, 100) * s->critPct / 100;
    return b;
}

u8 Skill_Element(const SkillData *s) { return s->elemSpec != 0xFF && s->elemSpec == Talent_SpecIdx() ? s->elemTo : s->element; }

static AttackSpec SpecFor(const SkillData *s, u8 lv)
{
    AttackSpec a = (AttackSpec){
        .skillPct = (s16)VAL(s, damagePct, lv), .action = s->action, .magic = s->magic, .hits = s->hits,
        .critBonus = (s8)VAL(s, critBonus, lv), .status = s->status, .statusChance = (u8)VAL(s, statusChance, lv),
        .statusTicks = (u16)(VAL(s, statusDs, lv) * TICKS_PER_DS), .statusPower = (s16)VAL(s, statusPower, lv),
        .lifestealPct = (u8)VAL(s, lifesteal, lv), .hitFx = s->effect,
    };
    Empower emp = EmpowerOf(s);                     // + an enhanced passive's damage and lifesteal
    a.skillPct = (s16)(a.skillPct * (100 + sRunePct + Evolve_SkillPct(Skill_IdOf(s)) + emp.dmg) / 100);   // + evolution
    a.lifestealPct = (u8)(a.lifestealPct + emp.steal);
    if (s->finisherPct && sCombo)                   // a finisher: + per combo point (spent in DoAttack)
        a.skillPct = (s16)(a.skillPct * (100 + sCombo * s->finisherPct) / 100);
    a.bossCapPct = (u8)VAL(s, bossCapPct, lv);
    a.element = Skill_Element(s);                   // (elements)
    if (a.element == ELEM_COLD && a.status == STATUS_SLOW)
        a.status = STATUS_CHILL;                    // (the Spirit Medium's Grave Chill)
    a.exploit = s->exploit;
    a.exploitPct = s->exploitPct;
    a.consume = (s->flags & SKF_CONSUME) != 0;
    a.groundOnly = s->chargePx.hi > 0;              // charges: along the ground
    if (s->armorPct)                                // armour turned into the blow
        a.skillPct = (s16)(a.skillPct + gPlayer.stats.v[STAT_WDEF] * s->armorPct / 100);
    s32 st = StatBonusPct(s);                       // AVOID / crit rate turned into the blow
    st = (a.skillPct + st) * (100 + gGearSkillPct) / 100;       // gear: Cooldown Cut
    a.skillPct = (s16)(st > 0x7FFF ? 0x7FFF : st);
    return a;
}

static void Heal(s32 amount)
{
    amount = Heat_Heal(amount);                         // heat.h: Grievous
    if (amount <= 0 || gPlayer.hp >= Player_MaxHp())
        return;
    gPlayer.hp = gPlayer.hp + amount > Player_MaxHp() ? Player_MaxHp() : gPlayer.hp + amount;
    DmgNum_Spawn(FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 30, amount, DMG_HEAL);
}

// (after the Mob's Bite chomp: "Make sure those also have animations") the rest of the
// bite family: each blow waits for its jaws (fx.c Fx_ChompKind) and lands on their snap, one queue entry a blow.
//   Frenzy          a nip on each foe in turn, one line each, every 3 frames, round after round (16 at most)
//   Sneak Bite      dark jaws on each foe's far side, held wide and shut in one frame, every line on the snap
//   Stolen Fang     the Bite's jaws on each foe, flashes at the corners, the tooth flies back to the hero
//   Ferocious Bite  the big green jaws on each foe, every 6 frames, flashes and a heavy shake
//   Beast Cleave    quick jaws down the pack, nearest first, every 3 frames
//   Fanged Rupture  quick jaws on each foe the burst catches, every 2 frames, a spray of blood on each snap
//   the pets', the dog's: a nip (Skill_PetBite)
// A cast's lifesteal / combo (AfterAttack) wait for its last snap, on everything it dealt; a finisher spends the combo
// on the cast. The queue stops with the world in a hitstop (Skill_Update), like the jaws.
#define BITEQ_MAX 24
#define BITE_CASTS 2
enum { BA_FLASH = 1, BA_SHAKE = 2, BA_HEAVY = 4, BA_FANG = 8, BA_BLEED = 16 };
typedef struct {
    bool on;
    s8 mob, dir, grp;               // grp: its cast in sBiteCast (-1: a pet's, the dog's, a burst's)
    s8 src;                         // Mob_SetHitSource: the summon slot whose blow it is (-1: the hero's)
    u8 left, kind, after;           // running frames to the snap; ChompKind; BA_*
    u16 species;
    AttackSpec a;
} BiteQ;
typedef struct {
    const SkillData *s;
    AttackSpec a;
    s32 dealt;
    u8 left;                        // snaps still to land
} BiteCast;
static BiteQ sBiteQ[BITEQ_MAX];
static BiteCast sBiteCast[BITE_CASTS];
static void AfterAttack(const SkillData *s, const AttackSpec *a, s32 dealt);

static void BiteLand(BiteQ *q)
{
    q->on = false;
    s32 dealt = 0;
    if ((u32)q->mob < gMobCount && gMobs[q->mob].state < MS_DIE && gMobs[q->mob].species == q->species) {
        Mob *m = &gMobs[q->mob];
        s32 cx = FX_INT(m->body.x), cy = Body_DrawFeet(&m->body) - m->body.h / 2;
        Mob_SetHitSource(q->src);
        dealt = Mobs_ApplyHit(q->mob, &q->a, q->dir);
        Mob_SetHitSource(-1);
        if (Mobs_LastHitLanded()) {
            bool crit = Mobs_LastHitCrit();
            s32 corner = q->kind == CHOMP_FERAL ? 33 : 17;
            if (q->after & BA_FLASH) {              // where the jaws' corners meet
                Fx_Spawn(FX_HIT, cx - corner, cy, false);
                Fx_Spawn(FX_HIT, cx + corner, cy, true);
            }
            if (q->after & BA_HEAVY)
                Feel_Shake(crit ? 5 : 4, 14);
            else if (q->after & BA_SHAKE)
                Feel_Shake(crit ? 3 : 2, 8);
            if (q->after & BA_FANG)
                Fx_FangFly(cx, cy);
            if (q->after & BA_BLEED)
                Fx_Spawn(FX_BLEED, cx, cy + 2, q->dir < 0);
        }
    }
    if (q->grp >= 0) {
        BiteCast *c = &sBiteCast[q->grp];
        c->dealt += dealt;
        if (c->left && --c->left == 0 && c->s)
            AfterAttack(c->s, &c->a, c->dealt);
    }
}

static void BiteQueueSrc(int mob, const AttackSpec *a, s8 dir, u8 kind, u8 delay, u8 after, s8 grp, s8 dx, s8 src)
{
    BiteQ *q = NULL;
    for (int i = 0; i < BITEQ_MAX && !q; i++)
        if (!sBiteQ[i].on)
            q = &sBiteQ[i];
    if (!q) {                                       // full: the soonest lands now
        q = &sBiteQ[0];
        for (int i = 1; i < BITEQ_MAX; i++)
            if (sBiteQ[i].left < q->left)
                q = &sBiteQ[i];
        BiteLand(q);
    }
    *q = (BiteQ){ .on = true, .mob = (s8)mob, .dir = dir, .grp = grp, .src = src, .kind = kind, .after = after,
                  .left = (u8)(delay + Fx_ChompSnap(kind) + 1), .species = (u16)gMobs[mob].species, .a = *a };
    Fx_ChompKind(mob, 0, 0, delay, kind, dx);       // (+1 above: Fx_Update steps the jaws after this frame)
}

static void BiteQueue(int mob, const AttackSpec *a, s8 dir, u8 kind, u8 delay, u8 after, s8 grp, s8 dx)
{
    BiteQueueSrc(mob, a, dir, kind, delay, after, grp, dx, -1);
}

// the dogs and the wolf (Stray Mutt, Guard Dog, Loyal Wolf) nip: their blow waits for the jaws
static bool SummonNip(int slot, int t, const AttackSpec *atk, s8 dir)
{
    const Summon *m = &sSummons[slot];
    if (m->species != MOB_STRAY_DOG && m->species != MOB_WOLF)
        return false;
    AttackSpec a = *atk;
    a.hitFx = FX_NONE;
    BiteQueueSrc(t, &a, dir, CHOMP_SMALL, 0, 0, -1, 0, (s8)slot);
    return true;
}

static void BiteFlushCast(int g)                    // a cast's blows still waiting land at once
{
    for (int i = 0; i < BITEQ_MAX; i++)
        if (sBiteQ[i].on && sBiteQ[i].grp == g)
            BiteLand(&sBiteQ[i]);
}

static s8 BiteCastNew(const SkillData *s, const AttackSpec *a, int snaps)
{
    int g = !sBiteCast[0].left ? 0 : !sBiteCast[1].left ? 1 : -1;
    if (g < 0) {                                    // both busy: the first one's blows land now
        BiteFlushCast(0);
        g = 0;
    }
    sBiteCast[g] = (BiteCast){ .s = s, .a = *a, .left = (u8)snaps };
    return (s8)g;
}

static void BiteUpdate(void)
{
    for (int i = 0; i < BITEQ_MAX; i++)
        if (sBiteQ[i].on && (!sBiteQ[i].left || --sBiteQ[i].left == 0))
            BiteLand(&sBiteQ[i]);
}

void Skill_PetBite(int mob, const AttackSpec *a, s8 dir)
{
    if (mob >= 0 && (u32)mob < gMobCount)
        BiteQueue(mob, a, dir, CHOMP_SMALL, 0, 0, -1, 0);
}

// a bite-family skill's cast (skills.json "chomp"): its foes from targets[0..n), the blows queued on their jaws
static void BiteCast_(const SkillData *s, AttackSpec a, s8 f, const s8 *tg, int n)
{
    a.hitFx = FX_NONE;                              // (the jaws are the hit)
    if (s->finisherPct)                             // the finisher spends the combo now (its damage has it)
        sCombo = 0;
    int lines = a.hits ? a.hits : 1;
    int snaps = s->chomp == SCH_FRENZY ? n * lines : n;
    if (!n) {
        AfterAttack(s, &a, 0);
        return;
    }
    s8 g = BiteCastNew(s, &a, snaps);
    if (s->chomp == SCH_FRENZY) {                   // one line a nip, round after round over the foes
        AttackSpec one = a;
        one.hits = 1;
        for (int h = 0; h < lines; h++)
            for (int i = 0; i < n; i++)
                BiteQueue(tg[i], &one, f, CHOMP_SMALL, (u8)((h * n + i) * 3), 0, g, 0);
        return;
    }
    for (int i = 0; i < n; i++) {
        switch (s->chomp) {
        case SCH_SNEAK:
            BiteQueue(tg[i], &a, f, CHOMP_SHADOW, (u8)(i * 4), BA_SHAKE, g, (s8)(f * 10));   // from its far side
            break;
        case SCH_FANG:
            BiteQueue(tg[i], &a, f, CHOMP_BITE, (u8)(i * 5), BA_FLASH | BA_FANG, g, 0);
            break;
        case SCH_FERAL:
            BiteQueue(tg[i], &a, f, CHOMP_FERAL, (u8)(i * 6), BA_FLASH | BA_HEAVY, g, 0);
            break;
        default:                                    // SCH_CLEAVE
            BiteQueue(tg[i], &a, f, CHOMP_QUICK, (u8)(i * 3), i ? 0 : BA_SHAKE, g, 0);
            break;
        }
    }
}

static Proj *SpawnProj(u8 sprite, s32 x, s32 y, s8 dir, u8 speed, s16 range, u8 targets, u8 explodePx,
                       const AttackSpec *atk)
{
    for (int i = 0; i < MAX_PROJ; i++) {
        Proj *pr = &sProj[i];
        if (pr->active)
            continue;
        bool lob = sprite == FX_BOMB;
        *pr = (Proj){ .active = true, .gravity = lob, .sprite = sprite, .targets = targets ? targets : 1,
                      .explodePx = explodePx, .dir = dir, .x = FX_FROM(x), .y = FX_FROM(y),
                      .vx = dir * (speed ? FX_FROM(speed) * 3 / 2 : FX(6)), .vy = lob ? FX(-3.3) : 0, .left = range,
                      .atk = *atk };
        return pr;
    }
    return NULL;
}

static void Explode(Proj *pr)
{
    s32 x = FX_INT(pr->x), y = FX_INT(pr->y), r = pr->explodePx;
    AttackSpec a = pr->atk;
    a.hitFx = FX_NONE;
    if (pr->chomp == SCH_RUPTURE) {                 // jaws on each foe it catches, then blood
        s8 tg[16];
        int n = Mobs_PickInBox(x - r, y - r, x + r, y + r, x, false, pr->targets < 16 ? pr->targets : 16, tg);
        if (!n)
            Fx_Spawn(FX_BLEED, x, y - 4, pr->dir < 0);
        for (int i = 0; i < n; i++)
            BiteQueue(tg[i], &a, pr->dir, CHOMP_QUICK, (u8)(i * 2), BA_BLEED | (i ? 0 : BA_SHAKE), -1, 0);
        pr->active = false;
        return;
    }
    Fx_Spawn(FX_BOOM, x, y - 4, false);
    Mobs_HitBox(x - r, y - r, x + r, y + r, x, &a, pr->dir, pr->targets, NULL);
    pr->active = false;
}

void Skill_BasicAttack(void)
{
    s32 x = FX_INT(gPlayer.body.x), y = FX_INT(gPlayer.body.y);
    s8 f = gPlayer.facing;
    const WeaponTypeData *w = &gWeaponTypes[Player_WeaponType()];
    AttackSpec basic = { .skillPct = 100, .action = 0xFF, .hits = 1, .hitFx = FX_HIT };
    if (Player_ProneAttacking()) {                  // prone stab (every weapon): low, short, a bit weaker
        basic.skillPct = 80;
        s32 reach = BASIC_MELEE_RANGE * 3 / 4;
        s32 l = f > 0 ? x : x - reach, r = f > 0 ? x + reach : x;
        Mobs_HitBox(l, y - 15, r, y + 3, x, &basic, f, 1, NULL);
        return;
    }
    if (w->action == ACTION_SHOOT) {                // bows/crossbows/claws fire, everything else swings
        u8 spr = Player_WeaponType() == WEAPON_CLAW ? FX_KUNAI : FX_ARROW;
        SpawnProj(spr, x + f * 6, y - PROJ_Y, f, 5, BASIC_SHOOT_RANGE, 1, 0, &basic);
        return;
    }
    s32 l = f > 0 ? x : x - BASIC_MELEE_RANGE, r = f > 0 ? x + BASIC_MELEE_RANGE : x;
    Mobs_HitBox(l, y - 33, r, y, x, &basic, f, 1, NULL);
}

// The map-wide ultimate hits every monster on the map, and each kill pays out on the spot (drops,
// quests, standing, the skill hooks): ~2.5 ms a kill, so a Valhalla's Cry that killed 4 made a 22-25 ms frame with
// the area effect's first frame (4.6 ms) in it, and a dozen kills ~45 ms. Now the cast frame has the effect, the
// flash and the boom, and the hits go in the hitstop frames after it, in the same monster order with the same
// attack: one kill a frame, or as many as spread the rest over a kill's freeze (ULT_FREEZE). In a hitstop frame the
// world doesn't run: nothing moves, spawns or rolls the Rng between the hits. A kill in a later frame asks for its
// hitstop as if made in the cast frame (Feel_HitstopAge), so the freeze ends when it did. Leaving the map drops
// what's left.
#define ULT_FREEZE 6                     // a kill's hitstop (mob.c Kill): the frames the hits spread over
static struct {
    bool on;
    AttackSpec a;
    s32 x;
    int next, shown;
    u8 effect, age;
    const LevelInfo *lv;
} sUlt;

static s32 UltChunk(int kills)
{
    s32 dealt = 0;
    while (sUlt.next < (int)gMobCount && kills > 0) {
        int m = sUlt.next++;
        if (!Mobs_Alive((u32)m))
            continue;
        s32 mx = FX_INT(gMobs[m].body.x), my = Body_DrawFeet(&gMobs[m].body) - gMobs[m].body.h / 2, sx, sy;
        bool alive = gMobs[m].state < MS_DIE;
        dealt += Mobs_ApplyHit(m, &sUlt.a, mx >= sUlt.x ? 1 : -1);
        if (alive && gMobs[m].state >= MS_DIE)
            kills--;
        if (sUlt.shown < 6 && Gfx_ToScreen(mx - 8, my - 8, 16, 16, &sx, &sy)) {   // the effect on the ones in view
            Fx_Spawn(sUlt.effect, mx, my, false);
            sUlt.shown++;
        }
    }
    return dealt;
}

void Skill_UltContinue(void)
{
    if (!sUlt.on)
        return;
    if (gLevel.info != sUlt.lv) {                   // a map change: its monsters are gone
        sUlt.on = false;
        return;
    }
    if (sUlt.age < 255)
        sUlt.age++;
    int left = 0;
    for (u32 m = (u32)sUlt.next; m < gMobCount; m++)
        left += Mobs_Alive(m);
    int frames = ULT_FREEZE + 1 - sUlt.age;         // this one and the rest of the freeze
    if (frames < 1)
        frames = 1;
    Feel_HitstopAge(sUlt.age);
    s32 dealt = UltChunk((left + frames - 1) / frames);
    Feel_HitstopAge(0);
    if (sUlt.a.lifestealPct && dealt > 0)
        Heal((s32)((s64)dealt * sUlt.a.lifestealPct / 100));
    // over once nobody is left alive further on. With only empty slots there the chunk above is 0, sUlt.next
    // never got to the end and the world stood still for good (King August called back, beaten by Ninja Storm).
    sUlt.on = false;
    for (u32 m = (u32)sUlt.next; m < gMobCount && !sUlt.on; m++)
        sUlt.on = Mobs_Alive((int)m);
    if (gTest.on && !sUlt.on)
        Log("test: ultimate over, %d empty slots behind, frame %u", (int)gMobCount - sUlt.next, sUlt.age);
    if (sUlt.on)
        Feel_Hitstop(1);
}

// the Bite: the
// jaws (fx.c Fx_Chomp) open over the nearest monster in reach, and the blow lands when they shut, FX_CHOMP_SNAP
// running frames later: the damage number, the hitstop, a white flash and a little shake all on the snap. A crit
// snaps a second time (for show). Both clocks stop in a hitstop, so they stay together.
typedef struct {
    const SkillData *s;
    AttackSpec a;
    s8 mob, dir;
    u16 species;
    u8 left;                                        // running frames to the snap (0: none waiting)
} BitePending;
static BitePending sBite;

static void AfterAttack(const SkillData *s, const AttackSpec *a, s32 dealt)
{
    if (a->lifestealPct && dealt > 0)
        Heal((s32)((s64)dealt * a->lifestealPct / 100));
    if (s->finisherPct && sCombo)                   // the finisher spends the combo
        sCombo = 0;
    else if (s->combo && dealt > 0) {               // a builder that landed
        sCombo = sCombo + s->combo > COMBO_MAX ? COMBO_MAX : (u8)(sCombo + s->combo);
        sComboTicks = COMBO_TICKS;
    }
}

static void BiteSnap(void)
{
    Mob *m = &gMobs[sBite.mob];
    if ((u32)sBite.mob >= gMobCount || m->state >= MS_DIE || m->species != sBite.species)
        return;                                     // it's gone (another blow, the map) before the jaws shut
    s32 cx = FX_INT(m->body.x), cy = Body_DrawFeet(&m->body) - m->body.h / 2;
    s32 dealt = Mobs_ApplyHit(sBite.mob, &sBite.a, sBite.dir);
    if (Mobs_LastHitLanded()) {
        Fx_Spawn(FX_HIT, cx - 17, cy, false);       // flashes where the jaws' corners meet
        Fx_Spawn(FX_HIT, cx + 17, cy, true);
        Feel_Shake(Mobs_LastHitCrit() ? 3 : 2, 8);
        if (Mobs_LastHitCrit()) {                   // a second snap, once the first lets go
            Fx_ChompLetGo(sBite.mob);
            Fx_Chomp(sBite.mob, cx, cy, 3);
        }
    }
    AfterAttack(sBite.s, &sBite.a, dealt);
}

static void DoAttack(const SkillData *s, u8 lv)
{
    if (s->bigFx)
        EnchFx_PlayKind(s->bigFx - 1);              // the Grim Reaper behind the hero, and so on
    s32 x = FX_INT(gPlayer.body.x), y = FX_INT(gPlayer.body.y);
    s32 fy = Body_DrawFeet(&gPlayer.body);          // effects at the drawn feet (ramps); hit boxes stay on y
    s8 f = gPlayer.facing;
    s32 range = VAL(s, rangePx, lv);
    int targets = TargetsOf(s, lv);
    AttackSpec a = SpecFor(s, lv);
    s32 dealt = 0;
    switch (s->shape) {
    case SHAPE_MELEE: {
        s32 from = gPlayer.dashStartX;              // charge skills sweep the whole dash
        s32 l = f > 0 ? (from < x ? from : x) : x - range;
        s32 r = f > 0 ? x + range : (from > x ? from : x);
        if (s->chomp) {                             // the bite family: blows on the snaps
            s8 tg[8];
            int n = Mobs_PickInBox(l, y - 36, r, y + 3, x, a.groundOnly, targets < 8 ? targets : 8, tg);
            if (!n)                                 // nothing in reach: the jaws snap on air
                Fx_ChompKind(-1, x + f * range * 2 / 3, fy - 14, 0,
                             s->chomp == SCH_FERAL ? CHOMP_FERAL : s->chomp == SCH_SNEAK ? CHOMP_SHADOW :
                             s->chomp == SCH_FRENZY ? CHOMP_SMALL : CHOMP_BITE, 0);
            BiteCast_(s, a, f, tg, n);
            return;
        }
        if (s->effect == FX_BITE) {                 // the chomp: one target, the blow at the snap
            int mi = Mobs_NearestInBox(l, y - 36, r, y + 3, x, a.groundOnly);
            a.hitFx = FX_NONE;                      // (BiteSnap flashes)
            if (mi < 0) {                           // nothing in reach: the jaws snap on air
                Fx_Chomp(-1, x + f * range * 2 / 3, fy - 14, 0);
                AfterAttack(s, &a, 0);
                return;
            }
            sBite = (BitePending){ .s = s, .a = a, .mob = (s8)mi, .dir = f, .species = (u16)gMobs[mi].species,
                                     .left = FX_CHOMP_SNAP + 1 };   // (+1: Fx_Update steps the jaws after this)
            Fx_Chomp(mi, 0, 0, 0);
            return;                                 // lifesteal / combo when it lands (BiteSnap)
        }
        if (s->areaFx) {                            // the sweep over the whole reach (areafx.c)
            AreaFx_Play(s->areaFx - 1, l, r, fy, f < 0, 1, false);
            if (s->effect == FX_SLASH)
                a.hitFx = FX_HIT;
        } else if (s->effect == FX_SLASH)           // the arc itself, then plain hits
            Fx_Spawn(FX_SLASH, x + f * 12, fy - 14, f < 0), a.hitFx = FX_HIT;
        Mobs_HitBox(l, y - 36, r, y + 3, x, &a, f, targets, &dealt);
        break;
    }
    case SHAPE_RANGED: {
        s32 l = f > 0 ? x : x - range, r = f > 0 ? x + range : x;
        if (s->chomp) {                             // Beast Cleave: jaws down the pack
            s8 tg[8];
            int n = Mobs_PickInBox(l, y - 60, r, y + 12, x, false, targets < 8 ? targets : 8, tg);
            BiteCast_(s, a, f, tg, n);
            return;
        }
        if (s->areaFx)                              // a lance / a volley over the reach
            AreaFx_Play(s->areaFx - 1, l, r, fy, f < 0, 1, false);
        Mobs_HitBox(l, y - 60, r, y + 12, x, &a, f, targets, &dealt);
        break;
    }
    case SHAPE_BREATH: {
        s32 l = f > 0 ? x : x - range, r = f > 0 ? x + range : x;
        if (s->areaFx) {                            // the cone, as long as the breath reaches
            AreaFx_Play(s->areaFx - 1, l, r, fy, f < 0, 1, false);
        } else {
            Fx_Spawn(s->effect, x + f * range * 3 / 10, fy - 12, f < 0);
            Fx_Spawn(s->effect, x + f * range * 7 / 10, fy - 14, f < 0);
        }
        a.hitFx = FX_NONE;
        Mobs_HitBox(l, y - 45, r, y + 6, x, &a, f, targets, &dealt);
        break;
    }
    case SHAPE_AURA:
        if (s->areaFx)                              // the whole circle it hits; twice for 2+ hits
            AreaFx_Play(s->areaFx - 1, x - range, x + range, fy, f < 0, s->hits > 1 ? 2 : 1, false);
        Mobs_HitBox(x - range, y - 60, x + range, y + 24, x, &a, f, targets, &dealt);
        break;
    case SHAPE_PROJECTILE: {
        s32 pierce = VAL(s, pierce, lv) + (s->sprite == FX_ARROW ? gPlayer.stats.v[STAT_PIERCE] : 0);
        a.hitFx = s->effect;
        bool shot = s->ammoCount && sShot != ITEM_NONE;
        if (shot)
            a.ammoAtt = gItems[sShot].use->ammoAtt;
        Proj *pr = SpawnProj(shot ? ShotSprite(s->sprite) : s->sprite, x + f * 6, y - PROJ_Y, f, s->speed, (s16)range, (u8)(targets + pierce),
                             (u8)VAL(s, explodePx, lv), &a);
        if (pr)
            pr->chomp = s->chomp;                   // Fanged Rupture's burst bites
        if (s->combo)                               // a thrown builder counts on the throw
            dealt = 1;
        break;
    }
    case SHAPE_MAP: {                               // the ultimates: every monster on the map
        a.hitFx = FX_NONE;
        int shown = 0, turned = 0;
        if (s->flags & SKF_SHINY) {
            for (u32 m = 0; m < gMobCount; m++) {
                if (!Mobs_Alive(m))
                    continue;
                s32 mx = FX_INT(gMobs[m].body.x), my = Body_DrawFeet(&gMobs[m].body) - gMobs[m].body.h / 2, sx, sy;
                if (!Mobs_MakeShiny((int)m))        // Golden Hour: no damage, every ordinary monster turns shiny
                    continue;
                turned++;
                if (shown < 6 && Gfx_ToScreen(mx - 8, my - 8, 16, 16, &sx, &sy)) {   // the effect on the ones in view
                    Fx_Spawn(s->effect, mx, my, false);
                    shown++;
                }
            }
        } else {                                    // the hits a few kills at a time: see UltChunk
            sUlt.a = a;
            sUlt.x = x;
            sUlt.effect = s->effect;
            sUlt.next = 0;
            sUlt.shown = 0;
            sUlt.age = 0;
            sUlt.lv = gLevel.info;
            sUlt.on = gMobCount > 0;
            for (int m = (int)gMobCount - 1, n = 0; gTest.ultGap && m > 0 && !n; m--)   // (test mode: an empty slot behind)
                if (Mobs_Alive(m) && !gMobs[m].boss) {
                    Mobs_Dismiss(m);
                    n = 1;
                }
            if (sUlt.on)
                Feel_Hitstop(1);                    // the world holds still until the last hit is in
        }
        if (s->flags & SKF_SHINY) {
            char b[40];
            snprintf(b, sizeof b, "%d monster%s turned shiny", turned, turned == 1 ? "" : "s");
            Ui_Toast(b, TC_GOLD);
        }
        if (s->areaFx)                              // across the whole screen, once a hit
            AreaFx_Play(s->areaFx - 1, gCamera.x, gCamera.x + SCREEN_WIDTH, fy, f < 0, s->hits > 1 ? 2 : 1, true);
        sUltFlash = 28;                             // a white flash, a long shake, a ripple, a boom
        Feel_Shake(5, 32);
        Hfx_Ripple(10, 48);
        Sfx_Play(SND_CAST);
        Fx_Spawn(FX_BOOM, x, fy - 16, false);
        break;
    }
    }
    AfterAttack(s, &a, dealt);
}

u8 Skill_Combo(void) { return sCombo; }

// ------------------------------------------------------------------ buffs / summons / hearth

// ------------------------------------------------------------------ Tinkerer gadgets
static u8 sGadgetTier;

u8 Skill_GadgetTier(void) { return sGadgetTier; }
void Skill_SetGadgetTier(u8 tier) { sGadgetTier = tier > GADGET_TIER_MAX ? GADGET_TIER_MAX : tier; }
u16 Skill_GadgetTierCost(u8 tier) { return (u16)(40 * (tier + 1) * (tier + 1)); }   // 40, 160, 360, 640, 1000

#define TURRET_EXTRA_PCT 60                // each turret past the first adds this much of one turret's fire
static int TurretCap(const SkillData *s, u8 lv)     // 1 at level 1, 3 at max level
{
    return s->maxLevel > 1 ? 1 + (lv - 1) * 2 / (s->maxLevel - 1) : 1;
}

// ------------------------------------------------------------------ constructs (construct.h)
// A turret, a field machine or a golem drawn with frames of its own. The rules (reach, timing, HP) are the skill's as ever.
#define CST_SET   6                 // ticks a set-up frame shows
#define CST_IDLE  10
#define CST_WALK  9
#define CST_ACT   5
#define CST_DEAD  6
#define CST_GONE  (4 * CST_DEAD + 22)   // a wreck: apart, then it lies a moment
#define CST_FOLD  (4 * 4)               // time's up: it folds together, the set-up backwards
typedef struct {
    u8 id, act, gone, goneT, still;     // act: ticks since its blow + 1; gone: 1 wrecked, 2 folding, for goneT ticks
    s8 dir;
    u16 age;
    s32 x, y, lastX;
} ConstructShow;
static ConstructShow sShow[MAX_SUMMONS];
static s32 FloorUnder(s32 x, s32 y);
static struct { u8 on, act; bool left; u16 t, end; s32 x, y; } sDrone;     // 24.8 px

static u8 ConstructOf(const Summon *m)
{
    const SkillData *s = Skill_Def(m->skill);
    return s && m->kind != SUMMON_UNDEAD && Construct_Ready(s->construct) ? s->construct : CST_NONE;
}

u32 Skill_ConstructsWanted(void)
{
    u32 w = 0;
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->construct && (LV(i) || Skill_Granted(i)))
            w |= BIT(Skill_Def(i)->construct);
    return w;
}

// Moander raises his dead at the council's fight (boon.c): a living Flesh Construct knows the hand. Its tank flares and
// its head turns to where the hands come up, for KNOW_T ticks from when it next stands still; its fight goes on under it.
#define KNOW_T    72
#define KNOW_WAIT 150                   // walking or striking all that while: it is past
static u8 sKnowT, sKnowWait;
static s32 sKnowX;
void Skill_MoanderNear(s32 x) { sKnowT = 0; sKnowWait = KNOW_WAIT; sKnowX = x; }
static bool Knows(const Summon *m, const ConstructShow *c)
{
    return m->active && c->id == CST_FLESH && !m->swing && c->still >= 8 && c->age >= 4 * CST_SET && Construct_Frames(CST_FLESH, CM_ACT) >= 8;
}

bool Skill_ConstructOut(u8 id)
{
    if (id == CST_DRONE && sDrone.on)
        return true;
    for (int i = 0; i < MAX_SUMMONS; i++)
        if (sShow[i].id == id && (sSummons[i].active || sShow[i].goneT))
            return true;
    return false;
}

// the drawn ground it stands on. A floor machine set for a foe in the air: its zone stays up there (the rule), it stands below
static s32 ConstructY(const Summon *m)
{
    s32 f = m->kind == SUMMON_ZONE ? FloorUnder(m->x, m->y) : m->y;
    return Ramp_DrawY(m->x, f >= 0 ? f : m->y);
}

static void ConstructBegin(int slot, u8 id)
{
    sShow[slot] = (ConstructShow){ .id = Construct_Want(id) ? id : CST_NONE, .lastX = sSummons[slot].x, .still = 255 };
    sShow[slot].y = ConstructY(&sSummons[slot]);
}

static void ConstructEnd(const Summon *m, bool wreck)
{
    ConstructShow *c = &sShow[m - sSummons];
    if (!c->id)
        return;
    c->gone = wreck ? 1 : 2;
    c->goneT = wreck ? CST_GONE : CST_FOLD;
    c->x = m->x;
    c->y = ConstructY(m);
    c->dir = m->dir;
}

static void ConstructsTick(void)
{
    Construct_Sync(false);
    if (sKnowWait) {
        bool any = false;
        for (int i = 0; i < MAX_SUMMONS; i++)
            any |= Knows(&sSummons[i], &sShow[i]);
        if (any && ++sKnowT >= KNOW_T)
            sKnowWait = 0;
        else if (!any)
            sKnowWait = sKnowT ? 0 : sKnowWait - 1;     // (it had started: a blow cuts it short)
    }
    for (int i = 0; i < MAX_SUMMONS; i++) {
        ConstructShow *c = &sShow[i];
        const Summon *m = &sSummons[i];
        if (!m->active) {
            if (c->goneT && !--c->goneT)
                c->id = CST_NONE;
            continue;
        }
        if (c->age < 0xFFFF) c->age++;
        if (c->act && ++c->act > 3 * CST_ACT) c->act = 0;
        if (m->x != c->lastX) { c->still = 0; c->lastX = m->x; }
        else if (c->still < 255) c->still++;
    }
    // the Mender Drone, over the hero's shoulder while its buff runs: a picture, the skill does the mending
    bool on = false;
    for (u8 i = 0; i < Skill_Count(); i++)
        on |= Skill_Def(i)->construct == CST_DRONE && gPlayer.buffTicks[i];
    s32 tx = (FX_INT(gPlayer.body.x) - gPlayer.facing * 26) << 8, ty = (Body_DrawFeet(&gPlayer.body) - 30) << 8;
    if (on && (!sDrone.on || sDrone.end)) {
        sDrone.on = Construct_Want(CST_DRONE);
        sDrone.t = sDrone.end = sDrone.act = 0;
        sDrone.x = tx;
        sDrone.y = ty;
    }
    if (!sDrone.on)
        return;
    if (sDrone.t < 0xFFFF) sDrone.t++;
    if (!on && !sDrone.end)
        sDrone.end = 1;
    if (sDrone.end) {
        if (++sDrone.end > CST_FOLD)
            sDrone.on = 0;
        return;
    }
    if (abs_s32(tx - sDrone.x) > 160 << 8 || abs_s32(ty - sDrone.y) > 120 << 8) {      // the hero was carried off (a door, a blink)
        sDrone.x = tx;
        sDrone.y = ty;
    }
    sDrone.x += (tx - sDrone.x) / 14;
    sDrone.y += (ty - sDrone.y) / 14;
    sDrone.left = gPlayer.facing < 0;
    if (sDrone.act) { if (++sDrone.act > 3 * CST_ACT * 2) sDrone.act = 0; }
    else if (sDrone.t % 60 == 0 && gPlayer.hp < Player_MaxHp()) sDrone.act = 1;
}

// Sprites for the effect a floor machine keeps beside it: a free summon slot's, then the 4th node's, then the chest's
static u16 sLent, sLentWas;                 // bits 0-5 summon slots, 8 the drone's, 9 OAM_CONSTRUCT + 1, 10 OAM_GADGET_FIRST
bool Skill_OamLent(int oam) { return sLent & (oam == OAM_CONSTRUCT ? BIT(8) : oam == OAM_CONSTRUCT + 1 ? BIT(9) : 0); }
static bool ChestFree(void) { return !LootRoom_Here() && !SpellFx_On() && !Gadget_Count(); }
static int LendOam(void)
{
    int mount = Mount_CreatureOam();
    for (int i = 0; i < MAX_SUMMONS; i++)
        if (!sSummons[i].active && !sShow[i].goneT && !(sLent & BIT(i)) && OAM_SUMMON_FIRST + i != mount) {
            sLent |= BIT(i);
            return OAM_SUMMON_FIRST + i;
        }
    if (!Node_OamBusy(OAM_CONSTRUCT + 1) && !(sLent & BIT(9))) {
        sLent |= BIT(9);
        return OAM_CONSTRUCT + 1;
    }
    if (ChestFree() && !(sLent & BIT(10))) {
        sLent |= BIT(10);
        return OAM_GADGET_FIRST;
    }
    return -1;
}
static void LendDone(void)                  // what was lent last frame and isn't now
{
    static const u8 kOam[3] = { OAM_CONSTRUCT, OAM_CONSTRUCT + 1, OAM_GADGET_FIRST };
    for (int k = 0; k < 3; k++)
        if (sLentWas & ~sLent & BIT(8 + k) && (k == 2 ? ChestFree() : !Node_OamBusy(kOam[k])))
            Gfx_Hide(kOam[k]);
    sLentWas = sLent;
}

static void DroneDraw(void)
{
    sLent = 0;
    int oam = !Node_OamBusy(OAM_CONSTRUCT) ? OAM_CONSTRUCT : ChestFree() ? OAM_GADGET_FIRST : -1;    // (three spots on screen)
    if (sDrone.on && oam >= 0) {
        sLent = oam == OAM_CONSTRUCT ? BIT(8) : BIT(10);
        ConstructMode md = sDrone.end || sDrone.t < 4 * CST_SET ? CM_SETUP : sDrone.act ? CM_ACT : CM_IDLE;
        int st = sDrone.end ? 3 - sDrone.end / 4 : md == CM_SETUP ? sDrone.t / CST_SET : md == CM_ACT ? sDrone.act / (CST_ACT * 2) : sDrone.t / 6 % 4;
        Construct_DrawAt(oam, CST_DRONE, md, st, sDrone.x >> 8, sDrone.y >> 8, sDrone.left, gPlayer.hp > 0);
    }
}

// slot i drawn as its machine; false: the caller draws it as before
static bool ConstructDraw(int i, bool blink)
{
    const ConstructShow *c = &sShow[i];
    const Summon *m = &sSummons[i];
    int id = OAM_SUMMON_FIRST + i;
    if (!m->active) {
        if (!c->goneT || !c->id || id == Mount_CreatureOam())
            return false;
        if (c->gone == 1)
            Construct_DrawAt(id, c->id, CM_DEAD, (CST_GONE - c->goneT) / CST_DEAD, c->x, c->y, c->dir < 0, c->goneT > 12 || c->goneT & 2);
        else
            Construct_DrawAt(id, c->id, CM_SETUP, (c->goneT - 1) / 4, c->x, c->y, c->dir < 0, true);
        return true;
    }
    if (!c->id || !Construct_Ready(c->id))
        return false;
    ConstructMode md = CM_IDLE;
    int st = c->age / CST_IDLE % 4;
    if (c->age < 4 * CST_SET && !m->swing && c->still) { md = CM_SETUP; st = c->age / CST_SET; }
    else if (m->kind == SUMMON_BEAST && m->swing) {     // wind-up, high, the blow (it lands at half), back
        int g = (m->swingLen - m->swing) * 8 / (m->swingLen ? m->swingLen : 1);
        md = CM_ACT;
        st = g < 2 ? 0 : g < 4 ? 1 : g < 7 ? 2 : 3;
    } else if (c->act) { md = CM_ACT; st = 1 + (c->act - 1) * 2 / (3 * CST_ACT); }
    else if (m->kind != SUMMON_BEAST && m->cd && m->cd <= CST_ACT) { md = CM_ACT; st = 0; }      // it gathers itself
    else if (m->kind == SUMMON_BEAST && c->still < 8) { md = CM_WALK; st = c->age / CST_WALK % 4; }
    else if (sKnowWait && sKnowT && Knows(m, c)) {      // it swells, flares, settles
        md = CM_ACT;
        st = 4 + ((sKnowX - m->x) * m->dir < 0 ? 0 : 2) + (sKnowT > 12 && sKnowT <= KNOW_T - 14);
    }
    Construct_DrawAt(id, c->id, md, st, m->x, m->kind == SUMMON_BEAST ? ConstructY(m) : c->y, m->kind != SUMMON_ZONE && m->dir < 0, !blink);
    return true;
}

static bool Skill_SlotShown(int i) { return sShow[i].goneT != 0; }

static void Wreck(Summon *m, bool loud)
{
    ConstructEnd(m, true);
    Fx_Spawn(FX_BOOM, m->x, m->y - 8, false);
    if (loud)
        Feel_Shake(2, 10);
    m->active = false;
}

bool Skill_Detonate(u8 idx)
{
    bool any = false;
    for (int i = 0; i < MAX_SUMMONS; i++) {
        Summon *m = &sSummons[i];
        if (!m->active || m->skill != idx || m->kind != SUMMON_TURRET)
            continue;
        AttackSpec burst = m->atk;                  // a scrap bomb: twice a shot, everything close
        burst.skillPct *= 2;
        burst.hitFx = FX_HIT;
        Mobs_HitBox(m->x - 48, m->y - 48, m->x + 48, m->y + 6, m->x, &burst, m->dir, 8, NULL);
        Inv_Add(ITEM_SCRAP_PLATE, 2);               // some of it is salvaged
        Wreck(m, false);
        any = true;
    }
    if (any) {
        Feel_Shake(4, 16);
        Hfx_Ripple(5, 28);
        Ui_Toast("Detonated! (+scrap)", TC_GOLD);
    }
    return any;
}

// Soul Harvest: every kill heals a % of MaxHP, and a share of that % (KILL_MP_PCT, skill.h) in MaxMP: the whole
// of it ("Necro too strong / not using enough MP pots"); Transfusion, Gorge and the like too. Corpse
// Explosion: the monster bursts on its neighbours (its own kills don't chain).
static bool sBursting;

void Skill_OnKill(s32 x, s32 y, bool boss)
{
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        // (perf, wave 4F) only a passive with a kill effect needs its level (LV scans every worn piece and
        // its enchant lines, twice for an unlearned skill: ~0.8 ms a kill over a class's ~40 skills). A killHealPct of
        // 0..0 is 0 at every level (Skill_Val), so the skipped ones did nothing before either.
        if (s->kind != SK_PASSIVE || (!s->killBuffS && !(s->flags & SKF_CORPSE) && !s->killHealPct.lo &&
                                      !s->killHealPct.hi))
            continue;
        u8 lv = LV(i);
        if (!lv)
            continue;
        if (s->killBuffS) {                         // a kill sets its stats running for a while
            bool was = gPlayer.buffTicks[i] != 0;
            gPlayer.buffTicks[i] = (u32)s->killBuffS * 60;
            if (!was)
                Player_RecalcStats();
        }
        s32 pct = VAL(s, killHealPct, lv);
        if (pct > 0) {
            Heal(Player_MaxHp() * pct / 100);
            s32 mp = Player_MaxMp() * pct * KILL_MP_PCT / 10000;
            gPlayer.mp = gPlayer.mp + mp > Player_MaxMp() ? Player_MaxMp() : gPlayer.mp + mp;
        }
        if ((s->flags & SKF_CORPSE) && !sBursting && !boss) {
            AttackSpec a = SpecFor(s, lv);
            s32 r = VAL(s, rangePx, lv);
            sBursting = true;
            Fx_Spawn(s->effect != FX_NONE ? s->effect : FX_BOOM, x, y - 10, false);
            Mobs_HitBox(x - r, y - r, x + r, y + 12, x, &a, 1, TargetsOf(s, lv), NULL);
            sBursting = false;
        }
    }
}

// (tools/filler_skills_2026_12_20.py, the Avoid build) a dodged blow (player.c Player_Dodge: only a real
// one, the i-frames after it gate the next): passives with dodge_combo add combo points (Shadow Feint), those with
// dodge_buff_s set their stats running for that long (Slippery's Riposte)
void Skill_OnDodge(void)
{
    bool recalc = false;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        if (s->kind != SK_PASSIVE || (!s->dodgeCombo && !s->dodgeBuffS && !s->dodgeCdS) || !LV(i))
            continue;
        for (u8 k = 0; s->dodgeCdS && k < Skill_Count(); k++) {     // a dodge build: Mirage Step sooner
            u32 cut = s->dodgeCdS * 60u;
            if (Skill_Def(k)->evaPct && gPlayer.skillCd[k])
                gPlayer.skillCd[k] = gPlayer.skillCd[k] > cut ? gPlayer.skillCd[k] - cut : 0;
        }
        if (s->dodgeCombo) {
            sCombo = sCombo + s->dodgeCombo > COMBO_MAX ? COMBO_MAX : (u8)(sCombo + s->dodgeCombo);
            sComboTicks = COMBO_TICKS;
        }
        if (s->dodgeBuffS) {
            recalc |= gPlayer.buffTicks[i] == 0;
            gPlayer.buffTicks[i] = (u16)(s->dodgeBuffS * 60);
            if (s->effect != FX_NONE)
                Fx_Spawn(s->effect, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 20, false);
        }
    }
    if (recalc)
        Player_RecalcStats();
}

// (the Crit build) a crit the hero landed (mob.c Mobs_ApplyHit: not a summon's, a pet's or a DoT tick):
// crit_heal_pct passives heal that % of MaxHP, at most once every CRIT_HEAL_GAP frames (about once a swing, so a
// six-hit skill on a crowd doesn't heal six times over)
#define CRIT_HEAL_GAP 40
static u32 sSkFrame;                                // (a tentative definition: Skill_Update's frames, below)
static u32 sCritHealAt;
void Skill_OnHeroCrit(void)
{
    if (sCritHealAt && sSkFrame - sCritHealAt < CRIT_HEAL_GAP)
        return;
    s32 pct = 0;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        if (s->kind != SK_PASSIVE || (!s->critHealPct.lo && !s->critHealPct.hi))
            continue;
        u8 lv = LV(i);
        if (lv)
            pct += VAL(s, critHealPct, lv);
    }
    if (pct <= 0)
        return;
    sCritHealAt = sSkFrame ? sSkFrame : 1;
    Heal(Player_MaxHp() * pct / 100);
}

// Grave Guard: each of Raise Dead's ghosts near the hero takes a blow instead of them with its skill's
// guard_pct % (all of them together at most GHOST_GUARD_MAX %); the ghost flashes.
#define GHOST_GUARD_PX  96
#define GHOST_GUARD_MAX 60
bool Skill_GhostIntercept(void)
{
    s32 px = FX_INT(gPlayer.body.x), pct = 0;
    int last = -1;
    for (int k = 0; k < MAX_SUMMONS; k++) {
        const Summon *m = &sSummons[k];
        if (!m->active || abs_s32(m->x - px) > GHOST_GUARD_PX)
            continue;
        const SkillData *s = Skill_Def(m->skill);
        if (s->summon != SUMMON_UNDEAD && s->summon != SUMMON_BEAST)
            continue;                               // (a beast too: the guard dog takes the blow)
        pct += VAL(s, guardPct, LV(m->skill));
        last = k;
    }
    if (last < 0 || (s32)Rng_Range(100) >= (pct < GHOST_GUARD_MAX ? pct : GHOST_GUARD_MAX))
        return false;
    sSummons[last].flash = 8;
    Fx_Spawn(FX_HIT, sSummons[last].x, sSummons[last].y - 12, false);
    return true;
}

// scrap is bought by the stack (tools/ammo_shops_2026_11_17.py); a kill salvages a little
int Skill_AirJump(void)
{
    for (int i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        u8 lv;
        if (!s || !s->airJumpPct.hi || !(lv = LV(i)))
            continue;
        if (s->scrapBurnPct.hi) {
            if (!Inv_Count(ITEM_SCRAP_PLATE))
                return 0;
            if ((s32)Rng_Range(100) < VAL(s, scrapBurnPct, lv))
                Inv_Take(ITEM_SCRAP_PLATE, 1);
        }
        const FxInfo *fi = &gFxInfo[s->effect == FX_NONE ? FX_AIRHOP : s->effect];      // its top edge at the feet
        Fx_Spawn(s->effect == FX_NONE ? FX_AIRHOP : s->effect, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 3 + fi->h / 2, gPlayer.facing < 0);
        return VAL(s, airJumpPct, lv);
    }
    return 0;
}

void Skill_OnKillScrap(void)
{
    if (gPlayer.classId != CLASS_TINKERER || Rng_Range(100) >= 35)
        return;
    Inv_Add(ITEM_SCRAP_PLATE, (u16)(1 + Rng_Range(2)));
}

static s32 FloorUnder(s32 x, s32 y);
static bool Grounded(const Summon *m);
static void GroundSpot(s32 *x, s32 *y, s32 rx, s32 ry);

static void SpawnSummons(u8 idx, const SkillData *s, u8 lv)
{
    if (s->summon == SUMMON_TURRET) {               // turrets add up to the cap; the oldest makes room
        int out = 0, oldest = -1;
        for (int i = 0; i < MAX_SUMMONS; i++)
            if (sSummons[i].active && sSummons[i].skill == idx) {
                out++;
                if (oldest < 0 || sSummons[i].ticks < sSummons[oldest].ticks)
                    oldest = i;
            }
        if (out >= TurretCap(s, lv) && oldest >= 0)
            Wreck(&sSummons[oldest], false);
    } else {
        for (int i = 0; i < MAX_SUMMONS; i++)       // recast replaces this skill's summons
            if (sSummons[i].active && sSummons[i].skill == idx) {
                ConstructEnd(&sSummons[i], false);
                sSummons[i].active = false;
            }
    }
    // undead are the ghosts of this map's own monsters
    MobId pool[8] = { MOB_NONE };
    u8 n = 0;
    if (s->summon == SUMMON_BEAST) {                // its own species (loaded with the hero's forms: gfx.c)
        if (s->form == MOB_NONE || !(Construct_Want(s->construct) || Gfx_Mob(s->form) || Mobs_LoadArt(s->form)))
            return;                                 // (a construct: only its numbers are that monster's)
        pool[n++] = s->form;
    }
    for (u8 i = 0; i < gLevel.hdr->speciesCount && n < 8 && s->summon != SUMMON_BEAST; i++)
        if (Gfx_Mob(gLevel.hdr->species[i]))
            pool[n++] = gLevel.hdr->species[i];
    if (!n && (Gfx_Mob(gFormSpecies[0]) || Mobs_LoadArt(gFormSpecies[0])))
        pool[n++] = gFormSpecies[0];                // (forms aren't all resident any more: load it)
    if (!n && s->summon == SUMMON_UNDEAD)
        return;                                     // no ghost to raise here
    int count = VAL(s, count, lv);
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    AttackSpec a = SpecFor(s, lv);
    a.skillPct = (s16)(a.skillPct * (100 + gPlayer.stats.v[STAT_SUMMON_PCT]) / 100);   // gear: Summon Dmg
    bool room = false;                              // a slot with a wreck in it only when no other is free
    for (int k = 0, clear = 0; k < MAX_SUMMONS; k++)
        room = (clear += !sSummons[k].active && !Skill_SlotShown(k)) >= count;
    for (int c = 0, i = 0; c < count && i < MAX_SUMMONS; i++) {
        Summon *m = &sSummons[i];
        if (m->active || (room && Skill_SlotShown(i)))
            continue;
        *m = (Summon){ .active = true, .kind = s->summon, .species = pool[Rng_Range(n)], .skill = idx,
                       .dir = gPlayer.facing, .x = px - gPlayer.facing * (24 + c * 20), .y = py,
                       .ticks = (u16)Pw_Plus(PWX_SUMMON_TIME, VAL(s, durationDs, lv) * TICKS_PER_DS),
                       .every = (u16)(VAL(s, everyDs, lv) * TICKS_PER_DS), .range = (s16)VAL(s, rangePx, lv),
                       .atk = a };
        if (gTest.powers)
            Log("test: summon stays %u frames", m->ticks);
        m->atk.hitFx = s->kind == SK_SUMMON && s->summon == SUMMON_TURRET ? FX_HIT : s->effect;
        if (s->summon == SUMMON_ZONE) {             // on the nearest foe in reach, else just ahead
            int t = NearestMob(px, py, 180, 120);       // (QA: up to a flier overhead, not only on its floor)
            m->x = t >= 0 ? FX_INT(gMobs[t].body.x) : px + gPlayer.facing * 40;
            m->y = t >= 0 ? FX_INT(gMobs[t].body.y) : py;
            s32 f = FloorUnder(m->x, m->y);         // (art QA) on the floor under a low flier, which the
            if (f >= 0 && f - m->y <= 34)           // zone's 40 px reach still covers (a high one keeps it in the air)
                m->y = f;
            m->cd = 0;
        }
        if (s->summon == SUMMON_TURRET) {
            // (beta 16c B13: it stood behind the hero, and later ones piled into one heap) in front of the
            // hero, each further one a step past the turrets already out
            int out = 0;
            for (int k = 0; k < MAX_SUMMONS; k++)
                out += &sSummons[k] != m && sSummons[k].active && sSummons[k].kind == SUMMON_TURRET;
            m->x = px + gPlayer.facing * (22 + out * 20);
            if (m->x < 8) m->x = 8;
            if (m->x > gLevel.pixelW - 8) m->x = gLevel.pixelW - 8;
            u8 t = sGadgetTier;                     // workshop tiers
            m->atk.skillPct = (s16)(m->atk.skillPct * (100 + t * GADGET_TIER_DMG) / 100);
            m->ticks = (u16)(m->ticks * (100 + t * GADGET_TIER_TIME) / 100);
            m->maxHp = m->hp = Player_MaxHp() * 30 / 100 * (100 + t * GADGET_TIER_HP) / 100;
        }
        m->foe = -1;
        m->edge = -1;
        if (s->summon == SUMMON_BEAST && VAL(s, summonHpPct, lv))  // the Necromancer's skeletons
            m->maxHp = m->hp = Player_MaxHp() * VAL(s, summonHpPct, lv) / 100;
        if (s->summon == SUMMON_TURRET || (s->construct && Grounded(m))) {
            // a machine is set on the ground, also from a jump, a rope or a slope
            s32 f = FloorUnder(px, py);
            GroundSpot(&m->x, &m->y, px, f >= 0 ? f : py);
        } else if (Grounded(m))                     // never inside a wall or over a drop
            GroundSpot(&m->x, &m->y, px, py);
        ConstructBegin(i, s->construct);
        Fx_Spawn(s->summon == SUMMON_TURRET ? FX_DUST : FX_DRAIN, m->x, m->y - 8, false);
        c++;
    }
}

// A buff starts: timer, stats, shield. A stance (SKF_STANCE) ends the class's other stances and becomes the one
// auto-hunt keeps up (saved).
static void StartBuff(u8 idx, const SkillData *s, u8 lv, s32 x)
{
    if (s->flags & SKF_STANCE) {
        for (u8 j = 0; j < Skill_Count(); j++)
            if (j != idx && (Skill_Def(j)->flags & SKF_STANCE))
                gPlayer.buffTicks[j] = 0;
        gPlayer.stance = idx + 1;
    }
    gPlayer.buffTicks[idx] = BuffTicks(s, lv);
    if (s->form != MOB_NONE && !Gfx_Mob(s->form))
        Mobs_LoadArt(s->form);                      // (review) a subclass picked on this map: its shape isn't loaded yet
    Player_RecalcStats();
    if (VAL(s, shieldPct, lv))
        gPlayer.shieldHp = Player_MaxHp() * VAL(s, shieldPct, lv) / 100;
    Fx_Spawn(s->effect, x, Body_DrawFeet(&gPlayer.body) - 14, false);
    if (s->areaFx)                                  // a short rise of light round the hero
        AreaFx_Play(s->areaFx - 1, x - 40, x + 40, Body_DrawFeet(&gPlayer.body), false, 1, false);
}

// % less damage taken from the running buffs (Evasion, Shift, Mud Bath...), at most 75
s32 Skill_GuardPct(void)
{
    s32 g = 0;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        if (s->kind == SK_BUFF && gPlayer.buffTicks[i] && s->guardPct.hi && LV(i))
            g += VAL(s, guardPct, LV(i));
    }
    return g > 75 ? 75 : g;
}

// A killing blow: a learned skill with cheatPct that is off cooldown saves the hero (WoW's Cheat Death on the
// Samurai's Evasion): HP set to its % of MaxHP, the skill fires (a buff starts) and goes on cooldown. True if saved.
// Hard Shell and its class variants (cheatAbovePct): only a blow that landed with the hero above that
// % of MaxHP (hpBefore, the HP before this hit), leaving cheatPct % (0: 1 HP), with a passive's shieldPct as plating.
// with a boss engaged, one save per fight, whichever skill gives it: after
// that a killing blow kills (bossfight.c BossFight_SaveSpent, cleared when that boss dies, on a map change and at
// death). Hard Shell's cooldown is never under SHELL_MIN_CD either, longer than a boss's turn through its casts.
#define SHELL_MIN_CD (90 * 60)
bool Skill_CheatDeath(s32 hpBefore)
{
    if (BossFight_SaveSpent())
        return false;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        u8 lv = LV(i);
        if (!lv || (!s->cheatPct.hi && !s->cheatAbovePct) || gPlayer.skillCd[i])
            continue;
        if (s->cheatAbovePct && hpBefore * 100 <= Player_MaxHp() * s->cheatAbovePct)
            continue;
        s32 hp = Player_MaxHp() * VAL(s, cheatPct, lv) / 100;
        gPlayer.hp = hp < 1 ? 1 : hp;
        gPlayer.skillCd[i] = CdTicks(s, lv);
        if (s->cheatAbovePct && gPlayer.skillCd[i] < SHELL_MIN_CD)
            gPlayer.skillCd[i] = SHELL_MIN_CD;
        BossFight_SaveUsed(s->name);                // (only counts with a boss engaged)
        if (s->kind == SK_BUFF)
            StartBuff(i, s, lv, FX_INT(gPlayer.body.x));
        if (s->cheatAbovePct) {                     // braced: plating, the effect and a clang, "Braced"
            if (s->kind == SK_PASSIVE && VAL(s, shieldPct, lv))
                gPlayer.shieldHp = Player_MaxHp() * VAL(s, shieldPct, lv) / 100;
            s32 x = FX_INT(gPlayer.body.x);
            Fx_Spawn(s->effect, x, Body_DrawFeet(&gPlayer.body) - 14, false);
            if (s->areaFx)
                AreaFx_Play(s->areaFx - 1, x - 40, x + 40, Body_DrawFeet(&gPlayer.body), false, 1, false);
            Sfx_Play(SND_HIT);
            Ui_ToastNow("Braced", TC_GOLD);            // read the moment it happens, not after the queue
            return true;
        }
        char b[40];
        snprintf(b, sizeof b, "%s! Death slips past", s->name);
        Ui_Toast(b, TC_GOLD);
        return true;
    }
    return false;
}

static u8 sRuneBonus;                   // % extra power for the cast in flight (stylus rune)

void Skill_SetRuneBonus(u8 pct) { sRuneBonus = pct; }

void Skill_Execute(u8 idx)
{
    const SkillData *s = Skill_Def(idx);
    if (!s)
        return;
    u8 lv = LV(idx);
    u8 rune = sRuneBonus;
    sRuneBonus = 0;
    s32 x = FX_INT(gPlayer.body.x);
    sRunePct = rune;
    if (gTest.on)
        Log("test: cast %s", s->name);
    switch (s->kind) {
    case SK_ATTACK:
        DoAttack(s, lv);
        if (s->status != STATUS_NONE && !VAL(s, damagePct, lv))
            sStatusLeft[idx] = (u16)(VAL(s, statusDs, lv) * TICKS_PER_DS);
        break;
    case SK_BUFF:
        StartBuff(idx, s, lv, x);
        break;
    case SK_SUMMON:
        SpawnSummons(idx, s, lv);
        break;
    default:
        break;
    }
    sRunePct = 0;
}

void Skill_HearthArrive(void)
{
    int town = FindTown();
    if (town < 0)
        return;
    if (BossFight_Casting()) {                          // the boss's cast comes first (bossfight.c)
        Ui_Toast("Hearth interrupted", TC_RED);
        return;
    }
    gMapCause = "hearth";
    Game_ChangeMap((u32)town);
    Fx_Spawn(FX_SPARKLE, FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - 12, false);
    Ui_Toast("Hearth: welcome back to town", TC_GREEN);
}

// ------------------------------------------------------------------ auto-hunt choice

static s32 Reach(const SkillData *s, u8 lv)
{
    s32 r = VAL(s, rangePx, lv);
    switch (s->shape) {
    case SHAPE_MELEE: return r + VAL(s, chargePx, lv);
    default:          return r * 3 / 4;
    }
}

// How many foes this skill would catch from here, facing the nearest one: its box (as DoAttack builds it,
// a little longer so foes walking in count) for melee / ranged / breath, around the hero for an aura, and the burst
// round the nearest foe for an exploding projectile. A plain projectile counts what is in line with its range.
static int FoesInReach(const SkillData *s, u8 lv)
{
    s32 x = FX_INT(gPlayer.body.x), y = FX_INT(gPlayer.body.y);
    int near = Mobs_FindNearest(x, y);
    if (near < 0)
        return 1;
    s32 nx = FX_INT(gMobs[near].body.x);
    s8 f = nx >= x ? 1 : -1;
    s32 range = VAL(s, rangePx, lv) + VAL(s, chargePx, lv) + 16;
    if (s->shape == SHAPE_AURA)
        return Mobs_CountInBox(x - range, y - 60, x + range, y + 24);
    if (s->shape == SHAPE_PROJECTILE && VAL(s, explodePx, lv)) {
        s32 e = VAL(s, explodePx, lv), ny = FX_INT(gMobs[near].body.y);
        return Mobs_CountInBox(nx - e, ny - e - 16, nx + e, ny + e);
    }
    s32 l = f > 0 ? x : x - range, r = f > 0 ? x + range : x;
    return Mobs_CountInBox(l, y - 60, r, y + 12);
}

// HP under 55 % or three monsters close: when auto-hunt reaches for a SKF_DANGER cooldown (Evasion)
static bool InDanger(void)
{
    if (gPlayer.hp * 100 < Player_MaxHp() * 55)
        return true;
    s32 x = FX_INT(gPlayer.body.x), y = FX_INT(gPlayer.body.y);
    return Mobs_CountInBox(x - 64, y - 60, x + 64, y + 24) >= 3;
}

// A boss is up on this map, and monsters alive
static int AliveMobs(bool *boss)
{
    int n = 0;
    *boss = false;
    for (u32 i = 0; i < gMobCount; i++)
        if (Mobs_Alive(i)) {
            n++;
            *boss |= gMobs[i].boss;
        }
    return n;
}

// Burst cooldowns (Bushido): 3+ monsters close, or a boss in the fight
static bool InBurst(void)
{
    s32 x = FX_INT(gPlayer.body.x), y = FX_INT(gPlayer.body.y);
    if (Mobs_CountInBox(x - 96, y - 60, x + 96, y + 24) >= 3)
        return true;
    int n = Mobs_FindNearest(x, y);
    return n >= 0 && gMobs[n].boss && abs_s32(FX_INT(gMobs[n].body.x) - x) < 160;
}

// The stance auto-hunt keeps up: the last one cast (saved), else the first learned.
static u8 WantedStance(void)
{
    u8 first = 0xFF;
    for (u8 i = 0; i < Skill_Count(); i++) {
        if (!LV(i) || !(Skill_Def(i)->flags & SKF_STANCE))
            continue;
        if (gPlayer.stance == i + 1)
            return i;
        if (first == 0xFF)
            first = i;
    }
    return first;
}

// Would auto-hunt cast this buff now (it isn't running)? Not a stance other than the chosen one (nor any stance
// while one runs), not a danger cooldown while things are calm.
static bool BuffWanted(u8 i, const SkillData *s)
{
    if (s->flags & SKF_STANCE) {
        for (u8 j = 0; j < Skill_Count(); j++)
            if ((Skill_Def(j)->flags & SKF_STANCE) && gPlayer.buffTicks[j])
                return false;
        if (WantedStance() != i)
            return false;
    }
    if ((s->flags & SKF_BURST) && !InBurst())
        return false;
    return !(s->flags & SKF_DANGER) || InDanger();
}

// A status aura.
// Taunt: whenever it would pull in a monster that isn't chasing the hero yet, with two or more in its
// radius (the cooldown paces it; the pulled crowd is what the AoE swings feed on). Blind and the like: a defensive
// tool, not while the last cast still holds, and only in danger (under 55 % HP, three monsters close) or on a boss.
static bool StatusWanted(u8 i, const SkillData *s, u8 lv)
{
    if (s->status == STATUS_TAUNT) {
        s32 x = FX_INT(gPlayer.body.x), y = FX_INT(gPlayer.body.y), r = VAL(s, rangePx, lv);
        return FoesInReach(s, lv) >= 2 && Mobs_CountCalmInBox(x - r, y - 60, x + r, y + 24) >= 1;
    }
    if (sStatusLeft[i])
        return false;
    if (InDanger())
        return true;
    int n = Mobs_FindNearest(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y));
    return n >= 0 && gMobs[n].boss;
}

// a learned attack exploits this status (rotations)
#define SETUP_BONUS_PCT 400
// A sure (100 %) debuff earns the full bonus; a chancy one a nudge: the bonus
// scales with the chance squared (Double Stab's 10-30 % stun: +4-36 %, was +40-120 %, which out-scored Iaido Rush's
// sweep even on three foes). Mirrored in tools/balance_sim.py setup_bonus().
static s32 SetupBonus(s32 chance)
{
    return chance >= 100 ? SETUP_BONUS_PCT * chance / 100 : SETUP_BONUS_PCT * chance * chance / 10000;
}

// (autohunt_fillers) the share of a DoT's full ticks Skill_AutoPick counts (PickNow)
#define DOT_SCORE_PCT 60

static bool Exploited(u8 status)
{
    for (u8 j = 0; j < Skill_Count(); j++)
        if (Skill_Def(j)->exploit == status && LV(j))
            return true;
    return false;
}

// auto-hunt plays safe for a caster: a wand / staff in hand, and the class casts spells
#define AUTO_CASTER_MELEE_PX 64             // an attack shorter than this is a melee one
static bool AutoCasterHeld(void)
{
    u8 w = Player_WeaponType();
    return gClasses[gPlayer.classId].magic && (w == WEAPON_WAND || w == WEAPON_STAFF);
}

// (perf) the profiler: auto-hunt spent ~2 ms a frame here (every skill scored, foes counted
// for each, every frame) and the auto-potion check as much again in Skill_AutoMpNeed. The choice hardly changes from
// one frame to the next, so it's kept for PICK_KEEP frames: re-scored sooner when the kept skill can't be cast any
// more (cooldown, MP...) or the foe's distance has moved by more than PICK_DIST.
#define PICK_KEEP 6
#define PICK_DIST 24
static u32 sSkFrame;                                // Skill_Update's frames
static u32 sPickAt;
static u8 sPick = 0xFF;
static s32 sPickReach, sPickDist;
static u8 PickNow(s32 dist, s32 *reach);
static void PickForget(void) { sPick = 0xFF; }

static u32 sAvoidUntil[MAX_CLASS_SKILLS];           // Skill_AutoAvoid: sSkFrame it's picked again

void Skill_AutoAvoid(u8 skill, u16 frames)
{
    if (skill < MAX_CLASS_SKILLS) {
        sAvoidUntil[skill] = sSkFrame + frames;
        if (sPick == skill)
            sPick = 0xFF;
    }
}

_Static_assert(MAX_CLASS_SKILLS <= 64, "Player.autoOff is a u64");
bool Skill_AutoOn(u8 idx) { return idx < MAX_CLASS_SKILLS && !(gPlayer.autoOff >> idx & 1); }
void Skill_AutoToggle(u8 idx)
{
    if (idx < MAX_CLASS_SKILLS)
        gPlayer.autoOff ^= 1ull << idx;
    PickForget();
}

static bool Avoided(u8 i) { return i < MAX_CLASS_SKILLS && (s32)(sAvoidUntil[i] - sSkFrame) > 0; }

static u64 sTestCast;                               // test mode cast_all=1: the skills cast (or tried for long) so far

u8 Skill_AutoPick(s32 dist, s32 *reach)
{
    static u8 tries[MAX_CLASS_SKILLS];
    for (u8 i = 0; gTest.castAll && i < Skill_Count(); i++)
        if (!(sTestCast >> i & 1) && LV(i) && Skill_Def(i)->kind != SK_PASSIVE && Skill_Check(i) == CAST_OK) {
            if (++tries[i] == 200)
                sTestCast |= 1ull << i;
            *reach = 0x7FFF;
            return i;
        }
    if (sPick != 0xFF && !Avoided(sPick) && sSkFrame - sPickAt < PICK_KEEP && abs_s32(dist - sPickDist) <= PICK_DIST &&
        Skill_Check(sPick) == CAST_OK) {
        *reach = sPickReach;
        return sPick;
    }
    Lv_Hold();
    u8 p = PickNow(dist, &sPickReach);
    Lv_Free();
    *reach = sPickReach;
    // only a damaging attack (or the basic one) is kept: buffs, summons, auras and the ultimate are chosen on
    // conditions Skill_Check doesn't see (already up, foes in reach), and a cast clears the cache anyway (Skill_Begin)
    const SkillData *d = p == HOTKEY_BASIC ? NULL : Skill_Def(p);
    bool keep = !d || (d->kind == SK_ATTACK && d->shape != SHAPE_MAP && VAL(d, damagePct, LV(p)) > 0);
    sPick = keep ? p : 0xFF;
    sPickAt = sSkFrame;
    sPickDist = dist;
    return p;
}

static u8 PickNow(s32 dist, s32 *reach)
{
    u8 best = HOTKEY_BASIC;
    s32 bestScore = 0;
    int near = Mobs_FindNearest(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y));
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        if (!s->autoUse || !Skill_AutoOn(i))
            continue;
        u8 lv = LV(i);
        if (Skill_Check(i) != CAST_OK || (s->kind == SK_ATTACK && Avoided(i)))
            continue;
        if (HpCost(s, lv) && gPlayer.hp * 100 < Player_MaxHp() * AUTO_LIFE_FLOOR_PCT)
            continue;                               // life costs: not below the floor on auto-hunt
        // a caster with a wand / staff stays a caster on auto: no beast form unless its subclass is one
        if (s->form != MOB_NONE && s->kind == SK_BUFF && AutoCasterHeld() && SpecForm() == MOB_NONE)
            continue;
        if (s->kind == SK_BUFF && !gPlayer.buffTicks[i] && dist < 160 && BuffWanted(i, s)) {
            *reach = 0x7FFF;                        // self-cast: no need to close in
            return i;
        }
        if (s->kind == SK_SUMMON) {
            bool up = false;
            for (int k = 0; k < MAX_SUMMONS; k++)
                up |= sSummons[k].active && sSummons[k].skill == i;
            if (!up && dist < 120) {
                *reach = 0x7FFF;
                return i;
            }
            continue;
        }
        if (s->kind != SK_ATTACK)
            continue;
        if (s->shape == SHAPE_MAP) {                // the ultimate: 5+ monsters (two-thirds of a smaller map's
            bool boss;                              // spawns, 3 at least) and no boss up, or on a boss
            int alive = AliveMobs(&boss), want = gLevel.hdr->spawnCount * 2 / 3;
            want = want > 5 ? 5 : want < 3 ? 3 : want;
            if (s->flags & SKF_SHINY) {             // Golden Hour: ordinary monsters not shiny yet, never for a boss
                alive = 0;
                for (u32 m = 0; m < gMobCount; m++)
                    alive += Mobs_Alive(m) && !gMobs[m].boss && !gMobs[m].shiny;
                boss = false;
            }
            if (boss || alive >= want) {
                *reach = 0x7FFF;
                return i;
            }
            continue;
        }
        if (s->finisherPct && sCombo < 3)           // a finisher waits for three combo points
            continue;
        s32 pct = VAL(s, damagePct, lv);
        if (pct && (s->evaPct || s->critPct))       // its AVOID / crit share counts too
            pct += StatBonusPct(s);
        if (pct == 0) {                             // status auras (taunt, blind): use when foes are close
            if ((dist < Reach(s, lv) || s->status == STATUS_TAUNT) && StatusWanted(i, s, lv)) {
                *reach = Reach(s, lv);
                return i;
            }
            continue;
        }
        // (autohunt_fillers) a bleed / burn / poison the nearest foe doesn't carry yet counts its ticks:
        // power % of the hit a second for its duration (mob.c ApplyStatus, + DoT Dmg), at DOT_SCORE_PCT because foes
        // die before it runs out (the MP pricing's 0.6). Serpent Sting, Gnaw, Moonfire... were scored as a bare hit.
        // Mirrored in tools/balance_sim.py dot_score_pct().
        if (near >= 0 && (s->status == STATUS_BLEED || s->status == STATUS_BURN || s->status == STATUS_POISON) &&
            !Mob_HasStatus(&gMobs[near], s->status)) {
            s32 dot = VAL(s, statusPower, lv) * VAL(s, statusDs, lv) / 10;      // % of the hit, over the whole DoT
            dot = dot * VAL(s, statusChance, lv) / 100 * DOT_SCORE_PCT / 100;
            dot = dot * (100 + gPlayer.stats.v[STAT_DOT_PCT]) / 100;
            pct += pct * dot / 100;
        }
        // (rotations) a
        // payoff counts its bonus while the nearest foe carries the debuff; a setup skill whose debuff some learned
        // payoff exploits is worth casting first when the foe doesn't have it yet
        s32 rot = 100;
        // (spores: the payoff counts each one, and the setup keeps planting until SPORE_POP are in)
        if (near >= 0 && s->exploit == STATUS_SPORE && gMobs[near].spores >= SPORE_POP)
            rot += s->exploitPct * gMobs[near].spores;
        else if (near >= 0 && s->exploit && s->exploit != STATUS_SPORE && Mob_HasStatus(&gMobs[near], s->exploit))
            rot += s->exploitPct;
        else if (near >= 0 && s->status == STATUS_SPORE && gMobs[near].spores < SPORE_POP && Exploited(s->status))
            rot += SetupBonus(VAL(s, statusChance, lv));
        else if (near >= 0 && s->status && !Mob_HasStatus(&gMobs[near], s->status) && Exploited(s->status))
            rot += SetupBonus(VAL(s, statusChance, lv));   // a sure debuff first; a chancy one a nudge
        // damage per cast on the foes actually there (a 10-target skill is no better than a single hit on a lone
        // boss), +1 so a wider skill still wins ties when more foes are on the way
        s32 foes = FoesInReach(s, lv), cap = TargetsOf(s, lv) + (s->shape == SHAPE_PROJECTILE ? VAL(s, pierce, lv) : 0);
        s32 score = pct * s->hits * ((foes < 1 ? 1 : foes > cap ? cap : foes) + 1);
        if (gClasses[gPlayer.classId].magic && Reach(s, lv) < AUTO_CASTER_MELEE_PX && SpecForm() == MOB_NONE)
            score /= 2;                             // a caster on auto: ranged spells first, at range
                                                    // not a shape subclass (Feral, Plaguebringer): its
                                                    // claws are its kit (balance_sim CASTER_FORM_EXEMPT)
        if (s->finisherPct)
            score = score * (100 + sCombo * s->finisherPct) / 100;
        score = score * rot / 100;
        if (near >= 0 && Skill_Element(s))                 // what the nearest foe is weak to first
            score = (s32)((s64)score * Combat_ElemPm(gMobs[near].species, gMobs[near].boss, Skill_Element(s)) / 1000);
        if (score > bestScore) {
            bestScore = score;
            best = i;
        }
    }
    if (best == HOTKEY_BASIC) {
        bool shoots = gWeaponTypes[Player_WeaponType()].action == ACTION_SHOOT;
        *reach = shoots ? BASIC_SHOOT_RANGE * 3 / 4 : BASIC_MELEE_RANGE - 6;   // (was 18: half the swing's real reach)
    } else {
        *reach = Reach(Skill_Def(best), LV(best));
    }
    return best;
}

// The MP the skills auto-hunt reaches for would cost (Skill_AutoPick's choices with MP ignored): a buff
// that isn't running, a summon that isn't out, a status aura, and the hardest-hitting attack. Skills on
// cooldown don't count. 0 = nothing it wants needs MP (martial classes, nothing learned).
static s32 MpNeedNow(void);

// (see PICK_KEEP) the MP auto-hunt wants, refreshed every MPNEED_KEEP frames; nothing to work out while MP is full
#define MPNEED_KEEP 15
s32 Skill_AutoMpNeed(void)
{
    static u32 sAt;
    static s32 sNeed = -1;
    if (gPlayer.mp >= Player_MaxMp())
        return 0;                                   // (full: no potion either way)
    if (sNeed < 0 || sSkFrame - sAt >= MPNEED_KEEP) {
        Lv_Hold();
        sNeed = MpNeedNow();
        Lv_Free();
        sAt = sSkFrame;
    }
    return sNeed;
}

static s32 MpNeedNow(void)
{
    s32 need = 0, bestScore = 0, bestCost = 0;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *s = Skill_Def(i);
        if (!s->autoUse || !Skill_AutoOn(i))
            continue;
        u8 lv = LV(i);
        CastResult r = Skill_Check(i);
        if (r != CAST_OK && r != CAST_NO_MP)
            continue;
        s32 cost = MpCost(s, lv);
        bool up = false;
        switch (s->kind) {
        case SK_BUFF:
            if (!gPlayer.buffTicks[i] && BuffWanted(i, s) && cost > need)
                need = cost;
            break;
        case SK_SUMMON:
            for (int k = 0; k < MAX_SUMMONS; k++)
                up |= sSummons[k].active && sSummons[k].skill == i;
            if (!up && cost > need)
                need = cost;
            break;
        case SK_ATTACK: {
            s32 pct = VAL(s, damagePct, lv);
            if (s->shape == SHAPE_MAP)                      // the ultimate: no potions drunk to keep it ready
                break;
            if (pct == 0) {                                 // status aura
                if (StatusWanted(i, s, lv) && cost > need)
                    need = cost;
                break;
            }
            s32 score = pct * s->hits * (TargetsOf(s, lv) + 1);
            if (score > bestScore) {
                bestScore = score;
                bestCost = cost;
            }
            break;
        }
        default:
            break;
        }
    }
    return bestCost > need ? bestCost : need;
}

// ------------------------------------------------------------------ update

static void UpdateProj(void)
{
    for (int i = 0; i < MAX_PROJ; i++) {
        Proj *pr = &sProj[i];
        if (!pr->active)
            continue;
        pr->x += pr->vx;
        if (pr->gravity) {
            pr->vy += PROJ_GRAVITY;
            pr->y += pr->vy;
        }
        pr->left -= FX_INT(abs_s32(pr->vx)) ? FX_INT(abs_s32(pr->vx)) : 1;
        s32 x = FX_INT(pr->x), y = FX_INT(pr->y);
        u8 c = Level_CollAt(x, y);
        if (c == COLL_SOLID || (pr->gravity && pr->vy > 0 && Level_IsFloor(c)) || pr->left <= 0) {
            if (pr->explodePx)
                Explode(pr);
            else
                pr->active = false;
            continue;
        }
        for (u32 m = 0; m < gMobCount && pr->active; m++) {
            if ((pr->hitMask & BIT(m)) || !Mobs_Alive(m) || !Mobs_Overlaps(m, x - 6, y - 6, x + 6, y + PROJ_Y))
                continue;
            if (pr->explodePx) {
                Explode(pr);
                break;
            }
            pr->hitMask |= BIT(m);
            Mobs_ApplyHit(m, &pr->atk, pr->dir);
            if (--pr->targets == 0)
                pr->active = false;
        }
    }
}

static int NearestMobIf(s32 x, s32 y, s32 maxDx, s32 maxDy, bool grounded)
{
    int best = -1;
    s32 bestD = 0x7FFFFFFF;
    for (u32 i = 0; i < gMobCount; i++) {
        if (!Mobs_Alive(i) || (grounded && gMobStats[gMobs[i].species].flier))
            continue;
        s32 dx = abs_s32(FX_INT(gMobs[i].body.x) - x), dy = abs_s32(FX_INT(gMobs[i].body.y) - y);
        if (dx > maxDx || dy > maxDy)
            continue;
        if (dx + dy < bestD) { bestD = dx + dy; best = i; }
    }
    return best;
}

static int NearestMob(s32 x, s32 y, s32 maxDx, s32 maxDy) { return NearestMobIf(x, y, maxDx, maxDy, false); }

// the top of the floor under (x, y), looking from a little above it down a screen; -1 none
static s32 FloorUnder(s32 x, s32 y)
{
    for (s32 yy = y - 24; yy < y + 192; yy++)
        if (Level_IsFloor(Level_CollAt(x, yy)) && !Level_IsFloor(Level_CollAt(x, yy - 1)))
            return yy;
    return -1;
}

// a body's
// room at (x, feet y): no wall tile through its height
static bool SolidAt(s32 x, s32 y) { return Level_CollAt(x, y) == COLL_SOLID; }
static bool BodyFits(s32 x, s32 y)
{
    return x >= 8 && x <= gLevel.pixelW - 8 && !SolidAt(x, y - 4) && !SolidAt(x, y - 12) && !SolidAt(x, y - 20);
}

// the nearest standing spot to (x, y) on ground about level with ry (the hero's feet): out from x both ways, up to
// 128 px; none: the hero's own spot
static void GroundSpot(s32 *x, s32 *y, s32 rx, s32 ry)
{
    for (s32 d = 0; d <= 128; d += 4)
        for (int side = -1; side <= 1; side += 2) {
            s32 cx = *x + side * d;
            s32 f = FloorUnder(cx, ry);
            if (f >= 0 && f - ry <= 48 && BodyFits(cx, f)) {
                *x = cx;
                *y = f;
                return;
            }
            if (!d)
                break;
        }
    *x = rx;
    *y = ry;
}

// a summon that walks the ground (a beast whose skill doesn't fly and whose species isn't a flier)
static bool Grounded(const Summon *m)
{
    const SkillData *s = Skill_Def(m->skill);
    return m->kind == SUMMON_BEAST && s && !s->summonFlies && !gMobStats[m->species].flier;
}

// a swing plays the
// species' own attack (ANIM_ATTACK); one without any lunges at the foe. The blow lands halfway through.
#define LUNGE_TICKS 20
#define LUNGE_PX    8

static u8 SwingTicks(const Summon *m)
{
    u8 own = Construct_Swing(ConstructOf(m));       // a construct: the same length as the monster's it had
    if (own)
        return own > m->every ? (u8)m->every : own;
    const MobGfx *g = Gfx_Mob(m->species);
    const AnimRange *r = &g->hdr.anims[ANIM_ATTACK];
    u32 n = r->count ? 0 : LUNGE_TICKS;
    for (u8 i = 0; i < r->count; i++)
        n += g->delay[r->first + i];
    if (n > m->every)
        n = m->every;
    return (u8)(n > 255 ? 255 : n < 2 ? 2 : n);
}

// The frame to draw now, and how far the lunge carries it (px, toward its facing)
static u8 SummonFrame(const Summon *m, const MobGfx *g, s32 *lunge)
{
    const AnimRange *r = &g->hdr.anims[ANIM_ATTACK];
    *lunge = 0;
    if (m->swing && r->count) {
        int gone = m->swingLen - m->swing;
        u8 i = 0;
        while (i + 1 < r->count && gone >= g->delay[r->first + i])
            gone -= g->delay[r->first + i++];
        return g->seq[r->first + i];
    }
    if (m->swing) {                                 // out to the blow and back
        int half = m->swingLen / 2, off = m->swing > half ? m->swingLen - m->swing : m->swing;
        *lunge = m->dir * LUNGE_PX * off / (half ? half : 1);
    }
    return g->seq[g->hdr.anims[ANIM_MOVE].first + m->animStep];
}

// ------------------------------------------------------------------ beast summons' AI (skeletons first, then all walking beasts with HP)
// A summon with HP (skills.json summon_hp_pct: the Necromancer's skeletons) that walks:
//  - picks its own foe every SKEL_REPLAN frames: a grounded monster within SKEL_LEASH px of the hero, cheapest by the
//    auto-hunt nav graph's path cost (nav.c), a monster on the hero first, else one already on it;
//  - gets there itself: walks its floor, and takes the nav edges (falls, drops, jumps, ropes) as short hops;
//  - with no foe, comes back to the hero (by the graph too; stranded far off, it re-forms beside them);
//  - takes monsters' blows itself (mob.c Touch / Shockwave on their threat target): SKEL_IFRAMES after each, a miss
//    included. Its HP shows over it (DrawSummonBar).
#define SKEL_REPLAN   15
#define SKEL_LEASH    200
#define SKEL_IFRAMES  60
#define SKEL_STRAND   280               // px from the hero with no way back: it re-forms beside them
#define TANK_REACH    96                // golems: monsters this near the hero (x) are theirs

static void HopTo(Summon *m, s32 x1, s32 y1)
{
    m->hx0 = (s16)m->x; m->hy0 = (s16)m->y; m->hx1 = (s16)x1; m->hy1 = (s16)y1;
    s32 d = abs_s32(x1 - m->x) + abs_s32(y1 - m->y);
    m->hopLen = (u8)(d / 3 < 14 ? 14 : d / 3 > 60 ? 60 : d / 3);
    m->hop = m->hopLen;
}

static void HopStep(Summon *m)
{
    s32 t = m->hopLen - m->hop, n = m->hopLen;            // 0 .. n
    s32 x = m->hx0 + (m->hx1 - m->hx0) * t / n, y = m->hy0 + (m->hy1 - m->hy0) * t / n;
    s32 lift = m->hy1 < m->hy0 ? 14 : 6;                  // up onto a platform: a proper jump
    y -= lift * 4 * t * (n - t) / (n * n);                // an arc over the straight line
    if (m->hx1 != m->hx0)
        m->dir = m->hx1 > m->hx0 ? 1 : -1;
    m->x = x;
    m->y = y;
    if (--m->hop == 0) {
        m->x = m->hx1;
        m->y = m->hy1;
    }
}

// where on segment `seg` a hop along edge E lands
static void EdgeLanding(const NavEdge *E, s32 *lx, s32 *ly)
{
    const NavSeg *S = &gNav.seg[E->to];
    s32 x = E->x + E->dir * 16, lo = S->x0 * 8 + 4, hi = S->x1 * 8 + 4;
    *lx = x < lo ? lo : x > hi ? hi : x;
    *ly = S->row * 8;
}

static int SegOf(s32 x, s32 y)
{
    int s = Nav_SegStanding(x, y);
    return s != NAV_NONE ? s : Nav_SegBelow(x, y - 4);
}

// skills.json summon_ai:
//   SAI_GUARD the cheapest foe by path, monsters on the hero first (the wolf, the dog ...)
//   SAI_DUMB  the nearest by plain distance, nothing else weighed (skeletons; they then stay on it: BeastStep)
//   SAI_PACK  the weakest (least HP) reachable foe: the leader's pick, the herd all on it (PackFoe)
//   SAI_TANK  the monster nearest the hero (golems stand in front of them: BeastStep)
static int PickFoe(const Summon *m, int mySeg, s32 px, s32 py)
{
    u8 ai = Skill_Def(m->skill)->summonAi;
    int best = -1;
    s32 bestC = 0x7FFFFFFF;
    if (mySeg != NAV_NONE)
        Nav_Search(mySeg, m->x);
    for (u32 k = 0; k < gMobCount; k++) {
        const Mob *mb = &gMobs[k];
        if (!Mobs_Alive(k) || gMobStats[mb->species].flier || mb->world || mb->festBoss)
            continue;
        s32 mx = FX_INT(mb->body.x), my = FX_INT(mb->body.y);
        if (abs_s32(mx - px) > SKEL_LEASH || abs_s32(my - py) > SKEL_LEASH * 2 / 3)
            continue;
        int ms = SegOf(mx, my);
        s32 c;
        if (ms != NAV_NONE && ms == mySeg)
            c = abs_s32(mx - m->x) / 2;
        else if (mySeg != NAV_NONE && ms != NAV_NONE && Nav_Cost(ms) != NAV_INF)
            c = Nav_Cost(ms) + 30 + abs_s32(mx - m->x) / 8;
        else if (ai != SAI_TANK)
            continue;                                     // no way there
        else
            c = 0;
        if (ai == SAI_DUMB) {                             // just the closest
            c = abs_s32(mx - m->x) + abs_s32(my - m->y);
        } else if (ai == SAI_PACK) {                      // the weakest: the pack brings it down
            c = c / 4 + (s32)((s64)mb->hp * 100 / (Mob_MaxHp(mb) > 0 ? Mob_MaxHp(mb) : 1));
        } else if (ai == SAI_TANK) {                      // the one closest to the hero
            c = abs_s32(mx - px) + abs_s32(my - py) * 2;
            if (abs_s32(mx - px) > TANK_REACH)
                continue;
        }
        if (ai == SAI_DUMB || ai == SAI_PACK || ai == SAI_TANK) {
            if (c < bestC) { bestC = c; best = (int)k; }
            continue;
        }
        int tg = Mob_TargetOf((int)k);
        if (tg < 0 && mb->aggro)
            c -= 40;                                      // it's after the hero: that one first
        else if (tg == (int)(m - sSummons))
            c -= 25;                                      // it's after me already
        if (k == (u32)m->foe)
            c -= 10;                                      // and don't flit between two
        if (c < bestC) { bestC = c; best = (int)k; }
    }
    return best;
}

// the herd's leader: the first summon of the same skill out (its pick is the herd's)
static int PackLeader(const Summon *m)
{
    for (int k = 0; k < MAX_SUMMONS; k++)
        if (sSummons[k].active && sSummons[k].skill == m->skill && sSummons[k].maxHp)
            return k;
    return -1;
}

static void BeastStep(Summon *m, int i, s32 px, s32 py)
{
    if (m->hop) {
        HopStep(m);
        return;
    }
    u8 ai = Skill_Def(m->skill)->summonAi;
    int mySeg = SegOf(m->x, m->y);
    if (m->replan)
        m->replan--;
    bool lost = m->foe >= 0 && !Mobs_Alive(m->foe);
    if (lost)
        m->foe = -1;
    if (!m->replan || lost) {
        int lead = ai == SAI_PACK ? PackLeader(m) : -1;
        if (lead >= 0 && lead != i)
            m->foe = sSummons[lead].foe;                  // the herd: the leader's
        else if (ai != SAI_DUMB || m->foe < 0)            // skeletons: once on one, it stays on it
            m->foe = (s8)PickFoe(m, mySeg, px, py);
        m->replan = (ai == SAI_PACK ? 8 : SKEL_REPLAN) + (u8)i;   // staggered
        m->edge = -1;
    }
    int t = m->foe;
    s32 tx, ty;
    if (ai == SAI_TANK) {                                 // golems: just in front of the hero, toward the trouble
        s8 side = t >= 0 ? (FX_INT(gMobs[t].body.x) >= px ? 1 : -1) : gPlayer.facing;
        tx = px + side * (24 + (i & 1) * 12);
        ty = py;
        if (t >= 0 && abs_s32(FX_INT(gMobs[t].body.x) - px) < 24 + (i & 1) * 12)
            tx = FX_INT(gMobs[t].body.x);                 // it's on the hero already: onto it
    } else if (t >= 0) {
        tx = FX_INT(gMobs[t].body.x) + ((i % 3) - 1) * (ai == SAI_PACK ? 12 : 10);   // the pack rings it
        ty = FX_INT(gMobs[t].body.y);
    } else {
        tx = px - gPlayer.facing * (24 + i * 16);
        ty = py;
    }
    int ts = SegOf(tx, ty);
    if (ts == NAV_NONE && t < 0)
        ts = Nav_SegBelow(px, py);
    // another floor: the next nav edge (re-searched when it re-plans or has none)
    if (ts != NAV_NONE && mySeg != NAV_NONE && ts != mySeg && Nav_Group(ts) != Nav_Group(mySeg)) {
        if (m->edge < 0 || gNav.edge[m->edge].from != mySeg) {
            Nav_Search(mySeg, m->x);
            m->edge = (s16)Nav_FirstEdge(ts);
        }
        if (m->edge >= 0) {
            const NavEdge *E = &gNav.edge[m->edge];
            s32 dx = E->x - m->x;
            if (abs_s32(dx) <= 2) {
                s32 lx, ly;
                EdgeLanding(E, &lx, &ly);
                HopTo(m, lx, ly);
                m->edge = -1;
                return;
            }
            m->x += dx > 0 ? 1 : -1;
            m->dir = dx > 0 ? 1 : -1;
            s32 f = FloorUnder(m->x, m->y);
            if (f >= 0 && abs_s32(f - m->y) <= 10)
                m->y = f;
            return;
        }
        if (t < 0 && (abs_s32(px - m->x) > SKEL_STRAND || abs_s32(py - m->y) > SKEL_STRAND / 2)) {
            Fx_Spawn(FX_DRAIN, m->x, m->y - 8, false);    // no way back: it re-forms beside the hero
            m->x = px - gPlayer.facing * (24 + i * 16);
            m->y = py;
            Fx_Spawn(FX_DRAIN, m->x, m->y - 8, false);
            return;
        }
    }
    // its own floor: walk to the foe / the spot by the hero, and fight what's in reach
    s32 dx = tx - m->x, dy = ty - m->y;
    bool reach = t >= 0 && abs_s32(FX_INT(gMobs[t].body.x) - m->x) <= m->range + gMobs[t].body.halfW &&
                 abs_s32(dy) < 20;
    if (reach && !m->cd && !m->swing) {
        m->swing = m->swingLen = SwingTicks(m);
        m->cd = m->every;
        m->dir = FX_INT(gMobs[t].body.x) >= m->x ? 1 : -1;
    }
    if (m->swing) {
        m->swing--;
        if (m->swing == m->swingLen / 2 && t >= 0 && Mobs_Alive(t) &&
            abs_s32(FX_INT(gMobs[t].body.x) - m->x) <= m->range + gMobs[t].body.halfW + 16 && abs_s32(dy) < 24) {
            if (!SummonNip(i, t, &m->atk, m->dir)) {
                Mob_SetHitSource(i);
                Mobs_ApplyHit(t, &m->atk, m->dir);
                Mob_SetHitSource(-1);
            }
        }
        return;
    }
    if (!reach && abs_s32(dx) > 2) {
        s32 nx = m->x + (dx > 0 ? 1 : -1);
        s32 f = FloorUnder(nx, m->y);
        if (f >= 0 && abs_s32(f - m->y) <= 10 && BodyFits(nx, f)) {   // walks on; a ledge (a drop, a gap) or a
            m->x = nx;                                                // wall stops it there
            m->y = f;
            if (m->stuck)
                m->stuck--;
        } else if (t < 0 || abs_s32(dx) > m->range + 24)
            m->stuck++;                                   // wants to go on and can't
    }
    if (!BodyFits(m->x, m->y))
        m->stuck += 4;                                    // standing in a wall
    if (m->stuck >= 75) {                                 // stuck: it re-forms on the nearest ground by the hero
        Fx_Spawn(FX_DRAIN, m->x, m->y - 8, false);
        m->x = px - gPlayer.facing * (24 + i * 16);
        GroundSpot(&m->x, &m->y, px, py);
        m->stuck = 0;
        m->edge = -1;
        m->replan = 0;
        Fx_Spawn(FX_DRAIN, m->x, m->y - 8, false);
        return;
    }
    s32 face = reach ? FX_INT(gMobs[t].body.x) - m->x : dx;
    if (face)
        m->dir = face > 0 ? 1 : -1;
}

// ---- for mob.c's threat
bool Skill_SummonTarget(int slot, s32 *x, s32 *y)
{
    if (slot < 0 || slot >= MAX_SUMMONS)
        return false;
    const Summon *m = &sSummons[slot];
    if (!m->active || !m->maxHp || m->hp <= 0)
        return false;
    if (x) *x = m->x;
    if (y) *y = m->y;
    return true;
}

// a monster's blow (dmg) or miss lands on summon slot; nothing while it's in its i-frames. True = it took it.
bool Skill_SummonTakeHit(int slot, s32 dmg, bool miss)
{
    Summon *m = &sSummons[slot];
    if (!Skill_SummonTarget(slot, NULL, NULL) || m->bump)
        return false;
    m->bump = SKEL_IFRAMES;
    if (miss) {
        DmgNum_Spawn(m->x, m->y - 30, 0, DMG_MISS);
        return true;
    }
    if (dmg < 1)
        dmg = 1;
    m->hp -= dmg;
    m->flash = 6;
    DmgNum_Spawn(m->x, m->y - 30, dmg, DMG_TAKEN);
    if (m->hp <= 0) {
        Fx_Spawn(FX_DUST, m->x, m->y - 8, false);         // it falls apart
        m->active = false;
    }
    return true;
}

// threat (mob.c): how much a summon's damage counts, and the threat a golem draws just by standing
// near a monster (every THREAT_TICK)
int Skill_SummonThreatMul(int slot)
{
    if (slot < 0 || slot >= MAX_SUMMONS || !sSummons[slot].active)
        return 3;
    return Skill_Def(sSummons[slot].skill)->summonAi == SAI_TANK ? 6 : 3;
}

s32 Skill_SummonTaunt(int slot, s32 mx, s32 my)
{
    s32 x, y;
    if (!Skill_SummonTarget(slot, &x, &y) || Skill_Def(sSummons[slot].skill)->summonAi != SAI_TANK)
        return 0;
    return abs_s32(mx - x) <= 56 && abs_s32(my - y) <= 32 ? 10 + gPlayer.level * 4 : 0;
}

// the summon with HP overlapping this box, -1 none
int Skill_SummonAt(s32 x0, s32 y0, s32 x1, s32 y1)
{
    for (int k = 0; k < MAX_SUMMONS; k++) {
        const Summon *m = &sSummons[k];
        if (Skill_SummonTarget(k, NULL, NULL) && m->x + 10 >= x0 && m->x - 10 <= x1 && m->y >= y0 && m->y - 22 <= y1)
            return k;
    }
    return -1;
}

static void UpdateSummons(void)
{
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    for (int i = 0; i < MAX_SUMMONS; i++) {
        Summon *m = &sSummons[i];
        if (!m->active)
            continue;
        if (--m->ticks == 0) {
            Fx_Spawn(m->kind == SUMMON_TURRET ? FX_DUST : FX_DRAIN, m->x, m->y - 8, false);
            ConstructEnd(m, false);
            m->active = false;
            continue;
        }
        if (m->cd) m->cd--;
        if (m->flash) m->flash--;
        if (m->kind == SUMMON_ZONE) {               // thorns / rot underfoot: everything on it, every `every`
            if (!m->cd) {
                Mobs_HitBox(m->x - m->range, m->y - 40, m->x + m->range, m->y + 6, m->x, &m->atk, 1, 8, NULL);
                m->cd = m->every;
                m->flash = 6;
                sShow[i].act = 1;
                if (m->atk.hitFx != FX_NONE)        // (QA) each pulse flashes across the zone's width
                    for (int e = -1; e <= 1; e += 2)
                        Fx_Spawn(m->atk.hitFx, m->x + e * m->range * 2 / 3, m->y + 2 - gFxInfo[m->atk.hitFx].h / 2, e < 0);
            }
            continue;
        }
        if (m->kind == SUMMON_TURRET) {
            // monsters bumping into it chip at it (twice a second)
            if (m->bump)
                m->bump--;
            else
                for (u32 k = 0; k < gMobCount; k++) {
                    const Mob *mb = &gMobs[k];
                    if (mb->state >= MS_DIE || mb->totem || !Mobs_Overlaps((int)k, m->x - 10, m->y - 21, m->x + 10, m->y))
                        continue;
                    {                         // the old touch curve (3 + 0.7 L, boss x1.5): the hero's got steeper
                        const MobStats *bs = Mob_StatsAt(mb->species, mb->lv, mb->boss);   // the turret's not
                        s32 chip = 3 + bs->level * 7 / 10;
                        m->hp -= mb->boss ? chip * 3 / 2 : chip;
                    }
                    m->flash = 4;
                    m->bump = 30;
                    break;
                }
            if (m->hp <= 0) {
                Ui_Toast("A turret was wrecked", TC_RED);
                Wreck(m, true);
                continue;
            }
            // overcharge: the Tinkerer standing next to it doubles its rate of fire
            if (m->cd && abs_s32(px - m->x) <= 20 && abs_s32(py - m->y) < 16)
                m->cd--;
            int t = NearestMob(m->x, m->y, m->range, 24);
            if (t >= 0) {
                m->dir = FX_INT(gMobs[t].body.x) > m->x ? 1 : -1;
                if (!m->cd) {
                    // turrets past the first share the work: with n out,
                    // each fires at (100 + TURRET_EXTRA_PCT x (n - 1)) / n % (3 out: 2.2x one turret, not 3x)
                    int n = 0;
                    for (int k = 0; k < MAX_SUMMONS; k++)
                        n += sSummons[k].active && sSummons[k].kind == SUMMON_TURRET && sSummons[k].skill == m->skill;
                    AttackSpec a = m->atk;
                    if (n > 1)
                        a.skillPct = (s16)(a.skillPct * (100 + TURRET_EXTRA_PCT * (n - 1)) / (100 * n));
                    SpawnProj(FX_ARROW, m->x + m->dir * 8, m->y - PROJ_Y, m->dir, 5, m->range, 1, 0, &a);
                    m->cd = m->every;
                    m->flash = 6;
                    sShow[i].act = 1;
                }
            }
            continue;
        }
        if (m->maxHp && m->bump)                    // a skeleton's i-frames after a blow or a miss
            m->bump--;
        if (sShow[i].id && Grounded(m) && sShow[i].age < 4 * CST_SET)
            continue;                               // a golem: it gets up first (walking cut its rise short)
        if (m->maxHp && Grounded(m)) {              // walking beasts with HP: their own AI (BeastStep)
            BeastStep(m, i, px, py);
            goto anim;
        }
        // undead (and flying beasts): drift toward the nearest foe (they float), else trail the player.
        // a grounded beast goes only for grounded foes on its own floor, and walks: its feet stay on the
        // floor under it (it hops up or down to the hero's floor when it trails them)
        bool ground = Grounded(m);
        int t = ground ? NearestMobIf(m->x, m->y, 160, 20, true) : NearestMob(m->x, m->y, 160, 64);
        // (QA) each summon keeps its own spot, by slot: behind the hero 20 px apart (a herd sat on the
        // hero), and on a foe spread 14 px apart and, if they float, staggered up (they piled into one sprite)
        s32 tx = t >= 0 ? FX_INT(gMobs[t].body.x) + ((i % 3) - 1) * 14 : px - gPlayer.facing * (24 + i * 20);
        s32 ty = t >= 0 ? FX_INT(gMobs[t].body.y) - (ground ? 0 : (i & 1) * 12) : py;
        if (ground) {
            s32 f = FloorUnder(m->x, t >= 0 ? m->y : py);
            ty = f >= 0 ? f : ty;
        }
        s32 dx = tx - m->x, dy = ty - m->y;
        bool reach = t >= 0 && abs_s32(dx) <= m->range && abs_s32(dy) < 16;
        s32 face = reach ? FX_INT(gMobs[t].body.x) - m->x : dx;     // in reach it faces the foe, not its spot beside it
        if (reach && !m->cd && !m->swing) {
            m->swing = m->swingLen = SwingTicks(m);
            m->cd = m->every;
            m->dir = face >= 0 ? 1 : -1;
        }
        if (m->swing) {                             // it stands its ground until the swing is done
            m->swing--;
            if (m->swing == m->swingLen / 2) {
                if (t >= 0 && abs_s32(dx) <= m->range + 16 && abs_s32(dy) < 24) {
                    if (!SummonNip(i, t, &m->atk, m->dir)) {
                        Mob_SetHitSource(i);            // threat: this summon's
                        Mobs_ApplyHit(t, &m->atk, m->dir);
                        Mob_SetHitSource(-1);
                    }
                }
                else
                    m->cd = m->swing;               // nothing left there: it may swing again at once
            }
        } else {
            if (!reach && abs_s32(dx) > 2)
                m->x += dx > 0 ? 1 : -1;
            if (face)
                m->dir = face > 0 ? 1 : -1;
        }
        if (dy && ground)                           // walking: onto the floor at once (a step, a drop, a hop up)
            m->y = ty;
        else if (dy)
            m->y += dy > 0 ? 1 : -1;
    anim:;
        if (ConstructOf(m))
            continue;                               // (ConstructDraw)
        const MobGfx *g = Gfx_Mob(m->species);
        const AnimRange *r = &g->hdr.anims[ANIM_MOVE];
        if (++m->animTick >= g->delay[r->first + m->animStep]) {
            m->animTick = 0;
            if (++m->animStep >= r->count)
                m->animStep = 0;
        }
    }
}

static void Regen(void)
{
    Player *p = &gPlayer;
    if (Death_Active())
        return;
    if (++sRegenTick < REGEN_TICKS)
        return;
    sRegenTick = 0;
    s32 hp = 1 + Player_MaxHp() * (2 + gPw[PWX_REGEN]) / 100 + p->stats.v[STAT_HP_REGEN];
    s32 mp = 1 + Player_MaxMp() / 30 + p->stats.v[STAT_MP_REGEN];
    u16 bleed = Talent_DrainPerMille() + Favor_DrainPerMille();     // + a blessing's price (favor.h, Moander's)
    s32 drain = Player_MaxHp() * bleed / 1000;                      // a hidden spec's price (talent.c): no natural
    if (bleed) {                                   // HP regen, and HP bleeds away, never below a
        if (drain < 1)                                              // quarter (potions / skills still heal)
            drain = 1;
        hp = -drain;
    }
    if (hp < 0) {
        s32 floor = Player_MaxHp() / 4;
        if (p->hp > floor)
            p->hp = p->hp + hp < floor ? floor : p->hp + hp;
    } else if (p->hp < Player_MaxHp() && !Ailment_NoRegen()) {   // a boss's rot: none at all
        hp = Ailment_Heal(hp);                                      // rot: halved
        p->hp = p->hp + hp > Player_MaxHp() ? Player_MaxHp() : p->hp + hp;
    }
    if (p->mp < Player_MaxMp())
        p->mp = p->mp + mp > Player_MaxMp() ? Player_MaxMp() : p->mp + mp;
}

void Skill_Update(void)
{
    if (sPolyT)
        sPolyT--;
    sSkFrame++;
    if (sBite.left && --sBite.left == 0)            // the Bite's jaws meet
        BiteSnap();
    BiteUpdate();                                   // the rest of the bite family
    Player *p = &gPlayer;
    bool recalc = false;
    for (u8 i = 0; i < MAX_CLASS_SKILLS; i++) {
        if (p->skillCd[i])
            p->skillCd[i]--;
        if (sStatusLeft[i])
            sStatusLeft[i]--;
        if (p->buffTicks[i] && --p->buffTicks[i] == 0) {
            recalc = true;
            const SkillData *s = Skill_Def(i);
            if (s && VAL(s, shieldPct, LV(i)))
                p->shieldHp = 0;
            if (s && s->form != MOB_NONE)
                Fx_Spawn(FX_DUST, FX_INT(p->body.x), Body_DrawFeet(&p->body) - 8, false);
        }
    }
    if (recalc)
        Player_RecalcStats();
    Regen();
    Pw_Update();                                    // gear powers' timers
    Ailment_Update();                               // the hero's ailments: timers, poison / rot
    Affliction_Update();                            // Wyrm Venom outside towns
    Evolve_Update();
    if (sComboTicks && --sComboTicks == 0)
        sCombo = 0;
    if (sUltFlash) {                                // the ultimate's flash: white, fading out
        sUltFlash--;
        setBrightness(1, sUltFlash * 7 / 28);       // (beta B71: 12/16 white read as a full wash)
    }
    if (sRefunded) {
        sRefunded = false;
        Ui_Toast("Skill points refunded", TC_GOLD);
    }
    UpdateProj();
    UpdateSummons();
    ConstructsTick();
}

s32 Skill_AbsorbShield(s32 dmg)
{
    Player *p = &gPlayer;
    if (p->shieldHp <= 0)
        return dmg;
    s32 a = dmg < p->shieldHp ? dmg : p->shieldHp;
    p->shieldHp -= a;
    if (p->shieldHp <= 0)
        for (u8 i = 0; i < Skill_Count(); i++)      // plating gone: end Armor Up
            if (Skill_Def(i)->shieldPct.lo && p->buffTicks[i])
                p->buffTicks[i] = 1;
    return dmg - a;
}

void Skill_OnMapChange(void)
{
    sBite.left = 0;                                 // a Bite in flight doesn't land on the new map
    memset(sBiteQ, 0, sizeof sBiteQ);               // nor the bite family's
    memset(sBiteCast, 0, sizeof sBiteCast);
    memset(sProj, 0, sizeof sProj);
    memset(sSummons, 0, sizeof sSummons);
    memset(sShow, 0, sizeof sShow);
    memset(&sDrone, 0, sizeof sDrone);
    memset(sStatusLeft, 0, sizeof sStatusLeft);
}

// ------------------------------------------------------------------ draw

// a green bar over each summon with HP (skeletons,
// turrets), in the gadget sprites (OAM_GADGET_FIRST + 1..: no map with summons has gadgets; 100 is the loot room's
// chest, OAM_GADGET_LAST a board's garland). UI palette: 3 outline, 9 green (the pet's dot), 11 the empty part.
#define SBAR_OAM  (OAM_GADGET_FIRST + 1)
#define SBAR_W    14               // was 20 x 4
#define SBAR_H    3
_Static_assert(SBAR_OAM + MAX_SUMMONS - 1 < OAM_GADGET_LAST, "summon bars collide with the garland");
static u16 *sBarGfx[MAX_SUMMONS];
static s8 sBarFill[MAX_SUMMONS];

void Skill_BarsInit(void)
{
    for (int i = 0; i < MAX_SUMMONS; i++) {
        sBarGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_32x8, SpriteColorFormat_16Color);
        sBarFill[i] = -1;
    }
}

static void BarRender(int i, int fill)
{
    u16 buf[64] = { 0 };                        // 32x8 4bpp: 4 tiles of 16 halfwords
    for (int y = 0; y < SBAR_H; y++)
        for (int x = 0; x < SBAR_W; x++) {
            u8 c = (y == 0 || y == SBAR_H - 1 || x == 0 || x == SBAR_W - 1) ? 3 : (x - 1 < fill ? 9 : 11);
            buf[(x / 8) * 16 + y * 2 + (x % 8) / 4] |= (u16)(c << ((x % 4) * 4));
        }
    for (int k = 0; k < 64; k++)
        sBarGfx[i][k] = buf[k];
    sBarFill[i] = (s8)fill;
}

static void DrawSummonBar(int i, const Summon *m, s32 top)
{
    int id = SBAR_OAM + i;
    if (!sBarGfx[i] || !m->active || !m->maxHp || Gadget_Count() || Scene_Active()) {   // not in a cutscene
        if (sBarGfx[i] && !Gadget_Count())
            Gfx_Hide(id);
        return;
    }
    int inner = SBAR_W - 2, fill = m->hp <= 0 ? 0 : (int)(m->hp * inner / m->maxHp);
    if (m->hp > 0 && fill < 1) fill = 1;
    if (fill != sBarFill[i])
        BarRender(i, fill);
    s32 sx, sy;
    bool vis = Gfx_ToScreen(m->x - SBAR_W / 2, top - 4, 32, 8, &sx, &sy);
    oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, SPRITE_PAL_UI, SpriteSize_32x8, SpriteColorFormat_16Color,
           sBarGfx[i], -1, false, !vis, false, false, false);
}

void Skill_Draw(void)
{
    for (int i = 0; i < MAX_PROJ; i++) {
        int id = OAM_PROJ_FIRST + i;
        const Proj *pr = &sProj[i];
        if (!pr->active) {
            Gfx_Hide(id);
            continue;
        }
        u8 frame = gFxInfo[pr->sprite].frames > 1 ? (FX_INT(pr->x) >> 2) % gFxInfo[pr->sprite].frames : 0;
        Fx_DrawAt(id, pr->sprite, frame, FX_INT(pr->x), FX_INT(pr->y), pr->dir < 0);
    }
    DroneDraw();
    for (int i = 0; i < MAX_SUMMONS; i++) {
        int id = OAM_SUMMON_FIRST + i;
        const Summon *m = &sSummons[i];
        if (!m->active || !m->maxHp)
            DrawSummonBar(i, m, 0);                 // (hides it)
        if (!m->active && (sLent & BIT(i) || ConstructDraw(i, false)))
            continue;
        if (!m->active) {
            if (id != Mount_CreatureOam())          // a seated rider's mount borrows a free slot (mount.c)
                Gfx_Hide(id);
            oamMain.oamMemory[id].blendMode = OBJMODE_NORMAL;
            continue;
        }
        bool blink = m->ticks < 120 && (m->ticks & 4);   // about to vanish
        if (m->kind == SUMMON_ZONE) {               // its effect sprite pulsing on the ground
            u8 zf = m->atk.hitFx != FX_NONE ? m->atk.hitFx : FX_POISON;   // (review: % 3 read past a 2-frame effect)
            int zid = id;
            if (ConstructDraw(i, blink)) {          // its machine; the effect that shows the reach beside it
                zid = LendOam();
                if (zid < 0)
                    continue;
            }
            if (zf == FX_DUST || zf == FX_HIT)      // (QA) traps / Aftershock / barricade were a few faint
                zf = FX_AURA_GOLD;                  // dots: a glowing ground line marks them, drawn solid
            Fx_DrawAt(zid, zf, (u8)((m->ticks / 8) % (gFxInfo[zf].frames ? gFxInfo[zf].frames : 1)), m->x,
                      m->y + 2 - gFxInfo[zf].h / 2, false);     // its bottom 2 px into the floor, whatever its size
            oamMain.oamMemory[zid].blendMode = OBJMODE_NORMAL;
            if (blink)
                Gfx_Hide(zid);
            continue;
        }
        if (m->kind == SUMMON_TURRET) {
            if (ConstructDraw(i, blink)) {
                DrawSummonBar(i, m, sShow[i].y - Construct_Top(sShow[i].id) - 2);
                continue;
            }
            DrawSummonBar(i, m, m->y - 20);
            Fx_DrawAt(id, FX_TURRET, m->flash ? 1 : 0, m->x, m->y - 8, m->dir < 0);
            oamMain.oamMemory[id].blendMode = OBJMODE_NORMAL;
            if (blink)
                Gfx_Hide(id);
            continue;
        }
        if (ConstructDraw(i, blink)) {              // a golem
            if (m->maxHp)
                DrawSummonBar(i, m, m->y - Construct_Top(sShow[i].id) - 2);
            continue;
        }
        const MobGfx *g = Gfx_Mob(m->species);
        s32 lunge;
        u8 frame = SummonFrame(m, g, &lunge);
        bool flip = m->dir > 0;
        s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;
        s32 sx, sy, mx = 0, my = 0;
        Gfx_Shift(g, frame, flip, &mx, &my);
        bool vis = Gfx_ToScreen(m->x + lunge - ox + mx, m->y - g->hdr.originY + my, g->hdr.w, g->hdr.h, &sx, &sy);
        oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, Gfx_MobPal(m->species), g->size, SpriteColorFormat_16Color,
               Gfx_MobFrameIf(id, m->species, frame, vis && !blink), -1, false, !vis || blink, flip, false, false);
        oamMain.oamMemory[id].blendMode = m->kind == SUMMON_BEAST ? OBJMODE_NORMAL : OBJMODE_BLENDED;   // ghostly / a beast
        if (m->maxHp)
            DrawSummonBar(i, m, m->y - g->hdr.originY + (g->hdr.h - (s32)Mob_StatsAt(m->species, 0, false)->h) / 2 + 2);
    }
    LendDone();
}
