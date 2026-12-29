#include <time.h>
#include <stdio.h>
#include "sfx.h"
#include "fx.h"
#include "feel.h"
#include "tower.h"
#include "npc.h"
#include "petbattle.h"
#include "testmode.h"
#include "nametag.h"
#include "croft.h"
#include "folk.h"
#include "shop.h"
#include "areatitle.h"
#include "bossfight.h"
#include "quest.h"
#include "recall.h"
#include "scene.h"
#include "vision.h"
#include "rep.h"
#include "trainer.h"
#include "event.h"
#include "eventgame.h"
#include "festival.h"
#include "ui_herald.h"
#include "minigame.h"
#include "gen/tables.h"
#include "mob.h"
#include <stdlib.h>
#include <string.h>

#include "asset.h"
#include "fixed.h"
#include "gfx.h"
#include "level.h"
#include "log.h"
#include "node.h"
#include "patch.h"
#include "player.h"
#include "portal.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/board_decor.h"
#include "event.h"
#include "gadget.h"

#define TALK_RANGE_X 45     // px from the NPC's feet
#define TALK_RANGE_Y 42
// a wild pet
// takes Up only right in front of it
#define TALK_RANGE_NARROW 20

typedef struct {
    const NpcPlace *place;
    MobFileHeader hdr;
    u8 seq[64], delay[64];
    u8 *buf;                // decompressed file (owned): frames are streamed from it
    const u16 *chunkOff;    // MOB2: frame f's tile-sparse block (gfx.c Gfx_Unsparse); NULL = MOB1
    const u8 *tiles;        // MOB1 (an older SD patch): dense frames
    u8 pal;                 // pooled OBJ palette
    SpriteSize size;
    u8 step, timer;
    u8 standN;              // the idle cycle: seq[0, standN)
    u8 walkFirst, walkN;    // the walk cycle (ANIM_MOVE): seq[walkFirst, + walkN); 0 = none, the
                            // procedural step instead (npc.c Npc_Draw)
    u8 artTop;              // first opaque row of frame 0 (cell px): the head, for the talk cue
    u8 artL, artR;          // frame 0's first / past-last opaque column (cell px)
} NpcInst;

static NpcInst sNpc[NPC_MAX];

static const u32 kClearNpcChunk[2] = { 0, 0 };
static const u8 *NpcChunk(const NpcInst *n, const u8 *buf, u8 frame)      // MOB2: one chunk a frame
{
    u16 o = n->chunkOff[frame];
    return o ? buf + (u32)o * 4 : (const u8 *)kClearNpcChunk;
}
static u8 sCount;
// (the King's audience, "allow him to pace back and forth") one NPC at a time walks a scene's beat:
// out to range px either side of where they stand and back, a pause at each end; range 0 walks them home and stops
// the beat now reads as a
// person pacing in front of whoever they're talking to: a turn, a few steps away from the hero, a look out at the far
// end, a turn, the steps back, and a longer stop at home facing the hero before the next round.
static s8 sPaceI = -1;              // sNpc index pacing, -1 none
static s16 sPaceDx, sPaceRange;     // px from their place now; how far out (0: going home)
static u8 sPaceSub;                 // 1/16 px past sPaceDx
static s8 sPaceAway = 1;            // the far end's side: away from the hero
static bool sPaceOut;               // walking to (or standing at) the far end
static u8 sPaceRest;                // frames still standing at an end
// whose drawing: a scene's actor wears somebody else's (its look)
static int DrawnAs(const NpcPlace *pl) { return pl->look && pl->look <= NPC_COUNT ? pl->look - 1 : pl->npc; }
static bool sPaceFlip;              // facing right (the art faces left)
// every NPC's art is one standing frame (none of the catalog
// NPCs placed here has walk frames), so a walking NPC steps procedurally: it eases in and out, rises a little on each
// step and rocks from foot to foot through an affine matrix turned about its feet. The rock's phase follows the
// distance walked (a step every NPC_STRIDE_Q), so the steps keep pace with the ground instead of the feet skating.
#define NPC_STRIDE_Q   (12 * 16)    // a step, 1/16 px (about 3-4 steps a second)
#define NPC_WALK_Q     16           // a staged walk: 1 px a frame (the hero walks 1.35)
#define NPC_PACE_Q     12           // pacing: 0.75 px a frame, a thinking walk
#define NPC_ROCK_DEG8  40           // the rock at its widest, 1/8 degree (5 degrees)
static const u8 kNpcAffine[] = { 30, 31, 18, 19 };   // free matrices (feel.h: mobs 0-17, player 20, mount 21, 22-29)
static u8 sSubQ[NPC_MAX];           // 1/16 px past sStageDx
static u8 sVelQ[NPC_MAX];           // speed now, 1/16 px a frame
static u16 sGaitQ[NPC_MAX];         // distance walked, mod two steps
static u8 sGaitAmp[NPC_MAX];        // 0..16: how much of the step shows (eases in on setting off, out on stopping)
static bool sGaitMoved[NPC_MAX];    // walked this frame
static void GaitReset(void);
static u8 sMarks = NPC_MARKS_FIELD;             // quest marks this map can show
// Cutscenes: a scene's staging, per NPC standing here: walked
// off their place (dx), which way they face, hidden for the scene. Plus up to ACTOR_MAX scene-only actors wearing any
// NPC's look (Leira in someone else's face), kept at the end of sNpc and put back when the map's NPCs reload.
static s16 sStageDx[NPC_MAX], sStageTo[NPC_MAX];
static s8 sStageFace[NPC_MAX];      // -1: as drawn, 0: facing left, 1: facing right
static bool sStageHide[NPC_MAX];
static bool sStageBack[NPC_MAX];    // walking backwards: the way they face stays
static bool sStageGone[NPC_MAX];    // walking off: hidden once past the screen's edge
static s16 sClimbTo[NPC_MAX];       // px a staged climb still has to go (sign: the way)
static s16 sTipA[NPC_MAX], sTipV[NPC_MAX], sDropTo[NPC_MAX];   // a prop coming down: turned so far (32768 = a circle), how fast, px to fall
static s8 sTipSide[NPC_MAX];
static bool sTipFlat[NPC_MAX];
static u8 sFallHits[NPC_MAX];
static u8 sPoseAt[NPC_MAX], sPoseN[NPC_MAX];                   // a scene's pose: its steps in the file; 0 = none
static bool sPoseLoop[NPC_MAX];
static s16 sStageDy[NPC_MAX];        // the ground under a staged walk, px from their own
static NpcPlace sActorPlace[NPC_ACTOR_MAX];
static bool sActorOn[NPC_ACTOR_MAX];
static s8 sActorInst[NPC_ACTOR_MAX] = { -1, -1 };
static u8 sActorN;                  // actors at the end of sNpc now
static s8 sEmoteI = -2;             // who emotes: sNpc index, -1 the hero, -2 nobody
static u8 sEmoteLeft;
static u16 *sEmoteGfx;

static bool Scenery(int i) { return sNpc[i].place && gNpcs[sNpc[i].place->npc].scenery; }

static int NpcOam(u32 i)
{
    if (i < NPC_MAX_FIELD && i < sCount) {          // a gate stands behind whoever comes through it: the last of the sprites
        u32 last = (sCount < NPC_MAX_FIELD ? sCount : NPC_MAX_FIELD) - 1, back = 0, front = 0;
        for (u32 k = 0; k <= last; k++) {
            back += k < i && Scenery((int)k);
            front += k > i && !Scenery((int)k);
        }
        i = Scenery((int)i) ? i + front : i - back;
    }
    return i < NPC_MAX_FIELD ? OAM_NPC_FIRST + (int)i : i < 8 ? OAM_NPC_EXTRA + (int)(i - NPC_MAX_FIELD)
                             : OAM_NPC_EXTRA2 + (int)(i - 8);
}
bool Npc_ExtraMarksInUse(void) { return sMarks > NPC_MARKS_FIELD; }

// the NPCs a map can show: towns NPC_MAX (borrowing monster sprites), fields NPC_MAX_FIELD. (the Pet
// House) the Croft home one more: its only monsters are the Training Dummy and a lured creature or two, and the monster
// sprites go out lowest first, so the 5th NPC's (OAM_NPC_EXTRA, monster sprite 14) is never wanted there
static u8 NpcCap(const LevelInfo *L)
{
    return L->town ? NPC_MAX : L->zone == CROFT_HOME_ZONE ? NPC_MAX_FIELD + 1 : L->zone == 218 ? NPC_MAX_FIELD + 2 : L->zone == 443 ? NPC_MAX_FIELD + 3 : NPC_MAX_FIELD;   // 443: Valderoth, and his scene; the gate in the Hedge (12-27)
}

static int MarkOam(int k)
{
    return k < 2 ? OAM_QUEST_FIRST + k : k < NPC_MARKS_FIELD ? OAM_MARK_MORE + (k - 2) : OAM_MARK_EXTRA + (k - NPC_MARKS_FIELD);
}
_Static_assert(OAM_MARK_MORE + NPC_MARKS_FIELD - 2 <= OAM_MARK_EXTRA && OAM_GADGET_LAST < OAM_MARK_MORE, "quest mark OAM ids");
static s8 sNear = -1, sTalk = -1;
#define TALK_VISION 100              // sTalk: talking to a vision (no NPC on the map), sVision = its gNpcs index
static s16 sVision = -1;
#define TALK_OBJECT 101              // ... to a thing that is no NPC (Npc_SayObject): sObject has its name
static NpcData sObject;
static u16 *sCueGfx;
static u16 *sMarkGfx[2];        // quest markers: 0 = "!" (quest for you), 1 = "?" (ready to turn in)

// MapleStory-style quest marks: gold glyph, dark outline, a white glint ('g' gold, 'o' outline, 'w' white).
static const char *const kMark[2][16] = { {
    "................",
    "......oooo......",
    ".....owggwo.....",
    ".....owgggo.....",
    ".....ogggo......",
    ".....ogggo......",
    "......oggo......",
    "......oggo......",
    "......ogo.......",
    "......ogo.......",
    ".......o........",
    "......ooo.......",
    ".....owggo......",
    ".....ogggo......",
    "......ooo.......",
    "................" }, {
    "................",
    ".....oooooo.....",
    "....owggggggo...",
    "...owgggoogggo..",
    "...oggo...oggo..",
    "....oo....oggo..",
    ".........oggo...",
    "........oggo....",
    ".......oggo.....",
    ".......oggo.....",
    "........oo......",
    ".......ooo......",
    "......owggo.....",
    "......ogggo.....",
    ".......ooo......",
    "................" } };

static void Bake(u16 *dst, const char *const art[16], char a, u8 va, char b, u8 vb, char c, u8 vc)
{
    u8 tiles[128] = {0};
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            char ch = art[y][x];
            u8 v = ch == a ? va : ch == b ? vb : ch == c ? vc : 0;
            int t = (y / 8) * 2 + (x / 8), i = t * 32 + (y % 8) * 4 + (x % 8) / 2;
            tiles[i] |= (x & 1) ? v << 4 : v;
        }
    for (int i = 0; i < 64; i++)
        dst[i] = tiles[2 * i] | (tiles[2 * i + 1] << 8);
}
static u16 sTick;

// The lead's arrows: the packed font's "v" / "<" / ">" / "^" at 2x with a dark outline, like the area title's
// letters (no new art), in the minimap pet's green so they don't read as a quest mark.
// The tracked quest's pin:
// the world map's pin shape, a blue plate with a white rim and a tail,
// the packed font's glyph on it. Plain quest marks are bare gold glyphs, the Lead a bare green arrow. It bounces, its
// blue pulses (hud.c), and off the screen the plate holds an arrow instead.
enum { TP_BANG, TP_TURNIN, TP_LEFT, TP_RIGHT, TP_UP, TP_DOWN, TP_COUNT };
static u16 *sTrackGfx[TP_COUNT];
static void BakePin(u16 *dst, char ch, bool tail)
{
    static u8 px[16][16];
    memset(px, 0, sizeof px);
#define BOX(x0, y0, x1, y1, c) for (int y_ = y0; y_ <= y1; y_++) for (int x_ = x0; x_ <= x1; x_++) px[y_][x_] = c
    BOX(3, 0, 12, 12, 5);                           // dark edge (corners cut), white rim, the blue
    BOX(2, 1, 13, 11, 5);
    BOX(3, 1, 12, 11, 4);
    BOX(4, 2, 11, 10, 8);
    if (tail) {
        BOX(6, 12, 9, 13, 5);
        BOX(7, 12, 8, 13, 4);
        BOX(7, 14, 8, 14, 5);
    }
#undef BOX
    const u8 *rows = &gFontRows[Text_GlyphIndex((u8)ch) * FONT_CELL_H];
    int x0 = 8, x1 = -1, y0 = FONT_CELL_H, y1 = -1;
    for (int y = 0; y < FONT_CELL_H; y++)
        for (int x = 0; x < 8; x++)
            if ((rows[y] << x) & 0x80) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                y1 = y;
            }
    int ox = 8 - (x1 - x0 + 2) / 2, oy = 6 - (y1 - y0) / 2;
    for (int y = y0; y <= y1; y++)                  // bold: each pixel two wide
        for (int x = x0; x <= x1; x++)
            if ((rows[y] << x) & 0x80)
                for (int b = 0; b < 2; b++) {
                    int X = ox + x - x0 + b, Y = oy + y - y0;
                    if (X >= 4 && X <= 11 && Y >= 2 && Y <= 10)
                        px[Y][X] = 4;
                }
    for (int t = 0; t < 4; t++)                     // VRAM: 16-bit writes
        for (int y = 0; y < 8; y++)
            for (int w = 0; w < 2; w++) {
                u16 v = 0;
                for (int k = 0; k < 4; k++)
                    v |= (u16)(px[(t >> 1) * 8 + y][(t & 1) * 8 + w * 4 + k] << (k * 4));
                dst[t * 16 + y * 2 + w] = v;
            }
}

