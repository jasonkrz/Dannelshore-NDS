// The Journal's Find tab: type an item's name, see where it comes from. ui_journal.c draws the page around it (ui_book.h).
#pragma once
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_scroll.h"

void UiFind_Open(void);                  // the tab opens (nothing if it is open)
void UiFind_Close(void);                 // the tab or the page is left
void UiFind_Draw(void);                  // the two leaves, or the keyboard
bool UiFind_Typing(void);                // the keyboard is up: it has the page's touches and keys
void UiFind_Type(const UiTouch *t);      // ... every frame
UiScroll *UiFind_List(void);
void UiFind_Picked(void);                // another row of the list is picked
bool UiFind_Act(const UiHot *h);         // true = the page draws again
bool UiFind_Back(void);                  // a step back; false = there is none
