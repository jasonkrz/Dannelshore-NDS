#include "legacy.h"
#include "demo.h"
#include "sfx.h"
#include "testmode.h"
#include "talent.h"
#include "save.h"
#include "petbattle.h"
#include "heat.h"
#include "ailment.h"
#include "debuff.h"
#include "borrow.h"
#include "gen/tables.h"
#include "evolve.h"
#include "guide.h"
#include "life.h"
#include "minigame.h"
#include <fat.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "autohunt.h"
#include "inventory.h"
#include "level.h"
#include "player.h"
#include "recall.h"
#include "weaponskill.h"
#include "skill.h"
#include "world.h"
#include "drops.h"
#include "grist.h"
#include "pet.h"
#include "worldboss.h"
#include "catchup.h"
#include "voice.h"
#include "feel.h"
#include "log.h"
#include "mount.h"
#include "companion.h"
#include "petcare.h"

#define AUTOSAVE_FRAMES (60 * 60)

_Static_assert(sizeof(MarketSave) == 176, "MarketSave layout changed");
_Static_assert(sizeof(ItemEnhSave) == 30 && sizeof(CraftSave) == 8, "ItemEnh save layout changed");
_Static_assert(sizeof(PostItem) == 48 && sizeof(PostSave) == 284 && sizeof(PostBox) == 4684, "PostBox save layout changed");
_Static_assert(offsetof(SaveData, post) == 22888, "v33 must append to v32 (older saves load as a zero-extended prefix)");
_Static_assert(offsetof(SaveData, bestiaryMore) == 27572, "v34 must append to v33 (older saves load as a zero-extended prefix)");
_Static_assert(offsetof(SaveData, masteryExp) == 39860, "v35 must append to v34 (older saves load as a zero-extended prefix)");
_Static_assert(offsetof(SaveData, questsMore) == 39872, "v36 must append to v35 (older saves load as a zero-extended prefix)");
_Static_assert(offsetof(SaveData, web) == 42944, "v37 must append to v36 (older saves load as a zero-extended prefix)");
_Static_assert(offsetof(SaveData, gods) == 43968, "v38 must append to v37 (older saves load as a zero-extended prefix)");
_Static_assert(offsetof(SaveData, recallBest) == 79808 && RECALL_MAX == 16 && MG_BEST_MAX == 36, "v94 (best times, minigame grades) must append to v93");
_Static_assert(offsetof(SaveData, weaponSkill) == 79912 && WSKILL_MAX == 16, "v95 (weapon skills) must append to v94");
_Static_assert(sizeof(SaveData) == 79944 && AFF_COUNT == 9, "SaveData v95-96 layout changed: bump SAVE_VERSION + tools/make_test_save.py");
_Static_assert(offsetof(SaveData, questOrder) == 75704 && sizeof(QuestOrderSave) == 4, "v92 (quest order) must append to v91");
_Static_assert(offsetof(SaveData, favBag) == 75688 && INV_CAP <= 32 * 3 && SLOT_COUNT <= 32, "v91 (favourite gear) must append to v90");
_Static_assert(offsetof(SaveData, sack) == 75112 && SCROLL_SACK_KINDS == 64, "v89 (scroll satchels) must append to v88");
_Static_assert(offsetof(SaveData, pb) == 75048, "v88 (pet battles) must append to v87");
_Static_assert(offsetof(SaveData, collectMore) == 74536, "v87 (Collection log 3072-4095) must append to v86");
_Static_assert(offsetof(SaveData, postX) == 74256 && sizeof(PostGotX) == 264 && sizeof(HardcoreSave) == 16, "v86 (slots 5-12, Hardcore) must append to v85");
_Static_assert(offsetof(SaveData, lifeTool) == 72096, "v83 (life skill tools) must append to v82");
_Static_assert(offsetof(SaveData, recipesMade) == 72160, "v84 (recipes made) must append to v83");
_Static_assert(offsetof(SaveData, heatRank) == 74208, "v85 (heat) must append to v84");
_Static_assert(LIFE_SAVE_MADE >= RECIPE_COUNT, "the save keeps one made output per recipe at most");
_Static_assert(offsetof(SaveData, care) == 71448, "v82 (Animal Training) must append to v81");
_Static_assert(offsetof(SaveData, comp) == 71172, "v81 (companion pets) must append to v80");
_Static_assert(offsetof(SaveData, endlessWeek) == 71164, "v80 (endless revives) must append to v79");
_Static_assert(offsetof(SaveData, bagRf) == 71044, "v79 (reforge counts) must append to v78");
_Static_assert(offsetof(SaveData, pity) == 70752 && sizeof(PitySave) == 132, "v77 (pity, reset step) must append to v76");
_Static_assert(offsetof(SaveData, afflictions) == 70748 && AFF_COUNT <= 16, "v75 (afflictions) must append to v74");
_Static_assert(offsetof(SaveData, questFlagsMore2) == 70236 && QUEST_FLAG_SAVE == 256, "v74 (story flags 129-256) must append to v73");
_Static_assert(offsetof(SaveData, questsMore3) == 67164 && QUEST_SAVE_MAX == 1024, "v73 (quests 769-1024) must append to v72");
_Static_assert(offsetof(SaveData, festLife) == 67080 && sizeof(FestLifeSave) == 84, "v72 (festival feats) must append to v71");
_Static_assert(offsetof(SaveData, borrowed) == 67064, "v71 (borrowed techniques) must append to v70");
_Static_assert(offsetof(SaveData, mountMore) == 66872, "v70 (mounts 17-64) must append to v69");
_Static_assert(offsetof(SaveData, fest) == 66808 && sizeof(FestivalSave) == 64, "v68 (festivals) must append to v67");
_Static_assert(offsetof(SaveData, featMore) == 66264 && offsetof(SaveData, achMore) == 66296, "v67 (feats 65-128) must append to v66");
_Static_assert(offsetof(SaveData, loadoutWeb) == 64704 && sizeof(LoadoutWebSave) * LOADOUT_COUNT == 1560, "v66 (loadout talents) must append to v65");
_Static_assert(offsetof(SaveData, loadout) == 64308 && sizeof(LoadoutSave) * LOADOUT_COUNT == 396, "v64 (loadouts) must append to v63");
_Static_assert(offsetof(SaveData, titleEarned) == 63260 && offsetof(SaveData, journalDay) == 63280 && TITLE_SAVE_BITS == 128 &&
               offsetof(SaveData, shopStockMore2) == 63284 && sizeof(ShopStockSave) * SAVE_SHOP_LINES_MORE2 == 1024,
               "v63 (titles, catch-up journal) must append to v62");
_Static_assert(offsetof(SaveData, dgNormal) == 63148 && offsetof(SaveData, vault) == 63204 && DUNGEON_SAVE_ALL == 24,
               "v62 (dungeon difficulty, weekly chest) must append to v61");
_Static_assert(offsetof(SaveData, wbDay) == 63128 && WB_SAVE_BITS == 128, "v61 (world bosses) must append to v60");
_Static_assert(offsetof(SaveData, repeatDay) == 63116, "v60 (the board's recurring notices) must append to v59");
_Static_assert(offsetof(SaveData, collect) == 61580 && COLLECT_SAVE_LO == 1536, "v59 (Collection log) must append to v58");
_Static_assert(offsetof(SaveData, bagLife) == 44032 && sizeof((SaveData *)0)->bagLife == 2208, "v58 (the reagent bag) must sit exactly on the v39 vault rows");
_Static_assert(INV_LIFE_CAP <= SAVE_LIFE_ROWS, "the reagent bag outgrew the save");
_Static_assert(offsetof(SaveData, lootFilter) == 61036, "v57 (loot filter, marks) must append to v56");
_Static_assert(offsetof(SaveData, recipesKnown) == 60524, "v56 (learned recipes) must append to v55");
_Static_assert(LIFE_SAVE_RECIPES == 128, "the save keeps 128 learned recipes (v56)");
_Static_assert(offsetof(SaveData, visitedMore) == 59500, "v55 (visited zones 257-512) must append to v54");
_Static_assert(offsetof(SaveData, questsMore2) == 56428, "v54 (quests 513-768) must append to v53");
_Static_assert(offsetof(SaveData, skillsSpec) == 56316, "v53 (class skills 11-24) must append to v52");
_Static_assert(offsetof(SaveData, bagSrc) == 56244 && INV_EXPANSIONS == 18, "v52 (bag sources) must append to v51");
_Static_assert(offsetof(SaveData, bagsSewn) == 56236, "v51 (bags sewn) must append to v50");
_Static_assert(offsetof(SaveData, bagMore) == 52872, "v50 (bag slots 49-96) must append to v49");
_Static_assert(offsetof(SaveData, shopStockMore) == 49800, "v49 (shop stock 129-320) must append to v48");
_Static_assert(sizeof(SaveData) % 4 == 0 && sizeof(SaveData) / 4 <= 0xFFFF, "the header's size is a u16 of 4-byte words (v65)");
_Static_assert(offsetof(SaveData, skillsMore) == 49780, "v48 (skills 9-10, ultimate cooldown) must append to v47");
_Static_assert(offsetof(SaveData, croftMore) == 49684 && sizeof(CroftMoreSave) == 96, "v47 (the Croft, more) must append to v46");
_Static_assert(offsetof(SaveData, croft) == 47436 && sizeof(CroftSave) == 36, "v45 (the Croft) must append to v44");
_Static_assert(offsetof(SaveData, mobPath) == 49680, "v46 (Mob evolution path) must append to v45");
_Static_assert(offsetof(SaveData, eventGame) == 47212 && sizeof(EventGameSave) == 32, "v43 (event minigames) must append to v42 (mail codes)");
_Static_assert(offsetof(SaveData, dungeonsMore) == 47244, "v44 (dungeons 9-24) must append to v43");
_Static_assert(offsetof(SaveData, bar) == 46500, "v41 must append to v40");
_Static_assert(offsetof(SaveData, mcode) == 46648 && sizeof(MailCodeSave) == 564, "v42 (mail codes) must append to v41");
_Static_assert(HOTBAR_PRESETS == 3 && HOTKEY_COUNT == 6, "hot-bar outgrew the save (v41)");
_Static_assert(offsetof(SaveData, questFlagsMore) == 46244, "v40 must append to v39");
_Static_assert(offsetof(SaveData, storage) == 44032, "v39 must append to v38 (older saves load as a zero-extended prefix)");
_Static_assert(MOB_SPECIES_COUNT <= SAVE_MAX_MOBS + SAVE_MAX_MOBS_EXT + SAVE_MAX_MOBS_MORE, "raise SAVE_MAX_MOBS_MORE (and SAVE_VERSION)");
_Static_assert(SAVE_SLOTS <= POST_SLOTS + POST_SLOTS_X, "raise POST_SLOTS_X (and SAVE_VERSION)");
_Static_assert(SLOT_COUNT <= SAVE_MAX_SLOTS, "raise SAVE_MAX_SLOTS (and SAVE_VERSION)");
_Static_assert(ITYPE_COUNT == SAVE_TABS && INV_CAP <= 2 * SAVE_TAB_CAP, "bag layout outgrew the save");
// a bag slot's row: 0-47 in the v1 block, 48-95 in v50's
#define BAG_ROW(s, t, i)   ((i) < SAVE_TAB_CAP ? &(s)->bag[t][i] : &(s)->bagMore[t][(i) - SAVE_TAB_CAP])
#define BAG_ENH(s, i)      ((i) < SAVE_TAB_CAP ? &(s)->bagEnh[i] : &(s)->bagEnhMore[(i) - SAVE_TAB_CAP])
#define BAG_CRAFT(s, i)    ((i) < SAVE_TAB_CAP ? &(s)->bagCraft[i] : &(s)->bagCraftMore[(i) - SAVE_TAB_CAP])
#define BAG_TIER(s, i)     ((i) < SAVE_TAB_CAP ? &(s)->bagTier[i] : &(s)->bagTierMore[(i) - SAVE_TAB_CAP])   // v78
#define BAG_RF(s, i)       ((i) < SAVE_TAB_CAP ? &(s)->bagRf[i] : &(s)->bagRfMore[(i) - SAVE_TAB_CAP])       // v79
// (subclasses round 2) the save rows hold a class's first 24 skills (its own ones come first, at most 10);
// the subclasses' skills past them save with the web (talent.c Talent_Capture: by node hash, the level as its rank)
_Static_assert(SAVE_MAX_SKILLS + SAVE_MORE_SKILLS + SAVE_SPEC_SKILLS >= 24, "raise the save limits");
#define SKILL_ROW(s, i) ((i) < SAVE_MAX_SKILLS ? &(s)->skills[i] : (i) < SAVE_MAX_SKILLS + SAVE_MORE_SKILLS ? \
    &(s)->skillsMore[(i) - SAVE_MAX_SKILLS] : &(s)->skillsSpec[(i) - SAVE_MAX_SKILLS - SAVE_MORE_SKILLS])   // species: the v34 assert above

static char sPath[256];
#ifndef ROM_NAME
#define ROM_NAME "oak_story"                 // (the Makefile passes NAME)
#endif
static char sBase[256];             // slot 0's path; slot k adds _<k+1> before .sav
static int sSlot;
static char sTmpPath[260];
static char sVaultPath[256];        // the account vault: <rom>.vault beside slot 0's save
static bool sStorage;
static SaveStatus sLast = SAVE_NO_STORAGE;
static u32 sFrames, sPlaySeconds, sLastWriteFrame, sOfflineSeconds, sMapIndex;
static s32 sSoonFrames = -1;
static u16 sLastLevel;
static bool sLoadAttempted;         // never autosave before a load attempt
static bool sVaultOn;               // this hero is joined to the account vault: its share may be written
static char sLoadDetail[48] = "not loaded";

// ------------------------------------------------------------------ helpers

// What the save can hold vs what the content defines: the build stops here, instead of a save that quietly
// forgets the overflow (flags past 64 would reset, feats past 64 become claimable again, ...).
_Static_assert(QUEST_FLAG_COUNT <= QUEST_FLAG_SAVE && QUEST_FLAG_MAX <= QUEST_FLAG_SAVE, "the save holds every story flag");
_Static_assert(QUEST_FLAG_SAVE == 256, "questFlags (64) + questFlagsMore (64) + questFlagsMore2 (128)");
_Static_assert(REP_TOWN_COUNT <= REP_SAVE_MAX, "save holds 32 town reputations");
_Static_assert(LEVEL_COUNT <= 0xFFFF, "level ids are u16 (portals, links, story goals, death BFS)");

