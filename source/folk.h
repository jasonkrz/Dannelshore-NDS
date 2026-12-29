// Townsfolk: people strolling around towns (folk.c).
#pragma once
#include <nds.h>

void Folk_OnMapChange(void);    // after the mount (it gets its palette first)
void Folk_Update(void);
bool Folk_GiveRoom(void);       // one look of them goes indoors, its sprite free for a spawn; false = none out
bool Folk_Seen(void);           // is any of them in the picture
void Folk_Leave(void);          // a scene opens: all of them off, art, palettes and sprites free; back unseen when it is all over
// you changed: CHAT_CLASS (key: the class) or CHAT_REP (key: the tier, in that town). The next of them to speak speaks
// of it, the newest first, each once; two are kept. NEWS_NONE: another hero, nothing is news
#define NEWS_NONE 0xFF
void Folk_News(u8 kind, u16 key, int town);
void Folk_Draw(void);           // after Mobs_Draw (they borrow its unused sprites)

// chatter (content/chatter.json via tools/pack_tables.py)
enum ChatKind { CHAT_LOOK, CHAT_ANY, CHAT_TOWN, CHAT_NIGHT, CHAT_FULL_MOON, CHAT_NEW_MOON, CHAT_REP, CHAT_MOUNT, CHAT_LORE,
                CHAT_FLAG, CHAT_QUEST, CHAT_CLASS };   // gossip about your deeds: a story flag set / a quest done
typedef struct { u8 kind; u16 key; u16 first; u8 count; } ChatGroup;   // key: species / zone / rep tier
