// The Festival Herald (festival.h). The page:
//   the festival's name and the Herald's line, the time left;
//   today's tasks: what, how far, its pay; a ready one is claimed by tapping its row (A: the first ready one);
//   the community meter: the board's count, the next tier and the perks on now;
//   Stall (the token shop), Capsule (a pull; its pity count), and the festival's own button: Gauntlet (armed for
//   the next field), Scarecrow (the contest's builder: your Etc drops in two columns, tap up to five onto the
//   scarecrow, the judge's score as you go, Enter), Crop (the prize crop: Water, feed it a drop by tapping it,
//   Show once ripe), or the boss of the day's zone.
// Between festivals: the next one on the calendar and when it starts.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "event.h"
#include "festival.h"
#include "inventory.h"
#include "npc.h"
#include "player.h"
#include "save.h"
#include "shop.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "ui_herald.h"
#include "ui_slots.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define TASK_Y   84
#define TASK_H   14
#define METER_Y  142
#define BTN_Y    172
#define BTN_W    58

static const char *sName;
static u32 sStamp;                  // gInvStamp drawn
static char sLast[56];              // the last result line (a pull, a claim)
static u8 sLastColor;
// the scarecrow builder (Festival_HasCrow)
#define CROW_LIST 20                // drops listed (two columns of ten)
#define CROW_Y    70
#define CROW_ROW  9
static bool sCrow, sCrop;          // the scarecrow builder / the prize crop page (both list your drops)
static bool sGifts;                 // Frostfall's gift list
static bool sFires, sCard;          // Midsummer's bonfire map, the Anniversary's stamp card
#define GIFT_Y   66
#define GIFT_H   9
static u16 sCrowList[CROW_LIST];
static u8 sCrowN;
static u16 sCrowOn[CROW_PIECES];
static u8 sCrowOnN;


static void Dur(char *b, int n, u32 s)
{
    if (s >= 86400)
        snprintf(b, n, "%lud %luh", (unsigned long)(s / 86400), (unsigned long)(s % 86400 / 3600));
    else
        snprintf(b, n, "%luh %lum", (unsigned long)(s / 3600), (unsigned long)(s % 3600 / 60));
}

static const char *ZoneName(u16 zone)
{
    for (int i = 0; i < LEVEL_COUNT; i++)
        if (gLevels[i].zone == zone && gLevels[i].wx >= 0)
            return gLevels[i].name;
    for (int i = 0; i < LEVEL_COUNT; i++)
        if (gLevels[i].zone == zone)
            return gLevels[i].name;
    return "?";
}

static const char *ThirdButton(void)
{
    const FestivalDef *d = Festival_Def();
    if (!d)
        return NULL;
    if (d->rushTier[0])
        return Festival_RushOn(NULL, NULL) ? "On!" : Festival_RushArmed() ? "Armed" : "Gauntlet";
    if (Festival_HasCrow())
        return "Scarecrow";
    if (Festival_HasCrop())
        return "Crop";
    if (Festival_GiftCount())                       // the boss's zone is on its task row
        return "Gifts";
    if (d->fires)
        return "Fires";
    if (d->cardN)
        return "Card";
    if (d->boss)
        return "Boss";
    return NULL;
}

static void DrawOff(void)
{
    char b[64], t[24];
    snprintf(b, sizeof b, "%s", sName ? sName : "Festival Herald");
    Text_DrawCentered(128, 43, b, TC_GOLD);
    u32 secs;
    int f = Festival_Next(&secs);
    if (f < 0) {
        Text_DrawWrappedN(10, 60, 236, "\"No festival on the calendar. Rest up, friend.\"", TC_WHITE, 2);
        return;
    }
    Text_DrawWrappedN(10, 60, 236, "\"Between festivals! Here's what's coming. I'll be in my festival best when it starts.\"",
                      TC_WHITE, 2);
    Dur(t, sizeof t, secs);
    snprintf(b, sizeof b, "Next: %s", gEvents[gFestivals[f].event].name);
    Text_DrawCentered(128, 92, b, TC_GOLD);
    snprintf(b, sizeof b, "in %s", t);
    Text_DrawCentered(128, 104, b, TC_MUTED);
    char sch[40];
    Event_Schedule(gFestivals[f].event, sch, sizeof sch);
    Text_DrawCentered(128, 116, sch, TC_MUTED);
    // the year at a glance: each festival's name and dates, two columns
    for (int k = 0; k < FESTIVAL_COUNT && k < 10; k++) {
        int x = k % 2 ? 130 : 8, y = 130 + (k / 2) * 8;
        const EventDef *e = &gEvents[gFestivals[k].event];
        static const char *const kMon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct",
                                              "Nov", "Dec" };
        snprintf(b, sizeof b, "%s %u %s", kMon[(e->dateFrom / 100 + 11) % 12], e->dateFrom % 100, e->name);
        Text_SetSmall(true);
        Text_DrawEllipsis(x, y, 118, b, k == f ? TC_GOLD : TC_MUTED);
        Text_SetSmall(false);
    }
    // Festival Marks: what you hold, then Trade (tokens 5: 1) / Stall / Capsule (gFestOff)
    u16 mark = Festival_MarkItem();
    if (mark != ITEM_NONE) {
        SubGfx_SetCell(1, mark, 8, 88, false);
        UiTip_Spot(mark, 6, 87, 20, 14);
        snprintf(b, sizeof b, "%lu", (unsigned long)Inv_Count(mark));
        Text_Draw(26, 91, b, TC_GOLD);
    }
    for (int i = 0; i < 3; i++) {
        bool on = mark != ITEM_NONE && (i != 1 || Festival_OffStall()) &&
                  (i != 2 || Inv_Count(mark) >= gFestOff.capCost);
        if (i == 2)
            snprintf(t, sizeof t, "Capsule %u", gFestOff.capCost);
        const char *l = i == 0 ? "Trade" : i == 1 ? "Stall" : t;
        int x = 8 + i * (BTN_W + 4);
        Text_Pill(x, BTN_Y, BTN_W, 16, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
        bool small = Text_Width(l) > BTN_W - 4;
        Text_SetSmall(small);
        Text_DrawCentered(x + BTN_W / 2, BTN_Y + (small ? 4 : 2), l, on ? TC_WHITE : TC_MUTED);
        Text_SetSmall(false);
    }
}