static u16 *sLeadGfx[4];        // down (over the portal), left / right / up (it's off that side of the screen)
static void BakeArrow(u16 *dst, char ch)
{
    static u8 tiles[128];
    memset(tiles, 0, sizeof tiles);
    const u8 *rows = &gFontRows[Text_GlyphIndex((u8)ch) * FONT_CELL_H];
    int x0 = 8, x1 = -1, y0 = FONT_CELL_H, y1 = -1;
    for (int y = 0; y < FONT_CELL_H; y++)
        for (int x = 0; x < 8; x++)
            if ((rows[y] << x) & 0x80) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                y1 = y;
            }
    int ox = (16 - 2 * (x1 - x0 + 1)) / 2, oy = (16 - 2 * (y1 - y0 + 1)) / 2;
    for (int pass = 0; pass < 2; pass++)            // the outline, then the arrow
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
                if ((rows[y] << x) & 0x80)
                    for (int dy = pass ? 0 : -1; dy < (pass ? 2 : 3); dy++)
                        for (int dx = pass ? 0 : -1; dx < (pass ? 2 : 3); dx++) {
                            int px = ox + (x - x0) * 2 + dx, py = oy + (y - y0) * 2 + dy;
                            if (px < 0 || px > 15 || py < 0 || py > 15)
                                continue;
                            u8 *b = &tiles[((py / 8) * 2 + px / 8) * 32 + (py % 8) * 4 + (px % 8) / 2], v = pass ? 9 : 3;
                            *b = (px & 1) ? (u8)((*b & 0x0F) | (v << 4)) : (u8)((*b & 0xF0) | v);
                        }
    for (int i = 0; i < 64; i++)                    // VRAM: 16-bit writes
        dst[i] = tiles[2 * i] | (tiles[2 * i + 1] << 8);
}

// 16x16 talk cue: a plain speech bubble ('#' ink, 'w' white, '.' clear), UI palette.
static const char *const kCue[16] = {
    "...##########...",
    "..#wwwwwwwwww#..",
    ".#wwwwwwwwwwww#.",
    ".#wwwwwwwwwwww#.",
    ".#wwwwwwwwwwww#.",
    ".#wwwwwwwwwwww#.",
    ".#wwwwwwwwwwww#.",
    ".#wwwwwwwwwwww#.",
    "..#wwwwwwwwww#..",
    "...###www####...",
    "......#ww#......",
    "......#w#.......",
    "......##........",
    "................",
    "................",
    "................",
};

void Npc_Init(void)
{
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 4] = RGB15(31, 31, 30);   // cue fill
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 5] = RGB15(4, 4, 8);      // cue ink
    sCueGfx = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color);
    u8 tiles[128] = {0};
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            char c = kCue[y][x];
            u8 v = c == '#' ? 5 : c == 'w' ? 4 : 0;
            int t = (y / 8) * 2 + (x / 8), i = t * 32 + (y % 8) * 4 + (x % 8) / 2;
            tiles[i] |= (x & 1) ? v << 4 : v;
        }
    for (int i = 0; i < 64; i++)                 // DTCM stack can't be DMA'd: CPU writes (16-bit for VRAM)
        sCueGfx[i] = tiles[2 * i] | (tiles[2 * i + 1] << 8);
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 6] = RGB15(31, 25, 6);    // quest mark gold
    SPRITE_PALETTE[SPRITE_PAL_UI * 16 + 7] = RGB15(12, 6, 1);     // quest mark outline
    for (int k = 0; k < 2; k++) {
        sMarkGfx[k] = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color);
        Bake(sMarkGfx[k], kMark[k], 'g', 6, 'o', 7, 'w', 4);
    }
    for (int k = 0; k < TP_COUNT; k++) {
        sTrackGfx[k] = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color);
        BakePin(sTrackGfx[k], "!?<>^v"[k], k <= TP_TURNIN);
    }
    for (int k = 0; k < 4; k++) {
        sLeadGfx[k] = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color);
        BakeArrow(sLeadGfx[k], "v<>^"[k]);
    }
    sEmoteGfx = oamAllocateGfx(&oamMain, SpriteSize_16x16, SpriteColorFormat_16Color);
}

static void Unload(NpcInst *n)
{
    if (n->buf) {
        Pal_Free(n->pal);
        free(n->buf);
        Gfx_StreamForget();
    }
    memset(n, 0, sizeof *n);
}

// false = no palette left: this NPC isn't shown on this map
// the frame a thing that changes with the story stands in now (npcs.json "frames")
static void StoryFrame(NpcInst *n)
{
    u8 was = n->seq[0];
    int f = -1;
    for (int k = 0; k < NPC_FRAME_COUNT; k++) {
        const NpcFrame *r = &gNpcFrames[k];
        if (r->npc == n->place->npc && (r->flag == 0xFF || Quest_Flag(r->flag)) &&
            (r->quest == 0xFFFF || (r->quest < QUEST_COUNT && gQuest.state[r->quest] == QS_DONE)))
            f = r->frame;
    }
    if (f >= 0 && f < n->hdr.frameCount)
        n->seq[0] = (u8)f;
    if (gTest.on && n->seq[0] != was)
        Log("test: %s in frame %d", gNpcs[n->place->npc].name, f);
}

static bool Load(NpcInst *n, const NpcPlace *pl)
{
    const NpcData *d = &gNpcs[pl->npc];
    u8 pal = Pal_Alloc();
    if (pal == 0xFF) {
        Log("npc: no sprite palette for %s (zone %u)", d->name, gLevel.info ? gLevel.info->zone : 0u);
        return false;
    }
    const char *file = pl->look && pl->look <= NPC_COUNT ? gNpcs[pl->look - 1].file : d->file;   // a worn face
    u8 *buf = Asset_Load(file, NULL);
    bool sparse = buf && memcmp(buf, "MOB2", 4) == 0;
    if (!buf || (!sparse && memcmp(buf, "MOB1", 4) != 0))
        Asset_Fail("npc gfx missing or corrupt", file);
    n->place = pl;
    memcpy(&n->hdr, buf, sizeof n->hdr);
    sassert(n->hdr.frameCount <= 64 && n->hdr.seqLen <= 64, "npc too big");
    const u8 *p = buf + sizeof(MobFileHeader);
    memcpy(n->seq, p, n->hdr.seqLen);
    memcpy(n->delay, p + n->hdr.seqLen, n->hdr.seqLen);
    const u8 *body = buf + ((sizeof(MobFileHeader) + 2 * n->hdr.seqLen + 3) & ~3u);
    const u8 *tiles = body;
    u32 *frame0 = NULL;
    sassert(n->hdr.frameBytes <= 2048, "npc frame over 64x64");
    n->size = Gfx_SizeFor(n->hdr.w, n->hdr.h);
    n->pal = pal;
    Pal_Write(pal, n->hdr.pal);
    if (sparse) {                       // frame 0 expanded for the measuring below, then dropped
        n->chunkOff = (const u16 *)body;
        frame0 = malloc(n->hdr.frameBytes);
        if (frame0)
            Gfx_Unsparse(NpcChunk(n, buf, 0), frame0, n->hdr.frameBytes / 32);
        tiles = (const u8 *)frame0;
    } else {
        n->chunkOff = NULL;
        DC_FlushRange(buf, (body - buf) + n->hdr.frameCount * n->hdr.frameBytes);   // MOB1's dense frames go by DMA
    }
    // top of the art in frame 0 (4bpp, 8x8 tiles row-major, 4 bytes per tile row)
    u32 tw = n->hdr.w / 8;
    n->artTop = 0;
    for (u32 y = 0; tiles && y < n->hdr.h; y++) {
        bool any = false;
        for (u32 tx = 0; tx < tw && !any; tx++) {
            const u8 *row = tiles + ((y / 8) * tw + tx) * 32 + (y % 8) * 4;
            any = row[0] | row[1] | row[2] | row[3];
        }
        if (any) { n->artTop = y; break; }
    }
    // (beta B14) and its left / right columns: portal labels step clear of what is drawn
    n->artL = (u8)n->hdr.w;
    n->artR = 0;
    for (u32 y = n->artTop; tiles && y < n->hdr.h; y++)
        for (u32 x = 0; x < n->hdr.w; x++) {
            u8 b = tiles[((y / 8) * tw + x / 8) * 32 + (y % 8) * 4 + (x % 8) / 2];
            if ((x & 1) ? b >> 4 : b & 15) {
                if (x < n->artL) n->artL = (u8)x;
                if (x + 1 > n->artR) n->artR = (u8)(x + 1);
            }
        }
    if (n->artR <= n->artL) {
        n->artL = 0;
        n->artR = (u8)n->hdr.w;
    }
    free(frame0);
    n->buf = buf;                       // frames stay in RAM, streamed per sprite
    n->tiles = sparse ? NULL : body;
    StoryFrame(n);
    n->timer = n->hdr.seqLen ? n->delay[0] : 0;
    // NPCs a scene walks carry a walk cycle after their idle one (pack_assets.py, tools/npc_walk.py);
    // older files give every anim the whole sequence: no walk cycle, the procedural step
    AnimRange st = n->hdr.anims[ANIM_STAND], mv = n->hdr.anims[ANIM_MOVE];
    n->standN = st.count && st.count <= n->hdr.seqLen ? st.count : n->hdr.seqLen;
    bool walk = mv.count && mv.first >= n->standN && mv.first + mv.count <= n->hdr.seqLen;
    n->walkFirst = walk ? mv.first : 0;
    n->walkN = walk ? mv.count : 0;
    n->step = 0;
    return true;
}

// Festival garlands: while
// a festival in gBoardDecorKey runs, its garland (tools/board_decor_2026_12_05.py) hangs over the map's bulletin
// board, in OAM_GADGET_LAST (no map has gadgets: not on one that does). Its palette is taken only after the NPCs have
// theirs, and only with DECOR_PAL_SPARE left over for the monsters' and the loot's.
#define OAM_DECOR OAM_GADGET_LAST
#define DECOR_PAL_SPARE 3
static s8 sDecor = -1;
static u8 sDecorPal = 0xFF;
static u8 *sDecorPx;                    // the garland's tiles, held only while it hangs there

static void DecorFree(void)
{
    if (sDecorPx)
        Gfx_StreamForget();
    free(sDecorPx);
    sDecorPx = NULL;
}

static bool DecorRead(int k)
{
    DecorFree();
    sDecorPx = malloc(BOARD_DECOR_BYTES);
    FILE *f = sDecorPx ? fopen(Patch_Path(BOARD_DECOR_FILE), "rb") : NULL;
    bool ok = f && fseek(f, k * BOARD_DECOR_BYTES, SEEK_SET) == 0 && fread(sDecorPx, 1, BOARD_DECOR_BYTES, f) == BOARD_DECOR_BYTES;
    if (f)
        fclose(f);
    DC_FlushRange(sDecorPx, sDecorPx ? BOARD_DECOR_BYTES : 0);
    return ok;
}

static int BoardNpc(void)
{
    for (u32 i = 0; i < sCount; i++)
        if (gNpcs[sNpc[i].place->npc].opens == NPC_OPENS_BOARD)
            return (int)i;
    return -1;
}

static s8 DecorWanted(void)
{
    if (BoardNpc() < 0 || Gadget_Count())
        return -1;
    for (int e = 0; e < EVENT_COUNT; e++)
        if (gEvents[e].key && Event_Active(e))
            for (int k = 0; k < BOARD_DECOR_COUNT; k++)
                if (!strcmp(gEvents[e].key, gBoardDecorKey[k]))
                    return (s8)k;
    return -1;
}

static void DecorSet(s8 k)
{
    if (k == sDecor)
        return;
    if (k >= 0 && sDecorPal == 0xFF && Pal_FreeCount() > DECOR_PAL_SPARE)
        sDecorPal = Pal_Alloc();
    if (k < 0 || sDecorPal == 0xFF || !DecorRead(k)) {
        DecorFree();
        if (sDecorPal != 0xFF)
            Pal_Free(sDecorPal);
        sDecorPal = 0xFF;
        k = -1;
        Gfx_Hide(OAM_DECOR);
    } else {
        Pal_Write(sDecorPal, gBoardDecorPal[k]);
    }
    sDecor = k;
}

bool Npc_DecorOn(void) { return sDecor >= 0; }

static void DrawDecor(void)
{
    int b = BoardNpc();
    if (sDecor < 0 || b < 0)
        return;
    const NpcInst *n = &sNpc[b];
    s32 sx, sy;
    s32 wx = n->place->x - n->hdr.originX + (n->artL + n->artR) / 2 - BOARD_DECOR_W / 2;
    s32 wy = n->place->y - n->hdr.originY + n->artTop - 5;     // the swag's top just over the board's
    bool vis = Gfx_ToScreen(wx, wy, BOARD_DECOR_W, BOARD_DECOR_H, &sx, &sy);
    oamSet(&oamMain, OAM_DECOR, sx, sy, SPRITE_PRIO_WORLD, sDecorPal, SpriteSize_64x32, SpriteColorFormat_16Color,
           Gfx_StreamIf(OAM_DECOR, sDecorPx, SpriteSize_64x32, vis), -1, false, !vis, false, false, false);
}

