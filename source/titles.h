// Titles. content/titles.json (tools/titles_2026_12_04.py, packed by
// tools/pack_tables.py into gTitles): earned once and kept by the hero (save v63: a bit per title), from a town at
// Exalted, a town's whole quest arc, world bosses, Hard dungeons, dungeon bosses, the Wardrobe's % and a full talent web
// at the cap. Checked once a second (Titles_Tick) with a toast ("Title earned: Champion of Oakhaven"); the first check
// after a load is silent.
//
// One title is shown at a time, under the hero's name on the name tag (portal.c): picked on Journal > Feats > Titles from
// None, the titles earned and the achievements' titles claimed (achieve.h). Showing one changes nothing else: an
// achievement title's stats come from wearing it on its Feats card (wearing one there shows it too).
#pragma once
#include <nds.h>

enum TitleKind { TK_EXALTED, TK_ARC, TK_WORLDBOSS, TK_HARD, TK_HARD_PAR, TK_DUNGEONS, TK_WARDROBE, TK_TALENTS,
                 TK_HOSTILE, TK_HATED, TK_TWOFACED, TK_QUEST };   // = pack_tables.py TITLE_KINDS (bad standing)

// cut = where the name tag breaks the text into two lines (a space's index; 0 = one line)
// arg = TK_EXALTED / TK_ARC / TK_HOSTILE / TK_HATED: the gRepTowns index; TK_TWOFACED: Exalted with the low byte's
// town while Hostile (or worse) with the high byte's; else the count needed
typedef struct { u32 hash; const char *text, *desc; u8 kind, bit, cut; u16 arg; } TitleDef;

#define TITLE_SAVE_BITS 128
#define TITLE_TAG_W     58      // the name tag's widest line (64 px sprite less the plate's margins)

void Titles_Tick(void);                 // once a second: newly earned -> toast
bool Titles_Earned(int t);              // gTitles index
int Titles_EarnedCount(void);

const char *Titles_ShownText(void);     // the title on the name tag, NULL = none
int Titles_Cut(const char *text);       // its two-line break for the tag (0 = one line)

// the Titles list (Journal > Feats): row 0 = None, then the titles earned (gTitles order), then the claimed feat titles
int Titles_Rows(void);
const char *Titles_RowText(int row);    // "None" for row 0
const char *Titles_RowDesc(int row);    // how it was earned
bool Titles_RowShown(int row);
void Titles_Show(int row);
void Titles_OnAchWorn(int a, bool on);  // achieve.c: a feat title worn (shown too) / taken off (hidden if shown)

// save v63
void Titles_Capture(u32 earned[TITLE_SAVE_BITS / 32], u32 *shown);
void Titles_Apply(const u32 earned[TITLE_SAVE_BITS / 32], u32 shown);
