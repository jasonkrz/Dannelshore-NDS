#include "tower.h"
#include "portal.h"
#include "titles.h"
#include "asset.h"
#include <stdlib.h>
#include <string.h>
#include "gen/assets.h"

#include "fixed.h"
#include "fx.h"
#include "gfx.h"
#include "level.h"
#include "player.h"
#include "mob.h"
#include "bossfight.h"
#include "death.h"
#include "scene.h"
#include <stdio.h>
#include "quest.h"
#include "nametag.h"
#include "npc.h"
#include "text.h"
#include "ui_common.h"

static u8 sTick;

// a second of quiet after a pass: the arrival portal can't take the hero straight back
#define PORTAL_CD_FRAMES 60
static u16 sPortalCd;

void Portal_Used(void) { sPortalCd = PORTAL_CD_FRAMES; }

// the Unsteady Tower's hoist: several baskets on one spot, one for each floor; only the highest reached is there
static bool HoistOver(const Portal *p)
{
    const LevelInfo *l = gLevel.info;
    for (u32 i = 0; p->hoist && l && i < l->portalCount; i++) {
        const Portal *q = &gPortals[l->portalFirst + i];
        if (q > p && q->hoist && q->x == p->x && q->y == p->y && Quest_Flag(q->flag))
            return true;
    }
    return false;
}

bool Portal_Hidden(const Portal *p) { return (p->hide && p->flag != 0xFF && !Quest_Flag(p->flag)) || HoistOver(p); }

bool Portal_Near(s32 pad)
{
    if (!gLevel.info)
        return false;
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    for (u32 i = 0; i < gLevel.info->portalCount; i++) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + i];
        if (!Portal_Hidden(p) && px >= p->x - 18 - pad && px <= p->x + 18 + pad && py >= p->y - 18 && py <= p->y + 6)
            return true;
    }
    return false;
}

bool Portal_At(void) { return Portal_Near(0); }

int Portal_Check(u16 keysDownReal)
{
    if (sPortalCd) {
        sPortalCd--;
        return -1;
    }
    if (!(keysDownReal & KEY_UP) || !gPlayer.body.grounded || !gLevel.info)
        return -1;
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    for (u32 i = 0; i < gLevel.info->portalCount; i++) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + i];
        if (!Portal_Hidden(p) &&
            px >= p->x - 18 && px <= p->x + 18 && py >= p->y - 18 && py <= p->y + 6) {   // (beta B25: +-15 took tries)
            if (!Tower_Open(p) && Tower_Held() && Mobs_FloorLeft() > 0) {   // the chase up the Unsteady Tower
                char b[32];
                int left = Mobs_FloorLeft();
                snprintf(b, sizeof b, left == 1 ? "1 monster left" : "%d monsters left", left);
                Ui_Toast(b, TC_MUTED);
                return -1;
            }
            if (!Tower_Open(p)) {                              // gated road (Cresthill's woods: The Toll)
                Ui_Toast("The way is sealed", TC_MUTED);
                return -1;
            }
            if (BossFight_Casting()) {                         // no walking out on a Slam
                Ui_Toast("The way is sealed", TC_MUTED);
                return -1;
            }
            // a delve floor's way down: once every monster on the floor is down (mob.c)
            const LevelInfo *to = &gLevels[p->dest];
            int left = to->dungeon == gLevel.info->dungeon && to->dungeonFloor ? Mobs_FloorLeft() : 0;
            if (left > 0) {
                char b[32];
                snprintf(b, sizeof b, left == 1 ? "1 monster left" : "%d monsters left", left);
                Ui_Toast(b, TC_MUTED);
                return -1;
            }
            return p->dest;
        }
    }
    return -1;
}

bool Portal_ArrivalFrom(u32 level, u32 fromLevel, s32 *x, s32 *y)
{
    const LevelInfo *l = &gLevels[level];
    for (u32 i = 0; i < l->portalCount; i++) {
        const Portal *p = &gPortals[l->portalFirst + i];
        if (p->dest == fromLevel) {
            *x = p->x;
            *y = p->y;
            return true;
        }
    }
    return false;
}

