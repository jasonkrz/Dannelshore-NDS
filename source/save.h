// Save system: one versioned, CRC-checked struct written next to the ROM on
// the SD card (DSi/3DS SD via TWiLight, flashcart or melonDS via DLDI).
// Writes go to <path>.tmp then rename() -> a power cut never leaves a
// half-written save.
//
// Content is stored by FNV-1a hash of its content key (items.json key etc.),
// never by list index, so adding/reordering content never breaks saves.
// Bump SAVE_VERSION when SaveData changes and add a migration in save.c.
#pragma once
#include "collect.h"
#include "wardrobe.h"
#include "lootfilter.h"
#include "farm.h"
#include "market.h"
#include "shop.h"
#include "enhance.h"
#include "achieve.h"
#include "quest.h"
#include "mapnotes.h"
#include "heat.h"
#include "hardcore.h"
#include "petbattle.h"
#include "dungeon.h"
#include "companion.h"
#include "petcare.h"
#include "life.h"
#include "rep.h"
#include "mount.h"
#include "mail.h"
#include "errand.h"
#include "talent.h"
#include "favor.h"
#include "storage.h"
#include "croft.h"
#include "mailcode.h"
#include "eventgame.h"
#include "vault.h"
#include "titles.h"
#include "loadout.h"
#include "festival.h"
#include "drops.h"
#include "recall.h"
#include <nds.h>
#include "gen/assets.h"

#define SAVE_MAGIC     0x534B414F   // "OAKS"
#define SAVE_VERSION   96         // v96 = gear raised and with a power set (enhance.h ItemEnhSave: in spare bits, the layout is v95's); v95 = weapon skills (weaponskill.h); v94 = the best time per past battle (recall.h) + the minigames' best grades and the crafting streak (minigame.h); v93 = past battles won today (recall.h); v92 = the order quests were taken in + the board each notice was taken at (quest.h QuestOrderSave); v91 = favourite gear (enhance.h ItemEnh.fav: favBag, favEquip); v90 = the Pet House's nests (companion.h NestSave) + debuffs met and their causes (debuff.h); v89 = the scroll satchels' own scrolls (storage.h gScrollSack); v88 = pet battles (petbattle.h PetBattleSave: tamers paid today, beaten, wins, the last team); v87 = the Collection log's numbers 3072-4095 (collect.h: life skill tools logged); v86 = 12 hero slots (mail.h PostGotX: slots 5-12's got rings) + Hardcore (hardcore.h); v85 = Hard dungeons' heat (heat.h); v84 = recipe outputs made once (the Life page's Auto make); v83 = life skill tools (life.h LifeToolSave: the tool picked per skill); v82 = Animal Training (petcare.h PetCareSave: each pet's mood, bond, grooming, fullness, tricks); v81 = companion pets (companion.h CompanionSave: owned, the one out, a level + XP byte each); v80 = the endless dungeon's weekly revives (dungeon.h); v79 = each gear piece's reforge count (enhance.h ItemEnh.rf: the price's rise + pity); v78 = gear bonus lines' tiers (enhance.h ItemEnh.tier); v77 = bad-luck protection (drops.h PitySave) + the reset price's step (talent.c); v76 = signed town standing (rep.h: Disliked / Hostile / Hated; layout unchanged); v75 = lingering afflictions (ailment.h); v74 = story flags 129-256; v73 = quests 769-1024; v72 = the festival feats' lifetime counts (FestLifeSave); v71 = the Beginner's borrowed techniques; v70 = owned mounts 17-64; v69 = Mastery past the level cap (in the old talent bytes); v68 = festivals (FestivalSave); v67 = feats 65-128 + 8 more feat counters; v66 = each loadout's talents; v65 = the header's size counts 4-byte words (room past 64 KB; layout unchanged); v64 = saved gear loadouts; v63 = titles (earned + shown), the catch-up journal's day, shop stock 321-384; v62 = dungeon difficulty (cleared Normal / Hard, best Hard time) + the weekly chest; v61 = world bosses killed today; v60 = the board's recurring notices + zone-completion standing; v59 = the Collection log; v58 = the reagent bag (in the old vault rows' place); v57 = loot filter + marked to sell; v56 = learned recipes; v55 = visited zones 257-512; v54 = quests 513-768; v53 = class skills 11-24 (subclasses); v52 = which bag gave which slots; v51 = one-of-a-kind bags sewn; v50 = bag slots 49-96 + tab sizes; v49 = shop stock 129-320; v42 = mail codes, v43 = event minigames, v44 = dungeons 9-24 (merged), v45 = the Croft, v46 = Mob evolution path, v47 = the Croft (more), v48 = skills 9-10 + ultimate cooldown
#define SAVE_SIZE_WORDS_FROM 65    // from this version the header's size is in 4-byte words (up to 256 KB)
#define SAVE_HOT_AUTO  0x4F545541u    // "AUTO" in hotItem
#define SAVE_MAX_SLOTS 24           // >= SLOT_COUNT; room to add slots
#define SAVE_TABS      4
#define SAVE_TAB_CAP   48           // >= INV_CAP; room to grow the bag
#define SAVE_LIFE_ROWS 276          // v58: the reagent bag's rows (the old vault rows hold 276; inventory.h uses 240)
#define SAVE_MAX_SKILLS 8           // the v1 block; skills 9-10 are in skillsMore (v48)
#define SAVE_MORE_SKILLS 2          // (+ SAVE_SPEC_SKILLS) >= MAX_CLASS_SKILLS
#define SAVE_SPEC_SKILLS 14         // v53: class skills 11-24 (the subclass skills)
typedef struct { u32 skill; u8 level, autoOff, _p[2]; } SkillSave;   // a class skill: hash + level (8 bytes); autoOff
    // (a spare byte; 0 in older saves): auto-hunt leaves it alone (skill.h Skill_AutoOn)
