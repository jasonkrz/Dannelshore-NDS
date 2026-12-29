// Sound effects on maxmod. The sounds are tools/make_sfx.py's (audio/*.wav -> nitro:/soundbank.bin);
// the game calls one-liners at its events: Sfx_Play(SND_...), or the helpers below that pick a variant.
// Kept quiet and unspammy: each sound has its own volume and a minimum gap between repeats (auto-hunt fights
// all the time), the menu sounds share one voice (a new one cuts the last), and a sound played while a louder,
// more important one of its kind still rings is dropped.
//
// Settings (Save & Options, saved in SaveData.sound): a volume level per kind, 0 = off.
// Music (later): tracker modules in audio/ get MOD_* ids in the same soundbank: Sound_MusicPlay(MOD_X); the
// music level applies to them (and to a stream, docs/NOTES.md "Music", through Sound_MusicVolume()).
#pragma once
#include <nds.h>
#include <maxmod9.h>

typedef enum {
    SND_SWING_SLASH, SND_SWING_HEAVY, SND_SWING_BOW, SND_SWING_THROW, SND_SWING_PUNCH,
    SND_HIT, SND_MOB_DIE, SND_HURT, SND_LEVELUP, SND_PICKUP, SND_MESO, SND_PORTAL,
    SND_QUEST_ACCEPT, SND_QUEST_DONE, SND_MENU_OPEN, SND_MENU_CLOSE, SND_CURSOR, SND_CONFIRM,
    SND_CAST, SND_DEATH, SND_CHEST,
    SND_COUNT
} SfxId;

#define SOUND_LEVELS        11      // 0 off .. 10 full (the Save & Options sliders; was 5 steps)
#define SOUND_LEVEL_DEFAULT 7       // (the old shared default: older saves' "Low / Mid / High / Max" read through it)
// a hero who never moved a slider gets these
#define SOUND_SFX_DEFAULT   10
#define SOUND_MUSIC_DEFAULT 1

void Sfx_Init(void);                // after NitroFS (main.c)
void Sfx_Tick(void);                // once per frame (the repeat gaps count frames)
void Sfx_Play(SfxId id);
void Sfx_PlayPitch(SfxId id, u16 rate);      // rate 1024 = as recorded
void Sfx_Swing(u8 weaponType);               // the basic attack, by weapon family
// the mobs' own cries: tools/make_mob_sfx.py -> audio/mob/*.wav + source/gen/mob_sfx.c. A species'
// samples are in RAM only while its art is (gfx.c LoadMob / UnloadSlot call Sfx_MobLoad / Sfx_MobUnload).
// A mob without a sound of its own (or not loaded) falls back to the generic SND_HIT / SND_MOB_DIE.
typedef struct {
    u16 hit, die;       // soundbank SFX_* + 1; 0 = none
    u16 rate;           // the pitch its species sound plays at (1024 = as made); recordings play as recorded
    u8 hitLen, dieLen;  // frames each rings
    u8 flags;           // MOBSFX_*_SPECIES: that one is the shared species sound (pitched by `rate`)
} MobSfx;
#define MOBSFX_HIT_SPECIES 1
#define MOBSFX_DIE_SPECIES 2
extern const MobSfx gMobSfx[];               // [MOB_SPECIES_COUNT] (gen/mob_sfx.c)
extern const u16 gMobSfxBytes[];             // [MSL_NSAMPS] each mob sample's size in RAM (0: not a mob sample)

void Sfx_MobLoad(u16 species);
void Sfx_MobUnload(u16 species);
void Sfx_MobHit(u16 species, u8 slot, bool crit);   // slot: the gMobs index (one cry per mob per short window)
void Sfx_MobDie(u16 species, u8 slot, bool boss);   // cuts that mob's hit cry; bosses louder
extern u32 gSfxMobHits, gSfxMobDies;         // mob cries started since boot (debug)
extern u16 gSfxMobLast;                      // the last mob cry's soundbank id (debug)
u32 Sfx_MobRamBytes(void);                   // the mob cries in RAM now (debug)

