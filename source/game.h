// Game-level actions callable from UI (travel etc.).
#pragma once
#include <nds.h>

void Game_ChangeMap(u32 levelId);
extern const char *gMapCause;          // (beta B61 hunt) who asked for the last map change (debug page)
extern u16 gMapChanges;
void Game_EnterDungeon(u32 levelId);    // through a dungeon door, the difficulty already picked
void Game_EnterPortal(u32 levelId);     // like Game_ChangeMap, arriving on the portal back
void Game_ChangeMapFrom(u32 levelId, u32 fromLevel);   // like Game_ChangeMap, standing on its portal to fromLevel
void Game_ToCamp(void);                 // back to the camp (character select) at the next frame: main.c
