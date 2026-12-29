// Variable-width text on a full-screen tile canvas (bottom screen, sub BG0).
// Text is rasterised into a RAM copy of 768 unique 4bpp tiles; only tile
// rows touched since the last flush are uploaded (call Text_Flush in vblank).
// Font: monogram (CC0), 12px cell. Extra glyphs: "\x80" coin, "\x81" bullet.
// the DS buttons as solid keycaps (tools/gen_art.py FONT_EXTRA): use the macros, joined as
// separate literals (GLY_A " OK": "\x8AOK" would read as one hex escape)
#define GLY_UP    "\x86"
#define GLY_DOWN  "\x87"
#define GLY_LEFT  "\x88"
#define GLY_RIGHT "\x89"
// the world map's buttons and the mount (tools/gen_art.py FONT_EXTRA)
#define GLY_YOU   "\x95"
#define GLY_KEY   "\x96"
#define GLY_NEAR  "\x97"
#define GLY_INK   "\x98"
#define GLY_ZOUT  "\x99"
#define GLY_ZIN   "\x9A"
#define GLY_MOUNT "\x9B"
#define GLY_SWAP  "\xB2"   // the Wardrobe: a better copy swaps with the kept one
#define GLY_A     "\x8A"
#define GLY_B     "\x8B"
#define GLY_X     "\x8C"
#define GLY_Y     "\x8D"
#define GLY_L     "\x8E"
#define GLY_R     "\x8F"
#pragma once
#include <nds.h>

enum TextColor {            // sub palette bank 15
    TC_CLEAR = 0, TC_WHITE = 1, TC_SHADOW = 2, TC_GOLD = 3, TC_GREEN = 4, TC_RED = 5,
    TC_MUTED = 6, TC_BLUE = 7, TC_CHIP_ON = 8, TC_CHIP_OFF = 9, TC_CHIP_EDGE = 10,
    TC_UNCOMMON = 11, TC_RARE = 12, TC_EPIC = 13, TC_LEGEND = 14, TC_CELL = 15,
};
// rarity -> name/border colour (common = white)
static inline u8 Text_RarityColor(u8 rarity)
{
    static const u8 k[5] = { TC_WHITE, TC_UNCOMMON, TC_RARE, TC_EPIC, TC_LEGEND };
    return rarity < 5 ? k[rarity] : TC_WHITE;
}

#define TEXT_LINE_H 11
#define TEXT_SMALL_LINE_H 7
// The small font: 3x5 glyphs, 7 px lines.
// Every Text_* call uses it while on; set it back after. Text_LineH = the line height of the font in use.
void Text_SetSmall(bool on);
bool Text_IsSmall(void);            // the small font is in use
int  Text_LineH(void);

void Text_Init(int bgLayer, int mapBase, int tileBase);
extern u32 gTextDraws;                                  // draws so far (ui_sub.c: did a tap change anything?)
void Text_Flush(void);                                  // vblank: upload dirty rows
// Tile rows [row0, row1) use the light-on-dark palette (header ribbon) or parchment ink.
void Text_SetRowsDark(int row0, int row1, bool dark);
// one ink (both the parchment and the dark palette) set to any colour for a while, e.g. a potion's liquid
// drawn on the text layer; Text_InkRestore puts back what was there. One override at a time.
void Text_InkOverride(u8 tc, u16 color);
void Text_InkRestore(void);
void Text_SetRectDark(int tx, int ty, int tw, int th, bool dark);   // the same for a block of tiles

int  Text_Width(const char *s);
// Draws with a 1px drop shadow. Returns x after the last glyph.
int  Text_Draw(int x, int y, const char *s, u8 color);
void Text_DrawCentered(int cx, int y, const char *s, u8 color);
void Text_DrawPlainCentered(int cx, int y, const char *s, u8 color);   // no drop shadow
void Text_DrawRight(int rx, int y, const char *s, u8 color);
const char *Text_RarityName(u8 rarity);       // "Uncommon".."Legendary"; NULL for common
void Text_DrawOutlinedRight(int rx, int y, const char *s, u8 fill, u8 outline);
// Draws s in at most w px. Too wide: clipped, and after a moment it scrolls in place to show the rest
// (then back). Returns x + the width used.
int  Text_DrawFit(int x, int y, int w, const char *s, u8 color);
// frames Text_DrawFit takes to show s whole in w px: its pause, the scroll to the end and a pause there
// (0 = it fits). Toasts stay up at least this long.
int  Text_FitFrames(int w, const char *s);
// Draws s in at most w px without scrolling: too wide, it's cut at a whole glyph and ends in "..." (list rows
// next to a price / tag, where a clipped or scrolling name ran into its neighbour). Returns x after it.
int  Text_DrawEllipsis(int x, int y, int w, const char *s, u8 color);
int  Text_DrawGoal(int x, int y, int w, const char *s, u8 color);   // the same, a quest goal's count ("3/10") kept whole
const char *Text_CountTail(const char *s);             // where that count starts (its space), NULL without one
// Word-wraps within maxW pixels; '\n' forces a break. Returns lines drawn.
int  Text_DrawWrapped(int x, int y, int maxW, const char *s, u8 color);
// Same, but stops after maxLines lines (the last one ends in "..." when text was cut).
int  Text_DrawWrappedN(int x, int y, int maxW, const char *s, u8 color, int maxLines);
const char *Text_DrawLines(int x, int y, int maxW, const char *s, u8 color, int lines);   // no "...": returns the rest
const char *Text_WrapSkip(const char *s, int maxW, int lines);   // where the text after `lines` wrapped lines starts

