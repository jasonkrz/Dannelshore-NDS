#include "asset.h"
#include "music.h"
#include "sfx.h"
#include "voice.h"
#include "log.h"
#include "gen/assets.h"
#include "watchdog.h"
#include <filesystem.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "prof.h"
#include "patch.h"
#include "testmode.h"
#include "feel.h"

// the last load that found no block: Asset_Fail names it "not enough memory", not "missing or corrupt"
static char sNoMemPath[48];
static u32 sNoMemKb;
static void NoMem(const char *path, u32 bytes)
{
    strncpy(sNoMemPath, path, sizeof sNoMemPath - 1);
    sNoMemPath[sizeof sNoMemPath - 1] = 0;
    sNoMemKb = (bytes + 1023) / 1024;
}
void Asset_NoMem(const char *path, u32 bytes) { NoMem(path, bytes); }

// every load's block: on a miss, the music module gives its room back (Music_Evict) and it tries once more
static bool sKeepSong;
void Asset_KeepSong(bool on) { sKeepSong = on; }

void *Asset_Alloc(u32 n)
{
    void *p = memalign(4, (n + 3) & ~3u);
    if (!p && Sfx_MakeRoom(n + 32))                     // silent cast sounds first: the next cast reads its own again
        p = memalign(4, (n + 3) & ~3u);
    if (!p && !sKeepSong && Music_EvictHold()) {
        if (gTest.on)
            Log("test: the song went for a block of %lu B", (unsigned long)n);
        p = memalign(4, (n + 3) & ~3u);
    }
    if (!p && Voice_GiveBack())                         // last: a silent line rather than a stopped game
        p = memalign(4, (n + 3) & ~3u);
    return p;
}

bool Asset_Fits(u32 n)
{
    void *volatile p = malloc(n);                       // (volatile: the compiler may drop a malloc nobody reads)
    free(p);
    return p != NULL;
}

u32 Asset_RawSize(const char *path)
{
    FILE *f = fopen(Patch_Path(path), "rb");
    if (!f)
        return 0;
    u8 h4[4];
    u32 header = fread(h4, 1, 4, f) == 4 ? h4[0] | (h4[1] << 8) | (h4[2] << 16) | ((u32)h4[3] << 24) : 0;
    fclose(f);
    return (header & 0xFF) == 0x10 ? header >> 8 : 0;
}

#ifdef DEBUG_PROF                       // map-change profile: where Asset_Load's time goes (prof.c)
#define ASSET_T0()     u32 t_ = Prof_Now()
#define ASSET_LAP(i)   do { u32 n_ = Prof_Now(); gProfAsset[i] += n_ - t_; t_ = n_; } while (0)
#else
#define ASSET_T0()     ((void)0)
#define ASSET_LAP(i)   ((void)0)
#endif

// LZ77 (type 0x10, the BIOS format pack_assets.py writes) unpacked by ARM code in ITCM (engine lane).
// The BIOS routine (swiDecompressLZSSWram) was half of a map change: ~30 of 64 ms unpacking the map, its backdrop
// and the monster sheets (DEBUG_PROF in melonDS). Same output byte for byte: build with -DDEBUG_LZ_CHECK to unpack
// every asset both ways and toast any difference.
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static void UnLz77(const u8 *src, u8 *dst)
{
    u32 size = (src[0] | src[1] << 8 | src[2] << 16 | (u32)src[3] << 24) >> 8;
    u8 *end = dst + size;
    src += 4;
    while (dst < end) {
        u32 flags = *src++;
        if (flags == 0 && end - dst >= 8) {     // eight plain bytes (common in packed tile art)
            dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = src[3];
            dst[4] = src[4]; dst[5] = src[5]; dst[6] = src[6]; dst[7] = src[7];
            dst += 8;
            src += 8;
            continue;
        }
        for (int i = 0; i < 8 && dst < end; i++, flags <<= 1) {
            if (flags & 0x80) {                 // a run: 4 bits length - 3, 12 bits distance - 1
                u32 b0 = src[0], b1 = src[1];
                src += 2;
                u32 len = (b0 >> 4) + 3;
                const u8 *from = dst - (((b0 & 0xF) << 8 | b1) + 1);
                if (len > (u32)(end - dst))
                    len = (u32)(end - dst);
                while (len--)                   // byte by byte: a run may overlap what it writes
                    *dst++ = *from++;
            } else {
                *dst++ = *src++;
            }
        }
    }
}