#define SAVE_MAX_MOBS  64           // bestiary entries (v3 array)
#define SAVE_MAX_MOBS_EXT 192       // v5: more bestiary entries (species 64..255)
#define SAVE_MAX_MOBS_MORE 768      // v34: species 256..1023 (MobId is u16)
#define SAVE_HOTKEY_BASIC 1         // hotkey value for the basic attack (0 = empty)

typedef struct { u32 item; u16 count; u16 _p; } SaveStack;

typedef struct {
    u32 magic;
    u16 version, size;              // size = sizeof(SaveData) when written: in bytes up to v64, in 4-byte words from v65
                                    // (SAVE_SIZE_WORDS_FROM; the u16 held at most 64 KB), HdrBytes() in save.c reads either
    u32 crc;                        // CRC32 of everything after this field
    u32 savedAt;                    // time(NULL) at write: offline progress
    u32 playSeconds;
    u32 classHash, mapHash;
    u16 level;
    u8 autoHunt, _p0;
    u32 exp, meso, kills;
    u16 baseStat[4];
    u32 equip[SAVE_MAX_SLOTS];      // item hash per EquipSlot (0 = empty)
    u32 cosmetic[SAVE_MAX_SLOTS];
    SaveStack bag[SAVE_TABS][SAVE_TAB_CAP];
    // v3: appended, so a v2 file is a prefix of this struct
    SkillSave skills[SAVE_MAX_SKILLS];  // skill hash + level
    u32 hotkey[4];                  // A,Y,X,R: skill hash, 0 empty, SAVE_HOTKEY_BASIC (v41: the bar in use's A Y X R+A)
    struct { u32 mob; u32 kills; } bestiary[SAVE_MAX_MOBS];          // Journal kill counts
    // v4: world map + main story
    u32 visited[64];                // map hashes of visited zones (world map fog)
    u8 storyStep;                   // main questline step (world.json story)
    u8 roadFlag, _p4[2];            // roadFlag (a spare byte: layout and SAVE_VERSION unchanged): how many flags of the
                                    // Journal's story road the hero has walked to, + 1; 0 = never written (Road_Load, ui_journal.c)
    // v5: the mob library grew past 64 species; species 64.. continue here
    struct { u32 mob; u32 kills; } bestiaryExt[SAVE_MAX_MOBS_EXT];
    // v6: bestiary drops found (bit = index in the mob's drop list) + seen flag
    struct { u32 mob; u32 drops; u8 seen, _p[3]; } bestiaryLoot[SAVE_MAX_MOBS + SAVE_MAX_MOBS_EXT];
    // v7: the world grew past 64 zones; visited zones 64.. continue here
    u32 visitedExt[192];
    // v8: life skills (level 0 = not saved yet -> Lv 1) + trapping cooldowns / catches
    u8 lifeLevel[16];
    u32 lifeExp[16];
    struct { u32 mob; u32 readyAt; } trapCd[16];
    u16 trapCatches[16];
    // v9: consumables bound to A, Y, X, R, L (item hash, 0 = none)
    u32 hotItem[5];             // SAVE_HOT_AUTO = the Auto potion (v19+; older saves: L unbound = Auto); [4] = L
    // v10: farm plots (real-time crops)
    FarmSave farm[FARM_MAX_PLOTS];
    // v11: quests + daily stamp card
    QuestSave quests[64];
    DailySave daily;
    // v12: Grist (premium currency)
    u32 grist;
    // v13: offline progress (auto-hunt kill rate on a map) + Free Market
    u32 huntRate, huntMap;          // kills/hour measured on map hash huntMap (0 = none)
    MarketSave market;
    // v14: Free Market shop slots bought with Grist (listings 8..31)
    MarketListingSave marketExt[MARKET_SAVE_EXT];
    // v15: lifetime offline kills (never counted as kills / bestiary / quests)
    u32 offlineKills;
    // v16: town shop stock (lines not at their cap) + Grist upgrade ranks
    ShopStockSave shopStock[SAVE_SHOP_LINES];
    u8 gristRank[8];
    // v17: bestiary shiny kills (species with any) + drop bad-luck protection
    struct { u32 mob; u16 n, _p; } shinyKills[64];
    u16 dropPity[4];
    // v18: scroll upgrades of the bag's Equip-tab items and of worn gear
    ItemEnhSave bagEnh[SAVE_TAB_CAP];
    ItemEnhSave equipEnh[SAVE_MAX_SLOTS];
    // v19: crafted bonus stats (bag Equip tab, worn gear) + upgrades on gear
    // listed in your Free Market shop
    CraftSave bagCraft[SAVE_TAB_CAP];
    CraftSave equipCraft[SAVE_MAX_SLOTS];
    ItemEnhSave marketEnh[MARKET_LISTINGS];
    CraftSave marketCraft[MARKET_LISTINGS];
    // v19: achievements (done + claimed, by hash), their lifetime counters, worn title
    u32 featCount[FEAT_COUNTERS_V19];
    AchSave ach[ACH_SAVE_V19];
    u32 title;
    // v19: Hunter pets: tamed creatures (mob hashes) + the one that's out
    u32 petTamed[16];
    u32 petActive;
    // v20: world map notes (ink strokes + stamps)
    MapNotes notes;
    // v21: dungeons (weekly clear week + best endless depth, by hash)
    DungeonSave dungeons[DUNGEON_SAVE_MAX];
    // v22: reputation per town (by town hash)
    RepSave rep[REP_SAVE_MAX];
    // v23: mounts (owned by hash + the one you ride)
    u32 mountOwned[MOUNT_SAVE_MAX];
    u32 mountActive;
    // v24: mail (letters + parcels, newest first)
    MailBox mail;
    // v25: a townsperson's errand
    ErrandSave errand;
    // v26: quest chains: quests 65-256 + story flags (by name hash)
    QuestSave questsExt[256 - 64];  // fixed at 192 (quests 65-256)
    u32 questFlags[64];             // the first 64 story flags (name hashes); the rest: questFlagsMore (v40)
    // v27: Tinkerer workshop gadget tier
    u8 gadgetTier;
    u8 _p27[3];
    // v28: Guide tips already shown (guide.c)
    u32 guideSeen[2];
    // v29: hero appearance, appearance.json key hashes (0 = the reference look)
    u32 lookSkin, lookHair, lookHairColor, lookFace, lookEyeColor;
    u8 lookGender, _p29[3];
    // v30: the hero's name (character select; NUL-padded, older saves: none)
    char name[16];
    // v31: minigame how-to cards already shown (guide.h gMgSeen: a bit per game + variant)
    u32 mgSeen[2];
    // v32: Settings. Stored so that zero (older saves) = the defaults: SAVEOPT_* bits.
    // (sound effects) sound = sfx.c Sound_SaveByte: the Sound / Music levels, 0 = defaults. It took
    // one of the spare bytes after options, so the layout and SAVE_VERSION are unchanged.
    // options2 = the second spare byte: SAVEOPT2_* (Text speed, Shake); 0 = the defaults, same layout.
    u8 options, sound, options2, _p32;
    // v33: mail between your characters (mail.h PostBox: hero id, player letters in the
    // inbox, your outbox in the post, ids received per slot)
    PostBox post;
    // v34: the mob library outgrew 255 species (MobId u16): species 256.. keep their bestiary here,
    // by species index - 256 (mob = name hash, so a reordered library still finds its row)
    struct { u32 mob; u32 kills; u32 drops; u8 seen, _p[3]; } bestiaryMore[SAVE_MAX_MOBS_MORE];
    // v35: talent spec (gSpecs hash, 0 = none) + the ranks of its talents (talent.c)
    // v69: those bytes (unused since v37, always written 0) hold Mastery: EXP past the cap and its level.
    // Older saves: cleared at load (a v35-v36 save may still have a spec there).
    u32 masteryExp;
    u16 mastery;
    u8 endPending[4], _p35[2];          // (spare bytes: layout unchanged) towns whose ending waits for you
                                        // to walk in (quest.c sEndPending, a u32 by memcpy; read from v37 on)
    // v36: quests 257-512 (quest indices became u16; room to grow past 256 quests)
    QuestSave questsMore[256];          // (fixed at 256: quests 257-512)
    // v37: the skill web (talent.h): ranks taken, by node hash (talentSpec / talentRank above: unused,
    // the specs became web branches; points spent there come back)
    WebSave web[WEB_SAVE_MAX];
    // v38: God's Favor (favor.h): favor earned + blessings learned, by god key hash
    GodSave gods[GOD_SAVE_MAX];
    // v39: storage (storage.h): the vault's stacks, the upgrades of gear in it, the slots bought
    // v58: the vault moved to <rom>.vault, so from v58 the same bytes hold the reagent bag
    // (inventory.h INV_LIFE). Read by version: below 58 a hero's own vault rows, 58+ the bag; offsets unchanged.
    union {
        struct {
            SaveStack storage[STORAGE_BANK_MAX];
            ItemEnhSave storageEnh[STORAGE_BANK_MAX];
            CraftSave storageCraft[STORAGE_BANK_MAX];
        };
        SaveStack bagLife[SAVE_LIFE_ROWS];
    };
    u8 storageCap;                      // 0 (older saves) = STORAGE_BASE
    u8 lifeCap, mgSeenX[2];             // (a spare byte: layout unchanged) the Life tab's size, 0 = the base
                                        // mgSeenX: minigame how-tos 64..79 (guide.h), two spare bytes (always 0
                                        // before: none seen); same layout and SAVE_VERSION
    // v40: story flags 65-128 (QUEST_FLAG_SAVE 128)
    u32 questFlagsMore[64];
    // v41: hot-bar presets (skill.h): per preset the six slots (A Y X, R+A R+Y R+X) as skill hashes
    // (SAVE_HOTKEY_BASIC / 0 empty) and their bound items; all zero (older saves) = built from hotkey / hotItem
    u32 bar[3][6];
    u32 barItem[3][6];
    u8 hotbar, stance, _p41[2];         // stance: Player.stance, in a spare byte (0 = the first; layout unchanged)
    // v42: mail codes (mailcode.h): codes made (serial counter + the last 4, to read out again) and the
    // ring of (sender id, serial) already redeemed. Older saves: zero = none made / none redeemed.
    MailCodeSave mcode;
    // v43 (event minigames: eventgame.h; v42 on its branch, renumbered at the merge): the Punch King's
    // best reading + today's punches, Pie vs Cake's side / slices / prizes. One self-contained 32-byte block; older
    // saves load it as zeros (no best, no side).
    EventGameSave eventGame;
    // v44 (bughunt; v43 on its branch, renumbered at the merge): dungeons 9-24 (weekly clear + best
    // depth by hash; the v21 block holds 8, there are 13: the last five forgot their weekly clear at every load)
    DungeonSave dungeonsMore[DUNGEON_SAVE_MORE];
    // v45: the Croft (croft.h: deed, upgrade tiers, the grounds' monsters) and the vault's rows 48-95
    // (its storage tiers). Older saves: zero = no deed, nothing there.
    CroftSave croft;
    SaveStack storageMore[STORAGE_MAX - STORAGE_BANK_MAX];
    ItemEnhSave storageEnhMore[STORAGE_MAX - STORAGE_BANK_MAX];
    CraftSave storageCraftMore[STORAGE_MAX - STORAGE_BANK_MAX];
    // v46 (skills review; v45 on its branch, renumbered at the merge): the Mob class's evolution
    // path (evolve.h, 1..EVOLVE_PATHS; 0 = none yet, as in older saves)
    u8 mobPath, _p46[3];
    // v47: the Croft's stations, paddock and livestock tiers, rested EXP, lure, livestock clocks,
    // errands, decor (croft.h CroftMoreSave). Older saves: zero = none of it.
    CroftMoreSave croftMore;
    // v48 (skills review round 2): class skills 9-10 (skill hash + level, like skills[]), and the
    // map-wide ultimate's cooldown left in seconds (it outlasts a save and load). Older saves: zero = none.
    SkillSave skillsMore[SAVE_MORE_SKILLS];
    u16 ultimateCd;
    u8 _p48[2];
    // v49: shop stock entries 129-320 (shop.h; there are 261 lines, and past 128 the bought-out ones
    // came back full at every load). Older saves: zero = full.
    ShopStockSave shopStockMore[SAVE_SHOP_LINES_MORE];
    // v50: the bag's slots 49-96 (inventory.h INV_CAP) and each tab's size (Bag Expansion coupons).
    // Older saves: zero = INV_BASE, nothing there.
    SaveStack bagMore[SAVE_TABS][SAVE_TAB_CAP];
    ItemEnhSave bagEnhMore[SAVE_TAB_CAP];
    CraftSave bagCraftMore[SAVE_TAB_CAP];
    u8 bagCap[SAVE_TABS];
    // v51: which one-of-a-kind bags (boss leathers) were sewn in (inventory.h gBagsSewn). Older: none.
    u32 bagsSewn[2];
    // v52: which bag gave each 4 slots of each tab (inventory.h gBagSrc: a bag's use.unique, 0 = a
    // coupon): the Bag page dyes them in its leather. Older saves: zero = plain.
    u8 bagSrc[SAVE_TABS][18];
    // v53 (subclasses): class skills 11-24 (skill hash + level). Older saves: zero.
    SkillSave skillsSpec[SAVE_SPEC_SKILLS];
    // v54: quests 513-768 (the quest passes filled 512). Older saves: zero.
    QuestSave questsMore2[256];          // (fixed at 256: quests 513-768)
    // v55: visited zones 257-512 (the world passed 256 levels with the new dungeon floors). Older: none.
    u32 visitedMore[256];
    // v56: recipes learned from recipe books (life.json recipe "id" hashes, 0 = none). Older: none.
    u32 recipesKnown[128];
    // v57: the Bag's loot filter (lootfilter.h; older saves: zero = every box ticked) and the items
    // marked to sell (item key hashes, 0 = none; older saves: none).
    LootFilter lootFilter;
    u32 sellMark[SELL_MARKS];
    // v59: the Collection log (collect.h): half a byte per item, by its permanent number
    // (content/collect_ids.json). Older saves: zero, filled in at load from what the hero has (Collect_Sync).
    u8 collect[COLLECT_SAVE_LO];
    // v60: the board's recurring notices (quest.c) — the day / week each last came back, and the towns
    // whose whole quest arc is finished (the zone-completion standing, paid once). Older saves: zero.
    u32 repeatDay, repeatWeek, zoneDone;
    // v61: world bosses (worldboss.h): the day (time / 86400) and which this hero killed that day, a bit
    // per roster index. Older saves: zero = none killed.
    u32 wbDay;
    u32 wbKilled[4];
    // v62: dungeon difficulty (dungeon.h): cleared on Normal / Hard, a bit per dungeon save row (the order
    // of dungeons + dungeonsMore), and the best Hard clear in seconds per row; the weekly chest (vault.h). Older saves:
    // zero = nothing cleared, nothing counted.
    u32 dgNormal, dgHard;
    u16 dgHardBest[DUNGEON_SAVE_ALL];
    VaultSave vault;
    // v63: titles (titles.h): a bit per title earned (titles.json "bit") and the one shown under the name
    // (a titles.json or achievements.json key hash, 0 = none); the day this hero last read a catch-up Field Journal
    // (catchup.h, time / 86400). Older saves: zero = none earned; the worn feat title is shown (save.c).
    u32 titleEarned[TITLE_SAVE_BITS / 32];
    u32 titleShown;
    u32 journalDay;
    // v63: shop stock entries 321-384 (shop.h; the journals' lines took the stocked lines past 320). Older: zero = full.
    ShopStockSave shopStockMore2[SAVE_SHOP_LINES_MORE2];
    // v64: saved gear loadouts (loadout.h: item hash + upgrade print per slot, a name). Older saves: zero =
    // none saved.
    LoadoutSave loadout[LOADOUT_COUNT];
    // v66: each loadout's talents (loadout.h LoadoutWebSave). Older saves: zero = gear only.
    LoadoutWebSave loadoutWeb[LOADOUT_COUNT];
    // v67: feats past the 64th and their counters past the 8th (achieve.h; slayer / festival feats).
    // Older saves: zero = none.
    u32 featMore[FEAT_COUNTERS - FEAT_COUNTERS_V19];
    AchSave achMore[ACH_SAVE_SLOTS - ACH_SAVE_V19];
    // v68: the festival you are in (festival.h: its window, today's tasks, Gauntlet, meter share, capsule
    // pity). Older saves: zero = none.
    FestivalSave fest;
    // v70: owned mounts past the 16th (mount.h MOUNT_SAVE_MORE; 35 mounts with next years' festival
    // ones). Older saves: zero = none.
    u32 mountMore[MOUNT_SAVE_MORE];
    // v71: the Beginner's borrowed techniques (borrow.h): the skill key hash in each slot (I, II, III, a
    // spare). Older saves: zero = none.
    u32 borrowed[4];
    // v72: lifetime counts per festival for the festival feats, and the off-season capsule's pity
    // (festival.h FestLifeSave). Older saves: zero.
    FestLifeSave festLife;
    // v73: quests 769-1024 (714 of 768 were used). Older saves: zero.
    QuestSave questsMore3[QUEST_SAVE_MAX - 768];
    // v74: story flags 129-256 (QUEST_FLAG_SAVE 256; 106 of 128 were used). Older saves: zero = none.
    u32 questFlagsMore2[QUEST_FLAG_SAVE - 128];
    // v75: the lingering afflictions the hero carries (ailment.h AFF_* bits). Older saves: zero = none.
    u16 afflictions, _p75;
    // v77 (/ R6): bad-luck protection for the collection (drops.h PitySave) and the
    // skills reset's price step with the week it was last stepped down (talent.c). Older saves: zero = none.
    PitySave pity;
    u8 respecUses, songsKnown, songsKnownHi, songsKnownX;   // songsKnownHi: songs 8..15 (the Piper's, the Lark's); X: 16..23 (the
                                        // band songs: the last spare byte here) // songsKnown (a spare byte: layout unchanged): Performance's
                                        // songs learned from sheet music (minigame.h gSongsKnown; 0 before = the first)
    u32 respecWeek;
    // v78: the tiers of each gear piece's bonus lines (enhance.h ItemEnh.tier, 2 bits a
    // line) in the bag's Equip tab (rows 1-48, 49-96), worn and in the Free Market shop. Older saves: zero = all T1.
    u8 bagTier[SAVE_TAB_CAP], bagTierMore[SAVE_TAB_CAP];
    u8 equipTier[SAVE_MAX_SLOTS];
    u8 marketTier[MARKET_LISTINGS];
    // v79: each gear piece's reforges since a line on it rose a tier (enhance.h ItemEnh.rf), in the
    // bag's Equip tab (rows 1-48, 49-96) and worn. Older saves: 0. (Market offers are fresh: none.)
    u8 bagRf[SAVE_TAB_CAP], bagRfMore[SAVE_TAB_CAP];
    u8 equipRf[SAVE_MAX_SLOTS];
    // v80:
    // the endless dungeon's revives spent this week (dungeon.h ENDLESS_LIVES_PER_WEEK) and that week
    // (calendar.c Cal_Week). Older saves: zero = a full pool.
    u32 endlessWeek;
    u8 endlessUsed, _p80[3];
    // v81: companion pets (companion.h): the pets owned (a bit each, content/companions.json
    // order), the one out, and each pet's level + XP for Animal Training (a later life skill). Older saves: no pets.
    CompanionSave comp;
    // v82: Animal Training (petcare.h): each pet's mood, bond, clean / full, learned tricks, and
    // when the real-time drift was last worked out. Older saves: zero = never cared for (set up on first care).
    PetCareSave care;
    // v83: life skill tools (life.h): the tool picked for each life skill, an item hash (0 = none).
    // Older saves: none.
    LifeToolSave lifeTool;
    // v84: recipe outputs made at least once (item hashes, 0 = none): the Life page's Auto make.
    // Older saves: none.
    u32 recipesMade[LIFE_SAVE_MADE];
    // v85: Hard dungeons' heat (heat.h): the pact's ranks, the best heat each dungeon was cleared at.
    // Older saves: no heat.
    u8 heatRank[HEAT_SAVE];
    u8 heatBest[HEAT_SAVE_DUNS];
    // v86: 12 hero slots: the mail got rings for slots 5-12 (mail.h PostGotX); Hardcore (hardcore.h: one
    // life, a memorial after the fall). Older saves: zero = no letters remembered, not Hardcore.
    PostGotX postX;
    HardcoreSave hc;
    // v87: the Collection log's numbers 3072-4095 (collect.h; life skill tools joined the log). Older
    // saves: zero, filled in at load from what the hero has (Collect_Sync).
    u8 collectMore[COLLECT_BYTES - COLLECT_SAVE_LO];
    // v88: pet battles (petbattle.h): the day each tamer last paid, tamers beaten, wins, wild
    // medals today, the last team. Older saves: zero = none.
    PetBattleSave pb;
    // v89: the scroll satchels' own scrolls (storage.h gScrollSack; before, they went into the
    // Scrollkeeper's case in the account vault). Older saves: none.
    SaveStack sack[SCROLL_SACK_KINDS];
    // v90: the eggs in the Pet House's nests (companion.h). Older saves: none.
    NestSave nest[PET_NESTS];
    u32 debuffSeen;                     // (also v90, debuff.h) the debuffs met, a bit each ...
    u32 afflictFrom[9];                 // ... and the mob hash each affliction came from (AFF_COUNT)
    // v91: favourite gear (enhance.h ItemEnh.fav, lootfilter.h Fav_*), a bit per piece: the bag's Equip tab
    // (rows 1-96) and worn (EquipSlot). Older saves: zero = none. (The vault's: its own file, vault v11.)
    u32 favBag[2 * SAVE_TAB_CAP / 32];
    u32 favEquip;
    // v92: per
    // quest row (quests, questsExt, questsMore.. order), the order it was taken in and the board it was taken at (quest.h
    // QuestOrderSave). Older saves: zero = in quest order, the nearest board.
    QuestOrderSave questOrder[QUEST_SAVE_MAX];
    // v93: story bosses beaten again today (recall.h). Older saves: zero = none.
    u32 recallDay, recallMask;
    // v94: the best time per past battle (recall.h RecallBest); the minigames' best grades and the crafting
    // streak (minigame.h Mg_SaveOut). Older saves: zero = none.
    RecallBest recallBest[16];
    u8 mgBest[36];
    u16 craftStreak;
    u8 mgPad[2];
    // v95: the rank per weapon type (weaponskill.h; an older save starts at 80 % of the cap)
    u16 weaponSkill[16];
} SaveData;
#define SAVEOPT_AUTO_NO_HP 0x01     // auto-hunt doesn't drink HP potions / food (autohunt.h AUTOUSE_NO_HP)
#define SAVEOPT_AUTO_NO_MP 0x02     // ... nor MP potions
#define SAVEOPT_AUTO_NO_CURE 0x80   //  nor cures for the hero's ailments (older saves: 0 = on)
#define SAVEOPT_MANUAL_AP 0x10      // AP spent by hand on the Hero page (player.h gManualAp)
#define SAVEOPT_VOICE_SHIFT 5       // bits 5-6: NPC voices, 0 Full (older saves), 1 Blip, 2 Off (voice.h)
#define SAVEOPT2_TEXT_SHIFT 0       // options2 bits 0-1: Text speed, 0 Normal (older saves), 1 Slow, 2 Fast, 3 Instant (voice.h)
#define SAVEOPT2_SHAKE_SHIFT 2      // bits 2-3: Shake, 0 Full (older saves), 1 Low, 2 Off (feel.h)
#define SAVEOPT_TURN_SHIFT 2        // bits 2-3: page turns, 0 = the build's default (UI_TRANSITION: Themed), 1 fade, 2 wipe, 3 off

