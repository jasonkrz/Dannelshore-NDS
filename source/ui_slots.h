// Shared item slot look (one consistent UI): round slots (Fantasy Life style) for grids,
// a small round frame behind icons in lists, and pop-up cards placed beside the slot they describe.
#pragma once
#include <nds.h>
#include "enhance.h"
#include "ui_common.h"

// A round slot filling a cell (x, y, cell x cell): ring in `edge`, gold and thicker when selected.
void UiSlot_Draw(int x, int y, int cell, u8 edge, bool sel);
// A small round frame centred on (cx, cy) behind a 16 px icon in a list row (radius r).
void UiSlot_Mini(int cx, int cy, int r, u8 edge);
// The ring colour for an item (rarity; commons muted; ITEM_NONE = an empty slot).
u8 UiSlot_Edge(u16 item);
// Where a w x h card goes for the slot at (sx, sy, cell): to its right, else its left; on screen, below
// the page header (y >= top).
void UiCard_Place(int sx, int sy, int cell, int w, int h, int top, int *x, int *y);
// Hide icon cells [first, first + n) whose cell boxes (from pos) overlap the card: sprites draw above text.
void UiCard_HideUnder(int x, int y, int w, int h, int first, int n, int cell,
                      void (*pos)(int i, int *x, int *y));
// A list / detail icon: the small round frame (rarity ring) with the item's 16 px icon at (x, y) inside it.
// Who can wear an item, MapleStory-tooltip style: one two-letter tag per class (Be Ba Dr ...), allowed
// lit, the rest greyed, yours green / red; "All classes" when anyone can. draw=false only measures.
// Returns the y below it.
// Can-you-wear-it mark for a grid slot: green check / red cross, 7x6 with a dark
// outline, its top-left at (x, y). Text layer: it draws over the bag's icons.
void UiSlot_Badge(int x, int y, bool ok);
void UiSlot_WardrobeMark(int x, int y, u16 item);   // 7x7 coat hanger: green = in the Wardrobe, red = not yet; nothing if it can't go there
// favourite gear (enhance.h ItemEnh.fav): a 7x7 star (gold on, muted off), a 5x5 gold one for a grid slot,
// and the cards' 13 x 13 star toggle chip (top-left at x, y). Text layer, dark outline, like the marks above.
void UiSlot_FavStar(int x, int y, bool on);
void UiSlot_FavMark(int x, int y);
void UiSlot_FavChip(int x, int y, bool on);
// The item's set: "Name 2/5" then each bonus tier ("2: STR +4"), lit once reached. Returns the y below.
int UiCard_SetLines(int x, int y, int w, u16 item, bool draw);
void UiSlot_Ring(int x, int y, int cell, u8 color);      // selection ring only (bag wells)
// a slot's thin rim, radius
// UISLOT_RIM_R round the cell's centre, on the text layer (over the item) except its lower-left quarter, which the
// well sprite draws under the item (SubGfx_WellColoursRing). Draw it before the slot's marks so they stay on top.
#define UISLOT_RIM_R 12
void UiSlot_Rim(int x, int y, int cell, u8 color);
u8 UiSlot_RimColor(u16 item);
// the selection: 1 px, right outside the rim
void UiSlot_SelRing(int x, int y, int cell, u8 color);                            // brass (empty / common) or the rarity's colour
void UiSlot_Stitch(int cx, int cy, int r, u8 color);     // dashed thread circle (leather pockets)
void UiSlot_StitchRect(int x, int y, int w, int h, u8 color);
extern int gUiSetTierCap;                  // most set-bonus tiers a card lists (lowered when it would not fit; -1:
                                           // UiCard_Gear also puts several stats on a line)
int UiCard_ClassRow(int x, int y, int w, u16 item, bool draw);
// "Req STR 80 DEX 40", red where unmet (nothing for a piece without stat requirements); y below
int UiCard_ReqLine(int x, int y, int w, u16 item, bool draw);
// ... why the hero can't wear it: the first unmet requirement ("Needs INT 92", "Not for Necromancers"), for a toast
const char *UiCard_WhyNot(u16 item, char *b, size_t n);
const char *UiCard_RepReq(u16 item, char *b, size_t n);   // "Requires Exalted with Frostwick" ("" none)
void UiSlot_Icon(u8 cell, u16 item, int x, int y, bool dim);
// (from the Mystery Box's prize card) an item's full card in a navy 9-slice box (tiles tx, ty, tw x th):
// icon, name, rarity, how many you have, then the gear's slot / level / stats / set, or what it does and its
// description. UiCard_FullOff clears it (the page redraws its own background after).
void UiCard_Full(u16 item, int tx, int ty, int tw, int th);
void UiCard_FullOff(int tx, int ty, int tw, int th);
// the Bag's card for an item you don't hold (a quest
// reward): parchment, 106 px wide, beside the slot at (sx, sy, cell), never above `top`; name (rarity colour), rarity,
// then the gear's stats and set in the small font, or what it does and its description. *x, *y, *w, *h: where it went
#define UICARD_W 106
void UiCard_ItemAt(u16 item, int sx, int sy, int cell, int top, int *x, int *y, int *w, int *h);
// (picked "WoW tooltip") a dark tooltip for an item you don't hold: the navy box, a dim rarity edge,
// the name, "Rare Weapon  Lv 89", each stat with its change against what you wear right after it ("+115 ATT (-30)"),
// what you'd lose, the classes only when yours can't use it. Tile-aligned (tx, ty, tw, th out); UiCard_TooltipOff
// clears it (the page puts its own background back after).
// fixTx >= 0: always at that tile column, tw tiles wide, level with the slot (the Quests page: over its list, so the
// other reward options stay in view); -1: beside the slot, 17 tiles
void UiCard_Tooltip(u16 item, int sx, int sy, int cell, int top, int fixTx, int fixTw, int *tx, int *ty, int *tw,
                    int *th);