void Npc_UnloadAll(void)
{
    Npc_PaceStop();
    DecorSet(-1);
    for (u32 i = 0; i < sCount; i++)
        Unload(&sNpc[i]);
    sCount = 0;
}

static bool sMarksDirty;            // work the quest / portal marks out again now
static u16 sTrackNpcs;              // bit i: the tracked quest wants sNpc[i] now
static s8 sTrackMob = -1;           // the nearest monster it wants, looked for every 8 frames
static u32 sLevelId = 0xFFFFFFFF;
static bool sFlagsDirty;
static u8 sMissing;                 // NPCs left out for want of a palette: every flag / event change (an
                                    // hour's event starting) reloaded the whole map's NPCs, and they still didn't fit

// a festival's own NPC (its Herald look, its objects): shown only while it is the festival on (test
// mode's season and the calendar's can both run; one Herald, never two stacked)
static bool FestOk(const NpcPlace *pl)
{
    const NpcData *d = &gNpcs[pl->npc];
    if (d->opens != NPC_OPENS_HERALD && d->opens != NPC_OPENS_FESTOBJ && d->opens != NPC_OPENS_BELL)
        return true;
    const FestivalDef *f = Festival_Def();
    return !f || f->event == pl->event - 1;
}

// a travelling NPC's day, a rare visitor's roll (this map, this two-hour window)
static bool Visiting(const NpcPlace *pl)
{
    u32 now = (u32)time(NULL);
    if (pl->away && Event_Active(pl->away - 1))
        return false;
    if (gTest.visitors)
        return true;
    if (pl->rotN && (now / 86400) % pl->rotN != pl->rotK)
        return false;
    if (pl->rare) {
        u32 h = (now / 7200) * 2654435761u ^ (u32)(pl->npc + 1) * 40503u;       // one roll for all their places
        h ^= h >> 15;
        if (h % pl->rare != pl->rotK)
            return false;
    }
    return true;
}

bool Npc_StoryPlace(const NpcPlace *pl)
{
    if (pl->flagIf != 0xFF && !Quest_Flag(pl->flagIf))
        return false;
    bool stay = pl->stay && ((pl->stayFlag && Quest_Flag(pl->stayFlag - 1)) ||
                             (pl->stayQuest && pl->stayQuest <= QUEST_COUNT && gQuest.state[pl->stayQuest - 1] == QS_ACTIVE));
    if (stay)
        return pl->stay == 1;
    return (pl->flagNot == 0xFF || !Quest_Flag(pl->flagNot)) && !(pl->notAlso && Quest_Flag(pl->notAlso - 1));
}

static bool Shown(const NpcPlace *pl)
{
    return Visiting(pl) && Npc_StoryPlace(pl) &&
           !Boss_HidesNpc(pl->npc) &&       // the story boss they are is up: back once it's beaten
           (!pl->event || (pl->event == NPC_EVENT_OFFSEASON ? Festival_Current() < 0   // the off-season
                                                             : Event_Active(pl->event - 1) && FestOk(pl)));   // Herald; event NPCs:
                                                    // only while their event runs (Events_Tick refreshes)
}

// (unique people) whose counter an NPC page is: whoever was last talked to, if they keep one of that kind,
// else the first who does (Brannoc, Scrollkeeper Lutil, the Memory Keeper of Peridot)
static s16 sServed = -1;
int Npc_Keeper(int opens)
{
    if (sServed >= 0 && gNpcs[sServed].opens == opens)
        return sServed;
    for (int i = 0; i < NPC_COUNT; i++)
        if (gNpcs[i].opens == opens)
            return i;
    return -1;
}

bool Npc_PlaceShown(const NpcPlace *p) { return p && Shown(p); }

bool Npc_Scenery(int i) { return i >= 0 && i < sCount && Scenery(i); }

void Npc_FlagsChanged(void) { sFlagsDirty = true; }

// the NPCs this map would show now differ from the ones standing here
static bool Stale(void)
{
    if (sLevelId >= LEVEL_COUNT)
        return false;
    const LevelInfo *L = &gLevels[sLevelId];
    u32 k = 0, cap = NpcCap(L);
    for (u32 i = 0; i < L->npcCount && k < cap; i++) {
        const NpcPlace *pl = &gNpcPlaces[L->npcFirst + i];
        if (!Shown(pl))
            continue;
        if (k < (u32)(sCount - sActorN) && sNpc[k].place != pl)
            return true;
        k++;                                        // (the ones left out are the list's last)
    }
    return k != (u32)(sCount - sActorN) + sMissing;
}

// a refresh now would make someone in sight come or go (scene.c: under a dip to black)
bool Npc_RefreshSeen(void)
{
    if (sTalk >= 0 || !Stale())
        return false;
    for (int i = 0; i < sCount - sActorN; i++)
        if (!sStageHide[i] && !Shown(sNpc[i].place))
            return true;
    const LevelInfo *L = &gLevels[sLevelId];
    for (u32 i = 0; i < L->npcCount; i++) {
        const NpcPlace *pl = &gNpcPlaces[L->npcFirst + i];
        bool on = false;
        for (int k = 0; k < sCount; k++)
            on |= sNpc[k].place == pl;
        if (!on && Shown(pl))
            return true;
    }
    return false;
}

void Npc_Refresh(void)
{
    sFlagsDirty = false;
    if (sLevelId < LEVEL_COUNT && sTalk < 0 && Stale())
        Npc_LoadMap(sLevelId);
}

// (the council never appeared in its own scene) a scene's actor needs a sprite palette, and a town in
// a festival uses all 16. The strolling townsfolk go indoors first, a look at a time; then whoever stands farthest from the
// hero, out of sight and not in the scene (Scene_Uses), sits it out: Npc_ActorsOff loads the map's people again.
#define ROOM_AWAY 150                               // px from the hero: past the screen's edge
static bool sGaveRoom;
bool Npc_StageRoom(void)
{
    while (!Pal_FreeCount()) {
        if (Folk_GiveRoom())
            continue;
        int best = -1;
        s32 far = ROOM_AWAY;
        for (int i = 0; i < sCount - sActorN; i++) {
            if (!sNpc[i].buf || sNpc[i].pal == 0xFF || i == sTalk || i == sPaceI || Scene_Uses(sNpc[i].place->npc))
                continue;
            s32 d = abs_s32(sNpc[i].place->x + sStageDx[i] - FX_INT(gPlayer.body.x));
            if (d > far)
                far = d, best = i;
        }
        if (best < 0)
            return false;
        Log("scene: %s makes room", gNpcs[sNpc[best].place->npc].name);
        Pal_Free(sNpc[best].pal);
        sNpc[best].pal = 0xFF;
        sStageHide[best] = true;
        sGaveRoom = true;
    }
    return true;
}

void Npc_LoadMap(u32 levelId)
{
    if (levelId != sLevelId)                         // another map: no scene's actor walks along
        memset(sActorOn, 0, sizeof sActorOn);
    Npc_UnloadAll();
    for (u32 i = NPC_MAX_FIELD; i < NPC_MAX; i++)     // borrowed sprites back to the monsters
        Gfx_Hide(NpcOam(i));
    for (int k = NPC_MARKS_FIELD; k < sMarks; k++)
        Gfx_Hide(MarkOam(k));
    const LevelInfo *L = &gLevels[levelId];
    // towns (never any monsters) may have up to NPC_MAX: the extra ones borrow monster sprites
    u8 cap = NpcCap(L);
    sLevelId = levelId;
    sMissing = 0;
    for (u32 i = 0; i < L->npcCount && sCount + sMissing < cap; i++) {
        const NpcPlace *pl = &gNpcPlaces[L->npcFirst + i];
        if (!Shown(pl))
            continue;                       // a story NPC not here yet / any more
        if (Load(&sNpc[sCount], pl))
            sCount++;
        else
            sMissing++;                     // no palette left: that NPC sits this map out
    }
    // a travelling or rare visitor here
    // today: one line on the ticker as you arrive
    for (u32 i = 0; i < L->npcCount; i++) {
        const NpcPlace *pl = &gNpcPlaces[L->npcFirst + i];
        if ((pl->rotN || pl->rare) && Shown(pl)) {
            char b[64];
            snprintf(b, sizeof b, pl->rotN ? "%s is playing here today" : "%s is passing through", gNpcs[pl->npc].name);
            Ui_ToastFor(b, TC_GOLD, 60 * 5);
            break;
        }
    }
    for (u32 i = 0; gTest.on && i < sCount; i++)
        Log("test: here %s at %d", gNpcs[sNpc[i].place->npc].name, sNpc[i].place->x);
    memset(sStageDx, 0, sizeof sStageDx);
    memset(sStageTo, 0, sizeof sStageTo);
    memset(sStageFace, -1, sizeof sStageFace);
    memset(sStageHide, 0, sizeof sStageHide);
    GaitReset();
    sActorN = 0;
    for (int a = 0; a < NPC_ACTOR_MAX; a++) {       // a scene's actors stay on through a reload (a flag it set)
        sActorInst[a] = -1;
        if (sActorOn[a] && sCount < cap && Npc_StageRoom() && Load(&sNpc[sCount], &sActorPlace[a])) {
            sActorInst[a] = (s8)sCount++;
            sActorN++;
        }
    }
    // towns and interiors never have monsters (so no loot sprites): all 8 mark slots, for NPCs and the portals
    sMarks = L->town ? NPC_MARKS_TOWN : NPC_MARKS_FIELD;     // (the Croft's 5th NPC: still a field's marks)
    sNear = sTalk = -1;
    sMarksDirty = true;                     // who the tracked quest wants: by place in sNpc
    sTrackNpcs = 0;
    sTrackMob = -1;
    Ui_HeaderDirty();
    NameTag_MapLoaded();                    // their name plates (nametag.c)
    DecorSet(DecorWanted());                // a festival's garland over the board
}

// facing right means looking towards a hero standing to the right of where they are now
static bool HeroRightOf(int i, s32 dx) { return FX_INT(gPlayer.body.x) > sNpc[i].place->x + dx; }

void Npc_Pace(int npc, int range)
{
    if (range <= 0) {               // home, then done (Npc_PaceBusy)
        sPaceRange = 0;
        sPaceRest = 0;
        return;
    }
    for (int i = 0; i < sCount; i++)
        if (sNpc[i].place->npc == npc) {
            if (sPaceI != i) {
                sPaceDx = 0;
                sPaceSub = 0;
                sVelQ[i] = 0;
            }
            sPaceI = (s8)i;
            sPaceRange = (s16)range;
            sPaceAway = HeroRightOf(i, sPaceDx) ? -1 : 1;
            sPaceOut = true;
            sPaceFlip = sPaceAway > 0;          // the turn first, then a beat, then the first step
            sPaceRest = 14;
            return;
        }
}

bool Npc_PaceBusy(void) { return sPaceI >= 0 && sPaceRange == 0; }

void Npc_PaceStop(void)
{
    sPaceI = -1;
    sPaceDx = 0;
    sPaceSub = 0;
    sPaceRange = 0;
    sPaceFlip = false;
}

void Npc_PaceHome(void)
{
    if (sPaceI >= 0) {              // the scene's over: they walk home (not a jump back to their place)
        sPaceRange = 0;
        sPaceRest = 0;
    }
}

s32 Npc_PlaceDx(const NpcPlace *p)
{
    if (sPaceI >= 0 && sPaceI < sCount && sNpc[sPaceI].place == p)
        return sPaceDx;
    for (int i = 0; i < sCount; i++)
        if (sNpc[i].place == p)
            return sStageHide[i] ? 4000 : sStageDx[i];   // (hidden: its name tag goes off with it)
    return 0;
}

static void GaitReset(void)
{
    memset(sSubQ, 0, sizeof sSubQ);
    memset(sVelQ, 0, sizeof sVelQ);
    memset(sGaitAmp, 0, sizeof sGaitAmp);
    memset(sStageBack, 0, sizeof sStageBack);
    memset(sStageGone, 0, sizeof sStageGone);
    memset(sStageDy, 0, sizeof sStageDy);
    memset(sClimbTo, 0, sizeof sClimbTo);
    memset(sTipA, 0, sizeof sTipA);
    memset(sTipV, 0, sizeof sTipV);
    memset(sDropTo, 0, sizeof sDropTo);
    memset(sTipSide, 0, sizeof sTipSide);
    memset(sPoseN, 0, sizeof sPoseN);
}

// Walks NPC i's dx (whole px, plus sub 1/16 px) towards `to`: eases in, then out over the last few px. The distance
// walked turns the step cycle. false: already there.
static bool Walk(int i, s16 *dx, u8 *sub, s16 to, int vmax)
{
    s32 pos = (s32)*dx * 16 + *sub, left = (s32)to * 16 - pos;
    if (left == 0) {
        sVelQ[i] = 0;
        return false;
    }
    s32 dist = left < 0 ? -left : left;
    s32 v = sVelQ[i] + 2;           // up to speed over ~6 frames
    if (v > vmax)
        v = vmax;
    if (v > 2 + dist / 6)           // slowing over the last ~5 px
        v = 2 + dist / 6;
    if (v > dist)
        v = dist;
    sVelQ[i] = (u8)v;
    pos += left > 0 ? v : -v;
    *dx = (s16)(pos >> 4);
    *sub = (u8)(pos & 15);
    sGaitQ[i] = (u16)((sGaitQ[i] + v) % (2 * NPC_STRIDE_Q));
    sGaitMoved[i] = true;
    return true;
}

