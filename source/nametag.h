// Name plates under NPCs and monsters.
// The hero's own tag stays in portal.c; these use the same look: small-font text on a
// dark plate (a 64x32 16-colour sprite in the effects palette, SPRITE_PAL_FX).
//  - NPCs whose NpcData.tag is set (pack_assets: people who talk, not objects like the mailbox or the claw machine):
//    their name in yellow, under their feet. Fields: up to 4 (OAM 17..20); towns: up to 10 (17..22, then the HP bar
//    sprites 30..33: towns have no monsters).
//  - Monsters: the two most recently hit (OAM 21..22, fields only), name over "Lv N", the level coloured against the
//    hero's (red: 5+ above, orange: 2-4 above, white: about even, green: 5+ below); gone with its HP bar.
#pragma once
#include <nds.h>

void NameTag_MapLoaded(void);           // after Npc_LoadMap: render the plates of the NPCs on this map
void NameTag_NpcRefresh(void);          // the NPC set changed (a story flag): render again
void NameTag_OnMobHit(int mob);         // gMobs index (MobBar_OnHit)
void NameTag_Draw(void);                // every frame, after the NPCs and monsters are placed
// a monster's plate shown now: its world box (portal.c labels step aside, beta B14); false = none
bool NameTag_NpcPlate(int i, s32 *l, s32 *t, s32 *r, s32 *b);     // NPC i's (npc.c Npc_ShownPlace)
bool NameTag_MobPlate(int mob, s32 *l, s32 *t, s32 *r, s32 *b);
