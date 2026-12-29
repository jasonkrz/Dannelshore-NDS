// The Updating screen:
// a download or install runs alone. The title's picture, animation, notes and song are let go first; from inside the
// game the hero is saved and the update runs at the next start, before NitroFS, sound or art take any memory.
#pragma once
#include <nds.h>

void Updater_Boot(void);                                // main, before Asset_Init: runs an update put off (never returns then)
void Updater_Run(bool start) __attribute__((noreturn)); // the screen; start: the offer Update_Check found is taken at once
bool Updater_AtNextStart(void);                         // from inside the game: the update runs at the next start
