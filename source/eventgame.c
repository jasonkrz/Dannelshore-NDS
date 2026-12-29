// Event minigames: the Punch King's punches + prizes, Pie vs Cake's sides, tallies and result (eventgame.h).
#include "eventgame.h"
#include <stdio.h>
#include <string.h>

#include "event.h"
#include "festival.h"
#include "fixed.h"
#include "inventory.h"
#include "mail.h"
#include "minigame.h"
#include "player.h"
#include "save.h"
#include "text.h"
#include "gen/assets.h"
#include "gen/tables.h"

EventGameSave gEventGame;

static void Give(u16 item, u16 n)
{
    if (item != ITEM_NONE && n)
        Mail_Overflow(item, Inv_Add(item, n), MSRC_QUEST);    // no room: kept at the mailbox
}

// ================================================================== the Punch King

typedef struct { u16 at, item; u8 n, grist; } Prize;
// one prize per mark, the first time a reading passes it (the highest one not yet given, one per punch)
static const Prize kPunchPrize[4] = {
    { 300, ITEM_NONE, 0, 2 }, { 500, ITEM_ELIXIR, 2, 0 }, { 700, ITEM_NONE, 0, 5 }, { 900, ITEM_POWER_ELIXIR, 1, 10 },
};

u16 EventGame_PunchMark(int k) { return k >= 0 && k < 4 ? kPunchPrize[k].at : 0; }

static void PunchDay(void)
{
    u32 d = Event_Now() / 86400u;
    if (gEventGame.punchDay != d) {
        gEventGame.punchDay = d;
        gEventGame.punchPlays = 0;
    }
}

int EventGame_PunchesLeft(void)
{
    PunchDay();
    return gEventGame.punchPlays >= PUNCH_PLAYS_DAY ? 0 : PUNCH_PLAYS_DAY - gEventGame.punchPlays;
}

bool EventGame_UsePunch(void)
{
    if (!EventGame_PunchesLeft())
        return false;
    gEventGame.punchPlays++;
    Save_RequestSoon();
    return true;
}

void EventGame_StartPunch(void)
{
    if (!EventGame_UsePunch()) {
        Ui_Toast("No punches left today.", TC_MUTED);
        return;
    }
    Mg_StartPunch();
}

// ================================================================== the midway booths

int EventGame_MidwayTickets(void) { return (int)Inv_Count(ITEM_CARNIVAL_TICKET); }
u16 EventGame_MidwayBest(int game) { return game ? gEventGame.ringBest : gEventGame.dartBest; }

bool EventGame_UseMidwayTicket(void)
{
    if (!Inv_Take(ITEM_CARNIVAL_TICKET, 1))
        return false;
    Save_RequestSoon();
    return true;
}

void EventGame_StartMidway(int game)
{
    if (!EventGame_UseMidwayTicket()) {
        Ui_Toast("No carnival tickets", TC_MUTED);
        return;
    }
    Mg_StartMidway(game);
}

int EventGame_MidwayWonToday(void)
{
    u16 d = (u16)(Event_Now() / 86400u);
    if (gEventGame.midDay != d) {
        gEventGame.midDay = d;
        gEventGame.midWon = 0;
    }
    return gEventGame.midWon;
}

u16 EventGame_MidwayResult(int game, int r, bool *best)
{
    u16 *b = game ? &gEventGame.ringBest : &gEventGame.dartBest;
    *best = r > *b;
    if (*best)
        *b = (u16)r;
    Festival_GameReading(1 + game, r);              // the Carnival's "N or better" task counts any midway game
    // a play costs a ticket: 3 / 2 / 1 back at 800 / 550 / 300 (was 4 / 3 / 2 / 1 at 800 / 550 / 300 /
    // 120, a net +2 a play anyone could farm all day), and at most MIDWAY_WON_DAY prize tickets a day
    u16 n = r >= 800 ? 3 : r >= 550 ? 2 : r >= 300 ? 1 : 0;
    int room = MIDWAY_WON_DAY - EventGame_MidwayWonToday();
    if (n > room)
        n = (u16)(room > 0 ? room : 0);
    gEventGame.midWon = (u8)(gEventGame.midWon + n);
    Give(ITEM_CARNIVAL_TICKET, n);
    Save_RequestSoon();
    return n;
}

