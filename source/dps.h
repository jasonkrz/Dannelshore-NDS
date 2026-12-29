// the training dummy and the damage meter.
// The meter sums the hero's damage on monsters (hits, damage over time) in DPS_SECS one-second buckets: the stats page
// shows the last DPS_SECS seconds and the damage a second over them. No allocations: 10 buckets and a clock.
// The dummy: Oakhaven Green (DUMMY_ZONE) has a Training Dummy at the hero's level. It stands, never strikes back, takes
// statuses, gives nothing and fills up again instead of falling (mob.c m->dummy). The Croft gets its own
// once the Ledger's Training dummy is built.
#pragma once
#include <nds.h>

#define DPS_SECS   10
#define DUMMY_ZONE 407                  // Oakhaven Green (maps.json)
#define CROFT_DUMMY_X 310               // the Croft's own, once built: the yard right of the cottage door

void Dps_Tick(void);                    // once a frame
void Dps_Add(s32 dmg);                  // the hero's damage on a monster
s32 Dps_Total(void);                    // damage in the last DPS_SECS seconds
s32 Dps_PerSec(void);                   // ... a second (over the seconds since the first of them, at most DPS_SECS)
void Dps_OnMapChange(void);             // after Hostile_OnMapChange: the dummy, on its map
