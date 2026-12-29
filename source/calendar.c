#include "calendar.h"
#include <time.h>
#include "testmode.h"

// A known new moon: 2000-01-06 18:14 UTC. Synodic month = 29.530588 days.
#define NEW_MOON_EPOCH 947182440u
#define SYNODIC_SECS   2551443u         // 29.530588 days

int Cal_MoonPhase(u32 t)
{
    u32 age = (t >= NEW_MOON_EPOCH ? t - NEW_MOON_EPOCH : 0) % SYNODIC_SECS;     // seconds into the cycle
    return (int)((age * 8u + SYNODIC_SECS / 2) / SYNODIC_SECS) % 8;            // nearest of 8 phases
}

const char *Cal_MoonName(int phase)
{
    static const char *const k[8] = { "New moon", "Waxing crescent", "First quarter", "Waxing gibbous",
                                      "Full moon", "Waning gibbous", "Last quarter", "Waning crescent" };
    return k[phase & 7];
}

bool Cal_Night(u32 t)
{
    time_t tt = (time_t)t;
    struct tm *tm = gmtime(&tt);
    if (gTest.night)
        return true;
    return tm && (tm->tm_hour >= CAL_NIGHT_START_H || tm->tm_hour < CAL_NIGHT_END_H);
}

bool Cal_Dawn(u32 t)
{
    time_t tt = (time_t)t;
    struct tm *tm = gmtime(&tt);
    return tm && tm->tm_hour >= CAL_DAWN_START_H && tm->tm_hour < CAL_DAWN_END_H;
}

// 1970-01-01 was a Thursday: shift by 3 days so weeks start on Monday.
u32 Cal_Week(u32 t) { return (t / 86400u + 3u) / 7u; }

u32 Cal_SecsToNextWeek(u32 t) { return (Cal_Week(t) + 1u) * 7u * 86400u - 3u * 86400u - t; }
