#include "dmgnum.h"
#include <string.h>
#include "gfx.h"
#include "lootfeed.h"
#include "gen/assets.h"
#define SIGN_W 7

// one sprite per number: the digits are composed into a 64x32 canvas when the number spawns (only
// its top 8 rows are used), instead of one 8x8 sprite per digit.
// 12 numbers: OAM 0..5 and 11..16 (gfx.h). Placement keeps sources apart (QA: two neighbouring mobs'
// "296" and "40" read as "29640"): a source's multi-hit numbers stack in one column, and a number slides sideways
// (or up) out of another source's number. Stacks stop below the HUD and the minimap.
#define MAX_NUMS     DMG_NUMS
#define MAX_CHARS    6
#define LIFETIME     54
#define BLINK_FROM   42
#define CHAR_ADVANCE 6
#define CHAR_M 10
#define CHAR_I 11
#define CHAR_S 12
#define CHAR_K 13          // 123K, 1.23M, 12.3M
#define CHAR_DOT 14
#define CANVAS_W     64
#define CANVAS_BYTES (CANVAS_W * 32 / 2)
#define ROW          9      // a stacked number sits this far above the one below it
#define CROWD_AGE    40     // younger numbers hold their spot against new ones
#define GAP          6      // px between two sources' numbers, so they never read as one
#define MAX_SHIFT    30     // how far a number may slide sideways out of a neighbour's way
#define CEIL_Y       16     // screen rows above this belong to the HUD's top row
#define CEIL_MM_Y    50     // ... and, left of MM_RIGHT, to the minimap
#define MM_RIGHT     92
#define HEADROOM     10     // a new number starts at least this far below the ceiling
#define POP_FRAMES   6      // a crit pops in: 1.5x -> 1x over these frames
#define DMG_AFFINE   24     // matrices 24..29, one per pop frame (feel.h: mobs 0-17, player 20, mount 21; enchfx 22)
#define DOT_PAIR     80     // frames: a DoT's next tick (one second later) pairs with the held one within this
#define DOT_RECS     8

// the recoloured styles: font style, and the palette indices drawn for its highlight / fill (2 / 3 in font 0)
static const u8 kFont[DMG_STYLE_COUNT] = { 0, 1, 2, 3, 4, 0, 0, 0, 0, 3 };
static const u8 kHi[DMG_STYLE_COUNT]   = { 0, 0, 0, 0, 0, 5, 3, 10, 7, 0 };
static const u8 kFill[DMG_STYLE_COUNT] = { 0, 0, 0, 0, 0, 12, 13, 14, 15, 0 };
// palette 12..15 (unused by the packed font): bleed dark red, burn ember, spore olive, poison violet. Highlights
// borrowed: bleed the crit red, burn the hit orange, spores the heal's pale green, poison the taken purple.
static const u16 kDotPal[4] = { RGB15(17, 2, 4), RGB15(29, 10, 1), RGB15(21, 24, 3), RGB15(13, 4, 22) };

typedef struct {
    bool active;
    u8 style, len, age, src;
    s8 sign;             // +1 a small arrow up after it (weak to it), -1 down (resists it)
    s32 x, yFx;          // centre x (px), top y (24.8)
} DmgNum;

typedef struct {         // a DoT channel's last tick: shown, or held to be summed with the next one
    u8 src, style;       // src 0 = free
    bool held;
    u16 t;
    s32 value, x, y;
} DotRec;

static DmgNum sNums[MAX_NUMS];
static u16 *sGfx[MAX_NUMS];         // each number's canvas in sprite VRAM
static u8 sNext;
static DotRec sDot[DOT_RECS];
static u16 sFrame;

static inline int OamId(int i) { return i < 6 ? OAM_DMG_FIRST + i : OAM_DMG2_FIRST + i - 6; }
static inline s32 Width(int len) { return len * CHAR_ADVANCE + 1; }
static inline s32 WidthOf(const DmgNum *n) { return Width(n->len) + (n->sign ? SIGN_W : 0); }
// the top of the free area over screen columns left..right: below the HUD row, the minimap and (beta
// B33) the loot feed's lines while it shows
static s32 CeilAt(s32 screenLeft, s32 screenRight)
{
    s32 c = screenLeft < MM_RIGHT ? CEIL_MM_Y : CEIL_Y, fl, fb;
    if (LootFeed_Box(&fl, &fb) && screenRight > fl && fb > c)
        c = fb;
    return c;
}
static inline bool IsDot(u8 style) { return style >= DMG_BLEED && style <= DMG_POISON; }

