// NitroFS asset loading. Every packed file is LZ77 (BIOS type 0x10).
#pragma once
#include <nds.h>
#include <stdio.h>

bool Asset_Init(void);

// Loads and decompresses a NitroFS file into a new malloc'd, 4-byte aligned
// buffer. Returns NULL on failure. Caller frees. *outSize is optional.
void *Asset_Load(const char *path, u32 *outSize);

// LZ77 type 0x10 (u32 header 0x10 | size << 8, then the stream) -> dst, which must hold size bytes. The ITCM decoder
// Asset_Load uses; the ROM delta builder (romdelta.c) unpacks its literal chunks with it.
void Asset_UnLz77(const void *src, void *dst);

// (perf) a packed file unpacked a piece at a time (an area effect: a frame each game frame, areafx.c).
// Asset_LzOpen gives the whole block (rawSize bytes, 4-byte aligned, the caller frees it) with nothing in it yet;
// Asset_LzUpto unpacks until its first `upto` bytes are there (false: the file is short or corrupt); Asset_LzClose
// closes the file and frees the 4 KB window (not the block). The file stays open in between.
#define ASSET_LZ_WIN 4096
typedef struct { FILE *f; u8 *win, *raw, *dst, *end; u32 have, pos; bool eof; } AssetLz;
void *Asset_LzOpen(AssetLz *z, const char *path, u32 *rawSize);
bool Asset_LzUpto(AssetLz *z, u32 upto);
void Asset_LzClose(AssetLz *z);
// (memory) unpack a file a piece at a time, never all of it in RAM: cb gets each 512 bytes as they come
// (the last piece may be shorter), `at` = their place in the whole. Needs 4 KB of heap while it runs, where Asset_Load
// needs the whole unpacked file (a minigame's 33 KB backdrop: in a busy town it wouldn't fit). False: unreadable.
typedef void (*AssetLzPiece)(void *ctx, const u8 *p, u32 n, u32 at);
bool Asset_LzStream(const char *path, AssetLzPiece cb, void *ctx);
// an LZ77 file's unpacked size (0: missing / not LZ77), and the "not enough memory" record for a block a
// caller could not get (Asset_Fail names it)
u32 Asset_RawSize(const char *path);
void Asset_NoMem(const char *path, u32 bytes);
// a 4-aligned block; on a miss the music gives its room back and it tries once more (free it)
void *Asset_Alloc(u32 n);
// while on, a miss is just NULL and the song plays on: a page opening does without its extra instead
void Asset_KeepSong(bool on);

// One item icon by icons.bin index (u16 pal[16] + 16x16 px, ICON_BYTES), read from ui/icons.raw through a
// small cache. NULL if unreadable. The pointer is good until a few more icons have been asked for: copy
// or upload it straight away.
const u8 *Asset_Icon(u16 icon);

// One 32x32 UI icon's tiles (UiIcon; 4bpp, 512 bytes; its colours: Asset_UiIconPal) from the uncompressed UI_ICON_FILE
// (228 KB that used to sit in RAM). Unreadable: clear.
#define UI_ICON_BYTES 512
// an LZ77 file read out in order through a 7 KB block, for when its unpacked size isn't to be had (areafx.c)
typedef struct { FILE *f; u8 *m; u32 left; u16 at, in, inN, run, dist; u8 flags, bits; } AssetTrickle;
bool Asset_TrickleOpen(AssetTrickle *t, const char *path, u32 *rawSize);
u8  *Asset_TrickleRead(AssetTrickle *t, u32 n);      // the next n bytes (at most ASSET_TRICKLE), word aligned; NULL = short
void Asset_TrickleClose(AssetTrickle *t);
void Asset_TrickleHold(bool on);                    // its 7 KB block kept by for a fight
#define ASSET_TRICKLE 2048
bool Asset_Fits(u32 n);                  // a block of n bytes is to be had now, with the music left alone
void Asset_NextAtLeast(u32 n);          // the next Asset_Load takes a block of n bytes or more
void Asset_UiIcon(u16 icon, u8 dst[UI_ICON_BYTES]);
// (memory) its 16 colours, from the same file (they were a 26 KB table). Good until the next call; black if unread.
const u16 *Asset_UiIconPal(u16 icon);
// (memory) A skill's 16x16 mini icon (SKILL_MINI_FILE: u16 pal[16], then two pixels a byte, the left one low),
// through a small cache: 70 KB of tables before. Copy what stays on screen: the pointer is good until the next call.
// All clear if it can't be read.
const u8 *Asset_SkillMini(u16 skill);

// px pixels stored two a byte (even pixel in the low nibble) -> one byte each. src may be dst + px / 2 (in place
// from the back half of the buffer); no other overlap.
void Asset_Unnibble(u8 *dst, const u8 *src, u32 px);

// n bytes at offset off of an uncompressed NitroFS file (ui/*.raw), through a handle kept open for the run
// (a few files at most). False if it can't be read.
bool Asset_ReadAt(const char *path, u32 off, void *dst, u32 n);

#ifdef DEBUG_UIPERF
// Test builds (./build.sh EXTRA_CFLAGS=-DDEBUG_UIPERF): heap high-water marks, sampled after every
// Asset_Load allocation (its peak: the unpacked block + the packed scratch copy) and once a frame.
extern u32 gPerfHeapPeak, gPerfArenaPeak, gPerfHeapMax;   // since the last tap / arena / whole session
void Perf_HeapSample(void);
#endif

// Fatal error screen (sub screen text) for missing/corrupt assets.
void Asset_Fail(const char *what, const char *path) __attribute__((noreturn));
