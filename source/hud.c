#include "lootfeed.h"
#include "expfeed.h"
#include "questfeed.h"
#include "hardtimer.h"
#include "hud.h"
#include "scene.h"
#include "vision.h"
#include "buffbar.h"
#include "bossfight.h"
#include "spellfx.h"
#include "mob.h"
#include "npc.h"
#include "mail.h"
#include "asset.h"
#include "inventory.h"
#include "autohunt.h"
#include "gfx.h"
#include "level.h"
#include "mob.h"
#include "pet.h"
#include "player.h"
#include "quest.h"
#include "portal.h"
#include "skill.h"
#include "borrow.h"
#include "gen/assets.h"
#include "node.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MM_W_PX 64
#define MM_H_PX 32
#define HUD_ENTRY(tile) ((u16)((tile) | (HUD_PAL << 12)))
#define HUD_LV_TILE0 1008   // 3 tiles for a three-digit level (shared BG set, after the loot feed's 900..1007)

// HUD palette indices used by the minimap
enum { MM_AIR = 14, MM_WALL = 3, MM_GROUND = 15, MM_PLATFORM = 4, MM_ROPE = 5, MM_NPC = 10, MM_MARK = 12,
       MM_MOB = 8, MM_SHINY = 6, MM_EDGE = 7 };    // HUD palette bank 3: red, near-white, near-black

static u16 *sDotGfx[4];             // player, mob, shiny mob, pet
static u16 *sPipGfx[3];             // the Samurai's combo pips: lit, lit at 3+ (a finisher's worth), empty
#define PIP_OAM OAM_COMBO_PIPS      // 5 sprites (gfx.h)
static u16 *sEnvGfx;                // new-mail envelope (next to the minimap)
#define OAM_ENVELOPE 41
static const char *const kEnvelope[16] = {
    "................", "................", "................",
    ".oooooooooooooo.", ".owwwwwwwwwwwwo.", ".oswwwwwwwwwwso.", ".owswwwwwwwwswo.",
    ".owwswwwwwwswwo.", ".owwwssrrsswwwo.", ".owwwwwrrwwwwwo.", ".owwwwwwwwwwwwo.",
    ".owwwwwwwwwwwwo.", ".oooooooooooooo.", "................", "................", "................",
};

static void InitEnvelope(void)
{
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 10] = RGB15(20, 22, 27);  // envelope flap shade
    sEnvGfx = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color);
    for (int ty = 0; ty < 2; ty++)
        for (int tx = 0; tx < 2; tx++)
            for (int y = 0; y < 8; y++)
                for (int x2 = 0; x2 < 2; x2++) {               // 4 pixels per u16
                    u16 v = 0;
                    for (int k = 0; k < 4; k++) {
                        char ch = kEnvelope[ty * 8 + y][tx * 8 + x2 * 4 + k];
                        u16 c = ch == 'o' ? 5 : ch == 'w' ? 4 : ch == 's' ? 10 : ch == 'r' ? 2 : 0;
                        v |= c << (k * 4);
                    }
                    sEnvGfx[(ty * 2 + tx) * 16 + y * 2 + x2] = v;
                }
}
// Icons over the key strip L A Y X R (show what each button does): a key bound to a
// consumable (or the Auto potion) shows that item; otherwise its skill's icon (Asset_SkillMini, the buff
// bar's), and A's basic attack shows the equipped weapon. Icon i = strip slot i. OAM 36..39 + 61,
// main OBJ ext palettes 5..8 + 9 (0 player, 1..4 buff bar); colours 0..15 bright, 16..31 dim.
#define KEY_ICONS 5
static const u8 kIconPal[KEY_ICONS] = { 5, 9, 6, 7, 8 };
static const u8 kIconOam[KEY_ICONS] = { OAM_HUD_KEY_FIRST, OAM_HUD_KEY_5, OAM_HUD_KEY_FIRST + 1, OAM_HUD_KEY_FIRST + 2,
                                        OAM_HUD_KEY_FIRST + 3 };
// strip slot -> hot-bar slot (presets): L, then A Y X showing the row in use (R held: the second), and R,
// the second row's key (lit while held). -1 = none.
static int IconHotkey(int i, int row) { return i >= 1 && i <= HOTKEY_KEYS ? row + i - 1 : -1; }
static int IconItemKey(int i, int row)
{
    if (i == 0)
        return HOTITEM_L;
    int k = IconHotkey(i, row);
    return k > 0 ? k : -1;                          // (A's first row: always its skill)
}
#define ICON_SKILL 0x8000           // sKeyItem: item id, or ICON_SKILL | skill id
static u16 *sKeyGfx[KEY_ICONS];
static u16 sKeyItem[KEY_ICONS];     // icon loaded (ITEM_NONE = none)
static struct { bool valid; s16 count, cd; } sKeyShows[KEY_ICONS];    // ... its count and cooldown as painted
static struct { s32 hp, maxHp, mp, maxMp; u32 exp, mexp; u16 level; bool autoOn; bool valid; u8 slotReady; bool alarm; } sShown;

static inline u16 *HudMap(void) { return bgGetMapPtr(gBg[BG_HUD]); }

// Boss bar: across the top of the top screen, right of the minimap, while a boss fight is on.
#define BOSS_BAR_X     12
#define BOSS_BAR_Y     1
#define BOSS_BAR_TILES 19
static s32 sBossShown = -2;                 // last drawn: -1 = cleared, -2 = never drawn
static s32 sCastShown = -2;                 // the cast bar under it: px filled, -1 cleared

// The minimap: sMmBase = terrain + NPCs (painted on map change / NPC mark changes), sMmWork = that plus
// the monster dots, re-composed and uploaded every few frames in vblank (no OAM for monsters: those 18
// sprites went to gadgets).
static u8 sMmBase[MM_W_PX * MM_H_PX / 2] ALIGN(4);
static u8 sMmWork[MM_W_PX * MM_H_PX / 2] ALIGN(4);
static bool sMmDirty;