void Portal_StepOff(s32 *x, s32 *y)
{
    const LevelInfo *l = gLevel.info;
    for (u32 i = 0; l && i < l->portalCount; i++) {
        const Portal *p = &gPortals[l->portalFirst + i];
        if (abs(*x - p->x) > 40 || abs(*y - p->y) > 24)
            continue;
        s32 nx = p->x + (p->x < gLevel.pixelW / 2 ? 56 : -56);   // toward the middle, clear of the door's +-18 px
        // the first floor at or a step above / under the door's (not a ledge overhead), with the hero's height clear
        for (s32 fy = *y - 16; fy < *y + 64; fy++) {
            if (fy <= 40 || !Body_FloorAt(nx, fy))
                continue;
            bool clear = true;
            for (s32 h = 8; h <= 40 && clear; h += 8)
                clear = Level_CollAt(nx, fy - h) != COLL_SOLID;
            if (clear) {
                *x = nx;
                *y = fy;
                return;
            }
        }
    }
}

// Door portals (town interiors): the building's doorway is the sign, so a door's swirl only shows
// while you stand near it. Road portals always show. Both share the PORTAL_MAX sprites: roads first, then the
// doors closest to the player.
#define DOOR_SHOW_DX 40
#define DOOR_SHOW_DY 32

// ------------------------------------------------------------------ labels
// "make it so maps' names appear above or below (whatever looks best) on the portals so we know where they go": a road
// portal shows where it leads above its swirl, in the small font, white with a dark outline (the effect palette's
// white and outline, so no palette of its own); a long name takes two lines. Each label is a 64 x 32 sprite rendered
// once per destination (OAM_PORTAL_LABEL..+3).
#define LABEL_W 64
#define LABEL_H 32
static u16 *sLabelGfx[PORTAL_MAX];
static u16 sLabelDest[PORTAL_MAX];
static u8 sLabelInk[PORTAL_MAX];
static u8 sLabelBuf[LABEL_W * LABEL_H / 2] ALIGN(4);

static void LabelPx(int x, int y, u8 c, bool over)
{
    if (x < 0 || x >= LABEL_W || y < 0 || y >= LABEL_H)
        return;
    int tile = (y >> 3) * (LABEL_W / 8) + (x >> 3), i = tile * 32 + ((y & 7) * 8 + (x & 7)) / 2;
    u8 cur = (x & 1) ? sLabelBuf[i] >> 4 : sLabelBuf[i] & 15;
    if (!over && cur)
        return;
    sLabelBuf[i] = (x & 1) ? (u8)((sLabelBuf[i] & 0x0F) | (c << 4)) : (u8)((sLabelBuf[i] & 0xF0) | c);
}

static int SmallW(const char *s, int n)
{
    int w = 0;
    for (int i = 0; i < n && s[i]; i++)
        w += gFontSmallAdvance[Text_GlyphIndex((u8)s[i])];
    return w;
}

static void SmallLine(const char *s, int n, int y, u8 ink)
{
    int x0 = (LABEL_W - SmallW(s, n)) / 2;
    for (int pass = 0; pass < 2; pass++) {            // the outline all round, then the letters
        int x = x0;
        for (int i = 0; i < n && s[i]; i++) {
            int g = Text_GlyphIndex((u8)s[i]);
            for (int r = 0; r < FONT_SMALL_CELL_H; r++)
                for (int b = 0; b < 8; b++)
                    if ((gFontSmallRows[g * FONT_SMALL_CELL_H + r] << b) & 0x80) {
                        if (pass)
                            LabelPx(x + b, y + r, ink, true);
                        else
                            for (int oy = -1; oy <= 1; oy++)
                                for (int ox = -1; ox <= 1; ox++)
                                    LabelPx(x + b + ox, y + r + oy, 15, false);
                    }
            x += gFontSmallAdvance[g];
        }
    }
}

static s16 sLabelL[PORTAL_MAX], sLabelR[PORTAL_MAX];      // where each name's text was drawn (map x)
static u8 sLabelTextW[PORTAL_MAX], sLabelLines[PORTAL_MAX];   // the text as rendered (B14: what it may overlap)
static s32 sLabelTop[PORTAL_MAX];                                // where each was drawn this frame (stacking)

