// Animal Training: the 12th life skill, the pet care scene's state (mood, bond, grooming,
// fullness, tricks) and the page itself (ui_petcare.c).
//
// Every pet keeps its own mood, bond, cleanliness, fullness and tricks. They drift down gently in real time (also
// while the DS is off) but never below a floor, and never touch a level a pet has earned. Care gives Animal
// Training EXP (the skill: life.h LIFE_TRAINING) and pet XP (companion.c Companion_GainXp, up to the skill's cap).
#pragma once
#include <nds.h>
#include "companion.h"
#include "ui_common.h"

#define CARE_NEED_MAX 15            // clean / full, a nibble each
#define CARE_MOOD_FLOOR 64          // mood drifts down to here, no lower
#define CARE_MOOD_MAX 255

enum { TRICK_SIT, TRICK_JUMP, TRICK_SPIN, TRICK_ROLL, TRICK_DEAD, TRICK_DANCE, TRICK_COUNT };
enum { PERS_PLAYFUL, PERS_SHY, PERS_LAZY, PERS_PROUD, PERS_GREEDY, PERS_GENTLE, PERS_COUNT };

typedef struct {
    u8 mood[COMP_MAX];              // 64..255 (0 = never cared for yet: starts at 160)
    u8 bond[COMP_MAX];              // 0..255, rises with care, drifts down a point every 12 h
    u8 need[COMP_MAX];              // high nibble clean 0..15, low nibble full 0..15
    u16 tricks[COMP_MAX];           // 2 bits a trick (0 = not learned, 1..3 its level); bit 15 = set up
    u32 careAt;                     // time(NULL) the drift was last worked out to (10-minute ticks)
    u8 tick;                        // ticks so far, mod 72 (clean / full / bond drift on every 6th / 3rd / 72nd)
    u8 _p[3];
} PetCareSave;                      // 648 B (save v82)

extern const char *const gTrickName[TRICK_COUNT];
extern const u8 gTrickSkillLv[TRICK_COUNT];      // Animal Training level a trick needs
extern const char *const gPersName[PERS_COUNT];

int PetCare_Personality(int id);
u8 PetCare_Mood(int id);
u8 PetCare_Bond(int id);
u8 PetCare_Clean(int id);
u8 PetCare_Full(int id);
int PetCare_Trick(int id, int trick);           // 0 = not learned, 1..3
void PetCare_SetTrick(int id, int trick, int lv);
void PetCare_AddMood(int id, int d);
void PetCare_AddBond(int id, int d);
void PetCare_AddClean(int id, int d);
void PetCare_AddFull(int id, int d);
void PetCare_Drift(void);                       // the real-time drift up to now (load, the page's open, each minute)
bool PetCare_SkillExp(u32 exp);                 // Animal Training EXP (scaled by the skill's level); true = levelled

void PetCare_Capture(PetCareSave *s);
void PetCare_Apply(const PetCareSave *s);
void PetCare_Reset(void);

extern const UiPageDef gPagePetCare;            // the care scene for the pet that's out (ui_petcare.c)