static inline void MmPlot(u8 *buf, int x, int y, u8 col)
{
    if (x < 0 || x >= MM_W_PX || y < 0 || y >= MM_H_PX)
        return;
    int tile = (y / 8) * 8 + (x / 8);
    int byte = tile * 32 + (y % 8) * 4 + (x % 8) / 2;
    buf[byte] = (x & 1) ? (buf[byte] & 0x0F) | (col << 4) : (buf[byte] & 0xF0) | col;
}

// (Pianus sat under the minimap, "fade the minimap") while a boss stands under
// the minimap's corner, the minimap fades (every other pixel lets the world through) and its frame goes (the DS can't
// alpha-blend part of the HUD layer without the semi-transparent sprites losing theirs).
#define MM_FRAME_W_PX 80                // the frame: HUD map cols 0..9, rows 0..5 (gen_art.py hud_map)
#define MM_FRAME_H_PX 48
static bool sMmFaded;
static u16 sMmFrameSave[6 * 10];

static bool BossUnderMinimap(void)
{
    for (u32 i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        if (!m->boss || m->state >= MS_DIE)
            continue;
        s32 x = FX_INT(m->body.x) - gCamera.x, y = FX_INT(m->body.y) - gCamera.y;
        s32 hw = m->body.halfW + 16, top = y - m->body.h - 16;   // the art reaches past the collision box
        if (x - hw < MM_FRAME_W_PX && x + hw > 0 && top < MM_FRAME_H_PX && y > 0)
            return true;
    }
    return false;
}

static void SetMinimapFade(bool fade)
{
    if (fade == sMmFaded)
        return;
    sMmFaded = fade;
    u16 *map = HudMap();
    for (int y = 0; y < 6; y++)                     // the frame tiles (not the 8x4 picture): blank while faded
        for (int x = 0; x < 10; x++) {
            if (y >= 1 && y <= 4 && x >= 1 && x <= 8)
                continue;
            if (fade) {
                sMmFrameSave[y * 10 + x] = map[y * 32 + x];
                map[y * 32 + x] = 0;
            } else {
                map[y * 32 + x] = sMmFrameSave[y * 10 + x];
            }
        }
    sMmDirty = true;
}

static void ComposeMinimap(void)
{
    memcpy(sMmWork, sMmBase, sizeof sMmWork);
    const Level *d = &gLevel;
    for (u32 i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        if (m->state >= MS_DIE || Mob_Gone(m))
            continue;
        int cx = FX_INT(m->body.x) * MM_W_PX / d->pixelW, cy = (FX_INT(m->body.y) - 2) * MM_H_PX / d->pixelH;
        if (m->world || m->festBoss || SpellFx_Of(m->species) >= 0)                // a world boss: a red horned skull, drawn after the rest
            continue;
        u8 col = m->shiny || m->boss ? MM_SHINY : MM_MOB;   // a boss (a field boss on a big map) shows gold too
        for (int dy = -1; dy <= 1; dy++)            // 3x3 plus with dark corners (readable on any terrain)
            for (int dx = -1; dx <= 1; dx++)
                MmPlot(sMmWork, cx + dx, cy + dy, (dx && dy) ? MM_EDGE : col);
    }
    for (u32 i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        int who = SpellFx_Of(m->species);
        if (!(m->world || m->festBoss || who >= 0) || m->state >= MS_DIE || Mob_Gone(m))
            continue;
        // the council of Ankh have it too, each their own: the golem gold, Fergus's champion red, the druid
        // green, the winter wizard blue, the Archdruid white
        static const u8 kInk[] = { MM_MARK, MM_MOB, MM_GROUND, MM_NPC, MM_SHINY };
        u8 ink = who >= 0 ? kInk[who] : MM_MOB;
        static const char *const kSkull[6] = { "r.....r", ".rrrrr.", "reereer", "rrrrrrr", ".rerer.", "..rrr.." };
        int cx = FX_INT(m->body.x) * MM_W_PX / d->pixelW, cy = (FX_INT(m->body.y) - 2) * MM_H_PX / d->pixelH;
        for (int y = 0; y < 6; y++)
            for (int x = 0; x < 7; x++) {
                char c = kSkull[y][x];
                if (c != '.')
                    MmPlot(sMmWork, cx - 3 + x, cy - 5 + y, c == 'r' ? ink : MM_EDGE);
            }
    }
    s32 vx, vy;
    if (Node_SingSpot(&vx, &vy)) {                  // (fork CD) the Deepsinger Pick's vein: a gold diamond
        static const char *const kGem[5] = { "..e..", ".eme.", "emmme", ".eme.", "..e.." };
        int cx = vx * MM_W_PX / d->pixelW, cy = (vy - 4) * MM_H_PX / d->pixelH;
        for (int y = 0; y < 5; y++)
            for (int x = 0; x < 5; x++)
                if (kGem[y][x] != '.')
                    MmPlot(sMmWork, cx - 2 + x, cy - 2 + y, kGem[y][x] == 'm' ? MM_MARK : MM_EDGE);
    }
    if (sMmFaded)                                   // faded: every other pixel is see-through (colour 0)
        for (int y = 0; y < MM_H_PX; y++)
            for (int x = (y & 1); x < MM_W_PX; x += 2)
                MmPlot(sMmWork, x, y, 0);
    const u16 *src = (const u16 *)sMmWork;
    u16 *dst = (u16 *)((u8 *)bgGetGfxPtr(gBg[BG_HUD]) + HUD_TILE_MINIMAP * 32);
    for (u32 i = 0; i < sizeof sMmWork / 2; i++)    // VRAM: 16-bit writes
        dst[i] = src[i];
}