// the skills' own sounds: tools/make_skill_sfx.py -> audio/skill/*.wav + source/gen/skill_sfx.c.
// Plain and quiet for the early skills, the skill's MapleStory cast sound from Lv 30, louder / longer from Lv 60;
// cast skills carry a magical shimmer. One sound a cast, none per hit (the monsters' cries cover hits).
typedef struct {
    u16 main, layer;    // soundbank SFX_* + 1 (0 = none): the cast sound, and the shimmer under it
    u8 vol;             // 0..255
    u8 gap;             // frames: a recast of the same skill sooner than this is silent
    u8 ring;            // frames the cast sound rings
} SkillSfx;
extern const SkillSfx gSkillSfx[];           // [SKILL_COUNT] (gen/skill_sfx.c)
extern const u16 gSkillSfxBytes[];           // [MSL_NSAMPS] each skill sample's size in RAM (0: not a skill sample)
void Sfx_Skill(u16 skill);                   // a gSkills index, as the hero casts it
void Sfx_SkillFree(void);                    // a map change: the skill sounds leave RAM, each once rung out
void Sfx_SongLeavesRoom(void);               // before a story boss's song: a block for the longest cast sound stays free
bool Sfx_MakeRoom(u32 n);                    // a page wants a block of n bytes: silent cast sounds go for it; false: still none
void Sfx_LogHeld(void);                      // test mode: a log line, what the sounds hold
u32 Sfx_SkillRamBytes(void);                 // the skill sounds in RAM now (debug)

// the minigames' sounds: tools/make_mg_sfx.py -> audio/mg/ + gen/mg_sfx.h (MGS_*). In RAM only
// while a minigame session runs (minigame.c StartSession / its end); each has a gap so held actions tick.
void Sfx_MgLoad(bool on);
void Sfx_Mg(int s);                          // an MgSnd (gen/mg_sfx.h)
void Sfx_MgPitch(int s, u16 rate);
void Sfx_MgVoice(int s);                     // load the one instrument voice Busk plays (the rest stay out) // ... at a pitch (1024 = as made), no repeat gap
// the quick gather's few of them (quick.c): in RAM while it works and until they have rung out
void Sfx_QuickLoad(int s);
void Sfx_QuickDone(void);                    // out of RAM (the ones the minigames aren't using)

extern u8 gSfxLevel, gMusicLevel;            // 0..SOUND_LEVELS-1
extern u32 gSfxPlayed;                       // sounds started since boot (debug page)
void Sound_SetLevels(u8 sfx, u8 music);
const char *Sound_LevelName(u8 level);       // "Off" / "10%" .. "100%"
u8 Sound_SaveByte(void);                     // SaveData.sound: 0 = the defaults (older saves)
void Sound_LoadByte(u8 b);
u16 Sound_MusicVolume(void);                 // 0..1024 for mmSetModuleVolume / a stream's mixing
void Sound_MusicPlay(u32 modId);             // a MOD_* id from soundbank.h: loaded and started now
void Sound_MusicQueue(u32 modId);            // the same, read in over the next frames (no 60 ms stall; sfx.c)
bool Sound_MusicFailed(void);           // true once: the song asked for found no memory
void Sound_Repair(void);                     // the sound side stopped playing: reset, the song begun again
bool Sound_MusicPending(void);               // a queued song is still being read in
void Sound_MusicStop(void);
s32 Sound_MusicNow(void);                    // the MOD_* id loaded now, -1 = none

// effect starts don't wait for the ARM7's answer (sfx.c): *dest gets the handle a moment later (0 until
// then). Sfx_Cancel cuts what *h plays, or will play once it's answered; Sfx_Settle waits for every answer (before a
// sample leaves RAM). Never call mmEffect / mmEffectEx alongside these: the answers would go to the wrong caller.
void Sfx_Start(const mm_sound_effect *e, mm_sfxhand *dest);
s32 Sfx_Recent(int i, u16 *id, u16 *rate, u8 *vol, u8 *pan);   // (report.c) the i-th last sound: frames ago, -1 = none
void Sfx_Cancel(mm_sfxhand *h);
void Sfx_Settle(void);
extern u32 gSfxWaits;
