// Name plates under NPCs and monsters (nametag.h).
#include <stdio.h>
#include <string.h>

#include "nametag.h"
#include "death.h"
#include "fixed.h"
#include "gfx.h"
#include "level.h"
#include "mob.h"
#include "npc.h"
#include "player.h"
#include "portal.h"
#include "scene.h"
#include "shop.h"
#include "text.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define TAG_W     64
#define TAG_H     32
#define NPC_TAGS  10
#define MOB_TAGS  2
#define MOB_SHOW  (60 * 3)              // as long as its HP bar (mobbar.c SHOW_TICKS)
#define INK_PLATE 15                    // effects palette (tools/make_fx.py PAL): dark plate
#define INK_WHITE 1
#define INK_NPC   3                     // gold: MapleStory's yellow NPC names
#define INK_RED   5
#define INK_ORANGE 4
#define INK_GREEN 7
#define OAM_MOBTAG 21                   // 21..22 (fields: the NPCs' plates use 17..20)

static u16 *sGfx[NPC_TAGS + MOB_TAGS];
static u8 sBuf[TAG_W * TAG_H / 2] ALIGN(4);
static const NpcPlace *sNpcFor[NPC_TAGS];      // the NPC each plate shows (NULL = none)
static s8 sMob[MOB_TAGS] = { -1, -1 };
static u16 sMobT[MOB_TAGS];
static u32 sMobKey[MOB_TAGS];                  // species | level << 16 | colour << 24 as rendered
static u8 sW[NPC_TAGS], sH[NPC_TAGS];          // each NPC plate's size as rendered (for the stagger)
static u8 sLastW, sLastH;
static u8 sMobW[MOB_TAGS], sMobH[MOB_TAGS];    // each monster plate's size as rendered (portal labels step aside)

static int NpcOam(int i) { return i < 6 ? 17 + i : OAM_MOBBAR_FIRST + (i - 6); }   // 30.. only in towns

static void Px(int x, int y, u8 c, bool over)
{
    if (x < 0 || x >= TAG_W || y < 0 || y >= TAG_H)
        return;
    int tile = (y >> 3) * (TAG_W / 8) + (x >> 3), i = tile * 32 + ((y & 7) * 8 + (x & 7)) / 2;
    u8 cur = (x & 1) ? sBuf[i] >> 4 : sBuf[i] & 15;
    if (!over && cur)
        return;
    sBuf[i] = (x & 1) ? (u8)((sBuf[i] & 0x0F) | (c << 4)) : (u8)((sBuf[i] & 0xF0) | c);
}

static int SmallW(const char *s, int n)
{
    int w = 0;
    for (int i = 0; i < n && s[i]; i++)
        w += gFontSmallAdvance[Text_GlyphIndex((u8)s[i])];
    return w;
}

// (icons in the names for small merchants, people / quest givers and general stores) drawn into the
// plate before the name, so they cost no sprite. A digit is an effects palette colour in hex, '.' the plate.
enum { ICON_NONE, ICON_TALK, ICON_PEDDLER, ICON_STORE, ICON_ARMOR, ICON_COUNT };
#define ICON_W     7
#define ICON_ROOM  (ICON_W + 1)
#define STORE_MIN  15                   // this many lines make a keeper's shop a store, flagged general or not
static const char *const ICONS[ICON_COUNT][ICON_W] = {
    [ICON_TALK]    = { ".11111.", "1111111", "1e1e1e1", "1111111", ".11111.", ".11....", ".1....." },
    [ICON_PEDDLER] = { ".33333.", "3222224", "3224224", "3224224", "3224224", "3222224", ".44444." },
    [ICON_STORE]   = { "5511551", "5511551", "5511551", ".5.1.5.", "4.....4", "4444444", "4444444" },
    [ICON_ARMOR]   = { "ddddddd", "dee1eed", "dee1eed", "d11111d", "dee1eed", ".de1ed.", "..ddd.." },
};

static int IconFor(const NpcPlace *p)
{
    const NpcData *d = &gNpcs[p->npc];
    if (d->opens == NPC_OPENS_ARMORY)
        return ICON_ARMOR;
    int shop = gLevel.info ? Shop_ForNpc(p->npc, gLevel.info - gLevels) : -1;
    if (shop >= 0)
        return gShops[shop].general || (gShops[shop].count >= STORE_MIN && !gShops[shop].currency) ? ICON_STORE : ICON_PEDDLER;
    return ICON_TALK;
}

