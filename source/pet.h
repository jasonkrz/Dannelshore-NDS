// Hunter taming (docs/LIFE_SKILLS.md, content/pets.json). A Hunter who has snared a
// creature PET_CATCHES times, with Trapping at its trap lv + PET_LV_OVER, can tame it
// on the Trapping page. One tamed creature is the active pet (swap in towns); its perk
// (stats) counts all the time.
//
// Floors: you SEND the pet out onto the floor you stand on (Start,
// or the Trapping page). It patrols only that floor and attacks monsters that walk
// onto it with a % of the Hunter's basic attack; it never leaves it. To guard another
// floor, call it back (Start again) and send it out there. A new map calls it back.
// Never a target. Its species takes one mob slot while out (OAM_PET). Hunters only.
#pragma once
#include <nds.h>
#include "combat.h"

typedef struct {
    u32 mobHash;            // mobs.json key (a trappable creature)
    u8 attackPct;           // % of the Hunter's basic attack per hit
    const char *perk;
    const StatMod *mods;
    u8 modCount;
} PetDef;

const PetDef *Pet_Def(int trap);    // NULL = this creature can't be tamed
bool Pet_Allowed(void);             // Hunters only
bool Pet_Tamed(int trap);
bool Pet_CanTame(int trap);         // Hunter, enough catches + Trapping level, not tamed yet
bool Pet_Tame(int trap);            // tames it and takes it along
int Pet_Active(void);               // trap index of the pet that's out, -1 none
bool Pet_SetActive(int trap);       // -1 = send it home. Taking one along needs a town.
void Pet_AddMods(StatBlock *s);     // perk of the pet that's out

enum { PET_OK, PET_NONE, PET_ALREADY, PET_TOWN, PET_NO_FLOOR };
MobId Pet_Species(void);             // the species out on this map (MOB_NONE: none)
bool Pet_Out(void);                 // out on a floor of this map
bool Pet_Where(s32 *x, s32 *y);     // its feet while out (minimap)
int Pet_SendOut(void);              // onto the floor you stand on (PET_*)
void Pet_CallBack(void);
void Pet_Toggle(void);              // Start: send out here / call back (with a toast)
void Pet_OnMapChange(void);         // a new map: it's back with you
void Pet_Update(void);
void Pet_Draw(void);

// save v19
void Pet_Capture(u32 tamed[16], u32 *active);
void Pet_Apply(const u32 tamed[16], u32 active);
