// Create a hero and Name your hero: the bottom screen of character creation (ui_create.c). charsel.c keeps the
// hero on the top screen, the origins' names and the save; this page only changes the picks and says what changed.
#pragma once
#include <nds.h>
#include "data_types.h"

typedef struct {
    PlayerLook look;
    u8 outfit;              // gStarterOutfits
    bool hardcore;
    char name[13];
} CreateHero;

enum { CR_LOOK = 1, CR_OUTFIT = 2, CR_NAME = 4, CR_DONE = 8, CR_BACK = 16, CR_BEGIN = 32 };   // DONE: the name page left with Done

void Create_Open(CreateHero *h);                        // a new hero: the Body tab, a random name
u32  Create_Input(u16 down, bool tap, int tx, int ty);  // CR_* bits: what changed or was pressed
void Create_Redraw(void);                               // the words again (an origin's line)
void Create_SetLine(const char *line);                  // "Pio's farmhand: Mob, Lv 10", NULL none
void Create_Tick(void);                                 // every frame: the page's picture, then its small heroes one after another
void Create_Vblank(void);                               // in the V-blank, before Ui_Vblank
void Create_Close(bool now);                            // now: the screen is dark; else at the next V-blank
bool Create_Fits(const LookStyle *s, u8 gender);        // offered at creation (the stylists' cuts are bought in town)
