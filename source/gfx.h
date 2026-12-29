// Top-screen video layout (main engine), all BGs share tile base 1:
//   BG0 HUD     256x256  map base 2  prio 0  fixed
//   BG1 terrain 512x256  map base 0  prio 2  camera (art maps: tile base 4)
//   BG2 hills   256x256  map base 3  prio 3  camera/2 (wraps); hidden under a backdrop, or with a backdrop and a
//               map foreground: 512x256 at map base 3-4, tile base 4, prio 1, camera (Gfx_SetForeground)
//   BG3 sky     256x256  map base 4  prio 3  camera/4 (wraps); backdrops: 512x256, map base 5, tile base 6
//   VRAM A  -> main BG (128 KB: maps 0-14 KB, tiles from 16 KB)
//   VRAM E+G-> main sprites 0..80 KB, VRAM B -> 128..256 KB (1D mapping, 256-byte granularity; the hole between
//              is taken at boot: gfx.c SpriteVram)
//   Player forms (gFormSpecies: Mob class pig, Druid boar) stay loaded on every map.
//   VRAM F  -> sprite extended palettes (player uses 8bpp ext palette 0; its banks 14-15 = the Mob class
//              form + its gear props, formgear.c)
//   VRAM C  -> sub BG (bottom screen UI)
// OAM ids are fixed per role so draw order never depends on update order.
#pragma once
#include <nds.h>
#include "fixed.h"
#include "data_types.h"
#include "gen/assets.h"

enum {                       // lowest id draws on top (128 OAM entries total)
    OAM_DMG_FIRST = 0,       // damage numbers, one sprite each (dmgnum.c composes the digits)
    OAM_DMG_LAST = 5,
    OAM_COMBO_PIPS = 6,      // 6..10: the Samurai's combo pips over its head (hud.c)
    OAM_DMG2_FIRST = 11,     // 11..16: six more damage numbers (multi-hit on several mobs)
    OAM_DMG2_LAST = 15,      // (16 went to the companion pet)
    OAM_COMPANION = 16,      // the companion pet (companion.c): in front of the world, behind the numbers
    OAM_SPARE_FIRST = 17,    // 17..22: the name plates' (nametag.c, 2026-12)
    OAM_SPARE_LAST = 22,     // (charsel.c uses 17..20 for its own text: no map is drawn there)
    OAM_BIGMOB_FIRST = 17,   // 17..19: a 128x128 monster's other three quarters (mob.c DrawBig)
    OAM_NAMETAG = 23,        // the hero's name tag under the feet (portal.c)
    OAM_MOBBAR_FIRST = 30,   // HP bars over the last 6 monsters hit (mobbar.c), 30..35
    OAM_HUD_KEY_FIRST = 36,  // item icons over the HUD key slots L Y X R (36..39, hud.c)
    OAM_BUFF_FIRST = 44,     // top-screen buff bar icons (44..47)
    OAM_FX_FIRST = 48,       // one-shot skill effects + status icons over mobs
    OAM_FX_LAST = 58,        // 59..60: gathering nodes 3-4 (node.h)
    OAM_CONSTRUCT = 59,      // while node.c draws two spots or fewer: 59 the Mender Drone, 60 a floor zone's effect (skill.c)
    OAM_HUD_KEY_5 = 61,      // the 5th HUD key icon (A; hud.c), taken from the effects range
    OAM_QUEST_FIRST = 62,    // quest markers over NPCs (62..63)
    OAM_PROJ_FIRST = 64,     // projectiles (arrows, kunai, charges)
    OAM_PROJ_LAST = 71,
    OAM_PLAYER = 72,
    OAM_SUMMON_FIRST = 73,   // undead / turrets
    OAM_SUMMON_LAST = 78,
    OAM_MOB_FIRST = 79,
    OAM_MOB_LAST = 96,       // 18 mobs (maps spawn at most 15, + a lured one)
    OAM_PET = 97,            // Hunter's tamed pet (pet.c)
    OAM_ENCH = 98,           // scroll success / failure effect over the head (enchfx.c)
    OAM_DOT_PLAYER = 99,     // minimap dot (monsters are painted into the minimap itself, hud.c)
    OAM_GADGET_FIRST = 100,  // map gadgets (gadget.c): 100..111
    OAM_GADGET_LAST = 107,   // (108..111 are quest marks; no map has gadgets today)
    OAM_MARK_MORE = 108,     // 108..111: quest marks 3-6, anywhere (npc.c)
};
#define DMG_NUMS  (OAM_DMG_LAST - OAM_DMG_FIRST + 1 + OAM_DMG2_LAST - OAM_DMG2_FIRST + 1)   // on screen at once
_Static_assert(OAM_DMG_LAST - OAM_DMG_FIRST == 5, "dmgnum.c OamId: six numbers in the first range");
#define OAM_MOUNT 40       // riding (mount.c): the sprite in front. The RIDER takes it and the creature draws in OAM_PLAYER
#define OAM_DOT_PET 118     // the Hunter's pet on the minimap
#define OAM_NPC_FIRST 120    // up to 4 NPCs on a map
#define OAM_NPC_CUE   124    // talk cue bubble over the nearest NPC
#define OAM_PORTAL_FIRST 125 // map portals 125..127, the 4th uses OAM_PORTAL_4
#define OAM_PORTAL_4  119    // free since the HUD key icons moved to 36..39
#define OAM_PORTAL_SKULL 28  // the skull over a dungeon entrance (portal.c)
#define OAM_PORTAL_LABEL 24  // 24..27: the portals' destination names (from the damage numbers' range: 4 numbers now)
#define PORTAL_MAX    4      // road links per map (tools/pack_assets.py checks it)
// NPCs: 4 anywhere (OAM 120-123). Towns never have monsters, so a town can have 4 more:
// they borrow the last monster sprites (OAM 93-96), and quest marks 3-8 borrow minimap mob dots.
// Palettes come from the pool (Pal_Alloc) like everyone else's.
// Event minigames (eventgame.c): towns hold 10, for NPCs that come only while an event runs (Oakhaven's
// Punch King next to its 9): NPCs 9-10 take OAM 89..90 (towns' folk use 79..86 and the talk bubble 92, folk.c).
#define NPC_MAX       10
#define NPC_MAX_FIELD 4
#define OAM_NPC_EXTRA 93     // town NPCs 5-8: OAM 93..96 (the last monster sprites)
#define OAM_NPC_EXTRA2 89    // town NPCs 9-10: OAM 89..90
#define OAM_MARK_EXTRA 112   // town quest marks 7-12: OAM 112..117
#define OAM_SIGN 117         // a field's signpost (sign.c): towns' last quest mark slot; fields have no
                             // town marks. After the player, monsters and pets: drawn behind them