static void PaceTick(void)
{
    if (sPaceI < 0 || sPaceI >= sCount) {
        sPaceI = -1;
        return;
    }
    int i = sPaceI;
    if (sPaceRest) {
        if (--sPaceRest == 8 && sPaceRange)     // turning to the next leg a beat before the first step
            sPaceFlip = sPaceOut ? sPaceAway > 0 : sPaceAway < 0;
        return;
    }
    s16 to = (s16)(sPaceRange && sPaceOut ? sPaceAway * sPaceRange : 0);
    bool right = (s32)to * 16 > (s32)sPaceDx * 16 + sPaceSub;
    if (Walk(i, &sPaceDx, &sPaceSub, to, NPC_PACE_Q)) {
        sPaceFlip = right;          // facing the way they walk
        return;
    }
    if (!sPaceRange) {              // home: they turn to the hero and stay that way
        sStageFace[i] = (s8)(HeroRightOf(i, 0) ? 1 : 0);
        Npc_PaceStop();
        return;
    }
    if (sPaceOut) {                 // at the far end: a look out that way
        sPaceOut = false;
        sPaceRest = (u8)(36 + (sTick & 15));
    } else {                        // home: facing whoever they're talking to, a longer stop
        sPaceOut = true;
        sPaceFlip = HeroRightOf(i, sPaceDx);
        sPaceRest = (u8)(60 + (sTick & 63));
    }
}

// The floor under someone walking in a scene: up or down a step at a time (a gap: they keep their height).
static void StageGround(int i)
{
    s32 x = sNpc[i].place->x + sStageDx[i], y0 = sNpc[i].place->y, y = y0 + sStageDy[i];
    if (!sStageDx[i]) {
        sStageDy[i] = 0;
        return;
    }
    for (int k = 0; k <= 40; k++)
        for (int s = -1; s <= 1; s += 2) {
            s32 at = y + s * k;
            if (at - y0 < -100 || at - y0 > 100 || !Level_IsFloor(Level_CollAt(x, at)) || Level_IsFloor(Level_CollAt(x, at - 1)))
                continue;
            s32 d = at - y;
            sStageDy[i] = (s16)(sStageDy[i] + (d > 3 ? 3 : d < -3 ? -3 : d));
            return;
        }
}

// (inbox 13) an actor comes on at the hero's height: on a slope or by a ledge that was in the air (or in the
// ground), and a walk back to their mark took them up there again. Their mark is the floor nearest to it.
static s32 ActorFloor(s32 x, s32 y)
{
    for (int k = 0; k <= 72; k++)
        for (int s = 1; s >= -1; s -= 2) {
            s32 at = y + s * k;
            if (Level_IsFloor(Level_CollAt(x, at)) && !Level_IsFloor(Level_CollAt(x, at - 1)))
                return at;
        }
    return y;
}

static u8 sStageRun[NPC_MAX];                         // 1 half as fast again, 2 twice as fast
void Npc_StageRun(int i, int on)
{
    if (i >= 0 && i < sCount)
        sStageRun[i] = (u8)on;
}

// (the Unsteady Tower) a climb, a ladder toppling, a beam falling. true: i is busy with one
#define CLIMB_RUNG 28                // frames a pull: 20 going up 10 px, 8 of rest (their "climb" pose turns over with it)
static void FallHit(int i, int n)    // the n-th time it meets the floor
{
    s32 x = sNpc[i].place->x + sStageDx[i], y = sNpc[i].place->y + sStageDy[i];
    Sfx_Play(n ? SND_HIT : SND_SWING_HEAVY);
    Feel_Shake(n ? 1 : 3, n ? 8 : 20);
    int side = sTipA[i] > 0 ? 1 : -1;
    for (int k = 0; k < (n ? 1 : 3); k++)            // snow and dust along it, most at the far end
        Fx_Spawn(FX_DUST, x + side * (sTipSide[i] ? 58 - k * 20 : 22 - k * 22), y - 5, k & 1);
}

static bool ClimbFall(int i)
{
    if (sClimbTo[i]) {
        int t = sTipV[i]++ % CLIMB_RUNG;
        if (t < 20 && (t & 1)) {
            int d = sClimbTo[i] > 0 ? 1 : -1;
            sStageDy[i] = (s16)(sStageDy[i] - d);
            sClimbTo[i] = (s16)(sClimbTo[i] - d);
            if (!sClimbTo[i])
                sTipV[i] = 0;
        }
        return true;
    }
    if (sTipSide[i]) {                               // over on its foot: it leans, goes faster, lands, jumps twice, lies still
        s32 a = sTipA[i] * sTipSide[i];
        sTipV[i] = (s16)(sTipV[i] + (sFallHits[i] ? 9 : 1 + a / 700));
        a += sTipV[i];
        if (a >= 8192) {
            FallHit(i, sFallHits[i]++);
            a = 8192;
            if (sTipV[i] < 40) {
                sTipSide[i] = 0;
                sTipA[i] = sTipA[i] < 0 ? -8192 : 8192;
                sTipV[i] = 0;
                return true;
            }
            sTipV[i] = (s16)(-sTipV[i] / 3);
        }
        sTipA[i] = (s16)(a * sTipSide[i]);
        return true;
    }
    if (sDropTo[i]) {                                // straight down, turning a little; one hop when it lands
        sTipV[i] = (s16)(sTipV[i] < 80 ? sTipV[i] + 2 : 80);      // 1/16 px a frame
        s32 step = sTipV[i] >= 0 ? (sTipV[i] + (s32)(sTick & 15)) >> 4 : -((-sTipV[i] + (s32)(sTick & 15)) >> 4);
        step = step > sDropTo[i] ? sDropTo[i] : step;
        sStageDy[i] = (s16)(sStageDy[i] + step);
        sDropTo[i] = (s16)(sDropTo[i] - step);
        if (!sFallHits[i] && sTipA[i] < 1700)
            sTipA[i] = (s16)(sTipA[i] + 34);
        if (!sDropTo[i]) {
            FallHit(i, sFallHits[i]++);
            if (sFallHits[i] == 1) {
                sTipV[i] = -22;
                sDropTo[i] = 1;
                sStageDy[i]--;
            } else {
                sTipV[i] = 0;
            }
        }
        return true;
    }
    return false;
}

void Npc_StagePose(int i, int a)
{
    if (i < 0 || i >= sCount)
        return;
    NpcInst *n = &sNpc[i];
    int first = a & 63, k = (a >> 6) & 63;
    if (first + k > n->hdr.seqLen)
        k = 0;
    sPoseN[i] = (u8)k;
    sPoseAt[i] = (u8)first;
    sPoseLoop[i] = (a >> 12) & 1;
    n->step = k ? (u8)first : 0;
    n->timer = n->delay[n->step] ? n->delay[n->step] : 1;
}

static void StageTick(void)
{
    for (int i = 0; i < sCount; i++)
        if (ClimbFall(i))
            continue;
        else if (sStageDx[i] != sStageTo[i] || sSubQ[i]) {
            s32 pos = (s32)sStageDx[i] * 16 + sSubQ[i];
            sStageFace[i] = (s8)((s32)sStageTo[i] * 16 > pos ? 1 : 0);   // facing the way they walk
            if (sStageBack[i])
                sStageFace[i] = (s8)!sStageFace[i];
            Walk(i, &sStageDx[i], &sSubQ[i], sStageTo[i], sStageRun[i] ? NPC_WALK_Q * (2 + sStageRun[i]) / 2 : sStageBack[i] ? NPC_WALK_Q * 3 / 4 : NPC_WALK_Q);
            StageGround(i);
        } else {
            if (i != sPaceI)
                sVelQ[i] = 0;               // there: the last step's speed stayed, and they stood mid-stride
            sStageBack[i] = false;      // (and skipped a gesture that came after a walk)
            if (sStageGone[i])
                sStageHide[i] = true;
            sStageGone[i] = false;
        }
}

static void GaitTick(void)
{
    for (int i = 0; i < NPC_MAX; i++) {
        if (sGaitMoved[i])
            sGaitAmp[i] = (u8)(sGaitAmp[i] + 4 > 16 ? 16 : sGaitAmp[i] + 4);
        else if (sGaitAmp[i])       // stopping: the step settles over a few frames
            sGaitAmp[i] = (u8)(sGaitAmp[i] > 3 ? sGaitAmp[i] - 3 : 0);
        sGaitMoved[i] = false;
    }
}

// The end (seq index) of the gesture n is in: ANIM_HIT / ANIM_DIE, which no NPC uses otherwise, after its idle steps
static int GestureEnd(const NpcInst *n)
{
    AnimRange a = n->hdr.anims[ANIM_HIT], b = n->hdr.anims[ANIM_DIE], s = n->hdr.anims[ANIM_ATTACK];
    if (s.count && n->step >= s.first)                  // the helmet's slip lies behind them
        return s.first + s.count;
    return n->step < b.first ? a.first + a.count : b.first + b.count;
}

int Npc_StageGesture(int i, int g)
{
    if (i < 0 || i >= sCount)
        return 0;
    NpcInst *n = &sNpc[i];
    AnimRange r = n->hdr.anims[g ? ANIM_DIE : ANIM_HIT];
    if (!r.count || r.first < n->standN || r.first + r.count > n->hdr.seqLen)
        return 0;                                       // (older files: every anim is the whole sequence)
    int wait = 0, at = 0, best = 0;
    for (int k = 0; k < r.count; k++) {                 // the longest step is the pose
        if (n->delay[r.first + k] > best) {
            best = n->delay[r.first + k];
            wait = at;
        }
        at += n->delay[r.first + k];
    }
    n->step = r.first;
    n->timer = n->delay[r.first] ? n->delay[r.first] : 1;
    return wait + 14;                                   // (a beat on the pose before anybody speaks)
}

// Sir Emberfoot's helmet slides over his eyes now and then and he pushes it up again (tools/helmet_slip.py; his
// file's ANIM_ATTACK, which no other NPC has). The wait runs only while he can be seen, so it isn't always the first thing he
// does; it never starts in a talk or a scene, and one that starts cuts it short.
#define SLIP_MIN  (25 * 60)
#define SLIP_MORE (65 * 60)
static u16 sSlipIn;                 // frames in sight until the next one; 0: not drawn yet
static void SlipTick(void)
{
    for (u32 i = 0; i < sCount; i++) {
        NpcInst *n = &sNpc[i];
        AnimRange r = n->hdr.anims[ANIM_ATTACK];
        if (!r.count || r.first < n->standN || r.first + r.count > n->hdr.seqLen)
            continue;
        if (sTalk >= 0 || Scene_Active() || Vision_Active() || (s8)i == sPaceI || sVelQ[i] || sStageHide[i]) {
            if (n->step >= r.first) {
                n->step = 0;
                n->timer = n->delay[0] ? n->delay[0] : 6;
            }
            continue;
        }
        if (abs(FX_INT(gPlayer.body.x) - n->place->x) > 110 || abs(FX_INT(gPlayer.body.y) - n->place->y) > 80 || n->step >= n->standN)
            continue;
        if (!sSlipIn)
            sSlipIn = (u16)(SLIP_MIN + Rng_Range(SLIP_MORE));
        else if (sSlipIn > 1)
            sSlipIn--;
        else if (n->step == 0) {
            sSlipIn = 0;
            n->step = r.first;
            n->timer = n->delay[r.first] ? n->delay[r.first] : 1;
        }
    }
}

static bool TrainerWants(int npc);
static bool Marked(int i)               // a "!" or "?" stands over them (as Npc_Draw's marks)
{
    u8 mode;
    return (Quest_ForNpc(sNpc[i].place->npc, &mode) >= 0 && mode != QNPC_PROGRESS) || TrainerWants(sNpc[i].place->npc);
}

void Npc_Update(void)
{
    sTick++;
    PaceTick();
    StageTick();
    GaitTick();
    SlipTick();
    Scene_DipTick();
    if (sFlagsDirty && sTalk < 0 && !Scene_Active()) {  // the scene after a talk still needs who the talk hid
        Npc_Refresh();
        for (u32 i = 0; i < sCount; i++)
            StoryFrame(&sNpc[i]);
    }
    for (u32 i = 0; i < sCount; i++) {
        NpcInst *n = &sNpc[i];
        if (sPoseN[i]) {                                // a scene's pose: to its last step, or round and round
            if (n->timer && --n->timer == 0) {
                if (n->step + 1 < sPoseAt[i] + sPoseN[i])
                    n->step++;
                else if (sPoseLoop[i])
                    n->step = sPoseAt[i];
                n->timer = n->delay[n->step] ? n->delay[n->step] : 6;
            }
            continue;
        }
        if (n->step >= n->standN) {                     // a scene's gesture (Npc_StageGesture): once through
            int end = GestureEnd(n);                    // (before the step: the other gesture's steps follow this one's)
            if (sVelQ[i] || (--n->timer == 0 && ++n->step >= end))
                n->step = 0;                            // (done, or walking off)
            if (!n->step)
                StoryFrame(n);                          // (the gate stays open)
            if (n->step < n->standN || !n->timer)
                n->timer = n->delay[n->step] ? n->delay[n->step] : 6;
            continue;
        }
        if (n->standN > 1 && n->timer && --n->timer == 0) {
            n->step = (n->step + 1) % n->standN;
            n->timer = n->delay[n->step] ? n->delay[n->step] : 6;
        }
    }
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    s8 best = -1;
    s32 bestD = 1 << 30;
    for (u32 i = 0; i < sCount; i++) {
        s32 dx = abs(px - sNpc[i].place->x), dy = abs(py - sNpc[i].place->y);
        if (Scenery((int)i) || gNpcs[sNpc[i].place->npc].opens == NPC_OPENS_PROP)
            continue;
        s32 reach = gNpcs[sNpc[i].place->npc].opens == NPC_OPENS_WILDPET ? TALK_RANGE_NARROW : TALK_RANGE_X;
        if (dx > reach || dy > TALK_RANGE_Y)
            continue;
        // of two in reach, the one with a quest mark answers (the Memory Keeper used to speak up
        // for Reeve Marlow); the nearest of those, else the nearest. At most the few in reach are asked each frame.
        if (Marked((int)i))
            dx -= 2 * TALK_RANGE_X;
        if (dx < bestD) {
            bestD = dx;
            best = (s8)i;
        }
    }
    // a hit just knocked you out of range (a monster on the NPC's ledge): A still talks to them for a moment
    // (Player_KnockHold, ~2/3 s), within twice the range (qa: Varro, Valderoth, the den keepers)
    if (best < 0 && sNear >= 0 && sNear < (s8)sCount && Player_KnockHold() &&
        abs(px - sNpc[sNear].place->x) <= 2 * TALK_RANGE_X && abs(py - sNpc[sNear].place->y) <= 3 * TALK_RANGE_Y)
        best = sNear;
    if (best != sNear) {
        sNear = best;
        Ui_HeaderDirty();               // "A Talk" chip appears / disappears
    }
}