static void RenderLabel(int slot, const char *name, u8 ink)
{
    memset(sLabelBuf, 0, sizeof sLabelBuf);
    int len = (int)strlen(name);
    int tw = SmallW(name, len);
    sLabelTextW[slot] = (u8)(tw + 2 < LABEL_W ? tw + 2 : LABEL_W);
    sLabelLines[slot] = tw <= LABEL_W - 4 ? 1 : 2;
    if (SmallW(name, len) <= LABEL_W - 4) {
        SmallLine(name, len, LABEL_H - FONT_SMALL_CELL_H - 2, ink);
    } else {                                           // two lines, split at the space nearest the middle
        int cut = -1;
        for (int i = 0; i < len; i++)
            if (name[i] == ' ' && (cut < 0 || abs(i - len / 2) < abs(cut - len / 2)))
                cut = i;
        if (cut < 0)
            cut = len / 2;
        SmallLine(name, cut, LABEL_H - 2 * FONT_SMALL_CELL_H - 4, ink);
        SmallLine(name + cut + (name[cut] == ' '), len - cut - (name[cut] == ' '), LABEL_H - FONT_SMALL_CELL_H - 2, ink);
    }
    DC_FlushRange(sLabelBuf, sizeof sLabelBuf);
    dmaCopy(sLabelBuf, sLabelGfx[slot], sizeof sLabelBuf);
}

// Dungeon entrances: a portal into a
// dungeon's first floor swirls red (fx/dungeon.bin: the effect palette turned red, in a pool palette borrowed while
// such a map is up), MapleStory's Dungeon mark (a skull) floats over it, and its label names the dungeon in red.
static u8 *sDng;                         // fx/dungeon.bin: "DNG1", 16 colours, the skull's 32 x 32 tiles
static u16 *sSkullGfx;
static u8 sRedPal = 0xFF;

static bool IsDungeonDoor(const Portal *p)
{
    const LevelInfo *to = &gLevels[p->dest];
    return to->dungeon != 0xFF && to->dungeonFloor == 1 && gLevel.info && gLevel.info->dungeon == 0xFF;
}

// given back as the map is left. It used to go back only at the next map with a dungeon portal, so one of
// the 13 sprite palettes was gone from then on (Oakhaven's farm plot, 54 times in one log.txt).
// The skull is back over the
// portals; the dungeon crests (tools/dungeon_crests.py) moved to the entry window's Normal / Hard buttons (ui_dungeon.c)
void Portal_FreePal(void)
{
    if (sRedPal != 0xFF)
        Pal_Free(sRedPal);
    sRedPal = 0xFF;
}

static u8 RedPal(void)                    // the red palette for this map (0xFF: none to spare)
{
    if (sRedPal == 0xFF) {
        if (!sDng) {
            sDng = Asset_Load("fx/dungeon.bin", NULL);
            if (sDng && memcmp(sDng, "DNG1", 4)) {
                free(sDng);
                sDng = NULL;
            }
        }
        if (!sDng || (sRedPal = Pal_Alloc()) == 0xFF)
            return 0xFF;
        Pal_Write(sRedPal, (const u16 *)(sDng + 4));
        if (!sSkullGfx) {
            sSkullGfx = oamAllocateGfx(&oamMain, SpriteSize_32x32, SpriteColorFormat_16Color);
            DC_FlushRange(sDng + 36, 512);
            dmaCopy(sDng + 36, sSkullGfx, 512);
        }
    }
    return sRedPal;
}

// everything over a portal is one column on its middle: the
// swirl, the skull (a dungeon), the quest / lead mark (npc.c), then the name. The mark used to stand 14 px to the
// right: by the map's right edge most of it was off the screen, between two portals 40 px apart it read as the other
// one's, and it covered the end of a wide name; the skull ran into the name over it.
#define MM_EDGE_X 84                        // the minimap's frame on the screen (hud.c: 80 x 48), and a little
#define MM_EDGE_Y 50
#define SWIRL_TOP 27                        // px over the portal's feet: the swirl's art
#define SKULL_TOP 51                        // the skull's (bob included)
#define MARK_H    16                        // a mark; the top one's bounce needs 2 more