static void Line(const char *s, int n, int y, u8 ink, int left)
{
    int x = (TAG_W + left - SmallW(s, n)) / 2;          // (left: the icon's room at the plate's left)
    if (x < 1)
        x = 1;
    for (int i = 0; i < n && s[i]; i++) {
        int g = Text_GlyphIndex((u8)s[i]);
        for (int r = 0; r < FONT_SMALL_CELL_H; r++)
            for (int b = 0; b < 8; b++)
                if ((gFontSmallRows[g * FONT_SMALL_CELL_H + r] << b) & 0x80)
                    Px(x + b, y + r, ink, true);
        x += gFontSmallAdvance[g];
    }
}

// a name (split in two at the space nearest its middle when it's wider than the plate) and an optional second line
static void Render(u16 *gfx, const char *name, u8 ink, const char *sub, u8 subInk, int icon)
{
    memset(sBuf, 0, sizeof sBuf);
    int n = (int)strlen(name), cut = -1, room = icon ? ICON_ROOM : 0;
    if (SmallW(name, n) + room > TAG_W - 6) {
        for (int i = 0; i < n; i++)
            if (name[i] == ' ' && (cut < 0 || abs_s32(i - n / 2) < abs_s32(cut - n / 2)))
                cut = i;
    }
    const char *l[3];
    int ln[3], k = 0;
    if (cut > 0) {
        l[k] = name; ln[k++] = cut;
        l[k] = name + cut + 1; ln[k++] = n - cut - 1;
    } else {
        l[k] = name; ln[k++] = n;
    }
    if (icon && k == 2 && SmallW(l[1], ln[1]) + room > TAG_W && !sub)   // ("Iver, the / Company's / Surgeon")
        for (int i = ln[1] - 1; i > 0; i--)
            if (l[1][i] == ' ') {
                l[2] = l[1] + i + 1; ln[2] = ln[1] - i - 1;
                ln[1] = i;
                k = 3;
                break;
            }
    int nameLines = k;
    if (sub) {
        l[k] = sub; ln[k++] = (int)strlen(sub);
    }
    int w = 0;
    for (int i = 0; i < k; i++) {
        int lw = SmallW(l[i], ln[i]) + room;
        if (lw > w)
            w = lw;
    }
    w += 6;
    if (w > TAG_W)
        w = TAG_W;
    int lh = FONT_SMALL_CELL_H + 1, ph = k * lh + 2;
    int x0 = (TAG_W - w) / 2;
    for (int y = 0; y < ph; y++)                         // the plate, its corners cut
        for (int x = x0; x < x0 + w; x++)
            if (!((y == 0 || y == ph - 1) && (x == x0 || x == x0 + w - 1)))
                Px(x, y, INK_PLATE, true);
    for (int i = 0; i < k; i++)
        Line(l[i], ln[i], 1 + i * lh, i < nameLines ? ink : subInk, room);
    for (int r = 0; icon && r < ICON_W; r++)             // always the plate's top left corner
        for (int b = 0; b < ICON_W; b++) {
            char c = ICONS[icon][r][b];
            if (c != '.')
                Px(x0 + (w < TAG_W ? 2 : 0) + b, 1 + r, (u8)(c <= '9' ? c - '0' : c - 'a' + 10), true);
        }
    DC_FlushRange(sBuf, sizeof sBuf);
    dmaCopy(sBuf, gfx, sizeof sBuf);
    sLastW = (u8)w;
    sLastH = (u8)ph;
}

static u16 *Gfx(int slot)
{
    if (!sGfx[slot])
        sGfx[slot] = oamAllocateGfx(&oamMain, SpriteSize_64x32, SpriteColorFormat_16Color);
    return sGfx[slot];
}

void NameTag_NpcRefresh(void)
{
    int n = Npc_Shown();
    for (int i = 0; i < NPC_TAGS; i++) {
        const NpcPlace *p = i < n ? Npc_ShownPlace(i) : NULL;
        if (p && !gNpcs[p->npc].tag)
            p = NULL;
        if (p && p != sNpcFor[i]) {
            Render(Gfx(i), gNpcs[p->npc].name, INK_NPC, NULL, 0, IconFor(p));
            sW[i] = sLastW;
            sH[i] = sLastH;
        }
        sNpcFor[i] = p;
    }
}

void NameTag_MapLoaded(void)
{
    for (int i = 0; i < NPC_TAGS; i++) {            // a map's plates only: their sprite memory goes back each time
        sNpcFor[i] = NULL;                           // (pack_assets counts each map's plates in its budget)
        if (sGfx[i]) {
            oamFreeGfx(&oamMain, sGfx[i]);
            sGfx[i] = NULL;
        }
    }
    for (int k = 0; k < MOB_TAGS; k++) {
        sMob[k] = -1;
        sMobT[k] = 0;
    }
    NameTag_NpcRefresh();
}

