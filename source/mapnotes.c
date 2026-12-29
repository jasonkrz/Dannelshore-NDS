#include "mapnotes.h"
#include <string.h>

MapNotes gNotes;
static int sCur = -1;                   // stroke being drawn

static int Used(void)
{
    int n = 0;
    for (int s = 0; s < NOTE_STROKES; s++)
        n += gNotes.len[s];
    return n;
}

static int First(int stroke)            // index of a stroke's first point
{
    int n = 0;
    for (int s = 0; s < stroke; s++)
        n += gNotes.len[s];
    return n;
}

static u16 Pack(int wx, int wy)
{
    wx = wx < 0 ? 0 : wx > 510 ? 510 : wx;
    wy = wy < 0 ? 0 : wy > 382 ? 382 : wy;
    return (u16)((wx / 2) | ((wy / 2) << 8));
}

bool Notes_BeginStroke(void)
{
    sCur = -1;
    for (int s = 0; s < NOTE_STROKES; s++)
        if (!gNotes.len[s]) {
            // strokes are packed in order: a free slot must be the last used one + 1
            for (int t = s + 1; t < NOTE_STROKES; t++)
                if (gNotes.len[t])
                    return false;
            if (Used() >= NOTE_PTS - 2)
                return false;
            sCur = s;
            return true;
        }
    return false;
}

void Notes_AddPoint(int wx, int wy)
{
    if (sCur < 0 || gNotes.len[sCur] == 255)
        return;
    int at = First(sCur) + gNotes.len[sCur];
    if (at >= NOTE_PTS)
        return;
    u16 p = Pack(wx, wy);
    if (gNotes.len[sCur]) {
        u16 q = gNotes.pts[at - 1];
        int dx = Notes_X(p) - Notes_X(q), dy = Notes_Y(p) - Notes_Y(q);
        if (dx * dx + dy * dy < 9)
            return;
    }
    gNotes.pts[at] = p;
    gNotes.len[sCur]++;
}

void Notes_EndStroke(void)
{
    if (sCur >= 0 && gNotes.len[sCur] < 2)
        gNotes.len[sCur] = 0;
    sCur = -1;
}

bool Notes_AddStamp(u8 kind, int wx, int wy)
{
    for (int i = 0; i < NOTE_STAMPS; i++)
        if (!gNotes.stamp[i]) {
            gNotes.stamp[i] = kind;
            gNotes.stampAt[i] = Pack(wx, wy);
            return true;
        }
    return false;
}

static void DropStroke(int s)
{
    int f = First(s), n = gNotes.len[s], used = Used();
    memmove(&gNotes.pts[f], &gNotes.pts[f + n], (used - f - n) * sizeof(u16));
    memmove(&gNotes.len[s], &gNotes.len[s + 1], NOTE_STROKES - s - 1);
    gNotes.len[NOTE_STROKES - 1] = 0;
}

bool Notes_EraseNear(int wx, int wy, int r)
{
    int best = r * r + 1, kind = 0, which = -1;
    for (int i = 0; i < NOTE_STAMPS; i++)
        if (gNotes.stamp[i]) {
            int dx = Notes_X(gNotes.stampAt[i]) - wx, dy = Notes_Y(gNotes.stampAt[i]) - wy;
            if (dx * dx + dy * dy < best) { best = dx * dx + dy * dy; kind = 1; which = i; }
        }
    for (int s = 0, f = 0; s < NOTE_STROKES && gNotes.len[s]; f += gNotes.len[s], s++)
        for (int k = 0; k < gNotes.len[s]; k++) {
            int dx = Notes_X(gNotes.pts[f + k]) - wx, dy = Notes_Y(gNotes.pts[f + k]) - wy;
            if (dx * dx + dy * dy < best) { best = dx * dx + dy * dy; kind = 2; which = s; }
        }
    if (kind == 1)
        gNotes.stamp[which] = STAMP_NONE;
    else if (kind == 2)
        DropStroke(which);
    return kind != 0;
}
