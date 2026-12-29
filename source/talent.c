#include "talent.h"
#include "borrow.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "calendar.h"
#include "grist.h"
#include "inventory.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "skill.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

_Static_assert(WEB_NODE_COUNT < WEB_NONE, "web node indices are u16");

static u8 sRank[WEB_NODE_COUNT];        // talent / stat / keystone nodes (skills keep their level in gPlayer)

static const WebNode *N(u16 n) { return &gWebNodes[n]; }
static bool IsSkill(u16 n) { return N(n)->kind == WEB_SKILL; }
// Grist skills: bought from Bouffon (ui_shop.c), ranks in gGristRank; anyone's, never a talent point
static bool IsGrist(u16 n) { return N(n)->kind == WEB_GRIST; }

u8 Talent_Points(void)
{
    // none before Lv 20, where the branches' first skills open; from Lv 20 the same count as
    // before (6 at Lv 20: the points of Lv 10-19 arrive together), so every hero at Lv 20+ has what they had
    if (gPlayer.classId == CLASS_BEGINNER || gPlayer.level < TALENT_FIRST_LEVEL)
        return 0;
    // 1 at Lv 20, one
    // every 2 levels, plus one extra every 10 levels until Lv 70, where it meets the old count ((L - 8) / 2) again.
    // A save over the new count keeps its talents (Talent_Apply doesn't check); Talent_Left is 0 until it catches up.
    int L = gPlayer.level, extra = (L - 20) / 10;
    int p = (L - 18) / 2 + (extra < 5 ? extra : 5);
    return (u8)(p > TALENT_POINTS_MAX ? TALENT_POINTS_MAX : p);
}

u8 Talent_Spent(void)
{
    int s = 0;
    for (int i = 0; i < WEB_NODE_COUNT; i++)
        s += sRank[i];
    for (u8 i = 0; i < Skill_Count(); i++)          // a subclass's skills: a talent point a level
        if (Skill_Def(i)->spec != 0xFF)
            s += gPlayer.skillLv[i];
    return (u8)(s > 255 ? 255 : s);
}

u8 Talent_Left(void) { return Talent_Points() > Talent_Spent() ? Talent_Points() - Talent_Spent() : 0; }

// (review) cached: Skill_Check asks it several times per skill, auto-hunt checks every skill every frame
// (a 462-node scan each time). Every write to sRank below calls SpecDirty(); a class change misses the cache.
static u8 sSpecCache = 0xFE, sSpecCacheCls;
static void SpecDirty(void) { sSpecCache = 0xFE; }

u8 Talent_SpecIdx(void)
{
    if (sSpecCache != 0xFE && sSpecCacheCls == gPlayer.classId)
        return sSpecCache;
    u8 sp = 0xFF;
    for (u16 n = 0; n < WEB_NODE_COUNT && sp == 0xFF; n++)
        if (sRank[n] && !IsSkill(n) && N(n)->spec != 0xFF && N(n)->cls == gPlayer.classId)
            sp = N(n)->spec;
    sSpecCacheCls = gPlayer.classId;
    sSpecCache = sp;
    return sp;
}

u8 Talent_SpecRules(void)
{
    u8 s = Talent_SpecIdx();
    return s != 0xFF ? gSpecs[s].rules : 0;
}

bool Talent_SpecGrants(u8 weaponType)      // the subclass's weapon families: held even off-class
{
    u8 s = Talent_SpecIdx();
    return s != 0xFF && (gSpecs[s].weaponMask & BIT(weaponType));
}

bool Talent_WeaponOk(u16 item)
{
    u8 s = Talent_SpecIdx();
    if (s == 0xFF || item == ITEM_NONE)
        return true;
    const ItemData *it = &gItems[item];
    if (it->slot == SLOT_SHIELD && (gSpecs[s].rules & SPEC_NO_SHIELD))
        return false;
    if (it->slot == SLOT_WEAPON && gSpecs[s].weaponMask && !(gSpecs[s].weaponMask & BIT(it->weaponType)))
        return false;
    return true;
}

bool Web_IsHub(u16 n)                   // a subclass's first node (or its dark-core gate): shows its icon
{
    return n < WEB_NODE_COUNT && N(n)->kind == WEB_STAT && N(n)->spec != 0xFF && N(n)->name;
}

bool Web_OtherSpec(u16 n)               // a node of a subclass the hero didn't pick (drawn dim)
{
    u8 my = Talent_SpecIdx();
    return n < WEB_NODE_COUNT && my != 0xFF && N(n)->spec != 0xFF && N(n)->spec != my && N(n)->cls == gPlayer.classId;
}

