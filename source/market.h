// Free Market: a SIMULATED PLAYER-TO-PLAYER market, separate from NPC shops (NPC
// merchants buy at fixed prices in towns; NPC shops with fixed stock come later).
// Offline-friendly: everything is a pure function of
// the DS clock, so it keeps working while the game is off:
//   - Market value of an item drifts with time (6-hour knots, 60%..160% of 3x its
//     merchant price; gear 3x / 3x / 3.5x / 4.2x / 5.5x by rarity), deterministic per item -> no state to save.
//   - Your listings (8 shop slots): each unit sells after a delay that depends on
//     your asking price vs market value and the item's rarity. Sales are worked out
//     from listedAt whenever time moves (on load, and every second while playing),
//     paid straight into your meso minus a 5% market tax.
//   - Other players' shops: 12 offers from named (generated) players that change
//     every 4 hours (seeded by the time block), priced off market value, minus
//     shop_discount (the Beginner's haggling works here too, to 40%), never below the merchant price.
//   - Gear keeps its upgrades (scrolls, crafted bonus stats) when listed or bought,
//     and is worth more for them (Enh_ValuePct, Market_ValueOf). Some player offers are upgraded gear.
//   - Your shop starts with 8 slots; more are bought with Grist (+4 at a time, up to 32).
// Listing, buying and cancelling happen in towns; the page can be browsed anywhere.
#pragma once
#include <nds.h>
#include "enhance.h"

#define MARKET_LISTINGS   32       // most shop slots you can own
#define MARKET_BASE_SLOTS 8        // free; the rest are bought with Grist
#define MARKET_SLOT_STEP  4
#define MARKET_SLOT_GRIST 25       // Grist per +MARKET_SLOT_STEP slots
#define MARKET_SAVE_BASE  8        // listings in MarketSave; the rest go in SaveData.marketExt
#define MARKET_OFFERS     12
#define MARKET_TAX_PCT  5
#define MARKET_RESTOCK_SECS (4 * 3600)

typedef struct { u32 item; u16 count, sold; u32 listedAt, secsPerUnit, unitPrice; } MarketListingSave;   // 20 B
typedef struct {
    MarketListingSave list[MARKET_SAVE_BASE];
    u32 offerBlock, offerBought;     // restock block the bought-mask belongs to
    u32 earned;                      // lifetime proceeds (after tax)
    u8 extraSlots, _p[3];            // v14: slots bought with Grist
} MarketSave;                        // 176 B

typedef struct { u16 item; u16 count, sold; u32 listedAt, secsPerUnit, unitPrice; ItemEnh enh; } MarketListing;
typedef struct { u16 item, count; u32 price; bool bought; ItemEnh enh; } MarketOffer;   // price = whole lot
typedef struct { u16 units; u32 meso; u16 item; } MarketSales;            // item = last item sold

typedef struct {
    MarketListing list[MARKET_LISTINGS];     // item = 0xFFFF when the slot is free
    u32 offerBlock, offerBought, earned;
    u8 slots;                                // shop slots owned (MARKET_BASE_SLOTS + bought)
} Market;
extern Market gMarket;

void Market_Reset(void);
u32 Market_Now(void);
bool Market_Tradable(u16 item);
u32 Market_Value(u16 item, u32 now);         // market value of one plain unit right now
u32 Market_ValueOf(u16 item, const ItemEnh *e, u32 now);   // ... with its upgrades
u32 Market_SecsPerUnit(u16 item, u32 unitPrice, u32 value);
int Market_FreeSlot(void);                   // -1 = every owned slot in use
int Market_Used(void);
bool Market_CanExpand(void);                 // below MARKET_LISTINGS
bool Market_Expand(void);                    // pays MARKET_SLOT_GRIST Grist for +MARKET_SLOT_STEP slots
// caller already took them from the bag; enh = the gear's upgrades (NULL = none); -1 = no slot
int Market_List(u16 item, u16 count, u32 unitPrice, const ItemEnh *enh);
bool Market_Cancel(int slot);                // unsold units back to the bag (false: no room, nothing changes)
u16 Market_Left(int slot);                   // units still for sale
u32 Market_SecsToNext(int slot);             // until the next unit sells
// Work out sales up to now and pay them. toast = report them in the header (online).
MarketSales Market_Advance(bool toast);
void Market_Offers(MarketOffer out[MARKET_OFFERS]);   // what other players are selling right now
void Market_SellerName(int k, char *out, int n);     // the (generated) player behind offer k
bool Market_Buy(int i);                      // pays + puts the lot in the bag
u32 Market_RestockIn(void);                  // seconds until the player offers change

#define MARKET_SAVE_EXT (MARKET_LISTINGS - MARKET_SAVE_BASE)
void Market_Capture(MarketSave *s, MarketListingSave ext[MARKET_SAVE_EXT],
                    ItemEnhSave enh[MARKET_LISTINGS], CraftSave craft[MARKET_LISTINGS], u8 tier[MARKET_LISTINGS]);
void Market_Apply(const MarketSave *s, const MarketListingSave ext[MARKET_SAVE_EXT],
                  const ItemEnhSave enh[MARKET_LISTINGS], const CraftSave craft[MARKET_LISTINGS], const u8 tier[MARKET_LISTINGS]);