int EventGame_PunchResult(int r, u32 *meso, u16 *prize, u16 *prizeN, u16 *grist, bool *best)
{
    *meso = r > 0 ? (u32)r / 3 : 0;                 // up to 333 meso a punch
    *prize = ITEM_NONE;
    *prizeN = *grist = 0;
    *best = r > gEventGame.punchBest;
    gPlayer.meso += *meso;
    Festival_GameReading(0, r);                     // the Carnival's "punch N or better" task
    if (*best)
        gEventGame.punchBest = (u16)r;
    int mark = -1;
    for (int k = 3; k >= 0 && mark < 0; k--)
        if (r >= kPunchPrize[k].at && !(gEventGame.punchMarks & (1u << k)))
            mark = k;
    if (mark >= 0) {
        const Prize *p = &kPunchPrize[mark];
        gEventGame.punchMarks |= (u8)(1u << mark);
        *prize = p->item;
        *prizeN = p->n;
        *grist = p->grist;
        Give(p->item, p->n);
        gPlayer.grist += p->grist;
    }
    Ui_HeaderDirty();
    Save_RequestSoon();
    return mark;
}

// ================================================================== Pie vs Cake

int PieCake_Event(void)
{
    static int sEv = -2;
    if (sEv == -2) {
        sEv = -1;
        for (int e = 0; e < EVENT_COUNT; e++)
            if (!strcmp(gEvents[e].name, "Pie vs Cake"))     // events.json pie_vs_cake
                sEv = e;
    }
    return sEv;
}

bool PieCake_Running(void) { return PieCake_Event() >= 0 && Event_Active(PieCake_Event()); }

u16 PieCake_Item(int side) { return side == PC_PIE ? ITEM_PIE_SLICE : side == PC_CAKE ? ITEM_CAKE_SLICE : ITEM_NONE; }

