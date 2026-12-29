// Pie vs Cake (event minigames; MapleStory's Pie vs Cake event, eventgame.h): Pie Lord Tiara's or Cake Boss
// Daniel's page in Millbrook while the event runs. The board (each side's slices, who leads), then your part: join
// a side (once per event), hand your side's slices to its captain (A or the button), the next hand-in prize and the
// time left. The rival captain only teases you.
#include <stdio.h>
#include <string.h>

#include "eventgame.h"
#include "inventory.h"
#include "npc.h"
#include "player.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_slots.h"
#include "gen/assets.h"

#define TALLY_Y 84
#define BAR_Y   108
#define BTN_Y   172

static u8 sHost;                    // PC_PIE / PC_CAKE: whose page this is
static const char *sHostName;
static u32 sStamp;                  // gInvStamp drawn (slices picked up while the page is open)

static const char *SideName(int s) { return s == PC_PIE ? "Pie" : "Cake"; }

static const char *HostLine(void)
{
    int me = PieCake_Joined() ? gEventGame.pcSide : PC_NONE;
    if (!PieCake_Running())
        return "The bake-off is over for this year. Thank you, everyone!";
    if (me == PC_NONE)
        return sHost == PC_PIE ? "Pie is honest: crust, filling, done. Join us, and our pies take the field!"
                               : "Nobody lights candles on a pie! Join us, and our cakes take the field!";
    if (me == sHost)
        return sHost == PC_PIE ? "Pies are loose in the fields. Every one you knock down counts for us!"
                               : "Cakes are loose in the fields. Every one you knock down counts for us!";
    return sHost == PC_PIE ? "You're with Daniel? Pity. Pie would have welcomed you."
                           : "Team Pie, is it? Bold. Wrong, but bold.";
}

