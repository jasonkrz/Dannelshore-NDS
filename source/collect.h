// The Collection log (docs/DROPS.md): every piece
// of gear and cosmetic this hero has ever held stays in the log, and how many monsters and chests gave. Shown on the
// Journal's Log tab (ui_collect.c).
//
// Saved as half a byte per item (v59), by its permanent number (content/collect_ids.json, nitrofs/collect.bin:
// tools/pack_collect.py), so items added or reordered never move anyone's log: 0 = never held, 1 = held (bought, made,
// a reward...), 2..15 = and 1..14 drops of it found (14 = that many or more).
#pragma once
#include <nds.h>

#define COLLECT_IDS   4096                // (v87: was 3072) gear, cosmetics, life skill tools
#define COLLECT_BYTES (COLLECT_IDS / 2)
#define COLLECT_SAVE_LO 1536              // the v59 block (save.h collect); the rest is v87's collectMore
#define COLLECT_DROPS_MAX 14

bool Collect_Kind(u16 item);            // a piece the log keeps: gear, a cosmetic, a life skill tool
extern u8 gCollect[COLLECT_BYTES];      // the save's block (save.c)

int  Collect_Id(u16 item);             // its permanent number, -1 none
void Collect_Each(bool (*want)(int id), void (*got)(u16 item));    // every item whose number is wanted: one read of the file, no memory
bool Collect_Logged(u16 item);          // it has a place in the log
bool Collect_Has(u16 item);             // held at least once
int  Collect_Drops(u16 item);           // drops of it found, 0..COLLECT_DROPS_MAX
void Collect_Got(u16 item);             // held now
void Collect_Drop(u16 item);            // a monster / chest gave one
void Collect_Tick(void);                // once a frame: whatever is new in the bag goes into the log
// After a hero is loaded (and the account vault is attached): what they already wear, carry, keep and have found in
// the bestiary (a save from before the log starts with all of that in it)
void Collect_Sync(void);
void Collect_Forget(void);              // another hero: every slot of the bag counts as new (save.c, a new hero)
bool Collect_Table(bool on);            // every item's number in RAM while a page asks about all of them (7.5 KB)
