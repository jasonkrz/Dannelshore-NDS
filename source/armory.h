// The Armorer's stock (ui_armory.c): six pieces around your level, four for your class, a new rotation every 4 real
// hours and in every town; sold through the shop page as SHOP_ARMORER (shop.c), priced by Armory_Price.
#pragma once
#include <nds.h>

#define ARMORY_STOCK    6
#define ARMORY_ROT_SECS (4 * 3600)
#define ARMORY_MESO_LV  1500        // (1,200 -> 1,500 with the shops' x5) a piece: about 40 minutes of kill meso at its level (x slot, x rarity)

void Armory_Restock(void);          // a new rotation when the clock or the town changes
int Armory_Lines(void);
u16 Armory_Item(int line);          // ITEM_EMPTY past the stock
bool Armory_Sold(int line);         // bought this rotation
u32 Armory_SecsLeft(void);          // until the next rotation
u32 Armory_Price(u16 item);
bool Armory_Buy(int line);          // pays, puts it in the bag; false = can't (meso / room / sold)
