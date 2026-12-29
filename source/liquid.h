// Odette the Appraiser, in Bouffon's Tent
// (then "add a 'Trade in for ticket(s)' box that can be used for a random cash shop item").
// content/liquidator.json (tools/liquidator_2026_12_22.py: the prices, the draw and why) -> gLiquidOffers, gTicketPool,
// gTicketWeights, LIQ_TICKET, LIQ_DRAW_COST (tools/pack_tables.py). The page is ui_liquid.c (npc.c NPC_OPENS_LIQUIDATE):
// the bag's Cash tab (never the Wardrobe), a piece's Grist or Wish Ticket offer, and the draw. No saved state of its own:
// Grist is the account's, Wish Tickets are a bag item.
#pragma once
#include <nds.h>

typedef struct { u16 item; u8 grist, event, tickets; } LiquidDef;   // event: a festival / launch-event piece (pays more)

const LiquidDef *Liquid_Offer(u16 item);    // NULL = Odette won't buy it
u16 Liquid_Draw(void);                      // one piece from the pool by the rarity weights (nothing is spent here)
