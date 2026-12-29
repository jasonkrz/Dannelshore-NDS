// Set auras: wearing every piece of a dungeon set wraps the hero in particles, like a TF2 "unusual"
// (snowflakes for Frostfang, gold stars circling for the Sunken Dig...). The particles are MapleStory weather sprites
// (tools/aura_fx.py -> fx/aura.bin), composed into ONE 64x64 sprite around the head every frame (OAM_AURA).
#pragma once
#include <nds.h>

#define OAM_AURA 29                 // spare after the damage numbers (24..27 portal labels, 28 dungeon skull)

void Aura_Refresh(void);            // after gear changes (Player_RecalcStats): which aura, if any
void Aura_Update(void);
void Aura_Draw(void);
int Aura_Active(void);              // the aura index (sets.json "aura"), -1 = none