// CRC-32 (0xEDB88320). (perf: the profiler had 17 ms of every save here, a nibble at a time)
// a byte at a time from a 256-entry table built once: the same values, half the work. Crc32Run continues a running
// CRC (start 0xFFFFFFFF, finish with ~) so a save written in pieces can checksum each piece as it goes.
static u32 sCrcT[256];
static u32 Crc32Run(u32 c, const void *data, u32 len)
{
    if (!sCrcT[1])
        for (u32 i = 0; i < 256; i++) {
            u32 r = i;
            for (int k = 0; k < 8; k++)
                r = (r >> 1) ^ (0xEDB88320 & -(r & 1));
            sCrcT[i] = r;
        }
    const u8 *p = data;
    while (len--)
        c = (c >> 8) ^ sCrcT[(c ^ *p++) & 0xFF];
    return c;
}

static u32 Crc32(const void *data, u32 len) { return ~Crc32Run(0xFFFFFFFF, data, len); }

static u32 CrcAfterHeader(const void *s, u32 size)
{
    u32 off = offsetof(SaveData, savedAt);
    return Crc32((const u8 *)s + off, size - off);
}

// The header's size in bytes: a u16 of bytes up to v64, of 4-byte words from v65 (room past 64 KB)
static u32 HdrBytes(const SaveData *s) { return s->version >= SAVE_SIZE_WORDS_FROM ? (u32)s->size * 4 : s->size; }

static u32 ItemHash(u16 it) { return it < ITEM_COUNT ? gItemHash[it] : 0; }

static int IndexOf(const u32 *table, int n, u32 h);

// hot-bar slots <-> the save: a skill hash (SAVE_HOTKEY_BASIC, 0 empty), an item hash (SAVE_HOT_AUTO, 0 none)
static u32 KeySave(const ClassData *c, u8 h)
{
    return h == HOTKEY_BASIC ? SAVE_HOTKEY_BASIC : h < c->skillCount ? gSkillHash[c->skills[h]] : 0;
}

static u8 KeyLoad(const ClassData *c, u32 h)
{
    if (h == SAVE_HOTKEY_BASIC)
        return HOTKEY_BASIC;
    for (int j = 0; j < c->skillCount && h > SAVE_HOTKEY_BASIC; j++)
        if (gSkillHash[c->skills[j]] == h)
            return (u8)j;
    return HOTKEY_EMPTY;
}

static u32 HotSave(u16 it) { return it == ITEM_NONE ? 0 : it == ITEM_AUTO ? SAVE_HOT_AUTO : gItemHash[it]; }

static u16 HotLoad(u32 h)
{
    int it = h && h != SAVE_HOT_AUTO ? IndexOf(gItemHash, ITEM_COUNT, h) : -1;
    return h == SAVE_HOT_AUTO ? ITEM_AUTO : it >= 0 ? (u16)it : ITEM_NONE;
}

static int IndexOf(const u32 *table, int n, u32 h)
{
    if (!h)
        return -1;
    for (int i = 0; i < n; i++)
        if (table[i] == h)
            return i;
    return -1;                      // content removed since the save: dropped
}

// A saved map: its level, or the room it became when it moved into a district
static int LevelOf(u32 h)
{
    int l = IndexOf(gLevelHash, LEVEL_COUNT, h);
    for (int i = 0; l < 0 && h && i < LEVEL_ALIAS_COUNT; i++)
        if (gLevelAliasHash[i] == h)
            l = gLevelAliasIdx[i];
    return l;
}

// ------------------------------------------------------------------ v1 (migration only)

// (mounts and pets for every hero) v8: every mount any hero owns, and the pets with their training:
// one animal per pet, whichever hero raised it last. Each hero keeps which pet is out and which mount it rides.
typedef struct {
    u32 mounts[MOUNT_ACCOUNT_MAX];
    CompanionSave comp;
    PetCareSave care;
} AccountShare;

typedef struct {
    u32 magic;
    u16 version, size;
    u32 crc, savedAt, playSeconds;
    u8 classId, mapId;
    u16 level;
    u32 exp, meso, kills;
    u16 baseStat[4];
    u8 equip[6];                    // v1 slot order: body pants shoes coat cap weapon (u8 item index)
    u8 autoHunt, _pad[3];
} SaveDataV1;

// (a function, not an inline compare: with ITEM_COUNT > 255 "u8 < ITEM_COUNT" is always true and -Wtype-limits says so)
static bool ItemIndexOk(unsigned i) { return i < ITEM_COUNT; }

static void MigrateV1(const SaveDataV1 *o, SaveData *n)
{
    static const u8 v1Slot[6] = { SLOT_BODY, SLOT_PANTS, SLOT_SHOES, SLOT_COAT, SLOT_CAP, SLOT_WEAPON };
    memset(n, 0, sizeof *n);
    n->savedAt = o->savedAt;
    n->playSeconds = o->playSeconds;
    n->classHash = o->classId < CLASS_COUNT ? gClassHash[o->classId] : 0;
    n->mapHash = gLevelHash[LEVEL_START];
    n->level = o->level;
    n->autoHunt = o->autoHunt;
    n->exp = o->exp; n->meso = o->meso; n->kills = o->kills;
    memcpy(n->baseStat, o->baseStat, sizeof n->baseStat);
    for (int i = 1; i < 6; i++)     // v1 item indexes were the first entries of items.json
        n->equip[v1Slot[i]] = ItemIndexOk(o->equip[i]) ? gItemHash[o->equip[i]] : 0;
    // v1 had no bag: give the starter bag
    for (int i = 0; i < STARTER_BAG_COUNT; i++) {
        u8 tab = gItems[gStarterBag[i].item].type;
        n->bag[tab][i] = (SaveStack){ gItemHash[gStarterBag[i].item], gStarterBag[i].count, 0 };
    }
}

// (heap headroom) a checked save read into *s becomes the current layout in place: v1 is copied out
// (it's a few dozen bytes) and migrated back over it; v2+ are prefixes of the current one, so the rest is zeroed.
// One SaveData of scratch, not two: 69 KB of BSS back to the heap.
static void ToCurrent(SaveData *s)
{
    if (s->version == 1) {
        SaveDataV1 o;
        memcpy(&o, s, sizeof o);
        MigrateV1(&o, s);
        return;
    }
    u32 h = HdrBytes(s);
    if (h < sizeof *s)
        memset((u8 *)s + h, 0, sizeof *s - h);
}

// ------------------------------------------------------------------ init

void Save_Init(int argc, char **argv)
{
    sStorage = fatInitDefault();
    const char *rom = (argc > 0 && argv && argv[0]) ? argv[0] : NULL;
    if (rom && strrchr(rom, '.') && strchr(rom, ':')) {
        snprintf(sPath, sizeof sPath, "%s", rom);   // <rom dir>/<rom name>.sav
        char *dot = strrchr(sPath, '.');
        // (the updater) a new .nds downloads as <name>_new.nds beside the old one (update.c): it plays
        // the same save, so the hero carries over whichever of the two is launched
        if (dot - sPath >= 4 && !strncmp(dot - 4, "_new", 4))
            dot -= 4;
        snprintf(dot, sizeof sPath - (dot - sPath), ".sav");
    } else {                                        // no ROM path from the loader: this build's own name, never
        snprintf(sPath, sizeof sPath, "%s", "fat:/" ROM_NAME ".sav");   // another ROM's save (a test
    }                                               // build, its path missing, loaded the player's oak_story.sav)
    snprintf(sTmpPath, sizeof sTmpPath, "%s.tmp", sPath);
    snprintf(sBase, sizeof sBase, "%s", sPath);
    snprintf(sVaultPath, sizeof sVaultPath, "%s", sPath);
    char *vdot = strrchr(sVaultPath, '.');
    if (!vdot)
        vdot = sVaultPath + strlen(sVaultPath);
    snprintf(vdot, sizeof sVaultPath - (size_t)(vdot - sVaultPath), ".vault");
    sLast = sStorage ? SAVE_NONE : SAVE_NO_STORAGE;
    if (sStorage)
        TestMode_Load(sPath);                       // melonDS test runs: <rom>.test (testmode.h)
}

static void SlotPath(int slot, char *out, size_t n)
{
    snprintf(out, n, "%s", sBase);
    if (slot <= 0)
        return;
    char *dot = strrchr(out, '.');
    if (!dot)
        dot = out + strlen(out);
    snprintf(dot, n - (size_t)(dot - out), "_%d.sav", slot + 1);
}

static void BgFinish(void);

void Save_SetSlot(int slot)
{
    BgFinish();                     // (an autosave in pieces goes to the slot it began on)
    sVaultOn = false;               // not the account's until VaultAttach has merged the next hero
    sSlot = slot < 0 ? 0 : slot >= SAVE_SLOTS ? SAVE_SLOTS - 1 : slot;
    SlotPath(sSlot, sPath, sizeof sPath);
    snprintf(sTmpPath, sizeof sTmpPath, "%s.tmp", sPath);
    sLast = sStorage ? SAVE_NONE : SAVE_NO_STORAGE;
}

int Save_Slot(void) { return sSlot; }

static void VaultAttach(void);

void Save_BeginNew(void)            // a hero made at character select: autosave from now on
{
    sLoadAttempted = true;
    sLastLevel = gPlayer.level;
    sPlaySeconds = 0;
    memset(gCollect, 0, sizeof gCollect);
    Collect_Forget();
    Loadout_Reset();
    sLast = SAVE_NONE;
    VaultAttach();                  // the account's vault, not an empty one
    Wardrobe_Ready();
}

static PlayerLook LookFrom(const SaveData *s)
{
    PlayerLook l = gLookRef;
    for (int i = 0; i < LOOK_SKIN_COUNT; i++) if (s->lookSkin == gLookSkins[i].hash) l.skin = (u8)i;
    for (int i = 0; i < LOOK_HAIR_COUNT; i++) if (s->lookHair == gLookHairs[i].hash) l.hair = (u8)i;
    for (int i = 0; i < LOOK_HAIR_COLOR_COUNT; i++) if (s->lookHairColor == gLookHairColors[i].hash) l.hairColor = (u8)i;
    for (int i = 0; i < LOOK_FACE_COUNT; i++) if (s->lookFace == gLookFaces[i].hash) l.face = (u8)i;
    for (int i = 0; i < LOOK_EYE_COLOR_COUNT; i++) if (s->lookEyeColor == gLookEyeColors[i].hash) l.eyeColor = (u8)i;
    if (s->lookHair)
        l.gender = s->lookGender;
    return l;
}

// ------------------------------------------------------------------ capture / apply

// quest row i in the save: 64 in the v11 block + the extensions (v26, v36, v54, v73). Capture and Apply went
// through a 12 KB copy of them all.
static QuestSave *QuestRow(void *save, int i)
{
    SaveData *s = save;
    return i < 64 ? &s->quests[i] : i < 256 ? &s->questsExt[i - 64] : i < 512 ? &s->questsMore[i - 256]
         : i < 768 ? &s->questsMore2[i - 512] : &s->questsMore3[i - 768];
}
// Capture's and Apply's (never at once): the maps seen, the story flags
static u32 sVis[WORLD_SAVE_MAPS], sFlags[QUEST_FLAG_SAVE];

static bool sVaultAhead;             // the vault has something the hero's last save still has in the bag
static bool sVaultAfter;             // the hero has something the vault file still has: the vault goes out after the hero's save
static bool sVaultDue;               // a vault write that didn't come through: no hero is saved before it has
static s16 sHeroIn, sHeroAge;        // frames to the hero's save after a store; since the first one
#define HERO_PAUSE 20                // frames without another store before the hero is saved ...
#define HERO_LATEST 60               // ... and the latest after the first one
static u8 sHeld;                     // hero saves held back for it so far
#define HOLD_MAX 3
static bool VaultWrite(void);
// Must this save wait? The vault gets another try first (else what went into it would be in neither file); after HOLD_MAX
// tries the hero is saved all the same: something in both files is better than an evening lost.
static bool HeroWaits(void)
{
    if (!sVaultDue || VaultWrite())
        return false;
    if (sHeld >= HOLD_MAX)
        return false;
    sHeld++;
    Log("save: held for the vault (%d of %d)", sHeld, HOLD_MAX);
    return true;
}