void DmgNum_Init(void)
{
    dmaCopy(gDmgFontPal, SPRITE_PALETTE + SPRITE_PAL_DMG * 16, sizeof(gDmgFontPal));
    for (int i = 0; i < 4; i++)
        SPRITE_PALETTE[SPRITE_PAL_DMG * 16 + 12 + i] = kDotPal[i];
    static u8 blank[CANVAS_BYTES] ALIGN(4);
    DC_FlushRange(blank, sizeof blank);
    for (int i = 0; i < MAX_NUMS; i++) {
        sGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_64x32, SpriteColorFormat_16Color);
        dmaCopy(blank, sGfx[i], sizeof blank);
    }
}

// the digits into the canvas' first tile row (tiles 0..7: 8x8 4bpp, 4 bytes a row); later glyphs overlap the
// earlier ones by 2 px and only their inked pixels land
static void Arrow(u8 *row, int x0, s8 sign)     // 5 wide, dark edge; green up, red down
{
    static const u8 kUp[8] = { 0x08, 0x1C, 0x3E, 0x7F, 0x1C, 0x1C, 0x1C, 0 };
    for (int y = 0; y < 7; y++)
        for (int x = 0; x < 7; x++) {
            u8 bits = kUp[sign > 0 ? y : 6 - y], in = y > 0 && y < 6 ? kUp[sign > 0 ? y : 6 - y] : 0;
            if (!(bits >> x & 1))
                continue;
            bool edge = !in || !(in >> (x + 1) & 1) || !x || !(in >> (x - 1) & 1);
            int cx = x0 + x;
            if (cx >= CANVAS_W)
                continue;
            u8 v = edge ? 1 : sign > 0 ? 11 : 5, *b = &row[(cx >> 3) * 32 + y * 4 + ((cx & 7) >> 1)];
            *b = (cx & 1) ? (u8)((*b & 0x0F) | (v << 4)) : (u8)((*b & 0xF0) | v);
        }
}

static void Compose(int slot, const u8 *chars, int len, int style, s8 sign)
{
    static u8 row[8 * 32] ALIGN(4);
    memset(row, 0, sizeof row);
    u8 hi = kHi[style], fill = kFill[style];
    for (int c = 0; c < len; c++) {
        const u8 *g = (const u8 *)gDmgFontTiles + (kFont[style] * DMG_FONT_CHARS + chars[c]) * 32;
        int x0 = c * CHAR_ADVANCE;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                u8 v = (g[y * 4 + (x >> 1)] >> ((x & 1) * 4)) & 15;
                int cx = x0 + x;
                if (!v || cx >= CANVAS_W)
                    continue;
                if (hi)
                    v = v == 2 ? hi : v == 3 ? fill : v;
                u8 *b = &row[(cx >> 3) * 32 + y * 4 + ((cx & 7) >> 1)];
                *b = (cx & 1) ? (u8)((*b & 0x0F) | (v << 4)) : (u8)((*b & 0xF0) | v);
            }
    }
    if (sign)
        Arrow(row, len * CHAR_ADVANCE + 1, sign);
    DC_FlushRange(row, sizeof row);
    dmaCopy(row, sGfx[slot], sizeof row);
}

static bool SameSource(const DmgNum *o, u8 src, s32 worldX)
{
    if (src && o->src)
        return o->src == src;
    return abs_s32(o->x - worldX) < 12;         // unknown source (the hero, old callers): by position
}

// o's lane would run into a number at top y: overlapping now, or soon (a new number pops up faster than an
// older one drifts, so it catches up from below by up to ~8 px)
static bool Crowds(const DmgNum *o, s32 y)
{
    s32 d = y - FX_INT(o->yFx);
    return d > -ROW && d < ROW + (o->age < 12 ? o->age : 12) * 2 / 3;
}

