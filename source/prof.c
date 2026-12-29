// Frame profiler (prof.h): DEBUG_PROF builds only, nothing is compiled otherwise.
#include "prof.h"

#ifdef DEBUG_PROF
#include <stdio.h>

#include "debug.h"
#include "log.h"
#include "text.h"
#include "ui_common.h"

#define FRAME_TICKS 560190u             // one 59.83 Hz frame in bus ticks (263 lines x 2130)
#define TOAST_EVERY 4                   // windows between summary toasts (8 s)

static const char *const kName[PROF_SECTIONS] = {
    "VBlank commits", "Input", "NPC / portal", "Ticks", "Player", "Mobs", "Pet / folk", "Skills",
    "Effects", "Bottom UI", "Camera / stream", "Draw hero", "Draw mobs", "Draw actors", "Draw world", "Hitstop frame",
};

static bool sOn;
static u32 sStart, sLast;                               // this frame's start, its last mark (bus ticks)
static u32 sCur[PROF_SECTIONS];                         // this frame
static u32 sSum[PROF_SECTIONS], sMax[PROF_SECTIONS];    // this window
static u32 sBusySum, sBusyMax, sFrames, sLate;
static u32 sAvgPub[PROF_SECTIONS], sMaxPub[PROF_SECTIONS];   // the last published window
static u32 sBusyAvgPub, sBusyMaxPub, sLatePub, sLateTotal, sWindows;

// Timers 0 + 1 cascaded: a 32-bit count at the bus clock. (DEBUG_UIPERF uses 2 + 3 through cpuStartTiming.)
static inline u32 Now(void)
{
    u16 hi, lo, hi2;
    do {                                // re-read if timer 0 wrapped between the reads
        hi = TIMER_DATA(1);
        lo = TIMER_DATA(0);
        hi2 = TIMER_DATA(1);
    } while (hi != hi2);
    return (u32)hi << 16 | lo;
}

static u32 Us(u32 ticks) { return (u32)((u64)ticks * 1000 / 33514); }
static u32 Pct(u32 ticks) { return (u32)((u64)ticks * 100 / FRAME_TICKS); }

static void Publish(void)
{
    int heavy = 0;
    for (int s = 0; s < PROF_SECTIONS; s++) {
        sAvgPub[s] = sSum[s] / sFrames;
        sMaxPub[s] = sMax[s];
        sSum[s] = sMax[s] = 0;
        if (s != PROF_VBLANK && s != PROF_FROZEN && sAvgPub[s] > sAvgPub[heavy])
            heavy = s;
    }
    sBusyAvgPub = sBusySum / sFrames;
    sBusyMaxPub = sBusyMax;
    sLatePub = sLate;
    sLateTotal += sLate;
    sBusySum = sBusyMax = sFrames = sLate = 0;
    {                                   // the window in the SD diary too: avg/worst us per section
        char l[230];
        int n = snprintf(l, sizeof l, "prof busy %lu/%lu us late %lu |", (unsigned long)Us(sBusyAvgPub),
                         (unsigned long)Us(sBusyMaxPub), (unsigned long)sLatePub);
        for (int s = 0; s < PROF_SECTIONS && n < (int)sizeof l - 12; s++)
            n += snprintf(l + n, sizeof l - n, " %lu/%lu", (unsigned long)Us(sAvgPub[s]), (unsigned long)Us(sMaxPub[s]));
        Log("%s", l);
    }
    if (++sWindows % TOAST_EVERY == 0 && !Debug_Open()) {
        char b[80];
        snprintf(b, sizeof b, "CPU %lu%% (max %lu%%) late %lu | %s %lu us", (unsigned long)Pct(sBusyAvgPub),
                 (unsigned long)Pct(sBusyMaxPub), (unsigned long)sLatePub, kName[heavy], (unsigned long)Us(sAvgPub[heavy]));
        Ui_ToastFor(b, TC_WHITE, 200);
    }
}

void Prof_Frame(void)
{
    if (!sOn) {
        TIMER_CR(0) = 0;
        TIMER_CR(1) = 0;
        TIMER_DATA(0) = 0;
        TIMER_DATA(1) = 0;
        TIMER_CR(1) = TIMER_ENABLE | TIMER_CASCADE;
        TIMER_CR(0) = TIMER_ENABLE | TIMER_DIV_1;
        sOn = true;
        sStart = sLast = Now();
        return;
    }
    u32 now = Now(), busy = sLast - sStart, period = now - sStart;
    if (period > FRAME_TICKS * 3 / 2)               // missed one vblank or more
        sLate += (period + FRAME_TICKS / 2) / FRAME_TICKS - 1;
    for (int s = 0; s < PROF_SECTIONS; s++) {
        sSum[s] += sCur[s];
        if (sCur[s] > sMax[s])
            sMax[s] = sCur[s];
        sCur[s] = 0;
    }
    sBusySum += busy;
    if (busy > sBusyMax)
        sBusyMax = busy;
    if (++sFrames >= PROF_WINDOW) {
        Publish();
        now = Now();                    // (the diary's SD write isn't the next frame's work)
    }
    sStart = sLast = now;
}