typedef enum { SAVE_NO_STORAGE, SAVE_NONE, SAVE_OK, SAVE_CORRUPT, SAVE_IO_ERROR } SaveStatus;

// Mount storage (FAT/SD) and pick the save path from argv[0].
void Save_Init(int argc, char **argv);
SaveStatus Save_Load(void);         // applies to the game if OK
SaveStatus Save_Write(void);        // captures from the game
u32 Save_PlaySeconds(void);          // this hero's play time
void Save_Tick(void);               // once per frame: play time + autosave
void Save_RequestSoon(void);        // e.g. after selling/equipping: save within ~1 s

// The account vault (storage.h): <rom>.vault, shared by every hero. After a change the side that gained
// is written first (toVault: the vault now, the hero soon; else the hero now, then the vault), so a power cut in
// between can only leave a copy in both places, never lose it.
void Save_VaultChanged(bool toVault);
// a move between the bag and the vault: Begin (false: refused), change gInv / gStorage / the scroll shelf / meso,
// End (false: the vault couldn't be written and everything is back as it was; Save_MoveFailed says so until the next Begin).
// Into the vault: the vault is written now, the hero once the player pauses (1 s at the latest) or as the page closes. Out
// of it: hero and vault now. While a vault write is open, no hero is saved.
bool Save_MoveBegin(void);
bool Save_MoveEnd(bool moved, bool toVault);
bool Save_MoveFailed(void);
void Save_VaultClose(void);         //  and as a storage page closes, if something went in
void Save_AccountTick(bool now);    // once a second: the account's mounts / pets to the vault when changed
SaveStatus Save_LastStatus(void);
u32 Save_SecondsSinceWrite(void);
const char *Save_Path(void);
u32 Save_OfflineSeconds(void);      // time away measured at load (0 if unknown)
u32 Save_LoadedMapIndex(void);      // map to start on (0 if none)
const char *Save_LoadDetail(void);  // why the last load did/didn't work (Settings page)