// test mode cut=<n>: the power goes at step n of a move between the bag and the vault (nothing is written after it)
static bool sCut, sCutArm;
static bool Cut(int at)
{
    if (sCutArm && !sCut && gTest.cut == at) {
        sCut = true;
        Log("test: cut at step %d", at);
    }
    return sCut;
}
static void CaptureState(SaveData *s)
{
    sVaultAhead = false;
    sHeroAge = 0;
    const Player *p = &gPlayer;
    memset(s, 0, sizeof *s);
    s->magic = SAVE_MAGIC;
    s->version = SAVE_VERSION;
    s->size = sizeof *s / 4;                        // v65: 4-byte words
    s->savedAt = (u32)time(NULL);
    s->playSeconds = sPlaySeconds;
    s->classHash = gClassHash[p->classId];
    s->mapHash = gLevelHash[gLevel.info - gLevels];
    s->level = p->level;
    s->autoHunt = gAutoHunt.enabled;
    s->exp = p->exp; s->meso = p->meso; s->kills = p->kills;
    memcpy(s->baseStat, p->baseStat, sizeof s->baseStat);
    for (int i = 0; i < SLOT_COUNT; i++) {
        s->equip[i] = ItemHash(p->equip[i]);
        s->cosmetic[i] = ItemHash(p->cosmetic[i]);
    }
    s->bagsSewn[0] = gBagsSewn[0];                                      // v51
    s->bagsSewn[1] = gBagsSewn[1];
    memcpy(s->bagSrc, gBagSrc, sizeof s->bagSrc);                       // v52
    for (int t = 0; t < ITYPE_COUNT; t++) {
        s->bagCap[t] = gInv.capacity[t];                                // v50
        for (int i = 0; i < INV_CAP; i++)
            if (gInv.slot[t][i].item != ITEM_EMPTY)
                *BAG_ROW(s, t, i) = (SaveStack){ ItemHash(gInv.slot[t][i].item), gInv.slot[t][i].count, 0 };
    }
    s->lifeCap = gInv.capacity[INV_LIFE];
    for (int i = 0, k = 0; i < INV_LIFE_CAP; i++)                       // v58: the reagent bag
        if (gInv.slot[INV_LIFE][i].item != ITEM_EMPTY)
            s->bagLife[k++] = (SaveStack){ ItemHash(gInv.slot[INV_LIFE][i].item), gInv.slot[INV_LIFE][i].count, 0 };
    const ClassData *c = &gClasses[p->classId];
    for (int i = 0; i < c->skillCount && i < SAVE_MAX_SKILLS + SAVE_MORE_SKILLS + SAVE_SPEC_SKILLS; i++) {
        SkillSave *e = SKILL_ROW(s, i);             // (a subclass's skills past row 24: the web's save, talent.c)
        e->skill = gSkillHash[c->skills[i]];        // (v48: skills 9-10 in skillsMore)
        e->level = p->skillLv[i];
        e->autoOff = p->autoOff >> i & 1;
    }
    s->ultimateCd = Skill_UltimateCdSeconds();      // v48
    Hotbar_Store();                                 // the bar in use -> its preset
    for (int k = 0; k < 4; k++) {                   // (the pre-v41 fields: the bar in use's first four slots)
        s->hotItem[k] = HotSave(p->hotItem[k]);
        s->hotkey[k] = KeySave(c, p->hotkey[k]);
    }
    for (int n = 0; n < HOTBAR_PRESETS; n++)        // v41
        for (int k = 0; k < HOTKEY_COUNT; k++) {
            s->bar[n][k] = KeySave(c, p->barKey[n][k]);
            s->barItem[n][k] = HotSave(p->barItem[n][k]);
        }
    s->hotbar = p->hotbar;
    s->stance = p->stance;
    s->mobPath = p->mobPath;                        // v46
    s->eventGame = gEventGame;                      // v43: event minigames
    s->fest = gFest;                                // v68: festivals
    for (int m = 0; m < MOB_SPECIES_COUNT; m++) {
        typeof(s->bestiary[0]) e = { gMobHash[m], p->mobKills[m] };
        if (m >= SAVE_MAX_MOBS + SAVE_MAX_MOBS_EXT) {          // v34: species 256..
            typeof(s->bestiaryMore[0]) *x = &s->bestiaryMore[m - SAVE_MAX_MOBS - SAVE_MAX_MOBS_EXT];
            x->mob = gMobHash[m];
            x->kills = p->mobKills[m];
            x->drops = p->mobDropsFound[m];
            x->seen = (u8)(((p->mobSeen[m >> 3] >> (m & 7)) & 1) | (((p->mobKnown[m >> 3] >> (m & 7)) & 1) << 1));
            continue;
        }
        if (m < SAVE_MAX_MOBS)
            s->bestiary[m] = e;
        else
            s->bestiaryExt[m - SAVE_MAX_MOBS] = (typeof(s->bestiaryExt[0])){ e.mob, e.kills };
        s->bestiaryLoot[m].mob = gMobHash[m];
        s->bestiaryLoot[m].drops = p->mobDropsFound[m];
        s->bestiaryLoot[m].seen = (u8)(((p->mobSeen[m >> 3] >> (m & 7)) & 1) |   // bit 1: heard of
                                       (((p->mobKnown[m >> 3] >> (m & 7)) & 1) << 1));
    }
    u32 *vis = sVis;
    memset(sVis, 0, sizeof sVis);
    s->hotItem[4] = HotSave(p->hotItem[HOTITEM_L]);            // L
    Farm_Capture(s->farm);
    {
        u32 *fl = sFlags;
        Quest_Capture(QuestRow, s, &s->daily, fl);
        memcpy(s->questFlags, fl, sizeof s->questFlags);
        memcpy(s->questFlagsMore, fl + 64, sizeof s->questFlagsMore);   // v40
        memcpy(s->questFlagsMore2, fl + 128, sizeof s->questFlagsMore2); // v74
        Quest_CaptureOrder(s->questOrder);                         // v92
    }
    s->afflictions = gAfflictions;                          // v75
    s->pity = gPity;                                        // v77
    Talent_RespecGet(&s->respecUses, &s->respecWeek);
    s->songsKnown = (u8)gSongsKnown;
    s->songsKnownHi = (u8)(gSongsKnown >> 8);
    s->songsKnownX = (u8)(gSongsKnown >> 16);
    Dungeon_LivesGet(&s->endlessUsed, &s->endlessWeek);          // v80
    Companion_Capture(&s->comp);                                // v81
    PetCare_Capture(&s->care);                                  // v82
    Life_ToolCapture(&s->lifeTool);                             // v83
    Life_CaptureMade(s->recipesMade);                           // v84
    Heat_Capture(s->heatRank, s->heatBest);                     // v85
    s->grist = p->grist;
    s->gadgetTier = Skill_GadgetTier();
    memcpy(s->guideSeen, gGuideSeen, sizeof gGuideSeen);
    s->lookSkin = gLookSkins[p->look.skin].hash;                // v29
    s->lookHair = gLookHairs[p->look.hair].hash;
    s->lookHairColor = gLookHairColors[p->look.hairColor].hash;
    s->lookFace = gLookFaces[p->look.face].hash;
    s->lookEyeColor = gLookEyeColors[p->look.eyeColor].hash;
    s->lookGender = p->look.gender;
    memcpy(s->name, p->name, sizeof s->name);                   // v30
    memcpy(s->mgSeen, gMgSeen, sizeof s->mgSeen);               // v31
    s->mgSeenX[0] = (u8)gMgSeen[2];                             // how-tos 64..79, in spare bytes
    s->mgSeenX[1] = (u8)(gMgSeen[2] >> 8);
    s->options = (u8)((gAutoUse & AUTOUSE_NO_HP ? SAVEOPT_AUTO_NO_HP : 0) |          // v32
                      (gAutoUse & AUTOUSE_NO_MP ? SAVEOPT_AUTO_NO_MP : 0) |
                      (gAutoUse & AUTOUSE_NO_CURE ? SAVEOPT_AUTO_NO_CURE : 0) |
                      (gManualAp ? SAVEOPT_MANUAL_AP : 0) |
                      (gVoiceMode & 3) << SAVEOPT_VOICE_SHIFT |
                      (gUiTrStyle == UI_TRANSITION ? 0 : gUiTrStyle == UI_TR_FADE ? 1 : gUiTrStyle == UI_TR_WIPE ? 2 : 3)
                          << SAVEOPT_TURN_SHIFT);
    s->sound = Sound_SaveByte();                                // (v32 spare byte)
    s->options2 = (u8)((gTextSpeed & 3) << SAVEOPT2_TEXT_SHIFT | (gShakeMode & 3) << SAVEOPT2_SHAKE_SHIFT);
    s->offlineKills = p->offlineKills;
    Shop_Capture(s->shopStock, s->shopStockMore, s->shopStockMore2);   // (v49: lines 129+, v63: 321+)
    memcpy(s->gristRank, gGristRank, sizeof s->gristRank);
    for (int m = 0, k = 0; m < MOB_SPECIES_COUNT && k < 64; m++)
        if (p->shinyKills[m])
            s->shinyKills[k++] = (typeof(s->shinyKills[0])){ gMobHash[m], p->shinyKills[m], 0 };
    memcpy(s->dropPity, gDropPity, sizeof gDropPity);
    for (int i = 0; i < INV_CAP; i++)
        if (gInv.slot[ITYPE_EQUIP][i].item != ITEM_EMPTY)
        {
            Enh_ToSave(&gInv.enh[i], BAG_ENH(s, i), BAG_CRAFT(s, i));
            *BAG_TIER(s, i) = gInv.enh[i].tier;
            *BAG_RF(s, i) = gInv.enh[i].rf;
            if (gInv.enh[i].fav)
                s->favBag[i >> 5] |= 1u << (i & 31);                                  // v91
        }
    for (int i = 0; i < SLOT_COUNT; i++)
        if (p->equip[i] != ITEM_NONE) {
            Enh_ToSave(&p->equipEnh[i], &s->equipEnh[i], &s->equipCraft[i]);
            s->equipTier[i] = p->equipEnh[i].tier;
            s->equipRf[i] = p->equipEnh[i].rf;
            if (p->equipEnh[i].fav)
                s->favEquip |= 1u << i;                                               // v91
        }
    if (gAutoHunt.rate && gAutoHunt.rateLevel >= 0 && gAutoHunt.rateLevel < LEVEL_COUNT) {
        s->huntRate = gAutoHunt.rate;
        s->huntMap = gLevelHash[gAutoHunt.rateLevel];
    }
    Market_Capture(&s->market, s->marketExt, s->marketEnh, s->marketCraft, s->marketTier);
    {
        static u32 cnt[FEAT_COUNTERS];
        static AchSave ach[ACH_SAVE_SLOTS];
        Ach_Capture(cnt, ach, &s->title);
        memcpy(s->featCount, cnt, sizeof s->featCount);                          // v19
        memcpy(s->ach, ach, sizeof s->ach);
        memcpy(s->featMore, cnt + FEAT_COUNTERS_V19, sizeof s->featMore);         // v67
        memcpy(s->achMore, ach + ACH_SAVE_V19, sizeof s->achMore);
    }
    Pet_Capture(s->petTamed, &s->petActive);
    s->notes = gNotes;
    {                                                               // v21 rows + the v43 rows
        static DungeonSave dg[DUNGEON_SAVE_ALL];
        Dungeon_Capture(dg);
        memcpy(s->dungeons, dg, sizeof s->dungeons);
        memcpy(s->dungeonsMore, dg + DUNGEON_SAVE_MAX, sizeof s->dungeonsMore);
        Dungeon_CaptureMore(&s->dgNormal, &s->dgHard, s->dgHardBest);   // v62
    }
    Vault_Capture(&s->vault);                                       // v62
    Titles_Capture(s->titleEarned, &s->titleShown);                 // v63
    s->journalDay = Catchup_Day();                                  // v63
    memcpy(s->loadout, gLoadout, sizeof s->loadout);               // v64
    memcpy(s->loadoutWeb, gLoadoutWeb, sizeof s->loadoutWeb);      // v66
    Favor_Capture(s->gods);                                         // v38
    // v45 storage rows: empty (the account vault, <rom>.vault: VaultWrite); v39's are the reagent bag
    s->croft = gCroft;                                              // v45
    s->croftMore = gCroftMore;                                      // v47
    Talent_Capture(s->web);                                         // v37
    s->masteryExp = gPlayer.masteryExp;                             // v69 (in v35's old talent bytes)
    s->mastery = gPlayer.mastery;
    Rep_Capture(s->rep);
    Mount_Capture(s->mountOwned, &s->mountActive);
    Mount_CaptureMore(s->mountMore);                            // v70
    Borrow_Save(s->borrowed);                                   // v71
    s->festLife = gFestLife;                                    // v72
    Mail_Capture(&s->mail);
    Post_Capture(&s->post, &s->postX);                          // v33 (v86: slots 5-12's rings)
    s->hc = gHardcore;                                          // v86
    MailCode_Capture(&s->mcode);                                // v42 (mail codes)
    Errand_Capture(&s->errand);
    World_Capture(vis, &s->storyStep);
    s->roadFlag = Road_Save();                                  // (a v4 spare byte)
    memcpy(s->visited, vis, sizeof s->visited);
    memcpy(s->visitedExt, vis + 64, sizeof s->visitedExt);
    memcpy(s->visitedMore, vis + 256, sizeof s->visitedMore);   // v55
    Life_CaptureKnown(s->recipesKnown);                         // v56
    s->lootFilter = gLootFilter;                                // v57
    s->lootFilter.count = 0;
    SellMark_Capture(s->sellMark);
    memcpy(s->collect, gCollect, sizeof s->collect);            // v59
    memcpy(s->collectMore, gCollect + COLLECT_SAVE_LO, sizeof s->collectMore);   // v87
    Pb_Capture(&s->pb);                                         // v88
    for (int i = 0; i < SCROLL_SACK_KINDS && gScrollSack[i].item != ITEM_EMPTY; i++)   // v89
        s->sack[i] = (SaveStack){ ItemHash(gScrollSack[i].item), gScrollSack[i].count, 0 };
    Nest_Capture(s->nest);                                      // v90
    s->debuffSeen = gDebuffSeen;
    memcpy(s->afflictFrom, gAfflictFrom, sizeof s->afflictFrom);
    Quest_RepeatCapture(&s->repeatDay, &s->repeatWeek, &s->zoneDone);   // v60
    { u32 e = Quest_EndPending(); memcpy(s->endPending, &e, 4); }      // in v35's spare bytes
    Recall_Capture(&s->recallDay, &s->recallMask, s->recallBest);   // v93, v94
    Mg_SaveOut(s->mgBest, &s->craftStreak);                     // v94
    WeaponSkill_Capture(s->weaponSkill);                        // v95
    WorldBoss_Capture(&s->wbDay, s->wbKilled);                  // v61
    {
        static u32 mob[16], ready[16];
        Life_Capture(s->lifeLevel, s->lifeExp, mob, ready, s->trapCatches);
        for (int i = 0; i < 16; i++) {
            s->trapCd[i].mob = mob[i];
            s->trapCd[i].readyAt = ready[i];
        }
    }
}

// the state, then its checksum (the piece-wise autosave checksums as it writes instead: BgStep)
static void Capture(SaveData *s)
{
    CaptureState(s);
    s->crc = CrcAfterHeader(s, sizeof *s);
}

// What a re-added item's tab had no room for at load: mailed once the mailbox is read (never lost)
static ItemStack sOver[16];
static u8 sOverN;
static void ReAdd(u16 item, u16 count)
{
    u16 left = Inv_Add(item, count);
    if (left && sOverN < sizeof sOver / sizeof sOver[0])
        sOver[sOverN++] = (ItemStack){ item, left };
}