// the tracked quest's pin on the minimap: a white plate with a blue "!" ("?" to hand in), tail at (cx, by):
// a plain quest's mark is a bare gold glyph. The Lead's portal: a green "v".
static void MmPin(u8 *buf, int cx, int by, bool turnin)
{
    static const char *const kPin[2][8] = { { "eeeee", "ewbwe", "ewbwe", "ewbwe", "ewwwe", "ewbwe", "eewee", "..w.." },
                                            { "eeeee", "ebbwe", "ewwbe", "ewbwe", "ewwwe", "ewbwe", "eewee", "..w.." } };
    if (by < 7)
        by = 7;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 5; x++) {
            char c = kPin[turnin][y][x];
            if (c != '.')
                MmPlot(buf, cx - 2 + x, by - 7 + y, c == 'e' ? MM_EDGE : c == 'w' ? MM_SHINY : MM_NPC);
        }
}

static void MmArrow(u8 *buf, int cx, int by)
{
    static const char *const kV[5] = { "ee.ee", "egege", "eggge", ".ege.", "..e.." };
    if (by < 4)
        by = 4;
    for (int y = 0; y < 5; y++)
        for (int x = 0; x < 5; x++)
            if (kV[y][x] != '.')
                MmPlot(buf, cx - 2 + x, by - 4 + y, kV[y][x] == 'e' ? MM_EDGE : MM_GROUND);
}

static void RenderMinimap(void)
{
    // One minimap pixel per level tile (scaled if the level isn't 64x32).
    // Built in RAM as 4bpp tiles, then copied with 16-bit writes (VRAM has
    // no byte writes).
    u8 *buf = sMmBase;
    const Level *d = &gLevel;
    // the zone's picture:
    // pack_assets.py minimap_pic, nitrofs mm/<zone>.bin (already in this buffer's tile order). Read once a map.
    static const LevelInfo *sPicFor;
    static bool sPic;
    static u8 sPicPx[MM_W_PX * MM_H_PX / 2] ALIGN(4);    // the clean picture (the marks are redrawn over a copy)
    if (sPicFor != d->info) {
        sPicFor = d->info;
        char path[24];
        snprintf(path, sizeof path, "mm/%u.bin", d->info ? (unsigned)d->info->zone : 0u);
        u32 n = 0;
        u8 *pic = d->info ? Asset_Load(path, &n) : NULL;
        sPic = pic && n == sizeof sMmBase;
        if (sPic)
            memcpy(sPicPx, pic, sizeof sPicPx);
        free(pic);
    }
    if (sPic)
        memcpy(buf, sPicPx, sizeof sPicPx);
    for (int py = 0; py < MM_H_PX; py++) {
        for (int px = 0; px < MM_W_PX; px++) {
            int tx = px * d->w / MM_W_PX, ty = py * d->h / MM_H_PX;
            u8 c = COLL_TYPE(d->coll[ty * d->w + tx]);
            u8 col = MM_AIR;
            if (sPic) {                                 // the picture shows the ground; ropes are drawn on it
                if (c != COLL_ROPE)
                    continue;
                col = MM_ROPE;
            } else if (c == COLL_SOLID)
                col = (ty == 0 || COLL_TYPE(d->coll[(ty - 1) * d->w + tx]) != COLL_SOLID) ? MM_GROUND : MM_WALL;
            else if (c == COLL_ONEWAY) col = MM_PLATFORM;
            else if (c == COLL_ROPE)   col = MM_ROPE;
            int tile = (py / 8) * 8 + (px / 8);
            int byte = tile * 32 + (py % 8) * 4 + (px % 8) / 2;
            buf[byte] = (px & 1) ? (buf[byte] & 0x0F) | (col << 4) : (buf[byte] & 0xF0) | col;
        }
    }
    // Portals: a small white arch where each road / door
    // portal stands, painted under the NPCs
    static const char *const kArch[5] = { ".#.", "#.#", "#.#", "#.#", "#.#" };
    u32 np = gLevel.info ? gLevel.info->portalCount : 0;
    for (u32 i = 0; i < np; i++) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + i];
        if (Portal_Hidden(p))
            continue;
        int cx = p->x * MM_W_PX / d->pixelW, cy = (p->y - 1) * MM_H_PX / d->pixelH;
        for (int dy = 0; dy < 5; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int x = cx + dx, y = cy - 4 + dy;
                if (x < 0 || x >= MM_W_PX || y < 0 || y >= MM_H_PX)
                    continue;
                u8 col = kArch[dy][dx + 1] == '#' ? MM_SHINY : MM_EDGE;   // a white arch on a dark doorway
                int tile = (y / 8) * 8 + (x / 8);
                int byte = tile * 32 + (y % 8) * 4 + (x % 8) / 2;
                buf[byte] = (x & 1) ? (buf[byte] & 0x0F) | (col << 4) : (buf[byte] & 0xF0) | col;
            }
    }
    // NPCs: they don't move, so they're painted into the minimap itself (no OAM):
    // a blue plus, and a small gold "!" (quest for you) or "?" (ready to turn in) above it
    static const char *const kMark[2][5] = { { ".#.", ".#.", ".#.", "...", ".#." },
                                             { "##.", "..#", ".#.", "...", ".#." } };
    for (int i = 0; i < Npc_Count(); i++) {
        s32 wx, wy;
        if (Npc_Prop(i) || Npc_Scenery(i))
            continue;
        Npc_Pos(i, &wx, &wy);
        int cx = wx * MM_W_PX / d->pixelW, cy = (wy - 10) * MM_H_PX / d->pixelH;
        int mk = Npc_Mark(i);
        for (int dy = -7; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int x = cx + dx, y = cy + dy;
                if (x < 0 || x >= MM_W_PX || y < 0 || y >= MM_H_PX)
                    continue;
                u8 col;
                if (dy >= -1)
                    col = (dx == 0 || dy == 0) ? MM_NPC : MM_EDGE;   // dark corners: the plus reads on a picture's sky
                else
                    col = mk >= 0 && !Npc_Tracked(i) && kMark[mk][dy + 7][dx + 1] == '#' ? MM_MARK : 0;
                if (!col)
                    continue;
                int tile = (y / 8) * 8 + (x / 8);
                int byte = tile * 32 + (y % 8) * 4 + (x % 8) / 2;
                buf[byte] = (x & 1) ? (buf[byte] & 0x0F) | (col << 4) : (buf[byte] & 0xF0) | col;
            }
    }
    int tq = Quest_Tracked();                       // the tracked quest's pin and the lead's arrow, over everything
    bool turnin = tq >= 0 && Quest_Ready(tq);
    for (int i = 0; i < Npc_Count(); i++)
        if (Npc_Tracked(i)) {
            s32 wx, wy;
            Npc_Pos(i, &wx, &wy);
            MmPin(buf, wx * MM_W_PX / d->pixelW, (wy - 10) * MM_H_PX / d->pixelH - 2, turnin);
        }
    int pinX = -99;
    for (int k = 0; k < 2; k++) {
        int hop = k ? Npc_LeadHop() : Npc_TrackHop();
        if (hop < 0 || hop >= (int)np)
            continue;
        const Portal *p = &gPortals[gLevel.info->portalFirst + hop];
        int cx = p->x * MM_W_PX / d->pixelW, cy = (p->y - 1) * MM_H_PX / d->pixelH - 5;
        if (k) {
            bool near = cx - pinX < 6 && pinX - cx < 6;         // beside the pin's portal too: over the pin
            MmArrow(buf, cx, near ? cy - 8 : cy);
        } else {
            MmPin(buf, cx, cy, turnin);
            pinX = cx;
        }
    }
    sMmDirty = true;                                // composed with the monsters at the next vblank
}

