#pragma once
#include <nds.h>
// The ending's window (docs/POSTGAME.md): the book on Emberfoot's desk, open at its last page, on both screens; then the
// snapshot's words, and the world again. It shows itself once (story flag `ending_seen`).
void Ending_Tick(void);                 // main loop: shows it when it is owed and nothing else is going on, or when asked for
bool Ending_Reached(void);              // this hero has finished the story
void Ending_Request(void);              // the Journal: the window again, with today's numbers (no snapshot)
