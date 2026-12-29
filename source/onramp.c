// The quiet first hour (onramp.h).
#include "onramp.h"
#include <stdio.h>

#include "achieve.h"
#include "death.h"
#include "demo.h"
#include "event.h"
#include "festival.h"
#include "guide.h"
#include "legacy.h"
#include "npc.h"
#include "offline.h"
#include "player.h"
#include "quest.h"
#include "rep.h"
#include "save.h"
#include "scene.h"
#include "text.h"
#include "titles.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define ONRAMP_PAST_LV 20       // a hero this far on has met them all (older saves: no messages at all)
#define ONRAMP_GAP_S   60       // between two of them

static const u8 kLv[ONRAMP_COUNT] = { [ONRAMP_FEATS] = 4, [ONRAMP_DAILY] = 5, [ONRAMP_REP] = 6, [ONRAMP_FESTIVAL] = 7,
                                      [ONRAMP_LEGACY] = 9 };
static u8 sWait = 5;                                    // seconds until the next may come (the first: once the map is up)

// Told bits: the top of the Guide's saved bits (guide.c keeps its tips below GUIDE_TIP_MAX)
#define TOLD_BIT(k) (1u << (GUIDE_TIP_MAX - 32 + (k)))
_Static_assert(GUIDE_TIP_MAX >= 32 && GUIDE_TIP_MAX + ONRAMP_COUNT <= 64, "the told bits share gGuideSeen[1]");

bool Onramp_Told(OnrampId k)
{
    return (gPlayer.level >= ONRAMP_PAST_LV && !Demo_Active()) || (gGuideSeen[1] & TOLD_BIT(k));
}

// What system k holds so far; false = nothing yet, so nothing to say
static bool Sum(OnrampId k, char *b, int n)
{
    switch (k) {
    case ONRAMP_FEATS: {
        int f = Ach_DoneCount(), t = Titles_EarnedCount();
        if (f && t)
            snprintf(b, n, "%d feat%s and %d title%s earned (Journal)", f, f == 1 ? "" : "s", t, t == 1 ? "" : "s");
        else if (f || t)
            snprintf(b, n, "%d %s%s earned (Journal)", f + t, f ? "feat" : "title", f + t == 1 ? "" : "s");
        return f || t;
    }
    case ONRAMP_DAILY: {
        char dt[48];
        if (!gDaily.day)                                // (the clock isn't set: no dailies)
            return false;
        gDaily.popup = false;                           // (this is it)
        Daily_Text(dt, sizeof dt);
        if (gDaily.done)
            snprintf(b, n, "Daily done: %s. Stamps %u/28", dt, gDaily.stamps);
        else
            snprintf(b, n, "Daily: %s", dt);
        return true;
    }
    case ONRAMP_REP: {
        int hi = -1, lo = -1;                           // the best and the worst standing
        for (int t = 0; t < REP_TOWN_COUNT; t++) {
            s32 p = Rep_Points(t);
            if (p > 0 && (hi < 0 || p > Rep_Points(hi)))
                hi = t;
            if (p < 0 && (lo < 0 || p < Rep_Points(lo)))
                lo = t;
        }
        int at = snprintf(b, n, "Standing: ");
        if (hi >= 0)
            at += snprintf(b + at, n - at, "%s +%ld%s", gRepTowns[hi].name, (long)Rep_Points(hi), lo >= 0 ? ", " : "");
        if (lo >= 0 && at < n)
            snprintf(b + at, n - at, "%s %ld", gRepTowns[lo].name, (long)Rep_Points(lo));
        return hi >= 0 || lo >= 0;
    }
    case ONRAMP_FESTIVAL: {
        u32 on = Event_ActiveMask();
        int tier = 0, e = 0;
        if (!on)
            return false;
        while (!(on >> e & 1))
            e++;
        const FestivalDef *d = Festival_Def();
        if (d && d->meterName)
            Festival_Meter(&tier);
        if (tier > 0)
            snprintf(b, n, "Event: %s! %s: tier %d", gEvents[e].name, d->meterName, tier);
        else
            snprintf(b, n, "Event: %s!", gEvents[e].name);
        return true;
    }
    case ONRAMP_LEGACY: {
        int d = Legacy_DoneCount();
        snprintf(b, n, "Legacy: %d feat%s for all heroes (Journal)", d, d == 1 ? "" : "s");
        return d > 0;
    }
    default:
        return false;
    }
}

void Onramp_Tick(void)
{
    if (sWait) {
        sWait--;
        return;
    }
    if (Ui_CurrentPage() || Scene_Active() || Npc_Talking() || Death_Active() || Offline_PageOpen())
        return;
    for (int k = 0; k < ONRAMP_COUNT; k++) {
        if (gPlayer.level < kLv[k] || Onramp_Told(k))
            continue;
        char b[96];
        bool say = Sum(k, b, sizeof b);
        gGuideSeen[1] |= TOLD_BIT(k);
        Save_RequestSoon();
        if (!say)
            continue;                                   // nothing held back: it simply speaks from here on
        Ui_ToastFor(b, TC_GOLD, 240);
        sWait = ONRAMP_GAP_S;
        return;
    }
}
