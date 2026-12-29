// Timed events (content/events.json via tools/pack_tables.py) on the DS clock:
// weekdays, hours of the day and yearly date ranges. While one runs, its stat
// bonuses are added in Player_RecalcStats. Shown on the Quests page Events tab.
#pragma once
#include <nds.h>
#include "combat.h"

// Event drops (event minigames): while the event runs, each monster you defeat may drop these (Pie vs
// Cake's slices). item = FNV-1a of its items.json key, resolved at run time; ppm = chance per kill in millionths.
typedef struct { u32 item, ppm; } EventDrop;

typedef struct {
    const char *name, *desc;
    u8 days;                // bit 0 = Sunday .. bit 6 = Saturday; 0 = any day
    u8 hourFrom, hourTo;    // [from, to) local hours; from == to = all day
    u16 dateFrom, dateTo;   // MMDD inclusive (may wrap the year); 0 = any date
    u8 moon;                // 0 any, 1 new moon, 2 full moon (calendar.c phases 0 / 4)
    const StatMod *mods;
    u8 modCount;
    u8 dropCount;
    const EventDrop *drops;
    const char *key;        // its events.json key (test mode's season=<key>)
} EventDef;

bool Event_ActiveAt(int e, u32 t);  // t = DS clock seconds
bool Event_Active(int e);
u32 Event_ActiveMask(void);
// Seconds until it ends (if running) / starts (if not); 0 = not within ~a year.
u32 Event_SecsToChange(int e);
void Event_Schedule(int e, char *out, int n);   // "Sat & Sun", "Daily 18:00-20:00", "Oct 25 - Nov 10"
void Events_AddMods(StatBlock *s);  // active events' stats (Player_RecalcStats)
void Events_Tick(void);             // once a second: start/end toasts + stat refresh (+ event NPCs come and go)
void Events_OnKill(void);           // a monster you defeated (mob.c, after WorldDrop_Begin): the running events' drops
// The DS clock as the events read it. Test builds can pin the date: -DDEBUG_EVENT_DATE=1128 keeps today's time of
// day but on Nov 28 of this year, so a dated event (and its NPCs / minigame) can be checked any day.
u32 Event_Now(void);
// The window of a dated event that is running at t (or, if not running, the last one that ended before t):
// [*start, *end) in DS-clock seconds; returns its year (the start's). 0 = not a dated event.
int Event_Window(int e, u32 t, u32 *start, u32 *end);
