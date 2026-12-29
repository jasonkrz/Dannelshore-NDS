// Sound effects on maxmod (sfx.h). The soundbank is built from audio/*.wav (tools/make_sfx.py) by the BlocksDS
// makefile's AUDIODIRS rule: mmutil -> nitro:/soundbank.bin + soundbank.h (SFX_<FILE NAME> sample ids).
// The game's own effects are loaded into RAM at boot (~115 KB of 8-bit 16 kHz samples) so a play never touches the
// card. The mobs' cries (audio/mob/, tools/make_mob_sfx.py) are many more: a species' pair is loaded with its art
// (gfx.c) and freed with it, within MOB_SFX_BUDGET.
#include <maxmod9.h>
#include <mm_mas.h>
#include <stdio.h>

#include "gen/assets.h"
#include "asset.h"
#include "log.h"
#include "patch.h"
#include "gfx.h"
#include "sfx.h"
#include "soundbank.h"
#include "gen/mg_sfx.h"
#include "borrow.h"
#include "testmode.h"
#include "player.h"
#include "skill.h"

typedef struct {
    u16 sample;     // soundbank.h SFX_*
    u8 vol;         // 0..255 at the Mid level: the mix (swings and hits sit under the stingers)
    u8 gap;         // frames before the same sound may start again
    u8 group;       // G_UI: one voice for all menu sounds; G_STING: one jingle at a time (by rank)
    u8 rank;        // G_STING: a higher rank cuts a lower one that still rings
    u8 len;         // frames it rings (G_STING)
} SfxDef;

enum { G_NONE, G_UI, G_STING };

static const SfxDef kSfx[SND_COUNT] = {
    [SND_SWING_SLASH]  = { SFX_SWING_SLASH,  90,  6, G_NONE,  0, 0 },
    [SND_SWING_HEAVY]  = { SFX_SWING_HEAVY,  95,  8, G_NONE,  0, 0 },
    [SND_SWING_BOW]    = { SFX_SWING_BOW,    90,  6, G_NONE,  0, 0 },
    [SND_SWING_THROW]  = { SFX_SWING_THROW,  85,  5, G_NONE,  0, 0 },
    [SND_SWING_PUNCH]  = { SFX_SWING_PUNCH,  85,  5, G_NONE,  0, 0 },
    [SND_HIT]          = { SFX_HIT,         110,  4, G_NONE,  0, 0 },
    [SND_MOB_DIE]      = { SFX_MOB_DIE,     100,  6, G_NONE,  0, 0 },
    [SND_HURT]         = { SFX_HURT,        115, 10, G_NONE,  0, 0 },
    [SND_LEVELUP]      = { SFX_LEVELUP,     150, 30, G_STING, 4, 63 },
    [SND_PICKUP]       = { SFX_PICKUP,       90,  5, G_NONE,  0, 0 },
    [SND_MESO]         = { SFX_MESO,         70,  8, G_NONE,  0, 0 },
    [SND_PORTAL]       = { SFX_PORTAL,      110, 20, G_STING, 1, 30 },
    [SND_QUEST_ACCEPT] = { SFX_QUEST_ACCEPT, 120, 20, G_STING, 2, 33 },
    [SND_QUEST_DONE]   = { SFX_QUEST_DONE,  140, 30, G_STING, 3, 57 },
    [SND_MENU_OPEN]    = { SFX_MENU_OPEN,    80,  3, G_UI,    0, 0 },
    [SND_MENU_CLOSE]   = { SFX_MENU_CLOSE,   80,  3, G_UI,    0, 0 },
    [SND_CURSOR]       = { SFX_CURSOR,       70,  2, G_UI,    0, 0 },
    [SND_CONFIRM]      = { SFX_CONFIRM,      80,  3, G_UI,    0, 0 },
    [SND_CAST]         = { SFX_CAST,        100, 10, G_NONE,  0, 0 },
    [SND_DEATH]        = { SFX_DEATH,       150, 60, G_STING, 5, 63 },
    [SND_CHEST]        = { SFX_CHEST,       130, 30, G_STING, 3, 51 },
};

u8 gSfxLevel = SOUND_SFX_DEFAULT, gMusicLevel = SOUND_MUSIC_DEFAULT;
u32 gSfxPlayed;
static bool sReady;
static u32 sFrame;
static u32 sLast[SND_COUNT];                    // frame each sound last started (+1; 0 = never)
static mm_sfxhand sUiHand;
static u32 sStingUntil;
static u8 sStingRank;
static mm_sfxhand sStingHand;
static u32 sSeed = 0x2545F491;                  // our own: the game's Rng stays untouched by sounds

static u32 Rand(void)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return sSeed >> 16;
}

// the level's effects volume (mmSetEffectsVolume: 0..1024); Mid = the mix as authored
// a gentle curve, so each step of the slider sounds about as big as the last (7 = the old default, Mid)
static const u16 kLevelVol[SOUND_LEVELS] = { 0, 100, 180, 270, 370, 470, 580, 690, 800, 910, 1024 };

static void BankOpen(void);
static void StageTick(void);

void Sfx_Init(void)
{
    if (!mmInitDefault(Patch_Path("nitro:/soundbank.bin"))) {
        printf("soundbank.bin missing: no sound\n");   // (the console isn't up: shows nowhere, harmless)
        return;
    }
    BankOpen();                         // (songs are read in over frames: Sound_MusicQueue)
    for (int i = 0; i < SND_COUNT; i++)
        mmLoadEffect(kSfx[i].sample);
    sReady = true;
    Sound_SetLevels(gSfxLevel, gMusicLevel);
}

// ------------------------------------------------------------------ starting a sound without waiting
// mmEffectEx sends the start to the ARM7 and then spins until the ARM7 answers with the voice's handle: 2-4 ms each
// (measured), so a swing that killed four monsters stalled the frame 15-20 ms. Sfx_Start sends the same 16-byte
// message (libmm9's mmEffectEx, BlocksDS 1.25.0: type 0x0D, length 0x16, the effect's halfwords) and doesn't wait;
// the answers come back in the order the starts went out, and Collect hands each to whoever asked for it. A cancel
// of a start not yet answered is sent when its answer arrives. Only mmEffect / mmEffectEx read these answers, and
// nothing calls them any more.
// 12, not 32: each start is 14 bytes in the ARM7's command ring, and 32 of them could overrun it
// (the sound side read half commands, and everything went quiet for good).
#ifndef SFX_PEND
#define SFX_PEND 12
#endif
static struct { mm_sfxhand *dest; bool cancel; } sPend[SFX_PEND];
static u8 sPendHead, sPendN;
u32 gSfxWaits;                                  // (debug) starts that had to wait: the pending ring was full