_Static_assert(OAM_GADGET_LAST < OAM_MARK_EXTRA, "gadget sprites collide with the town quest marks");
#define NPC_MARKS_FIELD 6    // 62..63, 108..111 (2 left the lead, the tracked pin and a hand-in short)
#define NPC_MARKS_TOWN 12

enum { BG_HUD = 0, BG_TERRAIN = 1, BG_HILLS = 2, BG_SKY = 3 };
// Backdrops (level.c) use BG_SKY with its own tile base 6 (96..128 KB, 1024 tiles) and map blocks 5-6.
extern u16 gBackdropW, gBackdropH;  // px of the loaded backdrop (0 = generated sky + hills)
void Gfx_SetBackdrop(bool on);      // backdrop vs. generated sky + hills on BG2/BG3
void Gfx_SetForeground(bool on);    // BG2 = the map's foreground (needs a backdrop) vs. the hills
void Gfx_SetForegroundLayer(bool on, bool behind);   // behind: a street's buildings layer
#define SPRITE_PRIO_WORLD 2  // below the HUD (BG0 prio 0) and the foreground (BG2 prio 1), above terrain (BG1 prio 2)
#define SPRITE_PRIO_OVER 1   // readable world UI (damage numbers, HP bars, status icons): over the foreground too
#define SPRITE_PAL_UI 15     // standard OBJ palette used by minimap dots
#define SPRITE_PAL_DMG 14    // damage-number font
#define SPRITE_PAL_FX 13     // shared skill-effect palette (0..12: the pool, gfx.c)

// monsters no longer own a sprite each: the 18 sprites go to the ones on screen each frame (Mobs_Draw), so a map
// holds more than it can show at once
#define MOB_OAMS (OAM_MOB_LAST - OAM_MOB_FIRST + 1)
#define MAX_MOBS 28

typedef struct { s32 x, y; } Camera;
extern Camera gCamera;

