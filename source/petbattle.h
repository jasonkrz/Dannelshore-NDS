// Pet battles (docs/PET_BATTLES.md; content/petbattle.json).
// A 3v3 auto battler with the companion pets (companion.h): you pick up to three and their order, the fight is worked
// out whole when it starts (Pb_Sim: a list of events) and ui_petbattle.c plays the list back on the bottom screen.
// Opponents: the pet tamers in the towns (npcs.json opens "petbattle": the first win of the day pays Tamer's Medals)
// and wild pets in the fields (opens "wildpet": pet XP, a medal for the first few wins a day). Saved in v88.
#pragma once
#include <nds.h>

enum PbFamily { PBF_BEAST, PBF_CRITTER, PBF_FLIER, PBF_AQUATIC, PBF_SPIRIT, PBF_DRAGON, PBF_COUNT };   // each beats the next
enum PbKind { PBK_HIT, PBK_MULTI, PBK_DOT, PBK_HEAL, PBK_SHIELD, PBK_STUN, PBK_DRAIN, PBK_RALLY };
typedef struct { const char *name; u8 family, kind, pct, cd, extra; } PbMove;   // multi: extra = hits; dot: % a round
typedef struct { u8 pet, lv; } PbSlot;
typedef struct { u16 npc; u8 count; PbSlot team[3]; u8 medals; } PbTeamDef;          // a tamer (medals a day) / wild spot
extern const char *const gPbFamilyNames[PBF_COUNT];

#define PB_TEAM 3
#define PB_ROUNDS 40
#define PB_EVENTS 512

enum PbEvKind {
    PBE_IN,         // side's pet `a` (team slot) steps in; hp = its HP
    PBE_MOVE,       // side uses move `a`
    PBE_DMG,        // side takes v damage (flags PBEF_*); hp = after
    PBE_HEAL,       // side heals v; hp = after
    PBE_STATUS,     // side gets status `a` (PBS_*)
    PBE_STUNNED,    // side skips its turn
    PBE_DOT,        // side takes v damage over time; hp = after
    PBE_UNDYING,    // side's spirit holds on at 1 HP
    PBE_FAINT,      // side's pet faints
    PBE_END,        // a = the winner (0 you, 1 the foe)
};
enum { PBS_STUN, PBS_SHIELD, PBS_DOT, PBS_RALLY };
#define PBEF_STRONG 1
#define PBEF_WEAK   2
#define PBEF_CRIT   4
typedef struct { u8 kind, side, a, flags; s16 v, hp; } PbEvent;

typedef struct {
    u8 pet, lv;
    s16 maxHp, power, speed;
} PbStats;

typedef struct {
    // set up by Pb_Begin*: the foe; the team is picked on the page
    s8 tamer, wild;                 // which (-1 = not this kind)
    u8 foeN, teamN;
    PbSlot foe[PB_TEAM];
    u8 team[PB_TEAM];               // companion ids
    // Pb_Sim's result
    PbStats st[2][PB_TEAM];
    PbEvent ev[PB_EVENTS];
    u16 evN;
    u8 winner;                      // 0 you, 1 the foe
} PbBattle;
extern PbBattle gPb;

void Pb_BeginTamer(int tamer);      // npc.c: sets gPb's foe and opens the page
void Pb_BeginWild(int wild);
int Pb_TamerForNpc(int npc);        // -1 none
int Pb_WildForNpc(int npc);
void Pb_PetStats(int pet, int lv, bool mine, PbStats *out);
void Pb_Sim(void);                  // gPb.team / foe -> gPb.ev, gPb.winner

// what a fight paid (Pb_Pay), for the result card
typedef struct {
    u16 xp;                         // pet XP each team pet got
    u8 levelled[PB_TEAM];           // 1 = that team pet levelled
    u16 medals;
    bool first;                     // a tamer beaten for the first time
    bool paidToday;                 // a tamer win that paid nothing more today
} PbPay;
void Pb_Pay(PbPay *out);            // once per fight, after it's played (or skipped)
bool Pb_TamerPaidToday(int tamer);
int Pb_WildMedalsLeft(void);        // wild medals still to win today
u32 Pb_Wins(void);
int Pb_TamersBeaten(void);
int Pb_MaxLevelPets(void);          // owned pets at COMP_LEVEL_MAX
const u8 *Pb_LastTeam(void);        // companion id + 1 each, 0 none

typedef struct {
    u16 tamerDay[16];               // time() / 86400 the tamer last paid (0 = never)
    u16 beaten;                     // bit per tamer: beaten at least once
    u16 wildDay;                    // the day the wild medals count is for
    u8 wildPaid, _p0;
    u16 _p1;
    u32 wins;
    u8 team[PB_TEAM], _p2;          // the last team: companion id + 1, 0 none
    u32 _r[4];
} PetBattleSave;                    // 68 B (save v88)
void Pb_Capture(PetBattleSave *s);
void Pb_Apply(const PetBattleSave *s);
void Pb_Reset(void);