static void Answer(mm_sfxhand h)
{
    typeof(sPend[0]) p = sPend[sPendHead];
    sPendHead = (u8)((sPendHead + 1) % SFX_PEND);
    sPendN--;
    if (p.cancel) {
        if (h)
            mmEffectCancel(h);
    } else if (p.dest)
        *p.dest = h;
}

static void Collect(void)
{
    while (sPendN && fifoCheckAddress(FIFO_MAXMOD))
        Answer((mm_sfxhand)((u32)fifoGetAddress(FIFO_MAXMOD) & 0xFFFF));
}

void Sfx_Settle(void)                           // every start answered (before a sample leaves RAM)
{
    while (sPendN) {
        while (!fifoCheckAddress(FIFO_MAXMOD))
            cothread_yield_irq(IRQ_FIFO_NOT_EMPTY);
        Answer((mm_sfxhand)((u32)fifoGetAddress(FIFO_MAXMOD) & 0xFFFF));
    }
}

// the last sounds started, for a bug report (report.c): the ARM7's channels can't be read from here
#define RECENT 32
static struct { u32 at; u16 id, rate; u8 vol, pan; } sRecent[RECENT];
static u8 sRecentN;
s32 Sfx_Recent(int i, u16 *id, u16 *rate, u8 *vol, u8 *pan)
{
    typeof(sRecent[0]) *r = &sRecent[(u8)(sRecentN - 1 - i) % RECENT];
    if (i >= RECENT || !r->rate)
        return -1;
    *id = r->id;
    *rate = r->rate;
    *vol = r->vol;
    *pan = r->pan;
    return (s32)(sFrame - r->at);
}

void Sfx_Start(const mm_sound_effect *e, mm_sfxhand *dest)
{
    sRecent[sRecentN++ % RECENT] = (typeof(sRecent[0])){ sFrame, e->id, e->rate, e->volume, e->panning };
    Collect();
    if (sPendN == SFX_PEND) {
        gSfxWaits++;
        while (sPendN == SFX_PEND) {
            while (!fifoCheckAddress(FIFO_MAXMOD))
                cothread_yield_irq(IRQ_FIFO_NOT_EMPTY);
            Answer((mm_sfxhand)((u32)fifoGetAddress(FIFO_MAXMOD) & 0xFFFF));
        }
    }
    for (u8 i = 0, k = sPendHead; i < sPendN; i++, k = (u8)((k + 1) % SFX_PEND))
        if (dest && sPend[k].dest == dest)
            sPend[k].dest = NULL;               // an older start for the same holder: its handle is let go
    const u16 *hw = (const u16 *)e;
    u32 m[4] = { 0x160Du | (u32)hw[0] << 16, *(const u32 *)((const u8 *)e + 8), hw[1] | (u32)hw[2] << 16, hw[3] };
    fifoSendDatamsg(FIFO_MAXMOD, sizeof m, (u8 *)m);
    sPend[(sPendHead + sPendN) % SFX_PEND] = (typeof(sPend[0])){ dest, false };
    sPendN++;
    if (dest)
        *dest = 0;
}

void Sfx_Cancel(mm_sfxhand *h)
{
    for (u8 i = 0, k = sPendHead; i < sPendN; i++, k = (u8)((k + 1) % SFX_PEND))
        if (sPend[k].dest == h) {
            sPend[k].dest = NULL;
            sPend[k].cancel = true;             // cut as soon as its handle comes back
        }
    if (*h)
        mmEffectCancel(*h);
    *h = 0;
}

static bool sSkOld;                             // skill sounds of an earlier map are still in RAM
static void SkSweep(void);
void Sfx_Tick(void)
{
    sFrame++;
    Collect();                          // (the answers to last frame's starts)
    StageTick();
    if (sSkOld)
        SkSweep();
    static mm_sfxhand t[8];
    for (int i = 0; i < gTest.soundStress; i++) {       // (test mode: sound_stress=<n>)
        mm_sound_effect e = { .id = kSfx[Rand() % SND_COUNT].sample, .rate = (mm_hword)(900 + Rand() % 300), .volume = 30, .panning = 128 };
        Sfx_Cancel(&t[i & 7]);
        Sfx_Start(&e, &t[i & 7]);
    }
}

void Sfx_PlayPitch(SfxId id, u16 rate)
{
    if (!sReady || id >= SND_COUNT || !gSfxLevel)
        return;
    const SfxDef *d = &kSfx[id];
    if (sLast[id] && sFrame + 1 - sLast[id] < d->gap)
        return;                                 // the same sound just started: no machine-gun repeats
    if (d->group == G_STING) {
        if (sFrame < sStingUntil && d->rank <= sStingRank)
            return;                             // a jingle that matters as much still rings
        if (sFrame < sStingUntil)
            Sfx_Cancel(&sStingHand);
    }
    if (d->group == G_UI)
        Sfx_Cancel(&sUiHand);                   // menu sounds: the newest only
    mm_sound_effect e = { .id = d->sample, .rate = rate, .handle = 0, .volume = d->vol, .panning = 128 };
    Sfx_Start(&e, d->group == G_UI ? &sUiHand : d->group == G_STING ? &sStingHand : NULL);
    sLast[id] = sFrame + 1;
    gSfxPlayed++;
    if (d->group == G_STING) {
        sStingRank = d->rank;
        sStingUntil = sFrame + d->len;
    }
}

void Sfx_Play(SfxId id) { Sfx_PlayPitch(id, 1024); }

