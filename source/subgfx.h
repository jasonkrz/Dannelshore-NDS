// Bottom-screen sprites for UI pages (bag, equipment).
// Memory discipline: pages call SubGfx_Acquire() on open and SubGfx_Release()
// on close, so sub sprite VRAM (bank D) is only held while a page that needs it
// is visible. The art is read piece by piece from uncompressed ui/*.raw files as
// it is shown (no whole-file unpack: Acquire is cheap and holds ~no heap).
//
// All sprites are 8bpp using sub extended palettes (bank I):
//   ext palette 0 : UI sprites, one 16-colour bank each (UiSprite order)
//   ext palette 1-2: icon cells 0..31, bank = cell % 16
//   ext palette 3 : player preview (same banks as the main-screen player)
//   ext palette 4 : bestiary specimen      ext palette 5: header quick slots
#pragma once
#include <nds.h>
#include "data_types.h"
#include "gen/assets.h"

#define ICON_CELLS 32
#define BIG_CELLS  24       // cells that can hold a big (~1.3x, 32x32) icon: the bag grid

enum {                      // sub OAM ids (lower = drawn on top)
    SOAM_DRAG = 0,          // dragged / flying icon (affine 0 for shrink)
    SOAM_COIN_FIRST = 1,    // 8 coins
    SOAM_POOF_FIRST = 9,    // 4 poofs
    SOAM_UI_FIRST = 13,     // one per UiSprite
    SOAM_PREVIEW = 20,      // player preview (affine 1, double size)
    SOAM_SPECIMEN = 21,     // bestiary mob (64x64)
    SOAM_CURSOR = 22,       // the MapleStory glove where the stylus is (SubGfx_TapCursor)
    SOAM_CELL_FIRST = 24,   // icon cells
    SOAM_GAUGE_FIRST = 56,  // minigame gauges (bar kit), 56..87: a minigame page has no bag wells
    SOAM_GAUGE_LAST = 87,
    SOAM_WELL_FIRST = 64,   // bag slot wells (radial gradients) under the big icons, 64..87
    SOAM_QUICK_FIRST = 124, // header item icons (auto-hunt supply box), always resident
};

void SubGfx_Init(void);     // once: banks D/I + sub OAM
void SubGfx_TapCursor(u16 held);   // every frame after scanKeys: the glove cursor on the touch screen
void SubGfx_Acquire(void);  // page open: UI sprites + icon file
void SubGfx_Release(void);  // page close: free VRAM + RAM, hide everything
bool SubGfx_Active(void);

