#include "heirloom.h"
#include "gearlevel.h"
#include "legacy.h"
#include "rep.h"
#include "testmode.h"
#include "quest.h"
#include "sfx.h"
#include "talent.h"
#include "drops.h"
#include "favor.h"
#include "player.h"
#include "gearpower.h"
#include "petbattle.h"
#include "heat.h"
#include "prof.h"
#include "festival.h"
#include "mysterybox.h"
#include "portal.h"
#include "croft.h"
#include "gen/tables.h"
#include "enchfx.h"
#include "storage.h"
#include "wardrobe.h"
#include "catchup.h"
#include "feel.h"
#include "mount.h"
#include "rune.h"
#include "event.h"
#include "achieve.h"
#include "pet.h"
#include "companion.h"
#include "petcare.h"
#include "recall.h"
#include "npc.h"
#include "scene.h"
#include "vision.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "asset.h"
#include "gfx.h"
#include "inventory.h"
#include "level.h"
#include "mob.h"
#include "bossfight.h"
#include "boon.h"
#include "death.h"
#include "dmgnum.h"
#include "fx.h"
#include "formgear.h"
#include "autohunt.h"
#include "save.h"
#include "skill.h"
#include "borrow.h"
#include "text.h"
#include "ui_common.h"
#include "world.h"
#include "ui_upgrade.h"
#include "dungeon.h"
#include "game.h"
#include "aura.h"
#include "life.h"
#include "minigame.h"
#include "ailment.h"
#include "debuff.h"
#include "log.h"
#include "autohunt.h"
#include "weaponskill.h"
#include "glint.h"

Player gPlayer;

#define FRAME_BYTES_8BPP (PLAYER_CELL * PLAYER_CELL)
#define PLAYER_SPRITE_SIZE (PLAYER_CELL == 64 ? SpriteSize_64x64 : SpriteSize_32x32)

// Merged 8bpp frames for the current outfit (19 KB at 32x32, 4x that at 64x64). Rebuilt only on equip.
static u8 sMerged[PLAYER_FRAME_COUNT * FRAME_BYTES_8BPP] ALIGN(4);
static u16 *sVram;
static EquipLayerGfx sLayers[SLOT_COUNT];     // only [SLOT_BODY] is loaded (the gear slots: sGearFile below)
static EquipLayerGfx sLook[2];                // appearance: face, hair (palette banks 12, 13)
#define LOOK_BANK 12                          // banks 0-11 = the visible gear slots
static u8 sPose[3] = { PANIM_STAND, PANIM_WALK, PANIM_SWING };   // stand / walk / attack for the held weapon
static u8 sSitPose = PANIM_ALERT;             // the rider's pose: PANIM_SIT when everything worn has sit art

#define FRAME_TILES (PLAYER_CELL * PLAYER_CELL / 64)   // 8x8 tiles per cell (<= 64: two mask words)

// (memory) The worn gear's layer files are no longer kept in RAM. They were (one buffer per slot), and
// late gear is big: a Lv 64 Barbarian's outfit held ~74 KB (the Krakian War Helm alone 15 KB unpacked), all of it
// for a sprite that only changes when the outfit does. Character select loads the hero's outfit while the first
// map, the title's music and the select screen's art are all in RAM (~84 KB free at "world ready"), and a geared
// Lv 60+ hero ran out of memory there ("no memory for gear/krakian_war_helm.bin (15 KB), heap free 7 KB") and the
// save could not be opened. Now a slot keeps only its file name, palette, erase index and poses; the merge loads
// each file in turn, paints every frame it needs and frees it again, so a re-merge never holds more than one gear
// file. The body (skin) and the face / hair stay loaded: their palettes are re-picked from the variants and the
// class page draws them (Player_LookLayer). Re-merges are deferred to the next frame (FlushMerge), so a save
// restoring 15 slots one by one merges once, not 15 times.
static const char *sGearFile[SLOT_COUNT];          // the slot's layer file (gear slots; NULL: nothing shown)
static u16 sGearPal[SLOT_COUNT][16];
static u8 sGearErase[SLOT_COUNT], sGearPoses[SLOT_COUNT];
static u32 sGearKnown;                             // bit s: sGearPal / sGearErase / sGearPoses read for sGearFile[s]
static bool sMergeDirty;
static void Merge(void);
static u32 sMergeIoTicks, sMergeFiles;             // test mode: the merge's file reads (FlushMerge logs)

const char *Gear_Path(const char *key, char out[GEAR_PATH])
{
    if (strchr(key, '/'))
        return key;
    snprintf(out, GEAR_PATH, "gear/%s.bin", key);
    return out;
}

// Loads a LAY2 layer file (data_types.h; a path or a gear key) into L; false if it is missing, not LAY2, has the wrong frame count or
// a frame block runs past the end of the file. *noMem (if given): false because there was no RAM for it.
static bool LoadLayerFileEx(EquipLayerGfx *L, const char *file, bool *noMem)
{
    u32 size = 0;
    char path[GEAR_PATH];
    u8 *buf = Asset_Load(Gear_Path(file, path), &size);
    const LayerFileHeader *h = (const LayerFileHeader *)buf;
    if (noMem)
        *noMem = !buf;
    if (!buf || size < sizeof(LayerFileHeader) || memcmp(h->magic, "LAY2", 4) != 0 ||
        h->frameCount != PLAYER_FRAME_COUNT ||
        sizeof(LayerFileHeader) + h->variants * 32u + PLAYER_FRAME_COUNT * 2u > size) {
        free(buf);
        return false;
    }
    u32 offTab = sizeof(LayerFileHeader) + h->variants * 32u;   // the palette variants come first
    const u16 *off = (const u16 *)(buf + offTab);
    for (u32 f = 0; f < PLAYER_FRAME_COUNT; f++) {
        if (!off[f])
            continue;
        u32 at = off[f] * 4u;
        if (at < offTab + PLAYER_FRAME_COUNT * 2u || at + 8 > size) {
            free(buf);
            return false;
        }
        const u32 *m = (const u32 *)(buf + at);
        u32 n = (u32)__builtin_popcount(m[0]) + (u32)__builtin_popcount(m[1]);
#if FRAME_TILES < 64
        n += m[1] || (m[0] >> FRAME_TILES) ? 0x10000 : 0;   // a tile past the cell: reject the file
#endif
        if (at + 8 + n * 32 > size) {
            free(buf);
            return false;
        }
    }
    L->buf = buf;
    L->pal = h->pal;
    L->frameOff = off;
    L->eraseIndex = h->eraseIndex;
    L->poses = h->poses;
    return true;
}

static bool LoadLayerFile(EquipLayerGfx *L, const char *file) { return LoadLayerFileEx(L, file, NULL); }

// A gear slot's file for this merge, or false (and the slot shows nothing) when there was no RAM for it: the
// hero then wears one piece fewer on screen until the next re-merge, rather than the game stopping. A file that
// is there but malformed still stops on the error screen (a content bug).
// a page that re-merges the outfit tap after tap (the salon: every cut and colour) holds the gear files
// it reads until it closes: a merge read all eleven of a late outfit's files again, 222 of its 245 ms. Player_HoldGear.
static bool sHoldGear;
static EquipLayerGfx sHeldGear[SLOT_COUNT];
static const char *sHeldFile[SLOT_COUNT];

static void DropHeld(u32 s)
{
    free(sHeldGear[s].buf);
    sHeldGear[s] = (EquipLayerGfx){0};
    sHeldFile[s] = NULL;
}

static inline void FlushMerge(void);
void Player_HoldGear(bool on)
{
    if (!on)
        FlushMerge();                               // a last change (the salon putting your hair back) from the held files
    sHoldGear = on;
    if (!on)
        for (u32 s = 0; s < SLOT_COUNT; s++)
            DropHeld(s);
}

static bool OpenGear(u32 s, EquipLayerGfx *L)
{
    bool noMem = false;
    if (LoadLayerFileEx(L, sGearFile[s], &noMem))
        return true;
    if (!noMem)
        Asset_Fail("gear layer missing or wrong frame count", sGearFile[s]);
    Log("gear layer skipped (no memory): %s", sGearFile[s]);
    return false;
}

// Load (or clear, if file is NULL) the visual layer for one slot. The body is loaded now and kept; a gear slot only
// remembers its file (read at the next merge).
static void LoadLayer(u8 slot, const char *file)
{
    sassert(slot < 16, "visual slots must fit the 16 palette banks");
    if (slot != SLOT_BODY) {
        if (file != sGearFile[slot] || !(sGearKnown & BIT(slot)))
            sGearKnown &= ~BIT(slot);
        sGearFile[slot] = file;
        sMergeDirty = true;
        return;
    }
    EquipLayerGfx *L = &sLayers[slot];
    free(L->buf);
    *L = (EquipLayerGfx){0};
    if (file && !LoadLayerFile(L, file))
        Asset_Fail("gear layer missing or wrong frame count", file);
}

// The palette, erase index and poses of every gear slot whose file changed: each file is opened alone and freed.
static void ReadGearInfo(void)
{
    for (u32 s = 0; s < SLOT_COUNT; s++) {
        if (s == SLOT_BODY || !sGearFile[s] || (sGearKnown & BIT(s)))
            continue;
        // only the header is unpacked (its palette, erase index and poses): the whole file is read and
        // checked when it is painted, a moment later in the same merge
        AssetLz z;
        u32 size = 0;
        char path[GEAR_PATH];
        u8 *raw = Asset_LzOpen(&z, Gear_Path(sGearFile[s], path), &size);
        bool ok = raw && size >= sizeof(LayerFileHeader) && Asset_LzUpto(&z, sizeof(LayerFileHeader));
        Asset_LzClose(&z);
        const LayerFileHeader *h = (const LayerFileHeader *)raw;
        if (!ok || memcmp(h->magic, "LAY2", 4)) {
            if (raw)
                Asset_Fail("gear layer missing or wrong frame count", sGearFile[s]);
            Log("gear layer skipped (no memory): %s", sGearFile[s]);
            free(raw);
            sGearFile[s] = NULL;                    // nothing shown in this slot (logged)
            continue;
        }
        memcpy(sGearPal[s], h->pal, sizeof sGearPal[s]);
        sGearErase[s] = h->eraseIndex;
        sGearPoses[s] = h->poses;
        sGearKnown |= BIT(s);
        free(raw);
    }
}

// The slot shows a layer: *poses its LayerFileHeader.poses, *pal its 16 colours.
static bool SlotLayer(u32 s, u8 *poses, const u16 **pal)
{
    if (s == SLOT_BODY) {
        if (!sLayers[s].frameOff)
            return false;
        if (poses) *poses = sLayers[s].poses;
        if (pal) *pal = sLayers[s].pal;
        return true;
    }
    if (!sGearFile[s] || !(sGearKnown & BIT(s)))
        return false;
    if (poses) *poses = sGearPoses[s];
    if (pal) *pal = sGearPal[s];
    return true;
}

// Palette variant v of a loaded layer file (the base palette when it has none / fewer).
static const u16 *VariantPal(const u8 *buf, u8 v)
{
    const LayerFileHeader *h = (const LayerFileHeader *)buf;
    if (v >= h->variants)
        return h->pal;
    return (const u16 *)(buf + sizeof(LayerFileHeader)) + v * 16;
}

static void LoadLook(void)
{
    const PlayerLook *k = &gPlayer.look;
    for (int i = 0; i < 2; i++) {
        EquipLayerGfx *L = &sLook[i];
        free(L->buf);
        *L = (EquipLayerGfx){0};
        const LookStyle *st = i == 0 ? &gLookFaces[k->face] : &gLookHairs[k->hair];
        if (!st->art)
            continue;
        char path[40];
        snprintf(path, sizeof path, "look/%s_%lu.bin", i == 0 ? "face" : "hair", (unsigned long)st->id);
        if (!LoadLayerFile(L, path))
            Asset_Fail("look layer missing or wrong frame count", path);
        L->pal = VariantPal(L->buf, i == 0 ? k->eyeColor : k->hairColor);
    }
    if (sLayers[SLOT_BODY].buf)
        sLayers[SLOT_BODY].pal = VariantPal(sLayers[SLOT_BODY].buf, k->skin);
    static u16 sFacePal[16];                        // the face's own skin-coloured pixels take the skin too
    if (sLook[0].buf && sLook[0].pal) {
        memcpy(sFacePal, sLook[0].pal, sizeof sFacePal);
        Player_SkinFixPal(sFacePal);
        sLook[0].pal = sFacePal;
    }
}

// MapleStory faces carry a few skin-coloured pixels (lids, cheeks) drawn for the light reference skin: on a darker
// skin they showed as pale patches. Each face colour within one 15-bit step of a body reference
// colour becomes that body colour's current skin variant. Pure white (eye whites) never matches.
static bool Near15(u16 a, u16 b)
{
    for (int sh = 0; sh < 15; sh += 5) {
        int d = (int)((a >> sh) & 31) - (int)((b >> sh) & 31);
        if (d < -1 || d > 1)
            return false;
    }
    return true;
}

void Player_SkinFixPal(u16 *pal)
{
    const u8 *b = sLayers[SLOT_BODY].buf;
    if (!b)
        return;
    const u16 *ref = ((const LayerFileHeader *)b)->pal, *cur = VariantPal(b, gPlayer.look.skin);
    for (int i = 1; i < 16; i++) {
        if ((pal[i] & 0x7FFF) == 0x7FFF)
            continue;
        for (int j = 1; j < 16; j++)
            if (Near15(pal[i], ref[j])) {
                pal[i] = cur[j];
                break;
            }
    }
}

void Player_SetLook(const PlayerLook *look)
{
    PlayerLook l = *look;
    if (l.skin >= LOOK_SKIN_COUNT) l.skin = gLookRef.skin;
    if (l.hair >= LOOK_HAIR_COUNT) l.hair = gLookRef.hair;
    if (l.hairColor >= LOOK_HAIR_COLOR_COUNT) l.hairColor = gLookRef.hairColor;
    if (l.face >= LOOK_FACE_COUNT) l.face = gLookRef.face;
    if (l.eyeColor >= LOOK_EYE_COLOR_COUNT) l.eyeColor = gLookRef.eyeColor;
    gPlayer.look = l;
    LoadLook();
    if (sVram)
        Player_SetEquipMask(gPlayer.equipMask);
}

const char *Player_LookKey(u8 k, u8 *variant)
{
    static char key[24];
    const LookStyle *st = k == 0 ? &gLookFaces[gPlayer.look.face] : &gLookHairs[gPlayer.look.hair];
    if (k > 1 || !st->art)
        return NULL;
    *variant = k == 0 ? gPlayer.look.eyeColor : gPlayer.look.hairColor;
    snprintf(key, sizeof key, "look_%s_%lu", k == 0 ? "face" : "hair", (unsigned long)st->id);
    return key;
}

u8 Player_SkinVariant(void) { return gPlayer.look.skin; }

// Weapon poses: 2H swords, spears, polearms and crossbows are held in stand2-type poses (bows and
// crossbows shoot). The visible weapon picks them; a pose is used only when everything worn has art for it,
// else that one falls back to the one-handed pose.
// A shield doesn't choose: most have no picture in the two-handed poses, and falling back took the weapon
// out of the hero's hands (it has no one-handed picture). The weapon shows; the shield shows in the poses it is drawn in.
static bool WornHavePose(u8 anim)
{
    u8 bit = BIT(anim - PANIM_STAND2);
    for (u32 s = 0; s < SLOT_COUNT; s++) {
        u8 poses;
        if (s != SLOT_SHIELD && SlotLayer(s, &poses, NULL) && (gPlayer.equipMask & BIT(s)) && !(poses & bit))
            return false;
    }
    for (u32 s = 0; s < 2; s++)
        if (sLook[s].frameOff && !(sLook[s].poses & bit))
            return false;
    return true;
}

static void PickPoses(void)
{
    sSitPose = WornHavePose(PANIM_SIT) ? PANIM_SIT : PANIM_ALERT;
    u16 w = Player_ShownItem(SLOT_WEAPON);
    const WeaponTypeData *t = &gWeaponTypes[w == ITEM_NONE ? gClasses[gPlayer.classId].unarmed : gItems[w].weaponType];
    const u8 want[3] = { t->stand, t->walk, t->attack }, def[3] = { PANIM_STAND, PANIM_WALK, PANIM_SWING };
    for (int k = 0; k < 3; k++)
        sPose[k] = want[k] < PANIM_STAND2 || WornHavePose(want[k]) ? want[k] : def[k];
}

u8 Player_PoseAnim(u8 anim)
{
    return anim == PANIM_STAND ? sPose[0] : anim == PANIM_WALK ? sPose[1] : anim == PANIM_SWING ? sPose[2]
         : anim == PANIM_SIT ? sSitPose : anim;
}