void Sfx_Swing(u8 weaponType)
{
    SfxId s;
    switch (weaponType) {
    case WEAPON_TWO_HANDED_SWORD: case WEAPON_SPEAR: case WEAPON_POLEARM: case WEAPON_STAFF:
        s = SND_SWING_HEAVY; break;
    case WEAPON_BOW: case WEAPON_CROSSBOW:
        s = SND_SWING_BOW; break;
    case WEAPON_CLAW:
        s = SND_SWING_THROW; break;
    case WEAPON_NONE: case WEAPON_HOOVES:
        s = SND_SWING_PUNCH; break;
    default:                                    // one-handed swords / axes, daggers, wands
        s = SND_SWING_SLASH; break;
    }
    Sfx_PlayPitch(s, (u16)(960 + Rand() % 128));    // a little variety between swings
}

// ------------------------------------------------------------------ the mobs' own cries
// Auto-hunt lands hits every few frames and every extra sound per attack is noise (the basic swing's
// whoosh was taken out for it), so the hit cries are sparse: one per mob per MOB_HIT_GAP frames, MOB_HIT_SPACING
// frames between any two, at most MOB_HIT_VOICES ringing (a hit that finds no room stays quiet), the same recording
// not restarted on top of itself, a little pitch drift. Deaths are rarer and always heard: a death cuts that mob's own
// hit cry and may take a hit's voice.

#define MOB_VOICES   3
#define MOB_SLOTS_SF 64
_Static_assert(MAX_MOBS <= MOB_SLOTS_SF, "sfx.c: one hit window per gMobs slot");
#define MOB_HIT_GAP  30                         // frames between one mob's hit cries
#define MOB_HIT_SPACING 12                      // frames between any two hit cries (5 a second at most)
#define MOB_HIT_VOICES 2                        // hit cries ringing at once (the third voice is kept for deaths)
#define MOB_SAME_GAP 5                          // frames before the same sample may start again
#define VOL_MOB_HIT  78                         // under the hero's own sounds (casts 100, hurt 115)
#define VOL_MOB_CRIT 92
#define VOL_MOB_DIE  96
#define VOL_BOSS_DIE 135

typedef struct { mm_sfxhand h; u32 start, until; u16 sample; u8 slot; bool die; } MobVoice;
static MobVoice sMobVoice[MOB_VOICES];
static u8 sMobRef[MSL_NSAMPS];                  // how many loaded species use each sample (0 = not in RAM)
static u32 sMobHitAt[MOB_SLOTS_SF];             // frame + 1 that mob's last hit cry started
static u32 sMobStartFrame;                      // frame + 1 of the last hit cry
static u32 sDieFrame;
static u8 sDieThisFrame;
u32 gSfxMobHits, gSfxMobDies;
u16 gSfxMobLast = 0xFFFF;

static bool MobSample(u16 ref, u16 *out)
{
    if (!ref || ref - 1 >= MSL_NSAMPS)
        return false;
    *out = ref - 1;
    return true;
}

// RAM: a map holds up to MOB_SLOTS species (gfx.h); the cries share a budget so a busy map can't eat the heap
// (a sample that doesn't fit stays on the card: that mob uses the generic sound)
#define MOB_SFX_BUDGET (96 * 1024)
static u32 sMobBytes;
static u8 sHeld[MOB_SPECIES_COUNT];             // MOBSFX_HIT_SPECIES / _DIE_SPECIES bits: the refs this species holds

static bool RefSample(u16 ref)
{
    u16 s;
    if (!sReady || !MobSample(ref, &s))
        return false;
    if (!sMobRef[s]) {
        if (sMobBytes + gMobSfxBytes[s] > MOB_SFX_BUDGET)
            return false;
        if (mmLoadEffect(s))
            return false;                       // no memory: the generic sound
        sMobBytes += gMobSfxBytes[s];
    }
    sMobRef[s]++;
    return true;
}

static void UnrefSample(u16 ref)
{
    u16 s;
    if (!sReady || !MobSample(ref, &s) || !sMobRef[s] || --sMobRef[s])
        return;
    Sfx_Settle();                               // (every start answered: its handle known)
    for (int i = 0; i < MOB_VOICES; i++)        // never free a sample the mixer still reads
        if (sMobVoice[i].h && sMobVoice[i].sample == s) {
            mmEffectCancel(sMobVoice[i].h);
            sMobVoice[i].h = 0;
            sMobVoice[i].until = 0;
        }
    mmUnloadEffect(s);
    sMobBytes -= gMobSfxBytes[s];
}

u32 Sfx_MobRamBytes(void) { return sMobBytes; }

// ------------------------------------------------------------------ skills (gen/skill_sfx.c)
// Skills get spammed (auto-hunt casts every few frames), so:
// a recast of the same skill within its gap makes no sound, a run of casts plays softer, a new skill sound cuts the
// one before (one skill voice + its shimmer, never a pile-up), and each sample is loaded the first time its skill
// is cast and kept until the map changes (a class casts ~25). They were kept for the session (one hero's
// skills hold up to 72 KB, a second class' came on top), so a later boss fight started with less heap. A page that
// needs the room gets it (Sfx_MakeRoom); the next cast reads its sound again (~3 ms).
#define SKILL_SFX_BUDGET (160 * 1024)
#define SKILL_SFX_MAX 64
static struct { u16 s; u32 at; bool old; } sSkIn[SKILL_SFX_MAX];   // the samples in RAM, when each was last started,
                                                         // and cast on an earlier map
static u8 sSkN;
static u32 sSkBytes;
static u32 sSkillAt[SKILL_COUNT];               // frame + 1 that skill last made its sound
static mm_sfxhand sSkVoice, sSkLayer;
static u32 sSkUntil, sSkLayerUntil;
static u16 sSkVoiceS, sSkLayerS;                // the samples those two play

// test mode: what the sounds hold, and how long a cast's read took (screen lines, 63.6 us each)
void Sfx_LogHeld(void)
{
    if (gTest.on)
        Log("test: sounds in RAM: skills %lu B, monsters %lu B", (unsigned long)sSkBytes, (unsigned long)sMobBytes);
}
static void SkLogRead(u16 s, int line0)
{
    int d = REG_VCOUNT - line0;
    if (gTest.on)
        Log("test: cast sound read, %u B in %d lines, %lu B held", gSkillSfxBytes[s], d < 0 ? d + 263 : d, (unsigned long)sSkBytes);
}