u16 Web_Start(void)
{
    for (u16 n = 0; n < WEB_NODE_COUNT; n++)
        if (N(n)->kind == WEB_START && N(n)->cls == gPlayer.classId)
            return n;
    return WEB_NONE;
}

bool Web_Mine(u16 n)
{
    if (n < WEB_NODE_COUNT && IsGrist(n))
        return true;
    return n < WEB_NODE_COUNT && (N(n)->cls == gPlayer.classId || (N(n)->cls == WEB_ANYONE && gPlayer.classId != CLASS_BEGINNER));
}

u8 Web_SkillIndex(u16 n)
{
    return n < WEB_NODE_COUNT && IsSkill(n) ? Skill_IndexOf(N(n)->ref) : 0xFF;
}

u8 Web_Rank(u16 n)
{
    if (n >= WEB_NODE_COUNT)
        return 0;
    if (IsSkill(n)) {
        u8 i = Web_SkillIndex(n);
        return i == 0xFF ? 0 : gPlayer.skillLv[i];
    }
    if (IsGrist(n))
        return gGristRank[N(n)->ref];
    return sRank[n];
}

bool Web_Have(u16 n)
{
    if (n >= WEB_NODE_COUNT || !Web_Mine(n))
        return false;
    return N(n)->kind == WEB_START || Web_Rank(n) > 0;
}

bool Web_Veiled(u16 n)
{
    if (n >= WEB_NODE_COUNT || N(n)->veil == 0xFF || sRank[n] || IsGrist(n))
        return false;
    return !(Quest_Flag(N(n)->veil) && Talent_Points() >= TALENT_REVEAL_POINTS);
}

bool Web_Linked(u16 n)
{
    const WebNode *w = N(n);
    for (int k = 0; k < w->linkCount; k++)
        if (Web_Have(gWebLinks[w->linkFirst + k]))
            return true;
    return false;
}

const char *Web_Why(u16 n, char *buf, size_t sz)
{
    if (n >= WEB_NODE_COUNT)
        return "";
    const WebNode *w = N(n);
    if (w->kind == WEB_START)
        return w->cls == gPlayer.classId ? "Your start" : "Another class's start";
    if (!Web_Mine(n))
        return "Another class's";
    if (IsGrist(n))                         // never learned here: Bouffon sells the ranks
        return gGristRank[w->ref] >= Web_MaxRank(n) ? "Mastered" : "More from Bouffon";
    if (Web_Veiled(n))                      // (a hidden subclass's skills too: no name until it shows)
        return "???";
    if (IsSkill(n)) {
        u8 i = Web_SkillIndex(n);
        if (i == 0xFF)
            return "Another class's";
        if (Web_OtherSpec(n) && Skill_Granted(i)) {     // worn gear grants it: "+N" from another branch
            return "Granted by gear";             // (its level: the card's "Lv 0/5 (+N)")
        }
        if (Web_OtherSpec(n))
            return "Not your subclass";
        if (gPlayer.skillLv[i] >= Skill_Def(i)->maxLevel)
            return "Mastered";
        if (w->spec != 0xFF && Talent_SpecIdx() == 0xFF) {
            snprintf(buf, sz, "Pick %s first", gSpecs[w->spec].name);
            return buf;
        }
        const char *lock = Skill_Locked(i, buf, sz);
        if (lock)
            return lock;
        if (w->spec != 0xFF) {                  // a subclass's skill: talent points, along the branch
            if (!gPlayer.skillLv[i] && !Web_Linked(n))
                return "Not connected yet";
            return Talent_Left() ? NULL : "No talent points left";
        }
        return Skill_SpFree() ? NULL : "No skill points left";
    }
    {                                       // one subclass: the other branches wait for a talent reset
        u8 my = Talent_SpecIdx();
        if (w->spec != 0xFF && my != 0xFF && w->spec != my && w->cls == gPlayer.classId)
            return "Not your subclass";
    }
    if (sRank[n] >= w->maxRank)
        return "Mastered";
    if (!Web_Linked(n))
        return "Not connected yet";
    if (!Talent_Left())
        return Talent_Points() ? "No talent points left" : "From Lv 20";
    return NULL;
}