static u8 LevelInk(int lv)
{
    int d = lv - gPlayer.level;
    return d >= 5 ? INK_RED : d >= 2 ? INK_ORANGE : d <= -5 ? INK_GREEN : INK_WHITE;
}

void NameTag_OnMobHit(int mob)
{
    if (mob < 0 || gMobs[mob].boss)                     // (a boss has its own bar and banner)
        return;
    int k = sMob[0] == mob ? 0 : sMob[1] == mob ? 1 : -1;
    if (k < 0) {                                        // a new one: the older plate goes to it
        k = sMobT[0] <= sMobT[1] ? 0 : 1;
        if (sMob[0] < 0) k = 0;
        else if (sMob[1] < 0) k = 1;
        sMob[k] = (s8)mob;
    }
    sMobT[k] = MOB_SHOW;
    const Mob *m = &gMobs[mob];
    int L = m->lv ? m->lv : gMobStats[m->species].level;     // (0: the species' own stats)
    u8 ink = LevelInk(L);
    u32 key = (u32)m->species | (u32)L << 16 | (u32)ink << 24 | (u32)m->rot << 31;
    if (key != sMobKey[k]) {
        char lv[12];
        snprintf(lv, sizeof lv, "Lv %d", L);
        Render(Gfx(NPC_TAGS + k), Mob_Name(m), INK_WHITE, lv, ink, ICON_NONE);
        sMobKey[k] = key;
        sMobW[k] = sLastW;
        sMobH[k] = sLastH;
    }
}

// Neighbours whose plates would overlap (King August and his ambassador, 35 px apart): from left to right, a plate
// that meets one already placed steps down below it
// (beta B2: "Te: Shawn") the hero's own tag (portal.c, under the feet) is placed first and never moves:
// an NPC plate that meets it steps down below it too
static s16 sDrop[NPC_TAGS];

static bool HeroTag(s32 *x, s32 *feet, s32 *w, s32 *h)   // the hero's tag as portal.c NameTag draws it
{
    if (!gPlayer.name[0] || Scene_Active() || Death_Active() || !gLevel.info)
        return false;
    Portal_HeroTag(w, h);                           // the plate (+ the title's lines), from feet + 1
    *x = FX_INT(gPlayer.body.x);
    *feet = FX_INT(gPlayer.body.y);
    return true;
}

static void Stagger(void)
{
    s32 hx = 0, hy = 0, hw = 0, hh = 0;
    bool hero = HeroTag(&hx, &hy, &hw, &hh);
    u8 ord[NPC_TAGS], n = 0;
    for (int i = 0; i < NPC_TAGS; i++)
        if (sNpcFor[i]) {
            int k = n++;
            while (k > 0 && sNpcFor[ord[k - 1]]->x > sNpcFor[i]->x) {
                ord[k] = ord[k - 1];
                k--;
            }
            ord[k] = (u8)i;
        }
    for (int a = 0; a < n; a++) {
        int i = ord[a];
        sDrop[i] = 0;
        for (bool moved = true; moved;) {
            moved = false;
            for (int b = 0; b < a; b++) {
                int j = ord[b];
                s32 yi = sNpcFor[i]->y + sDrop[i], yj = sNpcFor[j]->y + sDrop[j];
                if (abs_s32(sNpcFor[i]->x - sNpcFor[j]->x) < (sW[i] + sW[j]) / 2 + 2 &&
                    yi < yj + sH[j] + 1 && yj < yi + sH[i] + 1) {
                    sDrop[i] = (s16)(yj - sNpcFor[i]->y + sH[j] + 1);
                    moved = true;
                }
            }
            s32 yi = sNpcFor[i]->y + sDrop[i];
            if (hero && abs_s32(sNpcFor[i]->x - hx) < (sW[i] + hw) / 2 + 2 && yi < hy + hh + 1 && hy < yi + sH[i] + 1) {
                sDrop[i] = (s16)(hy - sNpcFor[i]->y + hh + 1);
                moved = true;
            }
        }
    }
}

static s32 Drop(int i) { return sDrop[i]; }

// a monster's plate that meets the hero's tag steps down below it, as an
// NPC's does; the second monster plate steps below the first when they meet
static s16 sMobDrop[MOB_TAGS];

static bool Meets(s32 x1, s32 y1, s32 w1, s32 h1, s32 x2, s32 y2, s32 w2, s32 h2)
{
    return abs_s32(x1 - x2) < (w1 + w2) / 2 + 2 && y1 < y2 + h2 + 1 && y2 < y1 + h1 + 1;
}