void Asset_UnLz77(const void *src, void *dst) { UnLz77(src, dst); }

// (perf) resumable: the state is an AssetLz, so an area effect unpacks a frame a game frame (areafx.c).
// From z->dst on until `until` (or the end), reading the file through z->win. False: the file ran out.
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static bool LzRun(AssetLz *z, const u8 *until)
{
    u8 *dst = z->dst, *end = z->end, *win = z->win;
    u32 have = z->have, pos = z->pos;
    bool eof = z->eof, ok = true;
    if (until > end)
        until = end;
    while (dst < until) {
        if (have - pos < 17 && !eof) {
            u32 keep = have - pos;
            for (u32 i = 0; i < keep; i++)
                win[i] = win[pos + i];
            have = keep;
            pos = 0;
            size_t n = fread(win + have, 1, ASSET_LZ_WIN - have, z->f);
            have += (u32)n;
            eof = n == 0;
        }
        if (pos >= have) {
            ok = false;                         // the file ran out
            break;
        }
        const u8 *src = win + pos;
        const u8 *lim = win + have;
        u32 flags = *src++;
        if (flags == 0 && end - dst >= 8 && lim - src >= 8) {
            dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = src[3];
            dst[4] = src[4]; dst[5] = src[5]; dst[6] = src[6]; dst[7] = src[7];
            dst += 8;
            src += 8;
        } else {
            for (int i = 0; i < 8 && dst < end; i++, flags <<= 1) {
                if (flags & 0x80) {
                    if (lim - src < 2) {
                        ok = false;
                        break;
                    }
                    u32 b0 = src[0], b1 = src[1];
                    src += 2;
                    u32 len = (b0 >> 4) + 3;
                    const u8 *from = dst - (((b0 & 0xF) << 8 | b1) + 1);
                    if (len > (u32)(end - dst))
                        len = (u32)(end - dst);
                    while (len--)
                        *dst++ = *from++;
                } else {
                    if (src >= lim) {
                        ok = false;
                        break;
                    }
                    *dst++ = *src++;
                }
            }
            if (!ok)
                break;
        }
        pos = (u32)(src - win);
    }
    z->dst = dst;
    z->have = have;
    z->pos = pos;
    z->eof = eof;
    return ok;
}

#ifndef DEBUG_LZ_CHECK
// (memory) the same unpacking straight from the file through a 4 KB window: a load needs the unpacked
// block and nothing else, where it used to hold the whole packed copy beside it (a world boss's 18 KB sheet + 16 KB
// panel backdrop + its song in one moment ran a full field out of heap). A flag group is at most 17 bytes, so the
// window is topped up whenever fewer than that are left.
static u8 sLzWin[ASSET_LZ_WIN] __attribute__((aligned(4)));
static bool UnLz77File(FILE *f, u8 *dst, u32 size)
{
    AssetLz z = { .f = f, .win = sLzWin, .dst = dst, .end = dst + size };
    return LzRun(&z, z.end);
}
#endif

#define LZS_RING  4096                              // the farthest an LZ77 copy reaches back
#define LZS_PIECE 512                               // (divides the ring: a piece is never split)
bool Asset_LzStream(const char *path, AssetLzPiece cb, void *ctx)
{
    gFrameHeavy = true;
    FILE *f = fopen(Patch_Path(path), "rb");
    if (!f)
        return false;
    u8 h4[4];
    u32 header = fread(h4, 1, 4, f) == 4 ? h4[0] | (h4[1] << 8) | (h4[2] << 16) | ((u32)h4[3] << 24) : 0;
    u8 *ring = (header & 0xFF) == 0x10 ? Asset_Alloc(LZS_RING) : NULL;
    if (!ring) {
        if ((header & 0xFF) == 0x10)
            NoMem(path, LZS_RING);
        fclose(f);
        return false;
    }
    u32 size = header >> 8, out = 0, have = 0, pos = 0;
    u8 in[256];
    bool ok = true;
#define LZS_GET(v) do { if (pos >= have) { have = (u32)fread(in, 1, sizeof in, f); pos = 0;                        \
                         if (!have) { ok = false; break; } } (v) = in[pos++]; } while (0)
