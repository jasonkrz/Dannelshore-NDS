// The quiet first hour (one new system per level until about level 10): below its level a
// system keeps counting, pays out and writes to its page as ever, but says nothing. At that level one message sums up what
// it holds so far, at most one of them a minute; from then on it speaks for itself. Nothing is locked.
// The rest of the list is decided elsewhere: 2 mail (mail.c), 3 the board and 8 the Armorer / Market (quests.json),
// 10 class and dungeon, 11 the bounty chest (quests.json), 12 world bosses (WB_QUIET_LV).
#pragma once
#include <nds.h>

typedef enum { ONRAMP_FEATS, ONRAMP_DAILY, ONRAMP_REP, ONRAMP_FESTIVAL, ONRAMP_LEGACY, ONRAMP_COUNT } OnrampId;

#define ONRAMP_MAIL_LV 2        // the welcome letter, and the envelope for gifts nobody sent by hand

bool Onramp_Told(OnrampId k);   // this system may speak (its own message has been shown, or the hero is long past it)
void Onramp_Tick(void);         // once a second (main.c)