s32 Portal_MarkY(const Portal *p)           // the top of a 16x16 mark standing on this portal's column
{
    return p->y - (IsDungeonDoor(p) ? SKULL_TOP : SWIRL_TOP) - 16;
}

s32 Portal_MarkX(const Portal *p)
{
    return clamp_s32(p->x - 8, 1, (s32)gLevel.pixelW - 17);
}

// the top of what stands over the portal, under its name
static s32 StackTop(const Portal *p)
{
    int marks = gLevel.info ? Npc_PortalIcons((int)(p - &gPortals[gLevel.info->portalFirst])) : 0;
    return p->y - (IsDungeonDoor(p) ? SKULL_TOP : SWIRL_TOP) - (marks ? marks * MARK_H + 2 : 0);
}

// a name over its own column and clear of its neighbours' (text box: 3 over `top`, + 8 if two lines, to 4 under it)
static s32 OverIcons(const Portal *p, s32 top, s32 l, s32 r, int lines)
{
    const LevelInfo *li = gLevel.info;
    for (u32 i = 0; i < li->portalCount; i++) {
        const Portal *q = &gPortals[li->portalFirst + i];
        s32 t = StackTop(q);
        if (q == p) {
            top = t - 5 < top ? t - 5 : top;
            continue;
        }
        if (t >= q->y - SWIRL_TOP)
            continue;                       // no icon over that one
        s32 half = IsDungeonDoor(q) ? 11 : 9;
        if (l < q->x + half && r > q->x - half && top - 4 - (lines > 1 ? 8 : 0) < q->y - SWIRL_TOP && top + 5 > t &&
            t - 5 < top)
            top = t - 5;
    }
    return top;
}

// white; red where the monsters start 5 or more levels above the hero (as
// their own level tags do: nametag.c LevelInk); a dungeon's name is always the palette's red
#define DOOR_DANGER 5
static u8 LabelInk(const Portal *p)
{
    const LevelInfo *to = &gLevels[p->dest];
    return IsDungeonDoor(p) || (!to->town && to->mobLvMin && to->mobLvMin >= gPlayer.level + DOOR_DANGER) ? 5 : 1;
}

