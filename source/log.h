// A small diary on the SD card (after a freeze on real hardware: "Are we collecting audit
// logs at all?"): <drive>:/dannelshore/log.txt, one line per milestone (boot, the title, update checks, the game
// starting, map changes, the lid). Each line is written and the file closed at once, so after a freeze or a crash
// the last line says where the game was. Over LOG_MAX bytes at boot it becomes log_old.txt and a new one starts.
#pragma once
#include <nds.h>

void Log_Init(int argc, char **argv);   // after Patch_Init (it knows the drive): the boot line
void Log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
u32 Log_HeapFreeKb(void);               // never-grown heap + holes, as the debug page counts it
u32 Log_HeapLargestKb(void);            // the biggest block one malloc can get now, KB
