// Bug reports ("tickets"), docs/BUG_REPORT.md.
//
// L + R + Start takes the picture on the spot (Report_Keys): video memory, palettes, sprites and the display registers go to
// <root>/report/now.bin, what the game was doing to now_*.txt. The page (ui_report.c) asks what it is about and packs it all
// into one ticket, which stays on the card (three at most) until the server has it. Nothing needs the server: with no
// address set (version.h TICKET_DEFAULT_URL, <root>/ticket_url.txt) a report is a file on the card.
//
// Never read, never sent: Wi-Fi settings, the console's name, birthday or MAC address, the other heroes' saves, the vault.
#pragma once
#include <nds.h>

enum { RKIND_GRAPHICS, RKIND_SOUND, RKIND_ITEM, RKIND_QUEST, RKIND_STUCK, RKIND_OTHER, RKINDS };
extern const char *const gRepKind[RKINDS];

#define REP_WORDS   160
#define REP_WAITING 3                       // tickets kept on the card
#define REP_THUMB_W 64
#define REP_THUMB_H 48

// Once a frame, right after the keys are read. Returns `down` with Start swallowed on L + R + Start, and L's potion held
// back while it could still be that (a plain potion is drunk at once, and put back if it was).
u16 Report_Keys(u16 held, u16 down);

// ---- the capture
bool Report_Take(bool bottom);              // now; bottom: that screen is part of it. False: the card can't take it
bool Report_Fresh(void);                    // there is one from this run, under 30 minutes old
bool Report_HasBottom(void);
bool Report_HasTop(void);
void Report_TakenAt(char *b, int n);        // "21:46"
bool Report_Thumb(int screen, u16 *px);     // REP_THUMB_W x REP_THUMB_H colours; 0 top, 1 bottom

// ---- the parts, packed a slice a frame
enum { RPART_CAP, RPART_TOP, RPART_PHOTO, RPART_BOTTOM, RPART_SAVE, RPART_STATE, RPART_SOUND, RPART_FILES, RPART_LOG, RPART_COUNT };
bool Report_PackStart(void);
int  Report_PackTick(void);                 // 0 at it, 1 done, -1 the card can't take it
void Report_PackStop(void);
u32  Report_PartBytes(int part);            // packed; 0 = not yet, or not in it

// ---- the item the report is about
typedef struct { u8 where, slot; u16 item; } RepItem;       // where: 0 worn, 1 a look worn, 2 bag, 3 wardrobe
enum { RITEM_WORN, RITEM_LOOK, RITEM_BAG, RITEM_WARDROBE, RITEM_NONE };

// ---- tickets on the card
typedef struct {                            // the file's first 128 bytes
    char magic[4];                          // "DTK1"
    u32 bytes;                              // the whole file
    u32 id[2];                              // random
    u32 when;                               // time()
    u8 kind, sections, _p[2];
    char words[56], map[40], _q[8];
} RepHead;
_Static_assert(sizeof(RepHead) == 128, "docs/BUG_REPORT.md, tools/ticket_read.py");
int  Report_Waiting(void);
bool Report_Get(int i, RepHead *h);         // the i-th waiting ticket
void Report_Drop(int i);
int  Report_Save(int kind, const char *words, const RepItem *item, bool top, bool bottom);   // its place, -1 = failed

// ---- sending
bool Report_HasServer(void);
bool Report_SendStart(int i);
enum { RSEND_WORKING, RSEND_DONE, RSEND_FAILED };
int  Report_SendTick(void);                 // once a frame while sending
void Report_SendStop(void);
void Report_SendProgress(u32 *done, u32 *all);
const char *Report_SendLine(void);          // failed: why
const char *Report_Number(void);            // done: "7KQ2MD"
