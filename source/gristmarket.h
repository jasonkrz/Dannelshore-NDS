// Grist stalls in the Free Market.
// content/grist_stalls.json (tools/pack_tables.py): three stalls after the player stalls on the market page
// (ui_market.c): The Modern Thread (modern streetwear), Wonder Stable (Grist mounts, wings, halos, crowns) and the
// Seasonal Stall (only the section whose date window holds today, by the DS clock). Each shows 4 of its pool, a new
// draw every market restock (MARKET_RESTOCK_SECS, the player stalls' clock); a pool of 4 or fewer shows them all.
// Cosmetics and mounts are one of a kind: an offer you own already says so and can't be bought again. Grist is
// never discounted; buying works anywhere (a delivery, not a haggle).
#pragma once
#include <nds.h>

#define GM_STALLS 4      // + Bygone Threads, medieval and retro cosmetics
#define GM_SPOTS  4

typedef struct { u32 key, icon; bool mount; u16 grist; } GmOfferDef;   // key: item / mounts.json key hash; icon: its item
// from / to: month * 100 + day; ink: its banner's colour (GM_INK_*)
enum { GM_INK_BLUE, GM_INK_RED, GM_INK_GREEN, GM_INK_GOLD, GM_INK_ORANGE };
typedef struct { const char *name; u16 from, to; u16 first; u8 count; u8 ink; } GmSeasonDef;
typedef struct { const char *name; u16 first; u8 count; u8 seasonFirst, seasonCount; } GmStallDef;

typedef struct {
    u16 item;           // what's shown: the cosmetic, or a mount's deed (its icon and name); ITEM_EMPTY = an empty mat
    s8 mount;           // gMounts index, -1 = a cosmetic
    u16 grist;
} GmOffer;

void GM_Offers(int stall, GmOffer out[GM_SPOTS]);
const char *GM_StallName(int stall);
const GmSeasonDef *GM_Season(int stall); // the seasonal stall's season now (its banner), NULL for the others
bool GM_Owned(const GmOffer *o);
bool GM_Buy(const GmOffer *o);          // pays, hands it over (a mount: owned and ridden); false = owned / Grist / bag