// Character slots (WoW-style select): slot 0 = <save>.sav (older games), slot k = <save>_<k+1>.sav
#define SAVE_SLOTS 12                // (v86: the camp; was 3)
void Save_SetSlot(int slot);        // the file Save_Load / Save_Write use from now on
int Save_Slot(void);
void Save_BeginNew(void);           // a new hero in the current slot: autosaving starts
typedef struct {
    bool used;
    char name[16];
    u8 classId;
    u16 level, map;                 // map = level index
    u32 playSeconds;
    u16 equip[SLOT_COUNT], cosmetic[SLOT_COUNT];
    PlayerLook look;
    u32 charId;                     // v33 hero id (0 = not stamped yet)
    // (the hero select's stage and cards; older saves: zero = none / unknown)
    u8 spec;                        // gSpecs index of the subclass, 0xFF none
    u8 storyStep;                   // main questline step (STORY_COUNT = done)
    u16 mount, pet;                 // MobId of the mount being ridden / the Hunter's pet along, MOB_NONE none
    u32 savedAt;                    // time() of the last save, 0 unknown
    HardcoreSave hc;                // (v86) Hardcore, and the fall if they fell
} SavePeek;
bool Save_Peek(int slot, SavePeek *out);   // a slot's summary without loading it (false = empty / unreadable)
// The same + that hero's post (mail.h): the outbox to deliver from, the got ring to tidy ours by. Read only.
bool Save_PeekPost(int slot, SavePeek *out, PostBox *post, PostGotX *postX);
// back to the camp in-session: the new-game state as it was before the first character select, kept
// (zero-run packed) and put back before the next one, so the next hero starts clean (main.c Game_ToCamp)
void Save_KeepPristine(void);
void Save_ApplyPristine(void);
bool Save_DeleteSlot(int slot);            // the file becomes <file>.bak (one backup kept)