static void DrawLabel(int slot, const Portal *p, const Portal *const *show)
{
    int oam = OAM_PORTAL_LABEL + slot;
    if (!p) {                                          // (beta B03) doors are named too ("Staffing Agency")
        Gfx_Hide(oam);
        return;
    }
    if (!sLabelGfx[0])
        for (int i = 0; i < PORTAL_MAX; i++) {
            sLabelGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_64x32, SpriteColorFormat_16Color);
            sLabelDest[i] = 0xFFFF;
        }
    bool dng = IsDungeonDoor(p);
    u8 ink = LabelInk(p);                              // (drawn again when a level-up takes the danger away)
    if (sLabelDest[slot] != p->dest || sLabelInk[slot] != ink) {
        RenderLabel(slot, dng ? gDungeons[gLevels[p->dest].dungeon].name : gLevels[p->dest].name, ink);
        sLabelDest[slot] = p->dest;
        sLabelInk[slot] = ink;
    }
    const FxInfo *f = &gFxInfo[FX_PORTAL];
    s32 sx, sy;
    s32 top = p->y - 16 - f->h / 2;                     // the name, over the swirl (OverIcons: and the skull, the mark)
    // kept inside the map: a portal by the edge has its name
    // shifted inward, where the camera (which stops at the map's edge) can show all of it
    s32 lx = p->x - LABEL_W / 2;
    if (lx < 2) lx = 2;
    if (lx > (s32)gLevel.pixelW - LABEL_W - 2) lx = (s32)gLevel.pixelW - LABEL_W - 2;
    // (beta B40) a label that would run into an earlier one (a door beside a road: "Outside The Castle" +
    // "Royal Armory") goes up a step for each, so the names stack instead of overlapping
    //  over where the earlier name was actually drawn: a dungeon's name already sits 18 px up (its
    // skull), so the fixed step put "Hidden Cove" on the second line of "The Gloomwater Deep" (east end of 466)
    // (Gullhaven: "Gullhaven Galley" under "Gullwing Strand") ... by where the texts are drawn: a name by
    // the map's edge is pushed inward, so two portals 66 px apart had their names on top of each other
    s32 ml = lx + LABEL_W / 2 - sLabelTextW[slot] / 2, mr = ml + sLabelTextW[slot];
    top = OverIcons(p, top, ml, mr, sLabelLines[slot]);
    for (int k = 0; k < slot; k++)
        if (show[k] && ml < sLabelR[k] + 4 && mr > sLabelL[k] - 4 && abs_s32(show[k]->y - p->y) < 24) {
            s32 ktt = sLabelTop[k] + 3 - FONT_SMALL_CELL_H - (sLabelLines[k] > 1 ? FONT_SMALL_CELL_H + 2 : 0);
            s32 step = top - 2 * FONT_SMALL_CELL_H - 4;
            top = ktt - 8 < step ? ktt - 8 : step;     // the bottom of this text 2 px over the earlier text's top
        }
    top = OverIcons(p, top, ml, mr, sLabelLines[slot]);   // (stepped up beside another name: into its icons?)
    // (beta B14) a placed NPC under the name (the UFO Catcher by Leighwraldi Gate): the name steps
    // sideways off it when they only just meet, else goes up over its head (and its quest mark / talk cue). The text's
    // own box: one line ends at top + 5, two start a line higher.
    s32 tl = lx + LABEL_W / 2 - sLabelTextW[slot] / 2, tr = tl + sLabelTextW[slot];
    for (int pass = 0; pass < 3; pass++) {
        bool moved = false;
        s32 tt = top + 3 - FONT_SMALL_CELL_H - (sLabelLines[slot] > 1 ? FONT_SMALL_CELL_H + 2 : 0), tb = top + 6;
        for (int i = 0; i < Npc_Count() && !moved; i++) {
            s32 l, t, r, b;
            Npc_ArtBox(i, &l, &t, &r, &b);
            if (Npc_Mark(i) >= 0 || Npc_Near() == i)
                t -= 15;                               // its quest mark / talk cue over the head too
            if (!(l < tr && r > tl && t < tb && b > tt))
                continue;
            s32 ox = (r < tr ? r : tr) - (l > tl ? l : tl);
            s32 nx = l + r < tl + tr ? r + 1 - tl : l - 1 - tr;   // away from its middle
            s32 nlx = lx + nx;
            if (ox <= 16 && nlx >= 2 && nlx <= (s32)gLevel.pixelW - LABEL_W - 2) {
                lx = nlx;
                tl += nx;
                tr += nx;
                moved = true;
            } else if (top - (t - 7) <= 56) {
                top = t - 7;                           // text bottom 1 px over the head
                moved = true;
            }
        }
        // (Harbour Pier: "Kingdom of / Pike jot") an NPC on a ledge over the door: their name plate, under
        // their feet, covered the door's name. It steps sideways off the plate, the shorter way first; past the mark over the portal
        // too, it comes down beside that.
        for (int i = 0; i < Npc_Count() && !moved; i++) {
            s32 l, t, r, b;
            if (!NameTag_NpcPlate(i, &l, &t, &r, &b) || !(l < tr && r > tl && t < tb && b > tt))
                continue;
            bool mark = StackTop(p) < p->y - SWIRL_TOP;
            s32 half = IsDungeonDoor(p) ? 13 : 10;
            s32 right = r + 1 - tl, left = l - 1 - tr;              // how far each way
            if (mark && right < p->x + half - tl)
                right = p->x + half - tl;
            if (mark && left > p->x - half - tr)
                left = p->x - half - tr;
            for (int k = 0; k < 2 && !moved; k++) {
                s32 nx = (right <= -left) == !k ? right : left;
                if (nx > 48 || nx < -48 || lx + nx < 2 || lx + nx > (s32)gLevel.pixelW - LABEL_W - 2)
                    continue;
                lx += nx;
                tl += nx;
                tr += nx;
                moved = true;
                bool clear = mark;
                for (int j = 0; j < slot && clear; j++)
                    clear = !(show[j] && tl < sLabelR[j] + 4 && tr > sLabelL[j] - 4);
                if (clear)
                    top = p->y - SWIRL_TOP - 5;
            }
        }
        if (!moved)
            break;
    }
    if (top - LABEL_H + 6 < 0) top = LABEL_H - 6;
    // under the minimap's frame (the HUD layer is over every name) it slides out to the right; further
    // under, or over the top of the screen, the name goes below the portal, under the hero's own tag
    s32 th = FONT_SMALL_CELL_H * sLabelLines[slot] + (sLabelLines[slot] > 1 ? 2 : 0);
    s32 scx = tl - gCamera.x, scy = top + 4 - th - gCamera.y;
    if (p->x - gCamera.x > -24 && p->x - gCamera.x < SCREEN_WIDTH + 24 && scy + th > -40) {
        bool under = scx < MM_EDGE_X && scx + (tr - tl) > 0 && scy < MM_EDGE_Y, off = scy < 1;
        if (under && !off && MM_EDGE_X - scx <= 34) {
            s32 by = MM_EDGE_X - scx;
            lx += by;
            tl += by;
            tr += by;
        } else if (under || off) {
            top = p->y + 13 + th;
        }
    }
    sLabelTop[slot] = top;
    sLabelL[slot] = (s16)tl;
    sLabelR[slot] = (s16)tr;
    bool vis = Gfx_ToScreen(lx, top - LABEL_H + 6, LABEL_W, LABEL_H, &sx, &sy);
    // (beta B52) a fight under the name: the name steps aside while a monster stands in its box
    // (the labels draw in front of the mobs: "Dusthollow Mine" + "Dry Desert" over a golem at the arrival portal)
    // (beta B14) ... or its name plate ("Enraged Outlaw / Lv 42" over "Crossroads of Dust")
    s32 tt = top + 3 - FONT_SMALL_CELL_H - (sLabelLines[slot] > 1 ? FONT_SMALL_CELL_H + 2 : 0);
    for (u32 i = 0; vis && i < gMobCount; i++) {
        if (!Mobs_Alive(i))
            continue;
        s32 mx = FX_INT(gMobs[i].body.x), mfeet = FX_INT(gMobs[i].body.y), mtop = mfeet - gMobs[i].body.h;
        if (mx > lx - 8 && mx < lx + LABEL_W + 8 && mtop < top + 6 && mfeet > top - 2 * FONT_SMALL_CELL_H - 4)
            vis = false;
        s32 l, t, r, b;
        if (vis && NameTag_MobPlate((int)i, &l, &t, &r, &b) && l < tr && r > tl && t < top + 6 && b > tt)
            vis = false;
    }
    // over the foreground layer too, as the other readable world UI: the Underfade's name sat under the
    // ledge above its door in 415 (only "Un" showed)
    oamSet(&oamMain, oam, sx, sy, SPRITE_PRIO_OVER, SPRITE_PAL_FX, SpriteSize_64x32, SpriteColorFormat_16Color,
           sLabelGfx[slot], -1, false, !vis, false, false, false);
}