// Show item `item` in icon cell `cell` at (x, y); ITEM_NONE hides it.
void SubGfx_SetCell(u8 cell, u16 item, int x, int y, bool dim);
void SubGfx_UseBig(void);                                     // load the big icon set (until Release)
// Bag slot "wells": a dark radial gradient under each big icon that fades into the parchment
// (rim = that colour), tinted by rarity (RARITY_*; 0xFF = empty slot). Ext palette 6, one bank per tint.
void SubGfx_WellColours(u16 rim);
// the same with the slot rim's lower-left quarter in the well (under the item): UiSlot_Rim draws the rest
void SubGfx_WellColoursRing(u16 rim, bool ring);
void SubGfx_SetWell(u8 cell, int x, int y, u8 rarity);   // rarity WELL_HIDE = no well
// a quest reward's square slot,
// QSLOT_PX px, top-left at (x, y): dark, a dithered gradient down it, the rarity's colour dimmed on its 1 px edge.
// Sprites SOAM_WELL_FIRST + i (i < QSLOT_MAX; a page with no bag wells), under the icon cells.
#define QSLOT_PX  22
#define QSLOT_MAX 16
void SubGfx_QuestSlot(u8 i, int x, int y, u8 rarity, bool show);
void SubGfx_QuestSlotsFree(void);
#define WELL_HIDE 0xFE
// A big icon whose 24 px box starts at (x, y); prio 2 = under the text layer. hide = lifted while dragged.
void SubGfx_SetCellBig(u8 cell, u16 item, int x, int y, bool hide);
// (the shop) the same at sprite priority prio (1 = over the text layer's fills: icons on cream tags);
// dim = its colours turned slate, the shading kept (sold out, no sale value).
void SubGfx_SetCellBigEx(u8 cell, u16 item, int x, int y, u8 prio, bool dim);
// The drag sprite (affine 0) centred on (cx, cy): scale (256 = 1x; may grow) and rotation in degrees.
void SubGfx_DragEx(u8 cell, int cx, int cy, int scale256, int deg, bool show);
void SubGfx_DragExPrio(u8 cell, int cx, int cy, int scale256, int deg, u8 prio, bool show);   // prio 1: under the prio 0 sprites
void SubGfx_SetCellGhost(u8 cell, u16 icon, int x, int y);   // slate silhouette of icons.bin[icon] (empty-slot hint)
// (the Hero page's pockets) the big icon made to fit px x px (averaged down, its own 15 colours), its middle at
// (cx, cy); prio 2, under the text layer. Icons that fit already are drawn as they are.
void SubGfx_SetCellFit(u8 cell, u16 item, int cx, int cy, int px);
void SubGfx_PortraitDrop(void);                 // a tab without the hero: its layer cache (64 KB) goes, the picture stays
void SubGfx_SetCellArt(u8 cell, const u8 *art, int x, int y);     // a big cell showing a picture of its own: 16 colours, 32 x 32 at 4bpp; prio 2
// (bug reports) a small colour picture (w x h, RGB15) shown at outW x outH <= 64 x 64, k 0..1, prio 2; NULL px hides
// it. Ext palette 4, 120 colours each; the preview's and the specimen's sprites. Freed by Release.
bool SubGfx_Photo(int k, const u16 *px, int w, int h, int x, int y, int outW, int outH);
void SubGfx_HideCell(u8 cell);
// (ui_drag.c) the drag sprite with a big icon of its own, so the grid's cells can change under it: centred
// on (cx, cy), scale <= 256. Needs SubGfx_UseBig; takes cell DRAG_CELL's palette bank (that small cell stays hidden).
#define DRAG_CELL 30
void SubGfx_DragItem(u16 item, int cx, int cy, int scale256, bool show);
// The drag sprite shows the same pixels as cell `cell`.
void SubGfx_Drag(u8 cell, int x, int y, int scale256, bool show);
void SubGfx_Ui(u8 uiSprite, int x, int y, bool show);
void SubGfx_UiAt(u8 oamId, u8 uiSprite, int x, int y, bool show);   // coins/poofs
// prio 2 = behind the text canvas (props that text/marks draw on), 0 = in front
void SubGfx_UiEx(u8 oamId, u8 uiSprite, int x, int y, u8 prio, bool hflip, bool show);
void SubGfx_UiSpin(u8 oamId, u8 uiSprite, int cx, int cy, u8 matrix, int deg, int scale256, u8 prio, bool show);
// other pixels in that sprite's place until Release: a 4bpp picture (rows, w even) at (ox, oy) in its box
void SubGfx_UiFrom(u8 uiSprite, const u16 *pal, const u8 *px, int w, int h, int ox, int oy);
int SubGfx_UiFrames(u8 uiSprite);                 // frames of an animated UI sprite (1 = still)
void SubGfx_UiFrame(u8 uiSprite, int frame);      // show that frame (every OAM entry using the sprite)
void SubGfx_UiFade(u8 uiSprite, int from, u16 toward, int pct);   // faded copy of colours from..15 (pct % to `toward`)
void SubGfx_UiFaded(u8 oamId, u8 uiSprite, int x, int y, u8 prio, bool show);   // draw it with them
void SubGfx_UiColor(u8 uiSprite, int index, u16 color);   // set palette colour 1..15 of the sprite's bank
// every colour of the sprite's bank toward `color` by pct %, keeping each one's lightness (a powder heap
// in its herb's colour); pct 0 = its own colours back. Shared banks change with it.
void SubGfx_UiTint(u8 uiSprite, u16 color, int pct);
void SubGfx_UiUnloadProps(void);                  // free the minigame props' VRAM (they load when first drawn)
// Player preview at (x, y), 2x size, using the main player's merged frame.
void SubGfx_Preview(int x, int y, bool show);
// Full-scale hero portrait (64x96 at x, y; two sprites). rebuild = re-merge the worn layers first.
void SubGfx_Portrait(int x, int y, bool rebuild, bool show);
void SubGfx_PortraitIdle(int x, int y, int t);        // once a frame: he breathes; a monster form stands with its own frames
// The salon mirror: the hero bareheaded (no cap), head and shoulders, scaled (scale256 / 256), centred on (cx, cy).
void SubGfx_MirrorHead(int cx, int cy, int scale256, bool rebuild, bool show);
bool SubGfx_HeroFace(const PlayerLook *look, const u16 *equip, const u16 *cosmetic, u8 classId);   // another hero's (their SavePeek)
void SubGfx_HeroFaceAt(int cx, int y, int scale256, bool show);
// Bestiary: a mob's standing frame (64x64 box, feet on the bottom edge) at (x, y).
// silhouette = all dark ink (not met yet). Loads the mob file from NitroFS.
void SubGfx_Specimen(MobId species, int x, int y, bool silhouette, bool show);
// On a dark card (the boss panel): a dark mob gets a light 1 px edge so it reads. Off by default; set it before
// SubGfx_Specimen (the frame is rebuilt when it changes).
bool SubGfx_NpcFace(int npc, int x, int y, bool show);   // a shop keeper's head and shoulders, 32x32 at x, y (the specimen sprite); false = not drawn
void SubGfx_SpecimenOnDark(bool on);
void SubGfx_SpecimenFlip(bool on);   // mirrored; callers set it back to false
// Header item icons, k = 0..3: slot 0 = the auto-hunt supply box.
// Always resident (1 KB of bank D + ext palette 5), independent of Acquire / Release.
void SubGfx_QuickSlot(u8 k, u16 item, int x, int y);
void SubGfx_HideQuick(void);

