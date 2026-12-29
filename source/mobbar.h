// HP bars over monsters. A bar appears over a monster when it's hit and fades
// out a few seconds after the last hit, MMO style. The part just lost shows in yellow for a moment,
// then drains away, so every hit's size reads at a glance. Bars go to the MOBBAR_MAX most recently
// hit monsters (sprite ids OAM_MOBBAR_FIRST..: the 128 OAM entries are all spoken for).
#pragma once
#include <nds.h>

#define MOBBAR_MAX 6

void MobBar_Init(void);
void MobBar_Clear(void);                // map change
void MobBar_OnHit(int mob);             // gMobs index, after its HP changed
void MobBar_Update(void);
void MobBar_Draw(void);
