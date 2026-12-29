// Hostile towns.
// A town at Hostile or Hated
// (rep.h Rep_Bad) puts its guards on its streets: new spawns (maps.json town "guards", a mobs.json species; the
// default warden otherwise), never its people. Named NPCs don't fight: they stay on their spots and talk (cold lines:
// npcs.json reacts), so every quest step there can still be handed in. Revive / Hearth / return scrolls never land
// you in such a town (rep.c Rep_HostileLevel); tools/rep_softlock_check.py proves the rest.
#pragma once
#include <nds.h>

#define HOSTILE_GUARDS_HOSTILE 2
#define HOSTILE_GUARDS_HATED   4

void Hostile_OnMapChange(void);     // after Mobs_Spawn, before Folk_OnMapChange (guards take the strollers' sprites)
u8 Hostile_Guards(void);            // guards standing on this map (the debug page)
