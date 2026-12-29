// The freeze screen (after freezes on a real 3DS that log.txt couldn't place: "any better way to grab
// logs of this failure going forward?"). A hardware timer looks in 4 times a second; every frame the game reads the
// keys or waits for the screen (scanKeys / swiWaitForVBlank, wrapped at link time: Makefile --wrap) counts as alive.
// After WATCHDOG_SECS with neither, the bottom screen shows "Dannelshore stopped responding" with the version, the
// last step (the last log.txt line, or a Watchdog_Step marker) and the code address it was stuck at, for a photo.
// (A crash, as opposed to a hang, already shows libnds's exception screen: main.c defaultExceptionHandler.)
#pragma once
#include <nds.h>

#define WATCHDOG_SECS 10            // longer than any load: a map change, the title, a save

void Watchdog_Init(void);           // once, early in main()
void Watchdog_Feed(void);           // alive this frame (the wrapped scanKeys / swiWaitForVBlank call it)
void Watchdog_Pause(bool paused);   // around the lid's sleep (no frames while asleep)
void Watchdog_Fatal(const char *what, const char *more) __attribute__((noreturn));   // an error that
                                    // stops the game (Asset_Fail), on the same screen: it reads over any page
void Watchdog_Step(const char *what);   // what's happening now (copied; Log() sets it to each line)