#define WALK_SPEED   FX(1.35)
#define WALK_ACCEL   FX(0.225)
#define FRICTION     FX(0.375)
#define AIR_ACCEL    FX(0.12)
#define JUMP_VEL     FX(-5.1)
#define ROPE_SPEED   FX(1.125)
#define LADDER_SPEED FX(1.25)              // MAP_TEMPLATES.md s5.2: ladders climb faster, vines slower
#define VINE_SPEED   FX(1.0)
#define ROPE_JUMP_VX FX(1.5)
#define ROPE_JUMP_VY FX(-3.3)
// MapleStory's knockback
// is a shove with a little hop, not a launch: 2.1 / -3.0 carried the hero a body length, often off the ledge.
// The blink after a hit stays 1.5 s (2 s read as constant flashing: "the flashing is a real eye sore"), and the
// shove is a touch bigger than the first pass (1.2 / -1.8: "make the knock back the tiniest bit more").
#define HIT_KNOCK_VX FX(1.5)
#define HIT_KNOCK_VY FX(-2.1)
#define INVULN_TICKS 90

#define BTN_JUMP   KEY_B

// ------------------------------------------------------------------ gfx

// The hero's palette banks are staged here and written in the vertical blank together with the merged frame
// (Player_UploadFrame): written straight away (as before) the new colours showed on the old pixels for a
// frame or two whenever an outfit changed.
static u16 sPalStage[256];
static u32 sPalBanks;                                       // bit b: bank b (16 colours) staged

static void StageBank(u32 bank, const u16 *pal)
{
    memcpy(&sPalStage[bank * 16], pal, 32);
    sPalBanks |= BIT(bank);
}

void Player_SetEquipMask(u32 mask)
{
    gPlayer.equipMask = mask | BIT(SLOT_BODY);
    sMergeDirty = true;                             // merged once, at the next frame (FlushMerge)
}

// The outfit's frames, if anything changed since the last merge (the frame's upload and the readers of the merged
// frames ask first).
static inline void FlushMerge(void)
{
    if (!sMergeDirty)
        return;
    if (!gTest.on) {
        Merge();
        return;
    }
    cpuStartTiming(2);                              // test mode: the merge's time in the log
    sMergeIoTicks = sMergeFiles = 0;
    Merge();
    u32 t = cpuGetTiming();
    Log("test: outfit merge %lu us (gear files %lu: %lu us)", (unsigned long)(t * 1000ull / 33514),
        (unsigned long)sMergeFiles, (unsigned long)(sMergeIoTicks * 1000ull / 33514));
}

// One 4bpp layer's needed frames painted over sMerged (bk: its palette bank * 16).
static void PaintLayer(const EquipLayerGfx *L, u8 bk, const bool *need)
{
    for (u32 f = 0; f < PLAYER_FRAME_COUNT; f++) {
        if (!need[f] || !L->frameOff[f])
            continue;                               // not shown, or nothing of this layer in this frame
        u8 *dst = &sMerged[f * FRAME_BYTES_8BPP];
        const u32 *blk = (const u32 *)(L->buf + L->frameOff[f] * 4u);   // word aligned (LoadLayerFile)
        const u32 *src = blk + 2;                   // the mask's tiles, 8 words (8 rows of 8 px) each
        u8 er = L->eraseIndex;
        for (u32 t = 0; t < FRAME_TILES; t++) {
            if (!((blk[t >> 5] >> (t & 31)) & 1))
                continue;                           // an empty 8x8 tile
            u8 *dt = dst + t * 64;
            for (u32 w = 0; w < 8; w++) {
                u32 v = *src++;
                if (!v)
                    continue;                       // 8 transparent pixels
                u8 *d = dt + w * 8;
                for (u32 p = 0; p < 8; p++, v >>= 4) {
                    u8 a = v & 0xF;
                    if (a)
                        d[p] = a == er ? 0 : (u8)(bk + a);
                }
            }
        }
    }
}

static void Merge(void)
{
    sMergeDirty = false;

    // Merge 4bpp layers back-to-front into 8bpp. Tile order is identical in
    // both formats, so byte i of a 4bpp tile maps to bytes 2i, 2i+1 of the 8bpp one.
    // the frames either pose set might play: the base poses, the held weapon type's own stand / walk /
    // attack, sit and alert. Which set shows (PickPoses) needs every worn piece's poses, read from the files painted
    // below, so both are painted and each file is opened once per merge (it was opened twice: header, then paint,
    // ~17 ms an open; a late outfit's merge took 420 ms)
    static bool need[PLAYER_FRAME_COUNT];
    memset(need, 0, sizeof need);
    {
        u16 w = Player_ShownItem(SLOT_WEAPON);
        const WeaponTypeData *t = &gWeaponTypes[w == ITEM_NONE ? gClasses[gPlayer.classId].unarmed : gItems[w].weaponType];
        u8 extra[5] = { t->stand, t->walk, t->attack, PANIM_SIT, PANIM_ALERT };
        for (u32 a = 0; a < PANIM_STAND2 + 5; a++) {
            const AnimRange *r = &gPlayerGfx.anims[a < PANIM_STAND2 ? a : extra[a - PANIM_STAND2]];
            for (u32 i = 0; i < r->count; i++)
                need[gPlayerGfx.seq[r->first + i]] = true;
        }
    }
    for (u32 f = 0; f < PLAYER_FRAME_COUNT; f++)
        if (need[f])
            memset(&sMerged[f * FRAME_BYTES_8BPP], 0, FRAME_BYTES_8BPP);

    // draw order: gear slots back to front, with face + hair before the face accessory; a gear file is open only
    // while it is painted (one layer over the next: the same pixels as painting frame by frame)
    for (u32 s = 0; s < SLOT_COUNT; s++) {
        if (s == SLOT_FACE_ACC)
            for (u32 k = 0; k < 2; k++)
                if (sLook[k].frameOff)
                    PaintLayer(&sLook[k], (u8)((LOOK_BANK + k) * 16), need);
        if (!(gPlayer.equipMask & BIT(s)) || (s == SLOT_BODY ? !SlotLayer(s, NULL, NULL) : !sGearFile[s]))
            continue;
        sassert(s < LOOK_BANK, "visible gear slots must use banks 0-11");
        if (s == SLOT_BODY) {
            PaintLayer(&sLayers[s], (u8)(s * 16), need);
            continue;
        }
        if (sHoldGear && sHeldGear[s].buf && sHeldFile[s] == sGearFile[s]) {
            PaintLayer(&sHeldGear[s], (u8)(s * 16), need);      // held: the salon's next tap
            continue;
        }
        EquipLayerGfx L;
        u32 t0 = gTest.on ? cpuGetTiming() : 0;
        bool ok = OpenGear(s, &L);
        if (gTest.on) {
            sMergeIoTicks += cpuGetTiming() - t0;
            sMergeFiles++;
        }
        if (!ok) {
            if (!(sGearKnown & BIT(s)))
                sGearFile[s] = NULL;                // never read: nothing shown in this slot (logged)
            continue;                               // no RAM for it just now: this piece not drawn (logged)
        }
        memcpy(sGearPal[s], L.pal, sizeof sGearPal[s]);     // its palette, erase index and poses (SlotLayer)
        sGearErase[s] = L.eraseIndex;
        sGearPoses[s] = L.poses;
        sGearKnown |= BIT(s);
        PaintLayer(&L, (u8)(s * 16), need);
        if (sHoldGear) {
            DropHeld(s);
            sHeldGear[s] = L;
            sHeldFile[s] = sGearFile[s];
        } else
            free(L.buf);
    }
    ReadGearInfo();                                 // a worn piece not drawn (masked off): its header, once
    PickPoses();

    // Each slot owns one 16-colour bank of ext palette 0: slot k -> 16k..16k+15.
    for (u32 s = 0; s < SLOT_COUNT; s++) {
        const u16 *pal = NULL;
        if (SlotLayer(s, NULL, &pal) && pal)
            StageBank(s, pal);
    }
    for (u32 s = 0; s < 2; s++)
        if (sLook[s].pal)
            StageBank(LOOK_BANK + s, sLook[s].pal);
    Glint_Colours(sPalStage);                       // three colours no layer uses
    sPalBanks |= BIT(1) | BIT(2) | BIT(3);
    DC_FlushRange(sMerged, sizeof(sMerged));
    gPlayer.frameDirty = true;
}

void Player_UploadFrame(void)
{
    if (sMergeDirty)                                        // merged in Player_Draw, out of the
        return;                                             // blank: the old outfit stays up one frame more
    if (sPalBanks && gPlayer.frameDirty) {                  // new colours and new pixels in the same blank
        for (u32 b = 0; b < 16; b++)
            if (sPalBanks & BIT(b))
                Gfx_WriteSpriteExtPalette(0, &sPalStage[b * 16], 16, b * 16);
        sPalBanks = 0;
    }
    const u8 *cell = &sMerged[gPlayer.curFrame * FRAME_BYTES_8BPP];
    if (gPlayer.frameDirty)
        dmaCopy(cell, sVram, FRAME_BYTES_8BPP);
    Glint_Upload(cell, sVram, gPlayer.frameDirty);
    gPlayer.frameDirty = false;
}

// ------------------------------------------------------------------ anim

// Hit reaction (MapleStory DS PlayerStateDamaged): a knockback takes the controls away for a
// moment so a hit interrupts you. Prone stab: down + basic attack on the ground, a quick low thrust.
#define HURT_LOCK_TICKS 9            // (was 14: the hit interrupts you, briefly)
#define CAST_TICKS 26        // a buff / summon's cast: the stance and the rune circle (5 frames x 5 ticks)
#define PRONE_STAB_TICKS 16
static u8 sHurtLock;
static s32 sKnockFloorY = -1;        // the floor a knockback started on (ledge guard), -1 = none
static bool sProneAtk;

// Talking next to monsters (qa: Varro's / Valderoth's tower top has a spawn, the den keepers stand
// where their monsters walk; every hit knocked the hero out of talk range before A registered). The hero can't
// be hurt while a talk / vision / scene is up, nor for TALK_GRACE_TICKS after it closes (time to step away), and
// for KNOCK_HOLD_TICKS after a hit the NPC you were next to stays in talk range (npc.c, Player_KnockHold).
// Next to an NPC whose quest mark is up for you, hits still hurt but don't knock you back (Player_TakeHit).
#define TALK_GRACE_TICKS 45
#ifndef KNOCK_HOLD_TICKS
#define KNOCK_HOLD_TICKS 40          // (a test build can stretch it: EXTRA_CFLAGS=-DKNOCK_HOLD_TICKS=240)
#endif
static u8 sTalkGrace, sKnockHold;
// a charge skill's dash (Iaido Rush, Headbutt, ...) can't be knocked out of: no touch lands from the dash's start
// until DASH_GUARD_AFTER frames after its blow, so the cut always lands. No blink: it isn't a hit's i-frames.
#define DASH_GUARD_AFTER 10
static u8 sDashGuard;
void Player_TalkGrace(void) { sTalkGrace = TALK_GRACE_TICKS; }
bool Player_KnockHold(void) { return sKnockHold != 0; }
bool Player_Untouchable(void)
{
    return gPlayer.invuln || sTalkGrace || sDashGuard || Npc_Talking() || Vision_Active() || Scene_Active() || gTest.god;
}
bool Player_ProneAttacking(void) { return sProneAtk && gPlayer.state == PS_ATTACK; }

// Presses a moment early or late (the player's own keys, never auto-hunt's): a skill key near
// the end of a swing is used when it ends, a jump pressed just before landing jumps on landing, and one just after
// walking off a ledge still jumps (coyote time). Only presses the player still means: all dropped by a hit's stun, a
// rope, a Hearth channel, a page opening or closing, a talk / vision / scene, a map change or death.
#define CAST_LATE_TICKS 12
#define JUMP_LATE_TICKS 6
#define COYOTE_TICKS 6               // (5 frames past the one that left the ledge)
static u8 sLateCast, sLateCastT, sLateJump, sCoyote;

static void TickLate(const PlayerInput *in)
{
    static const UiPageDef *sPageWas;
    static u16 sMapWas;
    const UiPageDef *page = Ui_CurrentPage();
    Player *p = &gPlayer;
    if (sLateCastT) sLateCastT--;
    if (sLateJump)  sLateJump--;
    if (sCoyote)    sCoyote--;
    bool drop = gAutoHunt.enabled || sHurtLock || page != sPageWas || gMapChanges != sMapWas || p->state == PS_ROPE ||
                p->state == PS_CHANNEL || Npc_Talking() || Vision_Active() || Scene_Active() || Death_Active();
    sPageWas = page;
    sMapWas = gMapChanges;
    if (drop) {
        sLateCastT = sLateJump = sCoyote = 0;
        return;
    }
    if (in->pressed & BTN_JUMP)
        sLateJump = JUMP_LATE_TICKS;
    if (p->state != PS_ATTACK)
        return;
    sCoyote = 0;
    for (int k = 0; k < HOTKEY_KEYS; k++)
        if (in->pressed & gHotkeyKeys[k]) {           // (the last one pressed counts)
            sLateCast = gPlayer.hotkey[Hotkey_Slot(k, in->held)];
            sLateCastT = sLateCast == HOTKEY_EMPTY ? 0 : CAST_LATE_TICKS;
            break;
        }
}

// squash & stretch (feel.c): jump take-off and landings
static u8 sSquash, sSquashTotal, sSquashKind;
static void PlayerSquash(SquashKind kind, u8 ticks)
{
    sSquashKind = kind;
    sSquash = sSquashTotal = ticks;
}

static void SetAnim(u8 anim)
{
    if (gPlayer.anim == anim)
        return;
    gPlayer.anim = anim;
    gPlayer.animStep = 0;
    gPlayer.animTick = 0;
}

static void TickAnim(bool advance)
{
    const AnimRange *r = &gPlayerGfx.anims[Player_PoseAnim(gPlayer.anim)];
    if (gPlayer.animStep >= r->count)               // the pose changed under us (equip mid-walk)
        gPlayer.animStep = 0;
    if (advance && ++gPlayer.animTick >= gPlayerGfx.delay[r->first + gPlayer.animStep]) {
        gPlayer.animTick = 0;
        if (++gPlayer.animStep >= r->count)
            gPlayer.animStep = 0;
    }
    u8 frame = gPlayerGfx.seq[r->first + gPlayer.animStep];
    if (frame != gPlayer.curFrame) {
        gPlayer.curFrame = frame;
        gPlayer.frameDirty = true;
    }
}

// the camp (charsel.c): a hero held in a pose where they stand, sit or sleep, no physics
void Player_HoldPose(u8 anim)
{
    SetAnim(anim);
    TickAnim(true);
}

// ------------------------------------------------------------------ stats

// EXP curve: the pacing page's Grind-first plan, a table from tools/pack_assets.py
// a Mastery level: a quarter of the cap's last level, 2 % more each (Mastery 50: about half the cap level again)
u32 Player_MasteryToNext(u16 m)
{
    return (u32)((u64)Player_ExpToNext(PLAYER_LEVEL_CAP - 1) / 4 * (100 + 2 * (u32)m) / 100);
}

// Mastery's track, one step a level, eight steps round: all main stats +2, Max HP +25, Boss +1 %, ATT / M.ATT +1,
// Crit +1 % (every other turn), Drop +1 %, Meso +1 %, Damage +1 % (every other turn)
static void MasteryMods(StatBlock *s, u16 m)
{
    for (u32 k = 0; k < m; k++) {
        u32 turn = k / 8;
        switch (k % 8) {
        case 0: for (int i = 0; i < 4; i++) s->v[STAT_STR + i] += 2; break;
        case 1: s->v[STAT_MAX_HP] += 25; break;
        case 2: s->v[STAT_BOSS_PCT] += 1; break;
        case 3: s->v[STAT_WATK] += 1; s->v[STAT_MATK] += 1; break;
        case 4: s->v[STAT_CRIT_RATE] += turn & 1 ? 0 : 1; break;
        case 5: s->v[STAT_DROP_RATE] += 1; break;
        case 6: s->v[STAT_MESO_RATE] += 1; break;
        default: s->v[STAT_DMG_PCT] += turn & 1 ? 1 : 0; break;
        }
    }
}

u32 Player_ExpToNext(u16 level)
{
    if (level < 1) level = 1;
    return gExpToNext[level < PLAYER_LEVEL_CAP ? level : PLAYER_LEVEL_CAP - 1];
}

u8 Player_WeaponType(void)
{
    u16 w = gPlayer.equip[SLOT_WEAPON];
    return w == ITEM_NONE ? gClasses[gPlayer.classId].unarmed : gItems[w].weaponType;
}

