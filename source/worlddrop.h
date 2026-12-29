// Loot you can see (MapleStory / MapleStory DS drops): on a kill, meso and items pop out
// of the monster in an arc, bounce once (0.7 restitution, as in MS DS's ItemHelper), rest a moment
// bobbing, then fly to the hero. Purely visual: the rewards are already credited when the monster dies
// (auto-pickup), so offline progress, pity and the bag are unchanged. Meso shows MapleStory's 4 looks by
// amount (bronze coin, gold coin, bundle, bag), spinning. Field maps only (OAM 112-117: town quest marks).
#pragma once
#include <nds.h>

void WorldDrop_Init(void);
void WorldDrop_Clear(void);                      // map change
void WorldDrop_Begin(s32 x, s32 groundY);        // a kill at (x, feet y): the next drops fan out from here
void WorldDrop_Meso(u32 amount);
void WorldDrop_Item(u16 item);
void WorldDrop_ItemBoost(u16 item, u8 boost);    // gear rolls its bonus lines with this boost (enhance.h Enh_DropRoll)
void WorldDrop_Update(void);
void WorldDrop_Draw(void);
