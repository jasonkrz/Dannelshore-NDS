// The story films. film/<name>.flm (tools/pack_films.py
// has the format; tools/film_decode.py is the reference decoder) plays on the top screen (its lines drawn in), the bottom screen black.
//
// It takes the main engine's BG bank (A) as a double-buffered 8-bit bitmap, the way the title intro does: each frame is
// unpacked (deflate, inflate.c), then built in the hidden half from the shown one (blocks kept, moved or new) and the
// halves flip in the vertical blank. The sound is IMA ADPCM, streamed by maxmod and pacing the picture.
// Afterwards the world is put back the way a map change puts it (Film_RunPending: the game is saved first).
#include "film.h"
#include "folk.h"
#include "quest.h"
#include "gen/assets.h"
#include "inflate.h"
#include "patch.h"
#include "log.h"
#include "music.h"
#include "voice.h"
#include "ui_common.h"
#include "ui_trans.h"
#include "save.h"
#include "scene.h"
#include "gfx.h"
#include "level.h"
#include "mob.h"
#include "player.h"
#include "sfx.h"
#include "game.h"
#include "worlddrop.h"
#include <maxmod9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FW 256
#define FH 192
#define FL_KEY 1
#define FL_PAL 2
#define FL_REMAP 4
#define MAX_PIECES 32                           // (FLM2; tools/pack_films.py splice)
#define OUT_CAP (512 + 256 + FW * FH + 1024)

// ---- the sound: IMA ADPCM in 1024-sample blocks of 516 bytes --------------------------------------------------
static const u16 kSteps[89] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60,
    66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
    4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767 };