static void SkDrop(int i)
{
    u16 s = sSkIn[i].s;
    Sfx_Settle();                               // (as UnrefSample: never free a sample the mixer still reads)
    if (sSkVoice && sSkVoiceS == s) {
        mmEffectCancel(sSkVoice);
        sSkVoice = 0;
        sSkUntil = 0;
    }
    if (sSkLayer && sSkLayerS == s) {
        mmEffectCancel(sSkLayer);
        sSkLayer = 0;
        sSkLayerUntil = 0;
    }
    mmUnloadEffect(s);
    sSkBytes -= gSkillSfxBytes[s];
    sSkIn[i] = sSkIn[--sSkN];
}

static bool SkRings(u16 s) { return (sSkVoiceS == s && sFrame < sSkUntil) || (sSkLayerS == s && sFrame < sSkLayerUntil); }

static void SkSweep(void)                       // an earlier map's sounds: out, each once it has rung out
{
    sSkOld = false;
    for (int i = sSkN - 1; i >= 0; i--)
        if (sSkIn[i].old) {
            if (SkRings(sSkIn[i].s))
                sSkOld = true;
            else
                SkDrop(i);
        }
}

void Sfx_SkillFree(void)                        // the map changes
{
    for (int i = 0; i < sSkN; i++)
        sSkIn[i].old = true;
    SkSweep();
}

static bool SkOnBar(u16 s)                      // the sound of a skill on the hero's key bar
{
    for (int k = 0; k < HOTKEY_COUNT; k++)
        if (gPlayer.hotkey[k] < MAX_CLASS_SKILLS && Skill_Def(gPlayer.hotkey[k])) {
            const SkillSfx *e = &gSkillSfx[Skill_IdAt(gPlayer.hotkey[k])];
            if (e->main == s + 1 || e->layer == s + 1)
                return true;
        }
    return false;
}

// a page wants a block of n bytes: silent cast sounds go until it is there, those off the key bar first, the
// one longest silent first; never one still ringing. true: the block is to be had
bool Sfx_MakeRoom(u32 n)
{
    if (!Asset_Fits(n) && (u32)Log_HeapFreeKb() * 1024 + sSkBytes < n)
        return false;                               // (all of them together wouldn't do: they stay)
    while (!Asset_Fits(n)) {
        int out = -1;
        bool outBar = true;
        for (int i = 0; i < sSkN; i++) {
            if (SkRings(sSkIn[i].s))
                continue;
            bool bar = SkOnBar(sSkIn[i].s);
            if (out < 0 || bar < outBar || (bar == outBar && sSkIn[i].at < sSkIn[out].at)) {
                out = i;
                outBar = bar;
            }
        }
        if (out < 0)
            return false;
        SkDrop(out);
        if (gTest.on)
            Log("test: a cast sound out for a page, %lu B held", (unsigned long)sSkBytes);
    }
    return true;
}

static bool SkLoad(u16 ref)
{
    if (!ref || ref - 1 >= MSL_NSAMPS)
        return false;
    u16 s = ref - 1;
    for (int i = 0; i < sSkN; i++)
        if (sSkIn[i].s == s) {
            sSkIn[i].at = sFrame;
            sSkIn[i].old = false;
            return true;
        }
    if (sSkN == SKILL_SFX_MAX || sSkBytes + gSkillSfxBytes[s] > SKILL_SFX_BUDGET)
        return false;
    int line0 = REG_VCOUNT;
    if (mmLoadEffect(s) && !(Sfx_MakeRoom(gSkillSfxBytes[s] + 64) && !mmLoadEffect(s)))
        return false;                           // no memory, older casts out too: the generic cast
    sSkIn[sSkN].s = s;
    sSkIn[sSkN].old = false;
    sSkIn[sSkN++].at = sFrame;
    sSkBytes += gSkillSfxBytes[s];
    SkLogRead(s, line0);
    return true;
}

u32 Sfx_SkillRamBytes(void) { return sSkBytes; }

// ------------------------------------------------------------------ minigames (gen/mg_sfx.c)
static bool sMgOn;
static u32 sMgAt[MGS_COUNT];                    // frame + 1 each last started
static mm_sfxhand sMgH[MGS_COUNT];

static u8 sMgUse[MGS_COUNT];                    // who has each in RAM: MGU_ bits
#define MGU_GAME  1                             // a minigame session
#define MGU_QUICK 2                             // the quick gather
#define MGU_VOICE 4                             // Performance's instrument voice (Sfx_MgVoice)

// Busk's backing: the bass, the brush, and the band behind a sung song (mg_perform.c Backing)
static bool Backer(int i)
{
    return i == MGS_BASS || i == MGS_BRUSH || i == MGS_KICK || i == MGS_SNARE || i == MGS_CLAP || i == MGS_KEYS;
}

// the instruments' voices are left out of a session's load: Busk loads the one it plays (the heap: a scene needs 32 KB)
static bool IsVoice(int i)
{
    return i == MGS_PLUCK || i == MGS_FLUTE || i == MGS_HANDDRUM || i == MGS_BOW || Backer(i);
}

static void MgUse(int i, u8 who, bool on)
{
    u8 was = sMgUse[i], now = on ? was | who : was & ~who;
    sMgUse[i] = now;
    if (!was && now) {
        if (mmLoadEffect(gMgSfx[i].sample))
            sMgUse[i] = 0;                      // no memory: silent
        sMgAt[i] = 0;
    } else if (was && !now) {
        Sfx_Settle();
        Sfx_Cancel(&sMgH[i]);                   // never free a sample the mixer still reads
        mmUnloadEffect(gMgSfx[i].sample);
    }
}

void Sfx_MgLoad(bool on)
{
    if (!sReady || on == sMgOn)
        return;
    for (int i = 0; i < MGS_COUNT; i++)
        if (!IsVoice(i) || !on)
            MgUse(i, MGU_GAME, on);
    if (!on)                                    // (a session's end lets the voice go too)
        for (int i = 0; i < MGS_COUNT; i++)
            MgUse(i, MGU_VOICE, false);
    sMgOn = on;
}

void Sfx_QuickLoad(int s)
{
    if (sReady && s >= 0 && s < MGS_COUNT)
        MgUse(s, MGU_QUICK, true);
}