static void MobStagger(void)
{
    s32 hx = 0, hy = 0, hw = 0, hh = 0;
    bool hero = HeroTag(&hx, &hy, &hw, &hh);
    for (int k = 0; k < MOB_TAGS; k++) {
        sMobDrop[k] = 0;
        int mob = sMob[k];
        if (mob < 0 || !sMobT[k] || !sMobW[k])
            continue;
        s32 x = FX_INT(gMobs[mob].body.x), feet = FX_INT(gMobs[mob].body.y);
        for (bool moved = true; moved;) {
            moved = false;
            if (hero && Meets(x, feet + sMobDrop[k], sMobW[k], sMobH[k], hx, hy, hw, hh)) {
                sMobDrop[k] = (s16)(hy - feet + hh + 1);
                moved = true;
            }
            for (int j = 0; j < k; j++) {
                int o = sMob[j];
                if (o < 0 || !sMobT[j] || !sMobW[j])
                    continue;
                s32 oy = FX_INT(gMobs[o].body.y) + sMobDrop[j];
                if (Meets(x, feet + sMobDrop[k], sMobW[k], sMobH[k], FX_INT(gMobs[o].body.x), oy, sMobW[j], sMobH[j])) {
                    sMobDrop[k] = (s16)(oy - feet + sMobH[j] + 1);
                    moved = true;
                }
            }
        }
    }
}

bool NameTag_MobPlate(int mob, s32 *l, s32 *t, s32 *r, s32 *b)
{
    for (int k = 0; k < MOB_TAGS; k++)
        if (sMob[k] == mob && mob >= 0 && sMobT[k] && sMobW[k]) {
            s32 x = FX_INT(gMobs[mob].body.x), feet = FX_INT(gMobs[mob].body.y);
            *l = x - sMobW[k] / 2;
            *r = x + sMobW[k] / 2;
            *t = feet + 1 + sMobDrop[k];
            *b = feet + 1 + sMobDrop[k] + sMobH[k];
            return true;
        }
    return false;
}

bool NameTag_NpcPlate(int i, s32 *l, s32 *t, s32 *r, s32 *b)
{
    bool town = gLevel.info && gLevel.info->town;
    const NpcPlace *p = i >= 0 && i < (town ? NPC_TAGS : 4) ? sNpcFor[i] : NULL;
    if (!p)
        return false;
    s32 x = p->x + Npc_PlaceDx(p);
    *l = x - sW[i] / 2;
    *r = x + sW[i] / 2;
    *t = p->y + 1 + sDrop[i];
    *b = *t + sH[i];
    return true;
}

static void Place(int oam, u16 *gfx, s32 cx, s32 feet, bool show)
{
    s32 sx = 0, sy = 0;
    bool vis = show && gfx && Gfx_ToScreen(cx - TAG_W / 2, feet + 1, TAG_W, TAG_H, &sx, &sy);
    // (QA) over the foreground, as the HP bars and portal names: a plate stepped down under the hero's tag
    // sat in the foreground grass ("Re Wy ern" on Wyvern's Perch)
    oamSet(&oamMain, oam, sx, sy, SPRITE_PRIO_OVER, SPRITE_PAL_FX, SpriteSize_64x32, SpriteColorFormat_16Color,
           gfx, -1, false, !vis, false, false, false);
}

void NameTag_Draw(void)
{
    bool on = gLevel.info && !Scene_Active();
    bool town = gLevel.info && gLevel.info->town;
    Stagger();
    for (int i = 0; i < NPC_TAGS; i++) {
        int oam = NpcOam(i);
        if (i >= 6 && !town)
            break;                                      // (fields: 30.. are the HP bars)
        if (!town && i >= 4)
            break;                                      // (fields: 21..22 are the monsters' plates)
        const NpcPlace *p = sNpcFor[i];
        Place(oam, p ? sGfx[i] : NULL, p ? p->x + Npc_PlaceDx(p) : 0, p ? p->y + Drop(i) : 0, on && p);
    }
    if (town)
        return;
    MobStagger();
    for (int k = 0; k < MOB_TAGS; k++) {
        int mob = sMob[k];
        bool live = mob >= 0 && sMobT[k] && gMobs[mob].state < MS_DIE && gMobs[mob].hp > 0;
        if (sMobT[k])
            sMobT[k]--;
        if (!live) {                                    // dead, or not hit for a while: the plate is free again
            sMob[k] = -1;
            sMobT[k] = 0;
        }
        const Mob *m = mob >= 0 ? &gMobs[mob] : NULL;
        Place(OAM_MOBTAG + k, sGfx[NPC_TAGS + k], m ? FX_INT(m->body.x) : 0, m ? FX_INT(m->body.y) + sMobDrop[k] : 0,
              on && live);
    }
}
