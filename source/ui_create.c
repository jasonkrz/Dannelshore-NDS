// Create a hero and Name your hero (wanted the hero creation to match the hero selection): five tabs
// of cards, every pick on show as a picture of this very hero, colours as swatches, a dice for a random look; the name on
// keys a finger can hit. Everything answers to the stylus and to the buttons.
//   The pictures behind (tools/create_art.py, ui/bd_cr_<tab>.bin, "MKF1": the whole screen) hold only what never changes, on sub
//   BG2 in the page backdrops' place (map base 3, tiles 420.. of base 6, palettes 1..12). The words, the picked card's glow
//   and the frame are the text canvas over it.
//   The small heroes are 64x64 sprites (at most 10: 40 KB of bank D's 128) put together from the game's own layer files, one
//   or two a frame. The layers shown stay unpacked in RAM (~40 KB while the page is open), so a new hair colour, eye colour
//   or skin only swaps palettes.
#include "ui_create.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "asset.h"
#include "log.h"
#include "player.h"
#include "sfx.h"
#include "subgfx.h"
#include "text.h"
#include "ui_common.h"
#include "gen/assets.h"
#include "gen/tables.h"

enum { TAB_BODY, TAB_HAIR, TAB_FACE, TAB_OUTFIT, TAB_MODE, PAGE_NAME, PAGES };
static const char *const kPic[PAGES] = { "body", "hair", "face", "outfit", "mode", "name" };
static const char *const kTab[5] = { "Body", "Hair", "Face", "Outfit", "Mode" };
#define HAIR_PAGE 10

static CreateHero *sH;
static int sPage, sShown = -1;          // the page wanted; the one whose picture is up
static int sHairPage;
static u8 sHairs[LOOK_HAIR_COUNT], sHairN, sFaces[LOOK_FACE_COUNT], sFaceN;
static u8 sKeepHair[2], sKeepFace[2];   // each body's own, so a look at the other one loses nothing
static const char *sLine;
static bool sShift, sOpen, sClosing, sFrame, sDirty;     // sFrame: the buttons' frame shows (a tap hides it)
static int sZone, sAt;                  // where it stands

// ------------------------------------------------------------------ the page's places (tools/create_art.py has the same)
enum { Z_TOP, Z_TABS, Z_CARD, Z_SWATCH, Z_BOT, Z_ARROW, Z_KEY, ZONES };
enum { K_SHIFT = 28, K_SPACE, K_DELETE, K_BACK, K_DONE, K_DICE, K_COUNT };
static const char kKeys[] = "qwertyuiopasdfghjklzxcvbnm-'";

typedef struct { s16 x, y, w, h; } Box;

static int Cards(void)
{
    switch (sPage) {
    case TAB_BODY: case TAB_MODE: return 2;
    case TAB_HAIR: { int n = sHairN - sHairPage * HAIR_PAGE; return n < HAIR_PAGE ? n : HAIR_PAGE; }
    case TAB_FACE: return sFaceN < 6 ? sFaceN : 6;
    case TAB_OUTFIT: return STARTER_OUTFIT_COUNT < 8 ? STARTER_OUTFIT_COUNT : 8;
    }
    return 0;
}
static int Cols(void) { static const u8 k[PAGES] = { 2, 5, 3, 4, 2, 1 }; return k[sPage]; }

static int ZoneN(int z)
{
    if (sPage == PAGE_NAME)
        return z == Z_KEY ? K_COUNT : 0;
    switch (z) {
    case Z_TOP: case Z_BOT: return 2;
    case Z_TABS: return 5;
    case Z_CARD: return Cards();
    case Z_SWATCH: return sPage <= TAB_FACE ? 8 : 0;
    case Z_ARROW: return sPage == TAB_HAIR ? 2 : 0;
    }
    return 0;
}

static Box At(int z, int i)
{
    static const Box kTop[2] = { { 6, 3, 206, 19 }, { 218, 3, 32, 19 } }, kBot[2] = { { 6, 172, 70, 17 }, { 152, 172, 98, 17 } };
    static const Box kFn[] = { { 6, 138, 52, 26 }, { 62, 138, 132, 26 }, { 198, 138, 52, 26 }, { 6, 172, 70, 17 }, { 152, 172, 98, 17 }, { 6, 5, 24, 30 } };
    int c = Cols(), a = i % c, b = i / c;
    switch (z) {
    case Z_TOP: return kTop[i];
    case Z_BOT: return kBot[i];
    case Z_TABS: return (Box){ (s16)(6 + i * 49), 26, 48, 18 };
    case Z_SWATCH: return (Box){ (s16)(12 + i * 29), 140, 28, 22 };
    case Z_ARROW: return (Box){ (s16)(i ? 232 : 9), 71, 15, 30 };
    case Z_KEY:
        if (i >= K_SHIFT)
            return kFn[i - K_SHIFT];
        return i < 10 ? (Box){ (s16)(3 + i * 25), 41, 24, 30 } : i < 19 ? (Box){ (s16)(15 + (i - 10) * 25), 73, 24, 30 }
                      : (Box){ (s16)(15 + (i - 19) * 25), 105, 24, 30 };
    case Z_CARD:
        switch (sPage) {
        case TAB_BODY: return (Box){ (s16)(12 + a * 118), 50, 114, 77 };
        case TAB_HAIR: return (Box){ (s16)(26 + a * 41), (s16)(48 + b * 40), 40, 38 };
        case TAB_FACE: return (Box){ (s16)(12 + a * 78), (s16)(48 + b * 40), 76, 39 };
        case TAB_OUTFIT: return (Box){ (s16)(11 + a * 59), (s16)(49 + b * 59), 57, 57 };
        default: return (Box){ (s16)(12 + a * 118), 51, 114, 111 };
        }
    }
    return (Box){ 0, 0, 0, 0 };
}

