// Content patches from the SD card (docs/PATCHING.md).
//
// <drive>:/dannelshore/patch/ holds patch.txt (the manifest) and changed NitroFS files at their NitroFS paths, e.g.
// dannelshore/patch/maps/m012.bin replaces nitro:/maps/m012.bin. The manifest is read once at boot into a small hash
// table; every asset open asks Patch_Path, which costs one string hash when a patch is on and nothing when it isn't.
//
// patch.txt (plain text, one entry a line, written by tools/make_patch.py):
//     dannelshore-patch 1
//     version 1.0.4                       the content version this patch brings
//     base 1.0.3                          the ROM (GAME_VERSION) it was built against: any other ROM ignores it
//     file <size> <crc32 hex> <path>      one per patched file, <path> relative to the NitroFS root
//     rom <version> <size> <crc32 hex> <file name>    (server copy only: the newest .nds, when one is needed)
// A file missing or of the wrong size turns the whole patch off (half a patch could pair new maps with old tiles).
//
// Updates (update.c) download into dannelshore/patch.new/ and write its patch.txt last; the next boot swaps it in
// (Patch_Init), so the running game never sees a half-written patch.
#pragma once
#include <nds.h>

typedef enum {
    PATCH_NONE,          // no patch folder / no patch.txt
    PATCH_ON,            // in use
    PATCH_OTHER_BASE,    // made for another ROM version: ignored
    PATCH_BROKEN,        // a listed file is missing or the wrong size: ignored
    PATCH_BAD_MANIFEST,  // patch.txt unreadable: ignored
} PatchStatus;

// Once at boot, after the SD card is mounted (Save_Init) and before the first asset load. romPath = argv[0] (may be
// NULL): the patch folder is on the same drive as the ROM.
void Patch_Init(const char *romPath);

// The path to open for a NitroFS file: the SD copy when the patch has one, else `path` itself. Accepts "maps/x.bin",
// "/maps/x.bin" and "nitro:/maps/x.bin". The returned string lives for the whole run.
const char *Patch_Path(const char *path);

const char *Patch_Recent(int i);            // the i-th latest path asked for (0 = the last), NULL = no more

PatchStatus Patch_Status(void);
const char *Patch_ContentVersion(void);     // the patch's version when one is on, else GAME_VERSION
const char *Patch_FoundVersion(void);       // the version in patch.txt even when it's ignored ("" if none)
int Patch_FileCount(void);                  // files in use
const char *Patch_Root(void);               // "<drive>:/dannelshore" (no trailing slash)
const char *Patch_RomPath(void);            // the running ROM's path (argv[0]), "" when unknown

// The patch's copy of a NitroFS file (relative path) with its size and CRC, or NULL (update.c reuses unchanged files)
const char *Patch_Find(const char *rel, u32 *size, u32 *crc);

// Dotted version compare ("1.0.10" > "1.0.9"): <0, 0, >0
int Patch_VersionCmp(const char *a, const char *b);

// zlib-compatible CRC-32: start with 0, feed chunks in order
u32 Patch_Crc32(u32 crc, const void *data, u32 n);

// rm -r (the update's temp folders)
void Patch_RemoveTree(const char *path);
