// On-screen keyboard for a bottom-screen page (mail notes): the same look and feel as character
// create's name entry (charsel.c: tap keys, capital first then lower case, "aA" / Del / Done), with digits and
// punctuation for short messages. Draws on the text layer from y0 down (~118 px); touch and D-pad / A.
// Code keys (mail codes): UiKeys_OpenCode gives the 32 Crockford base32 characters (0-9, A-Z without
// I L O U) in three rows + Clear / Del / Done; the field shows the text in groups of 6.
#pragma once
#include <nds.h>

typedef struct {
    char *buf;              // NUL-terminated text being edited
    u8 max;                 // most characters
    s8 key;                 // highlighted key (D-pad)
    bool lower;
    const char *title;      // drawn above the field
    bool code;              // the base32 key set (UiKeys_OpenCode)
    bool paper;             // on a sheet, with plates (the drawn places, ui_parts.h): set once, Open leaves it
    const char *done;       // Done's own word (NULL: "Done")
    bool doneOff;           // ... greyed
} UiKeys;

enum { UIKEYS_NONE, UIKEYS_TYPED, UIKEYS_DONE };

void UiKeys_Open(UiKeys *k, char *buf, u8 max, const char *title);
void UiKeys_OpenCode(UiKeys *k, char *buf, u8 max, const char *title);
void UiKeys_Draw(const UiKeys *k, int y0);
int UiKeys_Touch(UiKeys *k, int y0, int px, int py);     // a tap
int UiKeys_Nav(UiKeys *k, u16 down);                     // D-pad / A (B = done)