void Sfx_MgVoice(int s)                         // the one voice a song is played in, else none
{
    for (int i = 0; sReady && i < MGS_COUNT; i++)
        if (IsVoice(i))
            MgUse(i, MGU_VOICE, i == s || (s >= 0 && Backer(i)));   // (and the backing: the band)
}

void Sfx_QuickDone(void)
{
    for (int i = 0; sReady && i < MGS_COUNT; i++)
        MgUse(i, MGU_QUICK, false);
}

void Sfx_Mg(int s)
{
    if (!gSfxLevel || s < 0 || s >= MGS_COUNT || !sMgUse[s])
        return;
    const MgSfxDef *d = &gMgSfx[s];
    if (sMgAt[s] && sFrame + 1 - sMgAt[s] < d->gap)
        return;                                 // held / spammed: it ticks at its own pace
    sMgAt[s] = sFrame + 1;
    u16 rate = (u16)(1024 - 16 + (sFrame * 29 % 33));   // a touch of variety on repeats
    mm_sound_effect e = { .id = d->sample, .rate = rate, .handle = 0, .volume = d->vol, .panning = 128 };
    Sfx_Start(&e, &sMgH[s]);
    gSfxPlayed++;
}

// a minigame sound at a given pitch (Performance's melody: rate 1024 = as made, x2 an octave up); no gap
void Sfx_MgPitch(int s, u16 rate)
{
    if (!gSfxLevel || s < 0 || s >= MGS_COUNT || !sMgUse[s])
        return;
    const MgSfxDef *d = &gMgSfx[s];
    sMgAt[s] = sFrame + 1;
    mm_sound_effect e = { .id = d->sample, .rate = rate, .handle = 0, .volume = d->vol, .panning = 128 };
    Sfx_Start(&e, &sMgH[s]);
    gSfxPlayed++;
}

static mm_sfxhand SkStart(mm_sfxhand *h, u32 *until, u16 ref, u8 vol, u16 rate, u8 ring)
{
    if (sFrame < *until)
        Sfx_Cancel(h);
    mm_sound_effect e = { .id = (mm_word)(ref - 1), .rate = rate, .handle = 0, .volume = vol, .panning = 128 };
    Sfx_Start(&e, h);
    *until = sFrame + ring;
    gSfxPlayed++;
    return *h;
}

void Sfx_Skill(u16 skill)
{
    if (!sReady || !gSfxLevel || skill >= SKILL_COUNT)
        return;
    const SkillSfx *e = &gSkillSfx[skill];
    if (!e->main)
        return;                                 // a passive (or no entry): silent
    u32 last = sSkillAt[skill], since = last ? sFrame + 1 - last : 0xFFFF;
    if (since < e->gap)
        return;                                 // spammed: quiet until its gap has passed
    sSkillAt[skill] = sFrame + 1;
    u8 vol = since < (u32)e->gap * 3 ? (u8)(e->vol * 3 / 4) : e->vol;   // a run of casts: softer
    u16 rate = (u16)(1024 - 24 + (sFrame * 37 % 49));   // a touch of pitch variety, so repeats don't drone
    if (!SkLoad(e->main)) {
        if (gTest.on)
            Log("test: generic cast sound (%s), %lu B held", gSkills[skill].name, (unsigned long)sSkBytes);
        Sfx_Play(SND_CAST);                     // out of budget: the generic cast
        return;
    }
    SkStart(&sSkVoice, &sSkUntil, e->main, vol, rate, e->ring);
    sSkVoiceS = e->main - 1;
    if (e->layer && SkLoad(e->layer)) {         // the magical shimmer under a cast skill's own sound
        SkStart(&sSkLayer, &sSkLayerUntil, e->layer, (u8)(vol * 2 / 3), 1024, 30);
        sSkLayerS = e->layer - 1;
    }
}

void Sfx_MobLoad(u16 species)
{
    if (species >= MOB_SPECIES_COUNT)
        return;
    if (!(sHeld[species] & 1) && RefSample(gMobSfx[species].hit))
        sHeld[species] |= 1;
    if (!(sHeld[species] & 2) && RefSample(gMobSfx[species].die))
        sHeld[species] |= 2;
}

void Sfx_MobUnload(u16 species)
{
    if (species >= MOB_SPECIES_COUNT)
        return;
    if (sHeld[species] & 1)
        UnrefSample(gMobSfx[species].hit);
    if (sHeld[species] & 2)
        UnrefSample(gMobSfx[species].die);
    sHeld[species] = 0;
}

static mm_sfxhand MobStart(int v, u16 sample, u16 rate, u8 vol, u8 len, u8 slot, bool die)
{
    MobVoice *mv = &sMobVoice[v];
    if (sFrame < mv->until)
        Sfx_Cancel(&mv->h);
    mm_sound_effect e = { .id = sample, .rate = rate, .handle = 0, .volume = vol, .panning = 128 };
    Sfx_Start(&e, &mv->h);
    mv->start = sFrame;
    mv->until = sFrame + (len ? len : 20);
    mv->sample = sample;
    mv->slot = slot;
    mv->die = die;
    gSfxPlayed++;
    gSfxMobLast = sample;
    return mv->h;
}