#define LZS_PUT(c) do { ring[out & (LZS_RING - 1)] = (u8)(c); out++;                                          \
                         if (!(out & (LZS_PIECE - 1)))                                                      \
                             cb(ctx, ring + ((out - LZS_PIECE) & (LZS_RING - 1)), LZS_PIECE, out - LZS_PIECE); } while (0)
    while (ok && out < size) {
        u32 flags = 0;
        LZS_GET(flags);
        for (int i = 0; ok && i < 8 && out < size; i++, flags <<= 1) {
            if (flags & 0x80) {
                u32 b0 = 0, b1 = 0;
                LZS_GET(b0);
                if (!ok)
                    break;
                LZS_GET(b1);
                if (!ok)
                    break;
                u32 len = (b0 >> 4) + 3, dist = ((b0 & 0xF) << 8 | b1) + 1;
                while (len-- && out < size) {
                    u8 c = ring[(out - dist) & (LZS_RING - 1)];
                    LZS_PUT(c);
                }
            } else {
                u32 c = 0;
                LZS_GET(c);
                if (!ok)
                    break;
                LZS_PUT(c);
            }
        }
    }
    if (ok && (out & (LZS_PIECE - 1)))               // the short last piece
        cb(ctx, ring + ((out & ~(u32)(LZS_PIECE - 1)) & (LZS_RING - 1)), out & (LZS_PIECE - 1), out & ~(u32)(LZS_PIECE - 1));
#undef LZS_GET
#undef LZS_PUT
    free(ring);
    fclose(f);
    if (!ok)
        Log("short or corrupt LZ77 file: %s", path);
    return ok;
}

void *Asset_LzOpen(AssetLz *z, const char *path, u32 *rawSize)
{
    memset(z, 0, sizeof *z);
    gFrameHeavy = true;                             // (as Asset_Load)
    FILE *f = fopen(Patch_Path(path), "rb");
    if (!f)
        return NULL;
    u8 h4[4];
    u32 header = fread(h4, 1, 4, f) == 4 ? h4[0] | (h4[1] << 8) | (h4[2] << 16) | ((u32)h4[3] << 24) : 0;
    u32 size = header >> 8;
    u8 *raw = (header & 0xFF) == 0x10 ? Asset_Alloc(size) : NULL;
    u8 *win = raw ? Asset_Alloc(ASSET_LZ_WIN) : NULL;
    if (!win) {
        if (raw)
            Log("no memory for %s (%lu KB), heap free %lu KB", path, (unsigned long)size / 1024,
                (unsigned long)Log_HeapFreeKb());
        if ((header & 0xFF) == 0x10)
            NoMem(path, raw ? ASSET_LZ_WIN : size);   // the block it could not get
        free(raw);
        fclose(f);
        return NULL;
    }
    *z = (AssetLz){ .f = f, .win = win, .raw = raw, .dst = raw, .end = raw + size };
    if (rawSize)
        *rawSize = size;
    return raw;
}

bool Asset_LzUpto(AssetLz *z, u32 upto)
{
    if (!z->f)
        return (u32)(z->dst - z->raw) >= upto;
    return LzRun(z, z->raw + upto) || (u32)(z->dst - z->raw) >= upto;
}

void Asset_LzClose(AssetLz *z)
{
    if (z->f)
        fclose(z->f);
    free(z->win);
    z->f = NULL;
    z->win = NULL;
}