// A quest mark off the side of the screen is pinned to that edge, nudging toward it (a new
// hero spawned three NPCs left of the first quest giver and never saw the "!"). Only within ~1.5 screens, so a
// long map doesn't light both edges; above / below the view it stays hidden as before.
#define PIN_RANGE 384
static bool sEdgeL, sEdgeR;     // (beta B60) one pinned mark per screen edge (three stacked up in Peridot);
                                // the way to the tracked quest (far) always shows
static bool EdgePinFar(bool vis, s32 *mx, s32 *my, bool far)   // far: pinned from anywhere on the map
{
    if (vis)
        return true;
    // a mark just off the top (y == -16) or bottom (y == SCREEN_HEIGHT) passed the old
    // range test with its x still on the screen, so it was "pinned" mid-screen at y 50 / 150: a "!" in the air that
    // flickered with the bob and the camera. Only a mark off a side is pinned; one above / below stays hidden.
    if (!far && ((*mx > -16 && *mx < SCREEN_WIDTH) || *mx < -PIN_RANGE || *mx > SCREEN_WIDTH + PIN_RANGE ||
                 *my <= -16 || *my >= SCREEN_HEIGHT))
        return false;
    bool *side = *mx < 0 ? &sEdgeL : &sEdgeR;
    if (*side && !far)
        return false;
    *side = true;
    s32 nudge = ((sTick >> 3) & 1) ? 2 : 0;
    if (*mx < 0)
        *mx = 0 + 2 - nudge;
    else if (*mx > SCREEN_WIDTH - 16)
        *mx = SCREEN_WIDTH - 16 - 2 + nudge;
    if (*my < 50)                                   // clear of the minimap
        *my = 50;
    if (*my > 150)                                  // and of the HUD
        *my = 150;
    return true;
}


static bool sClassWanted;       // Quest_ClassWanted(), refreshed with the marks

static bool PortalOpen(const Portal *p) { return Tower_Open(p); }

// Cost of stepping into a map: 1 for safe ground, more the further its monsters outrank you.
// Below DANGER_GAP the game itself doesn't
// warn, so a detour is cheap; at/above it the cost climbs steeply, so the way around is preferred unless there is none.
static u32 EnterCost(int lv)
{
    const LevelInfo *l = &gLevels[lv];
    if (l->town || l->safe || !l->mobLvMin)
        return 1;                               // no mobs / no band: neutral (mobLvMin 0 = the mobs' own levels)
    int over = (int)l->mobLvMin - (int)gPlayer.level;
    if (over <= 0)
        return 1;
    int p = over;
    if (over >= DANGER_GAP)
        p += 4 * (over - DANGER_GAP + 1);
    return (u32)(1 + p);
}

// which of `from`'s portals starts the least-dangerous walk to level `to` (Dijkstra over the portals, EnterCost per
// map; sealed gates don't count), -1 = no way / already there. All-safe ground costs 1 a map, so this is the old
// shortest-hop path there. Called every 32 frames with the quest marks.
static int NextHopIf(int from, int to, bool sealed)      // sealed: through shut gates too
{
    static u32 dist[LEVEL_COUNT];               // least cost to reach each level (0xFFFFFFFF = not yet)
    static s8 first[LEVEL_COUNT];               // the first portal (index in from's list) on the way to each level
    static bool done[LEVEL_COUNT];
    if (from < 0 || from >= LEVEL_COUNT || to < 0 || to >= LEVEL_COUNT || from == to)
        return -1;
    for (int i = 0; i < LEVEL_COUNT; i++) {
        dist[i] = 0xFFFFFFFF;
        first[i] = -1;
        done[i] = false;
    }
    const LevelInfo *F = &gLevels[from];
    for (int k = 0; k < F->portalCount && k < 16; k++) {
        const Portal *p = &gPortals[F->portalFirst + k];
        if (p->dest < LEVEL_COUNT && p->dest != from && ((sealed && !p->hoist) || PortalOpen(p))) {
            u32 c = EnterCost(p->dest);
            if (c < dist[p->dest]) {
                dist[p->dest] = c;
                first[p->dest] = (s8)k;
            }
        }
    }
    for (;;) {
        int x = -1;                             // the unsettled level of least cost (ascending index breaks ties)
        for (int i = 0; i < LEVEL_COUNT; i++)
            if (!done[i] && dist[i] != 0xFFFFFFFF && (x < 0 || dist[i] < dist[x]))
                x = i;
        if (x < 0)
            return -1;
        if (x == to)
            return first[x];
        done[x] = true;
        const LevelInfo *X = &gLevels[x];
        for (int k = 0; k < X->portalCount; k++) {
            const Portal *p = &gPortals[X->portalFirst + k];
            if (p->dest < LEVEL_COUNT && p->dest != from && !done[p->dest] && ((sealed && !p->hoist) || PortalOpen(p))) {
                u32 nd = dist[x] + EnterCost(p->dest);
                if (nd < dist[p->dest]) {
                    dist[p->dest] = nd;
                    first[p->dest] = first[x];
                }
            }
        }
    }
}

static int NextHop(int from, int to) { return NextHopIf(from, to, false); }

// the lead's: the open way, else the way as far as the gate that's shut
static int LeadHopFind(int from, int to)
{
    int h = NextHop(from, to);
    return h >= 0 ? h : NextHopIf(from, to, true);
}

// (perf) remembered: up to four searches of 285 maps ran every 32 frames (5-20 ms) for an answer that only
// changes with the map, the target, the hero's level (EnterCost) or a gate's quest flag (PortalOpen)
static int LeadHop(int from, int to)
{
    enum { N = 4 };
    static struct { s16 from, to; u8 level; u32 gates; s8 hop; } m[N];
    static u8 next;
    static bool init;
    if (!init) {
        for (int i = 0; i < N; i++)
            m[i].from = -1;
        init = true;
    }
    u32 gates = 0;                              // which gated portals are open, folded
    for (u32 i = 0; i < sizeof gPortals / sizeof *gPortals; i++)
        if (gPortals[i].flag != 0xFF && Tower_Open(&gPortals[i]))
            gates = gates * 31 + i + 1;
    for (int i = 0; i < N; i++)
        if (m[i].from == from && m[i].to == to && m[i].level == gPlayer.level && m[i].gates == gates)
            return m[i].hop;
    int h = LeadHopFind(from, to);
    m[next].from = (s16)from;
    m[next].to = (s16)to;
    m[next].level = (u8)gPlayer.level;
    m[next].gates = gates;
    m[next].hop = (s8)h;
    next = (u8)((next + 1) % N);
    return h;
}

// the lead (npc.h): where to, and which of this map's portals starts the way there
static s16 sLead = -1;
static s8 sLeadHop = -1;
static s8 sPortalMark[16];          // per portal of this map: -1 none, 0 "!", 1 "?"
static const LevelInfo *sMarkLevel; // the map they were worked out for

bool Npc_LeadTo(int level)
{
    int here = gLevel.info ? (int)(gLevel.info - gLevels) : -1;
    sLead = -1;
    sLeadHop = -1;
    sMarksDirty = true;
    if (level < 0 || LeadHop(here, level) < 0)
        return level < 0;
    sLead = (s16)level;
    return true;
}

int Npc_Lead(void) { return sLead; }

static s8 sHop = -1;                // the portal toward the tracked quest (pinned from afar)
static s16 sTrackQ = -1;            // the tracked quest
static bool sTrackReady;            // ... ready to hand in
static bool sTrackHere;             // ... wants you on this very map

int Npc_PortalIcons(int k)
{
    if (k < 0 || k >= 16 || !gLevel.info || sMarkLevel != gLevel.info || k >= gLevel.info->portalCount)
        return 0;
    return (k == sLeadHop) + (k == sHop || (sPortalMark[k] >= 0 && k != sLeadHop));
}

int Npc_LeadHop(void) { return gLevel.info && sMarkLevel == gLevel.info ? sLeadHop : -1; }
int Npc_TrackHop(void) { return gLevel.info && sMarkLevel == gLevel.info ? sHop : -1; }
bool Npc_Tracked(int i)
{
    return i >= 0 && i < sCount && sMarkLevel == gLevel.info && sTrackHere && ((sTrackNpcs >> i) & 1);
}

static bool TrainerWants(int npc)   // a trainer who would teach you the class a quest is waiting on
{
    if (!sClassWanted)
        return false;
    int t = Trainer_ForNpc(npc);
    return t >= 0 && Trainer_Open(t);
}

// Portal marks:
// a portal or door whose map holds a quest giver (or a turn-in) shows that mark over it, so the armorer
// in the smithy is found from the street. Worked out every 32 frames (Quest_ForNpc walks the quest list).
static void PortalMarks(void)
{
    const LevelInfo *L = gLevel.info;
    u32 np = L ? (L->portalCount < 16 ? L->portalCount : 16) : 0;
    if (L == sMarkLevel && (sTick & 31) && !sMarksDirty)
        return;
    sMarkLevel = L;
    sMarksDirty = false;
    for (u32 k = 0; k < np; k++) {
        const LevelInfo *D = &gLevels[gPortals[L->portalFirst + k].dest];
        s8 m = -1;
        for (u32 j = 0; j < D->npcCount && m < 1; j++) {
            u8 mode;
            if (!Shown(&gNpcPlaces[D->npcFirst + j]))   // (bugs lane) not someone a story flag
                continue;                               // keeps out of that room yet (Ser Aldric, Leira...)
            if (Quest_ForNpcAt(gNpcPlaces[D->npcFirst + j].npc, D->zone, &mode) >= 0 && mode != QNPC_PROGRESS)
                m = mode == QNPC_TURNIN ? 1 : (m < 0 ? 0 : m);
            else if (m < 0 && TrainerWants(gNpcPlaces[D->npcFirst + j].npc))
                m = 0;                          // the Academy Library's door: Thessaly and Liesl
        }
        sPortalMark[k] = m;
    }
    // (newplayer lane) the way to the tracked quest: the portal one step closer to where it wants
    // you shows its mark too ("The Road West" is 14 zones from the Academy; at the Armed Checkpoint a new player
    // took the east portal back to the Military Camp)
    int tq = Quest_Tracked(), here = L ? (int)(L - gLevels) : -1;
    int to = tq >= 0 ? Quest_GuideLevel(tq) : -1;
    int hop = to >= 0 && to != here ? LeadHop(here, to) : -1;   // (a shut gate on every way: as far as the gate)
    sHop = (s8)(hop < (int)np ? hop : -1);
    sTrackQ = (s16)tq;
    sTrackReady = tq >= 0 && Quest_Ready(tq);
    sTrackHere = to >= 0 && to == here;
    sTrackNpcs = 0;
    for (u32 i = 0; sTrackHere && i < sCount; i++)
        sTrackNpcs |= (u16)(Quest_GoalNpc(tq, sNpc[i].place->npc) << i);
    // the world map's Lead: one hop at a time, until you stand there
    if (sLead >= 0 && sLead == here)
        sLead = -1;
    hop = sLead >= 0 ? LeadHop(here, sLead) : -1;
    sLeadHop = (s8)(hop < (int)np ? hop : -1);
}

static void PutMark(int oam, s32 mx, s32 my, u16 *gfx, bool vis)
{
    oamSet(&oamMain, oam, mx, my, 0, SPRITE_PAL_UI, SpriteSize_16x16, SpriteColorFormat_16Color, gfx, -1, false, !vis,
           false, false, false);
}

// the area title / a boss sign has rows 44..92 of the screen: a mark pinned there goes under it, one standing
// there waits (the sign's text was read through the pin)
#define AT_ROWS0 40
#define AT_ROWS1 94
static bool UnderTitle(bool on, bool vis, s32 *my)
{
    if (!vis || !AreaTitle_Active() || *my + 16 <= AT_ROWS0 || *my >= AT_ROWS1)
        return vis;
    if (on)
        return false;
    *my = AT_ROWS1 + 2;
    return true;
}

// which of left / right / up / down points from the screen at something whose 16x16 mark would be at (x, y)
static int Off(s32 x, s32 y) { return x < 0 ? 0 : x > SCREEN_WIDTH - 16 ? 1 : y < 0 ? 2 : 3; }

static void DrawPortalMark(const Portal *pt, int oam, u16 *gfx)
{
    s32 bob = ((sTick >> 4) & 1) ? -1 : 0, mx, my;
    bool vis = Gfx_ToScreen(Portal_MarkX(pt), Portal_MarkY(pt) + bob, 16, 16, &mx, &my);
    PutMark(oam, mx, my, gfx, vis);
}

