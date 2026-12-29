// The gods in the last fight.
// On while the
// hero fights a boss with a mark limit (mobs.json boss_fight "marks"): the Abomination.
//   Boons: each god with blessings learned (favor.h, 1-3) lends their own, by how many:
//     Lathander damage +12/24/40 %      Tempus crit rate +8/16/25 %       Torm damage taken -10/20/35 %
//     Sylvanus heals 1/2/3 % / 5 s      Leira 6/12/18 % of blows miss     Talona Rot and Poison -40/-70 % as long, none
//   Raises: a killing blow raises the hero where they stand, at full HP. A god whose favour they've earned does it, each once
//     a fight, and it leaves a Mark of Moander for the rest of it: max HP -15 %, attack -8 %, each. With no god left, or at the
//     mark limit, the next killing blow is a real death, and the fight starts over.
// The council's last fight (the King's side, "marks_by": "moander") is the other way round: the gods stay away, and Moander
// raises the hero up to the limit, at half HP, with the same marks; its own blessings give damage +8/16/25 %.
// The boons' icons (a skill's that says what each lends; 1-3 gold pips = blessings) and the Mark's stand top right, under the buff bar.
#pragma once
#include <nds.h>
#include "combat.h"
#include "data_types.h"

int  Boon_BossHpPct(u16 species);       // mob.c Mob_MaxHp: the last two bosses' HP by the hero's might, 100 the rest
bool Boon_ByMoander(void);              // ... and it is the council's: Moander stands with the hero, not the gods
bool Boon_On(void);                     // the last fight (either one) is under way
void Boon_Update(int boss);             // bossfight.c, once a frame: gMobs index of the boss fought, -1 none
void Boon_AddMods(StatBlock *s);        // Player_RecalcStats
int  Boon_Stage(void);                  // how far gone the boss is: 0 over 60 % HP, 1 over 25 %, 2 under
s32  Boon_Blow(s32 dmg);                // a blow as it leaves them: never a scratch
s32  Boon_SkillGuard(s32 pct);          // the hero's own guard %, held to what these fights let through
s32  Boon_Guard(s32 dmg);               // player.c Player_TakeHit: what Torm leaves of a blow; 0 = Leira hid the hero
bool Boon_Raise(void);                  // player.c, HP at 0: true = raised (HP and invuln are set)
u8   Boon_AilSecs(u8 kind, u8 secs);    // ailment.c: Talona's
int  Boon_Marks(u8 *limit);             // marks on the hero now
int  Boon_Light(void);                  // the zone while a raise plays: 0 nothing, 1 a god's light, -1 the dark
bool Boon_Text(u8 god, u8 tier, char *out, int n);   // "Final battle: damage +40%" (the gods' cards)
void Boon_Draw(void);                   // hud: the icons
