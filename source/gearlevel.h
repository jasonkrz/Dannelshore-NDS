// The item level of one exact piece, and what it would do for this hero.
#pragma once
#include "enhance.h"

// ItemData.ilvl (tools/item_level.py) moved by what this piece carries: scrolls, bonus lines by their rolled values, "+1
// <skill>". e NULL or empty = ilvl itself. 0 = not gear.
int Gear_Level(u16 item, const ItemEnh *e);

// A piece's own stats as this hero wears it, one per ItemData.mods entry: an heirloom's by the hero's level, a
// raised piece's (ItemEnh.up) by the level it was raised to, never over the hero's own. A raised piece's flat stats grow as
// gear's own do, and stop at the item level of a usual blue of that level; percent stats stay as they are.
#define GEAR_MODS 16        // mods on one item (pack_assets.py asserts it)
void Gear_BaseStats(u16 item, const ItemEnh *e, s32 *v);
int Gear_RaisedLv(u16 item, const ItemEnh *e);                 // the level it counts as (its own when not raised)
int Gear_RaiseTo(u16 item, const ItemEnh *e);                  // the level the smith can raise it to now, 0 = nothing to win

// Against the piece worn in its slot (rings: the weaker one). The arrow is the hero's own gain in fighting strength:
// damage with the stats, weapon, main attack and set bonuses this hero has, a quarter of it toughness. Drop, meso and EXP
// don't count. The number is the difference in item level, shown only where it agrees with the arrow.
typedef struct {
    s8 dir;                 // +1 stronger, 0 about even, -1 weaker
    bool big;               // stronger by GEAR_BIG or more: two arrows
    bool num;               // show lv
    s16 lv;                 // item levels against the worn piece
} GearCmp;
bool Gear_Compare(u16 item, const ItemEnh *e, GearCmp *out);   // false = no sign: not gear, worn already, or the hero can't wear it
bool Gear_CompareBag(int slot, GearCmp *out);                  // the Equip tab's stack, remembered until the bag or the hero changes
s32 Gear_Gain(u16 item, const ItemEnh *e, bool bare);          // that gain, 1/100 %; bare = the worn piece's own lines left out too
#define GEAR_EVEN 50        // under half a percent either way: about even
#define GEAR_BIG  600        // from 6 %: +3.8 % kills an hour, a boss 4.6 % sooner

// source/gen/ilvl.c
extern const u16 kIlvlW[STAT_COUNT][2];
extern const s32 kIlvlArmor[2], kIlvlWeapon[WEAPON_TYPE_COUNT][2];
extern const u8 kIlvlShare[SLOT_COUNT];
#define RAISE_STEPS 25      // = tools/item_level.py: where a raised piece stops, an entry every 5 levels
extern const u8 kRaiseSlot[SLOT_COUNT][RAISE_STEPS], kRaiseWeapon[WEAPON_TYPE_COUNT][RAISE_STEPS];
