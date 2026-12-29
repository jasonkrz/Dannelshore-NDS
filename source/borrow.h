// Borrowed Techniques.
//
// The Beginner's tree has three slot skills (content/skills.json borrowed_1..3, rows 5-7: Lv 20, 35, 50). Learned,
// each holds one skill picked on the skill web from another class's tree (the card's Borrow button):
//   I    a class's own active skill, tree rows 0-4;
//   II   a subclass's first-row active skill (row 2);
//   III  a subclass's later, stronger actives (rows 4-6).
// A borrowed skill works at half its max level (rounded up), frozen (gear "+N" doesn't lift it), with
// BORROW_DMG_PCT % of its damage, on at most BORROW_TARGETS_MAX foes. Not borrowable: passives, hearths, map-wide ultimates, shape-shifts and form-only
// skills, shield skills, ammunition skills, combo finishers, DEF-scaled hits (the Armorer's), beast summons, the god-touched subclasses' skills.
// The first pick in a slot is free; swapping costs BORROW_SWAP_PER_LV meso a hero level. A class change clears
// them (the slots are Beginner skills). Saved in SaveData.borrowed (v71, key hashes).
#pragma once
#include <nds.h>
#include "data_types.h"

#define BORROW_SLOTS 3
#define BORROW_DMG_PCT 65
#define BORROW_TARGETS_MAX 5
#define BORROW_SWAP_PER_LV 200

void Borrow_Reset(void);                        // no picks (a class change, a new hero)
void Borrow_Rebuild(void);                      // the frozen copies, after picks or a load change
const SkillData *Borrow_Def(u8 idx);            // class skill idx: its borrowed skill's frozen copy, or NULL
const SkillData *Borrow_ForSlotSkill(u16 slotSkill);   // the same, by the slot skill's SkillId
u16 Skill_IdAt(u8 idx);                         // the SkillId behind class skill idx (a borrowed one's own)
u16 Skill_IdOf(const SkillData *s);             // a SkillData's id (a frozen copy: its source skill)
s8 Borrow_SlotFor(u16 skillId);                 // which slot would hold this skill (0-2), -1 none
const char *Borrow_Why(u16 skillId, char *buf, size_t n);   // NULL: borrowable now; else why not
bool Borrow_Pick(u16 skillId);
u32 Borrow_SwapCost(u8 slot);                   // 0: the slot is empty (free)
u16 Borrow_Picked(u8 slot);                     // SkillId, 0xFFFF none
void Borrow_Save(u32 out[4]);                   // v71: key hashes
void Borrow_Load(const u32 in[4]);
bool Borrow_Origin(u16 slotSkill, char *buf, size_t n);   // "Barbarian Lv 5": whose skill, at what level