static void Apply(const SaveData *s)
{
    Player *p = &gPlayer;
    int cls = IndexOf(gClassHash, CLASS_COUNT, s->classHash);
    p->classId = cls >= 0 ? cls : CLASS_BEGINNER;   // removed classes (old Warrior etc.) -> Beginner
    Skill_ResetForClass();
    const ClassData *c = &gClasses[p->classId];
    for (int i = 0; i < SAVE_MAX_SKILLS + SAVE_MORE_SKILLS + SAVE_SPEC_SKILLS; i++) {
        const SkillSave *e = SKILL_ROW(s, i);
        for (int j = 0; j < c->skillCount; j++)
            if (e->skill && e->skill == gSkillHash[c->skills[j]]) {
                p->autoOff |= (u64)(e->autoOff & 1) << j;
                p->skillLv[j] = e->level < gSkills[c->skills[j]].maxLevel ? e->level : gSkills[c->skills[j]].maxLevel;
            }
    }
    Skill_SetUltimateCdSeconds(s->ultimateCd);      // v48 (older saves: 0, ready)
    Borrow_Load(s->borrowed);                       // v71 (older saves: none borrowed)
    bool anyKey = false;
    for (int k = 0; k < HOTKEY_COUNT; k++)
        p->hotkey[k] = HOTKEY_EMPTY;
    for (int k = 0; k < 4; k++) {                   // pre-v41: A Y X R (R -> R+A, slot 3); v41 reads the presets below
        u32 h = s->hotkey[k];
        anyKey |= h != 0;
        p->hotkey[k] = KeyLoad(c, h);
    }
    if (!anyKey)
        p->hotkey[0] = HOTKEY_BASIC;              // pre-v3 save
    for (int i = 0; i < SAVE_MAX_MOBS + SAVE_MAX_MOBS_EXT; i++) {
        u32 mob = i < SAVE_MAX_MOBS ? s->bestiary[i].mob : s->bestiaryExt[i - SAVE_MAX_MOBS].mob;
        u32 kills = i < SAVE_MAX_MOBS ? s->bestiary[i].kills : s->bestiaryExt[i - SAVE_MAX_MOBS].kills;
        int m = mob ? IndexOf(gMobHash, MOB_SPECIES_COUNT, mob) : -1;
        if (m >= 0)
            p->mobKills[m] = kills;
        const typeof(s->bestiaryLoot[0]) *L = &s->bestiaryLoot[i];
        int lm = L->mob ? IndexOf(gMobHash, MOB_SPECIES_COUNT, L->mob) : -1;
        if (lm >= 0) {
            p->mobDropsFound[lm] = L->drops;
            if (L->seen & 1)
                p->mobSeen[lm >> 3] |= BIT(lm & 7);
            if (L->seen & 2)
                p->mobKnown[lm >> 3] |= BIT(lm & 7);
        }
    }
    for (int i = 0; i < SAVE_MAX_MOBS_MORE; i++) {                // v34 (zero in older saves)
        const typeof(s->bestiaryMore[0]) *x = &s->bestiaryMore[i];
        int m = x->mob ? IndexOf(gMobHash, MOB_SPECIES_COUNT, x->mob) : -1;
        if (m < 0)
            continue;
        p->mobKills[m] = x->kills;
        p->mobDropsFound[m] = x->drops;
        if (x->seen & 1)
            p->mobSeen[m >> 3] |= BIT(m & 7);
        if (x->seen & 2)
            p->mobKnown[m >> 3] |= BIT(m & 7);
    }
    p->level = s->level ? s->level : 1;
    p->mastery = s->version >= 69 ? s->mastery : 0;                 // v69 (older: the bytes were v35's talents)
    p->masteryExp = s->version >= 69 ? s->masteryExp : 0;
    Skill_RefundIfOverspent();                      // (SP 3 -> 2 a level) more spent than earned: refund
    p->exp = s->exp; p->meso = s->meso; p->kills = s->kills;
    memcpy(p->baseStat, s->baseStat, sizeof p->baseStat);

    for (int i = 0; i < SLOT_COUNT; i++) {        // take everything off, then re-wear
        if (p->equip[i] != ITEM_NONE) Player_TakeOff(i, false);
        if (p->cosmetic[i] != ITEM_NONE) Player_TakeOff(i, true);
    }
    Player_RecalcStats();
    // Worn gear goes back exactly as saved: into its own slot, with its upgrades, and with no requirement
    // check (requirements read total stats, which aren't complete until every piece, set, title and pet is
    // back: a check here used to drop gear that needed a ring's or a scroll's bonus to wear).
    for (int i = 0; i < SLOT_COUNT; i++) {
        int it = IndexOf(gItemHash, ITEM_COUNT, s->equip[i]);
        if (it >= 0 && gItems[it].type == ITYPE_EQUIP) {
            ItemEnh e;
            Enh_FromSave(&e, &s->equipEnh[i], &s->equipCraft[i], s->equipTier[i]);   // (v78 tiers; older: 0)
            e.rf = s->equipRf[i];                                                    // (v79; older: 0)
            e.fav = s->version >= 91 && ((s->favEquip >> i) & 1);                    // (v91; older: none)
            Player_RestoreWorn((u8)i, (u16)it, &e, false);
        }
        it = IndexOf(gItemHash, ITEM_COUNT, s->cosmetic[i]);
        if (it >= 0 && (gItems[it].type == ITYPE_CASH || gItems[it].type == ITYPE_EQUIP))   // (gear: a look, wardrobe.h)
            Player_RestoreWorn((u8)i, (u16)it, NULL, true);
    }
    Player_RecalcStats();
    Inv_Clear();
    for (int t = 0; t < ITYPE_COUNT; t++) {                             // v50: each tab's size (0 = INV_BASE)
        u8 cap = s->bagCap[t];
        gInv.capacity[t] = cap >= INV_BASE && cap <= INV_CAP ? cap : INV_BASE;
    }
    gInv.capacity[INV_LIFE] = INV_LIFE_CAP;         // all of it while the rows go in; its own size after (Inv_LifeFit)
    gBagsSewn[0] = s->bagsSewn[0];                                      // v51 (older saves: none)
    gBagsSewn[1] = s->bagsSewn[1];
    memcpy(gBagSrc, s->bagSrc, sizeof gBagSrc);                         // v52 (older saves: plain)
    for (int t = 0; t < ITYPE_COUNT; t++)
        for (int i = 0; i < INV_CAP; i++) {
            const SaveStack *r = BAG_ROW(s, t, i);
            int it = IndexOf(gItemHash, ITEM_COUNT, r->item);
            if (it >= 0 && Inv_TabOf((u16)it) == t)
                gInv.slot[t][i] = (ItemStack){ (u16)it, r->count };
        }
    // items whose tab changed since the save (e.g. ores Mini -> Etc, food Etc -> Use): re-add them. v58: life items
    // Etc -> the reagent bag (its own rows first, so an item in both meets in one stack).
    sOverN = 0;
    for (int i = 0; i < SAVE_LIFE_ROWS && s->version >= 58; i++) {
        int it = IndexOf(gItemHash, ITEM_COUNT, s->bagLife[i].item);
        if (it >= 0 && s->bagLife[i].count)
            ReAdd((u16)it, s->bagLife[i].count);
    }
    for (int t = 0; t < ITYPE_COUNT; t++)
        for (int i = 0; i < INV_CAP; i++) {
            const SaveStack *r = BAG_ROW(s, t, i);
            int it = IndexOf(gItemHash, ITEM_COUNT, r->item);
            if (it >= 0 && Inv_TabOf((u16)it) != t)
                ReAdd((u16)it, r->count);
        }
    if (s->version < 58) {                          // life items just left Etc: close up the holes, once
        ItemStack *e = gInv.slot[ITYPE_ETC];
        int w = 0;
        for (int i = 0; i < INV_CAP; i++)
            if (e[i].item != ITEM_EMPTY) {
                ItemStack st = e[i];
                e[i] = (ItemStack){ ITEM_EMPTY, 0 };
                e[w++] = st;
            }
    }
    Inv_SortLife();
    Inv_LifeFit(s->lifeCap);
    p->hp = Player_MaxHp();
    p->mp = Player_MaxMp();
    sPlaySeconds = s->playSeconds;
    if (s->autoHunt && !gAutoHunt.enabled)
        AutoHunt_Toggle();
    int map = LevelOf(s->mapHash);
    sMapIndex = map >= 0 ? map : LEVEL_START;
    u32 *vis = sVis;
    memset(sVis, 0, sizeof sVis);
    memcpy(vis, s->visited, sizeof s->visited);
    memcpy(vis + 64, s->visitedExt, sizeof s->visitedExt);
    memcpy(vis + 256, s->visitedMore, sizeof s->visitedMore);   // v55 (older saves: zero)
    for (int k = 0; k <= HOTITEM_L; k++)
        p->hotItem[k] = ITEM_NONE;
    for (int k = 0; k < 4; k++)                     // pre-v41: A Y X R (R's skill / item -> R+A)
        p->hotItem[k] = HotLoad(s->hotItem[k]);
    p->hotItem[HOTITEM_L] = HotLoad(s->hotItem[4]);
    if (s->version < 19 && !s->hotItem[4])          // before v19, an unbound L was the Auto potion
        p->hotItem[HOTITEM_L] = ITEM_AUTO;
    {                                               // v41 hot-bar presets
        bool any = false;
        for (int n = 0; n < HOTBAR_PRESETS; n++)
            for (int k = 0; k < HOTKEY_COUNT; k++)
                any |= s->bar[n][k] != 0;
        for (int n = 0; n < HOTBAR_PRESETS; n++)
            for (int k = 0; k < HOTKEY_COUNT; k++) {
                // no presets saved: bar 1
                // is the old bar, 2 and 3 start empty (the basic attack only) for more skills
                p->barKey[n][k] = any ? KeyLoad(c, s->bar[n][k]) : !n ? p->hotkey[k] : !k ? HOTKEY_BASIC : HOTKEY_EMPTY;
                p->barItem[n][k] = any ? HotLoad(s->barItem[n][k]) : p->hotItem[k];
            }
        p->hotbar = any && s->hotbar < HOTBAR_PRESETS ? s->hotbar : 0;
        p->stance = s->stance <= c->skillCount ? s->stance : 0;   // a spare byte: 0 in older saves
        p->mobPath = s->mobPath <= EVOLVE_PATHS ? s->mobPath : 0;   // v46: 0 (no path yet) in older saves
        Evolve_Sync();
        memcpy(p->hotkey, p->barKey[p->hotbar], sizeof p->hotkey);
        memcpy(p->hotItem, p->barItem[p->hotbar], sizeof p->barItem[0]);
    }
    Farm_Apply(s->farm);
    {
        u32 *fl = sFlags;
        memcpy(fl, s->questFlags, sizeof s->questFlags);
        memcpy(fl + 64, s->questFlagsMore, sizeof s->questFlagsMore);   // v40 (older saves: zero)
        memcpy(fl + 128, s->questFlagsMore2, sizeof s->questFlagsMore2); // v74 (older saves: zero)
        Quest_Apply(QuestRow, (void *)s, &s->daily, fl);        // (rows an older save lacks: zero)
        Quest_ApplyOrder(s->questOrder);                        // v92 (older saves: zero = quest order)
        gAfflictions = s->version >= 75 ? (u16)(s->afflictions & AFF_ALL) : 0;   // v75 (older saves: none)
        Debuff_Load(s->version >= 90 ? s->debuffSeen : 0, s->version >= 90 ? s->afflictFrom : NULL);   // v90
        gPity = s->pity;                                        // v77 (older saves: zero = none)
        Talent_RespecSet(s->respecUses, s->respecWeek);
        Dungeon_LivesSet(s->version >= 80 ? s->endlessUsed : 0, s->version >= 80 ? s->endlessWeek : 0);   // v80
        if (s->version >= 81)                                   // v81 (older saves: no pets)
            Companion_Apply(&s->comp);
        else
            Companion_Reset();
        if (s->version >= 82)                                   // v82 (older saves: no pet cared for yet)
            PetCare_Apply(&s->care);
        else
            PetCare_Reset();
        if (s->version < 59)                                    // 1.0.23: longer goals (quest.h)
            Quest_FinishOld();
    }
    p->grist = s->grist;
    gEventGame = s->eventGame;                           // v43 (older saves: zero = no best, no side)
    gFest = s->fest;                                     // v68 (older saves: zero = no festival)
    gFestLife = s->festLife;                             // v72 (older saves: zero)
    Skill_SetGadgetTier(s->gadgetTier);                  // v27 (older saves: 0)
    memcpy(gGuideSeen, s->guideSeen, sizeof gGuideSeen);  // v28 (older saves: no tips seen yet)
    {                                                      // v29 (older saves / unknown keys: reference look)
        PlayerLook l = LookFrom(s);
        Player_SetLook(&l);
    }
    memcpy(p->name, s->name, sizeof p->name);             // v30 (older saves: no name)
    p->name[sizeof p->name - 1] = 0;
    memcpy(gMgSeen, s->mgSeen, sizeof s->mgSeen);         // v31 (older saves: no minigame how-to seen yet)
    gMgSeen[2] = s->mgSeenX[0] | (u32)s->mgSeenX[1] << 8; // 64..79 (spare bytes: 0 before)
    gAutoUse = (u8)((s->options & SAVEOPT_AUTO_NO_HP ? AUTOUSE_NO_HP : 0) |      // v32 (older saves: 0 = defaults)
                    (s->options & SAVEOPT_AUTO_NO_MP ? AUTOUSE_NO_MP : 0) |
                    (s->options & SAVEOPT_AUTO_NO_CURE ? AUTOUSE_NO_CURE : 0));   // (older saves: on)
    gManualAp = (s->options & SAVEOPT_MANUAL_AP) != 0;    // (older saves: auto)
    gVoiceMode = (u8)((s->options >> SAVEOPT_VOICE_SHIFT) & 3);   // (older saves: Full)
    if (gVoiceMode > VOICES_OFF)
        gVoiceMode = VOICES_FULL;
    {
        static const u8 kTurn[4] = { UI_TRANSITION, UI_TR_FADE, UI_TR_WIPE, UI_TR_OFF };
        gUiTrStyle = kTurn[(s->options >> SAVEOPT_TURN_SHIFT) & 3];
    }
    Sound_LoadByte(s->sound);                             // (older saves: 0 = the default levels)
    gTextSpeed = (u8)((s->options2 >> SAVEOPT2_TEXT_SHIFT) & 3);   // (older saves: Normal)
    gShakeMode = (u8)((s->options2 >> SAVEOPT2_SHAKE_SHIFT) & 3);  // (older saves: Full)
    if (gShakeMode > SHAKE_OFF)
        gShakeMode = SHAKE_FULL;
    p->offlineKills = s->offlineKills;
    Shop_Apply(s->shopStock, s->shopStockMore, s->shopStockMore2);
    memcpy(gGristRank, s->gristRank, sizeof gGristRank);
    memset(p->shinyKills, 0, sizeof p->shinyKills);
    for (int k = 0; k < 64; k++) {
        int m = s->shinyKills[k].mob ? IndexOf(gMobHash, MOB_SPECIES_COUNT, s->shinyKills[k].mob) : -1;
        if (m >= 0)
            p->shinyKills[m] = s->shinyKills[k].n;
    }
    memcpy(gDropPity, s->dropPity, sizeof gDropPity);
    // scroll upgrades of bag items (placed by index; worn gear got its own when it was restored above)
    for (int i = 0; i < INV_CAP; i++)
        if (gInv.slot[ITYPE_EQUIP][i].item != ITEM_EMPTY)
        {
            Enh_FromSave(&gInv.enh[i], BAG_ENH(s, i), BAG_CRAFT(s, i), *BAG_TIER(s, i));
            gInv.enh[i].rf = *BAG_RF(s, i);                                          // (v79; older: 0)
            gInv.enh[i].fav = s->version >= 91 && ((s->favBag[i >> 5] >> (i & 31)) & 1);   // (v91; older: none)
        }
    {
        static u32 cnt[FEAT_COUNTERS];
        static AchSave ach[ACH_SAVE_SLOTS];
        memcpy(cnt, s->featCount, sizeof s->featCount);
        memcpy(ach, s->ach, sizeof s->ach);
        memcpy(cnt + FEAT_COUNTERS_V19, s->featMore, sizeof s->featMore);         // v67 (older: zero)
        memcpy(ach + ACH_SAVE_V19, s->achMore, sizeof s->achMore);
        Ach_Apply(cnt, ach, s->title);
    }
    // v63 (older saves: none earned; the feat title worn is the one shown)
    Titles_Apply(s->titleEarned, s->version < 63 ? s->title : s->titleShown);
    Catchup_SetDay(s->journalDay);
    memcpy(gLoadout, s->loadout, sizeof gLoadout);                 // v64 (older saves: zero = none)
    memcpy(gLoadoutWeb, s->loadoutWeb, sizeof gLoadoutWeb);        // v66 (older saves: zero = gear only)
    Pet_Apply(s->petTamed, s->petActive);
    gNotes = s->notes;
    {                                                              // v43 rows: zero in older saves
        static DungeonSave dg[DUNGEON_SAVE_ALL];
        memcpy(dg, s->dungeons, sizeof s->dungeons);
        memcpy(dg + DUNGEON_SAVE_MAX, s->dungeonsMore, sizeof s->dungeonsMore);
        Dungeon_Apply(dg);
        Dungeon_ApplyMore(dg, s->dgNormal, s->dgHard, s->dgHardBest);   // v62 (older saves: zero)
    }
    Vault_Apply(&s->vault);                                        // v62 (older saves: zero)
    Favor_Apply(s->gods);                                          // v38 (older saves: no favor yet)
    gCroft = s->croft;                                             // v45 (older saves: zero = no deed)
    gCroftMore = s->croftMore;                                     // v47 (older saves: zero)
    if (gCroftMore.lure >= CROFT_LURES)
        gCroftMore.lure = 0;
    for (int k = 0; k < 4; k++)
        if (gCroft.tier[k] > Croft_MaxTier((u8)k))
            gCroft.tier[k] = (u8)Croft_MaxTier((u8)k);              // (content lost a tier since)
    // v39 (older saves: an empty vault, base size). These rows are now a pre-account-vault hero's own:
    // VaultAttach (after Apply) moves them into the account vault, and the hero's next save writes them empty.
    // v58 and up: those bytes are the reagent bag (read above), and the storageMore rows are always empty.
    Storage_Reset();
    if (s->storageCap >= STORAGE_BASE && s->storageCap <= STORAGE_BANK_MAX)
        gStorage.cap = s->storageCap;
    for (int i = 0; i < STORAGE_MAX && s->version < 58; i++) {
        bool bank = i < STORAGE_BANK_MAX;
        int j = bank ? i : i - STORAGE_BANK_MAX;
        const SaveStack *st = bank ? &s->storage[j] : &s->storageMore[j];
        int it = IndexOf(gItemHash, ITEM_COUNT, st->item);
        if (it < 0 || !st->count)
            continue;                                              // (content removed since: dropped, as in the bag)
        gStorage.slot[i] = (ItemStack){ (u16)it, st->count };
        if (gItems[it].type == ITYPE_EQUIP)
            Enh_FromSave(&gStorage.enh[i], bank ? &s->storageEnh[j] : &s->storageEnhMore[j],
                         bank ? &s->storageCraft[j] : &s->storageCraftMore[j], 0);   // (before tiers)
    }
    Talent_AutoLoad(s->web);
    Talent_Apply(s->web);                                          // v37 (older saves: nothing taken; points back)
    {
        RepSave rep[REP_SAVE_MAX];                                 // v76: standing is signed (a u32 that had
        memcpy(rep, s->rep, sizeof rep);                           // saturated must not read as negative)
        for (int i = 0; i < REP_SAVE_MAX && s->version < 76; i++)
            if (rep[i].pts > 0x7FFFFFFFu)
                rep[i].pts = 0x7FFFFFFFu;
        Rep_Apply(rep);
    }
    Mount_Apply(s->mountOwned, s->mountActive);
    Mount_ApplyMore(s->mountMore, s->mountActive);                 // v70 (older saves: zeros)
    if (s->version >= 95)                                 // v95, once class, level, skills and subclass are in
        WeaponSkill_Apply(s->weaponSkill);
    else
        WeaponSkill_FillOld();
    Mail_Apply(&s->mail);
    for (int i = 0; i < sOverN; i++)                     // (a tab that shrank or an item whose tab changed)
        Mail_Overflow(sOver[i].item, sOver[i].count, MSRC_VAULT);
    sOverN = 0;
    Post_Apply(&s->post, &s->postX);                      // v33 (older saves: no post; the hero id comes at load)
    gHardcore = s->hc;                                    // v86 (older saves: zero = not Hardcore)
    MailCode_Apply(&s->mcode);                            // v42 (older saves: zero = no codes made / redeemed)
    Errand_Apply(&s->errand);
    Player_RecalcStats();
    {
        int lv = s->huntRate ? LevelOf(s->huntMap) : -1;
        gAutoHunt.rate = lv >= 0 ? s->huntRate : 0;
        gAutoHunt.rateLevel = lv;
    }
    Market_Apply(&s->market, s->marketExt, s->marketEnh, s->marketCraft, s->marketTier);
    World_Apply(vis, s->storyStep);
    {
        static u32 mob[16], ready[16];
        for (int i = 0; i < 16; i++) {
            mob[i] = s->trapCd[i].mob;
            ready[i] = s->trapCd[i].readyAt;
        }
        Life_Apply(s->lifeLevel, s->lifeExp, mob, ready, s->trapCatches);
        gSongsKnown = (u32)s->songsKnown | (u32)s->songsKnownHi << 8 | (u32)s->songsKnownX << 16 | 1;   // (after Life_Apply: its reset)
        Life_ApplyKnown(s->recipesKnown);                       // v56 (older saves: zero = none learned)
        Life_ApplyMade(s->recipesMade);                         // v84 (older saves: zero = none made)
        Heat_Apply(s->heatRank, s->heatBest);                   // v85 (older saves: zero = no heat)
        if (s->version >= 83)                                   // v83, after Life_Apply (its reset clears the tools)
            Life_ToolApply(&s->lifeTool);
        gLootFilter = s->lootFilter;                            // v57 (older saves: zero = all kept, no marks)
        gLootFilter.count = 0;
        if (s->version < 58 && (gLootFilter.typeOff & BIT(ITYPE_ETC)))   // v58: an unticked Etc also meant these
            gLootFilter.typeOff |= BIT(INV_LIFE);
        SellMark_Apply(s->sellMark);
        memcpy(gCollect, s->collect, sizeof s->collect);        // v59 (older saves: zero; Collect_Sync fills it in)
        if (s->version >= 87)                                   // v87: numbers 3072-4095
            memcpy(gCollect + COLLECT_SAVE_LO, s->collectMore, sizeof s->collectMore);
        else
            memset(gCollect + COLLECT_SAVE_LO, 0, sizeof s->collectMore);
        if (s->version >= 88)                                   // v88: pet battles (older saves: none)
            Pb_Apply(&s->pb);
        else
            Pb_Reset();
        ScrollSack_Reset();                                     // v89: the satchels' scrolls (older saves: none)
        if (s->version >= 89)
            for (int i = 0; i < SCROLL_SACK_KINDS; i++) {
                int it = IndexOf(gItemHash, ITEM_COUNT, s->sack[i].item);
                if (it >= 0 && s->sack[i].count)
                    ScrollSack_Load((u16)it, s->sack[i].count);
            }
        Nest_Apply(s->version >= 90 ? s->nest : NULL);          // v90: the Pet House's eggs (older saves: none)
        Quest_RepeatApply(s->repeatDay, s->repeatWeek, s->zoneDone);   // v60 (older saves: zero)
        { u32 e = 0; if (s->version >= 37) memcpy(&e, s->endPending, 4); Quest_SetEndPending(e); }
        Road_Load(s->roadFlag);                                 // (after the quests: older saves stand at their last flag)
        Recall_Apply(s->recallDay, s->recallMask, s->recallBest);   // v93, v94 (older saves: zero = none)
        Mg_LoadIn(s->mgBest, s->craftStreak);                   // v94 (older saves: zero = none)
        WorldBoss_Apply(s->wbDay, s->wbKilled);                 // v61 (older saves: zero = none killed)
    }      // pre-v4 saves: nothing yet (the current zone is added on arrival)
    u32 now = (u32)time(NULL);
    sOfflineSeconds = (s->savedAt && now > s->savedAt) ? now - s->savedAt : 0;
    sLastLevel = p->level;
    Favor_Settle();
    Player_ApplyClassLook();
}

