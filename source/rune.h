// Stylus runes (roadmap item 7): a skill with "rune" in skills.json opens the rune pad on
// the bottom screen when you cast it by hand. Trace the faint glyph (start at the ring) and lift the stylus:
// the cleaner the trace, the stronger the cast (up to +100% power). A sloppy trace, running out of time or
// "Cast" just casts it normally, so a rune is only ever a bonus. Auto-hunt casts never ask for one.
#pragma once
#include <nds.h>

bool Rune_Begin(u8 skillIdx);       // false = the pad can't open now (another page is up): cast normally
bool Rune_TakeCast(u8 *skillIdx, u8 *bonusPct);   // a finished rune waiting to be cast (once)
int Rune_Score(const s16 *pts, int n, u8 glyph);  // 0-100: how well a stroke matches a glyph (test hook)
