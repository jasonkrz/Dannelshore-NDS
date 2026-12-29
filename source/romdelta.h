// ROM delta updates (docs/PATCHING.md): a code update without downloading the whole ~100 MB .nds.
//
// The server offers a small delta (tools/rom_delta.py) from the ROM the player runs to the new one. update.c downloads
// it into dannelshore/rom.delta, then this builds <rom dir>/<name>_new.nds from it: COPY ops read the running ROM
// (opened read-only; NitroFS keeps reading it meanwhile), literal ops are LZ77 chunks. The result's size and CRC-32
// are checked before anything else happens; only then is dannelshore/rom_ready.txt written.
//
// The next start sees rom_ready.txt before NitroFS is opened (RomDelta_BootSwap, from main): <name>.nds becomes
// <name>_old.nds, <name>_new.nds becomes <name>.nds, and the game stops on "Updated to X. Restart the game." (the
// code running is still the old ROM's). A loader or a 3DS forwarder then starts the new ROM under the same name, with
// the same save (save.c names the save after the ROM). Any rename that fails is undone and the old ROM boots on.
//
// Delta format (little-endian, tools/rom_delta.py writes it):
//     "DNSDELT1", u32 from_size, from_crc, from_head (CRC-32 of the first 512 bytes), to_size, to_crc, op_count
//     ops: 0x01 COPY u32 src, u32 len | 0x02 LZ u32 len, u32 clen, LZ10 bytes | 0x03 RAW u32 len, bytes |
//          0x04 FILL u8 byte, u32 len          (literal ops hold at most 64 KB)
#pragma once
#include <nds.h>

#define ROMDELTA_HEAD_BYTES 512

// A ROM file's size and the CRC-32 of its first 512 bytes (the NDS header proper: every part's offset and size and
// its own CRC16): how the server's delta lines are matched to the ROM on the card. A delta fits a file at least its
// from_size long with that header CRC: the file may be longer and carry a patched DLDI driver (melonDS writes its
// padded, DLDI-patched cart image back to the SD card; dlditool by hand does the same), and a delta never reads past
// from_size or from the DLDI area (tools/rom_delta.py). False: unreadable.
bool RomDelta_Identify(const char *path, u32 *size, u32 *headCrc);

typedef enum { RD_RUNNING, RD_DONE, RD_FAILED } RdStep;

// Starts building outPath from srcRom + delta. False (RomDelta_Error says why) when the delta isn't for srcRom or a
// file can't be opened.
bool RomDelta_Begin(const char *delta, const char *srcRom, const char *outPath);
RdStep RomDelta_Step(void);         // once a frame: a few hundred KB more. RD_DONE: complete, size and CRC right
void RomDelta_Abort(void);          // stop and delete the half-built file
u32 RomDelta_Done(void);            // bytes written so far
u32 RomDelta_Total(void);           // the new ROM's size
u32 RomDelta_ToCrc(void);
const char *RomDelta_Error(void);   // after a failure: a few words

// dannelshore/rom_ready.txt: the built ROM at newPath is complete; the next start renames it to finalPath
bool RomDelta_WriteMarker(const char *version, const char *newPath, const char *finalPath, u32 size, u32 crc);

// At boot, after Log_Init and before NitroFS (Asset_Init). Returns when there's nothing to do or the swap failed (the
// old ROM boots on); after a swap it shows the "Updated" screen and never returns.
void RomDelta_BootSwap(void);

// <rom dir>/<name>_old.nds for <rom dir>/<name>.nds
void RomDelta_OldPath(char *out, size_t n, const char *rom);
