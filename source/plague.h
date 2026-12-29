// The plague's spread: content/world.json "plague" (tools/plague_map_2026_12_09.py), packed as gPlague*.
// From "The Road Was the Weapon" the zones the Peace Caravan passed through rot; each later beat adds more. The hero
// ending renews them, the Spellplague ending leaves them grey. Read by the world map (ui_worldmap.c: the rot drawn on
// the map), daylight.c (a grey, sickly grade inside a plagued zone) and music.c (the zone's plagued song).
#pragma once
#include <nds.h>

enum { PLAGUE_NONE, PLAGUE_ROT, PLAGUE_RENEW, PLAGUE_GREY };
int Plague_Look(void);             // how the plagued land looks now (PLAGUE_NONE before the reveal)
int Plague_Stage(void);            // the last stage reached, -1 none
int Plague_ZoneLevel(int level);   // 0 = not plagued now; 1..4 = plagued, deeper the longer it has rotted (4: grey)
int Plague_LevelStage(int level);  // the stage this level joined at, if it's plagued now (any look but none); else -1
bool Plague_Here(void);            // the current level is plagued and the look is rot or grey