// ---- Gauges: the life-skill bar kit (tools/bar_art.py GAME_BARS -> ui/bars.bin).
// A gauge is one bar image (BAR_*: wood / stone frame or glass tube, any length, h or v) drawn as a canvas of
// 8bpp sprites in sub ext palette 10 (its own 256 colours), OAM SOAM_GAUGE_FIRST..LAST, prio 1 (over the text
// layer). Its well is repainted whenever something on it changes (SubGfx_GaugeFlush, once a frame): coloured
// segments in 4-tone ramps (BTONE_*: liquids, zone bands), a needle, gold target marks beside it, and zone
// strips beside a vertical one. Positions along the well are per mille from its start end (left / bottom).
#define GAUGE_SLOTS 5
#define GAUGE_SEGS  6
bool SubGfx_GaugeOpen(u8 slot, u8 art, int x, int y);     // (x, y) = the canvas's top left (SubGfx_GaugeBox)
void SubGfx_GaugeBox(u8 art, int *fx, int *fy, int *wx, int *wy, int *ww, int *wh);   // frame + well offsets in it
void SubGfx_GaugeSeg(u8 slot, u8 i, int lo, int hi, u8 tone);   // segment i: lo..hi per mille (hi <= lo: none)
static inline void SubGfx_GaugeFill(u8 slot, int pm, u8 tone) { SubGfx_GaugeSeg(slot, 0, 0, pm, tone); }
void SubGfx_GaugeNeedle(u8 slot, int pm);                 // -1 = none
void SubGfx_GaugeMarks(u8 slot, int lo, int hi);          // gold brackets above + below (horizontal); lo < 0: none
void SubGfx_GaugeSide(u8 slot, u8 i, int lo, int hi, u8 tone);  // i < 3: a zone strip left of a vertical gauge
void SubGfx_GaugeFlush(void);                             // repaint + upload the gauges that changed
void SubGfx_GaugeClose(u8 slot);
void SubGfx_GaugeCloseAll(void);