static const s8 kIdx[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

static FILE *sAudF;
static u32 sAudRate, sAudTotal, sAudDone;       // samples in all; samples handed to maxmod
static s16 sBlk[1024];                          // the block being played
static u32 sBlkAt = 1024;                       // next sample in it (1024: read the next block)
static volatile u32 sTicks;
static u32 sAudT0;
static bool sAud;
static u32 sAudSkip;                            // samples the sound left out to catch up with the clock

static void Tick(void) { sTicks++; }

static bool NextBlock(void)
{
    u8 b[516];
    if (fread(b, 1, sizeof b, sAudF) != sizeof b)
        return false;
    s32 pred = (s16)(b[0] | b[1] << 8);
    int idx = b[2] > 88 ? 88 : b[2];
    sBlk[0] = (s16)pred;
    for (int i = 0; i < 512; i++) {
        for (int h = 0; h < 2; h++) {
            if (i == 511 && h == 1)
                break;                          // (1023 coded samples after the header's)
            int code = h ? b[4 + i] >> 4 : b[4 + i] & 15;
            int step = kSteps[idx], diff = step >> 3;
            if (code & 4) diff += step;
            if (code & 2) diff += step >> 1;
            if (code & 1) diff += step >> 2;
            pred += code & 8 ? -diff : diff;
            pred = pred < -32768 ? -32768 : pred > 32767 ? 32767 : pred;
            idx += kIdx[code & 7];
            idx = idx < 0 ? 0 : idx > 88 ? 88 : idx;
            sBlk[1 + i * 2 + h] = (s16)pred;
        }
    }
    sBlkAt = 0;
    return true;
}

static mm_word AudFill(mm_word length, mm_addr dest, mm_stream_formats format)
{
    (void)format;
    s16 *d = dest;
    // fell behind the clock (a slow unpack)? skip whole blocks to where the sound should be
    u32 expect = (u32)((u64)(sTicks - sAudT0) * sAudRate * 10000u / 598261u);
    while (expect > sAudDone + sAudRate / 4 && sAudDone + 1024 < sAudTotal) {
        if (fseek(sAudF, 516, SEEK_CUR))
            break;
        sAudDone += 1024;
        sAudSkip += 1024;
        sBlkAt = 1024;
    }
    for (u32 i = 0; i < length; i++) {
        if (sBlkAt >= 1024 && (sAudDone >= sAudTotal || !NextBlock())) {
            d[i] = 0;
            continue;
        }
        d[i] = sBlk[sBlkAt++];
        sAudDone++;
    }
    return length;
}

static bool AudOpen(const char *path, u32 rate, u32 total, u32 off)
{
    if (!gMusicLevel || !rate || !total)
        return false;
    sAudF = fopen(path, "rb");
    if (!sAudF)
        return false;
    fseek(sAudF, (long)off, SEEK_SET);
    sAudRate = rate;
    sAudTotal = total;
    sAudDone = 0;
    sAudSkip = 0;
    sBlkAt = 1024;
    sAudT0 = sTicks;
    mm_stream s = {
        .sampling_rate = rate, .buffer_length = 8192, .callback = AudFill,
        .format = MM_STREAM_16BIT_MONO, .timer = MM_TIMER2, .manual = true,
    };
    mmStreamOpen(&s);
    mmStreamVolume((u8)(Sound_MusicVolume() * 127u / 1024u));
    return true;
}

static void AudClose(void)
{
    mmStreamClose();
    if (sAudF)
        fclose(sAudF);
    sAudF = NULL;
}

// ---- the picture --------------------------------------------------------------------------------------------
static inline u32 Pack4(const u8 *s, const u8 *m)
{
    if (m)
        return m[s[0]] | m[s[1]] << 8 | m[s[2]] << 16 | (u32)m[s[3]] << 24;
    return s[0] | s[1] << 8 | s[2] << 16 | (u32)s[3] << 24;
}

// one frame into `back` from `front` (VRAM takes 16/32-bit writes only: rows are written as two words)
ITCM_CODE ARM_CODE static bool Apply(u8 flags, const u8 *d, u32 n, const u8 *front, u32 *back)
{
    const u8 *remap = NULL;
    if (flags & FL_PAL)
        d += 512, n -= 512;
    if (flags & FL_REMAP)
        remap = d, d += 256, n -= 256;
    if (flags & FL_KEY) {
        if (n < FW * FH)
            return false;
        for (u32 i = 0; i < FW * FH / 4; i++, d += 4)
            back[i] = Pack4(d, NULL);
        return true;
    }
    if (n < 768)
        return false;
    const u8 *modes = d, *vec = d + 768;
    u32 nv = 0;
    for (u32 i = 0; i < 768; i++)
        nv += modes[i] == 1;
    const u8 *news = vec + nv, *end = d + n;
    for (u32 b = 0; b < 768; b++) {
        u32 y0 = (b >> 5) << 3, x0 = (b & 31) << 3;
        u32 *o = back + (y0 * FW + x0) / 4;
        u8 m = modes[b];
        if (m == 2) {
            if (news + 64 > end)
                return false;
            for (u32 r = 0; r < 8; r++, o += FW / 4, news += 8) {
                o[0] = Pack4(news, NULL);
                o[1] = Pack4(news + 4, NULL);
            }
            continue;
        }
        int dy = 0, dx = 0;
        if (m == 1) {
            u8 v = *vec++;
            dy = (v >> 4) - 8;
            dx = (v & 15) - 8;
        }
        const u8 *s = front + (s32)((y0 + dy) * FW + x0 + dx);
        if (!remap && !dx) {                    // whole words
            const u32 *sw = (const u32 *)s;
            for (u32 r = 0; r < 8; r++, o += FW / 4, sw += FW / 4) {
                o[0] = sw[0];
                o[1] = sw[1];
            }
        } else {
            for (u32 r = 0; r < 8; r++, o += FW / 4, s += FW) {
                o[0] = Pack4(s, remap);
                o[1] = Pack4(s + 4, remap);
            }
        }
    }
    return news == end;
}

static u32 Rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u16 Rd16(const u8 *p) { return p[0] | p[1] << 8; }

static void Fade(int from, int to, int frames)
{
    for (int f = 0; f <= frames; f++) {
        setBrightness(1, from + (to - from) * f / frames);     // the top screen (the bottom one stays black)
        swiWaitForVBlank();
        if (sAud)
            mmStreamUpdate();
    }
}

// the title's loop: FLM1 with its first frame a whole picture (tools/intro/pack_intro_film.py loop)
static struct { FILE *f; u8 *in, *out; u32 cap, frames, fps, at; } sLoop;

void FilmLoop_Close(void)
{
    if (sLoop.f)
        fclose(sLoop.f);
    free(sLoop.in), free(sLoop.out);
    memset(&sLoop, 0, sizeof sLoop);
}

bool FilmLoop_Open(const char *path)
{
    u8 h[32];
    memset(&sLoop, 0, sizeof sLoop);
    sLoop.f = fopen(Patch_Path(path), "rb");
    if (!sLoop.f)
        return false;
    sLoop.cap = 28 * 1024;
    sLoop.out = malloc(OUT_CAP), sLoop.in = malloc(sLoop.cap);
    if (!sLoop.out || !sLoop.in || fread(h, 1, 32, sLoop.f) != 32 || memcmp(h, "FLM1", 4) || Rd16(h + 4) != FW || Rd16(h + 6) != FH || !Rd16(h + 8)) {
        FilmLoop_Close();
        return false;
    }
    sLoop.frames = Rd16(h + 8), sLoop.fps = Rd16(h + 10) ? Rd16(h + 10) : 15;
    return true;
}

u32 FilmLoop_Fps(void) { return sLoop.fps; }

bool FilmLoop_Next(const u8 *front, u8 *back, u16 *pal)
{
    u8 w[4];
    if (sLoop.at == sLoop.frames) {
        fseek(sLoop.f, 32, SEEK_SET);
        sLoop.at = 0;
    }
    sLoop.at++;
    if (fread(w, 1, 4, sLoop.f) != 4)
        return false;
    u32 len = Rd32(w) & 0xFFFFFF;
    if (len > sLoop.cap) {
        free(sLoop.in);
        sLoop.cap = (len + 4095) & ~4095u;
        sLoop.in = malloc(sLoop.cap);
        if (!sLoop.in)
            sLoop.cap = 0;
    }
    s32 n = -1;
    if (sLoop.cap && fread(sLoop.in, 1, len, sLoop.f) == len)
        n = Inflate(sLoop.in, len, sLoop.out, OUT_CAP);
    if (n < 0 || !Apply(w[3], sLoop.out, (u32)n, front, (u32 *)back)) {
        sLoop.at = sLoop.frames;                        // (a bad read: start over from the whole picture)
        return false;
    }
    if (!(w[3] & FL_PAL))
        return false;
    memcpy(pal, sLoop.out, 512);
    return true;
}

bool Film_Play(const char *name)
{
    char path[48];
    snprintf(path, sizeof path, "film/%s.flm", name);
    return Film_PlayFile(path, KEY_START);
}

bool Film_PlayFile(const char *name, u32 skip)
{
    const char *full = Patch_Path(name);
    FILE *f = fopen(full, "rb");
    if (!f) {
        Log("film %s: no file", name);
        return false;
    }
    u8 h[32];
    if (fread(h, 1, 32, f) != 32 || memcmp(h, "FLM", 3) || (h[3] != '1' && h[3] != '2') || Rd16(h + 4) != FW || Rd16(h + 6) != FH) {
        fclose(f);
        Log("film %s: bad header", name);
        return false;
    }
    // FLM2: a choice cut. It borrows its base film's frames where the picture is the same (tools/pack_films.py)
    FILE *fb = NULL;
    u8 piece[MAX_PIECES][8];
    u32 pieces = h[3] == '2' ? Rd16(h + 30) : 0;
    if (h[3] == '2') {
        u8 bn[12 + 32], bh[32];
        char bp[64];
        bool ok = pieces && pieces <= MAX_PIECES && fread(bn, 1, sizeof bn, f) == sizeof bn
                  && fread(piece, 8, pieces, f) == pieces && !bn[11];
        if (ok) {
            snprintf(bp, sizeof bp, "film/%s.flm", (const char *)bn);
            fb = fopen(Patch_Path(bp), "rb");
            ok = fb && fread(bh, 1, 32, fb) == 32 && !memcmp(bh, bn + 12, 32);
        }
        if (!ok) {
            if (fb)
                fclose(fb);
            fclose(f);
            Log("film %s: its base film is missing or another version", name);
            return false;
        }
    }
    u32 frames = Rd16(h + 8), fps = Rd16(h + 10) ? Rd16(h + 10) : 20;
    u32 aRate = Rd32(h + 12), aTotal = Rd32(h + 16), aOff = Rd32(h + 20);   // (+24: the lines, for the Journal)

    Music_Evict();                                      // (its ~260 KB, and silence under the film)
    Voice_End();                                        // the last speaker's syllables too (~22 KB)
    // the big one first: the Boneyard's largest free block is 69 KB, and the other way round it no longer fitted
    // (film 6 was passed over there: "no memory"). Packed frames are up to 27 KB; a bigger one grows it below.
    u32 inCap = 28 * 1024;
    u8 *out = malloc(OUT_CAP), *in = malloc(inCap);
    if (!in || !out) {
        Log("film %s: no memory (heap free %lu KB)", name, (unsigned long)Log_HeapFreeKb());
        free(in), free(out), fclose(f);
        if (fb)
            fclose(fb);
        return false;
    }
    Log("film %s: %lu frames, heap free %lu KB", name, (unsigned long)frames, (unsigned long)Log_HeapFreeKb());

    // the top screen: black, then an 8-bit bitmap in bank A (the world's tiles: put back by Film_RunPending)
    if ((REG_MASTER_BRIGHT & 0x1F) < 16)                // a scene that faded out already: it lit up again for a moment
        Fade(0, -16, 12);
    u32 dispcnt = REG_DISPCNT;
    u16 bgcnt[4] = { REG_BG0CNT, REG_BG1CNT, REG_BG2CNT, REG_BG3CNT }, bld = REG_BLDCNT, alpha = REG_BLDALPHA;
    oamClear(&oamMain, 0, 128);
    oamUpdate(&oamMain);
    videoSetMode(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    REG_BLDCNT = 0;
    REG_BG3CNT = BG_BMP8_256x256 | BG_BMP_BASE(0) | BG_PRIORITY(0);
    REG_BG3PA = 256; REG_BG3PB = 0; REG_BG3PC = 0; REG_BG3PD = 256;
    REG_BG3X = 0; REG_BG3Y = 0;
    dmaFillWords(0, BG_GFX, 128 * 1024);
    int back = 1;
    // (the lines
    // are in the picture, tools/film/post.py ds_frame)
    for (int v = 0; v >= -16; v -= 2) {
        setBrightness(2, v);
        swiWaitForVBlank();
    }

    sTicks = 0;
    irqSet(IRQ_VBLANK, Tick);
    irqEnable(IRQ_VBLANK);
    sAud = AudOpen(full, aRate, aTotal, aOff);
    u32 slowest = 0, total = 0;
    // for the log: how late the pictures come up against the sound's own position, and both at four moments
    u32 lateN = 0, lateMax = 0, lateAt = 0;
    u32 mark[4] = { 20 * fps, frames / 2, frames > 40 ? frames - 40 : 0, 2 * fps }, seen[4][5] = { 0 };
    bool skipped = false;
    u32 early = 0;                                      // keys pressed while the first picture fades in
    u16 pal[256];
    FILE *src = f;
    u32 pc = 0, left = 0;
    for (u32 i = 0; i < frames; i++) {
        u8 w[4];
        if (pieces && !left) {                          // the next piece: its own frames, or the base film's
            if (pc == pieces)
                break;
            u32 at = Rd32(piece[pc]);
            left = Rd32(piece[pc] + 4);
            pc++;
            src = at >> 31 ? fb : f;
            if (!left || fseek(src, (long)(at & 0x7FFFFFFF), SEEK_SET))
                break;
        }
        if (pieces)
            left--;
        if (fread(w, 1, 4, src) != 4)
            break;
        u32 len = Rd32(w) & 0xFFFFFF, flags = w[3];
        if (len > inCap) {
            free(in);
            inCap = (len + 4095) & ~4095u;
            in = malloc(inCap);
            if (!in)
                break;
        }
        if (fread(in, 1, len, src) != len)
            break;
        u32 t0 = cpuGetTiming();
        s32 n = Inflate(in, len, out, OUT_CAP);
        u8 *bk = (u8 *)BG_GFX + back * 64 * 1024, *fr = (u8 *)BG_GFX + (back ^ 1) * 64 * 1024;
        if (n < 0 || !Apply((u8)flags, out, (u32)n, fr, (u32 *)bk)) {
            Log("film %s: frame %lu is bad", name, (unsigned long)i);
            break;
        }
        if (flags & FL_PAL)
            memcpy(pal, out, 512);                      // (pal is on the stack, in DTCM: no DMA from it)
        u32 dt = cpuGetTiming() - t0;
        total += dt;
        if (dt > slowest)
            slowest = dt;
        u32 due = sAud ? (u32)((u64)i * aRate / fps) : 0;
        do {                                            // until this frame's moment (at least one vblank)
            swiWaitForVBlank();
            if (sAud)
                mmStreamUpdate();
        } while (sAud ? mmStreamGetPosition() < due : sTicks < (60 / fps) * i);
        if (sAud) {
            u32 pos = mmStreamGetPosition(), ms = (u32)((u64)(pos - due) * 1000 / aRate);
            if (ms >= 1000 / fps)
                lateN++;
            if (ms > lateMax)
                lateMax = ms, lateAt = i;
            for (int k = 0; k < 4; k++)
                if (i == mark[k]) {
                    u32 v[5] = { (u32)((u64)due * 1000 / aRate), (u32)((u64)pos * 1000 / aRate), (u32)((u64)sTicks * 10000000u / 598261u), sAudSkip, lateN };
                    memcpy(seen[k], v, sizeof v);
                }
        }
        if (flags & FL_PAL)
            for (int c = 0; c < 256; c++)
                BG_PALETTE[c] = pal[c];
        REG_BG3CNT = BG_BMP8_256x256 | BG_BMP_BASE(back * 4) | BG_PRIORITY(0);
        back ^= 1;
        if (i == 0)
            for (int b = 0; b <= 10; b++) {
                setBrightness(1, -16 + 16 * b / 10);
                swiWaitForVBlank();
                if (sAud)
                    mmStreamUpdate();
                scanKeys();
                early |= keysDown();
            }
        scanKeys();
        if ((early | keysDown()) & skip) {
            skipped = true;
            break;
        }
    }
    Fade(0, -16, 16);
    if (sAud)
        AudClose();
    sAud = false;
    irqSet(IRQ_VBLANK, NULL);
    fclose(f);
    if (fb)
        fclose(fb);
    free(in), free(out);
    Music_FilmOver();
    dmaFillWords(0, BG_GFX, 128 * 1024);                // (the world's VRAM is rebuilt from nothing)
    REG_DISPCNT = dispcnt;
    REG_BG0CNT = bgcnt[0], REG_BG1CNT = bgcnt[1], REG_BG2CNT = bgcnt[2], REG_BG3CNT = bgcnt[3];
    REG_BLDCNT = bld, REG_BLDALPHA = alpha;
    if (aRate && lateAt + lateN + seen[3][1]) {
        for (int k = 3; k != 2; k = (k + 1) & 3)        // 2 s, 20 s, the middle
            Log("film %s: picture %lu due %lu ms, sound at %lu ms, clock %lu ms, sound left out %lu, late so far %lu", name, (unsigned long)mark[k],
                (unsigned long)seen[k][0], (unsigned long)seen[k][1], (unsigned long)seen[k][2], (unsigned long)seen[k][3], (unsigned long)seen[k][4]);
        Log("film %s: picture %lu due %lu ms, sound at %lu ms, clock %lu ms, sound left out %lu, late so far %lu", name, (unsigned long)mark[2],
            (unsigned long)seen[2][0], (unsigned long)seen[2][1], (unsigned long)seen[2][2], (unsigned long)seen[2][3], (unsigned long)seen[2][4]);
        Log("film %s: %lu pictures a whole picture late or more, most %lu ms (picture %lu)", name, (unsigned long)lateN, (unsigned long)lateMax, (unsigned long)lateAt);
    }
    // cpuGetTiming counts at 33.514 MHz
    Log("film %s: %s, unpack %lu ms a frame on average, slowest %lu ms", name, skipped ? "skipped" : "played",
        (unsigned long)(frames ? total / frames / 33514 : 0), (unsigned long)(slowest / 33514));
    return true;
}

// ---- the Journal's Story tab (content/films.json) ---------------------------------------------------------
bool Film_Unlocked(int i)
{
    if (i < 0 || i >= FILM_COUNT)
        return false;
    const FilmDef *f = &gFilms[i];
    u8 st = gQuest.state[f->quest];
    bool ok = f->when == 0 ? st != QS_NONE : f->when == 1 ? Quest_BossDone(f->quest) : st == QS_DONE;
    if (!ok || (f->flagIf != 0xFF && !Quest_Flag(f->flagIf)))
        return false;
    for (int k = 0; k < 2; k++)
        if (f->flagNot[k] != 0xFF && Quest_Flag(f->flagNot[k]))
            return false;
    return true;
}

// ---- in the game --------------------------------------------------------------------------------------------
static char sPending[24];

void Film_Request(const char *name)
{
    strncpy(sPending, name, sizeof sPending - 1);
    sPending[sizeof sPending - 1] = 0;
}

bool Film_Pending(void) { return sPending[0] != 0; }

void Film_RunPending(void)
{
    char name[24];
    strcpy(name, sPending);
    sPending[0] = 0;
    WorldAt at = Film_LeaveWorld();
    Log("film %s: heap free %lu KB", name, (unsigned long)Log_HeapFreeKb());
    cpuStartTiming(0);
    Film_Play(name);
    UiTrans_Irq();                      // the film took the vblank IRQ: without it the next page turn hung half-way
    cpuEndTiming();
    Film_BackToWorld(at);
}

// (shared with ui_ending.c) the game saved and the map out of memory; then the map again, as it was
WorldAt Film_LeaveWorld(void)
{
    WorldDrop_Clear();                                  // (a boss's drops still flying: into the bag, then the save)
    Save_Write();                                       // (save, play it, come back to the save)
    WorldAt at = { gPlayer.body.x, gPlayer.body.y, (u32)(gLevel.info - gLevels) };
    Folk_Leave();
    Level_Drop();                                       // room for its frames: in a big zone they didn't fit
                                                        // and the film was passed over. (The map is loaded again below.)
    // and its bosses' art, both bodies (the Abomination's are 135 KB: the ending had no room right after it died)
    for (int i = 0; i < BOSS_MAX; i++) {
        MobId sp = gLevel.info->bosses[i].species;
        const BossFightDef *bf = sp < MOB_SPECIES_COUNT ? Mob_BossFight(sp) : NULL;
        if (sp < MOB_SPECIES_COUNT)
            Gfx_DropMob(sp);
        if (bf && bf->becomes < MOB_SPECIES_COUNT)
            Gfx_DropMob(bf->becomes);
    }
    return at;
}

void Film_BackToWorld(WorldAt at)
{
    s32 x = at.x, y = at.y;
    Gfx_ResetMain();                                    // the world's BG layers and shared tiles
    Level_ForgetBackdrop();                             // (the same map's backdrop: sent again, not skipped)
    gMapCause = "film";
    Game_ChangeMap(at.level);                           // the map, back as you left it
    gPlayer.body.x = x;
    gPlayer.body.y = y;
    // the camera on the hero, not on the map's entrance; a cutscene's bars black again, not the map's sky
    gCamera.x = clamp_s32(FX_INT(x) - SCREEN_WIDTH / 2, 0, gLevel.pixelW - SCREEN_WIDTH);
    gCamera.y = clamp_s32(FX_INT(y) - 36 - SCREEN_HEIGHT / 2, 0, gLevel.pixelH - SCREEN_HEIGHT);
    if (Scene_BarsSky(BG_PALETTE[0]))
        BG_PALETTE[0] = 0;
    Ui_HeaderDirty();
    if (!Ui_CurrentPage())
        Ui_GoHome();                                    // (a scene's page draws its next step itself)
    setBrightness(3, 0);
}
