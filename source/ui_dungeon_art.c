// PLACEHOLDER ART for the dungeon entry window (ui_dungeon.c) and the weekly chest (ui_vault.c), kept in this
// one file so the real art can replace it without touching the pages. To swap in real art, replace these bodies (a
// backdrop, a 9-slice frame, card and button faces, 32x32 icons) and keep the signatures; the pages only call these.
// the look is the textured pages' (the Wardrobe, the Croft
// Ledger): a dimmed scene behind smoked glass (tools/ui_backdrops.py "dungeon": a torch-lit cave, the glass pane under
// the window) and the text rows light on dark, so every TC_* below is the dark palette's (text.c sPalDark); framed cards
// are the Wardrobe card's (TC_CHIP_EDGE edge, TC_CHIP_OFF navy fill).
//   DunArt_Backdrop    the scene behind both pages (Ui_BackdropDark("dungeon"); false = no art: the parchment stays)
//   DunArt_Frame       the window: the glass pane shows through; a gold rule under the header band
//   DunArt_Card        a framed card inside the window (the chest's pieces / progress)
//   DunArt_Button      a big button face: Normal / Hard (locked = greyed), selected = gold edge
//   DunArt_Icon        a difficulty's icon (DART_NORMAL: a shield, DART_HARD: a skull), centred on (cx, cy)
//   DunArt_DoorIcon    the dungeon's header icon (a stone arch)
//   DunArt_ChestIcon   the weekly chest's header icon (a closed / open chest)
#include "ui_dungeon_art.h"

#include "text.h"
#include "ui_common.h"

bool DunArt_Backdrop(void) { return Ui_BackdropDark("dungeon"); }

void DunArt_Frame(int x, int y, int w, int h)
{
    if (!Ui_BackdropOn()) {                                 // no art: a solid panel of its own
        Text_FillRect(x, y, w, h, TC_CHIP_EDGE);
        Text_FillRect(x + 1, y + 1, w - 2, h - 2, TC_CELL);
    }
    Text_FillRect(x + 6, y + 28, w - 12, 1, TC_GOLD);       // the header band's rule
    Text_FillRect(x + 6, y + 29, w - 12, 1, TC_CHIP_EDGE);
}

void DunArt_Card(int x, int y, int w, int h)
{
    Text_FillRect(x, y, w, h, TC_CHIP_EDGE);
    Text_FillRect(x + 1, y + 1, w - 2, h - 2, TC_CHIP_OFF);
}

void DunArt_Button(int x, int y, int w, int h, int kind, bool locked, bool selected)
{
    u8 ring = selected ? TC_GOLD : locked ? TC_MUTED : kind == DART_HARD ? TC_RED : TC_GREEN;
    Text_FillRect(x, y, w, h, TC_CHIP_EDGE);
    Text_FillRect(x + 1, y + 1, w - 2, h - 2, ring);
    if (selected)
        Text_FillRect(x + 2, y + 2, w - 4, h - 4, TC_GOLD);
    int in = selected ? 3 : 2;
    Text_FillRect(x + in, y + in, w - 2 * in, h - 2 * in, locked ? TC_CELL : TC_CHIP_OFF);
}

void DunArt_Icon(int kind, int cx, int cy, bool locked)
{
    if (kind == DART_HARD) {                                // a skull: a round head, two eyes, teeth
        u8 c = locked ? TC_MUTED : TC_RED;
        Text_FillRect(cx - 6, cy - 7, 13, 10, c);
        Text_FillRect(cx - 4, cy + 3, 9, 4, c);
        Text_FillRect(cx - 4, cy - 4, 3, 3, TC_SHADOW);
        Text_FillRect(cx + 2, cy - 4, 3, 3, TC_SHADOW);
        Text_FillRect(cx - 2, cy + 4, 1, 3, TC_SHADOW);
        Text_FillRect(cx + 2, cy + 4, 1, 3, TC_SHADOW);
    } else {                                                // a shield: a block narrowing to a point
        u8 c = locked ? TC_MUTED : TC_GREEN;
        Text_FillRect(cx - 6, cy - 7, 13, 8, c);
        for (int r = 0; r < 6; r++)
            Text_FillRect(cx - 5 + r, cy + 1 + r, 11 - 2 * r, 1, c);
        Text_FillRect(cx, cy - 6, 1, 11, TC_WHITE);
    }
}

void DunArt_DoorIcon(int cx, int cy)
{
    Text_FillRect(cx - 8, cy - 6, 17, 15, TC_MUTED);        // the stones
    Text_FillRect(cx - 6, cy - 8, 13, 2, TC_MUTED);         // the arch's crown
    Text_FillRect(cx - 4, cy - 4, 9, 13, TC_SHADOW);        // the way in
    Text_FillRect(cx - 3, cy - 5, 7, 1, TC_SHADOW);
    Text_FillRect(cx - 10, cy - 3, 2, 5, TC_LEGEND);        // the torches
    Text_FillRect(cx + 9, cy - 3, 2, 5, TC_LEGEND);
    Text_FillRect(cx - 10, cy - 5, 2, 2, TC_GOLD);
    Text_FillRect(cx + 9, cy - 5, 2, 2, TC_GOLD);
}

void DunArt_ChestIcon(int cx, int cy, bool open)
{
    Text_FillRect(cx - 9, cy - 2, 19, 10, TC_SHADOW);       // the box
    Text_FillRect(cx - 8, cy - 1, 17, 8, TC_GOLD);
    if (open)
        Text_FillRect(cx - 9, cy - 9, 19, 4, TC_LEGEND);    // the lid up
    else
        Text_FillRect(cx - 9, cy - 6, 19, 5, TC_LEGEND);
    Text_FillRect(cx - 1, cy, 3, 3, TC_SHADOW);             // the lock
}