// m: 4 KB of history, ASSET_TRICKLE bytes of output, 1 KB of input
#define TR_HIST 4096
#define TR_IN   1024
// a story boss's fight keeps this block by: with its song in RAM the heap had 20 KB in crumbs, the 7 KB weren't to be
// had, and each effect then asked for its 33 KB whole and put the song out
static u8 *sTrHold;
static bool sTrOut;                                     // someone reads through it
void Asset_TrickleHold(bool on)
{
    if (on && !sTrHold)
        sTrHold = memalign(4, TR_HIST + ASSET_TRICKLE + TR_IN), sTrOut = false;
    if (!on && !sTrOut) {
        free(sTrHold);
        sTrHold = NULL;
    }
}

static u8 *TrBlock(void)
{
    if (!sTrHold || sTrOut)
        return memalign(4, TR_HIST + ASSET_TRICKLE + TR_IN);
    sTrOut = true;
    return sTrHold;
}

bool Asset_TrickleOpen(AssetTrickle *t, const char *path, u32 *rawSize)
{
    memset(t, 0, sizeof *t);
    FILE *f = fopen(Patch_Path(path), "rb");
    u8 h[4];
    if (!f)
        return false;
    if (fread(h, 1, 4, f) != 4 || h[0] != 0x10 || !(t->m = TrBlock())) {
        fclose(f);
        return false;
    }
    t->f = f;
    t->left = h[1] | h[2] << 8 | (u32)h[3] << 16;
    if (rawSize)
        *rawSize = t->left;
    return true;
}

static int TrByte(AssetTrickle *t)
{
    u8 *in = t->m + TR_HIST + ASSET_TRICKLE;
    if (t->in == t->inN) {
        t->inN = (u16)fread(in, 1, TR_IN, t->f);
        t->in = 0;
        if (!t->inN)
            return -1;
    }
    return in[t->in++];
}

u8 *Asset_TrickleRead(AssetTrickle *t, u32 n)
{
    if (!t->f || n > ASSET_TRICKLE || n > t->left)
        return NULL;
    u8 *hist = t->m, *out = t->m + TR_HIST;
    for (u32 i = 0; i < n; i++) {
        int v;
        if (!t->run) {
            if (!t->bits) {
                if ((v = TrByte(t)) < 0)
                    return NULL;
                t->flags = (u8)v;
                t->bits = 8;
            }
            bool run = t->flags & 0x80;
            t->flags <<= 1;
            t->bits--;
            if (run) {
                int a = TrByte(t), b = TrByte(t);
                if (a < 0 || b < 0)
                    return NULL;
                t->run = (u16)((a >> 4) + 3);
                t->dist = (u16)(((a & 15) << 8 | b) + 1);
            }
        }
        if (t->run) {
            t->run--;
            v = hist[(t->at - t->dist) & (TR_HIST - 1)];
        } else if ((v = TrByte(t)) < 0)
            return NULL;
        out[i] = hist[t->at] = (u8)v;
        t->at = (t->at + 1) & (TR_HIST - 1);
    }
    t->left -= n;
    return out;
}

void Asset_TrickleClose(AssetTrickle *t)
{
    if (t->f)
        fclose(t->f);
    if (t->m && t->m == sTrHold)
        sTrOut = false;
    else
        free(t->m);
    memset(t, 0, sizeof *t);
}

#ifdef DEBUG_LZ_CHECK
#include "text.h"
#include "ui_common.h"
static void LzCheck(const u8 *packed, const u8 *raw, u32 rawSize, const char *path)
{
    u8 *bios = malloc(rawSize + 4);
    if (!bios)
        return;
    swiDecompressLZSSWram((void *)packed, bios);
    static u32 sChecked;
    if (memcmp(bios, raw, rawSize))
        Asset_Fail("LZ77 unpack differs from the BIOS", path);     // stops on the error screen
    if (++sChecked % 100 == 0) {
        char b[48];
        snprintf(b, sizeof b, "LZ check: %lu files, all match", (unsigned long)sChecked);
        Ui_ToastFor(b, TC_GREEN, 300);
    }
    free(bios);
}
#endif