// A subclass taken (a point in its branch, or a loadout's talents): a subclass with its own shape ends the class's
// shape-shift, and what it can't hold goes in the bag
static u32 SpecTookOver(u8 spec)              // the slots it emptied
{
    u32 off = 0;
    for (u8 i = 0; i < Skill_Count(); i++) {
        const SkillData *f = Skill_Def(i);
        if (f->kind == SK_BUFF && f->form != MOB_NONE && f->spec == 0xFF && gPlayer.buffTicks[i])
            for (u8 j = 0; j < Skill_Count(); j++)
                if (Skill_Def(j)->spec == spec && Skill_Def(j)->kind == SK_BUFF && Skill_Def(j)->form != MOB_NONE)
                    gPlayer.buffTicks[i] = 0;
    }
    for (u8 sl = 0; sl < SLOT_COUNT; sl++)
        if (gPlayer.equip[sl] != ITEM_NONE && !Talent_WeaponOk(gPlayer.equip[sl])) {
            ItemEnh e;
            u16 it = Player_TakeOffEnh(sl, false, &e);
            if (Inv_AddEquip(it, &e) < 0)
                Player_RestoreWorn(sl, it, &e, false);   // (no room: it stays on)
            else {
                Ui_Toast("The subclass can't use it: in the bag", TC_GOLD);
                off |= BIT(sl);
            }
        }
    return off;
}

u32 Talent_SettleGear(void)
{
    u8 sp = Talent_SpecIdx();
    return sp != 0xFF ? SpecTookOver(sp) : 0;
}

bool Web_Learn(u16 n)
{
    char why[40];
    const char *no = Web_Why(n, why, sizeof why);
    if (no) {
        Ui_Toast(no, TC_RED);
        return false;
    }
    if (IsSkill(n)) {
        if (!Skill_LevelUp(Web_SkillIndex(n)))
            return false;
    } else {
        bool picked = Talent_SpecIdx() == 0xFF && N(n)->spec != 0xFF;
        sRank[n]++;
        SpecDirty();
        if (picked)
            SpecTookOver(N(n)->spec);
        Player_RecalcStats();
    }
    Save_RequestSoon();
    char b[48];
    snprintf(b, sizeof b, "%s %u/%u", Web_Name(n), Web_Rank(n), IsSkill(n) ? Skill_Def(Web_SkillIndex(n))->maxLevel : N(n)->maxRank);
    Ui_Toast(b, N(n)->veil != 0xFF ? TC_EPIC : TC_GREEN);
    return true;
}

const char *Web_Name(u16 n)
{
    const WebNode *w = N(n);
    if (Web_Veiled(n))
        return "???";
    if (w->name)
        return w->name;
    if (IsSkill(n)) {
        const SkillData *b = Borrow_ForSlotSkill(w->ref);   // a borrowed technique: the skill it holds
        return b ? b->name : gSkills[w->ref].name;
    }
    if (IsGrist(n))
        return gGristUpgrades[w->ref].name;
    if (w->ref != 0xFFFF)
        return gTalents[w->ref].name;
    return gStatLabel[w->mod.stat];
}

bool Web_Unbought(u16 n) { return n < WEB_NODE_COUNT && IsGrist(n) && !gGristRank[N(n)->ref]; }

u8 Web_MaxRank(u16 n)
{
    if (IsSkill(n))
        return Skill_Def(Web_SkillIndex(n)) ? Skill_Def(Web_SkillIndex(n))->maxLevel : N(n)->maxRank;
    return IsGrist(n) ? gGristUpgrades[N(n)->ref].maxRank : N(n)->maxRank;
}

u16 Web_Icon(u16 n)
{
    const WebNode *w = N(n);
    if (Web_IsHub(n))
        return gSpecs[w->spec].icon;
    const SkillData *b = IsSkill(n) ? Borrow_ForSlotSkill(w->ref) : NULL;
    return b ? b->icon : IsSkill(n) ? gSkills[w->ref].icon : w->icon;
}

// The skills-and-subclass reset's price: meso a hero level
// by the hero's level band, times the step of the resets made lately (WoW's rising respec fee). Each reset moves one
// step up; each new week (Cal_Week) one back down. Retune here: one table each.
// The first reset is about 15-35 minutes of a band's farming (net an hour: Lv 30
// 10.5K of 31K/h, Lv 50 17.5K of 71K/h, Lv 65 22.8K of 47K/h (the tight band), Lv 85 38K of 109K/h, Lv 115 69K of 113K/h).
static const struct { u8 lv; u16 perLv; } kRespecBand[] = {
    {   0,  250 },              // the old price (skills 150 + talents 100 a level)
    {  30,  350 },
    {  80,  450 },
    { 100,  600 },
};
static const u8 kRespecStep[] = { 1, 2, 4, 6, 8, 10 };
#define RESPEC_SKILL_PCT 60     // the share the class's skills take (Skill_RespecCost); the talents the rest
static u8 sRespecUses;
static u32 sRespecWeek;