static void DrawLead(const Portal *pt, int oam, bool above)     // above: the tracked pin stands under it
{
    s32 bob = ((sTick >> 4) & 1) ? -1 : 0, mx, my;
    bool on = Gfx_ToScreen(Portal_MarkX(pt), Portal_MarkY(pt) + bob - (above ? 16 : 0), 16, 16, &mx, &my);
    static const u8 k[4] = { 1, 2, 3, 0 };
    u16 *gfx = on ? sLeadGfx[0] : sLeadGfx[k[Off(mx, my)]];
    bool vis = EdgePinFar(on, &mx, &my, true);
    vis = UnderTitle(on, vis, &my);
    PutMark(oam, mx, my, gfx, vis);
}

// the tracked pin at this spot (its 16x16, map px); far: pinned to the screen's edge from anywhere, an arrow on it
static void DrawTracked(s32 wx, s32 wy, int oam, bool far)
{
    static const s8 kHop[8] = { 0, 0, -1, -2, -2, -2, -1, 0 };
    s32 mx, my;
    bool on = Gfx_ToScreen(wx, wy + kHop[(sTick >> 3) & 7], 16, 16, &mx, &my);      // (about once a second)
    u16 *gfx = sTrackGfx[on ? (sTrackReady ? TP_TURNIN : TP_BANG) : TP_LEFT + Off(mx, my)];
    bool vis = on || (far && EdgePinFar(on, &mx, &my, true));
    vis = UnderTitle(on, vis, &my);
    PutMark(oam, mx, my, gfx, vis);
}

// What the tracked quest's pin stands over on this map: the person it wants, the nearest monster it wants, or the
// portal that starts the way. False: nowhere on this map.
static bool TrackSpot(s32 *wx, s32 *wy)
{
    if (sTrackQ < 0)
        return false;
    if (sHop >= 0) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + sHop];
        *wx = Portal_MarkX(p);
        *wy = Portal_MarkY(p);
        return true;
    }
    if (!sTrackHere)
        return false;
    for (u32 i = 0; i < sCount; i++)
        if ((sTrackNpcs >> i) & 1) {
            if ((s8)i == sNear && sTalk < 0)
                return false;                       // in range: the talk cue
            *wx = sNpc[i].place->x - 8;
            *wy = sNpc[i].place->y - sNpc[i].hdr.originY + sNpc[i].artTop - 16;
            return true;
        }
    // it keeps its monster until that one dies or is well behind another (looked for every 8 frames it
    // changed its mind, and the pin with it, whenever two were about as near), and glides over to the next
    if ((sTick & 15) == 0 || sTrackMob >= (s32)gMobCount || (sTrackMob >= 0 && gMobs[sTrackMob].state >= MS_DIE)) {
        s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y), bd = 0x7FFFFFFF, kept = 0x7FFFFFFF;
        s8 was = sTrackMob;
        sTrackMob = -1;
        for (u32 i = 0; i < gMobCount; i++) {
            const Mob *m = &gMobs[i];
            if (m->state >= MS_DIE || (m->boss && Mob_Heavy(m)) || !Quest_GoalMob(sTrackQ, m->species))   // (nobody misses that one)
                continue;
            s32 d = abs_s32(FX_INT(m->body.x) - px) + 2 * abs_s32(FX_INT(m->body.y) - py);
            if ((s8)i == was)
                kept = d;
            if (d < bd) {
                bd = d;
                sTrackMob = (s8)i;
            }
        }
        if (kept != 0x7FFFFFFF && kept < bd + 96)
            sTrackMob = was;
    }
    // a gathering job's pin stood over the nearest spot of its kind (a farm bed, a mound) on
    // any map, a bare "!" with nobody there: no pin on gathering spots (they glint on their own; the tracker names it)
    u8 node = 0xFF;
    s32 nd = 0x7FFFFFFF;
    for (int i = 0; node != 0xFF && i < gLevel.info->nodeCount; i++) {     // a gathering job: the nearest spot out
        const NodeSpot *s = &gNodeSpots[gLevel.info->nodeFirst + i];
        s32 d = abs_s32(s->x - FX_INT(gPlayer.body.x)) + 2 * abs_s32(s->y - FX_INT(gPlayer.body.y));
        if (s->type == node && Node_Out(i) && d < nd) {
            nd = d;
            *wx = s->x - 8;
            *wy = s->y - (node == NODE_FISH ? 30 : 46);
        }
    }
    if (nd != 0x7FFFFFFF)
        return true;
    if (sTrackMob < 0)
        return false;
    const Mob *m = &gMobs[sTrackMob];
    *wx = FX_INT(m->body.x) - 8;
    *wy = Body_DrawFeet(&m->body) - m->body.h - 27;             // over its HP bar
    return true;
}

void Npc_Draw(void)
{
    int affN = 0;                                   // matrices handed to stepping NPCs this frame
    for (u32 i = 0; i < NPC_MAX; i++) {
        int id = NpcOam(i);
        if (i >= sCount) {
            if (i < NPC_MAX_FIELD)                      // the borrowed ones belong to the monsters
                Gfx_Hide(id);
            continue;
        }
        const NpcInst *n = &sNpc[i];
        u8 frame = n->seq[n->step];
        // walking: the walk cycle by distance walked (two
        // steps a cycle, so the feet keep pace with the ground); stopped: the idle cycle
        bool stepping = n->walkN && sVelQ[i] && !sPoseN[i];
        if (stepping)
            frame = n->seq[n->walkFirst + (u32)sGaitQ[i] * n->walkN / (2 * NPC_STRIDE_Q) % n->walkN];
        s32 sx, sy;
        bool right = gNpcs[DrawnAs(n->place)].artRight, flip = ((s8)i == sPaceI ? sPaceFlip : sStageFace[i] < 0 ? right : sStageFace[i] > 0) != right;   // (a pacing NPC: Npc_Pace; a scene's staging)
        s32 dx = (s8)i == sPaceI ? sPaceDx : sStageDx[i];
        s32 ox = flip ? n->hdr.w - n->hdr.originX : n->hdr.originX;
        bool vis = Gfx_ToScreen(n->place->x + dx - ox, n->place->y + sStageDy[i] - n->hdr.originY,
                                n->hdr.w, n->hdr.h, &sx, &sy) && !sStageHide[i] && n->pal != 0xFF;
        if (frame >= n->hdr.frameCount)
            frame = 0;
        if (n->hdr.shiftOff4) {                         // an arm held out past the cell's edge: that frame slides
            const s8 *sh = (const s8 *)n->buf + n->hdr.shiftOff4 * 4 + frame * 2;
            sx += flip ? -sh[0] : sh[0];
        }
        const void *gfx = n->chunkOff ? Gfx_StreamSparse(id, NpcChunk(n, n->buf, frame), n->size, vis)
                                      : Gfx_StreamIf(id, n->tiles + frame * n->hdr.frameBytes, n->size, vis);
        if (sPoseN[i])
            Tower_Ice(n->place, frame);                 // floor 3: out of the ice
        s32 big = vis ? Tower_Swell(gNpcs[n->place->npc].file, frame) : 256;   // the change: as big as the boss by its end
        if (big > 256 && affN < (int)sizeof kNpcAffine) {
            s32 cx = ox - n->hdr.w / 2, up = n->hdr.h - n->hdr.originY;   // about his feet
            Feel_OamScaled(id, kNpcAffine[affN++], sx - cx * (big - 256) / 256, sy + up * (big - 256) / 256, SPRITE_PRIO_WORLD, n->pal,
                           n->size, SpriteColorFormat_16Color, gfx, n->hdr.w, n->hdr.h, flip, false, big, big);
            continue;
        }
        if (sTipA[i] && affN < (int)sizeof kNpcAffine) {   // a ladder or a beam coming down: turned about its foot
            int m = kNpcAffine[affN++];
            s32 sn = sinLerp(sTipA[i]), cs = cosLerp(sTipA[i]), w = n->hdr.w, h = n->hdr.h;
            s32 up = n->hdr.originY - h / 2;               // the foot is this far under the art's middle
            s32 a = sTipA[i] < 0 ? -sTipA[i] : sTipA[i], fl = sTipFlat[i] ? 4096 - a * 3 / 8 : 4096;   // a ladder turns its side to us
            bool on = Gfx_ToScreen(n->place->x + dx + (up * sn >> 12) - w, n->place->y + sStageDy[i] - (up * cs >> 12) - h - (sTipFlat[i] ? a >> 11 : 0),
                                   w * 2, h * 2, &sx, &sy) && !sStageHide[i] && n->pal != 0xFF;
            oamAffineTransformation(&oamMain, m, cs * 256 / fl, -sn >> 4, sn * 256 / fl, cs >> 4);
            oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, n->pal, n->size, SpriteColorFormat_16Color, gfx, m, true,
                   !on, false, false, false);
            continue;
        }
        if (vis && sGaitAmp[i] && !n->walkN) {   // no walk frames: a step, up a little mid-step, rocked onto the leading foot
            s32 s = sinLerp((s16)((s32)sGaitQ[i] * 32768 / (2 * NPC_STRIDE_Q)));   // 4.12, one rock per two steps
            s32 amp = sGaitAmp[i], bob = ((s < 0 ? -s : s) * 2 * amp + 4096 * 8) / (4096 * 16);   // 0..2 px
            s32 deg8 = s * NPC_ROCK_DEG8 * amp / (4096 * 16);
            sy -= bob;
            if (deg8 && affN < (int)sizeof kNpcAffine) {
                int m = kNpcAffine[affN++];
                s32 w = n->hdr.w, h = n->hdr.h, a = deg8 * 32768 / (360 * 8);
                // The matrix (8.8) maps screen offsets from the box's centre to the art's: pa..pd, mirrored when
                // facing right (affine sprites ignore hflip). It turns the art about its centre, so the sprite moves
                // by where the feet would land minus where they stood: the feet stay put.
                s32 sn = sinLerp((s16)a) >> 4, cs = cosLerp((s16)a) >> 4, mx = flip ? -1 : 1;
                s32 pa = cs * mx, pb = -sn * mx, pc = sn, pd = cs, det = pa * pd - pb * pc;   // det: 16.16
                s32 tx = n->hdr.originX - w / 2, ty = n->hdr.originY - h / 2;        // the feet in the art
                s32 px = det ? ((pd * tx - pb * ty) << 8) / det : tx;                // ... on screen now
                s32 py = det ? ((pa * ty - pc * tx) << 8) / det : ty;
                s32 fx = ox - w / 2, fy = ty;                                        // where they stand unturned
                oamAffineTransformation(&oamMain, m, pa, pc, pb, pd);
                oamSet(&oamMain, id, sx - w / 2 + (fx - px), sy - h / 2 + (fy - py), SPRITE_PRIO_WORLD, n->pal,
                       n->size, SpriteColorFormat_16Color, gfx, m, true, false, false, false, false);
                continue;
            }
        }
        oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_WORLD, n->pal, n->size, SpriteColorFormat_16Color, gfx,
               -1, false, !vis, flip, false, false);
    }
    if ((sTick & 63) == 0)                          // a festival starting / ending, gadgets loaded
        DecorSet(DecorWanted());
    DrawDecor();
    // talk cue: bobs over the head of the NPC in range (hidden while talking)
    bool show = sNear >= 0 && sTalk < 0 && sEmoteI == -2 && !Scene_Active();
    s32 sx = 0, sy = 0;
    if (sEmoteI != -2) {                            // a scene's emote takes the cue's sprite
        s32 ex, ey, top;
        if (sEmoteI >= 0 && sEmoteI < sCount) {
            const NpcInst *n = &sNpc[sEmoteI];
            ex = n->place->x + sStageDx[sEmoteI];
            top = n->place->y - n->hdr.originY + n->artTop;
        } else {
            ex = FX_INT(gPlayer.body.x);
            top = FX_INT(gPlayer.body.y) - gPlayer.body.h - 4;
        }
        ey = top - 16 - (sEmoteLeft > 52 ? (sEmoteLeft - 52) / 2 : 0);   // pops up, then holds
        bool on = Gfx_ToScreen(ex - 8, ey, 16, 16, &sx, &sy);
        oamSet(&oamMain, OAM_NPC_CUE, sx, sy, 0, SPRITE_PAL_UI, SpriteSize_16x16, SpriteColorFormat_16Color,
               sEmoteGfx, -1, false, !on, false, false, false);
        if (sEmoteLeft && --sEmoteLeft == 0)
            sEmoteI = -2;
    } else if (show) {
        const NpcInst *n = &sNpc[sNear];
        s32 bob = ((sTick >> 3) & 3) == 3 ? 1 : ((sTick >> 3) & 3) == 1 ? -1 : 0;
        s32 head = n->place->y - n->hdr.originY + n->artTop;   // bubble tail (row 12) just above the head
        show = !sStageHide[sNear] && Gfx_ToScreen(n->place->x - 8, head - 14 + bob, 16, 16, &sx, &sy);
    }
    if (sEmoteI == -2)
        oamSet(&oamMain, OAM_NPC_CUE, sx, sy, 0, SPRITE_PAL_UI, SpriteSize_16x16, SpriteColorFormat_16Color,
               sCueGfx, -1, false, !show, false, false, false);

    // quest marks over every quest giver on the map (the talk cue takes their place in range)
    // (newplayer lane) while Standard Issue waits on a class, the trainers who'd teach you now get a "!"
    // too: the hub said "Choose a class at a trainer" but nobody in the Academy showed who
    static const LevelInfo *sClassLevel;
    if (sClassLevel != gLevel.info || (sTick & 31) == 0) {
        sClassLevel = gLevel.info;
        sClassWanted = Quest_ClassWanted();
    }
    int used = 0, marks = AreaTitle_Active() ? NPC_MARKS_FIELD : sMarks;   // the area title borrows 3-8
    sEdgeL = sEdgeR = false;
    PortalMarks();
    const LevelInfo *L = gLevel.info;
    u32 np = L ? (L->portalCount < 16 ? L->portalCount : 16) : 0;
    if (!Scene_Active() && sLeadHop >= 0 && sLeadHop < (int)np)                    // the lead's arrow first: it always has a sprite
        DrawLead(&gPortals[L->portalFirst + sLeadHop], MarkOam(used++), sLeadHop == sHop);
    s32 wx, wy;
    if (!Scene_Active() && TrackSpot(&wx, &wy)) {              // no pin over a scene's people
        static s32 sAtX, sAtY;                                  // where it is drawn: it glides to a new place nearby
        static const LevelInfo *sAtL;
        s32 gx = wx - sAtX, gy = wy - sAtY;
        if (sAtL != L || abs_s32(gx) > 200 || abs_s32(gy) > 120) {
            sAtX = wx;
            sAtY = wy;
        } else {                                                // (a walking monster's pin stays on it: within 4 px)
            sAtX += abs_s32(gx) <= 4 ? gx : gx / 4 + (gx > 0 ? 1 : -1);
            sAtY += abs_s32(gy) <= 4 ? gy : gy / 4 + (gy > 0 ? 1 : -1);
        }
        sAtL = L;
        wx = sAtX;
        wy = sAtY;                                              // then the tracked quest's pin. Both hold an edge
        if (used < marks)                                       // only when no lead runs: leading, only the lead does
            DrawTracked(wx, wy, MarkOam(used++), sLead < 0);
    }
    // a mark stands over someone you can see, or over a door
    // whose swirl is up; only the tracked quest's pin holds the screen's edge. None in a cutscene.
    bool scene = Scene_Active();
    for (u32 i = 0; !scene && i < sCount && used < marks; i++) {
        u8 mode;
        if (Quest_ForNpc(sNpc[i].place->npc, &mode) < 0 || mode == QNPC_PROGRESS) {
            if (!TrainerWants(sNpc[i].place->npc))
                continue;
            mode = QNPC_OFFER;
        }
        if (((s8)i == sNear && sTalk < 0) || Npc_Tracked((int)i) || i >= (u32)(sCount - sActorN) || sStageHide[i])
            continue;                               // (the talk cue / the tracked pin instead; a scene's actor)
        const NpcInst *n = &sNpc[i];
        s32 bob = ((sTick >> 4) & 1) ? -1 : 0;
        s32 head = n->place->y - n->hdr.originY + n->artTop;
        s32 mx, my;
        bool vis = Gfx_ToScreen(n->place->x - 8, head - 16 + bob, 16, 16, &mx, &my);   // 1 px over the head
        oamSet(&oamMain, MarkOam(used), mx, my, 0, SPRITE_PAL_UI, SpriteSize_16x16, SpriteColorFormat_16Color,
               sMarkGfx[mode == QNPC_TURNIN], -1, false, !vis, false, false, false);
        used++;
    }
    for (u32 k = 0; !scene && k < np && used < marks; k++)
        if (sPortalMark[k] >= 0 && Portal_Up((int)k) && (int)k != sLeadHop && (int)k != sHop)
            DrawPortalMark(&gPortals[L->portalFirst + k], MarkOam(used++), sMarkGfx[sPortalMark[k]]);
    for (; used < marks; used++)
        Gfx_Hide(MarkOam(used));
}