// where n goes: on top of its own source's column, clear of other sources' numbers
static void Place(DmgNum *n, s32 worldX, s32 worldY, s32 *outX, s32 *outY)
{
    s32 w = WidthOf(n), x = worldX, y = worldY;
    s32 lo = gCamera.x + w / 2 + 1, hi = gCamera.x + SCREEN_WIDTH - (w - w / 2) - 1;   // on screen (beta B32)
    for (int pass = 0; pass < 2 * MAX_NUMS; pass++) {
        const DmgNum *hit = NULL;
        bool same = false;
        for (int i = 0; i < MAX_NUMS && !hit; i++) {
            const DmgNum *o = &sNums[i];
            if (o == n || !o->active || o->age >= CROWD_AGE || !Crowds(o, y))
                continue;
            if (SameSource(o, n->src, worldX))
                hit = o, same = true;
            else if (abs_s32(x - o->x) < (w + WidthOf(o)) / 2 + GAP)
                hit = o;
        }
        if (!hit)
            break;
        s32 oy = FX_INT(hit->yFx);
        if (same) {                             // multi-hit: the next line on top, in the same column
            x = hit->x;
            y = oy - ROW;
            continue;
        }
        s32 need = (w + WidthOf(hit)) / 2 + GAP;
        s32 dir = x > hit->x ? 1 : x < hit->x ? -1 : (n->src & 1) ? 1 : -1;
        s32 a = hit->x + dir * need, b = hit->x - dir * need;
        if (abs_s32(a - worldX) <= MAX_SHIFT && a >= lo && a <= hi)
            x = a;
        else if (abs_s32(b - worldX) <= MAX_SHIFT && b >= lo && b <= hi)
            x = b;
        else
            y = oy - ROW;                       // boxed in: a row above it
    }
    *outX = x;
    *outY = y;
}

static void Show(u8 src, s32 worldX, s32 worldY, s32 value, u8 style)
{
    s8 sign = style & DMG_WEAK ? 1 : style & DMG_RESIST ? -1 : 0;
    style &= (u8)~(DMG_WEAK | DMG_RESIST);
    if (style >= DMG_STYLE_COUNT)
        style = DMG_NORMAL;
    int slot = sNext;
    for (int i = 0; i < MAX_NUMS; i++)        // a free slot, else recycle the oldest
        if (!sNums[(sNext + i) % MAX_NUMS].active) {
            slot = (sNext + i) % MAX_NUMS;
            break;
        }
    DmgNum *n = &sNums[slot];
    sNext = (u8)((slot + 1) % MAX_NUMS);
    *n = (DmgNum){ .style = style, .src = src, .sign = sign };
    u8 chars[MAX_CHARS];
    if (style == DMG_MISS) {
        const u8 miss[4] = { CHAR_M, CHAR_I, CHAR_S, CHAR_S };
        for (int i = 0; i < 4; i++) chars[i] = miss[i];
        n->len = 4;
    } else {
        char buf[MAX_CHARS];
        u32 v = value < 0 ? 0 : (u32)value;
        u8 len = 0, unit = 0, dec = 0;              // unit: the letter after it; dec: digits after the point
        if (v >= 100000000)     { v /= 1000000; unit = CHAR_M; }
        else if (v >= 10000000) { v /= 100000; unit = CHAR_M; dec = 1; }
        else if (v >= 1000000)  { v /= 10000; unit = CHAR_M; dec = 2; }
        else if (v >= 100000)   { v /= 1000; unit = CHAR_K; }
        if (unit)
            buf[len++] = (char)unit;
        for (u8 d = 0; (v || !d) && len < MAX_CHARS; d++) {
            if (dec && d == dec)
                buf[len++] = CHAR_DOT;
            buf[len++] = (char)(v % 10);
            v /= 10;
        }
        for (u8 i = 0; i < len; i++) chars[i] = (u8)buf[len - 1 - i];
        n->len = len;
    }
    Compose(slot, chars, n->len, style, sign);
    // a number starts below the HUD / minimap (a flier at the top of the screen: over its body instead)
    // (beta B32) and whole on screen: a mob at the edge doesn't cut its numbers in half
    s32 w = WidthOf(n), lo = gCamera.x + w / 2 + 1, hi = gCamera.x + SCREEN_WIDTH - (w - w / 2) - 1;
    worldX = worldX < lo ? lo : worldX > hi ? hi : worldX;
    s32 ceil = CeilAt(worldX - w / 2 - gCamera.x, worldX + w - w / 2 - gCamera.x) + HEADROOM + gCamera.y;
    if (worldY < ceil)
        worldY = ceil;
    s32 x, y;
    Place(n, worldX, worldY, &x, &y);
    // a stack that would climb into the HUD / minimap starts again at the bottom: the old column's numbers in the
    // way go now, the rest blink out
    if (y < ceil) {
        for (int i = 0; i < MAX_NUMS; i++) {
            DmgNum *o = &sNums[i];
            if (o == n || !o->active || !SameSource(o, src, worldX) || o->age >= CROWD_AGE)
                continue;
            if (Crowds(o, worldY))
                o->active = false;
            else
                o->age = BLINK_FROM;            // (>= CROWD_AGE: no longer in the way)
        }
        Place(n, worldX, worldY, &x, &y);
    }
    if (y < ceil)
        y = ceil;
    n->x = x < lo ? lo : x > hi ? hi : x;
    n->yFx = FX_FROM(y);
    n->active = true;
}

