// Followers.
// A quest's "follower" (quests.json: a mobs.json key
// with ai "companion", e.g. emberfoot_companion) walks with the hero while that quest is active: it walks after you,
// waits at a ledge, and pops to your side (a puff of dust) when you change floors or get far ahead; it comes along
// through portals and doors. It shares the Hunter pet's sprite (the pet stays home while someone follows you).
#pragma once
#include <nds.h>
#include "gen/assets.h"

void Follower_Update(void);         // once a frame (main.c)
void Follower_Draw(void);
void Follower_OnMapChange(void);    // a new map: it arrives with you
bool Follower_On(void);             // walking with you on this map now
MobId Follower_Species(void);       // its species while on (MOB_NONE: none)
// Scenes: Force puts a companion at your side regardless of quests (MOB_NONE: back to the quest's);
// Leave sends the one with you walking away until it's out of sight, then gone in a puff.
void Follower_Force(MobId sp);
void Follower_Arrive(MobId sp);     // as Force, but it walks up from a little way off (the briefings)
void Follower_Leave(void);
int  Follower_Gesture(int g);       // its gesture g (0 / 1), once: -> frames until the pose (0: it has none)
