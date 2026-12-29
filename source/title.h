#pragma once
#include <nds.h>

typedef enum { TITLE_CONTINUE, TITLE_NEW } TitleChoice;

// Intro video (if packed), then the title + Continue / New Game. New Game over a save backs it up first
// (<save>.bak), so the game then starts fresh. Leaves both screens black; call Title_FadeIn when set up.
TitleChoice Title_Run(void);
void Title_FadeIn(void);
void Title_FadeOut(void);
void Title_Updating(void) __attribute__((noreturn));   // Sync's Download: the title's memory let go, then updater.h
void Title_StopSong(void);  // (test mode boot=1) the title song off with no fade: the screens are already black