static void CrowFill(void)
{
    sCrowN = 0;
    static const u8 kTabs[2] = { ITYPE_ETC, INV_LIFE };    // (drops that are reagents live in the Life tab)
    for (int ti = 0; ti < 2; ti++)
    for (int i = 0; i < gInv.capacity[kTabs[ti]] && sCrowN < CROW_LIST; i++) {
        u16 it = gInv.slot[kTabs[ti]][i].item;
        if (it == ITEM_EMPTY || !Festival_CrowPiece(it))
            continue;
        bool dup = false;
        for (int k = 0; k < sCrowN; k++)
            dup |= sCrowList[k] == it;
        if (!dup)
            sCrowList[sCrowN++] = it;
    }
    u8 keep = 0;                                    // pieces no longer held come off
    for (int k = 0; k < sCrowOnN; k++)
        if (Inv_Count(sCrowOn[k]))
            sCrowOn[keep++] = sCrowOn[k];
    sCrowOnN = keep;
}

static bool CrowHas(u16 it)
{
    for (int k = 0; k < sCrowOnN; k++)
        if (sCrowOn[k] == it)
            return true;
    return false;
}

static void DrawCrow(void)
{
    char b[72];
    CrowFill();
    snprintf(b, sizeof b, "Scarecrow contest \x81 The judge likes %s", gCrowStyle[Festival_CrowTaste()]);
    Text_DrawCentered(128, 43, b, TC_GOLD);
    snprintf(b, sizeof b, "Today's best: %u", gFest.crowBest);
    Text_DrawCentered(128, 55, b, TC_MUTED);
    Text_SetSmall(true);
    if (!sCrowN)
        Text_DrawCentered(128, CROW_Y + 20, "No monster drops in the bag", TC_MUTED);
    for (int i = 0; i < sCrowN; i++) {
        int x = i < 10 ? 6 : 130, y = CROW_Y + (i % 10) * CROW_ROW;
        bool on = CrowHas(sCrowList[i]);
        int st = Festival_CrowStyleOf(sCrowList[i]);
        if (on)
            Text_FillRect(x - 1, y - 1, 122, CROW_ROW, TC_CHIP_ON);
        Text_DrawEllipsis(x, y, 88, gItems[sCrowList[i]].name, on ? TC_GOLD : TC_WHITE);
        Text_DrawRight(x + 118, y, gCrowStyle[st], st == Festival_CrowTaste() ? TC_GREEN : TC_MUTED);
    }
    Text_SetSmall(false);
    int score = Festival_CrowScore(sCrowOn, sCrowOnN);
    snprintf(b, sizeof b, "%u/%u pieces \x81 Score %d", sCrowOnN, CROW_PIECES, score);
    Text_DrawFit(8, BTN_Y - 12, 240, sLast[0] ? sLast : b, sLast[0] ? sLastColor : TC_WHITE);
    bool can = sCrowOnN > 0;
    Text_Pill(8, BTN_Y, BTN_W, 16, can ? TC_CHIP_ON : TC_CHIP_OFF, can ? TC_GOLD : TC_CHIP_EDGE);
    Text_DrawCentered(8 + BTN_W / 2, BTN_Y + 2, "Enter", can ? TC_WHITE : TC_MUTED);
    Text_Pill(12 + BTN_W, BTN_Y, BTN_W, 16, TC_CHIP_OFF, TC_CHIP_EDGE);
    Text_DrawCentered(12 + BTN_W + BTN_W / 2, BTN_Y + 2, "Done", TC_WHITE);
    Ui_BackPill();
}

