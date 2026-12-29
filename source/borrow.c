// Borrowed Techniques: see borrow.h
#include "borrow.h"

#include <stdio.h>
#include <string.h>

#include "player.h"
#include "save.h"
#include "skill.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"

#define NO_SKILL 0xFFFF
#define MOD_MAX 8

static const u16 kSlotSkill[BORROW_SLOTS] = { SKILL_BORROWED_1, SKILL_BORROWED_2, SKILL_BORROWED_3 };
static u16 sPick[BORROW_SLOTS] = { NO_SKILL, NO_SKILL, NO_SKILL };
static SkillData sCopy[BORROW_SLOTS];
static SkillMod sMods[BORROW_SLOTS][MOD_MAX];
static u8 sIdx[BORROW_SLOTS] = { 0xFF, 0xFF, 0xFF };    // each slot's class skill index (the Beginner's list)
static bool sAny;

static u8 SlotIndex(u8 slot)
{
    const ClassData *c = &gClasses[CLASS_BEGINNER];
    for (u8 i = 0; i < c->skillCount; i++)
        if (c->skills[i] == kSlotSkill[slot])
            return i;
    return 0xFF;
}

static void Freeze(LvScale *v, u8 lv, u8 max, int pct)
{
    s32 x = Skill_Val(v, lv, max) * pct / 100;
    v->lo = v->hi = (s16)x;
}

void Borrow_Rebuild(void)
{
    sAny = false;
    for (u8 k = 0; k < BORROW_SLOTS; k++) {
        sIdx[k] = SlotIndex(k);
        if (sPick[k] == NO_SKILL || sIdx[k] == 0xFF)
            continue;
        const SkillData *src = &gSkills[sPick[k]], *slot = &gSkills[kSlotSkill[k]];
        SkillData *d = &sCopy[k];
        *d = *src;
        u8 max = src->maxLevel, lv = (u8)((max + 1) / 2);
        LvScale *all[] = { &d->mp, &d->cooldownDs, &d->targets, &d->rangePx, &d->critBonus, &d->lifesteal,
                           &d->chargePx, &d->explodePx, &d->pierce, &d->statusChance, &d->statusDs, &d->statusPower,
                           &d->durationDs, &d->shieldPct, &d->count, &d->everyDs, &d->channelDs, &d->guardPct,
                           &d->cheatPct, &d->bossCapPct, &d->killHealPct, &d->summonHpPct, &d->empowerDmg,
                           &d->empowerSteal };
        for (unsigned f = 0; f < sizeof all / sizeof all[0]; f++)
            Freeze(all[f], lv, max, 100);
        Freeze(&d->damagePct, lv, max, BORROW_DMG_PCT);
        if (d->targets.lo > BORROW_TARGETS_MAX)
            d->targets.lo = d->targets.hi = BORROW_TARGETS_MAX;
        u8 mc = src->modCount < MOD_MAX ? src->modCount : MOD_MAX;
        for (u8 m = 0; m < mc; m++) {
            sMods[k][m] = src->mods[m];
            if (!src->mods[m].life)
                sMods[k][m].lo = sMods[k][m].hi =
                    (s16)Skill_Val(&(LvScale){ src->mods[m].lo, src->mods[m].hi }, lv, max);
        }
        d->mods = sMods[k];
        d->modCount = mc;
        d->maxLevel = 1;                            // frozen: every value is its level-`lv` one
        d->classId = CLASS_BEGINNER;
        d->spec = 0xFF;
        d->reqSkill = NO_SKILL;
        d->reqLv = 0;
        d->treeRow = slot->treeRow;
        d->treeCol = slot->treeCol;
        d->weaponMask = 0;
        sAny = true;
    }
}

void Borrow_Reset(void)
{
    for (u8 k = 0; k < BORROW_SLOTS; k++)
        sPick[k] = NO_SKILL;
    sAny = false;
}

const SkillData *Borrow_Def(u8 idx)
{
    if (!sAny || gPlayer.classId != CLASS_BEGINNER)
        return NULL;
    for (u8 k = 0; k < BORROW_SLOTS; k++)
        if (sIdx[k] == idx && sPick[k] != NO_SKILL)
            return &sCopy[k];
    return NULL;
}

const SkillData *Borrow_ForSlotSkill(u16 slotSkill)
{
    for (u8 k = 0; k < BORROW_SLOTS; k++)
        if (kSlotSkill[k] == slotSkill)
            return sIdx[k] != 0xFF ? Borrow_Def(sIdx[k]) : NULL;
    return NULL;
}

u16 Skill_IdAt(u8 idx)
{
    if (Borrow_Def(idx))
        for (u8 k = 0; k < BORROW_SLOTS; k++)
            if (sIdx[k] == idx)
                return sPick[k];
    return gClasses[gPlayer.classId].skills[idx];
}

