// The Croft House's displays (croftdecor.h). OAM 112..117 and OBJ ext palettes 10..15 are the world drops' (worlddrop.c);
// the house has no monsters, so none fly there. Each display: the item's 16x16 icon on a wall shelf (drawn into the same
// 32x32 sprite), along the wall left of the armour stand, staggered in two heights.
#include <string.h>

#include "croftdecor.h"
#include "areatitle.h"
#include "asset.h"
#include "croft.h"
#include "croftmend.h"
#include "gfx.h"
#include "level.h"
#include "gen/assets.h"
#include "gen/tables.h"

#define CD_N      CROFT_DECOR_SLOTS
#define CD_OAM    OAM_MARK_EXTRA
#define CD_PAL0   10
#define HOUSE_ZONE 4731              // tools/croft_house_2026_12_05.py: the room behind the Croft's cottage door
#define CD_X0     30                 // the first display's centre, DS px; then every CD_DX
#define CD_DX     36
#define SHELF_LIFT    26             // the shelves' bracket feet, px over the floor
#define SHELF_STAGGER 14

static u16 *sGfx[CD_N];
static s32 sShown[CD_N];             // the item each sprite holds (-1 none)
static bool sOn;                     // the sprites are up
static u8 sPx[32 * 32] ALIGN(4);

void CroftDecor_Init(void)
{
    for (int i = 0; i < CD_N; i++) {
        sGfx[i] = oamAllocateGfx(&oamMain, SpriteSize_32x32, SpriteColorFormat_256Color);
        sShown[i] = -1;
    }
}

static void Put(int x, int y, u8 c)
{
    if (x >= 0 && x < 32 && y >= 0 && y < 32)
        sPx[((y >> 3) * 4 + (x >> 3)) * 64 + (y & 7) * 8 + (x & 7)] = c;
}

// a wall shelf: a plank in three wood tones (light top edge, face, dark underside) on two dark
// brackets, the item standing on it. Its colours go at 16+ of the sprite's 256-colour palette, past the icon's own 16.
enum { SH_LIGHT = 16, SH_WOOD, SH_DARK, SH_EDGE };

static void Upload(int i, u16 item)
{
    const u8 *ic = Asset_Icon(gItems[item].icon);
    if (!ic)
        return;
    static const u16 kShelf[4] = { RGB15(26, 19, 11), RGB15(19, 12, 6), RGB15(12, 7, 3), RGB15(6, 3, 1) };
    Gfx_WriteSpriteExtPalette(CD_PAL0 + i, (const u16 *)ic, 16, 0);
    Gfx_WriteSpriteExtPalette(CD_PAL0 + i, kShelf, 4, SH_LIGHT);
    memset(sPx, 0, sizeof sPx);
    const u8 *px = ic + 32;
    for (int y = 0; y < 16; y++)                        // the item, standing on the plank
        for (int x = 0; x < 16; x++)
            if (px[y * 16 + x])
                Put(x + 8, y + 3, px[y * 16 + x]);
    for (int x = 2; x < 30; x++) {                      // the plank: outline, light edge, face, underside
        Put(x, 19, SH_EDGE);
        Put(x, 20, x == 2 || x == 29 ? SH_EDGE : SH_LIGHT);
        Put(x, 21, x == 2 || x == 29 ? SH_EDGE : SH_WOOD);
        Put(x, 22, x == 2 || x == 29 ? SH_EDGE : SH_DARK);
        Put(x, 23, SH_EDGE);
    }
    for (int k = 0; k < 2; k++) {                       // two brackets under it, against the wall
        int bx = k ? 23 : 5;
        for (int y = 24; y < 30; y++)
            for (int x = bx; x < bx + 4 - (y - 24) / 2; x++)
                Put(x, y, x == bx ? SH_EDGE : y == 29 || x == bx + 3 - (y - 24) / 2 ? SH_EDGE : SH_DARK);
    }
    DC_FlushRange(sPx, sizeof sPx);
    dmaCopy(sPx, sGfx[i], sizeof sPx);
    sShown[i] = item;
}

static s32 FloorY(s32 x)                               // the first solid tile under the room's middle height
{
    for (s32 y = 8; y < gLevel.h * 8; y += 8)
        if (Level_CollAt(x, y))
            return y;
    return gLevel.h * 8;
}

static void HideAll(void)
{
    for (int i = 0; i < CD_N; i++) {
        Gfx_Hide(CD_OAM + i);
        sShown[i] = -1;                                 // (the palettes are shared: reload on the way back)
    }
    sOn = false;
}

void CroftDecor_Draw(void)
{
    CroftMend_Update();
    if (!gLevel.info || gLevel.info->zone != HOUSE_ZONE) {
        if (sOn)
            HideAll();
        return;
    }
    if (AreaTitle_Active()) {                           // (it borrows palette 10 meanwhile, as for the drops)
        HideAll();
        return;
    }
    sOn = true;
    int shown = 0;
    for (int i = 0; i < CD_N; i++) {
        int it = Croft_DecorAt(i);
        if (it < 0) {
            Gfx_Hide(CD_OAM + i);
            continue;
        }
        if (sShown[i] != it)
            Upload(i, (u16)it);
        s32 cx = CD_X0 + shown * CD_DX, sx, sy;
        s32 lift = SHELF_LIFT + (shown & 1) * SHELF_STAGGER;   // on the wall, every other one a step higher
        bool vis = Gfx_ToScreen(cx - 16, FloorY(cx) - 32 - lift, 32, 32, &sx, &sy);
        oamSet(&oamMain, CD_OAM + i, sx, sy, SPRITE_PRIO_WORLD, CD_PAL0 + i, SpriteSize_32x32,
               SpriteColorFormat_256Color, sGfx[i], -1, false, !vis, false, false, false);
        shown++;
    }
}