// ------------------------------------------------------------------ the hero's name tag (beta B24)
// "in Peridot's crowds the hero is hard to pick out": MapleStory's name tag under the feet, the name in white on a dark
// plate (the effect palette's white and outline, as the portal labels). Rendered once per name into its own 64 x 32
// sprite (OAM_NAMETAG, from the spare range); the plate is the bottom rows.
// (titles.h) the title shown goes under the name, in pale gold, on the same plate: one line, or two at the
// title's break (titles.json "cut"); the plate grows upward in the sprite and the sprite moves down, so the plate's top
// stays 1 px under the feet. Every line fits the 64 px sprite (tools/titles_2026_12_04.py checks the 58 px of text).
#define TAG_INK_NAME  1                 // effects palette: white
#define TAG_INK_TITLE 2                 // pale yellow (gold, softer than the NPCs' yellow names)
#define TAG_LINE_H    (FONT_SMALL_CELL_H + 1)
static u16 *sTagGfx;
static char sTagName[sizeof gPlayer.name];
static const char *sTagTitle;
static bool sTagDrawn;
static int sTagW, sTagH = FONT_SMALL_CELL_H + 2;    // the plate as rendered (nametag.c steps other plates under it)

bool Portal_HeroTag(s32 *w, s32 *h)
{
    *w = sTagW ? sTagW : 6;
    *h = sTagH;
    return sTagDrawn;
}