static u8 sOutfitSet = 0xFF;                  // a full signature set whose look is worn (0xFF = none)
static u8 OutfitWanted(void);
static void RefreshVisual(u8 slot);

// (caster_damage) the class's damage % at this level: classes.json "dmg_pct_at" (level, %) pairs,
// read off the straight line between the two around it (flat before the first and after the last)
static s32 ClassDmgPct(const ClassData *c, u16 lv)
{
    if (!c->dmgCurveCount)
        return 0;
    const s16 *d = c->dmgCurve;
    if (lv <= d[0])
        return d[1];
    for (u8 i = 1; i < c->dmgCurveCount; i++)
        if (lv <= d[i * 2]) {
            s32 l0 = d[i * 2 - 2], p0 = d[i * 2 - 1], l1 = d[i * 2], p1 = d[i * 2 + 1];
            return p0 + (p1 - p0) * ((s32)lv - l0) / (l1 - l0);
        }
    return d[c->dmgCurveCount * 2 - 1];
}

s32 Player_GearSkillPct(s32 cut) { return cut < 0 ? 0 : cut > GEAR_SKILL_PCT_MAX ? GEAR_SKILL_PCT_MAX : cut; }
s32 Player_GearBuffPct(s32 t) { t = t * 4 / 10; return t < 0 ? 0 : t > GEAR_BUFF_PCT_MAX ? GEAR_BUFF_PCT_MAX : t; }
bool Player_GearStatNote(u8 stat, s32 value, char *b, size_t n)
{
    s32 v = stat == STAT_COOLDOWN_CUT ? Player_GearSkillPct(value) : stat == STAT_BUFF_DUR ? Player_GearBuffPct(value) : 0;
    if (v <= 0)
        return false;
    snprintf(b, n, stat == STAT_COOLDOWN_CUT ? "Skill Dmg +%ld%%" : "Dmg +%ld%% while buffed", (long)v);
    return true;
}
u8 gGearSkillPct;
static s32 sMight;
s32 Player_Might(void) { return sMight; }

bool gStatsPeek;

void Player_RecalcStats(void)
{
    Player *p = &gPlayer;
    const ClassData *c = &gClasses[p->classId];
    StatBlock *s = &p->stats;
    *s = (StatBlock){0};
    Pw_Refresh();
    Stats_Add(s, c->base, c->baseCount);
    for (int i = 0; i < 4; i++)                       // class base STR..LUK replaced by AP-tracked values
        s->v[STAT_STR + i] = p->baseStat[i];
    for (u8 i = 0; i < c->growthCount; i++)           // per-level growth (HP, MP, the pig's hooves...)
        s->v[c->growth[i].stat] += c->growth[i].value * (p->level - 1);
    s->v[STAT_DMG_PCT] += ClassDmgPct(c, p->level);   // the casters' damage by level
    MasteryMods(s, p->mastery);                       // past the cap
    for (int slot = 0; slot < SLOT_COUNT; slot++)
        if (p->equip[slot] != ITEM_NONE && Player_ItemRepOk(p->equip[slot])) {   // standing it no
            const ItemData *it = &gItems[p->equip[slot]];  // longer has: worn, no stats
            s32 v[GEAR_MODS];                             // an heirloom: by the hero's level; a
            Gear_BaseStats(p->equip[slot], &p->equipEnh[slot], v);   // raised piece: by the level it was raised to
            for (u8 m = 0; m < it->modCount; m++)
                s->v[it->mods[m].stat] += v[m];
            Enh_AddMods(s, &p->equipEnh[slot]);           // scroll upgrades
        }
    for (int st = 0; st < SET_COUNT; st++) {             // set bonuses: every tier reached
        int n = Player_SetWorn((u8)st);
        for (int t = 0; n >= 2 && t < gSets[st].tierCount; t++)
            if (n >= gSets[st].tierN[t])
                Stats_Add(s, gSets[st].tierMods[t], gSets[st].tierModCount[t]);
    }
    sMight = Combat_Might(s, Player_WeaponType(), c->magic);   // gear and stats alone: no buff moves it
    gGearSkillPct = (u8)Player_GearSkillPct(s->v[STAT_COOLDOWN_CUT]);   // what the gear's two time stats also give
    if (Skill_BuffRunning())
        s->v[STAT_DMG_PCT] += Player_GearBuffPct(s->v[STAT_BUFF_DUR]);
    Pw_AddMods(s);                                    // the powers worn (gearpower.h)
    Skill_AddMods(s);                                 // passives + running buffs
    Life_AddBuffMods(s);                              // food / tonic buffs (life.c)
    Favor_AddMods(s);                                 // the gods' blessings (favor.h)
    Talent_AddMods(s);                                // the chosen spec's talents (and a hidden spec's price)
    Events_AddMods(s);                                // timed events (Glimmer Weekend etc.)
    Ach_AddMods(s);                                   // worn achievement title
    Legacy_AddMods(s);                                // the account's Legacy perks + a living Hardcore hero's bonus
    Wardrobe_AddMods(s);                              // the Wardrobe's tiers (wardrobe.h)
    Heirloom_AddMods(s);                              // the heirlooms' EXP (heirloom.h)
    Catchup_AddMods(s);                               // a town Medallion's EXP (catchup.h)
    Pet_AddMods(s);                                   // Hunter's pet perk
    Companion_AddMods(s);                             // the companion pet out + the collection's milestones
    Ailment_AddMods(s);                               // weakness, slow, curse (ailment.h)
    Boon_AddMods(s);                                  // the last fight: the gods' boons, the Marks of Moander
    if (!c->usesMp)
        s->v[STAT_MAX_MP] = 0;                        // martial classes have no MP
    Combat_AddDerived(s, c->accKind, p->level);
    s->v[STAT_ACC] += WeaponSkill_Acc(Player_WeaponType());      // the rank with the weapon in hand
    if (p->hp > s->v[STAT_MAX_HP]) p->hp = s->v[STAT_MAX_HP];
    if (p->mp > s->v[STAT_MAX_MP]) p->mp = s->v[STAT_MAX_MP];
    if (gStatsPeek)
        return;
    Aura_Refresh();                                   // a full dungeon set: its particle aura (aura.c)
    u8 want = OutfitWanted();                         // ... and a full signature set: its look
    if (want != sOutfitSet) {
        sOutfitSet = want;
        RefreshVisual(SLOT_CAP);
        RefreshVisual(SLOT_COAT);
        RefreshVisual(SLOT_CAPE);
    }
}

int Player_SetWorn(u8 set)
{
    if ((int)set >= SET_COUNT)
        return 0;
    int n = 0;
    for (int slot = 0; slot < SLOT_COUNT; slot++)          // classic gear only (cosmetics are looks)
        if (gPlayer.equip[slot] != ITEM_NONE && gItems[gPlayer.equip[slot]].set == set &&
            Player_ItemRepOk(gPlayer.equip[slot]))
            n++;
    return n;
}

// (items.json "req_rep") the standing a piece needs: Exalted with a town (at least), or Hated by one
// (at least that bad). Not met: it won't go on; one already worn stays on with its stats off (never dropped into a
// full bag), and comes back to life when the standing does.
bool Player_ItemRepOk(u16 itemId)
{
    const ItemData *it = &gItems[itemId];
    return !it->reqRepTown || Rep_Meets(it->reqRepTown - 1, it->reqRep);
}

u16 Player_ItemClassMask(u16 itemId)
{
    const ItemData *it = &gItems[itemId];
    u16 all = (u16)((1u << CLASS_COUNT) - 1);
    u16 m = it->reqClassMask ? it->reqClassMask : all;
    if (it->slot == SLOT_WEAPON && it->type == ITYPE_EQUIP && gWeaponTypes[it->weaponType].classMask)
        m &= gWeaponTypes[it->weaponType].classMask;
    return m;
}

u16 Player_ReqStat(u16 itemId, int stat)
{
    const ItemData *it = &gItems[itemId];
    s32 cut = gPlayer.stats.v[it->slot == SLOT_WEAPON ? STAT_WEAPON_REQ_CUT : STAT_ARMOR_REQ_CUT];
    cut = clamp_s32(cut, 0, 100);
    return (u16)(it->reqStat[stat] * (100 - cut) / 100);
}

bool Player_CanEquip(u16 itemId)
{
    const ItemData *it = &gItems[itemId];
    const ClassData *c = &gClasses[gPlayer.classId];
    if (it->type == ITYPE_CASH)
        return true;                                  // cosmetics: no requirements
    if (it->type != ITYPE_EQUIP)
        return false;
    if (gPlayer.level < it->reqLevel || !Player_ItemRepOk(itemId))
        return false;
    bool weapon = it->slot == SLOT_WEAPON;
    // Homesteaders wear what they own:
    // any class's gear, no stat requirements
    if (gPlayer.classId == CLASS_HOMESTEADER)
        return true;
    // a subclass's own weapon family (Blademaster's greatswords): any of them, no stat requirements
    if (weapon && Talent_SpecGrants(it->weaponType))
        return true;
    // Mob-type classes: locked out until Loose Fit / Feral Grip, then any family is fine
    if (weapon ? c->noWeapons : c->noArmor) {
        if (!Skill_Unlocked(weapon ? UNLOCK_WEAPONS : UNLOCK_ARMOR))
            return false;
    } else {
        if (it->reqClassMask && !(it->reqClassMask & BIT(gPlayer.classId)))
            return false;
        if (weapon && !(gWeaponTypes[it->weaponType].classMask & BIT(gPlayer.classId)))
            return false;
    }
    if (!Talent_WeaponOk(itemId))                     // the subclass's rules (Warlord: no shield ...)
        return false;
    for (int i = 0; i < 4; i++)                       // classic: requirements read TOTAL stats
        if (gPlayer.stats.v[STAT_STR + i] < Player_ReqStat(itemId, i))
            return false;
    return true;
}

// A full signature set's look: while every piece is on, the
// set's outfit (sets.json "outfit": a cap, a coat, a cape) shows over the gear in those slots; a cosmetic still wins.
static u8 OutfitWanted(void)
{
    u8 look = Wardrobe_LookSet();                     // a whole look from the Wardrobe shows its set's first
    if (look < SET_COUNT && gSets[look].outfit[0] != ITEM_NONE)
        return look;
    for (int s = 0; s < SET_COUNT; s++)
        if (gSets[s].outfit[0] != ITEM_NONE && Player_SetWorn((u8)s) >= gSets[s].slots)
            return (u8)s;
    return 0xFF;
}

static u16 OutfitItem(u8 slot)
{
    if (sOutfitSet >= SET_COUNT)
        return ITEM_NONE;
    for (int k = 0; k < 3; k++) {
        u16 it = gSets[sOutfitSet].outfit[k];
        if (it != ITEM_NONE && gItems[it].slot == slot)
            return it;
    }
    return ITEM_NONE;
}

static bool sPerson;                              // a scene shows the person under the pig: their own plain clothes
bool Player_IsPerson(void) { return sPerson; }

void Player_AsPerson(bool on)
{
    if (on == sPerson)
        return;
    sPerson = on;
    Player_RefreshLooks(0xFFFFFFFF);
    Player_ApplyClassLook();
}

// Visual for a slot = cosmetic if worn, else a full set's outfit piece, else the real item.
static u16 VisualItem(u8 slot)
{
    if (sPerson) {
        for (int i = 0; i < STARTER_OUTFIT_MAX; i++) {
            u16 it = gStarterOutfits[STARTER_OUTFIT_PLAIN].items[i];
            if (it != ITEM_NONE && gItems[it].slot == slot)
                return it;
        }
        return ITEM_NONE;
    }
    u16 c = gPlayer.cosmetic[slot], o = OutfitItem(slot);
    if (Wardrobe_IsLook(c)) {                         // a weapon's look on a weapon of its type, a shield's over a shield
        if (slot == SLOT_WEAPON && Player_WeaponType() != gItems[c].weaponType && !gItems[c].skin)   // (a skin: any)
            c = ITEM_NONE;
        else if (slot == SLOT_SHIELD && gPlayer.equip[slot] == ITEM_NONE)
            c = ITEM_NONE;
        else if (o != ITEM_NONE && Wardrobe_LookSet() == sOutfitSet)
            c = ITEM_NONE;                            // (that look's own outfit)
    }
    return c != ITEM_NONE ? c : o != ITEM_NONE ? o : gPlayer.equip[slot];
}

u16 Player_ShownItem(u8 slot) { return VisualItem(slot); }

static void RefreshVisual(u8 slot)
{
    if (!gSlotInfo[slot].visual)
        return;
    u16 it = VisualItem(slot);
    LoadLayer(slot, it != ITEM_NONE ? gItems[it].layerFile : NULL);
    if (sVram)
        Player_SetEquipMask(gPlayer.equipMask);       // re-merge visuals
}

void Player_RefreshLooks(u32 slots)
{
    Player_RecalcStats();                             // (an outfit, an aura)
    for (int s = 0; s < SLOT_COUNT; s++)
        if ((slots & BIT(s)) && s != SLOT_BODY && gSlotInfo[s].visual) {
            u16 it = VisualItem((u8)s);
            LoadLayer((u8)s, it != ITEM_NONE ? gItems[it].layerFile : NULL);
        }
    if (sVram)
        Player_SetEquipMask(gPlayer.equipMask);
}

static u8 SlotFor(const ItemData *it, const u16 *set)
{
    if (it->slot == SLOT_RING1 && set[SLOT_RING1] != ITEM_NONE && set[SLOT_RING2] == ITEM_NONE)
        return SLOT_RING2;                            // rings fill ring1, then ring2
    if (it->slot == SLOT_RING1 && set == gPlayer.equip && set[SLOT_RING1] != ITEM_NONE &&      // both worn:
        UiUpgrade_Worth(set[SLOT_RING2], &gPlayer.equipEnh[SLOT_RING2]) <                      // the weaker one
        UiUpgrade_Worth(set[SLOT_RING1], &gPlayer.equipEnh[SLOT_RING1]))
        return SLOT_RING2;
    return it->slot;
}

u8 Player_SlotFor(u16 itemId)
{
    const ItemData *it = &gItems[itemId];
    return SlotFor(it, it->type == ITYPE_CASH ? gPlayer.cosmetic : gPlayer.equip);
}

bool Player_Wear(u16 itemId, u16 *prev) { return Player_WearEnh(itemId, NULL, prev, NULL); }

bool Player_WearEnh(u16 itemId, const ItemEnh *enh, u16 *prev, ItemEnh *prevEnh)
{
    if (!Player_CanEquip(itemId))
        return false;
    const ItemData *it = &gItems[itemId];
    bool cash = it->type == ITYPE_CASH;
    u16 *set = cash ? gPlayer.cosmetic : gPlayer.equip;
    u8 slot = SlotFor(it, set);
    if (prev)                                         // (a look in the way stays in the Wardrobe)
        *prev = cash && Wardrobe_IsLook(set[slot]) ? ITEM_NONE : set[slot];
    if (!cash) {
        if (prevEnh)
            *prevEnh = gPlayer.equipEnh[slot];
        if (enh)
            gPlayer.equipEnh[slot] = *enh;
        else
            memset(&gPlayer.equipEnh[slot], 0, sizeof gPlayer.equipEnh[slot]);
    } else if (prevEnh) {
        memset(prevEnh, 0, sizeof *prevEnh);
    }
    set[slot] = itemId;
    Player_RecalcStats();
    RefreshVisual(slot);
    return true;
}

// Character creation: take off any starter-outfit pieces, put on outfit k's.
void Player_WearOutfit(u8 k)
{
    if (k >= STARTER_OUTFIT_COUNT)
        k = 0;
    for (int s = 0; s < SLOT_COUNT; s++)
        if (gPlayer.equip[s] != ITEM_NONE && gItems[gPlayer.equip[s]].starter == 2) {
            gPlayer.equip[s] = ITEM_NONE;
            RefreshVisual(s);
        }
    for (int i = 0; i < STARTER_OUTFIT_MAX; i++)
        if (gStarterOutfits[k].items[i] != ITEM_NONE)
            Player_Wear(gStarterOutfits[k].items[i], NULL);
    Player_RecalcStats();
}

// Loading a save: put a worn item straight back in its slot (no requirement check, see save.c Apply).
// The caller recalculates stats once everything is back.
void Player_RestoreWorn(u8 slot, u16 itemId, const ItemEnh *enh, bool cosmetic)
{
    if (slot >= SLOT_COUNT)
        return;
    (cosmetic ? gPlayer.cosmetic : gPlayer.equip)[slot] = itemId;
    if (!cosmetic) {
        if (enh)
            gPlayer.equipEnh[slot] = *enh;
        else
            memset(&gPlayer.equipEnh[slot], 0, sizeof gPlayer.equipEnh[slot]);
    }
    RefreshVisual(slot);
}