static bool Picked(int z, int i)
{
    if (z == Z_TABS)
        return i == sPage;
    if (z == Z_SWATCH)
        return i == (sPage == TAB_BODY ? sH->look.skin : sPage == TAB_HAIR ? sH->look.hairColor : sH->look.eyeColor);
    if (z != Z_CARD)
        return false;
    switch (sPage) {
    case TAB_BODY: return i == (sH->look.gender != 0);
    case TAB_HAIR: return sHairs[sHairPage * HAIR_PAGE + i] == sH->look.hair;
    case TAB_FACE: return sFaces[i] == sH->look.face;
    case TAB_OUTFIT: return i == sH->outfit;
    default: return i == sH->hardcore;
    }
}

// ------------------------------------------------------------------ the picks
bool Create_Fits(const LookStyle *s, u8 gender) { return (s->gender == 2 || s->gender == gender) && s->shop == HAIR_SHOP_CREATION; }

static void Lists(void)                 // the cuts and faces this body can have; the hair page the picked one is on
{
    sHairN = sFaceN = 0;
    for (int i = 0; i < LOOK_HAIR_COUNT; i++)
        if (Create_Fits(&gLookHairs[i], sH->look.gender)) {
            if (i == sH->look.hair)
                sHairPage = sHairN / HAIR_PAGE;
            sHairs[sHairN++] = (u8)i;
        }
    for (int i = 0; i < LOOK_FACE_COUNT; i++)
        if (Create_Fits(&gLookFaces[i], sH->look.gender))
            sFaces[sFaceN++] = (u8)i;
}

static void SetGender(u8 g)
{
    u8 was = sH->look.gender ? 1 : 0;
    sKeepHair[was] = sH->look.hair;
    sKeepFace[was] = sH->look.face;
    sH->look.gender = g;
    sH->look.hair = sKeepHair[g];
    sH->look.face = sKeepFace[g];
    Lists();
}

static void RandomName(void)
{
    static const char *const k[] = { "Wren", "Ash", "Maple", "Rowan", "Briar", "Fen", "Lark", "Sable",
                                     "Tansy", "Juniper", "Rill", "Merrin", "Aspen", "Teasel", "Odell" };
    int n = sizeof k / sizeof k[0], i = (rand() + REG_VCOUNT) % n;
    if (!strcmp(k[i], sH->name))
        i = (i + 1) % n;
    snprintf(sH->name, sizeof sH->name, "%s", k[i]);
    sShift = false;
}

static void RandomLook(void)            // looks only: never the name or the mode
{
    SetGender((u8)(rand() >> 4 & 1));
    sH->look.skin = (u8)(rand() % LOOK_SKIN_COUNT);
    sH->look.hairColor = (u8)(rand() % LOOK_HAIR_COLOR_COUNT);
    sH->look.eyeColor = (u8)(rand() % LOOK_EYE_COLOR_COUNT);
    if (sHairN)
        sH->look.hair = sHairs[rand() % sHairN];
    if (sFaceN)
        sH->look.face = sFaces[rand() % sFaceN];
    sH->outfit = (u8)(rand() % STARTER_OUTFIT_COUNT);
    Lists();
}

// ------------------------------------------------------------------ the small heroes
#define THUMBS 10
#define PALS   6
#define FRAME_B 2048                    // a 64x64 frame, 4bpp
static const u8 kPalSlot[PALS] = { 1, 2, 3, 4, 8, 10 };       // sub sprite ext palettes no part of this screen uses
enum { L_BODY, L_FACE, L_HAIR, L_ITEM, L_NONE = 0xFFFF };
#define KEY(kind, i) ((u32)(kind) << 16 | (i))
typedef struct { u32 key, used; u8 erase, vars; u16 pal[9][16]; u8 px[FRAME_B] ALIGN(4); } Layer;
typedef struct { u16 col[PALS][256] ALIGN(4); u32 key[PALS][16]; u8 n[PALS]; u8 px[64 * 64] ALIGN(4); } Mixer;
typedef struct { u8 x0, y0, x1, y1, z; s16 x, y; } Crop;       // the part of the 64x64 cell shown, how big, and where
static Layer *sLay;
static int sLayN;
static Mixer *sMix;
static u32 sClock;
static u16 *sGfx[THUMBS];
static int sNext = THUMBS;              // the next small hero to put together
static bool sPalDirty;

static void ThumbsHide(void)
{
    for (int i = 0; i < THUMBS; i++)
        oamSet(&oamSub, SOAM_CELL_FIRST + i, 0, 192, 0, 0, SpriteSize_64x64, SpriteColorFormat_256Color, NULL, -1, false, true, false, false, false);
}

static void ThumbsOpen(void)
{
    if (!sMix)
        sMix = Asset_Alloc(sizeof *sMix);
    for (int n = 17; !sLay && n >= 7; n -= 5)
        if ((sLay = Asset_Alloc((u32)n * sizeof *sLay)))
            sLayN = n;
    for (int i = 0; sLay && i < sLayN; i++)
        sLay[i].key = KEY(L_NONE, 0);
    for (int i = 0; i < THUMBS; i++)
        if (!sGfx[i])
            sGfx[i] = oamAllocateGfx(&oamSub, SpriteSize_64x64, SpriteColorFormat_256Color);
    int vram = 0;
    for (int i = 0; i < THUMBS; i++)
        vram += sGfx[i] ? 4 : 0;
    Log("create: open, heroes %d KB of sprite VRAM, %d layers kept, heap free %lu KB", vram, sLayN, (unsigned long)Log_HeapFreeKb());
    if (!sMix || !sLay || !sGfx[THUMBS - 1])
        Log("create: no room for the small heroes (%lu KB free)", (unsigned long)Log_HeapFreeKb());
}

static void ThumbsFree(void)
{
    ThumbsHide();
    for (int i = 0; i < THUMBS; i++) {
        if (sGfx[i])
            oamFreeGfx(&oamSub, sGfx[i]);
        sGfx[i] = NULL;
    }
    free(sLay);
    free(sMix);
    sLay = NULL;
    sMix = NULL;
    sNext = THUMBS;
}

