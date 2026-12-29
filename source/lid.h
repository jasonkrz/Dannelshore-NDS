// Closing the lid (on real hardware: "leaving the lid closed for an extended period of time
// ... is causing issues"). libnds' own sleep-on-lid is turned off; the title, the character select and the game
// loop call Lid_Check once a frame after scanKeys, and a closed lid: saves (in game), turns the Wi-Fi radio off
// (update.c leaves it on after a check, and dswifi's thread running), logs it (log.h), sleeps, and on opening turns
// the radio back on. The intro video ignores the lid (it plays on; it's short).
#pragma once
#include <nds.h>

void Lid_Init(void);            // at boot: libnds' automatic sleep off
void Lid_Check(bool inGame);    // once a frame after scanKeys; inGame: a hero is loaded (save before sleeping)
