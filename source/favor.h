// God's Favor: "a section 7x3 ... in the skills menu for each god's favor that grants bonuses
// relevant to their domain / vibe ... granted for completing side quests / earning favor on the gods behalf and leads
// to skill unlocks. Moander's can be in here, gods should only be revealed after the initial pantheon quest and
// skills should remain hidden until more favor points are applied".
// Favor is earned per god (quests.json "favor", or a choice's) and spent on that god's blessings in order (tier
// costs: content/gods.json). Shown on the Skills page's Gods view (ui_skills.c) once the Pantheon's night shift is
// done (GOD_REVEAL_FLAG); a secret god (Moander) only once any of his favor is earned; a tier stays hidden until the
// one above it is learned.
#pragma once
#include <nds.h>
#include "player.h"
#include "gen/assets.h"

#define GOD_SAVE_MAX 8
typedef struct { u32 hash; u8 earned, tier, _p[2]; } GodSave;   // saved by god key hash

void Favor_Reset(void);
void Favor_Add(u8 god, u8 n);               // earned (a toast says so)
u8   Favor_Earned(u8 god);
u8   Favor_Free(u8 god);                    // earned minus what the learned tiers cost
u8   Favor_Tier(u8 god);                    // blessings learned (0..GOD_TIERS)
bool Favor_Revealed(void);                  // the gods are on the Skills page at all
bool Favor_GodShown(u8 god);                // its column (a secret god: once its favor is earned)
bool Favor_TierShown(u8 god, u8 t);         // learned, or the next one
const char *Favor_Why(u8 god, u8 t, char *buf, int n);   // why tier t can't be learned now, NULL = it can
void Favor_Settle(void);                     // after a load: blessings the hero no longer meets are given back
bool Favor_Learn(u8 god);                   // the next tier, if the favor is there
void Favor_AddMods(StatBlock *s);           // learned blessings (Player_RecalcStats)
u16  Favor_DrainPerMille(void);             // blessings with a price in blood (skill.c regen)
void Favor_Capture(GodSave out[GOD_SAVE_MAX]);
void Favor_Apply(const GodSave in[GOD_SAVE_MAX]);