// ------------------------------------------------------------------ load / write

static const char *ReadFile(const char *path, SaveData *buf, size_t *n);

// A write that was cut off between its renames leaves no save, only the finished "<save>.tmp" and / or the
// previous "<save>.old": put the newest whole one back before anything reads (or overwrites) the slot.
static void RecoverInterrupted(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) {
        fclose(f);
        return;
    }
    static const char *const kExt[] = { ".tmp", ".old" };
    char alt[264];
    size_t n;
    SaveData *buf = malloc(sizeof *buf);             // scratch for the check (rare path: not worth BSS)
    if (!buf)
        return;
    for (int k = 0; k < 2; k++) {
        snprintf(alt, sizeof alt, "%s%s", path, kExt[k]);
        if (!ReadFile(alt, buf, &n) && rename(alt, path) == 0) {
            Log("save: read from its %s", kExt[k]);
            break;
        }
    }
    free(buf);
}

// One SaveData scratch buffer for Save_Load, Save_PeekPost and Save_Write (each had its own static
// ones, 220 KB of BSS: one, not a pair, the read migrates in place). They never run inside one another: Apply / Capture only copy state,
// no save file is read or written from them. The busy flag catches it if that ever changes.
static SaveData sScratch[1];
static bool sScratchBusy;

static SaveData *ScratchTake(void)
{
    BgFinish();                     // an autosave being written in pieces holds the scratch: finish it first
    sassert(!sScratchBusy, "save scratch in use");
    sScratchBusy = true;
    return sScratch;
}

static SaveStatus LoadWith(SaveData *s);

static void VaultAttach(void);

SaveStatus Save_Load(void)
{
    SaveData *sc = ScratchTake();
    SaveStatus r = LoadWith(&sc[0]);
    sScratchBusy = false;
    if (r == SAVE_OK)
        VaultAttach();              // the account vault (it may write this hero's save: after the scratch)
    if (r == SAVE_OK)
        Collect_Sync(), Wardrobe_Ready();       // the Collection log: what the hero already has
    return r;
}

static SaveStatus LoadWith(SaveData *buf)
{
    SaveData *s = buf;              // (migrated in place: ToCurrent)
    if (!sStorage)
        return sLast = SAVE_NO_STORAGE;
    sLoadAttempted = true;
    sLastLevel = gPlayer.level;     // a fresh character must not trigger a 'level-up' save
    RecoverInterrupted(sPath);
    FILE *f = fopen(sPath, "rb");
    if (!f) {
        snprintf(sLoadDetail, sizeof sLoadDetail, "no file (new game)");
        return sLast = SAVE_NONE;
    }
    memset(buf, 0, sizeof *buf);
    size_t n = fread(buf, 1, sizeof *buf, f);
    fclose(f);
    const char *why = NULL;
    bool newer = n >= 12 && buf->magic == SAVE_MAGIC && buf->version > SAVE_VERSION;
    if (n < 12 || buf->magic != SAVE_MAGIC)          why = "bad header";
    else if (newer)                                  why = "newer version";   // (before the size check: a newer save is longer)
    else if (HdrBytes(buf) < offsetof(SaveData, savedAt) + 4 || HdrBytes(buf) > sizeof *buf || n < HdrBytes(buf)) why = "bad size";
    else if (CrcAfterHeader(buf, HdrBytes(buf)) != buf->crc) why = "checksum mismatch";
    if (why) {
        // Keep the file before anything overwrites it: a damaged one as .bak; a newer ROM's save as .v<N>
        // (bug hunt: test ROMs in sdroot), so it never replaces the one .bak (rename it back to play it on that ROM).
        char bak[264];
        if (newer)
            snprintf(bak, sizeof bak, "%s.v%u", sPath, buf->version);
        else
            snprintf(bak, sizeof bak, "%s.bak", sPath);
        remove(bak);
        rename(sPath, bak);
        snprintf(sLoadDetail, sizeof sLoadDetail, "%s (n=%u v%u) -> .bak", why, (unsigned)n, buf->version);
        return sLast = SAVE_CORRUPT;
    }
    u16 ver = buf->version;
    ToCurrent(buf);                                  // (v1 migrates; later ones: new fields stay zero)
    snprintf(sLoadDetail, sizeof sLoadDetail, "loaded v%u%s", ver, ver < SAVE_VERSION ? " (migrated)" : "");
    Apply(s);
    sLastWriteFrame = sFrames;
    return sLast = SAVE_OK;
}