static u32 sLoad[PLOAD_STEPS], sLoadAt;              // the last map change: ticks per step
u32 gProfAsset[3];
static u32 sAssetPub[3];

u32 Prof_Now(void) { return sOn ? Now() : 0; }

void Prof_Load(int step)
{
    if (!sOn)
        return;
    u32 now = Now();
    if (step != PLOAD_START && (unsigned)step < PLOAD_STEPS)
        sLoad[step] = now - sLoadAt;
    sLoadAt = now;
    if (step == PLOAD_START)
        gProfAsset[0] = gProfAsset[1] = gProfAsset[2] = 0;
    if (step == PLOAD_REST) {
        for (int i = 0; i < 3; i++)
            sAssetPub[i] = gProfAsset[i];
        static const char *const kStep[PLOAD_STEPS] = { "", "file", "bkd", "bg", "spr", "nav", "npc", "mob", "rest" };
        u32 total = 0;
        for (int s = PLOAD_FILE; s < PLOAD_STEPS; s++)
            total += sLoad[s];
        char b[120];
        int n = snprintf(b, sizeof b, "Load %lu ms:", (unsigned long)Us(total) / 1000);
        for (int s = PLOAD_FILE; s < PLOAD_STEPS && n < (int)sizeof b; s++)
            n += snprintf(b + n, sizeof b - n, " %s %lu", kStep[s], (unsigned long)Us(sLoad[s]) / 1000);
        Ui_ToastFor(b, TC_WHITE, 400);
        Log("prof %s | files: open %lu read %lu unpack %lu ms", b, (unsigned long)Us(sAssetPub[0]) / 1000,
            (unsigned long)Us(sAssetPub[1]) / 1000, (unsigned long)Us(sAssetPub[2]) / 1000);
    }
}

void Prof_Mark(int section)
{
    u32 now = Now();
    if ((unsigned)section < PROF_SECTIONS)
        sCur[section] += now - sLast;
    sLast = now;
}

static void Line(int y, const char *name, u32 avg, u32 max, u8 col)
{
    char b[16];
    Text_Draw(12, y, name, col);
    snprintf(b, sizeof b, "%lu", (unsigned long)Us(avg));
    Text_DrawRight(150, y, b, col);
    snprintf(b, sizeof b, "%lu", (unsigned long)Us(max));
    Text_DrawRight(196, y, b, col);
    snprintf(b, sizeof b, "%lu%%", (unsigned long)Pct(max));
    Text_DrawRight(244, y, b, Pct(max) >= 100 ? TC_RED : col);
}

void Prof_DrawPage(int y)
{
    Text_FillRect(8, y, 240, 176 - y, TC_CLEAR);
    Text_SetSmall(true);
    int lh = Text_LineH();
    Text_Draw(12, y, "Section (us, 2 s window)", TC_MUTED);
    Text_DrawRight(150, y, "avg", TC_MUTED);
    Text_DrawRight(196, y, "worst", TC_MUTED);
    Text_DrawRight(244, y, "of frame", TC_MUTED);
    y += lh + 1;
    for (int s = 0; s < PROF_SECTIONS; s++, y += lh)
        Line(y, kName[s], sAvgPub[s], sMaxPub[s], sAvgPub[s] * 10 >= FRAME_TICKS ? TC_GOLD : TC_WHITE);
    y += 2;
    Line(y, "Busy (whole frame)", sBusyAvgPub, sBusyMaxPub, Pct(sBusyMaxPub) >= 100 ? TC_RED : TC_GREEN);
    y += lh;
    char b[48];
    snprintf(b, sizeof b, "Late frames: %lu this window, %lu total", (unsigned long)sLatePub,
             (unsigned long)sLateTotal);
    Text_Draw(12, y, b, sLatePub ? TC_RED : TC_MUTED);
    y += lh;
    char c[96];
    int n = snprintf(c, sizeof c, "Last load (us):");
    for (int s = PLOAD_FILE; s < PLOAD_STEPS && n < (int)sizeof c; s++)
        n += snprintf(c + n, sizeof c - n, " %lu", (unsigned long)Us(sLoad[s]));
    Text_Draw(12, y, c, TC_MUTED);
    y += lh;
    snprintf(c, sizeof c, "  files: open %lu read %lu unpack %lu us", (unsigned long)Us(sAssetPub[0]),
             (unsigned long)Us(sAssetPub[1]), (unsigned long)Us(sAssetPub[2]));
    Text_Draw(12, y, c, TC_MUTED);
    Text_SetSmall(false);
}
#else
typedef int ProfUnused;                 // (keeps the translation unit non-empty)
#endif