static void Draw(void)
{
    char b[64];
    sStamp = gInvStamp;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    snprintf(b, sizeof b, "%s \x81 Pie vs Cake", sHostName ? sHostName : "Pie vs Cake");
    Text_DrawCentered(128, 43, b, TC_GOLD);
    Text_DrawWrappedN(10, 57, 236, HostLine(), TC_WHITE, 2);

    u32 pie, cake;
    PieCake_Tallies(&pie, &cake);
    SubGfx_SetCell(1, ITEM_PIE_SLICE, 10, TALLY_Y + 2, false);
    SubGfx_SetCell(2, ITEM_CAKE_SLICE, 230, TALLY_Y + 2, false);
    UiTip_ClearSpots();
    UiTip_Spot(ITEM_PIE_SLICE, 8, TALLY_Y, 20, 20);
    UiTip_Spot(ITEM_CAKE_SLICE, 228, TALLY_Y, 20, 20);
    Text_Draw(30, TALLY_Y, "Team Pie", TC_GOLD);
    snprintf(b, sizeof b, "%lu", (unsigned long)pie);
    Text_Draw(30, TALLY_Y + 11, b, TC_WHITE);
    Text_DrawRight(226, TALLY_Y, "Team Cake", TC_RED);
    snprintf(b, sizeof b, "%lu", (unsigned long)cake);
    Text_DrawRight(226, TALLY_Y + 11, b, TC_WHITE);
    // the tug bar: pie's share from the left, cake's from the right
    int w = 236, pw = pie + cake ? (int)(w * pie / (pie + cake)) : w / 2;
    Text_FillRect(10, BAR_Y, w, 8, TC_CHIP_EDGE);
    Text_FillRect(11, BAR_Y + 1, pw - 1 > 0 ? pw - 1 : 0, 6, TC_GOLD);
    Text_FillRect(10 + pw, BAR_Y + 1, w - pw - 1 > 0 ? w - pw - 1 : 0, 6, TC_RED);
    if (pie != cake)
        snprintf(b, sizeof b, "%s leads by %lu", pie > cake ? "Pie" : "Cake",
                 (unsigned long)(pie > cake ? pie - cake : cake - pie));
    else
        snprintf(b, sizeof b, "Dead even!");
    Text_DrawCentered(128, BAR_Y + 11, b, TC_MUTED);

    int y = 134;
    bool joined = PieCake_Joined();
    if (joined) {
        int me = gEventGame.pcSide;
        snprintf(b, sizeof b, "You: Team %s \x81 %lu point%s", SideName(me), (unsigned long)gEventGame.pcMine,
                 gEventGame.pcMine == 1 ? "" : "s");
        Text_DrawCentered(128, y, b, me == PC_PIE ? TC_GOLD : TC_RED);
        u32 have = Inv_Count(PieCake_Item(me)), next = PieCake_NextMark();
        if (next)
            snprintf(b, sizeof b, "Slices: %lu (x%d) \x81 next prize at %lu", (unsigned long)have, PC_SLICE_PTS,
                     (unsigned long)next);
        else
            snprintf(b, sizeof b, "Slices: %lu (x%d) \x81 every prize won!", (unsigned long)have, PC_SLICE_PTS);
        Text_DrawCentered(128, y + 12, b, TC_WHITE);
    } else if (PieCake_Running()) {
        Text_DrawCentered(128, y, "Pick a side: one for the whole bake-off.", TC_WHITE);
        Text_DrawCentered(128, y + 12, "The side ahead when it ends wins a prize.", TC_MUTED);
    }
    u32 left = PieCake_SecsLeft();
    if (left) {
        if (left >= 86400)
            snprintf(b, sizeof b, "Ends in %lud %luh", (unsigned long)(left / 86400), (unsigned long)(left % 86400 / 3600));
        else
            snprintf(b, sizeof b, "Ends in %luh %lum", (unsigned long)(left / 3600), (unsigned long)(left % 3600 / 60));
        Text_DrawCentered(128, y + 24, b, TC_MUTED);
    }

    if (PieCake_Running() && !joined) {
        snprintf(b, sizeof b, "Join Team %s", SideName(sHost));
        Text_Pill(40, BTN_Y, 110, 16, TC_CHIP_ON, sHost == PC_PIE ? TC_GOLD : TC_RED);
        Text_DrawCentered(95, BTN_Y + 2, b, TC_WHITE);
    } else if (joined && gEventGame.pcSide == sHost) {
        u32 have = Inv_Count(PieCake_Item(sHost));
        snprintf(b, sizeof b, have ? "Hand in %lu" : "No slices yet", (unsigned long)have);
        Text_Pill(40, BTN_Y, 110, 16, have ? TC_CHIP_ON : TC_CHIP_OFF, have ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(95, BTN_Y + 2, b, have ? TC_WHITE : TC_MUTED);
    }
    Ui_BackPill();                                  // the pages' common Back
}

static void Act(void)
{
    char b[64];
    if (PieCake_Running() && !PieCake_Joined()) {
        if (PieCake_Join(sHost)) {
            Sfx_Play(SND_QUEST_ACCEPT);
            snprintf(b, sizeof b, "You joined Team %s!", SideName(sHost));
            Ui_Toast(b, sHost == PC_PIE ? TC_GOLD : TC_RED);
        }
    } else if (PieCake_Joined() && gEventGame.pcSide == sHost) {
        u16 prize, prizeN, grist;
        u32 n = PieCake_HandIn(&prize, &prizeN, &grist);
        if (!n)
            return;
        if (prize != ITEM_NONE && grist)
            snprintf(b, sizeof b, "+%lu for Team %s! Prizes: %s, %u Grist", (unsigned long)n, SideName(sHost),
                     gItems[prize].name, grist);
        else if (prize != ITEM_NONE)
            snprintf(b, sizeof b, "+%lu for Team %s! Prize: %ux %s", (unsigned long)n, SideName(sHost), prizeN,
                     gItems[prize].name);
        else if (grist)
            snprintf(b, sizeof b, "+%lu for Team %s! Prize: %u Grist", (unsigned long)n, SideName(sHost), grist);
        else
            snprintf(b, sizeof b, "+%lu slice%s for Team %s!", (unsigned long)n, n == 1 ? "" : "s", SideName(sHost));
        Sfx_Play(prize != ITEM_NONE || grist ? SND_QUEST_DONE : SND_PICKUP);
        Ui_Toast(b, TC_GREEN);
    } else
        return;
    Draw();
}

static void Open(void)
{
    SubGfx_Acquire();
    Ui_PagePanel();
    Ui_BackdropDark("bakery");              // the textured pages' look (was the plain parchment)
    Draw();
}

static void Close(void)
{
    SubGfx_HideCell(1);
    SubGfx_HideCell(2);
    SubGfx_Release();
    Npc_EndTalk();                                  // the talk that opened this page is over
}

static void Update(const UiTouch *t)
{
    static u16 sTick;
    if (UiTip_TapSpots(t, 44))                      // a slice: its tooltip
        return;
    if (gUiNav & KEY_A) {
        Act();
        return;
    }
    if (t->down && Ui_In(t->x, t->y, 40, BTN_Y - 2, 110, 20)) {
        Act();
        return;
    }
    if (t->down && Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (sStamp != gInvStamp || (++sTick % 600) == 0)   // slices land in the bag / the town's tallies tick on
        Draw();
}

const UiPageDef gPagePieCake = { Open, Update, Close, NULL, false, true };

void PieCake_Open(int host, const char *hostName)
{
    sHost = (u8)host;
    sHostName = hostName;
    Ui_PushPage(&gPagePieCake);
}