// Read + check one save file into *buf (migrated to the current layout). NULL detail = fine.
static const char *ReadFile(const char *path, SaveData *buf, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return "no file";
    memset(buf, 0, sizeof *buf);
    *n = fread(buf, 1, sizeof *buf, f);
    fclose(f);
    if (*n < 12 || buf->magic != SAVE_MAGIC)          return "bad header";
    if (buf->version > SAVE_VERSION)                  return "newer version";
    if (HdrBytes(buf) < offsetof(SaveData, savedAt) + 4 || HdrBytes(buf) > sizeof *buf || *n < HdrBytes(buf)) return "bad size";
    if (CrcAfterHeader(buf, HdrBytes(buf)) != buf->crc) return "checksum mismatch";
    ToCurrent(buf);
    return NULL;
}

// the new-game state before the first character select, zero-run packed (most of a fresh save is zeros):
// runs of [u16 zeros][u16 n][n bytes]. Back to the camp puts it back first, so no hero's state reaches the next one.
static u8 *sPristine;
static u32 sPristineLen;

void Save_KeepPristine(void)
{
    if (sPristine)
        return;
    SaveData *sc = ScratchTake();
    CaptureState(sc);
    const u8 *src = (const u8 *)sc;
    u32 n = sizeof *sc, worst = n + n / 4 + 8;
    u8 *out = malloc(worst);
    u32 o = 0;
    for (u32 i = 0; out && i < n;) {
        u32 z = 0;
        while (i < n && !src[i] && z < 0xFFFF)
            i++, z++;
        u32 lit = 0;
        while (i + lit < n && lit < 0xFFFF && (src[i + lit] || (i + lit + 1 < n && src[i + lit + 1])))
            lit++;
        if (o + 4 + lit > worst) {
            free(out);
            out = NULL;
            break;
        }
        out[o++] = (u8)z, out[o++] = (u8)(z >> 8), out[o++] = (u8)lit, out[o++] = (u8)(lit >> 8);
        memcpy(out + o, src + i, lit);
        o += lit, i += lit;
    }
    sScratchBusy = false;
    sPristine = out ? realloc(out, o) : NULL;
    if (out && !sPristine)
        sPristine = out;
    sPristineLen = sPristine ? o : 0;
    Log("save: new-game state kept, %lu B", (unsigned long)sPristineLen);
}

void Save_ApplyPristine(void)
{
    sVaultOn = false;               // the new-game state isn't a hero: nothing of it goes to the vault
    if (!sPristine)
        return;
    SaveData *sc = ScratchTake();
    u8 *dst = (u8 *)sc;
    u32 n = sizeof *sc, d = 0;
    memset(sc, 0, sizeof *sc);
    for (u32 i = 0; i + 4 <= sPristineLen && d < n;) {
        u32 z = sPristine[i] | sPristine[i + 1] << 8, lit = sPristine[i + 2] | sPristine[i + 3] << 8;
        i += 4;
        d += z;
        if (d + lit > n || i + lit > sPristineLen)
            break;
        memcpy(dst + d, sPristine + i, lit);
        d += lit, i += lit;
    }
    Apply(sc);
    sScratchBusy = false;
    sPlaySeconds = 0;
}

bool Save_Peek(int slot, SavePeek *out) { return Save_PeekPost(slot, out, NULL, NULL); }

static bool PeekWith(int slot, SavePeek *out, PostBox *post, PostGotX *postX, SaveData *s);

bool Save_PeekPost(int slot, SavePeek *out, PostBox *post, PostGotX *postX)
{
    SaveData *sc = ScratchTake();
    bool r = PeekWith(slot, out, post, postX, &sc[0]);
    sScratchBusy = false;
    return r;
}

static bool PeekWith(int slot, SavePeek *out, PostBox *post, PostGotX *postX, SaveData *s)
{
    memset(out, 0, sizeof *out);
    if (post)
        memset(post, 0, sizeof *post);
    if (postX)
        memset(postX, 0, sizeof *postX);
    if (!sStorage)
        return false;
    char path[256];
    SlotPath(slot, path, sizeof path);
    size_t n;
    RecoverInterrupted(path);
    if (ReadFile(path, s, &n))
        return false;
    if (post)
        *post = s->post;                             // zero for saves before v33
    if (postX)
        *postX = s->postX;                           // zero for saves before v86
    out->hc = s->hc;
    out->charId = s->post.charId;
    out->used = true;
    memcpy(out->name, s->name, sizeof out->name);
    out->name[sizeof out->name - 1] = 0;
    int cls = IndexOf(gClassHash, CLASS_COUNT, s->classHash);
    out->classId = cls >= 0 ? (u8)cls : CLASS_BEGINNER;
    out->level = s->level ? s->level : 1;
    int map = LevelOf(s->mapHash);
    out->map = map >= 0 ? (u16)map : LEVEL_START;
    out->playSeconds = s->playSeconds;
    for (int i = 0; i < SLOT_COUNT; i++) {
        int it = IndexOf(gItemHash, ITEM_COUNT, s->equip[i]);
        out->equip[i] = it >= 0 ? (u16)it : ITEM_NONE;
        it = IndexOf(gItemHash, ITEM_COUNT, s->cosmetic[i]);
        out->cosmetic[i] = it >= 0 ? (u16)it : ITEM_NONE;
    }
    out->look = LookFrom(s);
    // the hero select's stage and cards: subclass (Talent_SpecIdx's rule, on the saved web), story step,
    // the mount ridden and the pet along, the last save's time. Older saves: zero = none.
    out->spec = 0xFF;
    for (int k = 0; k < WEB_SAVE_MAX && s->web[k].hash && out->spec == 0xFF; k++)
        for (u16 n = 0; n < WEB_NODE_COUNT; n++)
            if (gWebNodes[n].hash == s->web[k].hash) {
                if (gWebNodes[n].kind != WEB_SKILL && gWebNodes[n].spec != 0xFF && gWebNodes[n].cls == out->classId)
                    out->spec = gWebNodes[n].spec;
                break;
            }
    out->storyStep = s->storyStep <= STORY_COUNT ? s->storyStep : STORY_COUNT;
    out->savedAt = s->savedAt;
    out->mount = out->pet = MOB_NONE;
    for (int m = 0; m < MOUNT_COUNT && s->mountActive; m++)
        if (gMounts[m].hash == s->mountActive)
            out->mount = gMounts[m].species;
    for (int t = 0; t < TRAP_COUNT && s->petActive && out->classId == CLASS_HUNTER; t++)
        if (gMobHash[gTraps[t].species] == s->petActive)
            out->pet = gTraps[t].species;
    if (out->pet == MOB_NONE && s->comp.active < COMPANION_COUNT)   // else the companion pet that's out
        out->pet = gCompanions[s->comp.active].mob;
    return true;
}

bool Save_DeleteSlot(int slot)
{
    BgFinish();
    char path[256], bak[264];
    SlotPath(slot, path, sizeof path);
    snprintf(bak, sizeof bak, "%s.bak", path);
    remove(bak);
    return rename(path, bak) == 0;
}

static SaveStatus WriteWith(SaveData *s);

// ------------------------------------------------------------------ autosave in pieces (perf)
// The profiler showed a 47 ms frame every 5 s while auto-hunting: kills and drops ask for a save "soon", and the
// whole 60 KB went to the SD card in one frame. An autosave now snapshots the game in one frame (Capture: memory
// only), then writes BG_CHUNK bytes a frame and swaps the names on the frames after, so no frame waits on the card.
// The same .tmp / .old dance as WriteWith: a whole save exists under some name at every instant. A save the player
// asks for (Save now, mail, the vault, a class change) is still written at once, finishing any piece-wise one first.
#define BG_CHUNK 4096
static FILE *sBgF;
static u32 sBgOff;
static u8 sBgStep;                  // 0 idle, 1 writing, 2 closing, 3..5 the names
// (the per-step timings: creating the file took 26 ms and finding the card space for it 36 ms, every
// autosave) the spare <save>.old, the save before, is written over in place when it's the right size: no new
// file, no space to find. Then the names turn: .old (new) -> .tmp, the save -> .old, .tmp -> the save. At every
// instant a whole save is under some name, and the newest under the name RecoverInterrupted tries first (.tmp,
// then .old). The spare stays for the next one. No spare (the first save, after a manual one): created as before.
static bool sBgInPlace;
static u32 sBgCrc;                  // the running CRC over what's been written after the header

static void BgOldPath(char *old, size_t n) { snprintf(old, n, "%s.old", sPath); }

static void BgStart(void)
{
    if (!sStorage || sScratchBusy || sBgStep || sCut)
        return;
    sLastWriteFrame = sFrames;
    sSoonFrames = -1;
    if (HeroWaits()) {                              // the vault first
        sLast = SAVE_IO_ERROR;
        sSoonFrames = 60;           // (again in 5 s: SOON_MIN_GAP)
        return;
    }
    sScratchBusy = true;
    CaptureState(&sScratch[0]);
    gFrameHeavy = true;             // (~8 ms: the bottom screen's refresh waits a frame, feel.h)
    char old[264];
    BgOldPath(old, sizeof old);
    sBgF = fopen(old, "r+b");                       // the spare, written over in place
    if (sBgF && (fseek(sBgF, 0, SEEK_END) != 0 || ftell(sBgF) != (long)sizeof sScratch[0] ||
                 fseek(sBgF, 0, SEEK_SET) != 0)) {
        fclose(sBgF);                               // (another size: an older save's) made fresh instead
        sBgF = NULL;
    }
    sBgInPlace = sBgF != NULL;
    if (!sBgF)
        sBgF = fopen(sTmpPath, "wb");
    if (!sBgF) {
        sScratchBusy = false;
        sLast = SAVE_IO_ERROR;
        return;
    }
    sBgOff = offsetof(SaveData, savedAt);          // the header (and its checksum) goes in last
    sBgCrc = 0xFFFFFFFF;
    if (fseek(sBgF, (long)sBgOff, SEEK_SET) != 0) {
        fclose(sBgF);
        sBgF = NULL;
        sScratchBusy = false;
        sLast = SAVE_IO_ERROR;
        return;
    }
    sBgStep = 1;
}

static void BgStep(void)
{
    char old[264];
    switch (sBgStep) {
    case 1: {
        u32 n = sizeof sScratch[0] - sBgOff;
        if (n > BG_CHUNK)
            n = BG_CHUNK;
        if (sBgOff > sizeof sScratch[0] / 2 && Cut(5)) {
            fclose(sBgF);
            sBgF = NULL;
            sBgStep = 0;
            sScratchBusy = false;
            return;
        }
        sBgCrc = Crc32Run(sBgCrc, (const u8 *)&sScratch[0] + sBgOff, n);
        if (fwrite((const u8 *)&sScratch[0] + sBgOff, 1, n, sBgF) != n) {
            fclose(sBgF);
            sBgF = NULL;
            remove(sTmpPath);
            sLast = SAVE_IO_ERROR;
            sBgStep = 0;
            sScratchBusy = false;
            return;
        }
        sBgOff += n;
        if (sBgOff >= sizeof sScratch[0]) {         // all of it: the header, with the checksum, at the front
            sScratch[0].crc = ~sBgCrc;
            u32 h = offsetof(SaveData, savedAt);
            if (fseek(sBgF, 0, SEEK_SET) != 0 || fwrite(&sScratch[0], 1, h, sBgF) != h) {
                fclose(sBgF);
                sBgF = NULL;
                if (!sBgInPlace)
                    remove(sTmpPath);
                sLast = SAVE_IO_ERROR;
                sBgStep = 0;
                sScratchBusy = false;
                return;
            }
            sBgStep = 2;
        }
        return;
    }
    case 2: {
        bool ok = fclose(sBgF) == 0;
        sBgF = NULL;
        sScratchBusy = false;       // (the snapshot is on the card now)
        if (!ok) {
            if (!sBgInPlace)
                remove(sTmpPath);   // (in place: the spare is suspect now, but the save itself is untouched)
            sLast = SAVE_IO_ERROR;
            sBgStep = 0;
            return;
        }
        sBgStep = 3;
        return;
    }
    case 3:                         // the new save under .tmp; nothing stale under .old
        BgOldPath(old, sizeof old);
        if (sBgInPlace) {
            remove(sTmpPath);       // (FAT rename won't overwrite)
            if (rename(old, sTmpPath) != 0) {
                sLast = SAVE_IO_ERROR;
                sBgStep = 0;
                return;
            }
        } else {
            remove(old);
        }
        sBgStep = Cut(6) ? 0 : 4;
        return;
    case 4:
        BgOldPath(old, sizeof old);
        rename(sPath, old);         // the save before becomes the spare (fails on the very first save: fine)
        sBgStep = Cut(7) ? 0 : 5;
        return;
    case 5: {
        BgOldPath(old, sizeof old);
        bool ok = rename(sTmpPath, sPath) == 0;
        if (!ok)
            rename(old, sPath);
        sLast = ok ? SAVE_OK : SAVE_IO_ERROR;
        sBgStep = 0;
        if (ok && sVaultAfter)
            VaultWrite();
        if (sVaultDue)
            sLast = SAVE_IO_ERROR;      // (the page's "Couldn't write the save" stays while the vault is open)
        return;
    }
    }
}

static void BgFinish(void)
{
    while (sBgStep)
        BgStep();
}

static SaveStatus HeroWrite(void)   // this hero's file alone
{
    SaveData *sc = ScratchTake();
    SaveStatus r = WriteWith(&sc[0]);
    sScratchBusy = false;
    return r;
}

SaveStatus Save_Write(void)
{
    if (Demo_Active())              // (demo.c)
        return sLast;
    if (!sStorage)
        return sLast = SAVE_NO_STORAGE;
    while (HeroWaits())             // the vault first; a save asked for here (leaving, a page) isn't put off
        ;
    SaveStatus r = HeroWrite();
    if (r == SAVE_OK && sVaultAfter)
        VaultWrite();
    Save_AccountTick(true);         // the account's mounts / pets, if they changed
    return sLast = sVaultDue ? SAVE_IO_ERROR : r;
}

