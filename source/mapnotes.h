// World map notes (like Phantom Hourglass): ink strokes and
// small stamps the player puts on the world map. Kept in world-map space at half resolution
// (x/2, y/2 packed into a u16), so they stay put at every zoom. Saved (v20).
#pragma once
#include <nds.h>

#define NOTE_PTS     768        // all strokes' points together
#define NOTE_STROKES 48
#define NOTE_STAMPS  32

enum { STAMP_NONE, STAMP_ALERT, STAMP_STAR, STAMP_SKULL, STAMP_ORE, STAMP_FISH, STAMP_COUNT };

typedef struct {
    u16 pts[NOTE_PTS];          // packed (x/2) | (y/2) << 8, strokes one after another
    u8 len[NOTE_STROKES];       // points per stroke (0 = unused)
    u16 stampAt[NOTE_STAMPS];   // packed like pts
    u8 stamp[NOTE_STAMPS];      // STAMP_* (0 = unused)
} MapNotes;

extern MapNotes gNotes;

bool Notes_BeginStroke(void);           // false when full
void Notes_AddPoint(int wx, int wy);    // world-map px; drops points closer than ~3 px to the last
void Notes_EndStroke(void);             // a stroke with < 2 points is removed
bool Notes_AddStamp(u8 kind, int wx, int wy);
bool Notes_EraseNear(int wx, int wy, int r);   // nearest stroke or stamp within r world px
static inline int Notes_X(u16 p) { return (p & 0xFF) * 2; }
static inline int Notes_Y(u16 p) { return (p >> 8) * 2; }
