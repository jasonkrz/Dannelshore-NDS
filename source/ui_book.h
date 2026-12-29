// the Journal's open book (ui_journal.c), shared with its Log (ui_collect.c) and Find (ui_find.c) tabs: they draw
// their part with these and name what can be pressed; ui_journal.c moves their lists and passes the presses on.
#pragma once
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_scroll.h"

#define BAR_Y    173
#define LIST_X   10                     // the left leaf
#define LIST_W   104
#define LIST_Y   75
#define ROW_H    13
#define ROWS     7
#define LEAF_X   125                    // the right one
#define LEAF_W   113
#define LEAF_Y   64
#define LEAF_B   168
#define BOOK_LIST { .x = LIST_X, .y = LIST_Y, .w = LIST_W, .rowH = ROW_H, .rows = ROWS }

enum { BK_ROW = 200, BK_LEAF, BK_ITEM, BK_MAP, BK_PIECE, BK_LOG, BK_FIND = 220 };    // a list's row, its pager, an item's tooltip, the map, the Log's piece; a tab's own
void Book_Head(const UiScroll *l, const char *title);       // over the list: a word, "< 1/3 >"
void Book_Line(const UiScroll *l, int i, const char *num, const char *name, u8 col, const char *right, u8 rcol);
int Book_Title(int x, int y, int w, const char *s, u8 col); // the main font on two lines, else small on three; how high it is