static int sNpcSig = -1;              // NPC marks last painted (-1 = repaint: new map)

static int NpcSig(void)                 // repaint the minimap when NPC marks change
{
    int s = Npc_Count();
    for (int i = 0; i < Npc_Count(); i++)
        s = s * 5 + Npc_Mark(i) + 1 + (Npc_Tracked(i) ? 3 : 0);
    int tq = Quest_Tracked();
    return ((s * 17 + Npc_TrackHop()) * 17 + Npc_LeadHop()) * 2 + (tq >= 0 && Quest_Ready(tq));
}

static void InitDots(void)
{
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 1] = RGB15(31, 29, 8);    // player: yellow
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 2] = RGB15(30, 8, 7);     // mobs: red
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 3] = RGB15(2, 2, 4);      // dot outline
    // UI palette 4..7 belong to the NPC talk cue / quest marks (npc.c)
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 8] = RGB15(5, 14, 31);    // the tracked quest's pin: blue (pulses, below)
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 9] = RGB15(8, 30, 10);    // Hunter's pet: green
    static const u8 kDotCol[4] = { 1, 2, 8, 9 };
    for (int i = 0; i < 4; i++) {
        // 3x3 "plus" in the dot colour with dark corners: readable on any
        // minimap colour. 4bpp row = 4 bytes = 2 u16; pixel x -> nibble x.
        sDotGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_8x8, SpriteColorFormat_16Color);
        u16 c = kDotCol[i], k = 3;
        u16 rowEdge = k | (c << 4) | (k << 8);     // pixels 0..2: corner, colour, corner
        u16 rowMid = c | (c << 4) | (c << 8);
        for (int w = 0; w < 16; w++)                // DTCM stack can't be DMA'd: CPU writes
            sDotGfx[i][w] = 0;
        sDotGfx[i][0] = rowEdge;                    // row 0
        sDotGfx[i][2] = rowMid;                     // row 1
        sDotGfx[i][4] = rowEdge;                    // row 2
    }
    // combo pips: a 5x5 diamond, outline 3 (dark) around yellow (1) / red (2), or the outline alone (empty)
    static const u8 kPipFill[3] = { 1, 2, 0 };
    static const char *const kPip[5] = { "..o..", ".oco.", "occco", ".oco.", "..o.." };
    for (int k = 0; k < 3; k++) {
        sPipGfx[k] = oamAllocateGfx(&oamMain, SpriteSize_8x8, SpriteColorFormat_16Color);
        for (int w = 0; w < 16; w++)
            sPipGfx[k][w] = 0;
        for (int r = 0; r < 5; r++)
            for (int x = 0; x < 5; x++) {
                u16 c = kPip[r][x] == 'o' ? 3 : kPip[r][x] == 'c' ? kPipFill[k] : 0;
                if (c)
                    sPipGfx[k][r * 2 + x / 4] |= (u16)(c << ((x & 3) * 4));
            }
    }
}

// The Samurai's combo points (skill.c): up to five pips over the hero's head, only while it has any.
// Lit pips turn red at three (the finisher fires from three on).
static void DrawCombo(void)
{
    u8 n = Skill_Combo();                            // (any class with combo skills, the Feral Druid too)
    s32 hx = FX_INT(gPlayer.body.x), top = Body_DrawFeet(&gPlayer.body) - gPlayer.body.h - 18;
    for (int i = 0; i < COMBO_MAX; i++) {
        s32 sx, sy;
        bool vis = n && Gfx_ToScreen(hx - 15 + i * 6, top, 8, 8, &sx, &sy);
        if (!vis) {
            Gfx_Hide(PIP_OAM + i);
            continue;
        }
        oamSet(&oamMain, PIP_OAM + i, sx, sy, 0, SPRITE_PAL_UI, SpriteSize_8x8, SpriteColorFormat_16Color,
               sPipGfx[i >= n ? 2 : n >= 3 ? 1 : 0], -1, false, false, false, false, false);
    }
}