u16 Player_TakeOff(u8 slot, bool cosmetic) { return Player_TakeOffEnh(slot, cosmetic, NULL); }

u16 Player_TakeOffEnh(u8 slot, bool cosmetic, ItemEnh *out)
{
    u16 *set = cosmetic ? gPlayer.cosmetic : gPlayer.equip;
    u16 it = set[slot];
    if (out)
        *out = cosmetic ? (ItemEnh){0} : gPlayer.equipEnh[slot];
    if (!cosmetic)
        memset(&gPlayer.equipEnh[slot], 0, sizeof gPlayer.equipEnh[slot]);
    set[slot] = ITEM_NONE;
    Player_RecalcStats();
    RefreshVisual(slot);
    return cosmetic && Wardrobe_IsLook(it) ? ITEM_NONE : it;
}

void Player_NewGameBag(void)
{
    Inv_Clear();
    Storage_Reset();                        // a new hero: an empty vault
    ScrollSack_Reset();                     // and empty satchels
    Wardrobe_Reset();                       // ... and Wardrobe (the account's comes with the vault file)
    Croft_Reset();                          // and no Croft
    Companion_Reset();                      // and no pets
    PetCare_Reset();                        // nor their care
    Pb_Reset();                             // nor pet battles
    Recall_Apply(0, 0, NULL);               // nor past battles
    Road_Reset();                           // and the Journal's road unwalked
    WeaponSkill_Reset();                    // nor weapon skills
    Mg_LoadIn((const u8[MG_BEST_MAX]){ 0 }, 0);     // ... nor minigame grades and a crafting streak
    for (int i = 0; i < STARTER_BAG_COUNT; i++)
        Inv_Add(gStarterBag[i].item, gStarterBag[i].count);
}

const char *Player_VisualFile(u8 slot)
{
    if (slot == SLOT_BODY)
        return PLAYER_BODY_FILE;
    if (!gSlotInfo[slot].visual)
        return NULL;
    u16 it = VisualItem(slot);
    return it != ITEM_NONE ? gItems[it].layerFile : NULL;
}

const u8 *Player_MergedFrame(u8 frame) { FlushMerge(); return &sMerged[frame * FRAME_BYTES_8BPP]; }

// Class page preview (classprev.c): the hero's own body / face / hair layers as loaded (no reload)
const EquipLayerGfx *Player_LookLayer(u8 k)
{
    const EquipLayerGfx *L = k == 0 ? &sLayers[SLOT_BODY] : k <= 2 ? &sLook[k - 1] : NULL;
    return L && L->frameOff && L->pal ? L : NULL;
}

void Player_PaletteInto(u16 *dst256)
{
    FlushMerge();
    for (int i = 0; i < 256; i++)
        dst256[i] = 0;
    for (u32 s = 0; s < SLOT_COUNT && s < LOOK_BANK; s++) {
        const u16 *pal = NULL;
        if (SlotLayer(s, NULL, &pal) && pal)
            for (int i = 0; i < 16; i++)
                dst256[s * 16 + i] = pal[i];
    }
    for (u32 s = 0; s < 2; s++)
        if (sLook[s].pal)
            for (int i = 0; i < 16; i++)
                dst256[(LOOK_BANK + s) * 16 + i] = sLook[s].pal[i];
}

void Player_AddExp(u32 exp)
{
    Player *p = &gPlayer;
    exp = Affliction_Exp(exp);                          // Mark of the Mist: -15 %
    const ClassData *c = &gClasses[p->classId];
    if (p->level >= PLAYER_LEVEL_CAP) {                 // the cap: the bar stays full; EXP fills Mastery
        p->exp = Player_ExpToNext(p->level) - 1;
        if (!Quest_Flag(QFLAG_BRIEF_MASTERY) && !Scene_Active())
            Scene_Queue(SCENE_BRIEF_MASTERY);          // Sir Emberfoot explains Mastery (once: it sets the flag)
        p->masteryExp = p->masteryExp + exp < p->masteryExp ? 0xFFFFFFFF : p->masteryExp + exp;
        bool up = false;
        while (p->mastery < MASTERY_MAX && p->masteryExp >= Player_MasteryToNext(p->mastery)) {
            p->masteryExp -= Player_MasteryToNext(p->mastery);
            p->mastery++;
            up = true;
        }
        if (p->mastery >= MASTERY_MAX)
            p->masteryExp = 0;
        if (up) {
            char b[32];
            snprintf(b, sizeof b, "Mastery %u", p->mastery);   // (results only)
            Ui_Toast(b, TC_EPIC);
            Player_RecalcStats();
            Sfx_Play(SND_LEVELUP);
            EnchFx_PlayKind(ENCH_LEVELUP);
        }
        return;
    }
    p->exp += exp;
    while (p->level < PLAYER_LEVEL_CAP && p->exp >= Player_ExpToNext(p->level)) {
        p->exp -= Player_ExpToNext(p->level);
        p->level++;
        // Idle-friendly: the 5 AP are auto-assigned by the class split, unless the hero spends them by hand
        // (gManualAp, the Hero page): then they wait there
        if (!gManualAp) {
            p->baseStat[c->apStat[0] - STAT_STR] += c->apSplit[0];
            p->baseStat[c->apStat[1] - STAT_STR] += c->apSplit[1];
        } else {
            char b[24];
            snprintf(b, sizeof b, "+%u AP", AP_PER_LEVEL);
            Ui_Toast(b, TC_GOLD);
        }
        Player_RecalcStats();
        p->hp = Player_MaxHp();
        p->mp = Player_MaxMp();
        Sfx_Play(SND_LEVELUP);
        EnchFx_PlayKind(ENCH_LEVELUP);              // MapleStory's light pillars + LEVEL UP banner
    }
}

void Player_Dodge(void)
{
    if (gPlayer.invuln)
        return;
    DmgNum_Spawn(FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - gPlayer.body.h - 8, 0, DMG_MISS);
    gPlayer.invuln = INVULN_TICKS;     // (a miss gets a hit's full i-frames; avoid builds dodge chains)
    Pw_OnDodge();
    Skill_OnDodge();                   // Shadow Feint's combo point, Slippery's Riposte
}

// a blow a summon took
// for you (Raise Dead's ghosts) starts the same short cooldown as a miss: a monster on you doesn't roll every frame
void Player_Guarded(void)
{
    if (!gPlayer.invuln)
        gPlayer.invuln = INVULN_TICKS / 3;
}

static u32 sHitAt;                                   // frame of the last blow taken (Player_InCombat)
static u32 sFrames;
void Player_CombatClock(void) { sFrames++; }
bool Player_InCombat(void) { return sHitAt && sFrames - sHitAt < 5 * 60; }

void Player_TakeHit(s32 dmg, s32 fromX)
{
    if (Player_Untouchable() || Death_Active())
        return;
    if (Pw_Evades()) {                                // Side Step
        Player_Dodge();
        return;
    }
    sHitAt = sFrames ? sFrames : 1;
    if (gPlayer.state == PS_CHANNEL) {                // a hit breaks the Hearth channel
        gPlayer.state = PS_AIR;
        Ui_Toast("Hearth interrupted", TC_RED);
    }
    dmg = Boon_Blow(dmg);                             // the last two fights: at least a share of max HP
    s32 guard = Boon_SkillGuard(Skill_GuardPct());    // Evasion, Shift, Mud Bath... (skill.c)
    if (guard && dmg > 1)
        dmg = dmg * (100 - guard) / 100 > 1 ? dmg * (100 - guard) / 100 : 1;
    dmg = Boon_Guard(dmg);                            // the last fight: Torm's share, Leira's miss
    dmg = Pw_Blow(dmg);                               // gear powers: Stone Skin, Ward of Dawn
    if (dmg <= 0) {
        gPlayer.invuln = INVULN_TICKS;
        return;
    }
    dmg = Skill_AbsorbShield(dmg);
    dmg = Mount_TakeHit(dmg);                         // riding: the mount takes its guard share (it may bolt)
    s32 hpBefore = gPlayer.hp;                        // Hard Shell braces only from above its HP %
    gPlayer.hp -= dmg;
    bool cheated = gPlayer.hp <= 0 && (Skill_CheatDeath(hpBefore) || Pw_Defies());   // Evasion, Hard Shell: a killing blow misses
    DmgNum_Spawn(FX_INT(gPlayer.body.x), Body_DrawFeet(&gPlayer.body) - gPlayer.body.h - 8, dmg, DMG_TAKEN);
    gPlayer.invuln = (u16)Pw_Plus(PWX_IFRAMES, cheated ? INVULN_TICKS * 2 : INVULN_TICKS);
    Pw_AfterBlow();
    bool heavy = dmg * 5 >= Player_MaxHp();               // a fifth of your HP or more
    Feel_Hitstop(heavy ? 7 : 4);
    Feel_Shake(heavy ? 4 : 2, heavy ? 16 : 8);
    if (gPlayer.hp > 0)
        Sfx_Play(SND_HURT);
    if (gPlayer.hp <= 0 && !Boon_Raise()) {
        Death_Start();                // tombstone, EXP penalty, "You died" card
        return;
    }
    s32 keep = 100 - clamp_s32(gPlayer.stats.v[STAT_KB_RESIST], 0, 100);   // Battle Stance
    if (Npc_Near() >= 0 && Npc_Mark(Npc_Near()) >= 0)
        keep = 0;                                     // by an NPC with a quest mark for you: you stand your ground
    if (gPlayer.state != PS_ROPE && keep > 0) {
        gPlayer.body.vx = ((FX_INT(gPlayer.body.x) < fromX) ? -HIT_KNOCK_VX : HIT_KNOCK_VX) * keep / 100;
        gPlayer.body.vy = HIT_KNOCK_VY * keep / 100;
        sKnockFloorY = gPlayer.body.grounded ? FX_INT(gPlayer.body.y) : -1;
        gPlayer.body.grounded = false;
        gPlayer.state = PS_AIR;
        sHurtLock = HURT_LOCK_TICKS;
        sKnockHold = KNOCK_HOLD_TICKS;
    }
}

void Player_Drag(s32 feetY)              // pulled straight down, through platforms and off ropes (bossfight.c vines)
{
    Player *p = &gPlayer;
    p->body.y = FX_FROM(feetY);
    p->body.vx = p->body.vy = 0;
    p->body.rampDy = 0;
    p->body.dropRowY = -1;
    p->body.grounded = false;
    p->state = PS_AIR;
}

void Player_Bounds(s32 *l, s32 *t, s32 *r, s32 *b)
{
    s32 x = FX_INT(gPlayer.body.x), y = FX_INT(gPlayer.body.y);
    *l = x - gPlayer.body.halfW;
    *r = x + gPlayer.body.halfW;
    bool low = gPlayer.anim == PANIM_PRONE && gPlayer.body.grounded;   // lying flat: swoops pass over
    *t = y - (low ? gPlayer.body.h / 2 : gPlayer.body.h);
    *b = y;
}

// ------------------------------------------------------------------ init

void Player_Init(s32 x, s32 feetY)
{
    Player *p = &gPlayer;
    *p = (Player){0};
    Ailment_Clear();                                  // a hero starts or loads clean
    gAfflictions = 0;
    Debuff_Load(0, NULL);                             // (the lingering ones come back with the save, save.c v75)
    gPity = (PitySave){0};                            // bad-luck protection and the reset step: the save's (v77)
    Talent_RespecSet(0, 0);
    for (int k = 0; k <= HOTITEM_L; k++)
        p->hotItem[k] = ITEM_NONE;
    p->hotItem[HOTITEM_L] = ITEM_AUTO;
    for (int n = 0; n < HOTBAR_PRESETS; n++)
        for (int k = 0; k < HOTKEY_COUNT; k++)
            p->barItem[n][k] = ITEM_NONE;
    p->body = (Body){ .x = FX_FROM(x), .y = FX_FROM(feetY), .halfW = 8, .h = 34, .dropRowY = -1 };   // x1.55 with the larger hero art
    p->facing = 1;
    p->level = 1;
    p->classId = CLASS_BEGINNER;
    p->formAnim = 0xFF;
    Skill_ResetForClass();
    for (int i = 0; i < SLOT_COUNT; i++)
        p->equip[i] = p->cosmetic[i] = ITEM_NONE;
    // and nothing drawn from the last hero: character select's preview of a geared slot left its helm,
    // weapon and cloak on the new hero's Create page (only the starter slots were redrawn)
    for (u8 s = 0; s < SLOT_COUNT; s++)
        if (s != SLOT_BODY && gSlotInfo[s].visual)
            LoadLayer(s, NULL);
    {
        const ClassData *c = &gClasses[p->classId];
        for (u8 i = 0; i < c->baseCount; i++)
            if (c->base[i].stat <= STAT_LUK)
                p->baseStat[c->base[i].stat - STAT_STR] = (u16)c->base[i].value;
    }
    Player_RecalcStats();
    for (u16 id = 0; id < ITEM_COUNT; id++)
        if (gItems[id].starter == 1)                // the shared starter gear (the Sword)
            Player_Wear(id, NULL);
    Player_WearOutfit(0);                           // + the first medieval outfit (character creation picks)
    Player_NewGameBag();
    p->meso = 300;                  // a small purse for the first shop (started at 0)
    p->hp = Player_MaxHp();
    p->mp = Player_MaxMp();
    p->anim = 0xFF;
    SetAnim(PANIM_STAND);
    LoadLayer(SLOT_BODY, PLAYER_BODY_FILE);
    p->look = gLookRef;
    LoadLook();
    if (!sVram)                                     // character select may re-init the hero
        sVram = oamAllocateGfx(&oamMain, PLAYER_SPRITE_SIZE, SpriteColorFormat_256Color);
    Player_SetEquipMask(0xFFFFFFFF);
}

// Character select: dress the hero in a saved slot's gear + look for the preview (no stats,
// no bag: Save_Load / Player_Init set the real thing up afterwards).
void Player_PreviewOutfit(const u16 *equip, const u16 *cosmetic, const PlayerLook *look, u8 classId)
{
    gPlayer.classId = classId;
    if (!sLayers[SLOT_BODY].buf)
        LoadLayer(SLOT_BODY, PLAYER_BODY_FILE);
    for (int s = 0; s < SLOT_COUNT; s++) {
        gPlayer.equip[s] = equip[s];
        gPlayer.cosmetic[s] = cosmetic[s];
    }
    sOutfitSet = OutfitWanted();                    // a full signature set's look shows here too
    for (int s = 0; s < SLOT_COUNT; s++)
        if (gSlotInfo[s].visual && s != SLOT_BODY) {   // the body (skin) isn't gear: nothing "worn" there
                                                      // must not unload it (the preview's face went grey)
            u16 it = VisualItem((u8)s);
            LoadLayer((u8)s, it != ITEM_NONE ? gItems[it].layerFile : NULL);
        }
    Player_SetLook(look);                           // reloads face + hair and re-merges once
}

// ------------------------------------------------------------------ update

static s32 RopeXAt(s32 x, s32 y)
{
    // Rope tile under the body centre -> snap x to the tile centre.
    return Level_CollAt(x, y) == COLL_ROPE ? ((x & ~(TILE_SIZE - 1)) + TILE_SIZE / 2) : -1;
}

// How far from the body centre a rope still catches (MapleStory-style: you needn't stand pixel-exact on the
// 8 px rope tile; otherwise you had to nudge back and forth to find it). Nearest first, then left/right.
#define ROPE_GRAB_SLACK 6
#define LADDER_GRAB_SLACK 8                 // ladders are 2 columns of art over 1 of collision: wider still

static inline u8 ClimbFlags(s32 x, s32 y) { return Level_FlagsAt(x >> TILE_SHIFT, y >> TILE_SHIFT); }

// a fresh press of Up on the ground,
// when it wasn't for anyone or anything else (main.c takes the key then), reaches this much further
#define PRESS_GRAB_MORE 4

static s32 RopeNearBy(s32 x, s32 y, s32 more)
{
    for (s32 d = 0; d <= LADDER_GRAB_SLACK + more; d += 2) {
        s32 rx = RopeXAt(x - d, y);
        if (rx >= 0 && d > ROPE_GRAB_SLACK + more && !(ClimbFlags(x - d, y) & COLL_F_LADDER))
            rx = -1;
        if (rx < 0 && d) {
            rx = RopeXAt(x + d, y);
            if (rx >= 0 && d > ROPE_GRAB_SLACK + more && !(ClimbFlags(x + d, y) & COLL_F_LADDER))
                rx = -1;
        }
        if (rx >= 0)
            return rx;
    }
    return -1;
}

static s32 RopeNear(s32 x, s32 y) { return RopeNearBy(x, y, 0); }

// The climbable in hand (COLL_F_* of the last rope tile gripped): picks the pose and the climb speed.
static u8 sClimb;