// What an NPC would say now: the lines whose condition holds
// (a flag, a quest done / under way, your class: npcs.json "lines" objects) first, so they open with what has
// changed since you last spoke, then their everyday lines. Returns the count; *reactive = how many lead.
static bool LineCond(u16 i)
{
    const NpcLineCond *c = &gNpcLineCond[i];
    return (c->flagIf == 0xFF || Quest_Flag(c->flagIf)) && (c->flagNot == 0xFF || !Quest_Flag(c->flagNot)) &&
           (c->flagNot2 == 0xFF || !Quest_Flag(c->flagNot2)) &&
           (c->questDone == 0xFFFF || (c->questDone < QUEST_COUNT && gQuest.state[c->questDone] == QS_DONE)) &&
           (c->questActive == 0xFFFF || (c->questActive < QUEST_COUNT && gQuest.state[c->questActive] == QS_ACTIVE)) &&
           (c->classId == 0xFF || c->classId == gPlayer.classId);
}
static bool LineReactive(u16 i)
{
    const NpcLineCond *c = &gNpcLineCond[i];
    return c->flagIf != 0xFF || c->flagNot != 0xFF || c->questDone != 0xFFFF || c->questActive != 0xFFFF ||
           c->classId != 0xFF;
}
int Npc_LinesNow(const NpcData *n, u16 *out, int max, int *reactive)
{
    int k = 0;
    for (int pass = 0; pass < 2; pass++)               // the reactive ones (newest = last in the file) first
        for (int j = n->lineCount - 1; j >= 0 && k < max; j--) {
            u16 i = (u16)(n->firstLine + (pass ? n->lineCount - 1 - j : j));
            if (LineReactive(i) == !pass && LineCond(i))
                out[k++] = i;
        }
    if (reactive) {
        *reactive = 0;
        while (*reactive < k && LineReactive(out[*reactive]))
            (*reactive)++;
    }
    return k;
}

int Npc_Near(void) { return sNear; }
int Npc_NearDx(void)                    // how far the hero stands from that NPC, px (-1: none)
{
    if (sNear < 0 || sNear >= (s8)sCount)
        return -1;
    return abs(FX_INT(gPlayer.body.x) - sNpc[sNear].place->x);
}
int Npc_Shown(void) { return sCount; }
const NpcPlace *Npc_ShownPlace(int i) { return i >= 0 && i < sCount ? sNpc[i].place : NULL; }
const NpcData *Npc_NearData(void) { return sNear >= 0 ? &gNpcs[sNpc[sNear].place->npc] : NULL; }

extern const UiPageDef gPageTalk;

void Npc_StartTalk(void)
{
    if (sNear < 0 || sTalk >= 0 || BossFight_Casting())      // (nothing hits a hero who is talking: not mid-cast)
        return;
    extern const UiPageDef gPageMail;
    extern const UiPageDef gPageArmory;
    extern const UiPageDef gPageShop;
    extern const UiPageDef gPageStorage, gPageCroftChest, gPageScrollCase;
    const UiPageDef *pg = Ui_CurrentPage();
    // with a pushed menu page up (Quests from the Guide, the Grist star...) the HUD said
    // "[A] Talk to Allan" and A did nothing. A plain menu page now closes and the talk opens; an NPC's own page
    // (shop / armory / mail / talk) and minigames still block, as before.
    if (pg && Ui_IsPushed() && !pg->ownKeys && pg != &gPageShop && pg != &gPageArmory && pg != &gPageMail && pg != &gPageStorage &&
        pg != &gPageCroftChest && pg != &gPageScrollCase && pg != &gPageTalk && pg != &gPageSalon) {
        Ui_GoHome();
        pg = Ui_CurrentPage();
    }
    if (pg && (pg->ownKeys || Ui_IsPushed()))
        return;                     // mid-minigame / shop-over-talk: it would replace the page to return to
    if (gNpcs[sNpc[sNear].place->npc].opens == NPC_OPENS_PUNCH) {   // the carnival's Punch King: straight to the
        EventGame_StartPunch();                                       // machine (no talk to end: the minigame page)
        return;
    }
    if (gNpcs[sNpc[sNear].place->npc].opens == NPC_OPENS_DARTS ||       // the midway booths
        gNpcs[sNpc[sNear].place->npc].opens == NPC_OPENS_RINGS) {
        EventGame_StartMidway(gNpcs[sNpc[sNear].place->npc].opens == NPC_OPENS_RINGS);
        return;
    }
    if (gNpcs[sNpc[sNear].place->npc].opens == NPC_OPENS_FESTOBJ) { // a festival object: a bonfire, a
        Festival_TouchObject(sNpc[sNear].place->npc, (int)(sNpc[sNear].place - gNpcPlaces));   // shrine, a door
        return;
    }
    if (gNpcs[sNpc[sNear].place->npc].opens == NPC_OPENS_BELL) {    // the Pantheon Bell, Mischief Night
        Festival_RingBell();
        return;
    }
    if (gNpcs[sNpc[sNear].place->npc].opens == NPC_OPENS_WILDPET) { // a wild pet: straight to the
        Pb_BeginWild(Pb_WildForNpc(sNpc[sNear].place->npc));          // pet battle page (petbattle.h)
        return;
    }
    if (gNpcs[sNpc[sNear].place->npc].opens == NPC_OPENS_CLAW) {    // the launch event's UFO Catcher: its claw
        Mg_StartClaw();
        return;
    }
    sTalk = sNear;
    u16 npc = sNpc[sTalk].place->npc;
    u8 opens = gNpcs[npc].opens;
    sServed = (s16)npc;
    if (gNpcs[npc].tag && !Scene_Active()) {                // a person: not from inside them
        s32 at = sNpc[sTalk].place->x, to = Player_TalkSpot(at);
        for (int i = 0; i < sCount && to >= 0; i++)         // (nor into whoever is beside them)
            if (i != sTalk && abs(sNpc[i].place->x - to) < 24 && abs(sNpc[i].place->y - sNpc[sTalk].place->y) <= TALK_RANGE_Y)
                to = -1;
        Player_TalkStep(at, to);
    }
    u8 qmode;
    // quest business first (an offer, a turn-in, a talk goal); the next A opens the page. every page an
    // NPC opens, not only shops: Sir Emberfoot's briefings are offered by the Vault Chest, the Herald, a Mount Store...
    if (opens != NPC_OPENS_TALK && opens != NPC_OPENS_BOARD && Quest_ForNpc(npc, &qmode) >= 0 && qmode != QNPC_PROGRESS)
        opens = NPC_OPENS_TALK;
    if (opens == NPC_OPENS_PETBATTLE && Pb_TamerForNpc(npc) >= 0) {   // a pet tamer: the battle page
        Pb_BeginTamer(Pb_TamerForNpc(npc));
        return;
    }
    if (opens == NPC_OPENS_HERALD) {                        // the Festival Herald (ui_herald.c)
        Herald_Open(gNpcs[npc].name);
        return;
    }
    if (opens == NPC_OPENS_TEAM_PIE || opens == NPC_OPENS_TEAM_CAKE) {    // Pie vs Cake's captains (ui_piecake.c)
        PieCake_Open(opens == NPC_OPENS_TEAM_PIE ? PC_PIE : PC_CAKE, gNpcs[npc].name);
        return;
    }
    if (opens == NPC_OPENS_STORAGE && Croft_IsHome() && !Croft_Owned())
        opens = NPC_OPENS_TALK;                             // the Croft Chest: locked until the deed is yours
    if (opens == NPC_OPENS_STORAGE && Croft_IsHome()) {     // the chest's own page
        Ui_PushPage(&gPageCroftChest);
        return;
    }
    if (opens == NPC_OPENS_WARDROBE && Croft_Owned()) {     // the Croft's armour stand (before the deed: its line)
        Ui_PushPage(&gPageWardrobe);
        return;
    }
    if (opens == NPC_OPENS_VAULT) {                         // a town's Vault Chest: the weekly chest
        UiVault_Open(true);
        return;
    }
    if (opens == NPC_OPENS_SCROLLS) {                       // the Scrollkeeper
        Ui_PushPage(&gPageScrollCase);
        return;
    }
    if (opens == NPC_OPENS_LIQUIDATE) {                     // Odette the Appraiser, in Bouffon's Tent
        Ui_PushPage(&gPageLiquid);
        return;
    }
    if (opens == NPC_OPENS_PAST) {                          // Leira: her line first, then the past battles
        static u8 said;                                     // (recall.h; none won: only her line)
        RecallDef past[RECALL_MAX];
        if (said++ % 2 == 0 || !Recall_List(past))
            opens = NPC_OPENS_TALK;
        else {
            Ui_PushPage(&gPagePast);
            return;
        }
    }
    if (opens == NPC_OPENS_RESPEC) {                        // the Memory Keeper (ui_respec.c)
        Ui_PushPage(&gPageRespec);
        return;
    }
    if (opens == NPC_OPENS_CROFT) {                         // the Croft Ledger (ui_croft.c)
        UiCroft_Open(false);
        return;
    }
    if (opens == NPC_OPENS_PETS && Croft_Owned()) {         // the Pet House (before the deed: its line)
        UiCroft_Open(true);
        return;
    }
    if ((opens == NPC_OPENS_SHOP || opens == NPC_OPENS_STABLE || opens == NPC_OPENS_ARMORY ||
         opens == NPC_OPENS_SALON) && gLevel.info && Rep_TownLevel(gLevel.info - gLevels) &&
        Rep_Bad(Rep_Here()) >= REP_BAD_HATED) {             // (a trader out in the fields deals with anybody)
        char b[56];                                         // a town that hates you won't trade: they talk
        snprintf(b, sizeof b, "%s won't trade with you", gNpcs[npc].name);
        Ui_Toast(b, TC_RED);
        opens = NPC_OPENS_TALK;
    }
    if (opens == NPC_OPENS_STABLE) {                        // a Mount Store (ui_stable.c)
        Ui_PushPage(&gPageStable);
        return;
    }
    if (opens == NPC_OPENS_SHOP) {                          // a shopkeeper: their own shop in this town
        int shop = gLevel.info ? Shop_ForNpc(npc, gLevel.info - gLevels) : -1;
        if (shop >= 0) {
            Shop_SetOpen(shop);
            Ui_PushPage(&gPageShop);
            return;
        }
        opens = NPC_OPENS_TALK;
    }
    Ui_PushPage(opens == NPC_OPENS_MAIL ? &gPageMail : opens == NPC_OPENS_ARMORY ? &gPageArmory :
                opens == NPC_OPENS_STORAGE ? &gPageStorage : opens == NPC_OPENS_SALON ? &gPageSalon : &gPageTalk);
}