// 3x5 glyphs (bit 2 = left column): the key letters, and the digits of the counts
static const u8 kKeyGlyph[KEY_ICONS][5] = {
    { 4, 4, 4, 4, 7 },                           // L
    { 2, 5, 7, 5, 5 },                           // A
    { 5, 5, 2, 2, 2 },                           // Y
    { 5, 5, 2, 5, 5 },                           // X
    { 6, 5, 6, 5, 5 },                           // R
};
static const u8 kDigit[11][5] = {
    { 7, 5, 5, 5, 7 }, { 2, 6, 2, 2, 7 }, { 7, 1, 7, 4, 7 }, { 7, 1, 7, 1, 7 }, { 5, 5, 7, 1, 1 }, { 7, 4, 7, 1, 7 },
    { 7, 4, 7, 5, 7 }, { 7, 1, 1, 1, 1 }, { 7, 5, 7, 5, 7 }, { 7, 5, 7, 1, 7 }, { 5, 5, 6, 5, 5 },   // 0..9, K
};
enum { ICOL_EDGE = 32, ICOL_LETTER, ICOL_LOW, ICOL_COUNT };     // a key icon's palette after its 16 bright + 16 dim
static u8 sKeySrc[KEY_ICONS][16 * 16];           // each key's icon as loaded

// a glyph, or its 1 px edge, into a 16x16 icon
static void IconGlyph(u8 *rm, const u8 *g, int gx, int gy, u8 col, bool edge)
{
    for (int y = 0; y < 5; y++)
        for (int x = 0; x < 3; x++) {
            if (!((g[y] >> (2 - x)) & 1))
                continue;
            if (!edge) {
                rm[(gy + y) * 16 + gx + x] = col;
                continue;
            }
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int X = gx + x + dx, Y = gy + y + dy;
                    if (X >= 0 && X < 16 && Y >= 0 && Y < 16)
                        rm[Y * 16 + X] = ICOL_EDGE;
                }
        }
}

// Load icon i: an item's bag icon (ui/icons.bin: u16 pal[16] + 16x16 one-byte pixels), or
// (what & ICON_SKILL) a skill's 16x16 mini icon.
static bool LoadKeyIcon(int i, u16 what)
{
    const u16 *srcPal;
    const u8 *src;
    if (what & ICON_SKILL) {
        src = Asset_SkillMini(what & ~ICON_SKILL);
        srcPal = (const u16 *)src;
        src += 32;                                                 // 4bpp: unpacked below
    } else {
        const u8 *ic = Asset_Icon(gItems[what].icon);
        if (!ic)
            return false;
        srcPal = (const u16 *)ic;
        src = ic + 32;
    }
    u16 pal[ICOL_COUNT];
    pal[ICOL_EDGE] = RGB15(2, 2, 4);             // key-letter badge: outline
    pal[ICOL_LETTER] = RGB15(31, 30, 24);        // and letter (show which button it is)
    pal[ICOL_LOW] = RGB15(31, 13, 11);           // the last few
    for (int c = 0; c < 16; c++) {
        u16 v = srcPal[c];
        int r = v & 31, g = (v >> 5) & 31, b = (v >> 10) & 31;
        pal[c] = v;
        pal[16 + c] = RGB15(r * 2 / 5, g * 2 / 5, b * 2 / 5 + 2);  // dim: can't use it right now
    }
    Gfx_WriteSpriteExtPalette(kIconPal[i], pal, ICOL_COUNT, 0);
    if (what & ICON_SKILL)
        Asset_Unnibble(sKeySrc[i], src, sizeof sKeySrc[i]);
    else
        memcpy(sKeySrc[i], src, sizeof sKeySrc[i]);
    sKeyItem[i] = what;
    sKeyShows[i].valid = false;
    return true;
}

// the seconds left of a skill's cooldown, over the middle of its icon: 9..1 at twice the size, 99..10 small
static void IconSeconds(u8 *rm, int s)
{
    if (s >= 10) {
        for (int pass = 0; pass < 2; pass++) {
            IconGlyph(rm, kDigit[s / 10], 4, 5, ICOL_LETTER, pass == 0);
            IconGlyph(rm, kDigit[s % 10], 8, 5, ICOL_LETTER, pass == 0);
        }
        return;
    }
    for (int pass = 0; pass < 2; pass++)
        for (int y = 0; y < 10; y++)
            for (int x = 0; x < 6; x++)
                if ((kDigit[s][y / 2] >> (2 - x / 2)) & 1)
                    for (int dy = pass ? 0 : -1; dy <= (pass ? 0 : 1); dy++)
                        for (int dx = pass ? 0 : -1; dx <= (pass ? 0 : 1); dx++)
                            rm[(3 + y + dy) * 16 + 4 + x + dx] = pass ? ICOL_LETTER : ICOL_EDGE;
}

