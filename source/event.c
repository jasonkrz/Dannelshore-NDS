#include "event.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "calendar.h"
#include "eventgame.h"
#include "festival.h"
#include "fixed.h"
#include "inventory.h"
#include "npc.h"
#include "onramp.h"
#include "player.h"
#include "quest.h"
#include "testmode.h"
#include "text.h"
#include "ui_common.h"
#include "worlddrop.h"
#include "gen/tables.h"

static u32 sMask;
static bool sInit;

// days since 1970-01-01 of a civil date (H. Hinnant's days_from_civil)
static s32 DaysFromCivil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

u32 Event_Now(void)
{
    u32 t = (u32)time(NULL);
#ifdef DEBUG_EVENT_DATE
    time_t tt = (time_t)t;
    struct tm *tm = gmtime(&tt);
    t = (u32)DaysFromCivil(tm->tm_year + 1900, DEBUG_EVENT_DATE / 100, DEBUG_EVENT_DATE % 100) * 86400u + t % 86400u;
#endif
    return t;
}

static u32 Now(void) { return Event_Now(); }

int Event_Window(int e, u32 t, u32 *start, u32 *end)
{
    const EventDef *d = &gEvents[e];
    if (!d->dateFrom)
        return 0;
    time_t tt = (time_t)t;
    struct tm *tm = gmtime(&tt);
    int md = (tm->tm_mon + 1) * 100 + tm->tm_mday;
    int y = tm->tm_year + 1900 - (md < d->dateFrom);     // the window that started last (this year's, or last year's)
    *start = (u32)DaysFromCivil(y, d->dateFrom / 100, d->dateFrom % 100) * 86400u;
    *end = (u32)(DaysFromCivil(y + (d->dateTo < d->dateFrom), d->dateTo / 100, d->dateTo % 100) + 1) * 86400u;
    return y;
}

// test mode's season=<events.json key>: that event runs whatever the clock says
static int Forced(void)
{
    static int sForced = -2;
    if (sForced == -2) {
        sForced = -1;
        for (int e = 0; gTest.season[0] && e < EVENT_COUNT; e++)
            if (gEvents[e].key && !strcmp(gEvents[e].key, gTest.season))
                sForced = e;
    }
    return sForced;
}

bool Event_ActiveAt(int e, u32 t)
{
    if (e == Forced())
        return true;
    if (!strcmp(gTest.season, "none"))      // test mode's season=none: no festival's event either (the
        for (int f = 0; f < FESTIVAL_COUNT; f++)    // calendar's Frostfall Herald stood beside the off-season one)
            if (gFestivals[f].event == e)
                return false;
    const EventDef *d = &gEvents[e];
    static u32 sTmAt = 1;                   // (perf) one gmtime per second asked, not one per event
    static struct tm sTm;
    if (t != sTmAt || sTmAt == 1) {
        time_t tt = (time_t)t;
        sTm = *gmtime(&tt);                 // the DS RTC is local wall-clock time read as UTC
        sTmAt = t;
    }
    const struct tm *tm = &sTm;
    if (d->days && !(d->days & (1u << tm->tm_wday)))
        return false;
    if (d->hourFrom != d->hourTo) {
        int h = tm->tm_hour;
        bool in = d->hourFrom < d->hourTo ? (h >= d->hourFrom && h < d->hourTo)
                                          : (h >= d->hourFrom || h < d->hourTo);   // wraps midnight
        if (!in)
            return false;
    }
    if (d->moon && Cal_MoonPhase(t) != (d->moon == 1 ? MOON_NEW : MOON_FULL))
        return false;
    if (d->dateFrom) {
        int md = (tm->tm_mon + 1) * 100 + tm->tm_mday;
        bool in = d->dateFrom <= d->dateTo ? (md >= d->dateFrom && md <= d->dateTo)
                                           : (md >= d->dateFrom || md <= d->dateTo);   // wraps new year
        if (!in)
            return false;
    }
    return true;
}

bool Event_Active(int e) { return (Event_ActiveMask() >> e) & 1; }

u32 Event_ActiveMask(void)
{
    if (!sInit) {
        u32 now = Now();
        for (int e = 0; e < EVENT_COUNT; e++)
            if (Event_ActiveAt(e, now))
                sMask |= 1u << e;
        sInit = true;
    }
    return sMask;
}