void Sfx_MobHit(u16 species, u8 slot, bool crit)
{
    if (!sReady || !gSfxLevel)
        return;
    u16 s;
    const MobSfx *e = species < MOB_SPECIES_COUNT ? &gMobSfx[species] : NULL;
    if (slot < MOB_SLOTS_SF && sMobHitAt[slot] && sFrame + 1 - sMobHitAt[slot] < MOB_HIT_GAP)
        return;                                 // this mob cried a moment ago
    if (sMobStartFrame && sFrame + 1 - sMobStartFrame < MOB_HIT_SPACING)
        return;                                 // another mob's cry just started (multi-target hits: one cry)
    if (!e || !MobSample(e->hit, &s) || !sMobRef[s]) {     // no cry of its own: the generic thump, as sparse
        Sfx_PlayPitch(SND_HIT, crit ? 1240 : (u16)(980 + Rand() % 96));
        if (slot < MOB_SLOTS_SF)
            sMobHitAt[slot] = sFrame + 1;
        sMobStartFrame = sFrame + 1;
        return;
    }
    int v = -1, ringing = 0;
    for (int i = 0; i < MOB_VOICES; i++) {
        const MobVoice *mv = &sMobVoice[i];
        bool busy = sFrame < mv->until;        // (a start may not have its handle yet: Sfx_Start)
        if (busy && mv->sample == s && sFrame - mv->start < MOB_SAME_GAP)
            return;                             // the same recording just started: no phasing double
        ringing += busy && !mv->die;
        if (v < 0 && !busy)
            v = i;
    }
    if (v < 0 || ringing >= MOB_HIT_VOICES)
        return;                                 // no room: this hit stays quiet
    u32 rate = e->flags & MOBSFX_HIT_SPECIES ? e->rate : 1024;
    rate = rate * (crit ? 1090 : 960 + Rand() % 112) / 1024;
    MobStart(v, s, (u16)rate, crit ? VOL_MOB_CRIT : VOL_MOB_HIT, e->hitLen, slot, false);
    if (slot < MOB_SLOTS_SF)
        sMobHitAt[slot] = sFrame + 1;
    sMobStartFrame = sFrame + 1;
    gSfxMobHits++;
}

void Sfx_MobDie(u16 species, u8 slot, bool boss)
{
    if (!sReady || !gSfxLevel)
        return;
    u16 s;
    const MobSfx *e = species < MOB_SPECIES_COUNT ? &gMobSfx[species] : NULL;
    for (int i = 0; i < MOB_VOICES; i++) {      // the death wins over this mob's own hit cry
        MobVoice *mv = &sMobVoice[i];
        if (!mv->die && mv->slot == slot && sFrame < mv->until) {
            Sfx_Cancel(&mv->h);
            mv->until = 0;
        }
    }
    if (slot < MOB_SLOTS_SF)
        sMobHitAt[slot] = sFrame + 1;
    if (!e || !MobSample(e->die, &s) || !sMobRef[s]) {     // the generic poof, at a pitch per species
        u32 h = species * 2654435761u;
        Sfx_PlayPitch(SND_MOB_DIE, boss ? 640 : (u16)(830 + (h >> 24) % 380));
        return;
    }
    if (sDieFrame != sFrame + 1) {
        sDieFrame = sFrame + 1;
        sDieThisFrame = 0;
    }
    if (!boss && sDieThisFrame >= 2)
        return;                                 // a multi-kill: two cries are plenty
    int v = -1, hitV = -1, oldest = 0;
    for (int i = 0; i < MOB_VOICES; i++) {
        const MobVoice *mv = &sMobVoice[i];
        bool busy = sFrame < mv->until;        // (a start may not have its handle yet: Sfx_Start)
        if (!boss && busy && mv->die && mv->sample == s && sFrame - mv->start < MOB_SAME_GAP)
            return;                             // the same death cry just started (a row of one species)
        if (!busy && v < 0)
            v = i;
        if (busy && !mv->die && (hitV < 0 || mv->until < sMobVoice[hitV].until))
            hitV = i;
        if (mv->until < sMobVoice[oldest].until)
            oldest = i;
    }
    if (v < 0)
        v = hitV >= 0 ? hitV : boss ? oldest : -1;  // take a hit's voice; a boss takes any
    if (v < 0)
        return;
    u32 rate = e->flags & MOBSFX_DIE_SPECIES ? e->rate : 1024;
    if (!boss)
        rate = rate * (992 + Rand() % 64) / 1024;
    MobStart(v, s, (u16)rate, boss ? VOL_BOSS_DIE : VOL_MOB_DIE, e->dieLen, slot, true);
    sDieThisFrame++;
    gSfxMobDies++;
}

// ------------------------------------------------------------------ settings + music

void Sound_SetLevels(u8 sfx, u8 music)
{
    gSfxLevel = sfx < SOUND_LEVELS ? sfx : SOUND_SFX_DEFAULT;
    gMusicLevel = music < SOUND_LEVELS ? music : SOUND_MUSIC_DEFAULT;
    if (!sReady)
        return;
    mmSetEffectsVolume(kLevelVol[gSfxLevel]);
    mmSetModuleVolume(Sound_MusicVolume());
    if (!gSfxLevel)
        mmEffectCancelAll();
}

const char *Sound_LevelName(u8 level)
{
    static const char *const k[SOUND_LEVELS] = { "Off", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%",
                                                 "90%", "100%" };
    return k[level < SOUND_LEVELS ? level : SOUND_LEVEL_DEFAULT];
}

// SaveData.sound (save.h): low nibble sfx, high nibble music. A nibble: 0 = the default (older saves, new heroes),
// 1 = off, 2..5 = the old Low / Mid / High / Max (before the sliders: read as 4 / 7 / 9 / 10),
// 6..15 = slider steps 1..10. No save version needed: every old value still means what it meant, except that "the
// default" is now per slider (effects 100%, music 10%), so a hero who never moved one gets the new mix.
static u8 Enc(u8 lv, u8 def) { return lv == def ? 0 : lv == 0 ? 1 : (u8)(5 + lv); }
static u8 Dec(u8 n, u8 def)
{
    static const u8 kOld[4] = { 4, 7, 9, 10 };
    return n == 0 ? def : n == 1 ? 0 : n <= 5 ? kOld[n - 2] : (u8)(n - 5);
}

u8 Sound_SaveByte(void) { return (u8)(Enc(gSfxLevel, SOUND_SFX_DEFAULT) | Enc(gMusicLevel, SOUND_MUSIC_DEFAULT) << 4); }

void Sound_LoadByte(u8 b) { Sound_SetLevels(Dec(b & 15, SOUND_SFX_DEFAULT), Dec(b >> 4, SOUND_MUSIC_DEFAULT)); }

u16 Sound_MusicVolume(void) { return kLevelVol[gMusicLevel < SOUND_LEVELS ? gMusicLevel : SOUND_MUSIC_DEFAULT]; }

static s32 sMusic = -1;