// Text reveal (NPC talk, scene bubbles): between Begin and End, the Text_* draws count "units" (each
// character drawn, each item link, and a space at each line's end) across calls, and draw only units [from, to):
// draw a page once with [0, 0) to count it, then [shown, more) each frame to add the next letters.
#define TEXT_REVEAL_MAX 640
void Text_RevealBegin(int from, int to);
int  Text_RevealEnd(void);                              // the units counted
const char *Text_RevealUnits(void);                     // their characters (up to TEXT_REVEAL_MAX), for the voices
// (the WoW-style fade) each unit's step while it fades in, read by the draws until Text_RevealEnd:
// half of it in the muted colour, all of it muted, half of it in its own colour, whole (with its shadow).
enum { TEXT_FADE_HALF_MUTED, TEXT_FADE_MUTED, TEXT_FADE_HALF_INK, TEXT_FADE_WHOLE };
void Text_RevealSteps(const u8 *steps);

// Item links (dialogue): "\x1D" hi lo = item (hi-1)*255 + lo-1, written as {item:key} in
// quests.json / npcs.json (tools/content.py rich_c). Drawn as the item's name, highlighted and
// underlined. While recording, every link drawn remembers its box so a tap can find it.
#define TEXT_LINK 0x1D
void Text_LinksBegin(void);                             // clear + start recording link boxes
void Text_LinksEnd(void);                               // stop recording (boxes stay)
void Text_LinksResume(void);                            // record more links after the ones kept (no clear)
u16  Text_LinkAt(int x, int y);                         // item under a tap, ITEM_NONE if none
// Bubble ink (dialogue): parchment ink palette swapped for white bubble / black ink while true.
void Text_SetBubble(bool on);
void Text_SetBoardLook(void);
void Text_SetCampLook(void);      // character select: charcoal + firelight (undo: Text_SetBubble(false))
void Text_SmithHeat(int pct);        // its ember glow flares, 100 .. 0
void Text_SetSmithLook(void);     // the reforge counter: leather, iron, embers (undo: Text_SetShop(false))
void Text_SetPostLook(void);      // the post counter, the stall's drawer: ui_parts.h (undo: Text_SetShop(false))
void Text_SetFlat(bool on);       // no drop shadow while on (ink on paper); set it back after
void Text_SetPaper(bool on);           // a card written for dark ground, drawn on paper: white = ink, gold = wax ... no shadow
void Text_ClipRows(int y0, int y1);   // glyphs only in pixel rows [y0, y1); (0, 192) = all
void Text_SetSkyLook(void);       // the skill web (undo: Text_SetBubble(false))
#define TEXT_SKY_FAINT 11         // (in that look) quiet line, then a step brighter
#define TEXT_SKY_MID   12
#define TEXT_CAMP_NIGHT 11        // (in that look) the dark, then the firelight's three steps
#define TEXT_CAMP_GLOW1 12
void Text_SetGraveLook(void);     // the death page: stone, grooves, night (undo: Text_SetBubble)     // bulletin boards: ink on parchment over cork (undo: Text_SetBubble)
// NPC shop look: TEXT_PAL becomes ink on cream tags over wood (TC_CELL = wood, TC_CHIP_EDGE = dark wood,
// TC_CHIP_ON = selection blue); rows set with Text_SetRowsWood get light text on wood. Undo: Text_SetShop(false)
// + Text_SetRowsDark(rows, false).
void Text_SetShop(bool on);
void Text_SetShopLook(bool on, bool mystic);   // mystic: the carnival's Grist shop (velvet + lavender, same slots)
void Text_SetRowsWood(int row0, int row1);
#define TEXT_PAL_WOOD 13
void Text_SetWoodPal(const u16 *pal);                   // that bank's 16 colours, for a picture on those rows (Text_Blit)
void Text_Blit(int x, int y, int w, int h, const u8 *px);   // a 4bpp picture (rows, w even, 0 = nothing there)

void Text_FillRect(int x, int y, int w, int h, u8 color);
void Text_Plots(const u8 *xs, const u8 *ys, const u8 *cs, int n);  // n pixels, later over earlier
// save a block of tiles (pixels + palettes) and put it back (frees it). UiTip uses these.
void *Text_Snap(int tx, int ty, int tw, int th);
void Text_Unsnap(void *snap, int tx, int ty, int tw, int th);
void Text_Clear(void);
// Rounded "pill" (status chips, tags).
void Text_Pill(int x, int y, int w, int h, u8 fill, u8 edge);
// (subtle Flyff / WoW polish) the same pill raised: a `hi` line inside its top edge, `lo` inside its
// bottom and right edges, and a 1 px drop shadow below and right of it (shadow TEXT_NO_SHADOW = none).
#define TEXT_NO_SHADOW 0xFF
void Text_PillBevel(int x, int y, int w, int h, u8 fill, u8 edge, u8 hi, u8 lo, u8 shadow);
// 1px circle outline (stamp rings), clipped to the screen.
void Text_Ring(int cx, int cy, int r, u8 color);
u8 Text_Peek(int x, int y);         // the colour at a pixel (0 = clear)
// 1px line (skill-tree connectors).
void Text_Line(int x0, int y0, int x1, int y1, u8 color);
void Text_LineDotted(int x0, int y0, int x1, int y1, u8 color, int period);   // every period-th pixel
int Text_GlyphIndex(u8 ch);           // font glyph for a character (gFontRows / gFontAdvance)