// The icon with its key's letter, its count (items; -1 = none; below that: -2 - the cooldown's seconds) and its cooldown: the part still to wait is dim, going
// round clockwise as the buff bar's does. cd256 = that part, 0..256 (256 = all dim).
static void PaintKeyIcon(int i, int count, int cd256)
{
    static u8 rm[16 * 16], px[16 * 16] ALIGN(4);   // main RAM: DMA can't read the DTCM stack
    for (int n = 0; n < 16 * 16; n++) {
        u8 v = sKeySrc[i][n];
        rm[n] = v && gIconAngle[n] >= 256 - cd256 ? v + 16 : v;
    }
    u8 d[4], col = count <= 5 ? ICOL_LOW : ICOL_LETTER;
    int nd = 0, c = count;
    if (c >= 1000) {
        d[nd++] = 10;                            // "1K" (right to left)
        c /= 1000;
    }
    for (; count >= 0 && (c > 0 || nd == 0); c /= 10)
        d[nd++] = (u8)(c % 10);
    if (count < -2 && count >= -101)
        IconSeconds(rm, -2 - count);
    for (int pass = 0; pass < 2; pass++) {
        // the key's letter in the bottom-right corner, the count in the top-right one
        IconGlyph(rm, kKeyGlyph[i], 12, 10, ICOL_LETTER, pass == 0);
        for (int k = 0; k < nd; k++)
            IconGlyph(rm, kDigit[d[k]], 12 - k * 4, 1, col, pass == 0);
    }
    for (int y = 0; y < 16; y++)                 // row-major 16x16 -> four 8x8 tiles
        for (int x = 0; x < 16; x++)
            px[((y >> 3) * 2 + (x >> 3)) * 64 + (y & 7) * 8 + (x & 7)] = rm[y * 16 + x];
    DC_FlushRange(px, sizeof px);
    dmaCopy(px, sKeyGfx[i], sizeof px);
}

static void DrawKeyIcon(int i, u16 item, bool ready, int count, int cd256)
{
    if (item == ITEM_NONE || (item != sKeyItem[i] && !LoadKeyIcon(i, item))) {
        Gfx_Hide(kIconOam[i]);
        return;
    }
    if (!cd256 && !ready)
        cd256 = 256;
    if (!sKeyShows[i].valid || sKeyShows[i].count != count || sKeyShows[i].cd != cd256) {
        sKeyShows[i].valid = true;
        sKeyShows[i].count = (s16)count;
        sKeyShows[i].cd = (s16)cd256;
        PaintKeyIcon(i, count, cd256);
    }
    // prio 0: sprites win ties with the HUD layer (BG0), so it sits on the slot tiles
    oamSet(&oamMain, kIconOam[i], (HUD_SLOT_X + i * 2) * 8, 22 * 8, 0, kIconPal[i],
           SpriteSize_16x16, SpriteColorFormat_256Color, sKeyGfx[i], -1, false, false, false, false, false);
}

void Hud_OnMapChange(void)
{
    SetMinimapFade(false);
    RenderMinimap();
    sNpcSig = -1;                                  // NPCs may load after this: repaint them next tick
    sShown.valid = false;
}

void Hud_Init(void)
{
    LootFeed_Init();
    ExpFeed_Init();
    QuestFeed_Init();
    HardTimer_Init();
    RenderMinimap();
    InitDots();
    InitEnvelope();
    for (int i = 0; i < KEY_ICONS; i++) {
        sKeyGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_256Color);
        sKeyItem[i] = ITEM_NONE;
        sKeyShows[i].valid = false;
    }
    sShown.valid = false;
}

static void SetBar(int x0, int y, int tiles, int base, s32 value, s32 max)
{
    u16 *map = HudMap();
    s32 fill = max > 0 ? (s32)((s64)clamp_s32(value, 0, max) * tiles * 8 / max) : 0;   // (s64: the last bosses have 100M+ HP)
    for (int i = 0; i < tiles; i++)
        map[y * 32 + x0 + i] = HUD_ENTRY(base + clamp_s32(fill - i * 8, 0, 8));
}

static void SetLevel(u16 level)
{
    u16 *map = HudMap();
    char s[4];
    int n = 0;
    u16 v = level > 999 ? 999 : level;
    do { s[n++] = '0' + v % 10; v /= 10; } while (v);
    if (n == 3) {   // (beta B31: "LV 1 0 8") three digits: composed at the pair's 4 px pitch
        static u8 t[3 * 32] ALIGN(4);
        const u8 *vram = (const u8 *)bgGetGfxPtr(gBg[BG_HUD]);      // (the tiles as Gfx_Init put them there)
        for (int i = 0; i < 3; i++)
            memcpy(&t[i * 32], vram + HUD_TILE_PANEL * 32, 32);
        for (int d = 0; d < 3; d++) {
            const u8 *g = vram + (HUD_TILE_DIGIT_L0 + (s[2 - d] - '0')) * 32;   // glyph + shadow at x 0..3
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 4; x++) {
                    u8 c = (g[y * 4 + x / 2] >> ((x & 1) * 4)) & 15;
                    int cx = 4 + d * 4 + x;
                    if (c == 1 || cx >= 24)             // 1 = the panel
                        continue;
                    u8 *b = &t[(cx / 8) * 32 + y * 4 + (cx & 7) / 2];
                    *b = (cx & 1) ? (u8)((*b & 0x0F) | (c << 4)) : (u8)((*b & 0xF0) | c);
                }
        }
        const u16 *src = (const u16 *)t;
        u16 *dst = (u16 *)((u8 *)bgGetGfxPtr(gBg[BG_HUD]) + HUD_LV_TILE0 * 32);
        for (u32 i = 0; i < sizeof t / 2; i++)        // VRAM: 16-bit writes
            dst[i] = src[i];
        for (int i = 0; i < 3; i++)
            map[HUD_LV_Y * 32 + HUD_LV_X + i] = HUD_ENTRY(HUD_LV_TILE0 + i);
        return;
    }
    // two digits sit snug (right-hugging + left-hugging tiles); one uses the centred ones
    for (int i = 0; i < 3; i++) {
        int base = n == 2 ? (i == 0 ? HUD_TILE_DIGIT_R0 : HUD_TILE_DIGIT_L0) : HUD_TILE_DIGIT0;
        map[HUD_LV_Y * 32 + HUD_LV_X + i] = i < n ? HUD_ENTRY(base + (s[n - 1 - i] - '0'))
                                                   : HUD_ENTRY(HUD_TILE_PANEL_TOP);
    }
}

