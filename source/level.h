#pragma once
#include "data_types.h"
#include "fixed.h"

#define TILE_SHIFT 3
#define TILE_SIZE  8

// The currently loaded map. Everything points into one decompressed
// NitroFS buffer that lives until the next Level_Load.
typedef struct {
    const LevelInfo *info;
    u8 *buf;
    const MapFileHeader *hdr;
    const u8 *coll;          // w*h TileColl
    const u16 *map;          // w*h terrain map entries
    const u16 *fg;           // w*h foreground entries on BG2 (NULL: none, or no backdrop to free BG2)
    const MobSpawn *spawns;
    u16 w, h;                // tiles
    s32 pixelW, pixelH;
} Level;

extern Level gLevel;

// Loads map file, its terrain into BG_TERRAIN, and ONLY the mob species that
// spawn on it into sprite VRAM (previous map's species are freed).
void Level_Load(u32 levelId);
void Level_Drop(void);               // the map's buffer back to the heap: a Level_Load must follow (film.c)
void Level_ForgetBackdrop(void);     // VRAM was wiped (a story film): the next load sends it again
bool Level_LoadView(u32 levelId);     // the map without its monsters' sheets (character select)
void Level_ShowScene(const char *file);   // a BKD2 picture behind the sprites, the terrain hidden (character select)
void Level_EndScene(void);                // back to the loaded map's own backdrop + terrain

// Collision type (TileColl, flags masked off) at a pixel. Outside the map: walls on the sides and floor,
// open sky above, so bodies can never leave the level.
u8 Level_CollAt(s32 px, s32 py);
// Flag bits (COLL_F_*, the collision byte's high nibble) of a tile; 0 outside the map.
u8 Level_FlagsAt(s32 tx, s32 ty);

// Maps bigger than 64x32 tiles: keep the BG ring filled around the camera (top-left, px).
// Call after the camera moves, before the next vblank; a no-op for maps that fit the BG.
void Level_Stream(s32 camX, s32 camY);

static inline bool Level_IsFloor(u8 c) { return c == COLL_SOLID || c == COLL_ONEWAY; }
void Level_Repaint(void);                   // gLevel.map was changed: the whole window again
