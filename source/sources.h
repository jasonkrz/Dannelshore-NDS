// Where an item comes from.
// One list of
// every way to get an item, from the runtime tables: monster drop lists, shops, the Free Market's Grist stalls, mount
// stores, crafting recipes (and the book that teaches one), quest rewards, dungeon chests, a zone's featured gear and
// extra drops, chests on the maps, gathering pools, prize machines, the random gear rolls.
#pragma once
#include <nds.h>

enum SourceKind {
    SRC_MOB,        // ref: MobId
    SRC_SHOP,       // ref: gShops index
    SRC_GRIST,      // ref: gGmOffers index
    SRC_MOUNT,      // ref: gMounts index (sold at a town's Mount Store)
    SRC_CRAFT,      // ref: gRecipes index
    SRC_BOOK,       // ref: the recipe book's item (a2: the recipe)
    SRC_QUEST,      // ref: gQuests index
    SRC_DUNGEON,    // ref: gDungeons index
    SRC_ZONE,       // ref: level index (its featured gear / extra drops)
    SRC_CHEST,      // ref: level index (a chest on the map)
    SRC_GATHER,     // ref: gGather index
    SRC_PRIZE,      // ref: gPrizeSrc index
    SRC_ROLL,       // the random gear rolls (ref: the item)
    SRC_TRAP,       // ref: gTraps index (its loot or trophy)
    SRC_CROP,       // ref: gCrops index (a2: the seed), grown on a farm plot
    SRC_HERBSEED,   // ref: gCrops index: the seed turns up while picking herbs
    SRC_FEAT,       // ref: gAchs index (the item its claim gives)
};

typedef struct { u8 kind; u16 ref, a2; } Source;

int Sources_Of(u16 item, Source *out, int max);   // fills out (monsters first), returns the count
int Source_Level(const Source *s);                // the ground to open on the world map, -1 none
// the three columns a source row shows: what (left), where (middle), a note (right); "" when unused
void Source_Text(const Source *s, char *what, int whatN, char *where, int whereN, char *note, int noteN);
u8 Source_Ink(const Source *s, u16 item);         // TC_* for the "what" column (green: found / done, muted: unknown)
u16 Source_Follow(const Source *s);              // an item whose own sources a tap opens (recipe book, seed), ITEM_NONE