// a layer's standing frame and its colours, from RAM or its file (*read: a file was read)
static Layer *GetLayer(u32 key, bool *read)
{
    Layer *old = &sLay[0];
    for (int i = 0; i < sLayN; i++) {
        if (sLay[i].key == key) {
            sLay[i].used = ++sClock;
            return &sLay[i];
        }
        if (sLay[i].key == KEY(L_NONE, 0))
            sLay[i].used = 0;
        if (sLay[i].used < old->used)
            old = &sLay[i];
    }
    char path[48];
    u32 kind = key >> 16, id = key & 0xFFFF, size = 0;
    if (kind == L_BODY)
        snprintf(path, sizeof path, "%s", PLAYER_BODY_FILE);
    else if (kind == L_ITEM)
        snprintf(path, sizeof path, "gear/%s.bin", gItems[id].layerFile);
    else
        snprintf(path, sizeof path, "look/%s_%lu.bin", kind == L_FACE ? "face" : "hair",
                 (unsigned long)(kind == L_FACE ? gLookFaces : gLookHairs)[id].id);
    *read = true;
    u8 *b = Asset_Load(path, &size);
    const LayerFileHeader *h = (const LayerFileHeader *)b;
    u8 fr = gPlayerGfx.seq[gPlayerGfx.anims[PANIM_STAND].first];
    u32 tab = b && size >= sizeof *h ? sizeof *h + h->variants * 32u : 0;
    if (!tab || memcmp(h->magic, "LAY2", 4) || fr >= h->frameCount || tab + h->frameCount * 2u > size) {
        free(b);
        return NULL;
    }
    old->key = key;
    old->used = ++sClock;
    old->erase = h->eraseIndex;
    old->vars = h->variants < 8 ? h->variants : 8;
    memcpy(old->pal[0], h->pal, 32);
    memcpy(old->pal[1], b + sizeof *h, old->vars * 32u);
    memset(old->px, 0, FRAME_B);
    u32 at = ((const u16 *)(b + tab))[fr] * 4u;
    if (at && at + 8 <= size) {
        const u32 *m = (const u32 *)(b + at);
        const u8 *src = b + at + 8;
        for (int t = 0; t < 64 && src + 32 <= b + size; t++)
            if (m[t >> 5] >> (t & 31) & 1) {
                memcpy(old->px + t * 32, src, 32);
                src += 32;
            }
    }
    free(b);
    return old;
}

static bool Near15(u16 a, u16 b)
{
    for (int s = 0; s < 15; s += 5)
        if (abs((a >> s & 31) - (b >> s & 31)) > 1)
            return false;
    return true;
}

static const u16 *Variant(const Layer *l, u8 v) { return l->pal[v < l->vars ? v + 1 : 0]; }

// a layer's sixteen colours on this hero (the face's skin-coloured pixels take the skin: Player_SkinFixPal)
static void Colours(u32 key, u16 *out)
{
    bool r;
    Layer *l = GetLayer(key, &r);
    if (!l)
        return;
    u32 kind = key >> 16;
    memcpy(out, kind == L_ITEM ? l->pal[0] : Variant(l, kind == L_BODY ? sH->look.skin : kind == L_FACE ? sH->look.eyeColor : sH->look.hairColor), 32);
    Layer *body = kind == L_FACE ? GetLayer(KEY(L_BODY, 0), &r) : NULL;
    if (!body)
        return;
    const u16 *ref = body->pal[0], *cur = Variant(body, sH->look.skin);
    for (int i = 1; i < 16; i++)
        for (int j = 1; j < 16 && (out[i] & 0x7FFF) != 0x7FFF; j++)
            if (Near15(out[i], ref[j])) {
                out[i] = cur[j];
                break;
            }
}

static void Recolour(void)              // a swatch: every small hero's colours, the pixels stay
{
    if (!sMix || !sLay)
        return;
    for (int p = 0; p < PALS; p++)
        for (int b = 0; b < sMix->n[p]; b++)
            if (sMix->key[p][b] >> 16 != L_ITEM)
                Colours(sMix->key[p][b], &sMix->col[p][b * 16]);
    sPalDirty = true;
}

// small hero i of this page: its layers back to front, the crop. false: no such one
static bool Spec(int i, u32 *lay, int *n, Crop *c)
{
    PlayerLook k = sH->look;
    int out = sH->outfit;
    bool cap = true;
    if (i >= Cards() || (sPage == TAB_MODE && i))
        return false;
    Box b = At(Z_CARD, i);
    switch (sPage) {
    case TAB_BODY:
        if (i != (k.gender != 0))
            k.hair = sKeepHair[i], k.face = sKeepFace[i];
        *c = (Crop){ 12, 21, 52, 51, 2, (s16)(b.x + 17), (s16)(b.y + 1) };
        break;
    case TAB_HAIR:
        k.hair = sHairs[sHairPage * HAIR_PAGE + i];
        cap = false;
        *c = (Crop){ 13, 21, 51, 57, 1, (s16)(b.x + 1), (s16)(b.y + 1) };
        break;
    case TAB_FACE:                      // close, with the hair off the brows and eyes (FaceBox)
        k.face = sFaces[i];
        cap = false;
        *c = (Crop){ 14, 30, 50, 48, 2, (s16)(b.x + 2), (s16)(b.y + 1) };
        break;
    case TAB_OUTFIT:
        out = i;
        *c = (Crop){ 10, 20, 54, 64, 1, (s16)(b.x + 6), (s16)(b.y + 1) };
        break;
    case TAB_MODE:
        *c = (Crop){ 0, 0, 64, 64, 1, (s16)(b.x + 25), (s16)(b.y - 5) };
        break;
    default:
        return false;
    }
    *n = 0;
    for (int s = 0; s < SLOT_COUNT; s++) {
        if (s == SLOT_FACE_ACC) {
            if (gLookFaces[k.face].art)
                lay[(*n)++] = KEY(L_FACE, k.face);
            if (gLookHairs[k.hair].art)
                lay[(*n)++] = KEY(L_HAIR, k.hair);
        }
        if (s == SLOT_BODY)
            lay[(*n)++] = KEY(L_BODY, 0);
        for (int j = 0; j < STARTER_OUTFIT_MAX; j++) {
            u16 it = gStarterOutfits[out].items[j];
            if (it != ITEM_NONE && gItems[it].slot == s && gItems[it].layerFile && (cap || s != SLOT_CAP))
                lay[(*n)++] = KEY(L_ITEM, it);
        }
    }
    return true;
}

