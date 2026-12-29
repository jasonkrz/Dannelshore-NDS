// Offline progress (idle): when a save loads, the time away (RTC) is turned into
// auto-hunt kills on the saved map, at a small share of the kill rate auto-hunt
// last measured there (offline should pay far less than playing):
//   kills = rate/h * hours away (capped) * OFFLINE_PCT
//   OFFLINE_PCT = 5% * (100 + offline_mult)%, at most OFFLINE_PCT_MAX (25%)
// (600 kills/h measured -> 30 kills/h away). Each of those kills pays EXP and meso normally; item
// drops roll at DROP_OFFLINE_ITEM_PCT (content/drops.json "play", the unattended auto-hunt rate, and
// no bad-luck protection). The kills/hour sample only counts frames auto-hunt drove by itself and its
// own kills (autohunt.c). Offline kills never count toward quests or the bestiary
// (kill counts, drops found), and there are no shinies or lucky kills offline. Loot goes quietly into the bag. Free Market
// sales while away are worked out too. Shown once on the "While you were away" page.
// Grist upgrades (grist.c): Night Watch raises the share, Long Vigil the cap, and
// Glimmer Lure lets shinies turn up while away (x3 rewards, x3 drop chances).
// HP: kills cost HP at today's gear; auto-hunt drinks the bag's HP items and stops when knocked out
// (offline.c HpPerKill).
#pragma once
#include <nds.h>
#include "drops.h"

#define OFFLINE_CAP_SECS  (12 * 3600)   // longest absence that counts ...
#define OFFLINE_CAP_STEP  (6 * 3600)    // ... + this per Long Vigil rank (grist.c)
#define OFFLINE_PCT       5             // share of the measured kill rate while away ...
#define OFFLINE_PCT_STEP  5             // ... + this per Night Watch rank (grist.c) ...
#define OFFLINE_PCT_MAX   25            // ... raised by offline_mult (later: Grist skills) up to this
#define OFFLINE_LID_EXP_PCT 150         // the lid shut on a running game: EXP x1.5, the
                                        // kills, mesos and loot as when the game is closed
#define OFFLINE_LID_SHARE_X 4           // (1.0.13) ... and 4x the share of the kill rate (5% -> 20%), up to
#define OFFLINE_LID_PCT_MAX 60          // this; a part kill carries over to the next close
#define OFFLINE_MIN_SECS  60
#define OFFLINE_MAX_KILLS 40000
#define OFFLINE_FIGHT_PCT 40            // share of a kill's time spent in a monster's reach (offline.c HpPerKill)
#define OFFLINE_DANGER_KILLS 5          // a touch of half your HP: auto-hunt manages this many, then is knocked out

enum { AWAY_HUNTED, AWAY_NOT_HUNTING, AWAY_TOWN, AWAY_NO_RATE };

typedef struct {
    u32 secs, counted;          // time away / time that counted (cap)
    u8 hunt;                    // AWAY_*
    u16 level;                  // map hunted on
    u32 rate, pct;              // kills/h measured, % of it hunted while away
    bool estimated;             // no measured rate on this map: the pace is an estimate from today's gear
    u32 kills, exp, meso;
    u16 levels, shinies;
    u16 potions, touch;         // HP items drunk; a touch here at your gear (HP while away)
    bool dry, ko, danger;
    bool lid;                   // the lid was shut on the running game (OFFLINE_LID_EXP_PCT)
    u32 rested;                 // rested EXP banked at the Croft // ran out of HP items / knocked out (hunting stopped) / a touch takes half your HP
    DropTally loot;
    u16 sold;                   // Free Market
    u32 soldMeso;
} OfflineReport;

extern OfflineReport gAway;

// After the saved map is loaded (gLevel = where you left off). secs = Save_OfflineSeconds().
// Returns true if there is something to show.
bool Offline_Run(u32 secs, bool autoWasOn, bool lidShut);   // lidShut: lid.c (more EXP)
bool Offline_PageOpen(void);   // the report page is showing (popups wait)
// (a whole page for "Rested in town: 157 bonus EXP") the report: its page, or just a toast when
// the rested bonus is all there is to say
void Offline_ShowReport(void);
