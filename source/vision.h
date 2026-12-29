// Visions: quest talks with an NPC who isn't on the map (Leira), under a white mist.
#pragma once
#include <nds.h>

void Vision_Update(u32 frame);   // every frame: starts a vision when a quest wants one, fades the mist
bool Vision_Active(void);        // mist up (portals and popups wait)
