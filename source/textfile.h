// The long texts: quest texts, NPC lines, choice results, letters, scene lines and town chatter live in
// NitroFS (text/lines.bin, text/chat.bin) and are read when shown, so they cost no RAM and a content patch can change
// them. Names, labels and goal names stay in the ROM's tables.
//
// A text has a number (TextId, 0 = none). Its file says how many it holds and for which tables it was packed (shape):
// a file that doesn't belong to this ROM (a stale patch) is passed over for the ROM's own; with none, the text reads
// "(text missing: n)".
//
// Whoever shows a text holds it: a TextHold is that user's own copy, good until they hold another text in it or let it
// go. Nothing is shared, so two pages never take each other's text away.
#pragma once
#include <nds.h>
#include "data_types.h"

#define TEXT_CHAT 0x8000                // a chatter line (text/chat.bin): TEXT_CHAT | its place + 1
#define CHAT_LINE(i) ((TextId)(TEXT_CHAT | ((i) + 1)))
#define TEXT_HERO 0x1E                  // {name} in a long text: the hero's name, "the Nameless" while the
                                        // Toll keeps it (quest.h Quest_Nameless); written in as the text is read

typedef struct { char *s; TextId id; } TextHold;
const char *Text_Hold(TextHold *h, TextId id);      // NULL for 0; the same id again costs nothing
void Text_Release(TextHold *h);
void Text_Copy(TextId id, char *out, int n);        // into a buffer (cut to fit; "" for 0)

// (memory) an item's description (gItems[].desc, a TextId): "" for none. Two are held (the newest two asked
// for), so a page that shows two items a frame reads neither again; draw with it right away, don't keep it.
const char *Item_Desc(u16 item);