static void DotShow(DotRec *r)
{
    if (r->src && r->held)
        Show(r->src, r->x, r->y, r->value, r->style);
    r->src = 0;
}

void DmgNum_SpawnFrom(u8 src, s32 worldX, s32 worldY, s32 value, u8 style)
{
    if (src && IsDot(style)) {      // DoT ticks: the first one, then every two summed (fewer, readable numbers)
        DotRec *r = NULL, *spare = NULL;
        for (int i = 0; i < DOT_RECS; i++) {
            DotRec *d = &sDot[i];
            if (d->src == src && d->style == style)
                r = d;
            else if (!spare || !d->src || (spare->src && (u16)(sFrame - d->t) > (u16)(sFrame - spare->t)))
                spare = d;
        }
        if (r && (u16)(sFrame - r->t) <= DOT_PAIR) {
            r->t = sFrame;
            if (!r->held) {
                r->held = true;
                r->value = value;
                r->x = worldX;
                r->y = worldY;
                return;
            }
            r->held = false;
            value += r->value;
        } else {
            if (r)
                DotShow(r);
            else
                DotShow(r = spare);
            *r = (DotRec){ .src = src, .style = style, .t = sFrame };
        }
    }
    Show(src, worldX, worldY, value, style);
}

void DmgNum_Spawn(s32 worldX, s32 worldY, s32 value, u8 style)
{
    DmgNum_SpawnFrom(0, worldX, worldY, value, style);
}

void DmgNum_Flush(u8 src)
{
    for (int i = 0; i < DOT_RECS; i++)
        if (sDot[i].src == src)
            DotShow(&sDot[i]);
}

void DmgNum_Update(void)
{
    sFrame++;
    for (int i = 0; i < DOT_RECS; i++)          // a DoT ran out on a held tick: show it
        if (sDot[i].src && (u16)(sFrame - sDot[i].t) > DOT_PAIR)
            DotShow(&sDot[i]);
    for (int i = 0; i < MAX_NUMS; i++) {
        DmgNum *n = &sNums[i];
        if (!n->active)
            continue;
        n->yFx -= n->age < 12 ? FX(0.9) : FX(0.25);   // pop up, then drift
        if (++n->age >= LIFETIME)
            n->active = false;
    }
}

void DmgNum_Draw(void)
{
    for (int i = 0; i < MAX_NUMS; i++) {
        DmgNum *n = &sNums[i];
        int id = OamId(i);
        if (!n->active) {
            Gfx_Hide(id);
            continue;
        }
        s32 w = WidthOf(n), sx, sy;
        bool vis = Gfx_ToScreen(n->x - w / 2, FX_INT(n->yFx), CANVAS_W, 8, &sx, &sy);
        s32 ceil = CeilAt(sx, sx + w);
        if (sy < ceil - 4)                      // drifted into the HUD / minimap: gone
            n->active = false;
        if (!n->active || !vis || ((n->age >= BLINK_FROM || sy < ceil) && (n->age & 2))) {
            Gfx_Hide(id);
            continue;
        }
        if (n->style == DMG_CRIT && n->age < POP_FRAMES) {
            // the pop: scaled about the text's centre, which stays put (double-size box, 128x64)
            int m = DMG_AFFINE + n->age;
            s32 s = 256 + (POP_FRAMES - n->age) * 128 / POP_FRAMES, inv = (1 << 16) / s, tx = w / 2;
            oamRotateScale(&oamMain, m, 0, inv, inv);
            oamSet(&oamMain, id, sx + tx - 64 - s * (tx - 32) / 256, sy + 4 - 32 + 12 * s / 256, SPRITE_PRIO_OVER,
                   SPRITE_PAL_DMG, SpriteSize_64x32, SpriteColorFormat_16Color, sGfx[i], m, true,
                   false, false, false, false);
            continue;
        }
        oamSet(&oamMain, id, sx, sy, SPRITE_PRIO_OVER, SPRITE_PAL_DMG, SpriteSize_64x32,
               SpriteColorFormat_16Color, sGfx[i], -1, false, false, false, false, false);
    }
}

static int NumAt(int oamId)
{
    for (int i = 0; i < MAX_NUMS; i++)
        if (OamId(i) == oamId)
            return sNums[i].active ? i : -1;
    return -1;
}

bool DmgNum_AgeAt(int oamId, u8 *age)
{
    int i = NumAt(oamId);
    if (i < 0)
        return false;
    *age = sNums[i].age;
    return true;
}

void DmgNum_DropAt(int oamId)
{
    int i = NumAt(oamId);
    if (i >= 0)
        sNums[i].active = false;
}