static void RespecDecay(void)
{
    u32 w = Cal_Week((u32)time(NULL));
    if (w <= sRespecWeek)
        return;
    u32 d = w - sRespecWeek;
    sRespecUses = d >= sRespecUses ? 0 : (u8)(sRespecUses - d);
    sRespecWeek = w;
}

u32 Talent_RespecFull(void)
{
    u32 per = kRespecBand[0].perLv;
    for (u32 i = 0; i < sizeof kRespecBand / sizeof *kRespecBand; i++)
        if (gPlayer.level >= kRespecBand[i].lv)
            per = kRespecBand[i].perLv;
    return (u32)gPlayer.level * per * Talent_RespecStep();
}

u8 Talent_RespecStep(void)
{
    RespecDecay();
    u8 n = (u8)(sizeof kRespecStep / sizeof *kRespecStep);
    return kRespecStep[sRespecUses < n ? sRespecUses : n - 1];
}

void Talent_RespecCounted(void)
{
    RespecDecay();
    if (sRespecUses < 255)
        sRespecUses++;
    Save_RequestSoon();
}

void Talent_RespecGet(u8 *uses, u32 *week) { *uses = sRespecUses; *week = sRespecWeek; }
void Talent_RespecSet(u8 uses, u32 week) { sRespecUses = uses; sRespecWeek = week; }

u32 Talent_RespecCost(void) { return Talent_Spent() ? Talent_RespecFull() * (100 - RESPEC_SKILL_PCT) / 100 : 0; }

bool Talent_Reset(void)
{
    u32 cost = Talent_RespecCost();
    if (!cost)
        return false;
    if (cost > gPlayer.meso) {
        Ui_Toast("Not enough meso to reset", TC_RED);
        return false;
    }
    gPlayer.meso -= cost;
    memset(sRank, 0, sizeof sRank);
    SpecDirty();
    for (u8 i = 0; i < Skill_Count(); i++)  // the subclass's own skills go too: their SP come back
        if (Skill_Def(i)->spec != 0xFF) {
            gPlayer.skillLv[i] = 0;
            gPlayer.buffTicks[i] = 0;       // (review) a running form / buff of it ends (Cat Form stayed on at Lv 0)
        }
    Player_RecalcStats();
    Save_RequestSoon();
    Ui_Toast("Talent points back", TC_GOLD);
    return true;
}

void Talent_ResetForClass(void) { memset(sRank, 0, sizeof sRank); SpecDirty(); }

static s32 Ranked(u16 n, const StatMod *m) { return (s32)m->value * sRank[n]; }

void Talent_AddMods(StatBlock *s)
{
    for (u16 n = 0; n < WEB_NODE_COUNT; n++) {
        if (!sRank[n] || !Web_Mine(n))
            continue;
        const WebNode *w = N(n);
        if (w->ref == 0xFFFF) {
            s->v[w->mod.stat] += Ranked(n, &w->mod);
            continue;
        }
        const TalentDef *t = &gTalents[w->ref];
        for (u8 m = 0; m < t->modCount; m++)
            s->v[t->mods[m].stat] += Ranked(n, &t->mods[m]);
        for (u8 m = 0; m < t->badCount; m++)
            s->v[t->bad[m].stat] += Ranked(n, &t->bad[m]);
    }
}

u16 Talent_DrainPerMille(void)
{
    u16 d = 0;
    for (u16 n = 0; n < WEB_NODE_COUNT; n++)
        if (sRank[n] && Web_Mine(n) && N(n)->ref != 0xFFFF && N(n)->kind != WEB_SKILL)
            d += gTalents[N(n)->ref].drain * sRank[n];
    return d;
}

void Talent_Capture(WebSave out[WEB_SAVE_MAX])
{
    memset(out, 0, sizeof(WebSave) * WEB_SAVE_MAX);
    int k = 0;
    for (u16 n = 0; n < WEB_NODE_COUNT && k < WEB_SAVE_MAX; n++)
        if (sRank[n])
            out[k++] = (WebSave){ N(n)->hash, sRank[n], { 0 } };
    for (u16 n = 0; n < WEB_NODE_COUNT && k < WEB_SAVE_MAX; n++)   // + a subclass's skills' levels
        if (IsSkill(n) && N(n)->spec != 0xFF && Web_Rank(n))
            out[k++] = (WebSave){ N(n)->hash, Web_Rank(n), { !Skill_AutoOn(Web_SkillIndex(n)) } };   // (_p[0]: Talent_AutoLoad)
}