void UiCard_TooltipOff(int tx, int ty, int tw, int th);
// (item tooltips "consistent everywhere / all menus") tap an item -> UiTip_Show: the same dark
// tooltip on any page. What it covers (text, panel tiles, sprites) is saved and put back when it closes; ui_sub.c
// closes it on the next tap, A or B before the page sees the input, so pages need nothing else.
// (sx, sy, cell): the slot it describes; top: the highest it may go; fixTx / fixTw as UiCard_Tooltip.
void UiTip_Show(u16 item, int sx, int sy, int cell, int top, int fixTx, int fixTw);
// the same for one piece you hold: its own upgrades (quality, scrolled and crafted stats, "+N")
void UiTip_ShowEnh(u16 item, const ItemEnh *enh, int sx, int sy, int cell, int top, int fixTx, int fixTw);
// that tooltip as part of a page's own card: the same box and body
// at tiles (tx, ty, tw x th), the stats in the small font and fewer set lines when it would run over. The page clears
// it with UiCard_TooltipOff and puts its own background tiles back.
void UiTip_Panel(u16 item, const ItemEnh *enh, int tx, int ty, int tw, int th);
bool UiTip_Up(void);
// a guide tip in the same navy box, centred under the header; closes like the tooltip
void UiTip_ShowNote(const char *title, const char *text);
void UiTip_ShowNoteFor(const char *title, const char *text, u16 frames);   // a note in play: goes by itself; A / B pass it by
bool UiTip_NoteTick(void);              // ui_sub.c, once a frame while a tip is up: false = it leaves A / B alone
bool UiTip_NoteUp(void);
// A tap in (x, y, w, h) on a shown item (ITEM_NONE / ITEM_EMPTY: nothing): its tooltip. True when it opened.
bool UiTip_Tap(const UiTouch *t, u16 item, int x, int y, int w, int h, int top);
// Display-only items (rewards, drops, prizes): a page clears the spots when it redraws, adds each item it draws
// (UiTip_Icon = UiSlot_Icon + its spot), and calls UiTip_TapSpots from Update. A page change clears them.
void UiTip_ClearSpots(void);
void UiTip_Spot(u16 item, int x, int y, int w, int h);
void UiTip_Icon(u8 cell, u16 item, int x, int y);
bool UiTip_TapSpots(const UiTouch *t, int top);
void UiTip_Hide(void);
void UiTip_Drop(void);
// where a tap already does
// something (moves, attaches), press and hold for the tooltip: the page calls UiHold_Step every frame (WAIT: return;
// LONG: show the tooltip at (h.x, h.y); TAP: run its tap code again with a touch at (h.x, h.y)), and where that tap
// code acts, UiHold_Begin (true: a hold started, return; false: this is the replayed tap, act).
#define UIHOLD_FRAMES 30
typedef struct { bool on, replaying; s16 x, y; u8 n; } UiHold;
enum { UIHOLD_NONE, UIHOLD_WAIT, UIHOLD_TAP, UIHOLD_LONG };
int  UiHold_Step(UiHold *h, const UiTouch *t);
bool UiHold_Begin(UiHold *h, const UiTouch *t);
// Equip / cash item details for a card (bag, Free Market): slot, level, classes, quality, stats vs worn. draw=false
// only measures. Returns the y below.
const char *UiCard_GearKind(const ItemData *it);   // "Coat", or a weapon's type: "1H Sword"
int UiCard_Gear(int x, int y, int w, u16 item, const ItemEnh *enh, bool draw);
int UiCard_Tool(int x, int y, int w, u16 item, bool draw);   // a life skill tool, in gear's format
// (R8) a bonus line's tier tag: "T1" muted, "T2" white, "T3" gold (t 1-3; 0 = "")
const char *UiTier_Tag(int t);
u8 UiTier_Col(int t);
int UiCard_SkillBonus(int x, int y, int w, u16 item, const ItemEnh *enh, bool draw);   // "+2 Rend" (gear skill_bonus +
                                                                                      // crafted "+1"), y below