void Gfx_Init(void);
void Gfx_ResetMain(void);           // bank A back after a story film (film.c)
// Loads exactly these mob species (NitroFS -> RAM), freeing any others. Their frames stay in RAM and
// are streamed to VRAM per sprite (Gfx_MobFrame), so art size and frame count don't cost VRAM.
void Gfx_LoadMobSet(const MobId *species, u8 count);
#define MOB_SLOTS 12         // loaded species at once (map species, player forms, pet, mount, folk, bosses)
const MobGfx *Gfx_Mob(MobId species);     // NULL if that species isn't loaded on this map
// where this frame is drawn from its cell's place (MobGfx.shift), px on screen: added to dx, dy
static inline void Gfx_Shift(const MobGfx *g, u8 frame, bool flip, s32 *dx, s32 *dy)
{
    if (!g->shift || frame >= g->hdr.frameCount)
        return;
    *dx += flip ? -g->shift[frame * 2] : g->shift[frame * 2];
    *dy += g->shift[frame * 2 + 1];
}
// a boss body too big to keep beside its next one (mobs.json phase_becomes): 0 = both fit. The first one's block
// is made as big as the next needs, and mob.c Become loads it there. Two bodies were 135 KB: the fight's effects had no room
u32 Gfx_BigNext(MobId species);
bool Gfx_AddMob(MobId species);           // load one more species now; false if no slot or palette is left
void Gfx_DropVariants(MobId species, bool shiny, bool rot);   // its recolours' palettes go back (nobody wears them)
void Gfx_DropLooks(void);                 // the townsfolk's look palettes
void Gfx_DropCell(int oamId);             // a sprite's streamed cell: its VRAM free now
void Gfx_LogMobs(void);
void Gfx_DropMob(MobId species);          // unload it now (a mount you got off: its slot for the next one)
u8 Gfx_MobPal(MobId species);             // its pooled OBJ palette
// Shiny palette for a loaded species (hue-rotated copy in a pooled palette), 0xFF if none free.
u8 Gfx_ShinyPal(MobId species);
u8 Gfx_RotPal(MobId species);       // its Spellrotted palette (plague zones); 0xFF = none to spare
// Townsfolk looks: a palette with another skin tone and hair / clothes colours (look 1..4; 0 = its own).
// Falls back to the species palette when the pool is short.
u8 Gfx_LookPal(MobId species, u8 look);
// The VRAM a sprite at OAM entry oamId should point at to show this frame (uploaded at the next vblank).
u16 *Gfx_MobFrame(int oamId, MobId species, u8 frame);
// Same, for a sprite drawn hidden this frame when !shown (off screen, blinking): it keeps its VRAM cell and what that
// holds, no upload is queued (Gfx_StreamIf).
u16 *Gfx_MobFrameIf(int oamId, MobId species, u8 frame, bool shown);

// OBJ palette pool (16-colour sprites): palettes 0 .. PAL_POOL_COUNT-1, the rest are fixed below.
#define PAL_POOL_COUNT 13
u8 Pal_Alloc(void);                    // 0xFF = none left
void Pal_Free(u8 pal);
u8 Pal_FreeCount(void);
void Pal_Write(u8 pal, const u16 *pal16);

// Streaming: point OAM entry oamId at `src` (4bpp frame of `size` in RAM, cache-flushed).
u16 *Gfx_Stream(int oamId, const u8 *src, SpriteSize size);
u16 *Gfx_StreamIf(int oamId, const u8 *src, SpriteSize size, bool shown);   // hidden: no upload (gfx.c)
// (memory) MOB2 monster sheets stay tile-sparse in RAM; a chunk (a frame, or a 64x64 quarter) is expanded
// straight into its VRAM cell at vblank. Gfx_MobChunk never returns NULL (an all-clear chunk is a shared empty block).
const u8 *Gfx_MobChunk(const MobGfx *g, u8 frame, u8 chunk);           // NULL for a MOB1 sheet
u16 *Gfx_MobStream(int oamId, const MobGfx *g, u8 frame, u8 chunk, SpriteSize size, bool shown);   // either format
bool Gfx_MobDense(const MobGfx *g, u8 frame, u32 *dst);   // the whole frame expanded (frameBytes, 4-aligned)
void Gfx_Unsparse(const u8 *blk, u32 *dst, u32 tiles);   // expand one chunk (dst: RAM or VRAM; 32-bit writes only)
u16 *Gfx_StreamSparse(int oamId, const u8 *blk, SpriteSize size, bool shown);   // hidden: no upload
bool Gfx_StreamHas(int oamId, const u8 *name, SpriteSize size);      // for art unpacked frame by frame (construct.c)
void Gfx_StreamName(int oamId, const u8 *src, const u8 *name);
u16 *Gfx_StreamCell(int oamId, SpriteSize size);
extern u32 gStreamFrame;
void Gfx_StreamForget(void);           // after freeing art buffers
void Gfx_StreamVblank(void);           // right after oamUpdate()
u32 Gfx_StreamCells(u32 *vramBytes);   // debug: cells allocated and their VRAM
void Gfx_LineBudget(void);             // once a frame, after everything is drawn: no scanline past its sprite budget
bool Gfx_LineTight(void);              // near it: monsters draw without squash (mob.c)
void Gfx_LogSprites(const char *when); // the diary's sprite line (log.txt)
extern u32 gStreamBytes;               // debug: bytes uploaded at the last vblank
SpriteSize Gfx_SizeFor(u8 w, u8 h);
void Gfx_WriteSpriteExtPalette(u8 palSlot, const u16 *pal, u16 count, u16 offset);

void Camera_Follow(s32 targetX, s32 targetY, bool hero, bool grounded);   // hero: steady over bumps and jumps (gfx.c)
void Camera_Apply(void);
extern int gBg[4];          // libnds bg ids indexed by BG_*

// Hide a main-screen sprite. Safe on affine (squash & stretch) sprites, which libnds refuses to hide.
static inline void Gfx_Hide(int id)
{
    if (oamMain.oamMemory[id].isRotateScale)
        oamSetAffineIndex(&oamMain, id, -1, false);
    oamSetHidden(&oamMain, id, true);
}

// Screen-space position helper: returns false if fully off-screen.
bool Gfx_ToScreen(s32 worldX, s32 worldY, s32 w, s32 h, s32 *sx, s32 *sy);
