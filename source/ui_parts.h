// Parts the drawn places share (the post counter,
// ui_mail.c; the stall's drawer, ui_market.c): paper, plates, wax seals, bag pockets with full-size icons, a pager you can
// hold or swipe, a D-pad cursor. All on the text layer in Text_SetPostLook's colours, over a painted backdrop.
#pragma once
#include <nds.h>
#include "ui_common.h"

// Text_SetPostLook's colours by what they are here (uncommon's own green = TC_GREEN: Part_Rarity)
#define PC_INK    TC_SHADOW
#define PC_PAPER  TC_UNCOMMON
#define PC_FOLD   TC_CHIP_EDGE      // paper in shade, light text on wood
#define PC_WAX    TC_BLUE
#define PC_BRASS  TC_CHIP_ON
#define PC_WOOD   TC_CHIP_OFF
#define PC_DARK   TC_CELL

typedef struct { s16 x, y; u16 w, h; u32 off; } ShowFrame;  // tools/post_show.py's "PSH1" files: colours at 8, frames at 40

u8 Part_Rarity(u8 rarity, bool paper);                      // an item's name: on paper (common = ink) or on wood
void Part_Dith(int x, int y, int w, int h, u8 col, int k);  // k of 4 pixels
void Part_Grain(int x, int y, int w, int h, bool shade);    // fibres and light on a PC_PAPER area; shade: PC_FOLD paper
void Part_Paper(int x, int y, int w, int h);                // a sheet with its shadow
void Part_Plate(int x, int y, int w, int h, u8 col, u8 edge);   // brass, wood or paper with light from above
void Part_Button(int x, int y, int w, const char *label, bool on, u8 edge);    // a brass plate, 15 high; edge 0 = its own
void Part_Seal(int cx, int cy, int r, bool broken);         // red wax with a leaf; broken: grey, cracked
void Part_Small(int x, int y, const char *s, u8 col);       // small font: left, right-aligned, centred
void Part_SmallR(int x, int y, const char *s, u8 col);
void Part_SmallC(int x, int y, const char *s, u8 col);
void Part_Big(int cx, int y, const char *s, u8 col);        // the font at double size, centred
int Part_BigW(const char *s);
void Part_Swap(void);                                       // hidden sprites and cleared text off the screen now: before another backdrop
bool Part_Run(const UiTouch *t, int x, int y, int w, int h);    // a button that repeats while it is held

// ---- bag pockets: what's in the bag, without the gaps, cols x rows a page
#define POCKETS_MAX 8
#define POCKET 30                   // a pocket's px
enum { PMARK_NONE, PMARK_SEL, PMARK_IN, PMARK_OFF };        // chosen (gold ring), packed (a check, greyed), can't go (greyed)
typedef struct {
    s16 x, y;
    u8 cols, rows, dx, dy;
    s16 pageY, pageX0, pageX1;      // the pager's row and its two arrows
    bool (*keep)(u8 tab, u8 idx);   // NULL: everything
    u8 (*mark)(u8 tab, u8 idx);     // NULL: PMARK_NONE
    u8 cat;                         // 0 all, else 1 + a tab
    u8 cell0;                       // its first big cell and well
    u8 page, pages;
    u16 count, at[POCKETS_MAX];     // the page's stacks: tab << 8 | idx, 0xFFFF none
    s16 downX, downY;               // the touch
    u8 held;                        // frames (0 = none)
} UiPockets;
enum { POCKET_NONE, POCKET_WAIT, POCKET_PAGE, POCKET_PICK };
void Pockets_Build(UiPockets *p);
void Pockets_Draw(UiPockets *p);                            // builds, then pockets + pager; adds the cursor's stops
void Pockets_Hide(const UiPockets *p);
int Pockets_Touch(UiPockets *p, const UiTouch *t, u8 *tab, u8 *idx);   // tap = PICK, hold = its tooltip, swipe / arrows = PAGE

// ---- the D-pad's cursor: a page adds what can be pressed while it draws; Nav returns true with *t = the press
void Focus_Reset(void);                                     // no cursor (a new view)
void Focus_Begin(void);                                     // the page draws again
void Focus_Add(int x, int y, int w, int h);
void Focus_Where(int *x, int *y);                           // its middle, -1 = no cursor
void Focus_Draw(void);                                      // last
enum { FOCUS_NONE, FOCUS_MOVED, FOCUS_PRESS };
int Focus_Nav(u16 nav, UiTouch *t);
void Focus_To(int x, int y);                                // the cursor starts on what is there

// ---- a number: - and + that run while held, digits, Half, All; 136 x 100 at (AMT_X, AMT_Y), over the pockets
#define AMT_X 4
#define AMT_Y 67
typedef struct {
    const char *title, *all;        // all: the last quick key ("All", "Max")
    u32 val, min, max;
    const u32 *steps;               // the stops - and + take (NULL: ones, tens once it has run a while)
    u8 stepN, titleCol, run;
    bool meso, typed;               // typed: a digit went in, the next is added
} UiAmount;
enum { AMOUNT_NONE, AMOUNT_CHANGED, AMOUNT_DONE };
void Amount_Draw(const UiAmount *a);
int Amount_Touch(UiAmount *a, const UiTouch *t);

// ---- what can be pressed on a page: named while it draws, looked up on a tap; the D-pad's cursor stops on each of them
typedef struct { s16 x, y; u8 w, h, kind; s16 arg; } UiHot;
void Hot_Begin(void);                                       // the page draws again (Focus_Begin with it)
void Hot_Add(int x, int y, int w, int h, u8 kind, int arg);
const UiHot *Hot_At(int x, int y);                          // the smallest one there (small ones reach 3 px further), NULL none
void Hot_Button(int x, int y, int w, const char *s, bool on, u8 edge, u8 kind, int arg);    // Part_Button
void Hot_Leaves(int x, int y, int at, int n, u8 kind);      // "< 1/3 >", small, 40 x 9: arg -1 / 1; one page: nothing
void Hot_Arrow(int x, int y, bool right, u8 kind);          // a 14 px plate: arg -1 / 1
void Hot_Tab(int x, int w, const char *s, bool on, u8 kind, int arg);       // a tab's plate at y 42
void Part_BrassSeal(int cx, int cy, int r);                 // done
void Part_Bar(int x, int y, int w, int h, int have, int n); // brass filling, green when full
void Hot_Small(int x, int y, int w, const char *s, bool on, u8 edge, u8 kind, int arg);     // the same in the small font
void Part_Line(int x, int y, int w, int h, bool sel);       // a line of a list on paper

void Text_SetInk(u8 col, u16 rgb);             // one colour of the look, until the next Text_Set...Look
void Text_SetPostRows(int row0, int row1);