u16 Skill_IdOf(const SkillData *s)
{
    for (u8 k = 0; k < BORROW_SLOTS; k++)
        if (s == &sCopy[k])
            return sPick[k];
    return (u16)(s - gSkills);
}

static bool Borrowable(const SkillData *s)
{
    if (s->classId == CLASS_BEGINNER || (s->kind != SK_ATTACK && s->kind != SK_BUFF && s->kind != SK_SUMMON))
        return false;
    if (s->shape == SHAPE_MAP || s->form != MOB_NONE || (s->flags & (SKF_FORMONLY | SKF_SHIELD | SKF_SHINY)))
        return false;
    if (s->ammoCost || s->ammoCount || s->finisherPct || s->armorPct || s->evaPct || s->critPct ||
        s->summon == SUMMON_BEAST)                  // (nor an AVOID / crit-scaled one)
        return false;
    return s->spec == 0xFF || gSpecs[s->spec].kind == 0;
}

s8 Borrow_SlotFor(u16 id)
{
    if (id >= SKILL_COUNT || !Borrowable(&gSkills[id]))
        return -1;
    const SkillData *s = &gSkills[id];
    if (s->spec == 0xFF)
        return s->treeRow <= 4 ? 0 : -1;
    return s->treeRow <= 2 ? 1 : s->treeRow <= 6 ? 2 : -1;     // its first row; its later actives
}

u16 Borrow_Picked(u8 slot) { return slot < BORROW_SLOTS ? sPick[slot] : NO_SKILL; }

u32 Borrow_SwapCost(u8 slot)
{
    return slot < BORROW_SLOTS && sPick[slot] != NO_SKILL ? (u32)gPlayer.level * BORROW_SWAP_PER_LV : 0;
}

static const char *const kRoman[BORROW_SLOTS] = { "I", "II", "III" };

const char *Borrow_Why(u16 id, char *buf, size_t n)
{
    s8 k = Borrow_SlotFor(id);
    if (gPlayer.classId != CLASS_BEGINNER)
        return "Another class's";
    if (k < 0)
        return "Can't be borrowed";
    const SkillData *slot = &gSkills[kSlotSkill[k]];
    if (gPlayer.level < Skill_TierLevel(slot->treeRow)) {
        snprintf(buf, n, "Borrow %s: Lv %u", kRoman[k], Skill_TierLevel(slot->treeRow));
        return buf;
    }
    if (sIdx[k] == 0xFF || !gPlayer.skillLv[sIdx[k]]) {
        snprintf(buf, n, "Needs Borrowed Technique %s", kRoman[k]);
        return buf;
    }
    if (sPick[k] == id)
        return "Borrowed";
    if (Borrow_SwapCost((u8)k) > gPlayer.meso) {
        snprintf(buf, n, "Swap: %lu meso", (unsigned long)Borrow_SwapCost((u8)k));
        return buf;
    }
    return NULL;
}

bool Borrow_Pick(u16 id)
{
    char why[40];
    const char *no = Borrow_Why(id, why, sizeof why);
    if (no) {
        Ui_Toast(no, TC_RED);
        return false;
    }
    u8 k = (u8)Borrow_SlotFor(id);
    gPlayer.meso -= Borrow_SwapCost(k);
    u8 idx = sIdx[k];
    gPlayer.skillCd[idx] = 0;
    gPlayer.buffTicks[idx] = 0;                     // the old one's buff ends
    sPick[k] = id;
    Borrow_Rebuild();
    Skill_AutoBind(idx);
    Player_RecalcStats();
    Save_RequestSoon();
    char b[48];
    snprintf(b, sizeof b, "Borrowed: %s", gSkills[id].name);
    Ui_Toast(b, TC_GREEN);
    return true;
}

void Borrow_Save(u32 out[4])
{
    for (u8 k = 0; k < 4; k++)
        out[k] = k < BORROW_SLOTS && sPick[k] != NO_SKILL ? gSkillHash[sPick[k]] : 0;
}

void Borrow_Load(const u32 in[4])
{
    for (u8 k = 0; k < BORROW_SLOTS; k++) {
        sPick[k] = NO_SKILL;
        for (u16 j = 0; in[k] && j < SKILL_COUNT; j++)
            if (gSkillHash[j] == in[k] && Borrow_SlotFor(j) == (s8)k)
                sPick[k] = j;
    }
    Borrow_Rebuild();
}

bool Borrow_Origin(u16 slotSkill, char *buf, size_t n)
{
    for (u8 k = 0; k < BORROW_SLOTS; k++)
        if (kSlotSkill[k] == slotSkill && Borrow_ForSlotSkill(slotSkill)) {
            const SkillData *s = &gSkills[sPick[k]];
            snprintf(buf, n, "%s Lv %u", s->spec != 0xFF ? gSpecs[s->spec].name : gClasses[s->classId].name,
                     (s->maxLevel + 1) / 2);
            return true;
        }
    return false;
}
