// Closing the lid: see lid.h.
#include "lid.h"
#include <stdio.h>
#include <time.h>
#include "autohunt.h"
#include "log.h"
#include "minigame.h"
#include "offline.h"
#include "save.h"
#include "scene.h"
#include "text.h"
#include "ui_common.h"
#include "update.h"
#include "watchdog.h"

void Lid_Init(void) { disableSleep(); }

// The time asleep counts as time away, as if the game had been closed and started again: the same report (auto-hunt
// kills on this map, Free Market sales, Croft rest, the same cap) and the same page. Saved at once, so a restart
// right after can't count the sleep twice (the save's clock moves on).
static void AwayAfterSleep(u32 secs)
{
    if (secs < OFFLINE_MIN_SECS)
        return;
    // (showed the page
    // only with kills / sales / rest in it, so auto-hunt with no kill rate measured here yet, or in town, showed
    // nothing. Now Offline_Run's answer, as when the game starts, and always with auto-hunt on: the page's lines
    // say what happened ("No kill rate measured on this map yet", "You rested in town", 0 kills).)
    bool any = Offline_Run(secs, gAutoHunt.enabled, true) || gAutoHunt.enabled || gAway.ko || gAway.dry;
    Log("lid: %lu s asleep counted as away (auto %d, hunt %d, %lu kills, %u sold, %lu rested)", (unsigned long)secs,
        (int)gAutoHunt.enabled, (int)gAway.hunt, (unsigned long)gAway.kills, (unsigned)gAway.sold,
        (unsigned long)gAway.rested);
    Save_Write();
    if (!any)
        return;
    const UiPageDef *p = Ui_CurrentPage();
    if (!Scene_Active() && p != &gPageMinigame && p != &gPageTalk && p != &gPageDeath) {
        Offline_ShowReport();
    } else {                            // mid-game / dialogue / scene: the rewards are in; the page would cut in
        char b[48];
        unsigned m = secs / 60;
        snprintf(b, sizeof b, m >= 60 ? "Away %uh %um" : "Away %um", m >= 60 ? m / 60 : m, m % 60);
        Ui_Toast(b, TC_GOLD);
    }
}

// (a log.txt from a 3DS: "lid closed 22:47:21", "lid opened after 1 s" at 23:59:00) the clock right
// after waking. time() on the ARM9 is a counter in shared RAM: the ARM7 adds one a second with a timer, which stops in
// sleep, and reads the RTC chip again only when its sleep handler ends. libnds (1.25, arm9 systemSleep) doesn't wait
// for that: it posts the request and spins 100 ms, mostly spent before the CPU stops, while the ARM7 waits its own
// 100 ms after waking and then talks to the chip. So the first reads here are the hour the lid was shut at. Wait for
// the jump: a third of a second (the handler is done well inside it) and, if no time has passed by then, up to a
// second, then whatever it says. Nothing of the game runs meanwhile, so every timer that asks time() sees the new hour.
#define CLOCK_MIN_FRAMES 20
#define CLOCK_MAX_FRAMES 60
static time_t FreshClock(time_t slept, int *frames)
{
    int n = 0;
    time_t now;
    do {
        swiWaitForVBlank();
        now = time(NULL);
        n++;
    } while (n < CLOCK_MIN_FRAMES || (n < CLOCK_MAX_FRAMES && now >= slept && now < slept + 3));
    *frames = n;
    return now;
}

static const char *Hms(time_t t, char out[12])
{
    u32 s = (u32)t % 86400u;
    snprintf(out, 12, "%02lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    return out;
}

void Lid_Check(bool inGame)
{
    if (!(keysHeld() & KEY_LID))         // (the caller just ran scanKeys)
        return;
    Log("lid closed (%s), heap free %lu KB", inGame ? "in game" : "menu", (unsigned long)Log_HeapFreeKb());
    if (inGame)
        Save_Write();                   // whatever happens in the dark, the game so far is on the card
    Update_Suspend();                   // the radio off: no network while asleep
    time_t slept = time(NULL);
    Watchdog_Pause(true);               // (no frames while asleep)
    enableSleep();
    systemSleep();                      // returns once the lid opens
    disableSleep();
    time_t stale = time(NULL);          // (what it used to go by: for the diary)
    do {                                // (the lid can read closed for a moment after waking)
        swiWaitForVBlank();
        scanKeys();
    } while (keysHeld() & KEY_LID);
    int frames;
    time_t now = FreshClock(slept, &frames);
    scanKeys();
    Watchdog_Pause(false);
    Update_Resume();                    // (the keys are this frame's: nothing pressed in the dark counts)
    u32 secs = now > slept ? (u32)(now - slept) : 0;        // (a clock set back: none)
    char a[12], b[12], c[12];
    Log("lid opened after %lu s: shut %s, first read %s, clock %s after %d frames", (unsigned long)secs, Hms(slept, a),
        Hms(stale, b), Hms(now, c), frames);
    if (inGame)
        AwayAfterSleep(secs);
}