static u32 Hash32(u32 x)
{
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

// The town's slices for a side over the first `hours` of the window starting at `start` (single-player: the rest of
// Millbrook, simulated). Each day has its mood for each side (85-115%), more by day than at night, a little noise each
// hour: the lead swings, and over two weeks ends some tens of slices either way (a keen hunter can swing it).
static u32 Town(u32 start, int side, u32 hours)
{
    u32 n = 0;
    for (u32 h = 0; h < hours; h++) {
        u32 day = h / 24, hod = h % 24;
        u32 mood = 85 + Hash32(start ^ (day * 2654435761u) ^ (u32)side * 0x9E37u) % 31;
        n += (hod < 7 ? 1 : 3) * mood / 100 + Hash32(start + h * 7919u + (u32)side * 104729u) % 2;
    }
    return n * PC_TOWN_SCALE;           // the board counts kills now: the town's hunters, not its slices
}

static bool Window(u32 *start, u32 *end)
{
    int e = PieCake_Event();
    return e >= 0 && Event_Window(e, Event_Now(), start, end) != 0;
}

bool PieCake_Joined(void)
{
    u32 s, e;
    return gEventGame.pcSide != PC_NONE && Window(&s, &e) && gEventGame.pcStart == s && PieCake_Running();
}

void PieCake_Tallies(u32 *pie, u32 *cake)
{
    u32 s, e, now = Event_Now();
    *pie = *cake = 0;
    if (!Window(&s, &e))
        return;
    u32 hours = ((now < e ? now : e) - s) / 3600u;
    *pie = Town(s, PC_PIE, hours);
    *cake = Town(s, PC_CAKE, hours);
    if (gEventGame.pcStart == s) {
        if (gEventGame.pcSide == PC_PIE) *pie += gEventGame.pcMine;
        if (gEventGame.pcSide == PC_CAKE) *cake += gEventGame.pcMine;
    }
}

u32 PieCake_SecsLeft(void)
{
    u32 s, e, now = Event_Now();
    return Window(&s, &e) && now < e ? e - now : 0;
}

bool PieCake_Join(int side)
{
    u32 s, e;
    if (!PieCake_Running() || !Window(&s, &e) || PieCake_Joined())
        return false;
    EventGame_Tick();                               // an older window you were on is settled first
    gEventGame.pcStart = s;
    gEventGame.pcEnd = e;
    gEventGame.pcSide = (u8)side;
    gEventGame.pcMine = 0;
    gEventGame.pcFlags = 0;
    gEventGame.pcMarks = 0;
    Save_RequestSoon();
    return true;
}

// points: a kill of your side's monsters 1, a slice handed in PC_SLICE_PTS
static const Prize kPcPrize[4] = {
    { 50, ITEM_ELIXIR, 1, 0 }, { 150, ITEM_NONE, 0, 3 }, { 300, ITEM_POWER_ELIXIR, 1, 0 }, { 500, ITEM_NONE, 0, 8 },
};

static void Marks(u16 *prize, u16 *prizeN, u16 *grist)
{
    for (int k = 0; k < 4; k++)                     // every prize reached (one hand-in can pass several)
        if (gEventGame.pcMine >= kPcPrize[k].at && !(gEventGame.pcMarks & (1u << k))) {
            gEventGame.pcMarks |= (u8)(1u << k);
            Give(kPcPrize[k].item, kPcPrize[k].n);
            gPlayer.grist += kPcPrize[k].grist;
            *grist += kPcPrize[k].grist;
            if (kPcPrize[k].item != ITEM_NONE) {
                *prize = kPcPrize[k].item;
                *prizeN = kPcPrize[k].n;
            }
        }
}

// a kill of your side's monster (festival.c)
void PieCake_AddKill(void)
{
    if (!PieCake_Joined())
        return;
    gEventGame.pcMine++;
    u16 prize = ITEM_NONE, prizeN = 0, grist = 0;
    Marks(&prize, &prizeN, &grist);
    if (prize != ITEM_NONE || grist) {
        char b[48];
        if (prize != ITEM_NONE)
            snprintf(b, sizeof b, "Bake-off prize: %ux %s", prizeN, gItems[prize].name);
        else
            snprintf(b, sizeof b, "Bake-off prize: %u Grist", grist);
        Ui_Toast(b, TC_GOLD);
        Ui_HeaderDirty();
        Save_RequestSoon();
    }
}

u32 PieCake_NextMark(void)
{
    for (int k = 0; k < 4; k++)
        if (!(gEventGame.pcMarks & (1u << k)))
            return kPcPrize[k].at;
    return 0;
}

u32 PieCake_HandIn(u16 *prize, u16 *prizeN, u16 *grist)
{
    *prize = ITEM_NONE;
    *prizeN = *grist = 0;
    if (!PieCake_Joined())
        return 0;
    u16 it = PieCake_Item(gEventGame.pcSide);
    u32 n = it != ITEM_NONE ? Inv_Count(it) : 0;
    if (n > 0xFFFF)
        n = 0xFFFF;
    if (!n || !Inv_Take(it, (u16)n))
        return 0;
    gEventGame.pcMine += n * PC_SLICE_PTS;
    Marks(prize, prizeN, grist);
    Ui_HeaderDirty();
    Save_RequestSoon();
    return n;
}

// The window you were on has ended: the side ahead wins (a tie goes to you). The result comes by mail: the winners'
// share, or a thank-you for having brought any slices at all.
static void Settle(void)
{
    EventGameSave *g = &gEventGame;
    g->pcFlags |= PCF_SETTLED;
    if (g->pcSide == PC_NONE || g->pcEnd <= g->pcStart)
        return;
    u32 hours = (g->pcEnd - g->pcStart) / 3600u;
    u32 mine = Town(g->pcStart, g->pcSide, hours) + g->pcMine;
    u32 theirs = Town(g->pcStart, g->pcSide == PC_PIE ? PC_CAKE : PC_PIE, hours);
    bool won = mine >= theirs;
    if (!won && !g->pcMine)
        return;                                     // joined, brought nothing, lost: nothing to say
    u16 param = (u16)(g->pcSide | (won ? 4 : 0) | ((g->pcMine > 8191 ? 8191 : g->pcMine) << 3));
    if (won) {
        // (plan 3.1) the winners' Victory Plate (a keepsake) and the side's title feat (achieve.c)
        static const u16 kIt[3] = { ITEM_POWER_ELIXIR, ITEM_ELIXIR, ITEM_NONE }, kN[3] = { 2, 3, 1 };
        u16 it[3] = { kIt[0], kIt[1], g->pcSide == PC_PIE ? ITEM_VICTORY_PLATE_PIE : ITEM_VICTORY_PLATE_CAKE };
        Mail_Send(MAIL_EVENT, param, it, kN, 3, 3000);
        g->pcWins |= (u8)(1u << (g->pcSide - 1));
    } else {
        static const u16 kIt[1] = { ITEM_ELIXIR }, kN[1] = { 2 };
        Mail_Send(MAIL_EVENT, param, kIt, kN, 1, 500);
    }
    Save_RequestSoon();
}

void EventGame_Tick(void)
{
    if (gEventGame.pcSide != PC_NONE && !(gEventGame.pcFlags & PCF_SETTLED) && gEventGame.pcEnd &&
        Event_Now() >= gEventGame.pcEnd)
        Settle();
}