// ------------------------------------------------------------------ songs read in over frames
// mmLoad read a song and every sample it uses from soundbank.bin in one go: ~200 KB at the card's ~2.8 MB/s, 60-72 ms
// in one frame (measured) whenever the zone, a boss or a scene changed the song. It's only file reading (libmm9's
// file handler: seek, read the size, malloc, read; nothing else), so the reading now happens here, SONG_STEP bytes a
// frame, into the same blocks in the same order; when they're all in, mmLoad asks for them through our soundbank
// handler and gets them at once. The handler answers anything not read in ahead (an effect, a mob's cry, the title's
// song) the way libmm9's own does, from its own unbuffered handle on the bank. Sound_MusicPlay stays immediate (the
// title screen); the zone soundtrack (music.c) goes through Sound_MusicQueue. If a read or an allocation fails, the
// blocks read so far are freed and mmLoad does it all itself, as it did before.
extern mm_word *mmSampleBank;           // libmm9: per sample its RAM copy (low 24 bits) and users (top 8); 0 = not in RAM
#define SONG_STEP (24 * 1024)           // bytes read a frame (~8.5 ms)
#define STAGE_MAX 64                    // the song + the samples it needs that aren't in RAM
typedef struct { u16 id; bool song; u8 *buf; u32 off, size, done; } Staged;
static FILE *sBank;
static bool sBankOk;
static u32 sBankSamples;
static Staged sStage[STAGE_MAX];
static u8 sStageN, sStageAt;
static s32 sPendMod = -1;               // the song being read in (-1: none)
static u16 gMusicStageFrames;           // frames the last song took to read in (the log line)
#ifdef DEBUG_UIPERF
static u16 sSyncReads;                  // blocks mmLoad had to read itself (0 when the staging got them all)
static u32 sStageMaxUs, sOpenUs;
#endif

static mm_word BankOp(mm_word msg, mm_word param);

// Our handle on the bank is open only while a song is read in, or for one request: an open file costs the heap 4 KB
// (measured: the title's heap free went 297 -> 293 KB with it open all the time).
static bool BankUse(void)
{
    if (!sBank) {
#ifdef DEBUG_UIPERF
        u32 t0 = cpuGetTiming();
#endif
        sBank = fopen(Patch_Path("nitro:/soundbank.bin"), "rb");
        if (sBank)
            setvbuf(sBank, NULL, _IONBF, 0);    // (the reads are big)
#ifdef DEBUG_UIPERF
        u32 us = (u32)((cpuGetTiming() - t0) * 1000ull / 33514);
        if (us > sOpenUs)
            sOpenUs = us;
#endif
    }
    return sBank != NULL;
}

static void BankDone(void)
{
    if (sBank && sPendMod < 0) {
        fclose(sBank);
        sBank = NULL;
    }
}

static void BankOpen(void)
{
    u16 counts[2];                      // the bank's header: samples, songs
    bool ok = BankUse() && !fseek(sBank, 0, SEEK_SET) && fread(counts, 2, 2, sBank) == 2;
    BankDone();
    if (!ok)
        return;                         // (songs load in one go, as before)
    sBankSamples = counts[0];
    sBankOk = true;
    mmSetCustomSoundBankHandler(BankOp);
}

static bool BankEntry(u32 index, u32 *off, u32 *size)
{
    u32 o = 0, sz = 0;
    if (fseek(sBank, 12 + index * 4, SEEK_SET) || fread(&o, 4, 1, sBank) != 1 || fseek(sBank, o, SEEK_SET) ||
        fread(&sz, 4, 1, sBank) != 1)
        return false;
    *off = o;
    *size = sz + 8;                     // + the mas prefix (maxmod is handed the block from its prefix)
    return true;
}

static mm_word BankRead(u32 index)      // libmm9's file handler, as it was
{
    u32 off, size;
    if (!BankUse() || !BankEntry(index, &off, &size))
        return 0;
    u8 *data = malloc(size);
    if (!data)
        return 0;
    if (fseek(sBank, off, SEEK_SET) || fread(data, 1, size, sBank) != size) {
        free(data);
        return 0;
    }
    DC_FlushRange(data, size);
#ifdef DEBUG_UIPERF
    sSyncReads++;
#endif
    return (mm_word)data;
}

static mm_word TakeStaged(bool song, u32 id)    // a block read in ahead, handed over (maxmod frees it from now on)
{
    for (int i = 0; i < sStageN; i++)
        if (sStage[i].song == song && sStage[i].id == id && sStage[i].buf && sStage[i].done == sStage[i].size) {
            u8 *b = sStage[i].buf;
            sStage[i].buf = NULL;
            return (mm_word)b;
        }
    return 0;
}

static mm_word BankOp(mm_word msg, mm_word param)
{
    mm_word r;
    switch (msg) {
    case MMCB_SONGREQUEST:
    case MMCB_SAMPREQUEST:
        if ((r = TakeStaged(msg == MMCB_SONGREQUEST, param)))
            return r;
        r = BankRead(msg == MMCB_SONGREQUEST ? param + sBankSamples : param);
        BankDone();                     // (kept open while a song is being read in)
        return r;
    case MMCB_DELETESONG:
    case MMCB_DELETESAMPLE:
        free((void *)param);
        return 0;
    }
    return 0;
}

static void StageFree(void)             // anything read in and not handed over goes
{
    for (int i = 0; i < sStageN; i++)
        free(sStage[i].buf);
    sStageN = sStageAt = 0;
}

static void StageDrop(void)
{
    StageFree();
    sPendMod = -1;
    BankDone();
}

static bool StageAdd(bool song, u32 id)
{
    for (int i = 0; i < sStageN; i++)
        if (sStage[i].song == song && sStage[i].id == id)
            return true;
    if (sStageN >= STAGE_MAX)
        return false;
    sStage[sStageN++] = (Staged){ .id = (u16)id, .song = song };
    return true;
}

static bool sMusicFailed;               // the last song found no memory: nothing plays (music.c tries again later)
bool Sound_MusicFailed(void)
{
    bool f = sMusicFailed;
    sMusicFailed = false;
    return f;
}

// a story boss's song is about to fill the heap: one whole block is left beside it, the size of the longest cast
// sound (8820 B: Dark Genesis, Banshee Wail), or those found only crumbs and played the generic cast
#define ROOM_BLOCK (9 * 1024)
static void *sRoom;
void Sfx_SongLeavesRoom(void)
{
    if (!sRoom)
        sRoom = malloc(ROOM_BLOCK);
}
static void RoomFree(void)
{
    free(sRoom);
    sRoom = NULL;
}

