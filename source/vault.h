// The weekly chest. Three tracks fill during a calendar
// week (Cal_Week, as the board's weekly notices): dungeon clears (a Hard clear counts 2), world boss kills, and board
// notices that come back (daily / weekly repeats) turned in. Each threshold reached unlocks one slot:
//   dungeons VAULT_DUN_1 / _2 / _3 points, world bosses VAULT_WB_1 / _2, board notices VAULT_BOARD_1 / _2.
// Next week the Weekly Chest at the Croft (the Croft Ledger's Weekly button, ui_croft.c / ui_vault.c) opens on them: one gear roll per slot at the hero's
// level, shown before choosing; the hero takes one and the rest are gone. Rolled the first time the chest is opened
// that week (and saved, so a reload shows the same pieces). Unopened, a week's rewards stay one more week (so two may
// wait: the older shows first), then they are gone. No clock set (day < 1000): nothing counts. Saved (v62, VaultSave).
// Test mode vault=1: a full set waits now.
#pragma once
#include <nds.h>

#define VAULT_DUN_1    1
#define VAULT_DUN_2    4
#define VAULT_DUN_3    8
#define VAULT_WB_1     1
#define VAULT_WB_2     3
#define VAULT_BOARD_1  3
#define VAULT_BOARD_2  10
#define VAULT_SLOTS    7        // bits 0-2 dungeons, 3-4 world bosses, 5-6 board notices
#define VAULT_PEND     2

enum { VTRACK_DUNGEON, VTRACK_WORLDBOSS, VTRACK_BOARD, VTRACK_COUNT };
#define VAULT_FOCUS_BYTE VTRACK_COUNT   // VaultSave.count[3] (spare): the chest's choices (kinds, favoured piece)
enum { VKIND_WEAPON, VKIND_ARMOR, VKIND_JEWELRY, VKIND_COUNT };
#define VAULT_FAV_COUNT 12

typedef struct {
    u32 week;                   // the week it opens in (the week after it was earned); 0 = empty
    u8 slots;                   // unlocked slots, a bit each
    u8 opened;                  // a piece was taken
    u8 rolled;                  // item[] holds this set's pieces
    u8 pick;                    // the slot taken
    u16 item[8];                // per slot (ITEM_NONE: nothing in the band)
} VaultPend;
typedef struct {
    u32 week;                   // the week the counts are for
    u8 count[4];                // VTRACK_* (capped at 255)
    VaultPend pend[VAULT_PEND];
} VaultSave;

void Vault_OnDungeonClear(bool hard);
void Vault_OnWorldBoss(void);
void Vault_OnBoard(void);

bool Vault_Active(void);                 // the clock is set (or test mode)
u8 Vault_Count(int track);               // this week's
u8 Vault_Goal(int track, int tier);      // tier 0..; 0 = no such tier
int Vault_Tiers(int track);
u32 Vault_SecsToReset(void);
// what waits in the chest now (the oldest unopened set this week may open), NULL = nothing
const VaultPend *Vault_Waiting(void);
int Vault_WaitingSets(void);             // 0..2
bool Vault_Roll(void);                   // roll the waiting set's pieces (once); false = nothing waits
bool Vault_Take(int slot);               // take that piece: the rest are gone (false + toast: no room)
const char *Vault_SlotName(int slot);    // "Dungeons 4", ...

void Vault_Capture(VaultSave *out);
void Vault_Apply(const VaultSave *in);

// what is at stake: each slot's quality floor, whether this week's counts unlock it, the pieces' level
// range; and the choices:
// the kinds of gear it may give, and one favoured piece
u8 Vault_SlotFloor(int slot);            // a Rarity
bool Vault_SlotOpen(int slot);
void Vault_LevelRange(int *lo, int *hi);
bool Vault_KindOn(int k);                // VKIND_*
void Vault_ToggleKind(int k);            // (the last one ticked stays)
const char *Vault_KindName(int k);
u32 Vault_KindSlots(void);               // EquipSlot bits of the kinds ticked
u8 Vault_Fav(void);                      // 0 = none
void Vault_SetFav(u8 f);                 // (ticks its kind)
const char *Vault_FavName(u8 f);
u32 Vault_FavSlots(u8 f);
