// The SD card diary: see log.h.
#include "log.h"
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "patch.h"
#include "version.h"
#include "watchdog.h"

#define LOG_MAX (48 * 1024)

static char sPath[96];

u32 Log_HeapFreeKb(void)
{
    struct mallinfo mi = mallinfo();
    u32 used = (u32)mi.uordblks, arena = (u32)mi.arena;
    return ((u32)(getHeapLimit() - getHeapEnd()) + (arena - used)) / 1024;
}

// the biggest single block malloc can still give, in KB: the free total above counts holes too, and a
// big one-shot load needs one block. Probes by halving; only called on a failure or a check.
u32 Log_HeapLargestKb(void)
{
    u32 lo = 0, hi = Log_HeapFreeKb() + 1;          // in KB; lo always fits
    while (lo + 1 < hi) {
        u32 mid = (lo + hi) / 2;
        void *p = malloc(mid * 1024);
        __asm__ volatile("" : "+r"(p) : : "memory");    // (GCC drops an unused malloc + free pair and calls it success)
        if (p) {
            free(p);
            lo = mid;
        } else
            hi = mid;
    }
    return lo;
}

void Log(const char *fmt, ...)
{
    static char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    Watchdog_Step(line);                // (1.0.11) the freeze screen shows the last line too
    if (!sPath[0])
        return;
    FILE *f = fopen(sPath, "a");
    if (!f)
        return;
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    fprintf(f, "%02d-%02d %02d:%02d:%02d  %s\n", t ? t->tm_mon + 1 : 0, t ? t->tm_mday : 0, t ? t->tm_hour : 0,
            t ? t->tm_min : 0, t ? t->tm_sec : 0, line);
    fclose(f);
}

void Log_Init(int argc, char **argv)
{
    const char *root = Patch_Root();
    if (!root[0])
        return;                         // no SD card: no diary
    mkdir(root, 0777);                  // (fails harmlessly when it's there)
    snprintf(sPath, sizeof sPath, "%s/log.txt", root);
    struct stat st;
    if (stat(sPath, &st) == 0 && st.st_size > LOG_MAX) {
        char old[96];
        snprintf(old, sizeof old, "%s/log_old.txt", root);
        remove(old);
        rename(sPath, old);
    }
    Log("---- boot: ROM %s, content %s, %s mode, argc %d, rom \"%s\", heap free %lu KB", GAME_VERSION,
        Patch_ContentVersion(), isDSiMode() ? "DSi" : "DS", argc, argc > 0 && argv && argv[0] ? argv[0] : "",
        (unsigned long)Log_HeapFreeKb());
}
