// What an Etc item is still good for, and what it sells for.
// Needed: a recipe, a bait, a seed, a kit, a Croft build, a boss's summons, an event, a machine or the
// workshop takes it, or a quest that isn't done yet wants it (its goal or a choice's price).
#pragma once
#include <nds.h>

bool Junk_Needed(u16 item);     // something can still take it
// "Sell junk" takes it: an Etc item nothing needs, common to
// rare, with a price of its own (so never a quest's keepsake or a deed), and not a life item (the reagent bag's).
bool Junk_Is(u16 item);
// What a merchant pays for one: its price; a leftover with none (a done quest's torches, a dead quest's letter) is
// worth what a trophy of its level is (10 or more) once nothing needs it. 0 = can't be sold (a quest may want it; an epic keepsake).
u32 Junk_Price(u16 item);
