// Loadouts ("make loadouts a bit better for both gear
// and skills", "find the best place in the UI ... streamline it"): three whole heroes, the header's 1 2 3 (ui_sub.c) and
// the Hero page's Loadout tab (ui_equip.c). A loadout is the gear worn, the class skill points, the talents with the
// subclass, the skill bar (Player.barKey of the same number) and the skills auto-hunt leaves alone.
// The one that is on follows the hero, as the bars always did: what is worn and learned now is it, and it is written down
// when another one goes on. An empty number starts as a copy (its bar stays its own). A switch is free, anywhere outside
// a fight; in a fight the numbers change the bar alone, as before. Points come back only through the Memory Keeper, which
// touches the one that is on.
// A loadout names pieces, it never holds them: per slot the item (key hash) and a 16-bit print of its upgrades, so of two
// Iron Swords the scrolled one goes back on. What was worn takes the bag cell the new piece leaves (a swap). A piece found
// nowhere (the vault, the mail) is missing: what is worn in that slot stays, the loadout keeps naming it.
// Save: the v64 / v66 blocks as they were. The class skills and the auto-hunt marks sit in WebSave's spare bytes
// (PackPoints), so the layout and SAVE_VERSION are unchanged.
#pragma once
#include <nds.h>
#include "combat.h"
#include "enhance.h"
#include "talent.h"
#include "gen/assets.h"

#define LOADOUT_COUNT 3
#define LOADOUT_SLOTS 20                    // >= SLOT_COUNT
#define LOADOUT_NAME  12

typedef struct {
    u32 item[LOADOUT_SLOTS];                // item key hash per EquipSlot, 0 = empty
    u16 print[LOADOUT_SLOTS];               // Loadout_Print of that piece
    char name[LOADOUT_NAME];                // "" = the default (Loadout_Name)
} LoadoutSave;                              // 132 B (save v64)

#define LOADOUT_WEB 64                      // web rows: each takes a point at least, and there are 60 at most
typedef struct {
    WebSave node[LOADOUT_WEB];              // Talent_Capture's rows (hash 0 = the end); _p: a class skill (PackPoints)
    u32 classHash;                          // the class they were saved on (gClassHash)
    u8 saved, _p[3];                        // saved: 0 a v64 loadout (gear only), 1 + talents (v66), 2 + class skills and
                                            // auto-hunt marks. _p[0], the first row's only: the loadout that is
                                            // on + 1, LOADOUT_COUNT + 1 none, 0 not settled yet. _p[1]: the stance kept up
} LoadoutWebSave;                           // 520 B (save v66)

extern LoadoutSave gLoadout[LOADOUT_COUNT];
extern LoadoutWebSave gLoadoutWeb[LOADOUT_COUNT];

u16 Loadout_Print(u16 item, const ItemEnh *e);
void Loadout_Reset(void);                   // a new hero: none saved
int Loadout_On(void);                       // the one that is on, -1 none (an older save's three, all different from this)
bool Loadout_Used(int k);                   // anything in it (the one that is on: always)
void Loadout_Name(int k, char *b, int n);
void Loadout_SetName(int k, const char *name);
u16 Loadout_Item(int k, int slot);          // ITEM_NONE none
int Loadout_Pieces(int k);                  // pieces it names
int Loadout_Missing(int k, u16 *first);     // pieces neither worn nor in the bag, and the first of them
const char *Loadout_SpecName(int k);        // its subclass (NULL none)
void Loadout_Clear(int k);                  // emptied (never the one that is on)

const char *Loadout_No(void);               // why the whole hero can't change now ("In a fight"), NULL = it can
typedef struct {
    bool copied;                            // it was empty: a copy of what was on
    bool over;                              // it held more points than this hero has earned: they came back unspent
    u8 missing, blocked;                    // pieces found nowhere / that can't go on or off now
    u16 missItem;                           // the first missing one
} LoadoutResult;
void Loadout_Switch(int k, LoadoutResult *r);

// a piece a loadout needs: which one (-1 none, or there are spares like it). Never sold, listed, sent or thrown away.
int Loadout_Holds(u16 item, const ItemEnh *e);
void Loadout_HeldText(int k, const char *what, char *b, int n);     // "Boss uses it: not sold"
void Loadout_Repoint(u16 item, u16 before, u16 after);   // a piece was scrolled / reforged: the loadouts follow it

// the numbers with loadout k on, without putting it on (what is running on the hero counts as now)
typedef struct { s32 lo, hi; StatBlock st; } LoadoutFacts;
void Loadout_Peek(int k, LoadoutFacts *f);
