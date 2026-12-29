// Field signposts:
// content/signposts.json (tools/signposts_2026_12_18.py) -> gSigns. A skinny post with pointed planks
// (tools/signpost_art_2026_12_18.py), one per field, drawn behind every actor (OAM_SIGN).
// only at the crossroads; Up in front of it opens the speech bubble: a line per road, its arrows and its towns.
#pragma once
#include <nds.h>

typedef struct {
    u16 zone;           // the field (LevelInfo.zone)
    s16 x;              // the post's middle, map px (feet on the ground under it)
    u8 left;            // the top plank points left
    const char *text;   // what it says, a line per road (text.h GLY_* arrows)
} SignDef;

void Sign_Draw(void);   // each frame, with the portals
bool Sign_Near(void);   // the hero stands at this field's signpost (no NPC in reach)
bool Sign_Read(void);   // ... Up: its bubble opens
void Sign_Free(void);   // on a map change: its palette back to the pool
