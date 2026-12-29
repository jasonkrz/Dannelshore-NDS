#pragma once
#include <nds.h>

// Character select (WoW style, three save slots) and create. Call after the start town + player are set up
// and before any save is applied. Returns true for a newly created hero (class, name and look set,
// Save_SetSlot done; the caller sends it to its class's start zone), false when a saved hero was loaded.
// Leaves both screens black (Title_FadeIn when the game is ready).
bool CharSel_Run(void);
int CharSel_Origin(void);                       // a new hero's origin class (a name code), -1 none