// a load: the subclass skills auto-hunt leaves alone (skill.h Skill_AutoOn). Not part of a loadout's talents
void Talent_AutoLoad(const WebSave in[WEB_SAVE_MAX])
{
    for (int k = 0; k < WEB_SAVE_MAX && in[k].hash; k++)
        for (u16 n = 0; in[k]._p[0] && n < WEB_NODE_COUNT; n++)
            if (N(n)->hash == in[k].hash && Web_SkillIndex(n) != 0xFF) {
                gPlayer.autoOff |= 1ull << Web_SkillIndex(n);
                break;
            }
}

void Talent_Apply(const WebSave in[WEB_SAVE_MAX])
{
    Talent_ResetForClass();
    for (int k = 0; k < WEB_SAVE_MAX && in[k].hash; k++)
        for (u16 n = 0; n < WEB_NODE_COUNT; n++)
            if (N(n)->hash == in[k].hash && IsSkill(n) && N(n)->spec != 0xFF) {
                u8 i = Web_SkillIndex(n);           // a subclass's skill
                if (i != 0xFF)
                    gPlayer.skillLv[i] = in[k].rank <= Skill_Def(i)->maxLevel ? in[k].rank : Skill_Def(i)->maxLevel;
                break;
            } else if (N(n)->hash == in[k].hash && !IsSkill(n) && N(n)->kind != WEB_START) {
                sRank[n] = in[k].rank <= N(n)->maxRank ? in[k].rank : N(n)->maxRank;
                break;
            }
    SpecDirty();
}

// ------------------------------------------------------------------ loadouts

static bool SnapHas(const WebSave *in, int n, u32 hash, u8 rank)
{
    for (int k = 0; k < n && in[k].hash; k++)
        if (in[k].hash == hash)
            return in[k].rank == rank;
    return false;
}

bool Talent_Same(const WebSave *in, int n)
{
    static WebSave cur[WEB_SAVE_MAX];
    Talent_Capture(cur);
    int a = 0, b = 0;
    for (; a < WEB_SAVE_MAX && cur[a].hash; a++)
        if (!SnapHas(in, n, cur[a].hash, cur[a].rank))
            return false;
    for (; b < n && in[b].hash; b++)
        ;
    return a == b;
}

u8 Talent_SnapSpec(const WebSave *in, int n)
{
    for (int k = 0; k < n && in[k].hash; k++)
        for (u16 i = 0; i < WEB_NODE_COUNT; i++)
            if (N(i)->hash == in[k].hash) {
                if (N(i)->spec != 0xFF && N(i)->cls == gPlayer.classId)
                    return N(i)->spec;
                break;
            }
    return 0xFF;
}

void Talent_Stash(u8 *out) { memcpy(out, sRank, sizeof sRank); }
void Talent_Unstash(const u8 *in) { memcpy(sRank, in, sizeof sRank); SpecDirty(); }

bool Talent_Switch(const WebSave *in, int n)
{
    memset(sRank, 0, sizeof sRank);
    for (u8 i = 0; i < Skill_Count(); i++)
        if (Skill_Def(i)->spec != 0xFF)
            gPlayer.skillLv[i] = 0;
    for (int k = 0; k < n && in[k].hash; k++)
        for (u16 i = 0; i < WEB_NODE_COUNT; i++) {
            if (N(i)->hash != in[k].hash)
                continue;
            if (!Web_Mine(i) || N(i)->kind == WEB_START || IsGrist(i))
                break;
            if (IsSkill(i)) {
                u8 s = Web_SkillIndex(i);
                if (s != 0xFF && Skill_Def(s)->spec != 0xFF)
                    gPlayer.skillLv[s] = in[k].rank <= Skill_Def(s)->maxLevel ? in[k].rank : Skill_Def(s)->maxLevel;
            } else {
                sRank[i] = in[k].rank <= N(i)->maxRank ? in[k].rank : N(i)->maxRank;
            }
            break;
        }
    SpecDirty();
    bool ok = Talent_Spent() <= Talent_Points();
    if (!ok) {                                       // (more points than this level gives: all of them free)
        memset(sRank, 0, sizeof sRank);
        for (u8 i = 0; i < Skill_Count(); i++)
            if (Skill_Def(i)->spec != 0xFF)
                gPlayer.skillLv[i] = 0;
        SpecDirty();
    }
    for (u8 i = 0; i < Skill_Count(); i++)           // a subclass skill gone: its buff / form ends
        if (Skill_Def(i)->spec != 0xFF && !gPlayer.skillLv[i])
            gPlayer.buffTicks[i] = 0;
    Player_RecalcStats();
    return ok;
}