static bool NoSong(u32 mod)
{
    Log("music %lu: no memory, heap free %lu KB: skipped", (unsigned long)mod, (unsigned long)Log_HeapFreeKb());
    sMusicFailed = true;
    return true;
}

static void StartStaged(void)           // everything is in: the load is only hand-overs now
{
    u32 mod = (u32)sPendMod;
#ifdef DEBUG_UIPERF
    sSyncReads = 0;
    u32 t0 = cpuGetTiming();
#endif
    bool failed = mmLoad(mod) != 0;     // (anything not read in ahead, e.g. a sample freed meanwhile, is read here)
#ifdef DEBUG_UIPERF
    Log("music %lu staged: %u frames, max %lu us a frame, load %lu us, %u read in the load, open max %lu us", (unsigned long)mod,
        gMusicStageFrames, (unsigned long)sStageMaxUs, (unsigned long)((cpuGetTiming() - t0) * 1000ull / 33514),
        sSyncReads, (unsigned long)sOpenUs);
#endif
    StageDrop();
    RoomFree();
    if (failed && NoSong(mod))
        return;
    Log("music %lu loaded (%u frames), heap free %lu KB, largest block %lu KB", (unsigned long)mod, gMusicStageFrames,
        (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());
    Sfx_LogHeld();
    mmStart(mod, MM_PLAY_LOOP);
    mmSetModuleVolume(0);               // (music.c sets the fade-in's volume this same frame)
    sMusic = (s32)mod;
}

// the ARM7's sound side stopped playing (music.c saw the song stand still): its mixer, channels, tempo and
// volumes put back as at the start, and the song begun again. Nothing is loaded or freed.
u16 gSoundRepairs;
void Sound_Repair(void)
{
    if (!sReady)
        return;
    mmSelectMode(MM_MODE_A);
    mmUnlockChannels(0xFFFF);
    mmSetModuleTempo(1024);
    mmSetModulePitch(1024);
    mmSetEffectsVolume(kLevelVol[gSfxLevel]);
    if (sMusic >= 0) {
        mmStart((mm_word)sMusic, MM_PLAY_LOOP);
        mmSetModuleVolume(Sound_MusicVolume());
    }
    gSoundRepairs++;
    Log("sound: the song stood still, sound side reset (%u)", gSoundRepairs);
}

static void StageFail(void)             // a read or an allocation failed: mmLoad does it all, as before
{
    StageFree();
    RoomFree();
    StartStaged();
}

static void StageTick(void)
{
    if (sPendMod < 0)
        return;
#ifdef DEBUG_UIPERF
    if (!gMusicStageFrames)
        sStageMaxUs = 0;
    u32 t0 = cpuGetTiming();
#endif
    gMusicStageFrames++;
    u32 budget = SONG_STEP;
    while (budget && sStageAt < sStageN) {
        Staged *s = &sStage[sStageAt];
        if (!s->buf) {
            if (!BankEntry(s->song ? s->id + sBankSamples : s->id, &s->off, &s->size) ||
                (!(s->buf = malloc(s->size)) && !(Sfx_MakeRoom(s->size + 32) && (s->buf = malloc(s->size))))) {
                StageFail();
                return;
            }
            s->done = 0;
        }
        u32 n = s->size - s->done;
        if (n > budget)
            n = budget;
        if (fseek(sBank, s->off + s->done, SEEK_SET) || fread(s->buf + s->done, 1, n, sBank) != n) {
            StageFail();
            return;
        }
        s->done += n;
        budget -= n;
        if (s->done < s->size)
            break;
        DC_FlushRange(s->buf, s->size);
        if (s->song) {                  // the song is in: the samples it uses that aren't in RAM come next
            mm_mas_head *h = (mm_mas_head *)(s->buf + sizeof(mm_mas_prefix));
            mm_word *st = &h->tables[h->instr_count];
            for (u32 i = 0; i < h->sampl_count; i++) {
                u32 id = ((mm_mas_sample_info *)(st[i] + (mm_word)h))->msl_id;
                if (id != 0xFFFF && !mmSampleBank[id] && !StageAdd(false, id))
                    break;              // (more than STAGE_MAX: mmLoad reads the rest itself)
            }
        }
        sStageAt++;
    }
#ifdef DEBUG_UIPERF
    u32 us = (u32)((cpuGetTiming() - t0) * 1000ull / 33514);
    if (us > sStageMaxUs)
        sStageMaxUs = us;
#endif
    if (sStageAt >= sStageN)
        StartStaged();
}


void Sound_MusicPlay(u32 modId)
{
    if (!sReady || (s32)modId == sMusic)
        return;
    Sound_MusicStop();
    if (mmLoad(modId) && NoSong(modId))
        return;
    Log("music %lu loaded, heap free %lu KB, largest block %lu KB", (unsigned long)modId, (unsigned long)Log_HeapFreeKb(),
        (unsigned long)Log_HeapLargestKb());   // (the DS-mix pass's bigger samples)
    mmStart(modId, MM_PLAY_LOOP);
    mmSetModuleVolume(Sound_MusicVolume());
    sMusic = (s32)modId;
}

void Sound_MusicQueue(u32 modId)
{
    if (!sReady || (s32)modId == sMusic || (s32)modId == sPendMod)
        return;
    Sound_MusicStop();                  // (the old module goes first, as before: the heap never holds two)
    if (!sBankOk || !BankUse()) {
        Sound_MusicPlay(modId);
        return;
    }
    sPendMod = (s32)modId;
    gMusicStageFrames = 0;
    if (!StageAdd(true, modId))
        StageFail();
}

bool Sound_MusicPending(void) { return sPendMod >= 0; }

s32 Sound_MusicNow(void) { return sPendMod >= 0 ? sPendMod : sMusic; }

void Sound_MusicStop(void)
{
    StageDrop();                        // (a song still being read in is dropped)
    if (sMusic < 0)
        return;
    mmStop();
    mmUnload((mm_word)sMusic);
    sMusic = -1;
}