static int Bank(int p, u32 key)
{
    for (int b = 0; b < sMix->n[p]; b++)
        if (sMix->key[p][b] == key)
            return b;
    return -1;
}

static inline int TileX(int p) { return (p >> 6 & 7) * 8 + (p & 7); }        // pixel p of a 64x64 cell of 8x8 tiles
static inline int TileY(int p) { return (p >> 9) * 8 + (p >> 3 & 7); }

// where a face has pixels (brows, eyes, mouth), a little more below: the Face tab's cards leave the fringe off there
static Crop FaceBox(const Layer *l)
{
    Crop f = { 64, 64, 0, 0, 0, 0, 0 };
    for (int p = 0; p < 64 * 64; p++)
        if (l->px[p >> 1] >> (p & 1) * 4 & 15) {
            int x = TileX(p), y = TileY(p);
            if (x < f.x0) f.x0 = (u8)x;
            if (x >= f.x1) f.x1 = (u8)(x + 1);
            if (y < f.y0) f.y0 = (u8)y;
            if (y >= f.y1) f.y1 = (u8)(y + 1);
        }
    f.y0 -= f.y0 > 0 && f.y0 < 64;
    f.y1 += 3;
    return f;
}

static bool Thumb(int i)                // true: files were read for it (enough for this frame)
{
    u32 lay[STARTER_OUTFIT_MAX + 3];
    int n = 0, p, bank[STARTER_OUTFIT_MAX + 3];
    Crop c;
    bool read = false;
    if (!sMix || !sLay || !sGfx[i] || !Spec(i, lay, &n, &c))
        return false;
    for (p = 0; p < PALS; p++) {        // the first palette with room for the colours it lacks
        int more = 0;
        for (int j = 0; j < n; j++)
            more += Bank(p, lay[j]) < 0;
        if (sMix->n[p] + more <= 16)
            break;
    }
    if (p == PALS)
        return false;
    memset(sMix->px, 0, sizeof sMix->px);
    Crop face = { 0 };
    for (int j = 0; j < n; j++) {
        bank[j] = Bank(p, lay[j]);
        if (bank[j] < 0) {
            bank[j] = sMix->n[p]++;
            sMix->key[p][bank[j]] = lay[j];
        }
        const Layer *l = GetLayer(lay[j], &read);
        if (!l)
            continue;                   // (unreadable: that piece doesn't show, as on the big hero)
        if (sPage == TAB_FACE && lay[j] >> 16 == L_FACE)
            face = FaceBox(l);
        bool fringe = sPage == TAB_FACE && lay[j] >> 16 == L_HAIR;
        for (int b = 0; b < FRAME_B; b++) {
            u8 v = l->px[b], lo = v & 15, hi = v >> 4;
            if (fringe && v) {
                int y = TileY(b * 2), x = TileX(b * 2);
                if (y >= face.y0 && y < face.y1) {
                    if (x >= face.x0 && x < face.x1 && sMix->px[b * 2]) lo = 0;
                    if (x + 1 >= face.x0 && x + 1 < face.x1 && sMix->px[b * 2 + 1]) hi = 0;
                }
            }
            if (lo)
                sMix->px[b * 2] = lo == l->erase ? 0 : (u8)(bank[j] << 4 | lo);
            if (hi)
                sMix->px[b * 2 + 1] = hi == l->erase ? 0 : (u8)(bank[j] << 4 | hi);
        }
        Colours(lay[j], &sMix->col[p][bank[j] * 16]);
    }
    for (int y = 0; y < 64; y++)        // only the part its card shows
        for (int x = 0; x < 64; x++)
            if (x < c.x0 || x >= c.x1 || y < c.y0 || y >= c.y1)
                sMix->px[((y >> 3) * 8 + (x >> 3)) * 64 + (y & 7) * 8 + (x & 7)] = 0;
    DC_FlushRange(sMix->px, sizeof sMix->px);
    dmaCopy(sMix->px, sGfx[i], sizeof sMix->px);
    sPalDirty = true;
    if (c.z > 1)                        // an affine sprite in a 128x128 box, grown from its middle
        oamRotateScale(&oamSub, c.z, 0, (1 << 8) / c.z, (1 << 8) / c.z);
    int x = c.z == 1 ? c.x - c.x0 : c.x - 64 - (c.x0 - 32) * c.z, y = c.z == 1 ? c.y - c.y0 : c.y - 64 - (c.y0 - 32) * c.z;
    oamSet(&oamSub, SOAM_CELL_FIRST + i, x, y, 1, kPalSlot[p], SpriteSize_64x64, SpriteColorFormat_256Color, sGfx[i],
           c.z > 1 ? c.z : -1, c.z > 1, false, false, false, false);
    return read;
}

static void ThumbsStart(void)           // this page's from the first again
{
    ThumbsHide();
    if (sMix)
        memset(sMix->n, 0, sizeof sMix->n);
    sNext = 0;
}

// ------------------------------------------------------------------ drawing
#define NIGHT TEXT_CAMP_NIGHT
static void Rim(Box b, u8 c)
{
    Text_FillRect(b.x + 1, b.y, b.w - 2, 1, c);
    Text_FillRect(b.x + 1, b.y + b.h - 1, b.w - 2, 1, c);
    Text_FillRect(b.x, b.y + 1, 1, b.h - 2, c);
    Text_FillRect(b.x + b.w - 1, b.y + 1, 1, b.h - 2, c);
}