static u8 ClimbAnim(void) { return (sClimb & COLL_F_LADDER) ? PANIM_LADDER : PANIM_ROPE; }

bool Player_RopeAhead(void)
{
    const Body *b = &gPlayer.body;
    return !gPlayer.ropeCooldown && RopeNear(FX_INT(b->x), FX_INT(b->y) - b->h / 2) >= 0;
}

static bool TryGrabRope(const PlayerInput *in)
{
    Body *b = &gPlayer.body;
    s32 x = FX_INT(b->x), feet = FX_INT(b->y);
    s32 rx = -1;
    if (gPlayer.ropeCooldown)
        return false;
    if ((in->held & KEY_UP) && b->grounded && Portal_Near(24) && !AutoHunt_Driving())
        return false;                       // (beta B01) a portal right there: Up is for it, not a rope
                                            // (beta B72) not for auto-hunt, which never takes portals:
                                            // a rope 42 px from Gravewind Road's arrival portal (438) refused it,
                                            // and every monster on the map is up that rope
    if (in->held & KEY_UP)
        rx = RopeNearBy(x, feet - b->h / 2, (in->pressed & KEY_UP) && b->grounded ? PRESS_GRAB_MORE : 0);
    else if ((in->held & KEY_DOWN) && b->grounded)
        rx = RopeNear(x, feet + 1);         // rope hanging below this platform
    if (rx < 0)
        return false;
    sClimb = ClimbFlags(rx, (in->held & KEY_UP) ? feet - b->h / 2 : feet + 1);
    b->x = FX_FROM(rx);
    b->vx = b->vy = 0;
    b->rampDy = 0;                           // off the ramp's drawn line: on the rope
    if (!(in->held & KEY_UP))
        b->y += FX(6);                       // step off the ledge onto the rope
    b->grounded = false;
    gPlayer.state = PS_ROPE;
    return true;
}

static void UpdateRope(const PlayerInput *in)
{
    Body *b = &gPlayer.body;
    s32 x = FX_INT(b->x);
    if (Level_CollAt(x, FX_INT(b->y) - b->h / 2) == COLL_ROPE)
        sClimb = ClimbFlags(x, FX_INT(b->y) - b->h / 2);    // a column can change from rope to ladder
    SetAnim(ClimbAnim());

    if ((in->pressed & BTN_JUMP) && (in->held & (KEY_LEFT | KEY_RIGHT))) {
        gPlayer.facing = (in->held & KEY_LEFT) ? -1 : 1;
        b->vx = gPlayer.facing * ROPE_JUMP_VX;
        b->vy = ROPE_JUMP_VY;
        gPlayer.state = PS_AIR;
        gPlayer.ropeCooldown = 20;
        TickAnim(false);
        return;
    }

    fx speed = (sClimb & COLL_F_LADDER) ? LADDER_SPEED : (sClimb & COLL_F_VINE) ? VINE_SPEED : ROPE_SPEED;
    speed = Pw_Plus(PWX_CLIMB, speed);
    if (gTest.powers && !(sFrames & 31))
        Log("test: climbs %ld a frame", (long)speed);
    fx dy = 0;
    if (in->held & KEY_UP) dy = -speed;
    else if (in->held & KEY_DOWN) dy = speed;
    b->y += dy;

    s32 feet = FX_INT(b->y);
    s32 grip = feet - b->h / 2;
    if (dy < 0 && Level_CollAt(x, grip) != COLL_ROPE) {
        // Top of the rope: climb onto the floor above if there is one.
        s32 topRow = (grip | (TILE_SIZE - 1)) + 1;   // first rope row's top edge
        if (Level_IsFloor(Level_CollAt(x, topRow - 1))) {
            b->y = FX_FROM(topRow - TILE_SIZE);
            b->grounded = true;
            gPlayer.state = PS_GROUND;
        } else {
            b->y -= dy;                              // hold at the top
        }
    } else if (dy > 0 && Level_IsFloor(Level_CollAt(x, feet))) {
        b->y = FX_FROM(feet & ~(TILE_SIZE - 1));
        b->grounded = true;
        gPlayer.state = PS_GROUND;
    } else if (dy > 0 && Level_CollAt(x, grip) != COLL_ROPE) {
        gPlayer.state = PS_AIR;                      // slid off the bottom
    }
    TickAnim(dy != 0);
}

static void StartCast(u8 idx)
{
    Player *p = &gPlayer;
    Mount_OnAttack();                                 // no Mounted Combat: off the mount to fight (mount.c)
    if (idx != HOTKEY_BASIC && idx < Skill_Count())  // the skill's own sound (sfx.c Sfx_Skill: gen/skill_sfx.c);
        Sfx_Skill(Skill_IdAt(idx));   // the basic attack is silent until it lands: a swing
                                                     // sound on every attack was too much noise
    if (idx != HOTKEY_BASIC) {
        Skill_Begin(idx);
        const SkillData *s = Skill_Def(idx);
        if (s->kind == SK_HEARTH) {
            p->state = PS_CHANNEL;
            p->castIdx = idx;
            p->channelTicks = (u16)(Skill_At(s, &s->channelDs, Skill_EffLv(idx)) * 6);
            p->body.vx = 0;
            Fx_Spawn(FX_CAST, FX_INT(p->body.x), Body_DrawFeet(&p->body) - 10, false);
            Ui_Toast("Hearth: kneeling by the fire... (move to cancel)", TC_GREEN);
            return;
        }
    }
    p->state = PS_ATTACK;
    p->attackHitDone = false;
    p->castIdx = idx;
    // Non-combat skills (buffs, summons) are cast, not swung: the alert stance while a rune circle
    // opens at the feet and light rises from it (make_fx.py cast); the skill lands a few frames in (its own aura /
    // shield / summon effect then).
    const SkillData *cs = idx != HOTKEY_BASIC ? Skill_Def(idx) : NULL;
    if (cs && (cs->kind == SK_BUFF || cs->kind == SK_SUMMON)) {
        p->dashTicks = 0;
        p->attackTimer = CAST_TICKS;
        p->anim = 0xFF;
        SetAnim(PANIM_ALERT);
        TickAnim(false);
        Fx_Spawn(FX_CAST, FX_INT(p->body.x), Body_DrawFeet(&p->body) - 10, false);
        return;
    }
    if (sProneAtk) {                                  // prone stab: stays down, short and quick
        p->dashTicks = 0;
        p->attackTimer = PRONE_STAB_TICKS;
        p->anim = 0xFF;
        SetAnim(PANIM_PRONE);
        TickAnim(false);
        return;
    }
    p->dashTicks = idx == HOTKEY_BASIC ? 0 : (u8)((Skill_ChargePx(idx) * 2 + 4) / 9);   // at 4.5 px / frame
    p->dashStartX = FX_INT(p->body.x);
    if (p->dashTicks)                                 // the dash and its blow can't be interrupted
        sDashGuard = (u8)(p->dashTicks + 6 + DASH_GUARD_AFTER);   // (+6: the swing's first frame, when the blow lands)
    const AnimRange *r = &gPlayerGfx.anims[Player_PoseAnim(PANIM_SWING)];
    u8 total = 0;
    for (u8 i = 0; i < r->count; i++)
        total += gPlayerGfx.delay[r->first + i];
    p->attackTimer = total + p->dashTicks;
    if (Ailment_Has(AIL_SLOW))                        // slowed: a third longer to recover
        p->attackTimer = (u8)(p->attackTimer * 4 / 3 < 255 ? p->attackTimer * 4 / 3 : 255);
    if (Affliction_AtkPct()) {                        // Sporesick, Frostbite (ailment.h)
        int t = p->attackTimer * (100 + Affliction_AtkPct()) / 100;
        p->attackTimer = (u8)(t < 255 ? t : 255);
    }
    p->anim = 0xFF;
    SetAnim(PANIM_SWING);
    TickAnim(false);
}

// Hotkey (manual) or auto-hunt choice -> start a cast. Returns true if started.
// Was the attack under way (and so the kill it makes) started by the player's own keys / stylus rune, or
// by auto-hunt (in->cast)? drops.c pays manual kills a rarity bonus (docs/DROPS.md).
static bool sCastManual;
bool Player_LastCastManual(void) { return sCastManual; }

static bool TryCast(const PlayerInput *in)
{
    static u8 sWhyCd;
    if (Death_Active() || Skill_IsSheep())              // polymorphed: four hooves, no sword
        return false;
    if (sWhyCd)
        sWhyCd--;
    u8 want = in->cast;
    bool manual = false;
    if (want == 0xFF)
        for (int k = 0; k < HOTKEY_KEYS; k++)
            if (in->pressed & gHotkeyKeys[k]) {
                want = gPlayer.hotkey[Hotkey_Slot(k, in->held)];
                manual = true;
                sLateCastT = 0;
                if (want == HOTKEY_EMPTY && !sWhyCd) {
                    Ui_Toast(gCastResultText[CAST_EMPTY], TC_MUTED);
                    sWhyCd = 30;
                }
                break;
            }
    if (want == 0xFF && sLateCastT) {                 // pressed as the last swing ended (TickLate); one that can't be
        sLateCastT = 0;                               // used now (its cooldown, MP) is let go without a word
        if (Skill_Check(sLateCast) == CAST_OK) {
            want = sLateCast;
            manual = true;
        }
    }
    bool holding = false;                             // ("holding basic attack button continues to
    if (want == 0xFF)                                 // attack") a held key whose slot is the basic attack swings again
        for (int k = 0; k < HOTKEY_KEYS; k++)         // as soon as the last swing ends (skills still want a press)
            if ((in->held & gHotkeyKeys[k]) && gPlayer.hotkey[Hotkey_Slot(k, in->held)] == HOTKEY_BASIC) {
                want = HOTKEY_BASIC;
                manual = holding = true;
                break;
            }
    u8 bonus = 0;
    if (want == 0xFF) {                               // a traced stylus rune finished: cast it now
        u8 rs;
        if (Rune_TakeCast(&rs, &bonus))
            want = rs;
    }
    if (want == 0xFF || want == HOTKEY_EMPTY)
        return false;
    CastResult r = Skill_Check(want);
    if (r == CAST_COOLDOWN && manual && want != HOTKEY_BASIC && Skill_Def(want)->kind == SK_SUMMON &&
        Skill_Def(want)->summon == SUMMON_TURRET && Skill_Detonate(want))
        return false;                                 // Tinkerer: the turret key while it recharges
    if (r != CAST_OK) {
        if (manual && !holding && !sWhyCd) {
            const SkillData *sd = want != HOTKEY_BASIC ? Skill_Def(want) : NULL;
            if (r == CAST_COOLDOWN && sd) {
                char b[40];
                unsigned t = (gPlayer.skillCd[want] + 59) / 60;
                snprintf(b, sizeof b, "%s: ready in %us", sd->name, t ? t : 1);
                Ui_Toast(b, TC_RED);
            } else if (r == CAST_NO_MP && sd) {
                char b[40];
                snprintf(b, sizeof b, "%s: not enough MP", sd->name);
                Ui_Toast(b, TC_RED);
            } else
                Ui_Toast(gCastResultText[r], TC_RED);
            sWhyCd = 30;
        }
        return false;
    }
    if (manual && want != HOTKEY_BASIC && Skill_Def(want)->rune && Rune_Begin(want))
        return false;                                 // trace its rune first (the pad casts it)
    Skill_SetRuneBonus(bonus);
    sCastManual = in->cast == 0xFF;                   // a hotkey or a traced rune, not auto-hunt's pick
    sProneAtk =want == HOTKEY_BASIC && gPlayer.body.grounded && (in->held & KEY_DOWN) &&
                !(in->held & (KEY_LEFT | KEY_RIGHT));
    StartCast(want);
    return true;
}

static void UpdateChannel(const PlayerInput *in)
{
    Player *p = &gPlayer;
    Body *b = &p->body;
    b->vx = 0;
    Body_Step(b, true);
    SetAnim(PANIM_ALERT);
    TickAnim(true);
    if ((in->held & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN)) || (in->pressed & (KEY_A | KEY_B))) {
        p->state = PS_GROUND;
        p->skillCd[p->castIdx] = 0;                   // cancelled: no cooldown
        Ui_Toast("Hearth cancelled", TC_MUTED);
        return;
    }
    if (p->channelTicks % 15 == 0)
        Fx_Spawn(FX_SPARKLE, FX_INT(b->x) - 10 + (s32)Rng_Range(21), FX_INT(b->y) - (s32)Rng_Range(26), false);
    if (--p->channelTicks == 0) {
        p->state = PS_GROUND;
        Skill_HearthArrive();
    }
}

// as a talk starts: a step or two away, to
// TALK_GAP px in front of them, then facing them. Only along the same floor, with no wall, door or rope there.
#define TALK_GAP 22
static s32 sStepTo, sStepFace;
static u8 sStepT;                                   // frames it may still take (0: no step)

s32 Player_TalkSpot(s32 atX)                        // where they'd stand to talk to someone at atX (-1: where they are)
{
    const Body *b = &gPlayer.body;
    s32 x = FX_INT(b->x), feet = FX_INT(b->y), d = x - atX;
    if (gPlayer.state != PS_GROUND || !b->grounded || (d < 0 ? -d : d) >= TALK_GAP - 2)
        return -1;
    s32 side = d ? (d < 0 ? -1 : 1) : -gPlayer.facing, to = atX + side * TALK_GAP;
    for (s32 k = x;; k += side) {
        if (!Body_FloorAt(k + side * b->halfW, feet))
            return -1;
        for (s32 up = 2; up < b->h; up += 6)
            if (Level_CollAt(k + side * b->halfW, feet - up) == COLL_SOLID)
                return -1;
        if (k == to)
            break;
    }
    if (RopeNearBy(to, feet - b->h / 2, PRESS_GRAB_MORE) >= 0 || !gLevel.info)
        return -1;
    for (u32 i = 0; i < gLevel.info->portalCount; i++) {
        const Portal *p = &gPortals[gLevel.info->portalFirst + i];
        if (!Portal_Hidden(p) && abs(to - p->x) <= 24 && abs(feet - p->y) <= 18)
            return -1;
    }
    return to;
}

void Player_TalkStep(s32 atX, s32 to)               // to: Player_TalkSpot's (-1: only the turn)
{
    s32 x = FX_INT(gPlayer.body.x);
    if (gPlayer.state != PS_GROUND)
        return;
    sStepFace = (to >= 0 ? to : x) < atX ? 1 : -1;
    if (to >= 0) {
        sStepTo = to;
        sStepT = 45;
    } else if (x != atX)
        gPlayer.facing = (s8)sStepFace;
}

static bool TalkStepTick(PlayerInput *go)
{
    Body *b = &gPlayer.body;
    s32 left = sStepTo - FX_INT(b->x);
    if (!Npc_Talking() || Scene_Active() || Vision_Active() || !b->grounded) {
        sStepT = 0;
        return false;
    }
    if (--sStepT == 0 || abs(left) <= 1 + abs(b->vx) / FX(1)) {
        if (sStepT)
            b->x = FX_FROM(sStepTo);
        b->vx = 0;
        gPlayer.facing = (s8)sStepFace;
        sStepT = 0;
        return false;
    }
    go->held = left < 0 ? KEY_LEFT : KEY_RIGHT;
    go->pressed = 0;
    go->cast = 0xFF;
    return true;
}

static bool sInWorld;