// (Mischief Night's eggs) the NPC in reach says one given line in their bubble, whatever they usually open
const char *gTalkOnce;
bool Npc_SayOnce(const char *line)
{
    if (sNear < 0 || sTalk >= 0 || !line)
        return false;
    const UiPageDef *pg = Ui_CurrentPage();
    if (pg && Ui_IsPushed() && !pg->ownKeys)
        Ui_GoHome();
    pg = Ui_CurrentPage();
    if (pg && (pg->ownKeys || Ui_IsPushed()))
        return false;
    sTalk = sNear;
    gTalkOnce = line;
    Ui_PushPage(&gPageTalk);
    return true;
}

bool Npc_SayObject(const char *name, const char *text)
{
    if (sTalk >= 0 || !text)
        return false;
    const UiPageDef *pg = Ui_CurrentPage();
    if (pg && Ui_IsPushed() && !pg->ownKeys)
        Ui_GoHome();
    pg = Ui_CurrentPage();
    if (pg && (pg->ownKeys || Ui_IsPushed()))
        return false;
    sObject.name = name;
    sTalk = TALK_OBJECT;
    gTalkOnce = text;
    Ui_PushPage(&gPageTalk);
    return true;
}

void Npc_EndTalk(void)
{
    if (sTalk >= 0)
        Player_TalkGrace();         // no hits for a moment: step away from the monsters by the NPC
    sTalk = -1;
    Ui_HeaderDirty();
}

bool Npc_Talking(void) { return sTalk >= 0; }
int Npc_Count(void) { return sCount; }
bool Npc_Prop(int i) { return i >= 0 && i < (int)sCount && gNpcs[sNpc[i].place->npc].opens == NPC_OPENS_PROP; }
bool Npc_HereNamed(const char *name)
{
    for (u32 i = 0; i < sCount; i++)
        if (!strcmp(gNpcs[sNpc[i].place->npc].name, name))
            return true;
    return false;
}
// an NPC's art covers x, give or take r px (a briefing's companion walks up on the other side: town NPCs
// 5-10 draw over the follower's sprite)
bool Npc_StandsNear(s32 x, s32 r)
{
    for (u32 i = 0; i < sCount; i++) {
        s32 l, t, rr, b;
        Npc_ArtBox((int)i, &l, &t, &rr, &b);
        if (x + r >= l && x - r <= rr)
            return true;
    }
    return false;
}
u16 *Npc_CueGfx(void) { return sCueGfx; }
void Npc_Pos(int i, s32 *x, s32 *y) { *x = sNpc[i].place->x; *y = sNpc[i].place->y; }

void Npc_ArtBox(int i, s32 *l, s32 *t, s32 *r, s32 *b)
{
    const NpcInst *n = &sNpc[i];
    s32 x0 = n->place->x - n->hdr.originX, y0 = n->place->y - n->hdr.originY;
    *l = x0 + n->artL;
    *r = x0 + n->artR;
    *t = y0 + n->artTop;
    *b = n->place->y;
}

int Npc_Mark(int i)
{
    u8 mode;
    if (i < 0 || i >= sCount || Quest_ForNpc(sNpc[i].place->npc, &mode) < 0 || mode == QNPC_PROGRESS)
        return -1;
    return mode == QNPC_TURNIN;
}
const NpcData *Npc_TalkData(void)
{
    if (sTalk == TALK_VISION)
        return &gNpcs[sVision];
    if (sTalk == TALK_OBJECT)
        return &sObject;
    return sTalk >= 0 ? &gNpcs[sNpc[sTalk].place->npc] : NULL;
}

void Npc_StartVision(int npc)
{
    if (sTalk >= 0 || npc < 0 || npc >= NPC_COUNT)
        return;
    sVision = (s16)npc;
    sTalk = TALK_VISION;
    Ui_PushPage(&gPageTalk);
}

// ---------------------------------------------------------------- scene staging (scene.c)

int Npc_StageIndex(int npc)
{
    for (int i = 0; i < sCount - sActorN; i++)
        if (sNpc[i].place->npc == npc)
            return i;
    return -1;
}

int Npc_ActorIndex(int slot) { return slot >= 0 && slot < NPC_ACTOR_MAX ? sActorInst[slot] : -1; }

void Npc_StageWalk(int i, int dx)
{
    if (i >= 0 && i < sCount)
        sStageTo[i] = (s16)(sStageTo[i] + dx);
}

static s32 HeroDx(int i) { return FX_INT(gPlayer.body.x) - sNpc[i].place->x - sStageDx[i]; }

void Npc_StageStep(int i, int px)
{
    if (i < 0 || i >= sCount)
        return;
    s32 d = HeroDx(i), dir = d < 0 ? -1 : 1, gap = (d < 0 ? -d : d) - 34;   // (20 put him in the hero)
    if (px > 0 && px > gap)                         // (not through the hero; backing away: always)
        px = gap > 0 ? gap : 0;
    sStageFace[i] = (s8)(dir > 0 ? 1 : 0);
    sStageBack[i] = px < 0;
    sStageTo[i] = (s16)(sStageDx[i] + dir * px);
}

void Npc_StageLeave(int i, int px)
{
    if (i >= 0 && i < sCount)
        sStageTo[i] = (s16)(sStageDx[i] + (HeroDx(i) < 0 ? px : -px));
}

// Just past the screen's edge on that side of the hero, wherever the camera stops at the map's ends
static s16 EdgeDxAt(int i, int dir, s32 hx)
{
    s32 w = gLevel.pixelW, x;
    if (dir < 0) {
        x = hx - 170 < w - 256 - 40 ? hx - 170 : w - 256 - 40;
        if (x < -40)
            x = -40;
    } else {
        x = hx + 170 > 256 + 40 ? hx + 170 : 256 + 40;
        if (x > w + 40)
            x = w + 40;
    }
    return (s16)(x - sNpc[i].place->x);
}

static s16 EdgeDx(int i, int dir) { return EdgeDxAt(i, dir, FX_INT(gPlayer.body.x)); }

void Npc_StageAway(int i, int dir, s32 hx)
{
    if (i < 0 || i >= sCount || sStageHide[i])
        return;
    sStageBack[i] = false;
    sStageRun[i] = 1;
    sStageTo[i] = EdgeDxAt(i, dir, hx);
    sStageGone[i] = true;
}

void Npc_StageBack(int i, int dir)
{
    if (i < 0 || i >= sCount)
        return;
    sStageHide[i] = sStageGone[i] = sStageBack[i] = false;
    sStageRun[i] = 1;
    sStageTo[i] = 0;
    sStageDx[i] = EdgeDx(i, dir);
    sSubQ[i] = 0;
    for (int k = 0; k < 34; k++)
        StageGround(i);
}

void Npc_StageExit(int i, int dir)
{
    if (i < 0 || i >= sCount || sStageHide[i])
        return;
    sStageBack[i] = false;
    sStageTo[i] = EdgeDx(i, dir ? dir : HeroDx(i) < 0 ? 1 : -1);
    sStageGone[i] = true;
}

void Npc_StageEnter(int i)
{
    if (i < 0 || i >= sCount)
        return;
    sStageTo[i] = 0;
    sStageDx[i] = EdgeDx(i, HeroDx(i) < 0 ? 1 : -1);
    sSubQ[i] = 0;
    sStageRun[i] = 0;
    for (int k = 0; k < 34; k++)                    // on the ground from the first frame: on a hill they rose out of it
        StageGround(i);
}

void Npc_StageClimb(int i, int px)
{
    if (i >= 0 && i < sCount)
        sClimbTo[i] = (s16)px;
}

void Npc_StageFall(int i, int side, int px)
{
    if (i < 0 || i >= sCount)
        return;
    sTipSide[i] = (s8)side;
    sTipFlat[i] = side != 0;
    sDropTo[i] = (s16)px;
    sTipV[i] = 0;
    sFallHits[i] = 0;
}

void Npc_StageHome(int i)
{
    if (i < 0 || i >= sCount)
        return;
    sStageHide[i] = sStageGone[i] = sStageBack[i] = false;
    sStageTo[i] = 0;
}

void Npc_StageSettle(void)                          // whoever still walks is there
{
    for (int i = 0; i < sCount; i++)                // (a climb or a fall is played to its end)
        for (int k = 0; k < 2000 && ClimbFall(i); k++) {}
    for (int i = 0; i < sCount; i++)
        if (sStageDx[i] != sStageTo[i] || sSubQ[i]) {   // (the others keep their height: up a ladder, say)
            sStageDx[i] = sStageTo[i];
            sSubQ[i] = 0;
            for (int k = 0; k < 34; k++)
                StageGround(i);
        }
}

bool Npc_StageBusy(void)
{
    for (int i = 0; i < sCount; i++)
        if (sStageDx[i] != sStageTo[i] || sSubQ[i] || sClimbTo[i] || sTipSide[i] || sDropTo[i])
            return true;
    return false;
}

void Npc_StageFace(int i, int dir)                  // -1 left, 1 right, 0 towards the hero
{
    if (i < 0 || i >= sCount)
        return;
    if (!dir)
        dir = HeroRightOf(i, (s8)i == sPaceI ? sPaceDx : sStageDx[i]) ? 1 : -1;
    sStageFace[i] = (s8)(dir > 0 ? 1 : 0);
}

void Npc_StageHide(int i, bool hide)
{
    if (i >= 0 && i < sCount)
        sStageHide[i] = hide;
}

bool Npc_StageHidden(int i) { return i >= 0 && i < sCount && sStageHide[i]; }

bool Npc_StagePos(int i, s32 *x, s32 *y)
{
    if (i < 0 || i >= sCount)
        return false;
    *x = sNpc[i].place->x + sStageDx[i];
    *y = sNpc[i].place->y + sStageDy[i];
    return true;
}

void Npc_Emote(int i, char ch, int frames)
{
    BakePin(sEmoteGfx, ch == '.' ? ' ' : ch, true);
    if (ch == '.') {                                // "...": three dots baked over the blank pin
        for (int d = 0; d < 3; d++) {
            int x = 5 + d * 3, y = 6;
            u16 *w = &sEmoteGfx[(x / 8) * 16 + y * 2 + (x % 8) / 4];
            int sh = ((x % 8) % 4) * 4;
            *w = (u16)((*w & ~(0xFF << sh)) | (0x44 << sh));   // two px of the pin's ink colour (4)
        }
    }
    sEmoteI = (s8)i;
    sEmoteLeft = (u8)(frames > 255 ? 255 : frames);
}

int Npc_ActorOn(int slot, int look, s32 x, s32 y)
{
    if (slot < 0 || slot >= NPC_ACTOR_MAX || look < 0 || look >= NPC_COUNT)
        return -1;
    y = ActorFloor(x, y);
    sActorPlace[slot] = (NpcPlace){ .npc = (u16)look, .x = (s16)x, .y = (s16)y, .flagIf = 0xFF, .flagNot = 0xFF };
    sActorOn[slot] = true;
    if (sActorInst[slot] >= 0)                      // already on: a new look in the same slot
        return Npc_ActorLook(slot, look);
    u8 cap = gLevel.info ? NpcCap(gLevel.info) : NPC_MAX_FIELD;
    if (sCount >= cap || !Npc_StageRoom() || !Load(&sNpc[sCount], &sActorPlace[slot])) {
        Log("scene: no room for an actor (%s)", gNpcs[look].name);
        sActorOn[slot] = false;
        return -1;
    }
    sStageDx[sCount] = sStageTo[sCount] = 0;
    sSubQ[sCount] = sVelQ[sCount] = sGaitAmp[sCount] = 0;
    sStageFace[sCount] = -1;
    sStageHide[sCount] = sStageBack[sCount] = sStageGone[sCount] = false;
    sStageDy[sCount] = 0;
    sActorInst[slot] = (s8)sCount++;
    sActorN++;
    return sActorInst[slot];
}

int Npc_ActorLook(int slot, int look)
{
    int i = Npc_ActorIndex(slot);
    if (i < 0 || look < 0 || look >= NPC_COUNT)
        return i;
    sActorPlace[slot].npc = (u16)look;
    Unload(&sNpc[i]);
    if (!Load(&sNpc[i], &sActorPlace[slot]))
        Log("scene: actor look %s didn't load", gNpcs[look].name);
    return i;
}

void Npc_ActorsOff(void)
{
    bool any = sGaveRoom;
    sGaveRoom = false;
    for (int a = 0; a < NPC_ACTOR_MAX; a++) {
        any |= sActorOn[a];
        sActorOn[a] = false;
    }
    sEmoteI = -2;
    if (any && sLevelId < LEVEL_COUNT)
        Npc_LoadMap(sLevelId);                      // (the actors gone, everyone home)
    else {
        memset(sStageDx, 0, sizeof sStageDx);
        memset(sStageTo, 0, sizeof sStageTo);
        memset(sStageFace, -1, sizeof sStageFace);
        memset(sStageHide, 0, sizeof sStageHide);
        GaitReset();
    }
}