static void NameTag(void)
{
    if (!gPlayer.name[0] || Scene_Active() || Death_Active() || !gLevel.info) {
        Gfx_Hide(OAM_NAMETAG);
        sTagDrawn = false;
        return;
    }
    if (!sTagGfx)
        sTagGfx = oamAllocateGfx(&oamMain, SpriteSize_64x32, SpriteColorFormat_16Color);
    const char *title = Titles_ShownText();
    // (the Toll) while the Toll keeps your name, the tag says so too, as dialogue does ({name})
    const char *name = Quest_Nameless() ? "the Nameless" : gPlayer.name;
    if (strcmp(sTagName, name) || title != sTagTitle || !sTagW) {
        snprintf(sTagName, sizeof sTagName, "%s", name);
        sTagTitle = title;
        memset(sLabelBuf, 0, sizeof sLabelBuf);
        const char *l[3];
        int ln[3], k = 0;
        l[k] = sTagName; ln[k++] = (int)strlen(sTagName);
        if (title) {
            int cut = Titles_Cut(title), n = (int)strlen(title);
            if (cut > 0) {
                l[k] = title; ln[k++] = cut;
                l[k] = title + cut + 1; ln[k++] = n - cut - 1;
            } else {
                l[k] = title; ln[k++] = n;
            }
        }
        int w = 0;
        for (int i = 0; i < k; i++)
            if (SmallW(l[i], ln[i]) > w)
                w = SmallW(l[i], ln[i]);
        if (w > LABEL_W - 6)
            w = LABEL_W - 6;
        sTagW = w + 6;
        sTagH = k * TAG_LINE_H + 1;                     // (one line: 8 rows, as before titles)
        int x0 = (LABEL_W - sTagW) / 2, y0 = LABEL_H - 1 - sTagH;
        for (int y = y0; y < LABEL_H - 1; y++)          // the plate, its corners cut
            for (int x = x0; x < x0 + sTagW; x++)
                if (!((y == y0 || y == LABEL_H - 2) && (x == x0 || x == x0 + sTagW - 1)))
                    LabelPx(x, y, 15, true);
        for (int i = 0; i < k; i++)
            SmallLine(l[i], ln[i], y0 + 1 + i * TAG_LINE_H, i ? TAG_INK_TITLE : TAG_INK_NAME);
        DC_FlushRange(sLabelBuf, sizeof sLabelBuf);
        dmaCopy(sLabelBuf, sTagGfx, sizeof sLabelBuf);
        for (int i = 0; i < PORTAL_MAX; i++)            // the shared buffer: portal labels render again when needed
            sLabelDest[i] = 0xFFFF;
    }
    s32 sx, sy;
    s32 fx = FX_INT(gPlayer.body.x), feet = FX_INT(gPlayer.body.y);
    bool vis = Gfx_ToScreen(fx - LABEL_W / 2, feet + 1 - (LABEL_H - 1 - sTagH), LABEL_W, LABEL_H, &sx, &sy);
    oamSet(&oamMain, OAM_NAMETAG, sx, sy, SPRITE_PRIO_OVER, SPRITE_PAL_FX, SpriteSize_64x32, SpriteColorFormat_16Color,
           sTagGfx, -1, false, !vis, false, false, false);   // over the foreground, as nametag.c's plates
    sTagDrawn = true;
}

static u16 sUp;                             // the portals drawn now (bit: place on this map)
bool Portal_Up(int i) { return i >= 0 && i < 16 && ((sUp >> i) & 1); }