static SaveStatus WriteWith(SaveData *s)
{
    sLastWriteFrame = sFrames;       // set first: a failed write waits for the next autosave, it isn't
    sSoonFrames = -1;                // retried every frame (that froze the game while the SD was unwritable)
    if (sCut || (gTest.vaultFail == 3 && sCutArm))
        return sLast = SAVE_IO_ERROR;
    Capture(s);
    FILE *f = fopen(sTmpPath, "wb");
    if (!f)
        return sLast = SAVE_IO_ERROR;
    if (sCutArm && gTest.cut == 5) {
        fwrite(s, 1, sizeof *s / 2, f);
        fclose(f);
        Cut(5);
        return sLast = SAVE_IO_ERROR;
    }
    bool ok = fwrite(s, 1, sizeof *s, f) == sizeof *s;
    ok = (fclose(f) == 0) && ok && !Cut(6);
    if (ok) {
        // FAT rename won't overwrite, so the old save steps aside as .old until the new one has its name:
        // at every instant a whole save exists under some name (RecoverInterrupted finds it on the next boot)
        char old[264];
        snprintf(old, sizeof old, "%s.old", sPath);
        remove(old);
        rename(sPath, old);          // fails on the very first save (nothing to move): fine
        if (Cut(7))
            return sLast = SAVE_IO_ERROR;
        ok = rename(sTmpPath, sPath) == 0;
        if (ok)
            remove(old);
        else
            rename(old, sPath);
    }
    return sLast = ok ? SAVE_OK : SAVE_IO_ERROR;
}

// ------------------------------------------------------------------ the account vault

#define VAULT_MAGIC   0x544C5641u   // "AVLT"
#define VAULT_VERSION 12            // v12: + Ember Dust and the gear powers known (gearpower.h); v11: + favourite gear rows (enhance.h ItemEnh.fav, a bit each); v10: + the Wardrobe's upgraded pieces, any number, after the fixed part; v9: + the Wardrobe's kept bits 3072-4095 (WardrobeMore); v8: + the account's mounts and pets (AccountShare); v7: + Legacy, the account's feats (legacy.h); v6: + each gear row's reforge count (enhance.h ItemEnh.rf); v5: + the gear's bonus line tiers (enhance.h); v4: + the towns at Exalted (catchup.h); v3: + the Wardrobe; v2: + the scroll case (older files: a prefix)
typedef struct {
    u32 magic;
    u16 version, size;
    u32 crc;                        // CRC-32 of everything after it
    u32 savedAt;
    u8 cap, croftBonus, _p[2];      // slots bought from the keepers; the most Croft slots any hero has had
    SaveStack row[STORAGE_MAX];
    ItemEnhSave enh[STORAGE_MAX];
    CraftSave craft[STORAGE_MAX];
    SaveStack scroll[SCROLL_KINDS];  // v2
    WardrobeSave wardrobe;           // v3 (wardrobe.h)
    u32 exalted[CATCHUP_VAULT_TOWNS];   // v4 (catchup.h): town hashes any hero has at Exalted, 0 = none
    u8 tier[STORAGE_MAX];            // v5: each gear row's bonus line tiers (enhance.h ItemEnh.tier; older: 0 = T1)
    u8 rf[STORAGE_MAX];              // v6: each gear row's reforge count (enhance.h ItemEnh.rf; older: 0)
    LegacySave legacy;               // v7: the account's feats (legacy.h; older: none)
    AccountShare share;              // v8: the account's mounts and pets (older: none)
    WardrobeMore wardrobeMore;       // v9: the Wardrobe's kept bits for numbers 3072-4095 (older: none)
    u16 wardLite, wardFull;          // v10: the rows after this struct: WardrobeLite, then WardrobeRow ...
    u32 wardCrc[2];                  // ... and the CRC-32 of each block
    u32 fav[STORAGE_MAX / 32];       // v11: favourite gear rows, a bit each (ItemEnh.fav; older: none)
    u32 dust, powers[4];             // v12: Ember Dust, gear powers known (storage.h; older: none)
} VaultFile;
_Static_assert(offsetof(VaultFile, scroll) == 4436 && offsetof(VaultFile, wardrobe) == 4436 + 8 * SCROLL_KINDS &&
               offsetof(VaultFile, exalted) == 5460 + 3072 && offsetof(VaultFile, tier) == 5460 + 3072 + 128 &&
               offsetof(VaultFile, rf) == 5460 + 3072 + 128 + STORAGE_MAX &&
               offsetof(VaultFile, legacy) == 5460 + 3072 + 128 + 2 * STORAGE_MAX && sizeof(LegacySave) == 108 &&
               offsetof(VaultFile, share) == 5460 + 3072 + 128 + 2 * STORAGE_MAX + 108 &&
               sizeof(AccountShare) == 4 * MOUNT_ACCOUNT_MAX + sizeof(CompanionSave) + sizeof(PetCareSave) &&
               offsetof(VaultFile, wardrobeMore) == 5460 + 3072 + 128 + 2 * STORAGE_MAX + 108 + sizeof(AccountShare) &&
               offsetof(VaultFile, fav) == 5460 + 3072 + 128 + 2 * STORAGE_MAX + 108 + sizeof(AccountShare) + 128 + 12 &&
               STORAGE_MAX % 32 == 0 &&
               offsetof(VaultFile, dust) == 5460 + 3072 + 128 + 2 * STORAGE_MAX + 108 + sizeof(AccountShare) + 128 + 12 + STORAGE_MAX / 8 &&
               sizeof(VaultFile) == offsetof(VaultFile, dust) + 20,
               "vault v12 must append to v11, v11 must append to v10, v10 to v9, v9 must append to v8, v7 to v6, v6 to v5, v5 to v4, v4 to v3, v3 to v2, v2 to v1");
// (memory) the vault file is put together and read in the save's own scratch (it was 10 KB of its own, for an
// instant's use). An autosave on its way to the card is finished first. The scratch busy with anything else: a block of its
// own, and if there is none either the write waits (Save_AccountTick tries again); nothing half done is written.
_Static_assert(((sizeof(VaultFile) + 3) & ~3u) + sizeof(Storage) <= sizeof(SaveData), "the vault's work fits the save scratch");
static VaultFile *VaultTake(void)
{
    BgFinish();
    if (sScratchBusy)
        return malloc(sizeof(VaultFile));
    sScratchBusy = true;
    return (VaultFile *)sScratch;
}
static void VaultGive(VaultFile *v)
{
    if (v == (VaultFile *)sScratch)
        sScratchBusy = false;
    else
        free(v);
}
static u32 sShareCrc;               // the share as last written

static void ShareCapture(AccountShare *a)
{
    Mount_AccountCapture(a->mounts);
    Companion_Capture(&a->comp);
    PetCare_Capture(&a->care);
}

static u32 PetProgress(const CompanionSave *c, const PetCareSave *p, int id)
{
    int tr = 0;
    for (u16 t = p->tricks[id] & 0x7FFF; t; t >>= 2)
        tr += t & 3;
    return (u32)c->level[id] << 16 | (u32)c->xp[id] << 8 | (u32)tr;
}

// The account's mounts and pets into this hero: mounts add up; a pet the vault knows comes as the vault has it unless
// this hero's copy is further along (level, XP, tricks: older saves, before v8 shared them). Its own pet out stays.
static void ShareMerge(const AccountShare *a)
{
    Mount_AccountMerge(a->mounts);
    CompanionSave c;
    PetCareSave p;
    Companion_Capture(&c);
    PetCare_Capture(&p);
    bool any = false;
    for (int id = 0; id < COMPANION_COUNT; id++) {
        u8 bit = (u8)(1u << (id & 7));
        if (!(a->comp.owned[id >> 3] & bit))
            continue;
        bool mine = c.owned[id >> 3] & bit;
        if (mine && PetProgress(&a->comp, &a->care, id) < PetProgress(&c, &p, id))
            continue;
        if (mine && a->comp.level[id] == c.level[id] && a->comp.xp[id] == c.xp[id] &&
            a->care.mood[id] == p.mood[id] && a->care.bond[id] == p.bond[id] && a->care.need[id] == p.need[id] &&
            a->care.tricks[id] == p.tricks[id])
            continue;
        c.owned[id >> 3] |= bit;
        c.level[id] = a->comp.level[id];
        c.xp[id] = a->comp.xp[id];
        p.mood[id] = a->care.mood[id];
        p.bond[id] = a->care.bond[id];
        p.need[id] = a->care.need[id];
        p.tricks[id] = a->care.tricks[id];
        any = true;
    }
    if (!any)
        return;
    if (a->care.careAt > p.careAt)
        p.careAt = a->care.careAt;
    Companion_Apply(&c);
    PetCare_Apply(&p);
}

typedef struct { const void *p; size_t n; } Part;
static bool WriteTmp(const char *path, const Part *part, int parts)     // <path>.tmp, whole or not at all
{
    char tmp[264];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return false;
    bool ok = true;
    for (int i = 0; i < parts; i++)
        ok = ok && (!part[i].n || (!(i == 0 && sCutArm && gTest.cut == 1 && fwrite(part[i].p, 1, part[i].n / 2, f) && Cut(1)) &&
                                   fwrite(part[i].p, 1, part[i].n, f) == part[i].n));
    ok = (fclose(f) == 0) && ok;
    if (!ok && !sCut)
        remove(tmp);
    return ok && !Cut(2);
}

static bool SwapIn(const char *path)    // <path>.tmp becomes the file
{
    char tmp[264], old[264];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    snprintf(old, sizeof old, "%s.old", path);
    remove(old);                    // (as WriteWith: a whole file under some name at every instant)
    rename(path, old);
    if (Cut(3))
        return false;
    if (gTest.vaultFail == 5 && sCutArm) {          // (test mode: stuck between the two names, once)
        gTest.vaultFail = 0;
        return false;
    }
    bool ok = rename(tmp, path) == 0;
    if (ok)
        remove(old);
    else
        rename(old, path);
    return ok;
}

static u32 VaultCrc(const VaultFile *v)
{
    u32 off = offsetof(VaultFile, savedAt);
    return Crc32((const u8 *)v + off, v->size - off);
}

// two steps: the whole new vault beside the old one (.tmp), then the names turn. A move out of the vault saves
// the hero in between, so a vault that can't be written is known before anything has changed on the card.
static bool sVaultShut;             // there is a vault file but it wouldn't open: never written over
static bool VaultPrepare(void)
{
    if (!sStorage || sVaultShut || sCut || ((gTest.vaultFail == 1 || gTest.vaultFail == 4) && sCutArm))
        return false;
    VaultFile *v = VaultTake();
    if (!v) {
        Log("vault: no room to write");
        return false;
    }
    memset(v, 0, sizeof *v);
    v->magic = VAULT_MAGIC;
    v->version = VAULT_VERSION;
    v->size = sizeof *v;
    v->savedAt = (u32)time(NULL);
    v->cap = (u8)Storage_BankCap();
    int cb = Croft_StorageBonus();
    gStorage.croftBonus = (u8)(cb > gStorage.croftBonus ? cb : gStorage.croftBonus);
    v->croftBonus = gStorage.croftBonus;
    v->dust = gStorage.dust;                        // v12
    memcpy(v->powers, gStorage.powers, sizeof v->powers);
    for (int i = 0; i < STORAGE_MAX; i++)
        if (gStorage.slot[i].item != ITEM_EMPTY) {
            v->row[i] = (SaveStack){ ItemHash(gStorage.slot[i].item), gStorage.slot[i].count, 0 };
            if (gItems[gStorage.slot[i].item].type == ITYPE_EQUIP)
            {
                Enh_ToSave(&gStorage.enh[i], &v->enh[i], &v->craft[i]);
                v->tier[i] = gStorage.enh[i].tier;  // v5
                v->rf[i] = gStorage.enh[i].rf;      // v6
                if (gStorage.enh[i].fav)
                    v->fav[i >> 5] |= 1u << (i & 31);   // v11
            }
        }
    for (int i = 0; i < SCROLL_KINDS && gScrollCase[i].item != ITEM_EMPTY; i++)
        v->scroll[i] = (SaveStack){ ItemHash(gScrollCase[i].item), gScrollCase[i].count, 0 };
    Wardrobe_Capture(&v->wardrobe, &v->wardrobeMore);
    Catchup_VaultCapture(v->exalted);               // v4
    Legacy_Capture(&v->legacy);                     // v7
    ShareCapture(&v->share);                        // v8
    sShareCrc = Crc32((const u8 *)&v->share, sizeof v->share);
    const void *lite = Wardrobe_Rows(true, &v->wardLite), *full = Wardrobe_Rows(false, &v->wardFull);   // v10
    Part part[3] = { { v, sizeof *v }, { lite, v->wardLite * sizeof(WardrobeLite) }, { full, v->wardFull * sizeof(WardrobeRow) } };
    for (int k = 0; k < 2; k++)
        v->wardCrc[k] = part[k + 1].n ? Crc32(part[k + 1].p, part[k + 1].n) : 0;
    v->crc = VaultCrc(v);
    bool ok = WriteTmp(sVaultPath, part, 3);
    VaultGive(v);
    return ok;
}

static bool VaultWrite(void)
{
    bool ok = VaultPrepare() && SwapIn(sVaultPath);
    if (ok)
        sVaultDue = sVaultAfter = false, sHeld = 0;
    else if (!sVaultDue) {
        sVaultDue = true;
        Log("vault: not written, tried again; the hero waits for it");
    }
    return ok;
}

// ---- a move between the bag and the vault (storage.c): both files change, or neither does
typedef struct {
    ItemStack bag[INV_SLOTS_ALL];
    ItemEnh enh[INV_CAP], worn[SLOT_COUNT];
    Storage st;
    ItemStack shelf[SCROLL_KINDS], sack[SCROLL_SACK_KINDS];
    u32 meso;
} MoveKeep;
static MoveKeep *sKeep;             // how things stood before it
static bool sMoveFailed;

static void KeepBag(ItemStack *b, bool back)
{
    for (int t = 0; t < INV_TABS; t++) {
        size_t n = (size_t)Inv_CapOf((u8)t);
        if (back)
            memcpy(gInv.slot[t], b, n * sizeof *b);
        else
            memcpy(b, gInv.slot[t], n * sizeof *b);
        b += n;
    }
}

bool Save_MoveBegin(void)
{
    sMoveFailed = false;
    if (!sStorage || !sLoadAttempted || sKeep)
        return true;                                // (nothing is saved here)
    bool room = (!sVaultDue && !sVaultAfter) || Save_Write() == SAVE_OK;    // an earlier write still open goes out first
    if (room && gTest.vaultFail != 2)
        sKeep = malloc(sizeof *sKeep);
    if (!sKeep) {
        Log("vault: a move refused (%s)", room ? "no room" : "an earlier write is open");
        sMoveFailed = true;
        return false;
    }
    KeepBag(sKeep->bag, false);
    memcpy(sKeep->enh, gInv.enh, sizeof sKeep->enh);
    memcpy(sKeep->worn, gPlayer.equipEnh, sizeof sKeep->worn);
    sKeep->st = gStorage;
    memcpy(sKeep->shelf, gScrollCase, sizeof sKeep->shelf);
    memcpy(sKeep->sack, gScrollSack, sizeof sKeep->sack);
    sKeep->meso = gPlayer.meso;
    return true;
}

