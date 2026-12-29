// Town shops (NPC, meso): content/shops.json via tools/pack_tables.py. Separate from
// the player Free Market (market.c). One shop per shopkeeper: a town
// may have several (grocer, smith, fishmonger...), each with locally sourced stock;
// every line has a stock cap and refills one unit every N real minutes (counts while
// the DS is off). Buy price = item price x SHOP_PRICE_MULT, minus shop_discount.
// Opened by talking to the keeper; the Bag's merchant opens the town's general store.
#pragma once
#include <nds.h>

// x4 -> x5; selling still pays the item price
#define SHOP_PRICE_MULT 5
// the Armorer's rotating class gear, sold through the same shop page (armory.h): every Shop_* call
// takes it like a real shop
#define SHOP_ARMORER (SHOP_COUNT)
#define SAVE_SHOP_LINES 128         // stock entries kept in the save (the v1 block)
#define SAVE_SHOP_LINES_MORE 192    // v49: 129-320 (261 lines; past 128 bought-out lines came back full)
#define SAVE_SHOP_LINES_MORE2 64    // v63: 321-384 (the catch-up journals' lines passed 320)

// grist = its price in Grist (Grist shops: shops.json "currency": "grist"; 0 in meso shops)
// lvl = the hero level the keeper sells it from (items.json shop_level: the bigger HP potions; 0 = any)
// rep | SHOP_REP_ACCOUNT (shops.json "account"): on the shelf only once some hero of the account has the
// shop's town at Exalted (catchup.h), for any standing
#define SHOP_REP_ACCOUNT 0x80
// | SHOP_REP_WEEK (shops.json "week"): a weekly rotation: a third of a shop's "week" lines on the shelf each
// week (the music shops' sheets)
#define SHOP_REP_WEEK 0x40
// | SHOP_REP_PIECE (shops.json "boss_piece"): a story boss's outfit piece: on the shelf once this hero has
// beaten that boss (recall.h Recall_Sells), until the account has the piece
#define SHOP_REP_PIECE 0x20
#define SHOP_WEEK_SHARE 3
typedef struct { u32 item; u16 cap; u16 restockMin; u8 rep; u16 grist; u8 lvl; } ShopLineDef;   // item = FNV-1a of its key; rep = RepTier needed
// room = the interior its keeper stands in (towns.json rooms take keepers indoors; 0 = on the street): the shop
// opens there by talking, and the Bag's merchant finds it on the street and in the room
// rotate = a rotating cart (the Croft's visitor): a third (1 / rotate) of the lines a day; 0 = all
// currency = FNV-1a of an item key (festival shops: priced in that event token, the lines' grist field
// holding the price; 0 = meso / Grist). map 0 = the keeper's shop in every zone it stands in (the Festival Heralds).
typedef struct { u32 id, map; const char *name; u16 first; u8 count; u16 npc; bool general; bool grist; u32 room; u8 rotate; u32 currency; const char *greet; } ShopDef;   // id = FNV-1a of the shop key

typedef struct { u32 shop, item; u8 stock, stockHi, _p[2]; u32 at; } ShopStockSave;   // stockHi: 0 in older saves; 16 B; shop = ShopDef.id

void Shop_Init(void);               // resolve hashes (once, after content tables exist)
int Shop_ForLevel(int level);       // that zone's general store (else its first shop), -1 = none
int Shop_ForNpc(int npc, int level);   // the shop gNpcs[npc] keeps in that zone, -1 = none
void Shop_SetOpen(int shop);        // the shop gPageShop opens next (else the zone's general store)
// The Grist shop's look, shared with the Grist page (ui_grist.c): midnight velvet over rows y0..y1 (text rows 5-8
// and 21-23 in the velvet palette, 9-20 the lavender cards' ; Text_SetShopLook(true, true)), and the twinkling
// stars right of a strip title (x 156-247, y 44-50) and under the counter bar (y 189), every 6 ticks.
void UiShop_Velvet(int y0, int y1);
void UiShop_Twinkle(int tick);
const char *Shop_Name(int shop);
u16 Shop_Token(int shop);
int Shop_ById(u32 id);               // the shop with this shops.json key hash, -1 = none // a festival shop's token item (ITEM_NONE: meso / Grist)
int Shop_Lines(int shop);           // shown lines: those under the hero's level (ShopLineDef.lvl) are left off
u16 Shop_Item(int shop, int line);  // ITEM_EMPTY if the item no longer exists
u16 Shop_Stock(int shop, int line);  // refills first
u16 Shop_Cap(int shop, int line);
u32 Shop_SecsToNext(int shop, int line);   // until one more unit (0 = full)
u32 Shop_GoodsPrice(u16 item);      // what the meso shops ask for a material / crafted good, undiscounted; 0: item price x5
u32 Shop_UnitPrice(u16 item);       // meso, after shop_discount + the town's reputation discount (you're in its town)
// Grist shops (the carnival's conjurer in Oakhaven): priced in Grist, at full price (no discount,
// like every Grist purchase), no Sell tab. Shop_Price is what one unit of that line costs in the shop's currency.
bool Shop_IsGrist(int shop);
u32 Shop_Price(int shop, int line);
u32 Shop_Purse(int shop);           // what you carry of its currency (meso / Grist)
u32 Shop_Discount(void);            // total % off here
int Shop_Town(int shop);            // gRepTowns index, -1 = none
u8 Shop_RepNeed(int shop, int line);   // RepTier needed (0 = anyone)
bool Shop_Locked(int shop, int line);  // reputation short
u32 Shop_Step(int shop, int line);          // units one restock brings (ammunition: many)
bool Shop_Buy(int shop, int line, u16 n);   // pays, stocks the bag; false = can't (meso or Grist / room / stock)

// the not-full lines, into out[] (SAVE_SHOP_LINES), more[] (SAVE_SHOP_LINES_MORE), then more2[] (SAVE_SHOP_LINES_MORE2)
void Shop_Capture(ShopStockSave *out, ShopStockSave *more, ShopStockSave *more2);
void Shop_Apply(const ShopStockSave *in, const ShopStockSave *more, const ShopStockSave *more2);