void Player_Update(const PlayerInput *in)
{
    sInWorld = true;
    Player *p = &gPlayer;
    Body *b = &p->body;
    TickLate(in);
    if (sSquash)
        sSquash--;
    if (p->invuln)
        p->invuln--;
    if (sTalkGrace && !Npc_Talking() && !Vision_Active() && !Scene_Active())
        sTalkGrace--;
    if (sKnockHold)
        sKnockHold--;
    if (sDashGuard)
        sDashGuard--;
    if (p->ropeCooldown)
        p->ropeCooldown--;

    if (p->state == PS_ROPE) {
        UpdateRope(in);
        return;
    }
    if (p->state == PS_CHANNEL) {
        UpdateChannel(in);
        return;
    }

    if (p->state == PS_ATTACK) {
        if (p->dashTicks) {                           // charge skills (Headbutt) dash first
            p->dashTicks--;
            b->vx = p->facing * FX(4.5);
            if (p->dashTicks % 4 == 0)
                Fx_Spawn(FX_DUST, FX_INT(b->x) - p->facing * 6, FX_INT(b->y) - 6, p->facing < 0);
        } else if (b->grounded) {
            b->vx = 0;                                // grounded attacks root the player
        }
        if (!p->attackHitDone && !p->dashTicks && (p->animStep >= 1 || p->attackTimer <= 2)) {
            if (p->castIdx == HOTKEY_BASIC)
                Skill_BasicAttack();
            else
                Skill_Execute(p->castIdx);
            p->attackHitDone = true;
        }
        Body_Step(b, true);
        TickAnim(true);
        if (--p->attackTimer == 0)
            p->state = b->grounded ? PS_GROUND : PS_AIR;
        return;
    }

    PlayerInput locked;
    if (sHurtLock) {                                  // knocked back: no steering, jumping or casting
        sHurtLock--;
        // ledge guard: a knockback stops at the edge of the platform it started on, it doesn't
        // throw you off it (MapleStory's little shove rarely does)
        Body *kb = &gPlayer.body;
        if (sKnockFloorY >= 0 && kb->vx) {
            s32 ahead = FX_INT(kb->x) + (kb->vx > 0 ? kb->halfW + 3 : -kb->halfW - 3);
            if (!Body_FloorAt(ahead, sKnockFloorY))
                kb->vx = 0;
        }
        if (!sHurtLock)
            sKnockFloorY = -1;
        locked = *in;
        locked.held = locked.pressed = 0;
        locked.cast = 0xFF;
        in = &locked;
    } else if (Ailment_Has(AIL_STUN)) {               // stunned: no steering, jumping or casting
        locked = *in;
        locked.held = locked.pressed = 0;
        locked.cast = 0xFF;
        in = &locked;
    } else if (Heat_Rooted()) {                       // heat.h Entangling: no walking or jumping; attacks
        locked = *in;                                 // and skills still go
        locked.held &= (u16)~(KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN);   // (no ropes, no dropping through)
        locked.pressed &= (u16)~(KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN | BTN_JUMP);
        in = &locked;
        if (b->grounded)
            b->vx = 0;
    } else if (sStepT) {
        locked = *in;
        if (TalkStepTick(&locked))
            in = &locked;
    }

    static bool sAirJumped;                           // this time off the ground
    static fx sLeapV;
    static u8 sJet;                                   // Scrap Boosters: the jets burn on for a moment on the way up
    if (sJet && !(--sJet % 5) && !b->grounded)
        Fx_Spawn(FX_ROCKET, FX_INT(b->x), Body_DrawFeet(b) + 13, p->facing < 0);
    if (TryGrabRope(in)) {
        sAirJumped = false;
        sLeapV = 0;
        SetAnim(ClimbAnim());
        TickAnim(false);
        return;
    }

    // Horizontal intent.
    s32 dir = 0;
    if (in->held & KEY_LEFT) dir = -1;
    else if (in->held & KEY_RIGHT) dir = 1;
    bool prone = b->grounded && (in->held & KEY_DOWN) && !dir;

    if (dir && !prone) {
        p->facing = (s8)dir;
        fx accel = b->grounded ? WALK_ACCEL : AIR_ACCEL;
        s32 ride = Mount_Riding() ? Mount_Speed() + p->stats.v[STAT_MOUNT_SPEED] + gPw[PWX_MOUNT] : 0;   // the mount + Mount Spd (Sylvanus)
        fx vmax = WALK_SPEED * clamp_s32(100 + p->stats.v[STAT_SPEED] + ride, 50, 220) / 100;   // Speed+, mount
        if (sLeapV > vmax && !b->grounded)            // thrown by a double jump: that speed holds until landing
            vmax = sLeapV;
        b->vx = clamp_s32(b->vx + dir * accel, -vmax, vmax);
    } else if (b->grounded) {
        if (b->vx > 0) b->vx = b->vx > FRICTION ? b->vx - FRICTION : 0;
        else if (b->vx < 0) b->vx = b->vx < -FRICTION ? b->vx + FRICTION : 0;
    }

    if (b->grounded)
        sAirJumped = false, sLeapV = 0;
    bool jump = (in->pressed & BTN_JUMP) || sLateJump;   // (auto-hunt's own jumps are pressed, never late)
    if (jump && (b->grounded || (sCoyote && !(in->held & KEY_DOWN)))) {
        sLateJump = sCoyote = 0;
        if (in->held & KEY_DOWN) {
            Body_TryDrop(b);
        } else {
            // Jump+ (gear): a little higher, capped at +20% so ledges stay where the maps put them
            b->vy = JUMP_VEL * clamp_s32(100 + p->stats.v[STAT_JUMP], 100, 120) / 100;
            if (Affliction_JumpPct() < 100)          // Cracked Bones: jump -10 %
                b->vy = b->vy * Affliction_JumpPct() / 100;
            b->grounded = false;
            PlayerSquash(SQ_LAUNCH, 7);
        }
    } else if ((in->pressed & BTN_JUMP) && !b->grounded && !sAirJumped && !(in->held & KEY_DOWN) && !gAutoHunt.enabled &&
               !Mount_Riding() && gLevel.info && gLevel.info->kind != ZKIND_JUMP) {
        // (a double jump that can "propel" you left, right or straight up) one in the air until
        // the feet or a rope are reached. The jump quests' climbs stay as they are.
        int pct = Skill_AirJump();
        if (pct) {
            sAirJumped = true;
            sLateJump = 0;
            sJet = p->classId == CLASS_TINKERER ? 14 : 0;
            b->vy = JUMP_VEL * (s32)sqrt32((u32)(dir ? pct * 80 : pct * 100)) / 100;     // (height goes with the square)
            if (Affliction_JumpPct() < 100)
                b->vy = b->vy * Affliction_JumpPct() / 100;
            if (dir) {
                sLeapV = WALK_SPEED * clamp_s32(100 + p->stats.v[STAT_SPEED], 50, 220) / 100 + FX(2.4) * pct / 100;
                b->vx = dir * sLeapV;
            }
            Sfx_PlayPitch(SND_SWING_THROW, 1150);      // no squash, just a puff
        }
    }

    if (TryCast(in))                                  // A / Y / X / R hotkeys, or auto-hunt
        return;

    bool wasAir = !b->grounded;
    fx fallV = b->vy;
    Body_Step(b, true);
    p->state = b->grounded ? PS_GROUND : PS_AIR;
    if (b->grounded)
        sCoyote = 0;
    else if (!wasAir && !gAutoHunt.enabled)           // walked off a ledge (a jump, a drop and a knock left it above)
        sCoyote = COYOTE_TICKS;
    if (wasAir && b->grounded && fallV > FX(3))
        PlayerSquash(SQ_LAND, fallV > FX(5.25) ? 10 : 7);   // a long fall lands harder

    if (Mount_Riding())        SetAnim(PANIM_SIT);     // in the saddle:
                                                       // MapleStory's sit pose, legs
                                                       // bent astride (the alert crouch when a worn piece has no
                                                       // sit art: Player_PoseAnim); the mount does the moving
    else if (!b->grounded)     SetAnim(PANIM_JUMP);
    else if (prone)            SetAnim(PANIM_PRONE);
    else if (b->vx != 0)       SetAnim(PANIM_WALK);
    else if (p->invuln)        SetAnim(PANIM_ALERT);
    else                       SetAnim(PANIM_STAND);
    TickAnim(true);
}

// ------------------------------------------------------------------ draw

// Drawn as a monster (Mob class pig, Druid's Shift): that species' 16-colour
// frames, driven by the player's animation state.
static bool DrawForm(MobId species, s32 x, s32 y, bool blink)
{
    const MobGfx *g = Gfx_Mob(species);
    if (species >= MOB_SPECIES_COUNT || !g)
        return false;
    Player *p = &gPlayer;
    u8 want = p->anim == PANIM_WALK || p->state == PS_ATTACK ? ANIM_MOVE
            : p->anim == PANIM_JUMP ? ANIM_JUMP : ANIM_STAND;
    if (want != p->formAnim) {
        p->formAnim = want;
        p->formStep = p->formTick = 0;
    }
    const AnimRange *r = &g->hdr.anims[want];
    u8 speed = p->state == PS_ATTACK ? 2 : 1;         // scurry while attacking
    p->formTick += speed;
    if (p->formTick >= g->delay[r->first + p->formStep]) {
        p->formTick = 0;
        if (++p->formStep >= r->count)
            p->formStep = 0;
    }
    u8 frame = g->seq[r->first + p->formStep];
    bool flip = p->facing > 0;
    s32 lunge = p->state == PS_ATTACK && !p->attackHitDone ? p->facing * 2 : 0;
    s32 ox = flip ? g->hdr.w - g->hdr.originX : g->hdr.originX;
    s32 sx, sy;
    bool vis = Gfx_ToScreen(x + lunge - ox, y - g->hdr.originY, g->hdr.w, g->hdr.h, &sx, &sy);
    SpriteSize gsz;
    u16 *gear = FormGear_Frame(OAM_PLAYER, species, frame, &gsz);   // Mob class: worn hat / top / weapon (formgear.c)
    if (gear)
        oamSet(&oamMain, OAM_PLAYER, sx, sy, SPRITE_PRIO_WORLD, 0, gsz, SpriteColorFormat_256Color,
               gear, -1, false, !vis || blink, flip, false, false);
    else
        oamSet(&oamMain, OAM_PLAYER, sx, sy, SPRITE_PRIO_WORLD, Gfx_MobPal(species), g->size, SpriteColorFormat_16Color,
               Gfx_MobFrame(OAM_PLAYER, species, frame), -1, false, !vis || blink, flip, false, false);
    return true;
}

void Player_ApplyClassLook(void)
{
    gPlayer.formAnim = 0xFF;
    gPlayer.frameDirty = true;
}

bool gManualAp;

static u16 ClassBase(int stat)              // the class's own STR..LUK before any AP
{
    const ClassData *c = &gClasses[gPlayer.classId];
    for (u8 i = 0; i < c->baseCount; i++)
        if (c->base[i].stat == STAT_STR + stat)
            return (u16)c->base[i].value;
    return 0;
}

u16 Player_ApFree(void)
{
    s32 earned = AP_PER_LEVEL * (gPlayer.level - 1), used = 0;
    for (int i = 0; i < 4; i++)
        used += gPlayer.baseStat[i] - ClassBase(i);
    return earned > used ? (u16)(earned - used) : 0;
}

bool Player_ApAdd(int stat)
{
    if (stat < 0 || stat > 3 || !Player_ApFree())
        return false;
    gPlayer.baseStat[stat]++;
    Player_RecalcStats();
    Save_RequestSoon();
    return true;
}

void Player_ApAutoSpend(void)
{
    const ClassData *c = &gClasses[gPlayer.classId];
    u16 f = Player_ApFree(), tot = c->apSplit[0] + c->apSplit[1];
    if (!f || !tot)
        return;
    u16 a = (u16)(f * c->apSplit[0] / tot);
    gPlayer.baseStat[c->apStat[0] - STAT_STR] += a;
    gPlayer.baseStat[c->apStat[1] - STAT_STR] += f - a;
    Player_RecalcStats();
    Save_RequestSoon();
}

u32 Player_ApResetCost(void) { return (u32)gPlayer.level * 200; }

bool Player_ApReset(void)
{
    u32 cost = Player_ApResetCost();
    if (cost > gPlayer.meso) {
        Ui_Toast("Not enough meso to reset AP", TC_RED);
        return false;
    }
    gPlayer.meso -= cost;
    for (int i = 0; i < 4; i++)
        gPlayer.baseStat[i] = ClassBase(i);
    Player_RecalcStats();
    Save_RequestSoon();
    Ui_Toast("AP back to spend", TC_GOLD);
    return true;
}

void Player_SetClass(u8 classId)
{
    Player *p = &gPlayer;
    const ClassData *c = &gClasses[classId];
    p->classId = classId;
    // stats = class base + the auto-assigned AP of every level so far
    for (int i = 0; i < 4; i++)
        p->baseStat[i] = 0;
    for (u8 i = 0; i < c->baseCount; i++)
        if (c->base[i].stat <= STAT_LUK)
            p->baseStat[c->base[i].stat - STAT_STR] = (u16)c->base[i].value;
    if (!gManualAp) {                               // (manual: every level's AP waits on the Hero page)
        p->baseStat[c->apStat[0] - STAT_STR] += c->apSplit[0] * (p->level - 1);
        p->baseStat[c->apStat[1] - STAT_STR] += c->apSplit[1] * (p->level - 1);
    }
    Skill_ResetForClass();
    Player_RecalcStats();
    // gear this class can't use goes back to the bag (twice: removing one piece can break another's reqs)
    for (int pass = 0; pass < 2; pass++)
        for (int slot = 0; slot < SLOT_COUNT; slot++) {
            u16 it = p->equip[slot];
            if (it == ITEM_NONE || Player_CanEquip(it) || !Inv_HasRoomFor(it))
                continue;
            ItemEnh e;
            Player_TakeOffEnh(slot, false, &e);
            Inv_AddEquip(it, &e);
        }
    // class kit: starter weapon + materials (only what the bag doesn't already have)
    for (u8 i = 0; i < c->kitCount; i++) {
        u16 it = c->kit[i].item;
        bool worn = false;
        for (int slot = 0; slot < SLOT_COUNT; slot++)
            worn |= p->equip[slot] == it;
        if (!worn && Inv_Count(it) == 0)
            Inv_Add(it, c->kit[i].count);
        if (gItems[it].slot == SLOT_WEAPON && gItems[it].type == ITYPE_EQUIP && p->equip[SLOT_WEAPON] == ITEM_NONE &&
            Inv_Count(it) && Player_Wear(it, NULL))
            Inv_Take(it, 1);
    }
    Player_RecalcStats();
    p->hp = Player_MaxHp();
    p->mp = Player_MaxMp();
    p->state = PS_AIR;
    Player_ApplyClassLook();
    Save_RequestSoon();
}

// Riding: the rider is drawn in FRONT of the mount in the sit pose, so the bent near leg hangs down
// its flank (astride) instead of the mount hiding everything below the waist. The two swap sprites for that: the
// rider takes OAM_MOUNT (the lower id = on top) and mount.c draws the creature in OAM_PLAYER. Only in the sit
// pose: standing poses (an attack, a knockback, the alert fallback when a worn piece has no sit art) keep the
// mount over the legs as before. Not while the tombstone owns OAM_PLAYER (death.c).
#define SADDLE_LIFT 2                     // px added to the mount's seat (mounts.json, "its back minus 6"): the sit
                                          // pose's hips are ~6 px above its feet, so the thigh lies along the back
bool Player_RiderInFront(void)
{
    return Mount_Seat() != 0 && Player_PoseAnim(gPlayer.anim) == PANIM_SIT && !Death_Active();
}

static bool sInWorld;                               // Player_Update ran since the last draw (character select only draws)

// the glint on a weapon with scrolls landed on it (glint.h)
static void WeaponGlint(void)
{
    if (!sInWorld || Death_Active() || Skill_FormSpecies() != MOB_NONE)
        Glint_Off();
    else
        Glint_Tick(&sMerged[gPlayer.curFrame * FRAME_BYTES_8BPP], SLOT_WEAPON,
                   gPlayer.equip[SLOT_WEAPON] == ITEM_NONE ? 0 : gPlayer.equipEnh[SLOT_WEAPON].ok);
    sInWorld = false;
}

void Player_Draw(void)
{
    FlushMerge();                                   // an outfit / look change since the last frame
    WeaponGlint();
    s32 x = FX_INT(gPlayer.body.x), y = Body_DrawFeet(&gPlayer.body);   // on a ramp: on its drawn line
    bool blinkForm = gPlayer.invuln && (gPlayer.invuln & 4);
    MobId form = Skill_FormSpecies();
    if (form != MOB_NONE && DrawForm(form, x, y, blinkForm))
        return;
    bool flip = gPlayer.facing > 0;       // source art faces left
    s32 ox = flip ? PLAYER_CELL - gPlayerGfx.originX : gPlayerGfx.originX;
    if (Mount_Seat()) {                   // riding: up on its back, rocked by its stride
        y -= Mount_Seat() + SADDLE_LIFT - Mount_Bob();
        x += Mount_SeatX();               // over its back, not its head
    }
    s32 sx, sy;
    bool visible = Gfx_ToScreen(x - ox, y - gPlayerGfx.originY, PLAYER_CELL, PLAYER_CELL, &sx, &sy);
    bool blink = gPlayer.invuln && (gPlayer.invuln & 4);
    s32 scx = 256, scy = 256;
    if (sSquash && !Mount_Seat())                         // riding: the mount carries the weight
        Feel_SquashScale((SquashKind)sSquashKind, sSquash, sSquashTotal, &scx, &scy);
    scx = scx * gPlayerShowScale / 256;                   // (beta B08) character creation: 2x
    scy = scy * gPlayerShowScale / 256;
    static bool sWasFront;
    bool front = Player_RiderInFront() && Mount_CreatureOam() < 0;   // swap only when no summon sprite is free
                                                                      // (mount.c Mount_CreatureOam)
    if (front != sWasFront) {             // the sprite it leaves: the mount (or nobody) takes it from mount.c
        Gfx_Hide(front ? OAM_PLAYER : OAM_MOUNT);
        sWasFront = front;
    }
    Feel_OamScaled(front ? OAM_MOUNT : OAM_PLAYER, FEEL_AFFINE_PLAYER, sx, sy, SPRITE_PRIO_WORLD, 0, PLAYER_SPRITE_SIZE,
                   SpriteColorFormat_256Color, sVram, PLAYER_CELL, PLAYER_CELL, flip, !visible || blink, scx, scy);
}