static void Glow(Box b, bool stone)     // the firelight in the picked card: the hero selection's three steps, brightest in the middle
{
    static const u8 kB[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    static u8 xs[256], ys[256], cs[256];
    int rx = b.w * 5 / 8, ry = b.h * 3 / 4;
    for (int y = b.y + 1; y < b.y + b.h - 1; y++) {
        int n = 0, dy = (y - b.y - b.h * 9 / 16) * 64 / ry;
        for (int x = b.x + 1; x < b.x + b.w - 1; x++) {
            int sx = x - b.x, sy = y - b.y;             // Hardcore's headstone and its grass stay (create_art.py mode)
            if (stone && (sy >= 56 ? sx >= 38 && sx < 76 && sy < 60 : sy >= 10 && sx >= (sy < 13 ? 45 : 42) && sx < (sy < 13 ? 69 : 72)))
                continue;
            int dx = (x - b.x - b.w / 2) * 64 / rx, v = 58 - (dx * dx + dy * dy) / 90;
            int s = (v + kB[y & 3][x & 3]) / 16;
            xs[n] = (u8)x, ys[n] = (u8)y, cs[n++] = (u8)(TEXT_CAMP_GLOW1 + (s > 3 ? 2 : s < 2 ? 0 : s - 1));
        }
        Text_Plots(xs, ys, cs, n);
    }
}

static int BigWidth(const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += gFontAdvance[Text_GlyphIndex((u8)*s)] * 2;
    return w;
}

static void Big(int x, int y, const char *s, u8 c)      // the game's letters at twice their size
{
    for (int pass = 0; pass < 2; pass++) {
        int xx = x + (pass ? 0 : 2), yy = y + (pass ? 0 : 2);
        for (const char *p = s; *p; p++) {
            int g = Text_GlyphIndex((u8)*p);
            for (int r = 0; r < FONT_CELL_H; r++)
                for (int k = 0, bits = gFontRows[g * FONT_CELL_H + r]; k < 8; k++)
                    if (bits & 0x80 >> k) {
                        int k0 = k;
                        while (k < 7 && bits & 0x80 >> (k + 1))
                            k++;
                        Text_FillRect(xx + k0 * 2, yy + r * 2, (k - k0 + 1) * 2, 2, pass ? c : TC_SHADOW);
                    }
            xx += gFontAdvance[g] * 2;
        }
    }
}

static void Small(int cx, int y, const char *s, u8 c)
{
    Text_SetSmall(true);
    Text_DrawCentered(cx, y, s, c);
    Text_SetSmall(false);
}

static void DrawFrame(void)
{
    if (!sFrame || sAt >= ZoneN(sZone))
        return;
    Box b = At(sZone, sAt);
    Rim(b, TC_WHITE);
    if (Picked(sZone, sAt))
        Rim((Box){ (s16)(b.x + 1), (s16)(b.y + 1), (s16)(b.w - 2), (s16)(b.h - 2) }, TC_GOLD);
}

static void DrawName(void)
{
    char b[16];
    int w = BigWidth(sH->name), n = (int)strlen(sH->name);
    Big(128 - w / 2, 7, sH->name, TC_WHITE);
    Text_FillRect(128 + w / 2 + 2, 11, 2, 17, TC_GOLD);
    snprintf(b, sizeof b, "%d/12", n);
    Text_SetSmall(true);
    Text_DrawRight(217, 27, b, TC_MUTED);
    Text_SetSmall(false);
    for (int i = 0; i < K_SHIFT; i++) {
        char c[2] = { kKeys[i], 0 };
        if (sShift && c[0] >= 'a')
            c[0] -= 32;
        Box k = At(Z_KEY, i);
        Big(k.x + (k.w - BigWidth(c)) / 2 + 1, k.y + 2, c, TC_WHITE);
    }
    static const char *const kFn[] = { "Shift", "Space", "Delete", "Back", "Done" };
    for (int i = 0; i < 5; i++) {
        Box k = At(Z_KEY, K_SHIFT + i);
        Text_DrawCentered(k.x + k.w / 2, k.y + (k.h - 12) / 2, kFn[i], i == 4 ? TC_GREEN : !i && sShift ? TC_GOLD : TC_WHITE);
    }
}

static void DrawTabs(void)
{
    char b[32];
    Text_DrawCentered(112, 6, sH->name[0] ? sH->name : "No name", sH->name[0] ? TC_WHITE : TC_MUTED);
    for (int i = 0; i < 5; i++)
        Text_DrawCentered(30 + i * 49, 30, kTab[i], i == sPage ? TC_WHITE : TC_MUTED);
    Text_DrawCentered(41, 174, "Back", TC_WHITE);
    Text_DrawCentered(201, 174, sH->name[0] ? "Begin" : "Name first", sH->name[0] ? TC_GREEN : TC_MUTED);
    if (sLine) {                        // an origin, in the two halves of its line
        const char *c = strchr(sLine, ':');
        int n = c ? (int)(c - sLine) : (int)strlen(sLine);
        snprintf(b, sizeof b, "%.*s", n, sLine);
        Small(114, 174, b, TC_GOLD);
        if (c)
            Small(114, 182, c + 2, TC_WHITE);
    }
    for (int i = 0; i < Cards(); i++) {
        Box k = At(Z_CARD, i);
        bool on = Picked(Z_CARD, i);
        if (on) {
            Glow(k, sPage == TAB_MODE && i);
            Rim(k, TC_GOLD);
        }
        int cx = k.x + k.w / 2;
        u8 ink = on ? TC_WHITE : TC_MUTED;
        if (sPage == TAB_BODY) {
            if (on) {
                Text_FillRect(k.x + 1, k.y + 61, k.w - 2, 15, TEXT_CAMP_GLOW1 + 1);
                Text_FillRect(k.x + 1, k.y + 60, k.w - 2, 1, TC_GOLD);
            }
            Text_DrawCentered(cx, k.y + 62, i ? "Female" : "Male", on ? TC_GOLD : TC_WHITE);
        } else if (sPage == TAB_OUTFIT) {
            if (on)
                Text_FillRect(k.x + 17, k.y + 44, 23, 2, TC_SHADOW);
            Small(cx, k.y + 48, gStarterOutfits[i].name, ink);
        } else if (sPage == TAB_MODE) {
            static const char *const kWords[2][4] = { { "A fallen hero", "wakes again", "at half HP." },
                                                      { "One life.", "A fall is final.", "The hero stays as", "a memorial." } };
            if (on && !i)
                Text_FillRect(k.x + 43, 109, 28, 2, TC_SHADOW);
            Text_DrawCentered(cx, 113, i ? "Hardcore" : "Normal", !on ? TC_MUTED : i ? TC_RED : TC_GREEN);
            for (int r = 0; r < 4 && kWords[i][r]; r++)
                Small(cx, 128 + r * 8, kWords[i][r], ink);
        }
    }
    if (ZoneN(Z_SWATCH)) {
        Text_SetSmall(true);
        Text_Draw(12, 131, sPage == TAB_BODY ? "Skin" : sPage == TAB_HAIR ? "Hair colour" : "Eyes", TC_WHITE);
        if (sPage == TAB_HAIR) {
            snprintf(b, sizeof b, "%d/%d", sHairPage + 1, (sHairN + HAIR_PAGE - 1) / HAIR_PAGE);
            Text_DrawRight(243, 131, b, TC_WHITE);
        }
        Text_SetSmall(false);
        for (int i = 0; i < 8; i++)
            if (Picked(Z_SWATCH, i)) {
                Box k = At(Z_SWATCH, i);
                Rim(k, TC_GOLD);
                Rim((Box){ (s16)(k.x + 1), (s16)(k.y + 1), (s16)(k.w - 2), (s16)(k.h - 2) }, TC_GOLD);
            }
    }
}

static bool sPicOk;                     // this page's picture is up (or on its way)
static void Draw(void)
{
    Text_FillRect(0, 0, 256, 192, sPicOk ? TC_CLEAR : NIGHT);
    if (!sPicOk)                        // no picture (out of memory): the same page in plain cards
        for (int z = 0; z < ZONES; z++)
            for (int i = 0; i < ZoneN(z); i++) {
                Box b = At(z, i);
                Text_Pill(b.x, b.y, b.w, b.h, TC_CHIP_OFF, TC_CHIP_EDGE);
            }
    if (sPage == PAGE_NAME)
        DrawName();
    else
        DrawTabs();
    DrawFrame();
}

void Create_Redraw(void) { sDirty = true; }
void Create_SetLine(const char *line) { sLine = line; sDirty = true; }

// ------------------------------------------------------------------ the picture
#define PIC_MAP  ((u16 *)((u8 *)BG_GFX_SUB + 3 * 0x800))
#define PIC_TILES ((u16 *)((u8 *)BG_GFX_SUB + 6 * 0x4000))
#define PIC_BLANK 1023
static u8 *sPic;                        // read, waiting for the V-blank
static bool sBgOn;
static u16 sOldCnt;

static void ReadPic(void)
{
    char path[32];
    u32 size = 0;
    snprintf(path, sizeof path, "ui/bd_cr_%s.bin", kPic[sPage]);
    free(sPic);
    sPic = Asset_Load(path, &size);
    if (sPic && (size < 10 + 384 + 1536 || memcmp(sPic, "MKF1", 4) || sPic[5] != 12 ||
                 *(u16 *)(sPic + 6) + *(u16 *)(sPic + 8) > PIC_BLANK || size < 10u + 384 + 1536 + *(u16 *)(sPic + 8) * 32u)) {
        free(sPic);
        sPic = NULL;
    }
    sPicOk = sPic != NULL;
    if (sPic)
        DC_FlushRange(sPic, size);
    else
        Log("create: no picture for %s", kPic[sPage]);
}

static void PicOff(void)
{
    if (!sBgOn)
        return;
    sBgOn = false;
    REG_BG2CNT_SUB = sOldCnt;
    dmaFillHalfWords(0, PIC_MAP, 0x800);
}

void Create_Vblank(void)
{
    if (sClosing) {
        sClosing = false;
        PicOff();
        Ui_Box(0, 0, 32, 24, gUi9_panel);
    }
    if (sPic) {
        const u16 *p = (const u16 *)(sPic + 10);
        for (int b = 0; b < 12; b++)
            for (int i = 1; i < 16; i++)
                BG_PALETTE_SUB[(b + 1) * 16 + i] = p[b * 16 + i];
        dmaCopyHalfWords(3, sPic + 10 + 384, PIC_MAP, 1536);
        for (int i = 32 * 24; i < 32 * 32; i++)
            PIC_MAP[i] = PIC_BLANK;
        dmaCopyHalfWords(3, sPic + 10 + 384 + 1536, PIC_TILES + *(u16 *)(sPic + 6) * 16, *(u16 *)(sPic + 8) * 32u);
        dmaFillHalfWords(0, PIC_TILES + PIC_BLANK * 16, 32);
        if (!sBgOn) {
            sOldCnt = REG_BG2CNT_SUB;
            sBgOn = true;
            Ui_ClearPanelRows(0, 24);
        }
        REG_BG2CNT_SUB = (u16)(BG_32x32 | BG_COLOR_16 | BG_MAP_BASE(3) | BG_TILE_BASE(6) | BG_PRIORITY(3));
        free(sPic);
        sPic = NULL;
    }
    if (sPalDirty && sMix) {
        sPalDirty = false;
        DC_FlushRange(sMix->col, sizeof sMix->col);
        vramSetBankI(VRAM_I_LCD);
        for (int p = 0; p < PALS; p++)
            if (sMix->n[p])
                dmaCopy(sMix->col[p], (u16 *)VRAM_I + kPalSlot[p] * 256, 512);
        vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
    }
}

void Create_Tick(void)
{
    if (!sOpen)
        return;
    if (sPage != sShown) {              // a new page: picture and words together at the next V-blank, its heroes after
        ThumbsStart();
        ReadPic();
        sShown = sPage;
        sDirty = true;
    } else {
        for (int k = 0; k < 2 && sNext < THUMBS; k++)
            if (Thumb(sNext++))
                break;
    }
    if (sDirty)
        Draw();
    sDirty = false;
}

// ------------------------------------------------------------------ open, close
void Create_Open(CreateHero *h)
{
    sH = h;
    srand((unsigned)(REG_VCOUNT | cpuGetTiming() << 8) ^ (unsigned)time(NULL));
    for (int g = 0; g < 2; g++) {       // each body's first cut and face, unless the look has its own
        for (int i = LOOK_HAIR_COUNT - 1; i >= 0; i--)
            if (Create_Fits(&gLookHairs[i], (u8)g))
                sKeepHair[g] = (u8)i;
        for (int i = LOOK_FACE_COUNT - 1; i >= 0; i--)
            if (Create_Fits(&gLookFaces[i], (u8)g))
                sKeepFace[g] = (u8)i;
    }
    sHairPage = 0;
    Lists();
    h->name[0] = 0;
    RandomName();
    sPage = TAB_BODY;
    sShown = -1;
    sLine = NULL;
    sFrame = sClosing = false;
    sZone = Z_CARD;
    sAt = 0;
    SubGfx_TreeIconsFree();             // the cards' class icons: their sprites are this page's now
    ThumbsOpen();
    sOpen = true;
    Create_Tick();
}

void Create_Close(bool now)
{
    if (!sOpen)
        return;
    sOpen = false;
    ThumbsFree();
    free(sPic);
    sPic = NULL;
    sClosing = true;
    if (now)
        Create_Vblank();
}

// ------------------------------------------------------------------ input
static char sWas[13];                   // the name before the keyboard opened

static void OpenName(void)
{
    memcpy(sWas, sH->name, sizeof sWas);
    sPage = PAGE_NAME;
    sZone = Z_KEY;
    sAt = 0;
    sShift = !sH->name[0];
}

static u32 LeaveName(bool done)
{
    int n = (int)strlen(sH->name);
    while (n && sH->name[n - 1] == ' ')
        sH->name[--n] = 0;
    if (!done)
        memcpy(sH->name, sWas, sizeof sWas);
    sPage = TAB_BODY;
    sZone = Z_TOP;
    sAt = 0;
    return CR_NAME | (done ? CR_DONE : 0);
}

static u32 Key(int k)
{
    int n = (int)strlen(sH->name);
    if (k < K_SHIFT || k == K_SPACE) {
        char c = k == K_SPACE ? ' ' : kKeys[k];
        if (n >= 12 || (c == ' ' && (!n || sH->name[n - 1] == ' ')))
            return 0;
        if (sShift && c >= 'a')
            c -= 32;
        sH->name[n] = c;
        sH->name[n + 1] = 0;
        sShift = c == ' ';              // a capital first and after a space, then lower case
        return CR_NAME;
    }
    switch (k) {
    case K_SHIFT:
        sShift = !sShift;
        return 0;
    case K_DELETE:
        if (n)
            sH->name[n - 1] = 0;
        sShift = n <= 1;
        return n ? CR_NAME : 0;
    case K_DICE:
        RandomName();
        return CR_NAME;
    }
    return LeaveName(k == K_DONE);
}

static void Tab(int t)
{
    if (t == sPage)
        return;
    sPage = t;
    sZone = Z_CARD;
    sAt = 0;
    for (int i = 0; i < Cards(); i++)
        if (Picked(Z_CARD, i))
            sAt = i;
}

static void HairPage(int d)
{
    int n = (sHairN + HAIR_PAGE - 1) / HAIR_PAGE;
    if (n < 2)
        return;
    sHairPage = (sHairPage + d + n) % n;
    ThumbsStart();
}

static u32 Press(int z, int i)          // a tap on it, or A with the frame there
{
    PlayerLook k = sH->look;
    switch (z) {
    case Z_KEY:
        return Key(i);
    case Z_TABS:
        Tab(i);
        return 0;
    case Z_ARROW:
        HairPage(i ? 1 : -1);
        return 0;
    case Z_BOT:
        if (!i)
            return CR_BACK;
        if (sH->name[0])
            return CR_BEGIN;
        OpenName();
        return 0;
    case Z_TOP:
        if (!i) {
            OpenName();
            return 0;
        }
        RandomLook();
        ThumbsStart();
        return CR_LOOK | CR_OUTFIT;
    case Z_SWATCH:
        *(sPage == TAB_BODY ? &sH->look.skin : sPage == TAB_HAIR ? &sH->look.hairColor : &sH->look.eyeColor) = (u8)i;
        if (memcmp(&k, &sH->look, sizeof k))
            Recolour();
        break;
    case Z_CARD:
        switch (sPage) {
        case TAB_BODY: if (i != (k.gender != 0)) SetGender((u8)i); break;
        case TAB_HAIR: sH->look.hair = sHairs[sHairPage * HAIR_PAGE + i]; break;
        case TAB_FACE: sH->look.face = sFaces[i]; break;
        case TAB_MODE: sH->hardcore = i; return 0;
        case TAB_OUTFIT: {
            bool same = sH->outfit == i;
            sH->outfit = (u8)i;
            return same ? 0 : CR_OUTFIT;
        }
        }
        break;
    }
    return memcmp(&k, &sH->look, sizeof k) ? CR_LOOK : 0;
}

static void MoveKeys(u16 down)
{
    static const u8 kFirst[4] = { 0, 10, 19, K_SHIFT }, kLen[4] = { 10, 9, 9, 3 };
    int r = sAt < 10 ? 0 : sAt < 19 ? 1 : sAt < K_SHIFT ? 2 : 3, d = !!(down & KEY_RIGHT) - !!(down & KEY_LEFT);
    if (sAt == K_DICE) {
        if (down & KEY_DOWN)
            sAt = 0;
        return;
    }
    if (sAt >= K_BACK) {                // Back, Done
        if (d)
            sAt = sAt == K_BACK ? K_DONE : K_BACK;
        if (down & KEY_UP)
            sAt = sAt == K_BACK ? K_SHIFT : K_DELETE;
        return;
    }
    int i = sAt - kFirst[r];
    if (d)
        sAt = kFirst[r] + (i + d + kLen[r]) % kLen[r];
    int v = !!(down & KEY_DOWN) - !!(down & KEY_UP);
    if (!v)
        return;
    if (r + v < 0)
        sAt = K_DICE;
    else if (r + v > 3)
        sAt = i < 2 ? K_BACK : K_DONE;
    else if (r + v == 3)
        sAt = i < 2 ? K_SHIFT : i < 7 ? K_SPACE : K_DELETE;
    else if (r == 3)
        sAt = 19 + (i == 0 ? 0 : i == 1 ? 4 : 8);
    else
        sAt = kFirst[r + v] + (i < kLen[r + v] ? i : kLen[r + v] - 1);
}

static void Move(u16 down)
{
    int c = Cols(), n = Cards(), d = !!(down & KEY_RIGHT) - !!(down & KEY_LEFT), v = !!(down & KEY_DOWN) - !!(down & KEY_UP);
    if (d) {
        if (sZone == Z_TOP || sZone == Z_BOT)
            sAt ^= 1;
        else if (sZone == Z_SWATCH)
            sAt = (sAt + d + 8) % 8;
        else if (sAt % c + d >= 0 && sAt % c + d < c && sAt + d < n)
            sAt += d;
        else if (sPage == TAB_HAIR) {   // past the edge: the next page of cuts
            HairPage(d);
            sAt = sAt / c * c + (d > 0 ? 0 : c - 1);
            if (sAt >= Cards())
                sAt = Cards() - 1;
        }
    }
    if (v > 0) {
        if (sZone == Z_TOP)
            sZone = Z_CARD, sAt = sAt ? c - 1 : 0;
        else if (sZone == Z_CARD && sAt + c < n)
            sAt += c;
        else if (sZone == Z_CARD && ZoneN(Z_SWATCH))
            sZone = Z_SWATCH, sAt = sAt % c * 8 / c;
        else if (sZone != Z_BOT)
            sAt = sZone == Z_SWATCH ? sAt > 3 : sAt % c * 2 >= c, sZone = Z_BOT;
    } else if (v < 0) {
        int last = (n - 1) / c * c;
        if (sZone == Z_CARD && sAt >= c)
            sAt -= c;
        else if (sZone == Z_CARD)
            sAt = sAt == c - 1, sZone = Z_TOP;
        else if (sZone == Z_BOT && ZoneN(Z_SWATCH))
            sZone = Z_SWATCH, sAt = sAt ? 5 : 1;
        else if (sZone == Z_SWATCH || sZone == Z_BOT) {
            int col = sZone == Z_BOT ? sAt * (c - 1) : sAt * c / 8;
            sZone = Z_CARD;
            sAt = last + col < n ? last + col : n - 1;
        }
    }
}

u32 Create_Input(u16 down, bool tap, int tx, int ty)
{
    if (!sOpen || sPage != sShown)
        return 0;
    int page = sPage;
    u32 did = 0;
    if (tap) {
        for (int z = 0; z < ZONES; z++)
            for (int i = 0; i < ZoneN(z); i++) {
                Box b = At(z, i);
                if (tx < b.x || tx >= b.x + b.w || ty < b.y || ty >= b.y + b.h)
                    continue;
                sFrame = false;
                if (z != Z_TABS && z != Z_ARROW)
                    sZone = z, sAt = i;
                did = Press(z, i);
                sDirty = true;
                Sfx_Play(did & (CR_BEGIN | CR_DONE) ? SND_CONFIRM : did & CR_BACK ? SND_MENU_CLOSE : SND_CURSOR);
                return did;
            }
        return 0;
    }
    if (!(down & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R | KEY_START | KEY_SELECT)))
        return 0;
    if (down & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)) {
        if (sFrame && page == PAGE_NAME)
            MoveKeys(down);
        else if (sFrame)
            Move(down);
        sFrame = true;                  // (the first press shows where it stands)
    } else if (page == PAGE_NAME) {
        if (down & KEY_START) did = Key(K_DONE);
        else if (down & KEY_B) did = Key(sH->name[0] ? K_DELETE : K_BACK);
        else if (down & KEY_X) did = Key(K_DICE);
        else if (down & (KEY_L | KEY_R | KEY_SELECT)) Key(K_SHIFT);
        else if (down & KEY_Y) did = Key(K_SPACE);
        else if (sFrame) did = Key(sAt);
        sFrame = true;
    } else {
        if (down & KEY_START) did = Press(Z_BOT, 1);
        else if (down & KEY_B) did = CR_BACK;
        else if (down & KEY_X) did = Press(Z_TOP, 1);
        else if (down & KEY_Y) OpenName();
        else if (down & (KEY_L | KEY_R)) Tab((page + (down & KEY_R ? 1 : 4)) % 5);
        else if (sFrame && (down & KEY_A)) did = Press(sZone, sAt);
        sFrame |= !!(down & KEY_A);
    }
    sDirty = true;
    Sfx_Play(did & (CR_BEGIN | CR_DONE) ? SND_CONFIRM : did & CR_BACK ? SND_MENU_CLOSE : SND_CURSOR);
    return did;
}
