// Errands: now and then a townsperson asks a favour (folk.c). Tap the header chip while
// the request is showing to accept. One errand at a time: clear N monsters in a field near their town, or do
// N life-skill jobs in the town's lands. Done = the reward comes by mail (meso) and the town thinks better of
// you (reputation). Shown at the top of the Quests tab, where it can be dropped. Saved (v25).
#pragma once
#include <nds.h>

enum ErrandKind { ERRAND_KILL, ERRAND_LIFE };

typedef struct {
    u8 active, kind;
    u8 look;                // townsfolk species that asked
    u8 town;                // gRepTowns index
    u16 level;              // ERRAND_KILL: the field (level index)
    u16 need, have;
    u16 _pad;
    u32 meso;
} ErrandSave;               // 16 B

bool Errand_Active(void);
const ErrandSave *Errand_Get(void);
// A townsperson's request: fills `say` with what they ask and holds it for a few seconds. false = nothing fits.
bool Errand_Offer(u8 look, int town, char *say, int n);
bool Errand_Pending(void);
bool Errand_AcceptPending(void);
void Errand_Drop(void);
void Errand_Goal(char *out, int n);     // "Defeat monsters in Rocky Hill 4/20"
void Errand_Tick(void);                 // once a frame: the request fades
void Errand_OnKill(void);
void Errand_OnLife(void);

void Errand_Capture(ErrandSave *out);
void Errand_Apply(const ErrandSave *in);