// ---- Tree icons: UiIcons as 24x24 sprites (over the painted panels) for the
// Skills / Talents pages, any of 32 slots at once (OAM = the icon cells'; not with a page that uses cells).
#define TREE_ICON_SLOTS 32
#define TREE_ICON_PX    24
enum { TREE_TONE_NORMAL, TREE_TONE_DIM, TREE_TONE_GLOW, TREE_TONE_DARK, TREE_TONE_SIL, TREE_TONE_LOCK,
       TREE_TONE_PALE };                    // PALE: one flat grey-blue (a form not reached, on a dark shelf)
// DARK: a black silhouette (unrevealed); SIL: one flat shade (a pet not yet yours)
// prio 2 = under the text layer (the tree), 0 = over it (the card's own icon)
void SubGfx_TreeIcon(u8 slot, u16 icon, int x, int y, u8 tone, u8 prio, bool show);
void SubGfx_TreeIconPx(u8 slot, u16 icon, int x, int y, u8 tone, u8 prio, u8 px, bool show);   // px 8, 16, 24 or 32 (as drawn)
void SubGfx_TreeIconFlip(bool on);           // the next ones mirrored; callers set it back to false
void SubGfx_TreeIconsFree(void);            // page close: hide them and free their VRAM

// The pet care scene (ui_petcare.c): the pet's frames uploaded once (SubGfx_PetOpen .. PetClose, inside
// Acquire / Release), drawn big with squash, stretch, tilt and flip; emote sprites over it.
enum { EMO_HEART, EMO_NOTE, EMO_ZZZ, EMO_SWEAT, EMO_ANGER, EMO_SPARK, EMO_QUESTION, EMO_COUNT };
#define EMO_SLOTS 16
#define SOAM_EMO_FIRST 88           // = the minigames' extra prop ids (MG_OAM_X_FIRST..), unused on this page
// a pet's own care art: nitrofs pets/c<NN>.bin (companion id; tools/pack_assets.py
// pet_care_files): its catalog frames near full size, and its expressions, drawn as anim PET_ANIM_X(PEXP_*)
// + its own sit, roll, dance, puzzled look and second idle (pack_assets.py PET_EXPR); CHAT is
// its "love" pose where the catalog has one
enum { PEXP_EAT, PEXP_SLEEP, PEXP_ANGRY, PEXP_SAD, PEXP_CHAT, PEXP_PROUD, PEXP_SIT, PEXP_ROLL, PEXP_DANCE, PEXP_WHAT,
       PEXP_FIDGET, PEXP_COUNT };