static void DrawDot(int oamId, int which, s32 wx, s32 wy)
{
    s32 x = 8 + wx * MM_W_PX / gLevel.pixelW - 1;
    s32 y = 8 + wy * MM_H_PX / gLevel.pixelH - 2;
    oamSet(&oamMain, oamId, x, y, 0, SPRITE_PAL_UI, SpriteSize_8x8, SpriteColorFormat_16Color,
           sDotGfx[which], -1, false, false, false, false, false);
}

// a cutscene has the screen to itself; a lesson keeps
// the bars and keys and loses only the minimap (Scene_HudOff)
static void SceneHide(void)
{
    static u8 sOff;
    static u16 sCorner[6][10];                      // the minimap's place in the HUD's map
    u8 off = Vision_Active() ? 1 : (u8)Scene_HudOff();
    if (off != sOff) {
        u16 *map = HudMap();
        for (int y = 0; y < 6; y++)
            for (int x = 0; x < 10; x++) {
                u16 *e = &map[y * 32 + x];
                if (off == 2) {
                    sCorner[y][x] = *e;
                    *e = 0;
                } else if (sOff == 2)
                    *e = sCorner[y][x];
            }
        if (!off) {
            bgShow(gBg[BG_HUD]);
            sShown.valid = false;                   // (the key icons drawn again)
        }
        sOff = off;
    }
    if (!off)
        return;
    Gfx_Hide(OAM_ENVELOPE);
    Gfx_Hide(OAM_DOT_PLAYER);
    Gfx_Hide(OAM_DOT_PET);
    if (off != 1)
        return;
    bgHide(gBg[BG_HUD]);                            // (each frame: a film inside the scene sets the layers up again)
    for (int i = 0; i < KEY_ICONS; i++)
        Gfx_Hide(kIconOam[i]);
    for (int i = 0; i < 5; i++)
        Gfx_Hide(PIP_OAM + i);
}