// ------------------------------------------------------------------ consumables

static u8 sUseCooldown;
s16 gPlayerShowScale = 256;

static s32 HealOf(const ItemData *it, s32 max, s16 flat, u8 pct) { (void)it; return flat + max * pct / 100; }

// A return scroll's town (level index): its own, or (nearest) the nearest town by road from here; -1 = none known.
// nearestHere: resolve "nearest" from where you stand (else -1 for it: the text says "the nearest town").
static int WarpTarget(const ItemData *it, bool nearestHere)
{
    if (it->use->useWarp == ITEM_WARP_NEAREST)
        return nearestHere && gLevel.info ? Death_NearestTown((u32)(gLevel.info - gLevels), false) : -1;
    for (int l = 0; l < LEVEL_COUNT; l++)
        if (gLevelHash[l] == it->use->useWarp)           // a town out for you: the nearest that isn't
            return Rep_HostileLevel(l) ? Death_NearestTown((u32)l, false) : l;
    return -1;
}

// a warp that isn't used up (the Croft Latchkey): seconds until it works again
static u32 sKeepReady;
static u32 KeepWait(const ItemData *it)
{
    u32 now = (u32)time(NULL);
    return it->use->useKeep && sKeepReady > now && sKeepReady - now <= it->use->useKeep ? sKeepReady - now : 0;   // (the clock went back: ready)
}

// the Teleport Rock (ITEM_WARP_ANY): the world map picks the zone (ui_worldmap.c), then this
void Player_TeleportDone(u16 item, int to)
{
    (void)item;                                     // the rock stays; a charge goes ("a recharge
    Inv_Take(ITEM_TELEPORT_CHARGE, 1);              // cost of mesos ... very select shops")
    Fx_Spawn(FX_SPARKLE, FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - gPlayer.body.h * 2 / 3, false);
    char b[48];
    snprintf(b, sizeof b, "Teleported to %s", gLevels[to].name);
    gMapCause = "teleport";
    Game_ChangeMap((u32)to);
    Ui_Toast(b, TC_GOLD);
    sUseCooldown = 30;
    Save_RequestSoon();
}

static bool UseWarp(u16 item, const ItemData *it)
{
    int here = gLevel.info ? (int)(gLevel.info - gLevels) : -1, to = WarpTarget(it, true);
    if (Dungeon_Depth()) {
        Ui_Toast("The dungeon's wards hold you here", TC_RED);
        return false;
    }
    if (it->use->useWarp == ITEM_WARP_ANY) {             // the Teleport Rock: pick on the world map
        if (BossFight_Casting()) {
            Ui_Toast("The rock won't wake", TC_RED);
            return false;
        }
        if (!Inv_Count(ITEM_TELEPORT_CHARGE)) {
            Ui_Toast("No Magical Charges", TC_RED);
            return false;
        }
        UiWorldMap_OpenTeleport(item);
        return false;                               // (nothing used yet: Player_TeleportDone, once a zone is picked)
    }
    if (to < 0 || BossFight_Casting()) {                // no reading yourself out of a Slam
        Ui_Toast("The scroll's ink won't take", TC_RED);
        return false;
    }
    bool croft = gLevels[to].zone == CROFT_HOME_ZONE;
    if (croft && !Croft_Owned()) {
        Ui_Toast("You have no Croft", TC_RED);
        return false;
    }
    if (croft && to == here) {
        Ui_Toast("You're already home", TC_MUTED);
        return false;
    }
    u32 wait = KeepWait(it);
    if (wait) {
        char w[40];
        snprintf(w, sizeof w, "Ready in %lu:%02lu", (unsigned long)(wait / 60), (unsigned long)(wait % 60));
        Ui_Toast(w, TC_RED);
        return false;
    }
    if (to == here || (gLevel.info && gLevel.info->kind == ZKIND_INTERIOR && it->use->useWarp == ITEM_WARP_NEAREST)) {
        Ui_Toast("You're already in town", TC_MUTED);
        return false;
    }
    if (it->use->useKeep)
        sKeepReady = (u32)time(NULL) + it->use->useKeep;
    else
        Inv_Take(item, 1);
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    Fx_Spawn(FX_SPARKLE, px, py - gPlayer.body.h * 2 / 3, false);
    char b[48];
    snprintf(b, sizeof b, "Returned to %s", gLevels[to].name);
    gMapCause = "warp";
    Game_ChangeMap((u32)to);                         // (arrives at the town's start; the mosaic resolves it)
    Ui_Toast(b, TC_GOLD);
    sUseCooldown = 30;
    Save_RequestSoon();
    return true;
}

void Player_UseText(u16 item, char *out, int n)
{
    const ItemData *it = &gItems[item];
    if (item >= ITEM_COUNT) {
        out[0] = 0;
        return;
    }
    if (item == ITEM_URIS_DAWN_GLASS) {
        snprintf(out, n, "Dawn here for %d min", DAWN_GLASS_SECS / 60);
        return;
    }
    if (item == ITEM_CLASS_WRIT) {
        snprintf(out, n, "Change class, Lv 10+");
        return;
    }
    if (Life_ToolSkill(item) >= 0) {                    // a life skill tool (life.h)
        snprintf(out, n, Life_ToolEquipped(item) ? "Equipped: %s" : "Equip for %s", gLifeSkills[Life_ToolSkill(item)].name);
        return;
    }
    if (Catchup_Journal(item) >= 0) {                   // a town's Field Journal: this hero's EXP
        Catchup_UseText(item, out, n);
        return;
    }
    if (Companion_ByEgg(item) >= 0) {                   // a pet's egg (companion.h, the nests)
        u32 m = Nest_Time(item) / 60;
        if (m >= 60)
            snprintf(out, n, "Pet House: hatches in %luh", (unsigned long)(m / 60));
        else
            snprintf(out, n, "Pet House: hatches in %lum", (unsigned long)m);
        return;
    }
    if (item == ITEM_ROTTEN_EGG) {                      // Mischief Night
        snprintf(out, n, gLevel.info && !gLevel.info->town ? "Stuns the Pumpkin Gang" : "Thrown at a townsperson");
        return;
    }
    if (it->use->useAmmo) {
        if (it->use->ammoAtt)                                // kunai, throwing stars
            snprintf(out, n, "Ammunition. ATT +%u", it->use->ammoAtt);
        else
            snprintf(out, n, "Ammunition");
        return;
    }
    if (it->use->costume != MOB_NONE) {                      // a festival costume
        snprintf(out, n, "%s for %u min", gMobNames[it->use->costume], (it->use->costumeSec ? it->use->costumeSec : 300) / 60);
        return;
    }
    if (Perform_SheetSong(item) >= 0) {                 // sheet music
        int sg = Perform_SheetSong(item);
        snprintf(out, n, "Performance Lv %d%s", Perform_SongLv(sg), Perform_SongKnown(sg) ? ". Known" : "");
        return;
    }
    if (it->use->useRecipe < RECIPE_COUNT) {                 // a recipe book
        const RecipeDef *r = &gRecipes[it->use->useRecipe];
        snprintf(out, n, "%s Lv %u%s", gLifeSkills[r->skill].name, r->lv, Life_RecipeKnown(it->use->useRecipe) ? ". Known" : "");
        return;
    }
    if (item == ITEM_WYRMBINDER_NET) {
        snprintf(out, n, "Nets the Legendary Black Dragon under %d%% HP", NET_HP_PCT);
        return;
    }
    if (it->use->useNet) {
        snprintf(out, n, "Nets a monster under %d%% HP", NET_HP_PCT);
        return;
    }
    if (it->use->useBag) {
        u8 tab = it->use->useBag - 1;
        snprintf(out, n, "+%d %s (%u/%d)", Inv_StepOf(tab), gInvTabName[tab], gInv.capacity[tab], Inv_CapOf(tab));
        return;
    }
    if (item == ITEM_SCROLL_SATCHEL || item == ITEM_GILDED_SCROLL_SATCHEL || item == ITEM_SCROLLMASTERS_SATCHEL) {
        snprintf(out, n, "Scrolls: %lu/%lu", (unsigned long)ScrollSack_Total(),   // the satchels' own,
                 (unsigned long)ScrollSack_Cap());                                 // every satchel's room added up
        return;
    }
    if (Coffer_Tier(item)) {                            // a Locked Coffer
        snprintf(out, n, "Needs Lockpicking %d", Coffer_Level(item));
        return;
    }
    if (it->use->useOpen) {                                  // a Mystery Box
        snprintf(out, n, it->use->useOpen == OPEN_RELIQUARY ? "Opens into one piece of gear" : "Opens into a random prize");
        return;
    }
    if (it->use->useWarp == ITEM_WARP_ANY) {
        snprintf(out, n, "To any map you've visited: 1 charge (%u held)", (unsigned)Inv_Count(ITEM_TELEPORT_CHARGE));
        return;
    }
    if (it->use->useWarp) {
        int to = WarpTarget(it, false);
        if (it->use->useKeep) {
            snprintf(out, n, "To %s, every %u min", to >= 0 ? gLevels[to].name : "", it->use->useKeep / 60);
            return;
        }
        snprintf(out, n, to >= 0 ? "Teleports you to %s" : "Teleports you to the nearest town",
                 to >= 0 ? gLevels[to].name : "");
        return;
    }
    if (it->use->useHpPct || it->use->useMpPct) {
        if (it->use->useHpPct == it->use->useMpPct)
            snprintf(out, n, "Restores %u%% HP + MP", it->use->useHpPct);
        else
            snprintf(out, n, "Restores %u%% HP, %u%% MP", it->use->useHpPct, it->use->useMpPct);
    } else if (it->use->useHp && it->use->useMp) {
        snprintf(out, n, "+%d HP  +%d MP", it->use->useHp, it->use->useMp);
    } else if (it->use->useHp) {
        snprintf(out, n, it->use->buffSec ? "+%d HP" : "Restores %d HP", it->use->useHp);
    } else if (it->use->useMp) {
        snprintf(out, n, "Restores %d MP", it->use->useMp);
    } else if (it->use->useCures) {
        Ailment_CureText(it->use->useCures, out, n);       // "Cures Poison"
    } else if (Affliction_ItemDef(item) && Affliction_ItemDef(item)->remedy) {
        Affliction_RemedyText(Affliction_ItemDef(item)->remedy, out, n);   // "Cures Sporesick"
    } else if (Affliction_ItemDef(item) && Affliction_ItemDef(item)->wardSec) {
        Ward_EffectText(Affliction_ItemDef(item), out, n);   // (boss prep) "Blocks Sporesick, Poison, 10m"
    } else if (!it->use->buffSec) {
        snprintf(out, n, "-");
    } else {
        out[0] = 0;
    }
    if (it->use->useCures && (it->use->useHp || it->use->useMp || it->use->useHpPct || it->use->useMpPct)) {   // and heals
        int len = (int)strlen(out);
        if (len < n - 3) {
            snprintf(out + len, n - len, ". ");
            Ailment_CureText(it->use->useCures, out + len + 2, n - len - 2);
        }
    }
    if (it->use->buffSec) {                                  // a food / tonic buff: "ATT +5 for 5 min"
        int len = (int)strlen(out);
        for (int k = 0; k < 2 && it->use->buffStat[k] < STAT_COUNT && len < n - 1; k++) {
            bool pct = Stat_IsPct(it->use->buffStat[k]);
            len += snprintf(out + len, n - len, "%s%s %+d%s", len ? (k ? ", " : ". ") : "", gStatLabel[it->use->buffStat[k]],
                            it->use->buffAmt[k], pct ? "%" : "");
        }
        const AilItemDef *rd = Affliction_ItemDef(item);   // prep food: "Darkness resist 50%"
        if (rd && rd->resAil && len < n - 4) {
            len += snprintf(out + len, n - len, ", ");
            Ward_ResistText(rd, out + len, n - len);
            len = (int)strlen(out);
        }
        if (len < n - 1) {
            if (it->use->buffSec % 60)
                snprintf(out + len, n - len, ", %us", it->use->buffSec);
            else
                snprintf(out + len, n - len, ", %um", it->use->buffSec / 60);
        }
    }
}

