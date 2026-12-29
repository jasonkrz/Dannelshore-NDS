// The area name across the top screen when you enter a map (dissolves in, holds, dissolves out).
#pragma once
#include <nds.h>

#define DANGER_GAP 4                    // monsters this many levels above you: dangerous (area title, main.c toast, npc.c routing)

void AreaTitle_Init(void);
void AreaTitle_Show(int levelId);       // no-op if this map's title was the last one shown
void AreaTitle_Update(void);            // every frame
void AreaTitle_ForCast(void);           //  after a second: it lies over the boss that is casting
void AreaTitle_Brief(void);             // the banner just put up goes again sooner (spellfx.h: the spell itself is to be seen)
void AreaTitle_Warn(const char *line, const char *sub);   // a red banner (boss signs); the map keeps its own title
void AreaTitle_WarnSmall(const char *line, const char *sub);   // ... one thin line of it, briefly (a lesser boss's move)
bool AreaTitle_Active(void);            // up: OAM 112-115 are borrowed