static void DrawCrop(void)
{
    char b[72];
    CrowFill();
    sCrowOnN = 0;
    if (gFest.cropShown)
        snprintf(b, sizeof b, "Your %s \x81 %s", Festival_CropName(), gFest.cropShown <= 3 ?
                 (const char *[]){ "1st prize!", "2nd prize", "3rd prize" }[gFest.cropShown - 1] : "shown");
    else if (gFest.cropDays >= CROP_DAYS)
        snprintf(b, sizeof b, "Your %s \x81 ripe!", Festival_CropName());
    else
        snprintf(b, sizeof b, "Your %s \x81 day %u/%u", Festival_CropName(), gFest.cropDays, CROP_DAYS);
    Text_DrawCentered(128, 43, b, TC_GOLD);
    snprintf(b, sizeof b, "Quality %u \x81 fed today %u/%u", gFest.cropQual, gFest.cropFed, CROP_FEED);
    Text_DrawCentered(128, 55, b, TC_MUTED);
    Text_SetSmall(true);
    if (!sCrowN)
        Text_DrawCentered(128, CROW_Y + 20, "No monster drops in the bag", TC_MUTED);
    for (int i = 0; i < sCrowN; i++) {
        int x = i < 10 ? 6 : 130, y = CROW_Y + (i % 10) * CROW_ROW;
        Text_DrawEllipsis(x, y, 96, gItems[sCrowList[i]].name, TC_WHITE);
        snprintf(b, sizeof b, "+%u", 2 + 2 * gItems[sCrowList[i]].rarity);
        Text_DrawRight(x + 118, y, b, TC_GREEN);
    }
    Text_SetSmall(false);
    if (sLast[0])
        Text_DrawFit(8, BTN_Y - 12, 240, sLast, sLastColor);
    bool water = !(gFest.dayFlags & FDAY_WATER), show = !gFest.cropShown && gFest.cropDays >= CROP_DAYS;
    const char *lab[3] = { "Water", "Show", "Done" };
    bool on[3] = { water, show, true };
    for (int i = 0; i < 3; i++) {
        int x = 8 + i * (BTN_W + 4);
        Text_Pill(x, BTN_Y, BTN_W, 16, on[i] ? TC_CHIP_ON : TC_CHIP_OFF, on[i] ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawCentered(x + BTN_W / 2, BTN_Y + 2, lab[i], on[i] ? TC_WHITE : TC_MUTED);
    }
    Ui_BackPill();
}

// Frostfall's gifts: one row per townsperson, what they'd like; tap a row to wrap and send
static void DrawGifts(void)
{
    char b[72];
    const FestivalDef *d = Festival_Def();
    Text_DrawCentered(128, 43, "Wrap a gift", TC_GOLD);
    u16 tok = Festival_Token();
    snprintf(b, sizeof b, "%d %s and one thing they'd like. A letter comes back.", GIFT_RIBBONS,
             tok != ITEM_NONE ? gItems[tok].name : "tokens");
    Text_SetSmall(true);
    Text_DrawWrappedN(8, 54, 240, b, TC_MUTED, 1);
    for (int k = 0; d && k < d->giftCount; k++) {
        const FestGift *g = &d->gifts[k];
        int y = GIFT_Y + k * GIFT_H;
        bool sent = Festival_GiftSent(k);
        int want = -1;
        for (int i = 0; i < ITEM_COUNT; i++)
            if (gItemHash[i] == g->want) {
                want = i;
                break;
            }
        bool can = !sent && tok != ITEM_NONE && Inv_Count(tok) >= GIFT_RIBBONS && want >= 0 && Inv_Count((u16)want);
        Text_DrawEllipsis(10, y, 104, Festival_GiftThen(g) ? g->thenName : g->name, sent ? TC_MUTED : TC_WHITE);
        snprintf(b, sizeof b, "%s", want >= 0 ? gItems[want].name : "?");
        Text_DrawEllipsis(118, y, 92, b, can ? TC_GOLD : TC_MUTED);
        Text_DrawRight(246, y, sent ? "Sent" : want >= 0 ? (Inv_Count((u16)want) ? "Have" : "-") : "",
                       sent ? TC_GREEN : TC_MUTED);
    }
    Text_SetSmall(false);
    if (sLast[0])
        Text_DrawFit(8, BTN_Y + 2, 180, sLast, sLastColor);
    Ui_BackPill();
}

// Midsummer's bonfire map: every bonfire by its zone, lit this Midsummer or not, two columns
static void DrawFires(void)
{
    char b[48];
    FestFire f[16];
    int n = Festival_Fires(f, 16), lit = 0;
    for (int i = 0; i < n; i++)
        lit += f[i].lit;
    snprintf(b, sizeof b, "Bonfires lit: %d / %d", lit, n);
    Text_DrawCentered(128, 43, b, TC_GOLD);
    Text_SetSmall(true);
    int heart, bad, hl = Festival_FiresLit(4, &heart), bl = Festival_FiresLit(3, &bad);
    snprintf(b, sizeof b, "Heartland %d / %d    Badlands %d / %d", hl, heart, bl, bad);
    Text_DrawCentered(128, 54, b, TC_MUTED);
    for (int i = 0; i < n; i++) {
        int x = i < (n + 1) / 2 ? 10 : 132, y = GIFT_Y + (i < (n + 1) / 2 ? i : i - (n + 1) / 2) * 12;
        Text_FillRect(x, y + 1, 6, 6, f[i].lit ? TC_GOLD : TC_CHIP_EDGE);
        Text_DrawEllipsis(x + 10, y, 84, gLevels[f[i].level].name, f[i].lit ? TC_WHITE : TC_MUTED);
        Text_DrawRight(x + 116, y, f[i].lit ? "Lit" : "-", f[i].lit ? TC_GOLD : TC_MUTED);
    }
    Text_SetSmall(false);
    Ui_BackPill();
}

// the Anniversary's stamp card: a box a day of the window, stamped the days you claimed a task
static void DrawCard(void)
{
    char b[48];
    const FestivalDef *d = Festival_Def();
    if (!d)
        return;
    int n = Festival_CardStamps(), today = Festival_CardToday();
    snprintf(b, sizeof b, "Stamp card: %d / %u", n, d->cardN);
    Text_DrawCentered(128, 43, b, TC_GOLD);
    for (int k = 0; k < 2; k++) {
        u16 it = ITEM_NONE;
        for (int i = 0; i < ITEM_COUNT && d->cardAt[k]; i++)
            if (gItemHash[i] == d->cardItem[k]) { it = (u16)i; break; }
        if (it == ITEM_NONE)
            continue;
        snprintf(b, sizeof b, "%u stamps: %ux %s", d->cardAt[k], d->cardItemN[k], gItems[it].name);
        Text_SetSmall(true);
        Text_DrawFit(10, 136 + k * 10, 236, b, n >= d->cardAt[k] ? TC_GREEN : TC_MUTED);
        Text_SetSmall(false);
    }
    u32 ws, we;
    int days = Event_Window(d->event, Event_Now(), &ws, &we) && we > ws ? (int)((we - ws + 86399) / 86400) : 17;
    if (days > 18)
        days = 18;                                  // two rows of nine
    for (int k = 0; k < days; k++) {
        int x = 14 + (k % 9) * 26, y = 60 + (k / 9) * 34;
        bool on = Festival_CardStamped(k);
        Text_Pill(x, y, 22, 26, on ? TC_CHIP_ON : TC_CHIP_OFF, k == today ? TC_GOLD : TC_CHIP_EDGE);
        snprintf(b, sizeof b, "%d", k + 1);
        Text_SetSmall(true);
        Text_DrawCentered(x + 11, y + 2, b, on ? TC_GOLD : TC_MUTED);
        Text_SetSmall(false);
        if (on)
            Text_FillRect(x + 7, y + 14, 8, 8, TC_RED);
    }
    Ui_BackPill();
}

static void Draw(void)
{
    char b[72], t[24];
    sStamp = gInvStamp;
    if ((sFires || sCard) && Festival_Def()) {
        Text_FillRect(0, 40, 256, 152, TC_CLEAR);
        SubGfx_HideCell(1);
        UiTip_ClearSpots();
        if (sFires)
            DrawFires();
        else
            DrawCard();
        return;
    }
    sFires = sCard = false;
    if (sGifts && Festival_GiftCount()) {
        Text_FillRect(0, 40, 256, 152, TC_CLEAR);
        SubGfx_HideCell(1);
        UiTip_ClearSpots();
        DrawGifts();
        return;
    }
    sGifts = false;
    if (sCrop && Festival_HasCrop()) {
        Text_FillRect(0, 40, 256, 152, TC_CLEAR);
        SubGfx_HideCell(1);
        UiTip_ClearSpots();
        DrawCrop();
        return;
    }
    sCrop = false;
    if (sCrow && Festival_HasCrow()) {
        Text_FillRect(0, 40, 256, 152, TC_CLEAR);
        SubGfx_HideCell(1);
        UiTip_ClearSpots();
        DrawCrow();
        return;
    }
    sCrow = false;
    Text_FillRect(0, 40, 256, 152, TC_CLEAR);
    SubGfx_HideCell(1);
    UiTip_ClearSpots();
    const FestivalDef *d = Festival_Def();
    if (!d) {
        DrawOff();
        Ui_BackPill();
        return;
    }
    snprintf(b, sizeof b, "%s \x81 %s", sName ? sName : "Herald", gEvents[d->event].name);
    Text_DrawCentered(128, 41, b, TC_GOLD);         // (2 px up, the line under it 1 px down: they touched)
    Text_SetSmall(true);                            // (small: two lines fit above the token row)
    Text_DrawWrappedN(8, 55, 240, d->blurb, TC_WHITE, 2);
    Text_SetSmall(false);
    // the token, how many you hold, time left
    u16 tok = Festival_Token();
    if (tok != ITEM_NONE) {
        SubGfx_SetCell(1, tok, 8, 68, false);
        UiTip_Spot(tok, 6, 67, 20, 14);
        snprintf(b, sizeof b, "%lu", (unsigned long)Inv_Count(tok));
        Text_Draw(26, 71, b, TC_GOLD);
        if (d->capPity && d->capCount) {           // pulls to the capsule's guaranteed top prize
            int w = Text_Width(b);
            snprintf(b, sizeof b, "\x81 capsule top prize in %u", d->capPity - gFest.capPity);
            Text_SetSmall(true);
            Text_Draw(30 + w, 73, b, TC_MUTED);
            Text_SetSmall(false);
        }
    }
    Dur(t, sizeof t, Festival_SecsLeft());
    snprintf(b, sizeof b, "Ends in %s", t);
    Text_DrawRight(246, 71, b, TC_MUTED);

    // today's tasks
    for (int k = 0; k < d->taskCount; k++) {
        int y = TASK_Y + k * TASK_H, goal, n = Festival_TaskProgress(k, &goal);
        bool done = Festival_TaskDone(k), ready = Festival_TaskReady(k);
        Text_Pill(6, y, 244, TASK_H - 2, ready ? TC_CHIP_ON : TC_CHIP_OFF, ready ? TC_GOLD : TC_CHIP_EDGE);
        const FestTask *ts = &d->tasks[k];
        if (ts->kind == FTASK_HANDIN && Festival_TaskWant(k) != ITEM_NONE)
            snprintf(b, sizeof b, "%s: %s", ts->text, gItems[Festival_TaskWant(k)].name);
        else if (ts->kind == FTASK_PRANK)               // the Mischief List: today's three names
            Festival_PrankText(b, sizeof b);
        else if (ts->kind == FTASK_BOSS && Festival_BossZone())
            snprintf(b, sizeof b, "%s (%s)", ts->text, ZoneName(Festival_BossZone()));
        else
            snprintf(b, sizeof b, "%s", ts->text);
        bool small = Text_Width(b) > 168;                // the Mischief List's three names: small print
        Text_SetSmall(small);
        Text_DrawEllipsis(10, y + (small ? 3 : 1), 168, b, done ? TC_MUTED : TC_WHITE);
        Text_SetSmall(false);
        if (done)
            snprintf(b, sizeof b, "Done");
        else if (ts->kind == FTASK_TIDE && !Festival_TideBehind())   // pays only while your side trails
            snprintf(b, sizeof b, "Ahead");
        else if (ready)
            snprintf(b, sizeof b, "Claim +%u", ts->pay);
        else
            snprintf(b, sizeof b, "%d/%d +%u", n > goal ? goal : n, goal, ts->pay);
        Text_DrawRight(246, y + 1, b, done ? TC_GREEN : ready ? TC_GOLD : TC_MUTED);
    }

    // the community meter
    if (d->meterName) {
        int tier;
        u32 m = Festival_Meter(&tier);
        u32 next = tier < d->tierCount ? d->tiers[tier].at : 0, prev = tier ? d->tiers[tier - 1].at : 0;
        char n1[16], n2[16];
        Ui_FormatThousands(n1, sizeof n1, m);
        if (next) {
            Ui_FormatThousands(n2, sizeof n2, next);
            snprintf(b, sizeof b, "%s %s / %s", d->meterName, n1, n2);
        } else
            snprintf(b, sizeof b, "%s %s \x81 all tiers!", d->meterName, n1);
        Text_DrawFit(8, METER_Y, 240, b, TC_GOLD);
        int w = 240, fill = next ? (int)((u64)(m - prev) * (w - 2) / (next - prev)) : w - 2;
        Text_FillRect(8, METER_Y + 11, w, 6, TC_CHIP_EDGE);
        Text_FillRect(9, METER_Y + 12, fill > 0 ? fill : 0, 4, TC_GOLD);
        for (int k = 0; k < d->tierCount; k++)      // pips: the tiers passed
            Text_FillRect(8 + 8 * k, METER_Y + 19, 6, 3, k < tier ? TC_GREEN : TC_CHIP_EDGE);
        if (tier && d->tiers[tier - 1].perk && !sLast[0])       // (a result line takes its place)
        {
            Text_SetSmall(true);                    // (the perks run long)
            Text_DrawEllipsis(8 + 8 * d->tierCount + 4, METER_Y + 18, 236 - 8 * d->tierCount, d->tiers[tier - 1].perk,
                              TC_GREEN);
            Text_SetSmall(false);
        }
    }

    // the result line, then the buttons
    if (sLast[0])
        Text_DrawFit(d->meterName ? 12 + 8 * d->tierCount : 8, d->meterName ? METER_Y + 17 : BTN_Y - 12,
                     d->meterName ? 236 - 8 * d->tierCount : 240, sLast, sLastColor);
    const char *third = ThirdButton();
    for (int i = 0; i < 3; i++) {
        const char *l = i == 1 ? NULL : i == 2 ? third : "Stall";
        if (i == 2 && !l)
            continue;
        bool on = true;
        if (i == 0)
            on = d->shop && Shop_ById(d->shop) >= 0;
        if (i == 1) {
            on = d->capCount && tok != ITEM_NONE && Inv_Count(tok) >= d->capCost;
            if (d->capCount)
                snprintf(t, sizeof t, "Capsule %u", d->capCost);
            else
                snprintf(t, sizeof t, "Capsule");
            l = t;
        }
        int x = 8 + i * (BTN_W + 4);
        Text_Pill(x, BTN_Y, BTN_W, 16, on ? TC_CHIP_ON : TC_CHIP_OFF, on ? TC_GOLD : TC_CHIP_EDGE);
        bool small = Text_Width(l) > BTN_W - 4;     // ("Capsule 10", "Scarecrow")
        Text_SetSmall(small);
        Text_DrawCentered(x + BTN_W / 2, BTN_Y + (small ? 4 : 2), l, on ? TC_WHITE : TC_MUTED);
        Text_SetSmall(false);
    }
    Ui_BackPill();
}

static void Say(u8 color, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(sLast, sizeof sLast, fmt, ap);
    va_end(ap);
    sLastColor = color;
}

static void Claim(int k)
{
    const FestivalDef *d = Festival_Def();
    int pay = Festival_Claim(k);
    if (pay) {
        Say(TC_GREEN, "+%d %s", pay, gItems[Festival_Token()].name);
        Ui_HeaderDirty();
    } else if (d && Festival_TaskDone(k))
        Say(TC_MUTED, "Done for today");
    else
        Say(TC_MUTED, "Not yet");
    Draw();
}

static void Pull(void)
{
    const FestivalDef *d = Festival_Def();
    u16 item, n;
    bool top;
    int r = Festival_Pull(&item, &n, &top);
    if (r == 1 && item != ITEM_NONE) {
        if (n > 1)
            Say(top ? TC_GOLD : TC_GREEN, "%s%ux %s", top ? "Jackpot! " : "", n, gItems[item].name);
        else
            Say(top ? TC_GOLD : TC_GREEN, "%s%s", top ? "Jackpot! " : "", gItems[item].name);
        if (top)
            Ui_Toast(sLast, TC_GOLD);
    } else if (d && d->capCount)
        Say(TC_RED, "Needs %u %s", d->capCost, gItems[Festival_Token()].name);
    Draw();
}

static void Third(void)
{
    const FestivalDef *d = Festival_Def();
    if (!d)
        return;
    if (!d->rushTier[0] && !Festival_HasCrow() && Festival_HasCrop()) {
        sCrop = true;
        sLast[0] = 0;
        Draw();
        return;
    }
    if (!d->rushTier[0] && !Festival_HasCrow() && !Festival_HasCrop() && !Festival_GiftCount() &&
        (d->fires || d->cardN)) {
        sFires = d->fires;
        sCard = !d->fires;
        Draw();
        return;
    }
    if (!d->rushTier[0] && !Festival_HasCrow() && !Festival_HasCrop() && Festival_GiftCount()) {
        sGifts = true;
        sLast[0] = 0;
        Draw();
        return;
    }
    if (!d->rushTier[0] && Festival_HasCrow()) {
        sCrow = true;
        sCrowOnN = 0;
        sLast[0] = 0;
        Draw();
        return;
    }
    if (d->rushTier[0]) {
        if (Festival_RushOn(NULL, NULL))
            Say(TC_MUTED, "A Gauntlet is under way");
        else if (Festival_ArmRush())
            Say(TC_GOLD, "Gauntlet armed");
        Draw();
        return;
    }
    if (d->boss) {
        u16 z = Festival_BossZone();
        if (gFest.dayFlags & FDAY_BOSS)
            Say(TC_GREEN, "%s fell today. Back tomorrow.", Festival_BossName());
        else if (z)
            Say(TC_GOLD, "%s: %s today", Festival_BossName(), ZoneName(z));
        Draw();
    }
}

// between festivals: the Mark buttons
static void OffButton(int i)
{
    u16 mark = Festival_MarkItem();
    if (mark == ITEM_NONE)
        return;
    char b[56];
    if (i == 0) {
        int used, made = Festival_Exchange(&used);
        if (made) {
            snprintf(b, sizeof b, "%d tokens: +%d %s", used, made, gItems[mark].name);   // (toasts: no  glyph)
            Ui_Toast(b, TC_GOLD);
            Ui_HeaderDirty();
        } else
            Ui_Toast("No festival tokens to trade", TC_MUTED);
    } else if (i == 1) {
        int s = Shop_ById(gFestOff.shop);
        if (s >= 0) {
            Shop_SetOpen(s);
            Ui_PushPageOver(&gPageShop);
            return;
        }
    } else {
        u16 item, n;
        bool top;
        if (Festival_OffPull(&item, &n, &top) == 1 && item != ITEM_NONE) {
            if (n > 1)
                snprintf(b, sizeof b, "%s%ux %s", top ? "Jackpot! " : "", n, gItems[item].name);
            else
                snprintf(b, sizeof b, "%s%s", top ? "Jackpot! " : "", gItems[item].name);
            Ui_Toast(b, top ? TC_GOLD : TC_GREEN);
        } else {
            snprintf(b, sizeof b, "Needs %u %s", gFestOff.capCost, gItems[mark].name);
            Ui_Toast(b, TC_RED);
        }
    }
    Draw();
}

static void Stall(void)
{
    const FestivalDef *d = Festival_Def();
    int s = d && d->shop ? Shop_ById(d->shop) : -1;
    if (s < 0)
        return;
    Shop_SetOpen(s);
    Ui_PushPageOver(&gPageShop);            // Leave comes back here
}

static void Open(void)
{
    SubGfx_Acquire();
    Ui_PagePanel();
    const FestivalDef *d = Festival_Def();
    if (!d || !Ui_BackdropDark(gEvents[d->event].key))
        Ui_BackdropDark("bakery");
    sLast[0] = 0;
    sCrow = sCrop = sGifts = sFires = sCard = false;
    Draw();
}

static void Close(void)
{
    SubGfx_HideCell(1);
    SubGfx_Release();
    Npc_EndTalk();
}

static void CrowUpdate(const UiTouch *t)
{
    if (!t->down)
        return;
    for (int i = 0; i < sCrowN; i++) {
        int x = i < 10 ? 6 : 130, y = CROW_Y + (i % 10) * CROW_ROW;
        if (!Ui_In(t->x, t->y, x - 1, y - 1, 122, CROW_ROW))
            continue;
        u16 it = sCrowList[i];
        sLast[0] = 0;
        if (CrowHas(it)) {                          // off again
            u8 keep = 0;
            for (int k = 0; k < sCrowOnN; k++)
                if (sCrowOn[k] != it)
                    sCrowOn[keep++] = sCrowOn[k];
            sCrowOnN = keep;
        } else if (sCrowOnN < CROW_PIECES)
            sCrowOn[sCrowOnN++] = it;
        else
            Say(TC_MUTED, "Five pieces at most");
        Draw();
        return;
    }
    if (Ui_In(t->x, t->y, 8, BTN_Y - 2, BTN_W, 20) && sCrowOnN) {
        int s = Festival_CrowEnter(sCrowOn, sCrowOnN);
        sCrowOnN = 0;
        if (s < 0)
            Say(TC_MUTED, "Not entered");
        else
            Say(s >= 80 ? TC_GOLD : s >= 60 ? TC_GREEN : TC_WHITE, "%s ribbon! Score %d",
                s >= 80 ? "Blue" : s >= 60 ? "Red" : s >= 40 ? "White" : "Green", s);
        Draw();
        return;
    }
    if (Ui_In(t->x, t->y, 12 + BTN_W, BTN_Y - 2, BTN_W, 20)) {
        sCrow = false;
        sLast[0] = 0;
        Draw();
    }
}

static void CropUpdate(const UiTouch *t)
{
    if (!t->down)
        return;
    for (int i = 0; i < sCrowN; i++) {
        int x = i < 10 ? 6 : 130, y = CROW_Y + (i % 10) * CROW_ROW;
        if (!Ui_In(t->x, t->y, x - 1, y - 1, 122, CROW_ROW))
            continue;
        u16 it = sCrowList[i];
        int q = Festival_CropFeed(it);
        if (q)
            Say(TC_GREEN, "Fed it %s: +%d quality", gItems[it].name, q);
        else if (gFest.cropShown)
            Say(TC_MUTED, "Already shown");
        else
            Say(TC_MUTED, "Fed enough today");
        Draw();
        return;
    }
    for (int i = 0; i < 3; i++) {
        if (!Ui_In(t->x, t->y, 8 + i * (BTN_W + 4), BTN_Y - 2, BTN_W, 20))
            continue;
        if (i == 0) {
            if (Festival_CropWater())
                Say(TC_GREEN, "Watered: day %u/%u", gFest.cropDays > CROP_DAYS ? CROP_DAYS : gFest.cropDays, CROP_DAYS);
            else
                Say(TC_MUTED, "Watered today");
        } else if (i == 1) {
            int rival, r = Festival_CropShow(&rival);
            if (r >= 1 && r <= 3)
                Say(r == 1 ? TC_GOLD : TC_GREEN, "%s rosette! (%u against %d)", r == 1 ? "1st prize" : r == 2 ? "2nd prize" :
                    "3rd prize", gFest.cropQual, rival);
            else if (r == 4)
                Say(TC_WHITE, "No rosette this year (%u against %d)", gFest.cropQual, rival);
            else
                Say(TC_MUTED, gFest.cropShown ? "Already shown" : "Not ripe yet");
            if (r)
                Ui_HeaderDirty();
        } else {
            sCrop = false;
            sLast[0] = 0;
        }
        Draw();
        return;
    }
}

static void Update(const UiTouch *t)
{
    static u16 sTick;
    const FestivalDef *d = Festival_Def();
    if (sFires || sCard) {
        if (t->down && Ui_BackHit(t)) {
            sFires = sCard = false;
            sLast[0] = 0;
            Draw();
        }
        return;
    }
    if (sGifts) {
        if (t->down && Ui_BackHit(t)) {
            sGifts = false;
            sLast[0] = 0;
            Draw();
            return;
        }
        for (int k = 0; t->down && d && k < d->giftCount; k++)
            if (Ui_In(t->x, t->y, 6, GIFT_Y - 1 + k * GIFT_H, 244, GIFT_H)) {
                int r = Festival_SendGift(k);
                if (r > 0) {
                    Say(TC_GREEN, "Sent to %s", Festival_GiftThen(&d->gifts[k]) ? d->gifts[k].thenName : d->gifts[k].name);
                    Ui_Toast("A letter waits in your mail", TC_GOLD);
                    Ui_HeaderDirty();
                } else if (r < 0)
                    Say(TC_MUTED, "Already sent");
                else
                    Say(TC_RED, "Needs %d %s and the item", GIFT_RIBBONS, gItems[Festival_Token()].name);
                Draw();
                return;
            }
        if (sStamp != gInvStamp)
            Draw();
        return;
    }
    if (sCrop) {
        if (t->down && Ui_BackHit(t)) {
            sCrop = false;
            sLast[0] = 0;
            Draw();
            return;
        }
        CropUpdate(t);
        if (sStamp != gInvStamp)
            Draw();
        return;
    }
    if (sCrow) {
        if (t->down && Ui_BackHit(t)) {
            sCrow = false;
            sLast[0] = 0;
            Draw();
            return;
        }
        CrowUpdate(t);
        if (sStamp != gInvStamp)
            Draw();
        return;
    }
    if (UiTip_TapSpots(t, 44))
        return;
    if (gUiNav & KEY_A) {                           // A: the first ready task
        for (int k = 0; d && k < d->taskCount; k++)
            if (Festival_TaskReady(k)) {
                Claim(k);
                return;
            }
    }
    if (t->down && d) {
        for (int k = 0; k < d->taskCount; k++)
            if (Ui_In(t->x, t->y, 6, TASK_Y + k * TASK_H, 244, TASK_H - 2)) {
                Claim(k);
                return;
            }
        for (int i = 0; i < 3; i++)
            if (Ui_In(t->x, t->y, 8 + i * (BTN_W + 4), BTN_Y - 2, BTN_W, 20)) {
                if (i == 0)
                    Stall();
                else if (i == 1)
                    Pull();
                else if (ThirdButton())
                    Third();
                return;
            }
    }
    if (t->down && !d)                              // between festivals: Trade / Stall / Capsule
        for (int i = 0; i < 3; i++)
            if (Ui_In(t->x, t->y, 8 + i * (BTN_W + 4), BTN_Y - 2, BTN_W, 20)) {
                OffButton(i);
                return;
            }
    if (t->down && Ui_BackHit(t)) {
        Ui_Back();
        return;
    }
    if (sStamp != gInvStamp || (++sTick % 300) == 0)
        Draw();
}

const UiPageDef gPageHerald = { Open, Update, Close, NULL, false, true };

void Herald_Open(const char *name)
{
    sName = name;
    Ui_PushPage(&gPageHerald);
}
