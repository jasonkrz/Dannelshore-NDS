// DS clock calendar: moon phases and weeks from the RTC date. The DS RTC is local
// wall-clock time read as UTC (event.c does the same), so these follow the player's own calendar.
#pragma once
#include <nds.h>

enum { MOON_NEW = 0, MOON_FULL = 4 };   // 8 phases: 0 new, 2 first quarter, 4 full, 6 last quarter

int Cal_MoonPhase(u32 t);               // 0..7 at DS-clock time t (seconds)
const char *Cal_MoonName(int phase);    // "New moon", "Waxing crescent", ...
#define CAL_NIGHT_START_H 20             // night: CAL_NIGHT_START_H:00 - CAL_NIGHT_END_H:00 (bosses, chatter, daylight.c)
#define CAL_NIGHT_END_H   5              // (6 -> 5, so dawn, 05:00-06:59, is lit rose and night-free)
bool Cal_Night(u32 t);                  // 20:00-04:59
#define CAL_DAWN_START_H 5               // dawn (STORY.md 4b, the Where Dawn Lingers quests): 05:00-06:59
#define CAL_DAWN_END_H   7
bool Cal_Dawn(u32 t);
u32 Cal_Week(u32 t);                    // week number, weeks start Monday 00:00 (weekly resets)
u32 Cal_SecsToNextWeek(u32 t);