#define PET_ANIM_X(e) (MOB_ANIM_COUNT + (e))
#define PET_ANIMS (MOB_ANIM_COUNT + PEXP_COUNT)
int SubGfx_PetOpen(MobId species, int companion);   // frames held (0 = no room: no pet drawn); companion < 0: the mob art
void SubGfx_PetClose(void);
int SubGfx_PetFrames(u8 anim);                      // frames of that anim held (ANIM_DIE: its last only; 0: it has none)
void SubGfx_PetArt(int *top, int *left, int *right);    // the art's box in the 64x64 cell (bottom = row 63)
// anim / frame, centred on cx with the cell's bottom row on footY; 256 = 1x (up to 2x), deg, flip = face right
void SubGfx_Pet(u8 anim, int frame, int cx, int footY, int sx256, int sy256, int deg, bool flip, bool show);
// the pet battle's two fighters (ui_petbattle.c): side 0 yours, 1 the foe's; anims ANIM_STAND /
// MOVE / HIT / DIE / JUMP; flip = face right; tint adds that much white (0 = its own colours)
void SubGfx_DmgNum(u8 k, int cx, int y, s32 value, u8 style, bool show);   // the world's damage digits, side k
void SubGfx_DmgNumMove(u8 k, int cx, int y, int len);                    // ... as it rises
void SubGfx_SegBar(u8 side, int x, int y, int hp, int max, bool show);  // segmented red HP bar (gen/segbar.h art) at x, y
int SubGfx_SegBarW(void);                                                  // its width
int SubGfx_DuelOpen(int side, int companion);       // frames held (0 = none)
int SubGfx_DuelOpenMob(int side, MobId species);    // a monster instead of a pet: up to 4 frames of it standing
void SubGfx_DuelShade(int side, u16 color);         // ... as a silhouette (after opening it)
int SubGfx_DuelTop(int side);                       // the art's first row in its 64x64 box (0..63)
void SubGfx_DuelClose(void);
void SubGfx_Duel(int side, u8 anim, int frame, int cx, int footY, int scale256, bool flip, bool show);
void SubGfx_DuelTint(int side, int companion, int add);
void SubGfx_Emote(u8 slot, u8 kind, int cx, int cy, bool show);
void SubGfx_EmoteFx(u8 slot, u8 kind, int cx, int cy, int scale256, int deg, bool show);   // 256 = 1x (to 2x)
void SubGfx_Piece2x(u8 cell0, u16 item, int cx, int cy, int light, bool show);   // 64x64, four big cells
void SubGfx_Fx2x(u8 cell0, u8 fx, int cx, int cy, int light, bool show);        // the same for an effect's first picture
void SubGfx_Construct2x(u8 cell0, u8 id, int cx, int cy, int light, bool show);   // a construct's picture, the same way

// a creature or a person standing or moving on a painted stage, up to twice its size, behind the text layer
// (the Mount Store, the Memory Keeper). Between SubGfx_Acquire and SubGfx_StageEnd; it takes the first four cells.
void SubGfx_HeroMini(int cx, int foot, int panim, int step, bool right);    // the hero half as large, in what they wear; panim < 0: none
bool SubGfx_StageStill(const char *file, int x, int y);      // a picture of 112 x 56 in the stage's place (a film's); StageHide
bool SubGfx_StageSet(const char *file, int maxW, int maxH);     // its frames; as large as fits in maxW x maxH (128 x 126 at most)
void SubGfx_StageDraw(int anim, int step, int cx, int foot);    // ANIM_*, a step of it; its middle and its feet on the screen
void SubGfx_StageClip(int x);                                   // it stands still behind something whose left edge is x
int SubGfx_StageSteps(int anim);                                // how many steps it has of that anim, 0 = none (or no memory for them)
int SubGfx_StagePace(void);           // the step its blow lands on, where its art names one; else 0
void SubGfx_StageTop(int y);                                    // nothing of it above this row
int SubGfx_StageHigh(void);                                     // how high it stands, 0 = nothing on it
void SubGfx_StageHide(void);
void SubGfx_StageEnd(void);

// the hero as they stand in the world, in one of their own poses (data_types.h PANIM_*) and a step of it, on
// the bottom screen: middle and feet at (cx, foot), behind the text layer. While the merged sheet is loaded (in the world)
void SubGfx_HeroPose(int cx, int foot, int panim, int step, bool left);
// a creature's standing picture alone, shrunk to fit px in a big cell (SubGfx_UseBig), middle at (cx, cy): read
// a piece at a time, so it needs ~14 KB while it loads, not the whole file. False = not drawn
bool SubGfx_MobThumb(u8 cell, const char *file, int cx, int cy, int px);
// (the Wardrobe) the piece in a big cell as its dark outline: not kept yet. The next item there loads anew
void SubGfx_CellShadow(u8 cell, u16 ink);
// the portrait (64 x 96) in these pieces and nothing else (SLOT_COUNT; what the hero wears stays as it is)
void SubGfx_PortraitIn(int x, int y, const u16 *looks);
// the creature on the stage as one dark shape (after SubGfx_StageSet; a boss not beaten yet)
void SubGfx_StageShade(u16 ink, u16 rim);        // the creature on the stage in one colour, a thin line round it, until the next StageSet
// SetCellFit, MobThumb and the stage over what the text canvas has filled (a creature on a paper card)
void SubGfx_Over(bool on);