static void SipNote(u16 item, s32 hp, s32 mp);
bool Player_UseItem(u16 item)
{
    const ItemData *it = &gItems[item];
    if (item >= ITEM_COUNT || it->type != ITYPE_USE || it->use->useAmmo || gPlayer.hp <= 0 || !Inv_Count(item))
        return false;                                   // (ammunition: skills burn it)
    if (item == ITEM_URIS_DAWN_GLASS)                   // Uri's Dawn-Glass: never spent
        return Quest_DawnGlassUse();
    if (item == ITEM_CLASS_WRIT)                        // the class list opens; spent on its confirm
        return UiRespec_UseWrit();
    if (Life_ToolSkill(item) >= 0)                      // a life skill tool: picked, never spent (life.h)
        return Life_ToolUse(item);
    if (Catchup_Journal(item) >= 0)                     // a town's Field Journal (catchup.h)
        return Catchup_Use(item);
    if (Perform_SheetSong(item) >= 0)                   // sheet music: learn the song (mg_perform.c)
        return Perform_LearnSheet(item);
    if (Companion_ByEgg(item) >= 0)                     // a pet's egg: the pet is yours (companion.h)
        return Companion_UseEgg(item);
    if (item == ITEM_WYRMBINDER_NET) {                  // the Black Dragon, alive (The Last Legend)
        bool weak = false;
        int m = Mobs_BindTarget(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - gPlayer.body.h / 2,
                                MOB_LEGENDARY_BLACK_DRAGON, &weak);
        if (m < 0 || !Quest_AnyWantsBoss(MOB_LEGENDARY_BLACK_DRAGON)) {
            Ui_Toast(m < 0 ? "No dragon close enough to net" : "The net won't close on it", TC_MUTED);
            return false;
        }
        if (!weak) {
            char b[56];
            snprintf(b, sizeof b, "It's too strong yet (under %d%% HP)", NET_HP_PCT);
            Ui_Toast(b, TC_RED);
            return false;
        }
        Inv_Take(item, 1);
        Quest_SetFlag(QFLAG_LEG_DRAGON_SPARED);         // first: the boss goal's film sees it (films.json)
        Mobs_Bind(m);
        sUseCooldown = 30;
        Save_RequestSoon();
        return true;
    }
    if (it->use->useNet) {                                   // a capture net: thrown at the monster in reach
        bool weak = false;
        int m = Mobs_NetTarget(FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - gPlayer.body.h / 2, &weak);
        if (m < 0) {
            Ui_Toast("Nothing close enough to net", TC_MUTED);
            return false;
        }
        if (!weak) {
            char b[56];
            snprintf(b, sizeof b, gMobs[m].boss ? "It's far too strong to net" : "Wear it down first (under %d%% HP)",
                     NET_HP_PCT);
            Ui_Toast(b, TC_RED);
            return false;
        }
        Inv_Take(item, 1);
        Mobs_Capture(m);
        sUseCooldown = 30;
        Save_RequestSoon();
        return true;
    }
    if (it->use->useWarp)                                    // a return scroll
        return UseWarp(item, it);
    if (it->use->useRecipe != 0xFFFF) {                      // a recipe book: learn it (life.c)
        if (!Life_UseRecipeBook(item))
            return false;
        sUseCooldown = 30;
        Save_RequestSoon();
        return true;
    }
    if (item == ITEM_SCROLL_SATCHEL || item == ITEM_GILDED_SCROLL_SATCHEL || item == ITEM_SCROLLMASTERS_SATCHEL) {   // a satchel: the
        extern const UiPageDef gPageScrollCase;         // case, where you stand (it stays in the bag)
        extern bool gScrollCaseAway;
        gScrollCaseAway = true;
        Ui_PushPage(&gPageScrollCase);
        return false;
    }
    if (it->use->useBag) {                                   // a Bag Expansion coupon
        u8 tab = it->use->useBag - 1;
        // no once-only bags: every
        // bag adds its slots, up to the tab's most
        if (!Inv_ExpandFrom(tab, it->use->bagUnique)) {
            Ui_Toast("That pocket is as big as it gets", TC_MUTED);
            return false;
        }
        Inv_Take(item, 1);
        Inv_MarkBagSewn(it->use->bagUnique);
        char b[48];
        snprintf(b, sizeof b, "%s tab: %u slots", gInvTabName[tab], gInv.capacity[tab]);
        Ui_Toast(b, TC_GREEN);
        sUseCooldown = 30;
        Save_RequestSoon();
        return true;
    }
    if (item == ITEM_ROTTEN_EGG) {                      // Mischief Night: at the townsperson in reach
        if (!Festival_ThrowEgg())
            return false;
        Inv_Take(item, 1);
        sUseCooldown = 30;
        return true;
    }
    if (it->use->costume != MOB_NONE) {                      // a festival costume (festival.c)
        if (!Festival_PutOnCostume(it->use->costume, it->use->costumeSec))
            return false;
        Inv_Take(item, 1);
        sUseCooldown = 30;
        Save_RequestSoon();
        return true;
    }
    if (it->use->useOpen) {                                  // a Mystery Box: its reveal card opens next frame
        if (!MysteryBox_Use(item))
            return false;
        sUseCooldown = 30;
        return true;
    }
    const AilItemDef *ad = Affliction_ItemDef(item);    // a remedy for a lingering affliction
    if (ad && ad->wardSec) {                            // (boss prep) a ward: on for its minutes
        if (!Ward_Use(item))
            return false;
        Inv_Take(item, 1);
        Fx_Spawn(FX_AURA_GOLD, FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - 4, false);
        sUseCooldown = 30;
        return true;
    }
    if (ad && ad->remedy) {
        if (!Affliction_UseRemedy(item)) {
            Ui_Toast("Nothing to cure", TC_MUTED);
            return false;
        }
        Inv_Take(item, 1);
        Fx_Spawn(FX_SPARKLE, FX_INT(gPlayer.body.x), FX_INT(gPlayer.body.y) - gPlayer.body.h * 2 / 3, false);
        sUseCooldown = 30;
        return true;
    }
    s32 maxHp = Player_MaxHp(), maxMp = Player_MaxMp();
    s32 hp = HealOf(it, maxHp, it->use->useHp, it->use->useHpPct), mp = HealOf(it, maxMp, it->use->useMp, it->use->useMpPct);
    bool cures = (it->use->useCures & Ailment_Mask()) != 0;    // a cure for what the hero has
    if (cures && Ailment_CureWait()) {                  // a hard boss fight: one cure every CURE_WAIT_S s
        char b[32];
        snprintf(b, sizeof b, "Cures ready in %ds", (Ailment_CureWait() + 59) / 60);
        Ui_Toast(b, TC_MUTED);
        return false;
    }
    bool gain = (hp > 0 && gPlayer.hp < maxHp) || (mp > 0 && maxMp > 0 && gPlayer.mp < maxMp) || cures ||
                it->use->buffSec;                            // a buff food is eaten for its buff
    if (!gain) {
        Ui_Toast(it->use->useCures && !hp && !mp ? "Nothing to cure" : hp > 0 ? "HP is already full" : "MP is already full",
                 TC_MUTED);
        return false;
    }
    Inv_Take(item, 1);
    if (cures)
        Ailment_Cure(it->use->useCures);
    int more = Companion_PotionPct() + gPw[PWX_POTION];  // a pet's Potion bonus, Hearty Draught
    hp = hp * (100 + more) / 100;
    mp = mp * (100 + more) / 100;
    hp = Ailment_PotionHeal(hp);
    hp = Heat_Heal(hp);                                 // heat.h: Grievous // rot: half the healing; a boss's curse: half / a quarter
    if (it->use->buffSec)
        Life_StartBuff(item);
    s32 dh = hp > maxHp - gPlayer.hp ? maxHp - gPlayer.hp : hp;
    s32 dm = mp > maxMp - gPlayer.mp ? maxMp - gPlayer.mp : mp;
    gPlayer.hp += dh;
    gPlayer.mp += dm;
    SipNote(item, dh, dm);
    s32 px = FX_INT(gPlayer.body.x), py = FX_INT(gPlayer.body.y);
    if (dh > 0)
        DmgNum_Spawn(px, py - gPlayer.body.h - 12, dh, DMG_HEAL);
    if (dm > 0)
        DmgNum_Spawn(px + 8, py - gPlayer.body.h - 22, dm, DMG_MANA);
    Fx_Spawn(FX_SPARKLE, px, py - gPlayer.body.h * 2 / 3, false);
    Fx_Spawn(FX_AURA_GREEN, px, py - 4, false);       // a potion: a green glow rises around you
    sUseCooldown = 30;
    Save_RequestSoon();
    return true;
}

// the smallest item that covers what's missing, else the biggest there is (don't waste elixirs)
// Starred cooking and potions were made on purpose: only when no plain one helps (gives an eighth of the
// bar, or all that's missing). It took the starred Camp Stew first, as the bigger one.
static int PickOf(bool wantHp, s32 missing, bool starred)
{
    int best = -1;
    s32 bestAmt = 0, unit = (wantHp ? Player_MaxHp() : Player_MaxMp()) / 8;
    bool bestCovers = false;
    for (int s = 0; s < gInv.capacity[ITYPE_USE]; s++) {
        int i = gInv.slot[ITYPE_USE][s].item;
        if (i == ITEM_EMPTY || i == best)
            continue;
        const ItemData *it = &gItems[i];
        if (it->stars && !starred)
            continue;
        s32 amt = wantHp ? HealOf(it, Player_MaxHp(), it->use->useHp, it->use->useHpPct)
                         : HealOf(it, Player_MaxMp(), it->use->useMp, it->use->useMpPct);
        if (amt <= 0 || (it->use->useHpPct >= 100 && missing < Player_MaxHp() / 2))
            continue;
        bool covers = amt >= missing;
        if (best < 0 || (covers && (!bestCovers || amt < bestAmt)) || (!covers && !bestCovers && amt > bestAmt)) {
            best = i; bestAmt = amt; bestCovers = covers;
        }
    }
    return starred || bestCovers || bestAmt >= unit ? best : -1;
}

static int Pick(bool wantHp, s32 missing)
{
    int best = PickOf(wantHp, missing, false);
    return best >= 0 ? best : PickOf(wantHp, missing, true);
}

// Away hunting (offline.c): drink the HP item auto-hunt would pick for `missing`, quietly. Returns the HP it gives
// (0 = nothing left to drink).
s32 Player_OfflineDrink(s32 missing)
{
    int best = Pick(true, missing);
    if (best < 0)
        return 0;
    const ItemData *it = &gItems[best];
    s32 hp = Pw_Plus(PWX_POTION, HealOf(it, Player_MaxHp(), it->use->useHp, it->use->useHpPct));
    Inv_Take((u16)best, 1);
    return hp;
}

bool Player_QuickUse(bool wantHp)
{
    if (sUseCooldown || gPlayer.hp <= 0)
        return false;
    s32 missing = wantHp ? Player_MaxHp() - gPlayer.hp : Player_MaxMp() - gPlayer.mp;
    if (missing <= 0)
        return false;
    int best = Pick(wantHp, missing);
    return best >= 0 && Player_UseItem((u16)best);
}

// Settings "Use cures on ailments" (on unless gAutoUse AUTOUSE_NO_CURE): once an ailment has shown for a
// second and has 3 s or more to run (a stun is over first), the narrowest cure in the bag for it; All-Cure last
bool Player_AutoCure(void)
{
    if (sUseCooldown || gPlayer.hp <= 0 || (gAutoUse & AUTOUSE_NO_CURE) || Ailment_CureWait())
        return false;                                   // the boss-fight cure wait holds it too
    u8 want = 0;
    for (u8 k = 0; k < AIL_COUNT; k++) {
        u16 total, left = Ailment_Ticks(k, &total);
        if (k != AIL_STUN && left >= 3 * 60 && total - left >= 60)
            want |= (u8)(1u << k);
    }
    if (!want)
        return false;
    int best = -1, bestScore = 0;
    for (int s = 0; s < gInv.capacity[ITYPE_USE]; s++) {
        int i = gInv.slot[ITYPE_USE][s].item;
        if (i == ITEM_EMPTY || !(gItems[i].use->useCures & want))
            continue;
        const ItemData *it = &gItems[i];
        int score = __builtin_popcount(it->use->useCures) * 1000 + (it->use->useHp || it->use->useHpPct ? 500 : 0) + it->price;
        if (best < 0 || score < bestScore) {
            best = i;
            bestScore = score;
        }
    }
    return best >= 0 && Player_UseItem((u16)best);
}

// A bound item you've run out of: the closest of its kind (HP / MP) in the bag, so you still
// work through everything you carry; the key keeps its own item (it used to move to the other one for good, or lose its
// binding: a Return Scroll or a net always did). ITEM_NONE: nothing like it.
static s32 HealAmount(u16 item, bool hp)
{
    if (item >= ITEM_COUNT)
        return 0;
    const ItemData *it = &gItems[item];
    return hp ? HealOf(it, Player_MaxHp(), it->use->useHp, it->use->useHpPct) : HealOf(it, Player_MaxMp(), it->use->useMp, it->use->useMpPct);
}

static u16 Substitute(u16 gone)
{
    bool hp = HealAmount(gone, true) >= HealAmount(gone, false);
    s32 want = HealAmount(gone, hp), bd = 0x7FFFFFFF;
    u16 best = ITEM_NONE;
    // second pass: one that gives more of the other (a meal of 30 HP, 60 MP) before nothing at all
    for (int any = 0; want > 0 && best == ITEM_NONE && any < 2; any++)
        for (int s = 0; s < gInv.capacity[ITYPE_USE]; s++) {
            u16 i = gInv.slot[ITYPE_USE][s].item;
            if (i == ITEM_EMPTY || HealAmount(i, hp) <= 0 || (!any && HealAmount(i, !hp) > HealAmount(i, hp)))
                continue;
            s32 d = abs_s32(HealAmount(i, hp) - want);
            if (d < bd) { bd = d; best = i; }
        }
    return best;
}

// auto-hunt's own pick. It waited until MP was all but gone, so "the smallest that covers what's missing" was
// always a 600 MP dish or an elixir: 92 Blue Potions sat untouched while it ate the good cooking. Now the
// smallest plain potion or food (no stars, no buff, nothing rare) that gives an eighth of MaxMP, else the biggest plain
// one; the good things only when there is nothing plain.
bool Player_AutoMp(void)
{
    if (sUseCooldown || gPlayer.hp <= 0 || gPlayer.mp >= Player_MaxMp())
        return false;
    s32 unit = Player_MaxMp() / 8, bestAmt = 0;
    int best = -1;
    for (int s = 0; s < gInv.capacity[ITYPE_USE]; s++) {
        int i = gInv.slot[ITYPE_USE][s].item;
        if (i == ITEM_EMPTY)
            continue;
        const ItemData *it = &gItems[i];
        if (it->use->useMp <= 0 || it->stars || it->use->buffSec || it->rarity >= RARITY_RARE)
            continue;
        s32 amt = it->use->useMp;
        if (best < 0 || (amt >= unit ? bestAmt < unit || amt < bestAmt : amt > bestAmt && bestAmt < unit)) {
            best = i;
            bestAmt = amt;
        }
    }
    return best >= 0 ? Player_UseItem((u16)best) : Player_QuickUse(false);
}

// What a key would use: its bound item, or for the Auto potion key the best item for
// what's missing (HP first, as pressing it does). At full HP / MP Auto shows the HP item
// it would reach for first.
u16 Player_KeyItem(int key, bool *ready)
{
    bool alive = !sUseCooldown && gPlayer.hp > 0;
    u16 item = gPlayer.hotItem[key];
    *ready = false;
    if (item == ITEM_NONE)
        return ITEM_NONE;
    if (item != ITEM_AUTO) {
        u16 use = Inv_Count(item) ? item : Substitute(item);
        *ready = alive && use != ITEM_NONE;
        return use == ITEM_NONE ? item : use;       // run out, nothing like it either: stays bound, shown dim
    }
    s32 hpMiss = Player_MaxHp() - gPlayer.hp, mpMiss = Player_MaxMp() - gPlayer.mp;
    int best = hpMiss > 0 ? Pick(true, hpMiss) : -1;
    if (best < 0 && mpMiss > 0)
        best = Pick(false, mpMiss);
    *ready = alive && best >= 0;
    if (best < 0)
        best = Pick(true, Player_MaxHp() / 2);      // idle: the HP item it would drink first
    if (best < 0)
        best = Pick(false, Player_MaxMp() / 2);
    return best < 0 ? ITEM_NONE : (u16)best;
}

u32 Player_MpItemCount(void)
{
    u32 n = 0;
    for (int s = 0; s < gInv.capacity[ITYPE_USE]; s++) {
        const ItemStack *st = &gInv.slot[ITYPE_USE][s];
        if (st->item != ITEM_EMPTY && (gItems[st->item].use->useMp > 0 || gItems[st->item].use->useMpPct > 0))
            n += st->count;
    }
    return n;
}

u16 Player_AutoSupply(void)
{
    int best = Pick(true, Player_MaxHp() / 2);      // what auto-hunt reaches for at half HP
    return best < 0 ? ITEM_NONE : (u16)best;
}

void Player_TickUse(void)
{
    if (sUseCooldown)
        sUseCooldown--;
}

// ------------------------------------------------------------------ bound consumables

// L's potion while L + R + Start can still follow (report.c): a plain potion drunk from L is remembered, and put back
static struct { u16 item; s32 hp, mp; bool armed; } sSip = { ITEM_NONE, 0, 0, false };
bool Player_SipPlain(void)                      // what L would use now can be put back (nothing at all: also true)
{
    u16 item = gPlayer.hotItem[HOTITEM_L];
    if (item == ITEM_AUTO) {                    // (as Player_UseHotItem picks: a buffed dish when nothing plain is left)
        s32 hp = Player_MaxHp() - gPlayer.hp, mp = Player_MaxMp() - gPlayer.mp;
        int best = hp > 0 ? Pick(true, hp) : -1;
        if (best < 0 && mp > 0)
            best = Pick(false, mp);
        item = best < 0 ? ITEM_NONE : (u16)best;
    } else if (item < ITEM_COUNT && !Inv_Count(item))
        item = Substitute(item);
    if (item >= ITEM_COUNT)
        return true;
    const ItemUse *u = gItems[item].use;
    return (u->useHp || u->useMp || u->useHpPct || u->useMpPct) && !u->buffSec && !u->useCures;
}
void Player_SipArm(void) { sSip.armed = true; sSip.item = ITEM_NONE; }
void Player_SipDisarm(void) { sSip.armed = false; }
static void SipNote(u16 item, s32 hp, s32 mp)
{
    if (sSip.armed && !gItems[item].use->buffSec && !gItems[item].use->useCures) {
        sSip.item = item;
        sSip.hp = hp;
        sSip.mp = mp;
    }
}
void Player_SipUndo(void)
{
    if (sSip.item >= ITEM_COUNT || gPlayer.hp <= 0)
        return;
    if (!Inv_Add(sSip.item, 1)) {                   // (it says what didn't fit)
        gPlayer.hp = gPlayer.hp - sSip.hp > 1 ? gPlayer.hp - sSip.hp : 1;
        gPlayer.mp = gPlayer.mp - sSip.mp > 0 ? gPlayer.mp - sSip.mp : 0;
        sUseCooldown = 0;
        if (gTest.on)
            Log("test: %s put back, HP -%ld MP -%ld", gItems[sSip.item].name, (long)sSip.hp, (long)sSip.mp);
    }
    sSip.item = ITEM_NONE;
}

bool Player_UseHotItem(int key)
{
    u16 item = gPlayer.hotItem[key];
    if (item == ITEM_NONE)
        return false;
    if (item == ITEM_AUTO) {                        // the best thing for what's missing, HP first
        if (!sUseCooldown && !Player_QuickUse(gPlayer.hp < Player_MaxHp()))   // (the "Nothing
            Player_QuickUse(false);                 // to use" chip on every empty press is gone; the key just does nothing)
        return true;
    }
    if (!Inv_Count(item)) {
        u16 other = Substitute(item);               // this press drinks it; the key stays bound to its own
        if (other == ITEM_NONE) {
            char b[48];
            snprintf(b, sizeof b, "Out of %s", gItems[item].name);
            Ui_Toast(b, TC_RED);
            return true;
        }
        item = other;
    }
    if (!sUseCooldown)                              // (the press is the item's either way)
        Player_UseItem(item);
    return true;
}

void Player_BindItem(int key, u16 item)
{
    for (int k = 0; k <= HOTITEM_L; k++)
        if (item != ITEM_NONE && gPlayer.hotItem[k] == item)
            gPlayer.hotItem[k] = ITEM_NONE;
    gPlayer.hotItem[key] = item;
    Save_RequestSoon();
}
