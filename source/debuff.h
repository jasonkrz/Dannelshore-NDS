// Debuffs explained.
// One list over ailment.h's two kinds: 0..AIL_COUNT-1 the ailments,
// then the lingering afflictions. The first time one lands its note pops up on the bottom screen (DEBUFF_NOTE_S seconds
// or a tap; A and B stay the hero's) and it gets an entry in the Journal's Guide tab. Hero > Stats lists the ones
// running: icon, name, cause, time left, effect.
#pragma once
#include <nds.h>
#include "ailment.h"

#define DEBUFF_COUNT (AIL_COUNT + AFF_COUNT)
#define DEBUFF_NOTE_S 8

extern u32 gDebuffSeen;                     // a bit each (save.h v90)
extern u32 gAfflictFrom[AFF_COUNT];         // the mob hash each affliction came from, 0 = unknown (save.h v90)

static inline bool Debuff_Seen(int k) { return (gDebuffSeen >> k) & 1; }
const char *Debuff_Name(int k);
bool Debuff_On(int k);
int Debuff_Secs(int k);                     // seconds left, 0 = none or lingering
void Debuff_Effect(int k, bool now, char *out, int n);   // now: as hard as it bites this moment, else a field monster's
bool Debuff_BossEffect(int k, char *out, int n);         // a Lv BOSS_AIL_LV+ boss's version (false = the same)
const char *Debuff_Cause(int k);            // what it came from, NULL = unknown
void Debuff_Cures(int k, char *out, int n); // "Antidote, All-Cure Potion"
void Debuff_DrawIcon(int k, int x, int y);  // 16x16 on the bottom screen's text layer
u32 Debuff_Stamp(void);                     // changes when the Stats list would
void Debuff_Landed(int k, MobId by);        // ailment.c: one landed (or landed again)
bool Debuff_Tick(void);                     // ui_sub.c, the bottom screen still: true = a note popped up
void Debuff_Load(u32 seen, const u32 *from);   // save.c, after gAfflictions (NULL: an older save)
void Debuff_TestUpdate(void);               // test mode ail=<bits>
