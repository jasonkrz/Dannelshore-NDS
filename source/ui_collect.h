// The Journal's Log tab: the Collection log (collect.h). ui_journal.c draws the page around it (ui_book.h).
#pragma once
#include "ui_common.h"
#include "ui_parts.h"
#include "ui_scroll.h"

void UiCollect_Open(void);                  // the tab opens: the groups are counted
void UiCollect_Close(void);                 // the tab or the page is left
void UiCollect_Draw(void);                  // the two leaves and its buttons (not Back)
UiScroll *UiCollect_List(void);
u16 UiCollect_Pick(void);                   // the piece picked on the right leaf
void UiCollect_Picked(void);                // another row of the list is picked
bool UiCollect_Act(const UiHot *h, bool quiet);     // true = the page draws again; quiet: the D-pad only passed over it