u32 Event_SecsToChange(int e)
{
    // conditions only change on the hour: step hour boundaries (up to ~a year). That is up to 8,880 gmtime
    // calls, and the Events tab asks every second, so the answer is kept until the clock passes it (or
    // jumps back behind when it was worked out).
    static u32 sAt[EVENT_COUNT], sFrom[EVENT_COUNT];
    u32 now = Now();
    if (sFrom[e] && now >= sFrom[e] && (sAt[e] == 0xFFFFFFFF || now < sAt[e]))
        return sAt[e] == 0xFFFFFFFF ? 0 : sAt[e] - now;
    bool on = Event_ActiveAt(e, now);
    u32 t = now - now % 3600 + 3600;
    sFrom[e] = now ? now : 1;
    sAt[e] = 0xFFFFFFFF;                             // no change within a year
    for (int i = 0; i < 24 * 370; i++, t += 3600)
        if (Event_ActiveAt(e, t) != on) {
            sAt[e] = t;
            return t - now;
        }
    return 0;
}

void Event_Schedule(int e, char *out, int n)
{
    static const char *const kDay[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *const kMon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                          "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    const EventDef *d = &gEvents[e];
    char a[40] = "", b[24] = "";
    if (d->dateFrom)
        snprintf(a, sizeof a, "%s %u - %s %u", kMon[d->dateFrom / 100 - 1], d->dateFrom % 100,
                 kMon[d->dateTo / 100 - 1], d->dateTo % 100);
    else if (d->days) {
        int len = 0;
        for (int i = 0; i < 7; i++)
            if (d->days & (1u << ((i + 1) % 7)))           // Monday first
                len += snprintf(a + len, sizeof a - len, "%s%s", len ? " & " : "Every ", kDay[(i + 1) % 7]);
    } else if (d->moon)
        snprintf(a, sizeof a, "%s", d->moon == 1 ? "New moon" : "Full moon");
    else
        snprintf(a, sizeof a, "Daily");
    if (d->hourFrom != d->hourTo)
        snprintf(b, sizeof b, " %02u:00-%02u:00", d->hourFrom, d->hourTo);
    snprintf(out, n, "%s%s", a, b);
}

void Events_AddMods(StatBlock *s)
{
    u32 m = Event_ActiveMask();
    for (int e = 0; e < EVENT_COUNT; e++)
        if ((m >> e) & 1)
            Stats_Add(s, gEvents[e].mods, gEvents[e].modCount);
    Festival_AddMods(s);                // the festival meter's tier perks
}

void Events_Tick(void)
{
    u32 now = Now(), m = 0;
    Event_ActiveMask();
    EventGame_Tick();                   // a finished Pie vs Cake is settled (the result comes by mail)
    Festival_Tick();                    // festival days, meter gifts, the Gauntlet / flame clocks
    for (int e = 0; e < EVENT_COUNT; e++)
        if (Event_ActiveAt(e, now))
            m |= 1u << e;
    if (m == sMask)
        return;
    u32 started = m & ~sMask;
    sMask = m;
    Player_RecalcStats();
    Npc_FlagsChanged();                 // event NPCs (the Punch King, Pie vs Cake's captains) come and go
    Quest_Touch();                      // seasonal notices are posted / taken down
    for (int e = 0; e < EVENT_COUNT; e++)
        if (((started >> e) & 1) && Onramp_Told(ONRAMP_FESTIVAL)) {     // (a new hero hears of it at Lv 7)
            char b[48];
            snprintf(b, sizeof b, "Event: %s!", gEvents[e].name);
            Ui_Toast(b, TC_GOLD);
        }
}

// Event drops: each running event's drops roll once per kill, on top of the monster's own loot
// (drops.c). They pop out of the monster like any loot (WorldDrop_Item credits the bag when it lands).
void Events_OnKill(void)
{
    static s16 sItem[EVENT_COUNT][4];
    static bool sResolved;
    if (!sResolved) {
        for (int e = 0; e < EVENT_COUNT; e++)
            for (int k = 0; k < 4; k++) {
                sItem[e][k] = -1;
                if (k < gEvents[e].dropCount)
                    for (int i = 0; i < ITEM_COUNT; i++)
                        if (gItemHash[i] == gEvents[e].drops[k].item) { sItem[e][k] = (s16)i; break; }
            }
        sResolved = true;
    }
    u32 m = Event_ActiveMask();
    for (int e = 0; e < EVENT_COUNT; e++) {
        if (!((m >> e) & 1))
            continue;
        for (int k = 0; k < gEvents[e].dropCount && k < 4; k++)
            if (sItem[e][k] >= 0 && Rng_Range(1000000) < gEvents[e].drops[k].ppm && Inv_HasRoomFor((u16)sItem[e][k]))
                WorldDrop_Item((u16)sItem[e][k]);
    }
}
