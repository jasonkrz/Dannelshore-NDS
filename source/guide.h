// Guide: "how to use this menu" text lives here instead of on the pages. The first time
// a page opens, its tip shows on a card first ("Got it" -> the page); every tip seen is kept in the
// Journal's Guide tab to read again. Seen flags are saved (SaveData v28).
#pragma once
#include <nds.h>
#include "ui_common.h"

typedef struct {
    const UiPageDef *page;      // shown before this page opens the first time (NULL: Journal only)
    const char *title, *text;
    bool account;               // shared by every hero: an "Account" tag in the Journal
} GuideTip;

extern const GuideTip gGuideTips[];
extern const int gGuideTipCount;
extern u32 gGuideSeen[2];       // bit per tip
#define GUIDE_TIP_MAX 56         // the bits from here up are onramp.c's (which system has spoken)

static inline bool Guide_Seen(int i) { return (gGuideSeen[i >> 5] >> (i & 31)) & 1; }
int Guide_SeenCount(void);
// The tip for `page`'s first visits (-1: none / already seen).
int Guide_TipFor(const UiPageDef *page);
// Open `next` (NULL: stay), then tip i pops up over it in the navy tooltip box (marked seen then).
void Guide_Show(int tip, const UiPageDef *next);
void Guide_Queue(int tip);              // the page now opening shows tip i once it's built (-1: none)
bool Guide_Tick(void);                  // ui_sub.c, the page built and still: true = a queued tip popped up
void Guide_Reset(void);
void Guide_MarkSeen(int i);             // a tip learned some other way (saves)
#define GUIDE_TIP_AUTOHUNT 14           // gGuideTips: the header chip's hint until auto-hunt is first used
bool Guide_CardOpen(void);               // a tip card is on the bottom screen (takes A / B)

// Minigame how-tos: a bit per game and per variant (minigame.h gMgGuide: game bit + v),
// set when its how-to card has been shown in the minigame page. Saved (SaveData v31); older saves: none seen.
// bits 64..79 (Lockpicking's Pins first) live in two spare save bytes (save.h mgSeenX): layout unchanged
#define GUIDE_MG_BITS 80
extern u32 gMgSeen[3];
static inline bool Guide_MgSeen(int bit) { return bit >= 0 && bit < GUIDE_MG_BITS && ((gMgSeen[bit >> 5] >> (bit & 31)) & 1); }
void Guide_MgMark(int bit);
int Guide_MgSeenCount(void);             // minigames met (game bits only)
// The minigame page shows its how-to card itself (it must keep the game's state): while it's up, A / B
// reach the page (main.c asks Guide_CardOpen) like on the tip card.
void Guide_SetInlineCard(bool up);