bool Asset_Init(void)
{
    return nitroFSInit(NULL);
}

// the next Asset_Load's block is at least this big: a boss's first body leaves room for its second (gfx.c LoadMob)
static u32 sAtLeast;
void Asset_NextAtLeast(u32 n) { sAtLeast = n; }

void *Asset_Load(const char *path, u32 *outSize)
{
    u32 atLeast = sAtLeast;
    sAtLeast = 0;
    ASSET_T0();
    gFrameHeavy = true;                             // (perf) the bottom screen's refresh waits a frame (feel.h)
    FILE *f = fopen(Patch_Path(path), "rb");        // (the SD patch's copy when it has one: patch.h)
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSET_LAP(0);
    u8 h4[4];
    if (len < 4 || fread(h4, 1, 4, f) != 4) {
        fclose(f);
        return NULL;
    }
    // LZ77 header: u32 = 0x10 | (rawSize << 8)
    u32 header = h4[0] | (h4[1] << 8) | (h4[2] << 16) | ((u32)h4[3] << 24);
    if ((header & 0xFF) != 0x10) {
        fclose(f);
        return NULL;
    }
    u32 rawSize = header >> 8;
#ifndef DEBUG_LZ_CHECK
    u8 *raw = atLeast > rawSize ? Asset_Alloc(atLeast) : NULL;
    if (!raw)
        raw = Asset_Alloc(rawSize);
    if (!raw) {
        Log("no memory for %s (%lu KB), heap free %lu KB, largest block %lu KB", path, (unsigned long)rawSize / 1024,
            (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());
        NoMem(path, rawSize);
        fclose(f);
        return NULL;
    }
    ASSET_LAP(1);
    bool ok = UnLz77File(f, raw, rawSize);
    fclose(f);
    ASSET_LAP(2);
    if (!ok) {
        Log("short or corrupt LZ77 file: %s", path);
        free(raw);
        return NULL;
    }
#else
    // The long-lived block first, the packed scratch copy after it: freeing the scratch then gives the top
    // of the heap back instead of leaving a hole under every loaded asset.
    u8 *raw = Asset_Alloc(rawSize);
    u8 *packed = raw ? malloc(len) : NULL;
#ifdef DEBUG_UIPERF
    Perf_HeapSample();
#endif
    if (!packed || fread(packed + 4, 1, len - 4, f) != (size_t)(len - 4)) {
        if (!packed)
            Log("no memory for %s (%lu + %ld KB), heap free %lu KB", path, (unsigned long)rawSize / 1024, len / 1024,
                (unsigned long)Log_HeapFreeKb());
        free(packed);
        free(raw);
        fclose(f);
        return NULL;
    }
    fclose(f);
    ASSET_LAP(1);
    packed[0] = h4[0]; packed[1] = h4[1]; packed[2] = h4[2]; packed[3] = h4[3];
    // The decompressor runs on this CPU, through the same data cache as everything else, so no cache
    // maintenance is needed. (An invalidate here used to throw away dirty lines of a just-allocated block,
    // heap header included: silent on emulators, heap corruption waiting to happen on hardware.)
    UnLz77(packed, raw);
    ASSET_LAP(2);
#ifdef DEBUG_LZ_CHECK
    LzCheck(packed, raw, rawSize, path);
#endif
    free(packed);
#endif
    if (outSize)
        *outSize = rawSize;
    return raw;
}

// Two pixels a byte (ui/icons.raw, ui/icons_l.raw: even pixel in the low nibble) -> one byte per pixel.
void Asset_Unnibble(u8 *dst, const u8 *src, u32 px)
{
    for (u32 i = 0; i < px / 2; i++) {
        u8 v = src[i];                  // read first: src may be dst + px / 2 (unpacking in place)
        dst[2 * i] = v & 15;
        dst[2 * i + 1] = v >> 4;
    }
}

// One item icon (ICON_BYTES: u16 pal[16] + 16x16 px) read straight from the uncompressed ui/icons.raw:
// a seek and a 160-byte read instead of loading and unpacking the whole 240 KB atlas for one icon, which
// stalled the game for several frames every time a drop landed or the HUD's potion key changed. The file
// keeps two pixels a byte ("ICO2"); the cache holds them one a byte, as before.
#define ICON_CACHE 8
#define ICON_RAW_BYTES (32 + 256)                 // ICON_BYTES (data_types.h)
#define ICON_FILE_BYTES (32 + 128)
const u8 *Asset_Icon(u16 icon)
{
    static FILE *f;
    static struct { u16 icon; u8 used; u8 d[ICON_RAW_BYTES] __attribute__((aligned(4))); } c[ICON_CACHE];
    static u8 next;
    for (int i = 0; i < ICON_CACHE; i++)
        if (c[i].used && c[i].icon == icon)
            return c[i].d;
    if (!f)
        f = fopen(Patch_Path("ui/icons.raw"), "rb");            // stays open: one handle for the whole run
    if (!f)
        return NULL;
    int k = next;
    if (fseek(f, 8 + (long)icon * ICON_FILE_BYTES, SEEK_SET) != 0 || fread(c[k].d, 1, ICON_FILE_BYTES, f) != ICON_FILE_BYTES) {
        c[k].used = 0;
        return NULL;
    }
    u8 nib[128];
    memcpy(nib, c[k].d + 32, sizeof nib);
    Asset_Unnibble(c[k].d + 32, nib, 256);
    c[k].icon = icon;
    c[k].used = 1;
    next = (u8)((next + 1) % ICON_CACHE);
    return c[k].d;
}

void Asset_UiIcon(u16 icon, u8 dst[UI_ICON_BYTES])
{
    static FILE *f;
    if (!f)
        f = fopen(Patch_Path(UI_ICON_FILE), "rb");              // stays open, as Asset_Icon's
    if (!f || icon >= UI_ICON_COUNT || fseek(f, (long)icon * UI_ICON_BYTES, SEEK_SET) != 0 ||
        fread(dst, 1, UI_ICON_BYTES, f) != UI_ICON_BYTES)
        memset(dst, 0, UI_ICON_BYTES);
}

// test mode: the longest of these small reads, in screen lines (63.6 us each), written down as it grows
static void ReadTimed(const char *what, int id, int line0)
{
    static int longest;
    int d = REG_VCOUNT - line0;
    if (d < 0)
        d += 263;
    if (gTest.on && d > longest) {
        longest = d;
        Log("test: longest icon read so far %d lines (%s %d)", d, what, id);
    }
}

#define UI_PAL_CACHE 32
const u16 *Asset_UiIconPal(u16 icon)
{
    static FILE *f;
    static struct { u16 icon1; u16 pal[16]; } c[UI_PAL_CACHE];   // icon + 1: 0 = empty
    static u8 next;
    for (int i = 0; i < UI_PAL_CACHE; i++)
        if (c[i].icon1 == icon + 1)
            return c[i].pal;
    int k = next, line0 = REG_VCOUNT;
    next = (u8)((next + 1) % UI_PAL_CACHE);
    if (!f)
        f = fopen(Patch_Path(UI_ICON_FILE), "rb");
    // (the colours follow all the tiles)
    bool ok = f && icon < UI_ICON_COUNT && fseek(f, (long)UI_ICON_COUNT * UI_ICON_BYTES + icon * 32L, SEEK_SET) == 0 &&
              fread(c[k].pal, 1, 32, f) == 32;
    if (!ok)
        memset(c[k].pal, 0, 32);
    c[k].icon1 = ok ? icon + 1 : 0;
    ReadTimed("colours", icon, line0);
    return c[k].pal;
}

// The bar's six slots and L are asked for all the time (hud.c), so they stay; the rest is for buffs and pages
#define SKILL_MINI_CACHE 20
const u8 *Asset_SkillMini(u16 skill)
{
    static FILE *f;
    static struct { u16 skill1; u16 used; u8 d[SKILL_MINI_BYTES] ALIGN(4); } c[SKILL_MINI_CACHE];   // skill + 1: 0 = empty
    static u16 clock;
    clock++;
    int k = 0;
    for (int i = 0; i < SKILL_MINI_CACHE; i++) {
        if (c[i].skill1 == skill + 1) {
            c[i].used = clock;
            return c[i].d;
        }
        if (!c[i].skill1 ? c[k].skill1 != 0 : c[k].skill1 && (u16)(clock - c[i].used) > (u16)(clock - c[k].used))
            k = i;                                          // an empty one, or the one not asked for the longest
    }
    int line0 = REG_VCOUNT;
    if (!f)
        f = fopen(Patch_Path(SKILL_MINI_FILE), "rb");       // stays open, as Asset_Icon's
    bool ok = f && skill < SKILL_COUNT && fseek(f, (long)skill * SKILL_MINI_BYTES, SEEK_SET) == 0 &&
              fread(c[k].d, 1, SKILL_MINI_BYTES, f) == SKILL_MINI_BYTES;
    if (!ok) {
        memset(c[k].d, 0, SKILL_MINI_BYTES);
        Log("skill icon %d: not read", skill);
    }
    c[k].skill1 = skill + 1;                             // (unread: the empty icon is kept, not asked for again and again)
    c[k].used = clock;
    ReadTimed("skill", skill, line0);
    return c[k].d;
}

// Seek-and-read for the uncompressed UI files (ui/sprites.raw, ui/icons_l.raw): menu pages read the few
// sprites / icons they show instead of unpacking whole files (0.2-0.5 s and up to 1.1 MB of heap
// every time a page opened).
#define READAT_FILES 4
bool Asset_ReadAt(const char *path, u32 off, void *dst, u32 n)
{
    static struct { const char *path; FILE *f; } h[READAT_FILES];
    int k = -1;
    for (int i = 0; i < READAT_FILES && k < 0; i++)
        if (h[i].path && !strcmp(h[i].path, path))
            k = i;
    for (int i = 0; i < READAT_FILES && k < 0; i++)
        if (!h[i].path)
            k = i;
    if (k < 0)
        return false;
    if (!h[k].f) {
        h[k].f = fopen(Patch_Path(path), "rb");
        if (!h[k].f)
            return false;
        h[k].path = path;
    }
    return fseek(h[k].f, (long)off, SEEK_SET) == 0 && fread(dst, 1, n, h[k].f) == n;
}

#ifdef DEBUG_UIPERF
u32 gPerfHeapPeak, gPerfArenaPeak, gPerfHeapMax;
void Perf_HeapSample(void)
{
    struct mallinfo mi = mallinfo();
    if ((u32)mi.uordblks > gPerfHeapPeak)
        gPerfHeapPeak = (u32)mi.uordblks;
    if ((u32)mi.uordblks > gPerfHeapMax)
        gPerfHeapMax = (u32)mi.uordblks;
    if ((u32)mi.arena > gPerfArenaPeak)
        gPerfArenaPeak = (u32)mi.arena;
}
#endif

void Asset_Fail(const char *what, const char *path)
{
    // the console's text was unreadable over an open page, and log.txt had nothing
    char b[80];
    // a file that couldn't get a block is no "missing or corrupt" file: say what it was short of
    if (path && sNoMemKb && !strcmp(path, sNoMemPath)) {
        Log("asset error: not enough memory (%s needs %lu KB), heap free %lu KB, largest block %lu KB", path,
            (unsigned long)sNoMemKb, (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());
        snprintf(b, sizeof b, "%s needs %lu KB (%lu KB free, largest %lu KB)", path, (unsigned long)sNoMemKb,
                 (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());
        Watchdog_Fatal("not enough memory", b);
    }
    Log("asset error: %s (%s), heap free %lu KB", what, path ? path : "", (unsigned long)Log_HeapFreeKb());
    snprintf(b, sizeof b, "%s  (%lu KB free)", path ? path : "", (unsigned long)Log_HeapFreeKb());
    Watchdog_Fatal(what, b);
}