bool Save_MoveEnd(bool moved, bool toVault)
{
    MoveKeep *k = sKeep;
    sKeep = NULL;
    if (!k)
        return moved;
    bool ok = true;
    if (moved) {
        sCutArm = gTest.cut || gTest.vaultFail;
        if (gTest.on)
            cpuStartTiming(2);                      // (test mode only: the watchdog's timer)
        ok = VaultPrepare();
        bool vaultReady = ok;
        u32 t1 = gTest.on ? cpuGetTiming() : 0, t2 = t1;
        if (ok && toVault) {
            ok = SwapIn(sVaultPath);                // in the vault first: switched off here, it is in both
            t2 = gTest.on ? cpuGetTiming() : 0;
            if (ok) {
                sVaultAhead = true;                 // and the hero as soon as the player pauses (Save_Tick)
                sHeroIn = HERO_PAUSE;
                Cut(4);
            }
        } else if (ok) {
            ok = HeroWrite() == SAVE_OK;            // in the bag first
            t2 = gTest.on ? cpuGetTiming() : 0;
            if (ok && !Cut(4) && !SwapIn(sVaultPath))
                sVaultAfter = sVaultDue = true;     // (only the names were left to turn: tried again)
            if (!ok && !sCut) {
                char tmp[264];
                snprintf(tmp, sizeof tmp, "%s.tmp", sVaultPath);
                remove(tmp);
            }
        }
        if (gTest.on) {
            cpuEndTiming();
            Log("test: move %s, vault written in %lu us, then %lu us, %s", toVault ? "in" : "out",
                (unsigned long)(t1 * 1000ull / 33514), (unsigned long)((t2 - t1) * 1000ull / 33514), ok ? "done" : "undone");
        }
        if (!ok && !sCut) {                         // everything back as it was
            KeepBag(k->bag, true);
            memcpy(gInv.enh, k->enh, sizeof k->enh);
            memcpy(gPlayer.equipEnh, k->worn, sizeof k->worn);
            gStorage = k->st;
            memcpy(gScrollCase, k->shelf, sizeof k->shelf);
            memcpy(gScrollSack, k->sack, sizeof k->sack);
            gPlayer.meso = k->meso;
            gInvStamp++;
            gStorageStamp++;
            sMoveFailed = true;
            if (vaultReady && toVault)
                VaultWrite();                       // (a .tmp with the move in it must not be read later)
        }
        if (gTest.vaultFail == 4)
            gTest.vaultFail = 0;                    // (4: one failure, then all is well again)
        if (!gTest.cut)
            sCutArm = false;
    }
    free(k);
    return moved && ok;
}

bool Save_MoveFailed(void) { return sMoveFailed; }

// (as the hero's ReadFile) is this a whole vault? Its fixed part is left in *v
static bool VaultWhole(const char *path, VaultFile *v)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    memset(v, 0, sizeof *v);
    size_t n = fread(v, 1, sizeof *v, f);
    fclose(f);
    return n >= offsetof(VaultFile, row) && v->magic == VAULT_MAGIC && v->version <= VAULT_VERSION &&
           v->size >= offsetof(VaultFile, row) && v->size <= sizeof *v && n >= v->size && VaultCrc(v) == v->crc;
}

// The vault file -> gStorage. false: none yet (or unreadable: kept as <rom>.vault.bak)
static bool VaultRead(VaultFile *v)
{
    char alt[264];
    FILE *f = fopen(sVaultPath, "rb");
    struct stat sb;
    sVaultShut = !f && stat(sVaultPath, &sb) == 0;
    if (sVaultShut) {
        Log("vault: the file is there but won't open: left alone");
        sLast = SAVE_IO_ERROR;
        return false;
    }
    if (!f) {                                       // a write cut off between its renames: the .tmp / .old
        static const char *const kExt[] = { ".tmp", ".old" };
        for (int k = 0; k < 2 && !f; k++) {
            snprintf(alt, sizeof alt, "%s%s", sVaultPath, kExt[k]);
            if (VaultWhole(alt, v) && rename(alt, sVaultPath) == 0 && (f = fopen(sVaultPath, "rb")))
                Log("vault: read from its %s", kExt[k]);
        }
        if (!f)
            return false;
    }
    memset(v, 0, sizeof *v);
    size_t n = fread(v, 1, sizeof *v, f);
    long rows = v->version >= 10 ? (long)v->size : 0;       // v10: the Wardrobe's rows are read at the end (after the
                                                            // fixed part as that file wrote it: v10's was 12 B shorter)
    fclose(f);
    if (n < offsetof(VaultFile, row) || v->magic != VAULT_MAGIC || v->version > VAULT_VERSION ||
        v->size < offsetof(VaultFile, row) || v->size > sizeof *v || n < v->size || VaultCrc(v) != v->crc) {
        snprintf(alt, sizeof alt, "%s.bak", sVaultPath);
        remove(alt);
        rename(sVaultPath, alt);
        return false;
    }
    if (v->size < sizeof *v)                        // (an older file: what fread took past its own part is the
        memset((u8 *)v + v->size, 0, sizeof *v - v->size);   // Wardrobe's rows, not v11's favourites)
    Storage_Reset();
    if (v->cap >= STORAGE_BASE && v->cap <= STORAGE_BANK_MAX)
        gStorage.cap = v->cap;
    gStorage.croftBonus = v->croftBonus;
    gStorage.dust = v->dust;                        // v12 (older files: zero, none)
    memcpy(gStorage.powers, v->powers, sizeof gStorage.powers);
    for (int i = 0; i < STORAGE_MAX; i++) {
        int it = IndexOf(gItemHash, ITEM_COUNT, v->row[i].item);
        if (it < 0 || !v->row[i].count)
            continue;                               // (content removed since: dropped, as in the bag)
        gStorage.slot[i] = (ItemStack){ (u16)it, v->row[i].count };
        if (gItems[it].type == ITYPE_EQUIP)
        {
            Enh_FromSave(&gStorage.enh[i], &v->enh[i], &v->craft[i], v->tier[i]);   // (v5 tiers; older: 0 = T1)
            gStorage.enh[i].rf = v->rf[i];                                          // (v6; older: 0)
            gStorage.enh[i].fav = (v->fav[i >> 5] >> (i & 31)) & 1;                 // (v11; older: none)
        }
    }
    for (int i = 0; i < SCROLL_KINDS; i++) {        // v2 (a v1 file: none)
        int it = IndexOf(gItemHash, ITEM_COUNT, v->scroll[i].item);
        if (it >= 0 && v->scroll[i].count)
            ScrollCase_Put((u16)it, v->scroll[i].count);
    }
    Wardrobe_Apply(&v->wardrobe, &v->wardrobeMore);   // v3, v9 (older files: zero, nothing kept yet)
    if (rows && (f = fopen(sVaultPath, "rb"))) {
        fseek(f, rows, SEEK_SET);
        for (int k = 0; k < 2; k++) {
            u16 cnt = k ? v->wardFull : v->wardLite;
            size_t len = cnt * (k ? sizeof(WardrobeRow) : sizeof(WardrobeLite));
            void *p = cnt && cnt <= COLLECT_IDS ? Wardrobe_RowsFor(!k, cnt) : NULL;
            if (cnt && (!p || fread(p, 1, len, f) != len || Crc32(p, len) != v->wardCrc[k])) {
                Log("vault: %u wardrobe rows unreadable (%d)", cnt, k);
                Wardrobe_RowsFor(!k, 0);
                break;
            }
        }
        fclose(f);
    }
    Catchup_VaultApply(v->exalted);                 // v4 (older files: zero, no town yet; catchup.c adds this hero's)
    Legacy_Apply(&v->legacy);                       // v7 (older files: zero, nothing earned yet)
    ShareMerge(&v->share);                          // v8 (older files: zero, nothing shared yet)
    Player_RecalcStats();                           // (the account's perks)
    return true;
}

// After a hero is loaded or made: gStorage holds that hero's own pre-account-vault rows (or nothing). The account
// vault replaces them, and they go into it; none yet: this hero's vault becomes the account's.
static void VaultAttach(void)
{
    if (!sStorage)
        return;
    SaveData *sc = ScratchTake();                   // the vault file, and behind it this hero's own rows
    Storage *own = (Storage *)((u8 *)sc + ((sizeof(VaultFile) + 3) & ~3u));
    *own = gStorage;
    sVaultOn = true;                                // (its share may go to the vault from now: after the merge)
    if (!VaultRead((VaultFile *)sc)) {
        sScratchBusy = false;
        if (sVaultShut)
            return;
        VaultWrite();
        Save_RequestSoon();
        return;
    }
    bool moved = own->cap > gStorage.cap;
    if (moved)
        gStorage.cap = own->cap;
    for (int i = 0; i < STORAGE_MAX; i++) {
        const ItemStack *st = &own->slot[i];
        if (st->item == ITEM_EMPTY || !st->count)
            continue;
        moved = true;
        u16 left = Storage_Put(st->item, st->count, &own->enh[i]);
        if (left)
            Mail_Overflow(st->item, left, MSRC_VAULT);
    }
    sScratchBusy = false;
    if (moved) {                                    // the vault first: a cut-off leaves a copy, never a loss
        VaultWrite();
        Save_Write();
    }
}

void Save_VaultChanged(bool toVault)
{
    if (!sStorage || !sLoadAttempted)
        return;
    if (toVault) {
        VaultWrite();
        sVaultAhead = true;
        sHeroIn = HERO_PAUSE;
    } else {
        sVaultAfter = true;         // (the hero's save writes it; not saved: the vault waits with it)
        Save_Write();
    }
}

// a storage page closes: the hero's save catches up at once (one write, not one per item). Switched off in
// between, an item is still in both, never in neither.
void Save_VaultClose(void)
{
    if (sVaultAhead && sStorage && sLoadAttempted)
        Save_Write();
}

#define SOON_MIN_GAP (5 * 60)        // frames between "soon" saves: kills, drops and potions ask for one each

void Save_RequestSoon(void)
{
    if (sSoonFrames < 0)
        sSoonFrames = 60;            // coalesce bursts of changes into one write
}

u32 Save_PlaySeconds(void) { return sPlaySeconds; }

void Save_Tick(void)
{
    sFrames++;
    if (!sLoadAttempted)
        return;
    if (sFrames % 60 == 0)
        sPlaySeconds++;
    if (Demo_Active())              // a class demonstration's hero is never saved (demo.c)
        return;
    Collect_Tick();                 // the Collection log: what is new in the bag (collect.h)
    static u16 vm;
    FILE *fill = NULL;
    if (gTest.fill && vm < 200) {                   // test mode: the card is filled up first
        char fp[264];
        snprintf(fp, sizeof fp, "%s.fill", sVaultPath);
        if (!vm)
            fill = fopen(fp, "wb");
        u32 mb = 0;
        while (fill && fwrite(sTmpPath, 1, sizeof sTmpPath, fill) == sizeof sTmpPath)
            mb += sizeof sTmpPath;
        if (fill) {
            fclose(fill);
            fill = NULL;
            Log("test: card full after %lu KB", (unsigned long)(mb / 1024));
        }
    }
    if (gTest.vmove && ++vm == 240) {               // test mode: a move four seconds in
        int m = gTest.vmove;
        sCutArm = true;
        int r = m == 1 ? Storage_Deposit(ITYPE_USE, 0, 0xFFFF) : m == 2 ? Storage_Withdraw(0, 0xFFFF) :
                m == 3 ? Storage_Expand() : m == 4 ? Storage_DepositAll(INV_TABS, false) :
                0;
        for (int i = gInv.capacity[ITYPE_EQUIP] - 1; m == 7 && !r && i >= 0; i--)   // the last piece of gear in the bag
            r = Storage_Deposit(ITYPE_EQUIP, (u8)i, 1);
        for (int i = 0; m == 8 && !r && i < Storage_Cap(); i++)     // the first piece of gear in it
            if (gStorage.slot[i].item != ITEM_EMPTY && gItems[gStorage.slot[i].item].type == ITYPE_EQUIP)
                r = Storage_Withdraw((u8)i, 1);
        if (m == 5)                                 // as the Wardrobe stores
            Save_VaultChanged(true);
        if (m == 6)                                 // as crafting takes from the vault
            r = Storage_TakeKin(gStorage.slot[0].item, 5);
        sCutArm = true;
        Log("test: vmove %d gave %d, refused %d", m, r, Save_MoveFailed());
    }
    bool levelled = gPlayer.level != sLastLevel;
    if (sSoonFrames > 0)
        sSoonFrames--;
    bool soon = sSoonFrames == 0 && sFrames - sLastWriteFrame >= SOON_MIN_GAP;   // else it stays due
    if (sBgStep) {                  // an autosave on its way to the card: its next piece
        BgStep();
        return;
    }
    if (sVaultAhead && (--sHeroIn <= 0 || ++sHeroAge >= HERO_LATEST)) {     // something was stored: the hero too
        sHeroIn = 300;              // (not written: again in 5 s)
        sHeroAge = HERO_LATEST - 300;
        soon = true;
    }
    if (levelled || soon || sFrames - sLastWriteFrame >= AUTOSAVE_FRAMES) {
        sLastLevel = gPlayer.level;
        BgStart();
    }
}

SaveStatus Save_LastStatus(void) { return sLast; }
u32 Save_SecondsSinceWrite(void) { return (sFrames - sLastWriteFrame) / 60; }
const char *Save_Path(void) { return sPath; }
u32 Save_OfflineSeconds(void) { return sOfflineSeconds; }
u32 Save_LoadedMapIndex(void) { return sMapIndex; }
const char *Save_LoadDetail(void) { return sLoadDetail; }

// once a second (main.c): the account's mounts / pets changed (a mount bought, a pet trained or cared for):
// the vault gets them, at most once a minute (and at every full save)
void Save_AccountTick(bool now)
{
    static u8 sec;
    if (!sStorage || !sVaultOn || Demo_Active() || sVaultAfter || (!now && ++sec < (sVaultDue ? 5 : 60)))
        return;
    sec = 0;
    AccountShare a;
    ShareCapture(&a);
    if (Crc32((const u8 *)&a, sizeof a) != sShareCrc || sVaultDue)
        VaultWrite();
}