void Hud_Update(void)
{
    LootFeed_Update();
    ExpFeed_Update();
    QuestFeed_Update();
    HardTimer_Update();                            // a Hard dungeon run's clock
    static u8 sBlink;                              // the tracked pin's blue pulses
    if ((sBlink & 31) == 0) {
        int sig = NpcSig();
        if (sig != sNpcSig) {
            sNpcSig = sig;
            RenderMinimap();
        }
    }
    if ((++sBlink & 31) == 0)                      // (once a second, not twice)
        SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 8] = (sBlink & 32) ? RGB15(6, 16, 31) : RGB15(3, 11, 29);
    const Player *p = &gPlayer;
    // (+ 33) HP and MP carry their numbers; under a quarter of its HP the bar pulses
    bool alarm = p->hp > 0 && p->hp * 4 < Player_MaxHp() && (sBlink & 16);
    if (!sShown.valid || sShown.hp != p->hp || sShown.maxHp != Player_MaxHp() || sShown.alarm != alarm)
        ExpFeed_StatBar(HUD_HP_X, HUD_HP_Y, HUD_HP_TILES, STATBAR_TILE_HP, p->hp, Player_MaxHp(), false, alarm);
    sShown.alarm = alarm;
    {
        static u16 sMpSave[HUD_MP_TILES + 3];
        static bool sMpHidden;
        bool hide = !gClasses[p->classId].usesMp;
        u16 *mp = &HudMap()[HUD_MP_Y * 32 + HUD_MP_X - 2];
        if (hide != sMpHidden) {
            for (int i = 0; i < HUD_MP_TILES + 3; i++) {
                if (hide) { sMpSave[i] = mp[i]; mp[i] = HUD_ENTRY(HUD_TILE_PANEL_TOP); }
                else mp[i] = sMpSave[i];
            }
            sMpHidden = hide;
            sShown.valid = sShown.valid && hide;        // showing again: redraw the bar
        }
        if (!hide && (!sShown.valid || sShown.mp != p->mp || sShown.maxMp != Player_MaxMp()))
            ExpFeed_StatBar(HUD_MP_X, HUD_MP_Y, HUD_MP_TILES, STATBAR_TILE_MP, p->mp, Player_MaxMp(), true, false);
    }
    if (!sShown.valid || sShown.exp != p->exp || sShown.level != p->level || sShown.mexp != p->masteryExp) {
        if (p->level >= PLAYER_LEVEL_CAP && p->mastery < MASTERY_MAX)   // at the cap: the Mastery bar
            ExpFeed_ExpBar(HUD_EXP_X, HUD_EXP_Y, HUD_EXP_TILES, p->masteryExp, Player_MasteryToNext(p->mastery));
        else
            ExpFeed_ExpBar(HUD_EXP_X, HUD_EXP_Y, HUD_EXP_TILES, p->exp, Player_ExpToNext(p->level));
        SetLevel(p->level);
    }
    {
        int b = BossFight_Current();
        s32 key = b < 0 ? -1 : (s32)(b << 24) ^ (gMobs[b].hp > 0 ? gMobs[b].hp : 0);
        if (!sShown.valid || key != sBossShown) {
            u16 *map = HudMap();
            if (b < 0) {
                for (int i = 0; i < BOSS_BAR_TILES; i++)
                    map[BOSS_BAR_Y * 32 + BOSS_BAR_X + i] = 0;
            } else {
                s32 hp = gMobs[b].hp, max = Mob_MaxHp(&gMobs[b]), px = max / (BOSS_BAR_TILES * 8) + 1;
                SetBar(BOSS_BAR_X, BOSS_BAR_Y, BOSS_BAR_TILES, HUD_TILE_BAR_HP, hp > 0 && hp < px ? px : hp, max);   // alive: a sliver
            }
            sBossShown = key;
        }
        // the boss's cast bar, gold, under its HP bar while a cast winds up (bossfight.c)
        u16 done = 0, len = 0;
        bool on = b >= 0 && BossFight_CastBar(&done, &len);
        s32 ck = on ? (s32)(done * BOSS_BAR_TILES * 8 / (len ? len : 1)) : -1;
        if (!sShown.valid || ck != sCastShown) {
            if (!on) {
                u16 *map = HudMap();
                for (int i = 0; i < BOSS_BAR_TILES; i++)
                    map[(BOSS_BAR_Y + 1) * 32 + BOSS_BAR_X + i] = 0;
            } else {
                SetBar(BOSS_BAR_X, BOSS_BAR_Y + 1, BOSS_BAR_TILES, HUD_TILE_BAR_EXP, done, len);
            }
            sCastShown = ck;
        }
    }
    if (!sShown.valid || sShown.autoOn != gAutoHunt.enabled) {
        u16 *map = HudMap();
        map[HUD_AUTO_Y * 32 + HUD_AUTO_X] = 0;
        map[HUD_AUTO_Y * 32 + HUD_AUTO_X + 1] = 0;
    }
    // key strip L A Y X R: bright = usable now. Bit n = strip slot n. A key bound to an item
    // (or the Auto potion, which scans the bag: every 8 frames) shows its icon and is bright
    // when it'd use it now; Y / X / R otherwise show their skill's readiness.
    static bool sItemReady[KEY_ICONS];
    static u16 sItemNow[KEY_ICONS];
    static bool sShiftShown;
    bool shift = (keysHeld() & HOTKEY_SHIFT) != 0;
    int row = shift ? HOTKEY_ROW : 0;
    // both rows' skill icons stay ready: one slot a frame, read only when its skill is new
    static u8 sAsk;
    sAsk = (u8)((sAsk + 1) % HOTKEY_COUNT);
    if (gPlayer.hotkey[sAsk] < HOTKEY_BASIC && Skill_Def(gPlayer.hotkey[sAsk]))
        Asset_SkillMini(Skill_IdAt(gPlayer.hotkey[sAsk]));
    u8 ready = 0;
    for (int k = 0; k < HOTKEY_KEYS; k++)
        ready |= Skill_HotkeyReady(row + k) << (k + 1);
    if (shift)
        ready |= 1 << (KEY_ICONS - 1);
    if (!sShown.valid || (sBlink & 7) == 0 || shift != sShiftShown)
        for (int i = 0; i < KEY_ICONS; i++) {
            sItemNow[i] = ITEM_NONE;
            sItemReady[i] = false;
            int ik = IconItemKey(i, row), hk = IconHotkey(i, row);
            if (ik >= 0)
                sItemNow[i] = Player_KeyItem(ik, &sItemReady[i]);
            int count = -1, cd = 0;
            if (sItemNow[i] != ITEM_NONE) {
                u32 have = Inv_Count(sItemNow[i]);
                count = have > 9999 ? 9999 : (int)have;
            }
            u16 what = sItemNow[i];
            bool on = sItemReady[i];
            if (what == ITEM_NONE && hk >= 0) {     // no item: the key's skill
                u8 h = gPlayer.hotkey[hk];
                if (h == HOTKEY_BASIC)
                    what = gPlayer.equip[SLOT_WEAPON];                // basic attack: the weapon
                else if (h != HOTKEY_EMPTY && Skill_Def(h)) {
                    what = ICON_SKILL | Skill_IdAt(h);   // (a borrowed technique: its own icon)
                    u32 left, total;
                    if (Skill_CdTimer(h, &left, &total)) {
                        cd = (int)((left * 32 + total - 1) / total) * 8;      // 32 steps: repainted only as it moves
                        u32 sec = (left + 59) / 60;
                        if (total >= 120 && sec <= 99)      // (a blink of a cooldown: the sweep alone)
                            count = -2 - (int)sec;
                    }
                }
                on = (ready >> i) & 1;
            }
            DrawKeyIcon(i, what, on, count, cd);
        }
    sShiftShown = shift;
    for (int i = 0; i < KEY_ICONS; i++) {
        int ik = IconItemKey(i, row);
        if (ik >= 0 && (gPlayer.hotItem[ik] != ITEM_NONE || i == 0))
            ready = (ready & ~(1 << i)) | (sItemReady[i] << i);   // the key uses an item, not its skill
    }
    if (!sShown.valid || ready != sShown.slotReady) {
        u16 *map = HudMap();
        for (int k = 0; k < KEY_ICONS; k++)
            for (int t = 0; t < 4; t++)
                map[(22 + t / 2) * 32 + HUD_SLOT_X + k * 2 + t % 2] = HUD_ENTRY(gHudSlotTiles[k][(ready >> k) & 1 ? 0 : 1][t]);
        sShown.slotReady = ready;
    }
    sShown.hp = p->hp; sShown.maxHp = Player_MaxHp(); sShown.mp = p->mp; sShown.maxMp = Player_MaxMp();
    sShown.exp = p->exp; sShown.mexp = p->masteryExp; sShown.level = p->level; sShown.autoOn = gAutoHunt.enabled;
    sShown.valid = true;

    bool mail = Mail_News();                       // new mail: an envelope bobs by the minimap
    oamSet(&oamMain, OAM_ENVELOPE, 74, 4 + ((sBlink >> 4) & 1), 0, SPRITE_PAL_UI, SpriteSize_16x16,
           SpriteColorFormat_16Color, sEnvGfx, -1, false, !mail, false, false, false);
    DrawDot(OAM_DOT_PLAYER, 0, FX_INT(p->body.x), FX_INT(p->body.y));
    DrawCombo();
    s32 petX, petY;
    if (Pet_Where(&petX, &petY))
        DrawDot(OAM_DOT_PET, 3, petX, petY);
    else
        Gfx_Hide(OAM_DOT_PET);
    SetMinimapFade(BossUnderMinimap());
    if (sMmDirty || (sBlink & 3) == 0) {           // monsters on the minimap: 15 times a second
        ComposeMinimap();
        sMmDirty = false;
    }
    SceneHide();
}