void Portal_Draw(void)
{
    sTick++;
    u32 n = gLevel.info && !Tower_Staging() ? gLevel.info->portalCount : 0;   // not over a scene's shut door
    const Portal *show[PORTAL_MAX];
    u32 ns = 0;
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    u32 roads = 0, left = 0;                         // a door in reach beats the farthest road (off screen anyway)
    bool doorNear = false;
    for (u32 i = 0; i < n; i++) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + i];
        roads += !p->door && !Portal_Hidden(p);
        doorNear |= p->door && abs_s32(p->x - px) <= DOOR_SHOW_DX && abs_s32(p->y - py) <= DOOR_SHOW_DY;
    }
    // a town's district gate is a road too, always shown and named (Peridot has five with its Market): the
    // farthest ones, past the edge of the screen, go without a sprite
    for (u32 cap = PORTAL_MAX - doorNear; roads > cap; roads--) {
        u32 far = 0;
        s32 farD = -1;
        for (u32 i = 0; i < n; i++) {
            const Portal *p = &gPortals[gLevel.info->portalFirst + i];
            if (!p->door && !Portal_Hidden(p) && !((left >> i) & 1) && abs_s32(p->x - px) > farD) {
                farD = abs_s32(p->x - px);
                far = i;
            }
        }
        left |= 1u << far;
    }
    for (u32 i = 0; i < n && ns < PORTAL_MAX; i++) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + i];
        if (!p->door && !Portal_Hidden(p) && !((left >> i) & 1))
            show[ns++] = p;
    }
    while (ns < PORTAL_MAX) {                       // nearest door in range not shown yet
        const Portal *best = NULL;
        s32 bd = DOOR_SHOW_DX + 1;
        for (u32 i = 0; i < n; i++) {
            const Portal *p = &gPortals[gLevel.info->portalFirst + i];
            bool taken = false;
            for (u32 k = 0; k < ns; k++)
                taken |= show[k] == p;
            s32 dx = abs_s32(p->x - px);
            if (p->door && !taken && dx < bd && abs_s32(p->y - py) <= DOOR_SHOW_DY) {
                bd = dx;
                best = p;
            }
        }
        if (!best)
            break;
        show[ns++] = best;
    }
    sUp = 0;
    for (u32 i = 0; i < ns; i++) {
        u32 at = (u32)(show[i] - &gPortals[gLevel.info->portalFirst]);
        sUp |= at < 16 ? (u16)(1u << at) : 0;
    }
    bool skull = false;
    for (u32 i = 0; i < PORTAL_MAX; i++) {
        u8 oam = i < 3 ? OAM_PORTAL_FIRST + i : OAM_PORTAL_4;
        if (i >= ns) {
            Gfx_Hide(oam);
            DrawLabel((int)i, NULL, show);
            continue;
        }
        u8 frame = (sTick / gFxInfo[FX_PORTAL].ticks) % gFxInfo[FX_PORTAL].frames;
        u8 rp = IsDungeonDoor(show[i]) ? RedPal() : 0xFF;   // (0xFF: the plain swirl, its name still red)
        if (rp != 0xFF) {                               // a dungeon: the red swirl and the skull over it
            const FxInfo *f = &gFxInfo[FX_PORTAL];
            s32 sx, sy;
            bool vis = Gfx_ToScreen(show[i]->x - f->w / 2, show[i]->y - 16 - f->h / 2, f->w, f->h, &sx, &sy);
            oamSet(&oamMain, oam, sx, sy, SPRITE_PRIO_WORLD, rp, Gfx_SizeFor(f->w, f->h), SpriteColorFormat_16Color,
                   Fx_Frame(FX_PORTAL, frame), -1, false, !vis, false, false, false);
            s32 bob = (sTick >> 4) & 1;
            vis = Gfx_ToScreen(show[i]->x - 16, show[i]->y - 16 - f->h / 2 - 28 - bob, 32, 32, &sx, &sy);
            oamSet(&oamMain, OAM_PORTAL_SKULL, sx, sy, SPRITE_PRIO_OVER, rp, SpriteSize_32x32,     // (as the name)
                   SpriteColorFormat_16Color, sSkullGfx, -1, false, !vis, false, false, false);
            skull = true;
        } else {
            Fx_DrawAt(oam, FX_PORTAL, frame, show[i]->x, show[i]->y - 16, false);
        }
        DrawLabel((int)i, show[i], show);
    }
    if (!skull)
        Gfx_Hide(OAM_PORTAL_SKULL);
    NameTag();
}
