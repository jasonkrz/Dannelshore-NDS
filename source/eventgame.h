// Event minigames,
// on the event calendar (content/events.json, event.c):
//
//  - The Punch King (Carnival Fair, Oakhaven's carnival corner): MapleStory's punching machine. A power meter, then a
//    timing strike (mg_punch.c, a minigame on the bottom screen); the machine reads 0-999. PUNCH_PLAYS_DAY punches a
//    day (DS-clock days), the best reading kept per hero, a little meso every punch and a prize the first time a
//    reading passes each mark (300 / 500 / 700 / 900).
//  - Pie vs Cake (Millbrook): while it runs monsters drop pie and cake slices (events.json "drops"). Join Pie Lord
//    Tiara's or Cake Boss Daniel's side and hand them your side's slices (ui_piecake.c). The town's own tallies are
//    simulated from the clock (single-player: seeded by the year, they swing day to day); yours add to your side's.
//    Prizes at 10 / 30 / 60 / 100 slices; when the event ends the side ahead wins and the result comes by mail.
//
// Saved in SaveData v42 (EventGameSave, save.c).
#pragma once
#include <nds.h>
#include "ui_common.h"

#define PUNCH_PLAYS_DAY 3
#define MIDWAY_WON_DAY 12          // prize tickets the midway booths pay a day, at most
#define PUNCH_MAX 999

enum { PC_NONE, PC_PIE, PC_CAKE };

typedef struct {
    u16 punchBest;              // best reading (0-999)
    u8 punchPlays;              // punches used on punchDay
    u8 punchMarks;              // bit k: the prize for reading kPunchMark[k] was given
    u32 punchDay;               // DS-clock day (t / 86400) the plays count for
    u32 pcStart, pcEnd;         // Pie vs Cake: the window you joined, DS-clock seconds [start, end) (0 = none)
    u32 pcMine;                 // slices you handed in that window
    u8 pcSide;                  // PC_PIE / PC_CAKE (PC_NONE: not joined)
    u8 pcFlags;                 // PCF_*
    u8 pcMarks;                 // bit k: the hand-in prize at kPcMark[k] slices was given
    u8 pcWins;                  // bit PC_PIE - 1 / PC_CAKE - 1: that side won a year you were on it (ever)
    u16 dartBest, ringBest;     // the Carnival's Dart Toss / Ring Toss best, 0-999 (ever)
    u16 midDay;                 // DS-clock day (t / 86400, low 16 bits) midWon counts for
    u8 midWon;                  // midway prize tickets won on midDay (MIDWAY_WON_DAY at most)
    u8 _r0;
} EventGameSave;                // 32 B
enum { PCF_SETTLED = 1 };       // the result letter was sent (or there was nothing to send)

extern EventGameSave gEventGame;

void EventGame_Tick(void);              // once a second (Events_Tick): settles a finished Pie vs Cake

// ---- the Punch King
void EventGame_StartPunch(void);
// the Carnival's midway booths (mg_midway.c): a carnival ticket a play; the reading pays tickets back
void EventGame_StartMidway(int game);   // 0 = Dart Toss, 1 = Ring Toss (a ticket, else a toast)
bool EventGame_UseMidwayTicket(void);   // another play from the result card
int EventGame_MidwayTickets(void);
u16 EventGame_MidwayBest(int game);
u16 EventGame_MidwayResult(int game, int reading, bool *best);   // tickets paid
int EventGame_MidwayWonToday(void);     // prize tickets the booths paid today (0..MIDWAY_WON_DAY)        // the machine's NPC: a punch, if you have one left today
int EventGame_PunchesLeft(void);
bool EventGame_UsePunch(void);          // count one of today's punches (false = none left)
u16 EventGame_PunchMark(int k);         // the k-th prize mark (300 / 500 / 700 / 900)
// A punch landed (minigame.c result): the reading. Fills *meso / *prize (ITEM_NONE) / *grist / *best (a new best);
// returns the mark index passed for the first time (-1 none).
int EventGame_PunchResult(int reading, u32 *meso, u16 *prize, u16 *prizeN, u16 *grist, bool *best);

// ---- Pie vs Cake
int PieCake_Event(void);                // its index in gEvents (-1 = not in the content)
bool PieCake_Running(void);
void PieCake_Tallies(u32 *pie, u32 *cake);   // the board now (the town's + yours)
u16 PieCake_Item(int side);             // that side's slice (ITEM_NONE if missing)
bool PieCake_Joined(void);              // on a side in the window running now
bool PieCake_Join(int side);
// Hand in your side's slices: returns how many; *prize / *prizeN / *grist = a hand-in prize reached (ITEM_NONE / 0)
u32 PieCake_HandIn(u16 *prize, u16 *prizeN, u16 *grist);
u32 PieCake_NextMark(void);             // points (in all) for the next prize, 0 = all given
void PieCake_AddKill(void);             // a kill of your side's monster: a point on the board
#define PC_SLICE_PTS  5                 // a slice handed in counts as this many kills
#define PC_TOWN_SCALE 40                // the simulated town's hunters (its old slice rate x this)             // slices (in all) for the next hand-in prize, 0 = all given
u32 PieCake_SecsLeft(void);
void PieCake_Open(int host, const char *hostName);   // a captain's page (ui_piecake.c)
extern const UiPageDef gPagePieCake;
