// ROM delta updates: see romdelta.h and docs/PATCHING.md.
#include "romdelta.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "asset.h"
#include "log.h"
#include "patch.h"
#include "version.h"

#define OUT_BYTES   (128 * 1024)        // written to the SD card this much at a time (64 KB when memory is short)
#define CHUNK_MAX   (64 * 1024)         // the largest literal op (tools/rom_delta.py CHUNK)
#define LZ_IN_MAX   (CHUNK_MAX + CHUNK_MAX / 8 + 16)
#define STEP_BYTES  (256 * 1024)        // output per RomDelta_Step (one frame)
#define MARKER      "rom_ready.txt"

enum { OP_COPY = 1, OP_LZ, OP_RAW, OP_FILL };

// ------------------------------------------------------------------ CRC-32 (zlib's), fast: 100 MB goes through it

static u32 sCrcTab[256];
ITCM_CODE ARM_CODE __attribute__((optimize("O2"))) static u32 Crc(u32 crc, const u8 *p, u32 n)
{
    const u32 *t = sCrcTab;
    crc = ~crc;
    while (n >= 4) {
        crc = t[(crc ^ p[0]) & 0xFF] ^ (crc >> 8);
        crc = t[(crc ^ p[1]) & 0xFF] ^ (crc >> 8);
        crc = t[(crc ^ p[2]) & 0xFF] ^ (crc >> 8);
        crc = t[(crc ^ p[3]) & 0xFF] ^ (crc >> 8);
        p += 4;
        n -= 4;
    }
    while (n--)
        crc = t[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static void CrcInit(void)
{
    if (sCrcTab[1])
        return;
    for (u32 i = 0; i < 256; i++) {
        u32 c = i;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        sCrcTab[i] = c;
    }
}

static u32 Rd32(const u8 *b) { return b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24; }

bool RomDelta_Identify(const char *path, u32 *size, u32 *headCrc)
{
    struct stat st;
    if (!path || !path[0] || stat(path, &st) != 0 || st.st_size < ROMDELTA_HEAD_BYTES)
        return false;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    u8 h[ROMDELTA_HEAD_BYTES];
    bool ok = fread(h, 1, sizeof h, f) == sizeof h;
    fclose(f);
    if (!ok)
        return false;
    CrcInit();
    *size = (u32)st.st_size;
    *headCrc = Crc(0, h, sizeof h);
    return true;
}

// ------------------------------------------------------------------ the build

static FILE *sDelta, *sSrc, *sOut;
static char sOutPath[256];
static u8 *sBuf, *sLzIn;
static u32 sFill;                       // bytes waiting in sBuf
static u32 sOutBytes;                   // sBuf's size: OUT_BYTES, or CHUNK_MAX (a whole literal chunk must fit)
static u32 sOpsLeft, sToSize, sToCrc, sCrc, sDone;
static u8 sOp;                          // the op in progress (0: read the next one)
static u32 sOpLeft, sOpSrc;
static u8 sOpByte;
static long sSrcPos = -1;
static char sErr[64];

const char *RomDelta_Error(void) { return sErr; }
u32 RomDelta_Done(void) { return sDone; }
u32 RomDelta_Total(void) { return sToSize; }
u32 RomDelta_ToCrc(void) { return sToCrc; }

static void CloseAll(void)
{
    if (sDelta) fclose(sDelta);
    if (sSrc) fclose(sSrc);
    if (sOut) fclose(sOut);
    sDelta = sSrc = sOut = NULL;
    free(sBuf);
    free(sLzIn);
    sBuf = sLzIn = NULL;
}

void RomDelta_Abort(void)
{
    bool had = sOut != NULL;
    CloseAll();
    if (had)
        remove(sOutPath);
}

static RdStep Failed(const char *why)
{
    snprintf(sErr, sizeof sErr, "%s", why);
    Log("rom delta: build failed: %s (at %lu of %lu bytes)", why, (unsigned long)sDone, (unsigned long)sToSize);
    RomDelta_Abort();
    return RD_FAILED;
}

bool RomDelta_Begin(const char *delta, const char *srcRom, const char *outPath)
{
    RomDelta_Abort();
    sErr[0] = 0;
    CrcInit();
    u32 size, head;
    if (!RomDelta_Identify(srcRom, &size, &head)) {
        snprintf(sErr, sizeof sErr, "This ROM couldn't be read");
        Log("rom delta: can't read the running ROM \"%s\"", srcRom);
        return false;
    }
    u8 h[32];
    sDelta = fopen(delta, "rb");
    if (!sDelta || fread(h, 1, sizeof h, sDelta) != sizeof h || memcmp(h, "DNSDELT1", 8)) {
        CloseAll();
        snprintf(sErr, sizeof sErr, "The download was damaged");
        Log("rom delta: %s isn't a delta", delta);
        return false;
    }
    if (size < Rd32(h + 8) || Rd32(h + 16) != head) {
        CloseAll();
        snprintf(sErr, sizeof sErr, "The update is for another ROM");
        Log("rom delta: for a ROM of %lu bytes / head %08lx; this one is %lu / %08lx", (unsigned long)Rd32(h + 8),
            (unsigned long)Rd32(h + 16), (unsigned long)size, (unsigned long)head);
        return false;
    }
    sToSize = Rd32(h + 20);
    sToCrc = Rd32(h + 24);
    sOpsLeft = Rd32(h + 28);
    setvbuf(sDelta, NULL, _IOFBF, 16 * 1024);
    sSrc = fopen(srcRom, "rb");
    snprintf(sOutPath, sizeof sOutPath, "%s", outPath);
    remove(sOutPath);
    sOut = sSrc ? fopen(sOutPath, "wb") : NULL;
    // (1.0.6: on the title 1.0.5 couldn't get 128 KB in one piece, ~390 KB free but in holes: "Not enough memory";
    // the smaller buffer only means more, smaller SD writes)
    sLzIn = malloc(LZ_IN_MAX);
    sOutBytes = OUT_BYTES;
    sBuf = memalign(32, sOutBytes);
    if (!sBuf) {
        sOutBytes = CHUNK_MAX;
        sBuf = memalign(32, sOutBytes);
    }
    if (!sSrc || !sOut || !sBuf || !sLzIn) {
        snprintf(sErr, sizeof sErr, !sBuf || !sLzIn ? "Not enough memory for the update"
                                                    : "Couldn't write to the SD card");
        Log("rom delta: can't start (rom %d, out %d, memory %d)", sSrc != NULL, sOut != NULL, sBuf && sLzIn);
        RomDelta_Abort();
        return false;
    }
    setvbuf(sSrc, NULL, _IONBF, 0);     // (big reads straight into sBuf)
    setvbuf(sOut, NULL, _IONBF, 0);
    sFill = sCrc = sDone = 0;
    sOp = 0;
    sSrcPos = -1;
    Log("rom delta: building %s (%lu bytes, %lu ops) from %s, %lu KB buffer", sOutPath, (unsigned long)sToSize,
        (unsigned long)sOpsLeft, srcRom, (unsigned long)(sOutBytes / 1024));
    return true;
}

static bool Flush(void)
{
    if (!sFill)
        return true;
    if (sDone + sFill > sToSize)
        return false;
    sCrc = Crc(sCrc, sBuf, sFill);
    if (fwrite(sBuf, 1, sFill, sOut) != sFill)
        return false;
    sDone += sFill;
    sFill = 0;
    return true;
}

static bool ReadOpHeader(void)
{
    u8 b[9];
    if (fread(b, 1, 1, sDelta) != 1)
        return false;
    sOp = b[0];
    switch (sOp) {
    case OP_COPY:
    case OP_LZ:
        if (fread(b + 1, 1, 8, sDelta) != 8)
            return false;
        sOpSrc = Rd32(b + 1);           // COPY: the old ROM's offset; LZ: the unpacked length
        sOpLeft = Rd32(b + 5);          // COPY: its length; LZ: the packed length
        return true;
    case OP_RAW:
        if (fread(b + 1, 1, 4, sDelta) != 4)
            return false;
        sOpLeft = Rd32(b + 1);
        return sOpLeft <= CHUNK_MAX;
    case OP_FILL:
        if (fread(b + 1, 1, 5, sDelta) != 5)
            return false;
        sOpByte = b[1];
        sOpLeft = Rd32(b + 2);
        return true;
    default:
        return false;
    }
}

RdStep RomDelta_Step(void)
{
    if (!sOut)
        return RD_FAILED;
    u32 budget = STEP_BYTES;
    while (budget) {
        if (!sOp) {
            if (!sOpsLeft) {
                if (!Flush())
                    return Failed("couldn't write");
                bool closed = fclose(sOut) == 0;
                sOut = NULL;
                bool tail = fgetc(sDelta) == EOF;
                CloseAll();
                if (!closed || !tail || sDone != sToSize || sCrc != sToCrc) {
                    snprintf(sErr, sizeof sErr, "The new ROM was damaged");
                    Log("rom delta: result wrong: %lu bytes crc %08lx, wanted %lu / %08lx%s%s", (unsigned long)sDone,
                        (unsigned long)sCrc, (unsigned long)sToSize, (unsigned long)sToCrc,
                        closed ? "" : ", close failed", tail ? "" : ", bytes after the last op");
                    remove(sOutPath);
                    return RD_FAILED;
                }
                Log("rom delta: built %s, %lu bytes, crc %08lx: verified", sOutPath, (unsigned long)sDone,
                    (unsigned long)sCrc);
                return RD_DONE;
            }
            if (!ReadOpHeader())
                return Failed("bad op");
            sOpsLeft--;
        }
        switch (sOp) {
        case OP_COPY: {
            u32 n = sOutBytes - sFill;
            if (n > sOpLeft)
                n = sOpLeft;
            if (sSrcPos != (long)sOpSrc && fseek(sSrc, (long)sOpSrc, SEEK_SET) != 0)
                return Failed("couldn't read the ROM");
            if (fread(sBuf + sFill, 1, n, sSrc) != n)
                return Failed("couldn't read the ROM");
            sOpSrc += n;
            sSrcPos = (long)sOpSrc;
            sOpLeft -= n;
            sFill += n;
            budget = budget > n ? budget - n : 0;
            break;
        }
        case OP_LZ: {
            u32 len = sOpSrc, clen = sOpLeft;
            if (len > CHUNK_MAX || clen > LZ_IN_MAX || clen < 4)
                return Failed("bad op");
            if (sFill + len > sOutBytes && !Flush())
                return Failed("couldn't write");
            if (fread(sLzIn, 1, clen, sDelta) != clen)
                return Failed("delta cut short");
            if (sLzIn[0] != 0x10 || Rd32(sLzIn) >> 8 != len)
                return Failed("bad LZ chunk");
            Asset_UnLz77(sLzIn, sBuf + sFill);
            sFill += len;
            sOpLeft = 0;
            budget = budget > len ? budget - len : 0;
            break;
        }
        case OP_RAW: {
            u32 n = sOpLeft;
            if (sFill + n > sOutBytes && !Flush())
                return Failed("couldn't write");
            if (fread(sBuf + sFill, 1, n, sDelta) != n)
                return Failed("delta cut short");
            sFill += n;
            sOpLeft = 0;
            budget = budget > n ? budget - n : 0;
            break;
        }
        case OP_FILL: {
            u32 n = sOutBytes - sFill;
            if (n > sOpLeft)
                n = sOpLeft;
            memset(sBuf + sFill, sOpByte, n);
            sFill += n;
            sOpLeft -= n;
            budget = budget > n ? budget - n : 0;
            break;
        }
        }
        if (!sOpLeft)
            sOp = 0;
        if (sFill == sOutBytes && !Flush())
            return Failed("couldn't write");
        if (sDone + sFill > sToSize)
            return Failed("too long");
    }
    return RD_RUNNING;
}

// ------------------------------------------------------------------ the marker and the swap

static void MarkerPath(char *out, size_t n) { snprintf(out, n, "%s/" MARKER, Patch_Root()); }

bool RomDelta_WriteMarker(const char *version, const char *newPath, const char *finalPath, u32 size, u32 crc)
{
    char path[96], tmp[100];
    MarkerPath(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return false;
    int w = fprintf(f, "dannelshore-rom 1\nversion %s\nsize %lu\ncrc %08lx\nnew %s\nfinal %s\n", version,
                    (unsigned long)size, (unsigned long)crc, newPath, finalPath);
    bool ok = fclose(f) == 0 && w > 0;
    remove(path);
    if (!ok || rename(tmp, path) != 0) {
        remove(tmp);
        return false;
    }
    Log("rom delta: %s ready: %s -> %s at the next start", version, newPath, finalPath);
    return true;
}

void RomDelta_OldPath(char *out, size_t n, const char *rom)
{
    snprintf(out, n, "%s", rom);
    char *dot = strrchr(out, '.'), *sl = strrchr(out, '/');
    if (!dot || (sl && dot < sl))
        dot = out + strlen(out);
    snprintf(dot, n - (size_t)(dot - out), "_old.nds");
}

static bool Exists(const char *p, u32 *size)
{
    struct stat st;
    if (stat(p, &st) != 0)
        return false;
    if (size)
        *size = (u32)st.st_size;
    return true;
}

static void __attribute__((noreturn)) Screen(const char *msg)
{
    videoSetMode(MODE_0_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    setBackdropColor(RGB15(0, 0, 0));
    consoleDemoInit();                  // the sub screen, libnds's own font: nothing from NitroFS
    printf("\n\n  %s", msg);
    for (;;)
        swiWaitForVBlank();
}

void RomDelta_BootSwap(void)
{
    char marker[96];
    MarkerPath(marker, sizeof marker);
    FILE *f = fopen(marker, "rb");
    if (!f)
        return;
    char line[300], ver[24] = "", nw[256] = "", fin[256] = "";
    unsigned long size = 0, crc = 0;
    bool magic = false;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "dannelshore-rom 1"))
            magic = true;
        else if (!strncmp(line, "version ", 8))
            snprintf(ver, sizeof ver, "%.*s", (int)sizeof ver - 1, line + 8);
        else if (!strncmp(line, "size ", 5))
            size = strtoul(line + 5, NULL, 10);
        else if (!strncmp(line, "crc ", 4))
            crc = strtoul(line + 4, NULL, 16);
        else if (!strncmp(line, "new ", 4))
            snprintf(nw, sizeof nw, "%.*s", (int)sizeof nw - 1, line + 4);
        else if (!strncmp(line, "final ", 6))
            snprintf(fin, sizeof fin, "%.*s", (int)sizeof fin - 1, line + 6);
    }
    fclose(f);
    if (!magic || !ver[0] || !nw[0] || !fin[0] || !size) {
        Log("rom swap: %s unreadable: removed", marker);
        remove(marker);
        return;
    }
    if (Patch_VersionCmp(ver, GAME_VERSION) <= 0) {     // this ROM is that version already (or newer)
        Log("rom swap: marker for %s, running %s: removed", ver, GAME_VERSION);
        remove(marker);
        return;
    }
    u32 got = 0;
    if (!Exists(nw, &got) || got != size) {
        Log("rom swap: %s %s (wanted %lu bytes): update dropped", nw, Exists(nw, NULL) ? "has the wrong size"
            : "is missing", size);
        remove(marker);
        return;
    }
    (void)crc;   // (the build checked the whole file's CRC before writing the marker; 100 MB again would take ~a minute)
    if (strcmp(nw, fin)) {
        char old[264];
        RomDelta_OldPath(old, sizeof old, fin);
        bool hadFinal = Exists(fin, NULL);
        if (hadFinal) {
            remove(old);                // an older update's leftover
            if (rename(fin, old) != 0) {
                Log("rom swap: couldn't rename %s to %s: %s stays, %s left as it is", fin, old, GAME_VERSION, nw);
                remove(marker);
                return;
            }
        }
        if (rename(nw, fin) != 0) {
            bool back = !hadFinal || rename(old, fin) == 0;
            Log("rom swap: couldn't rename %s to %s; put %s back: %s", nw, fin, old, back ? "done" : "FAILED");
            remove(marker);
            if (!back) {
                char msg[200];
                const char *o = strrchr(old, '/'), *n = strrchr(nw, '/');
                snprintf(msg, sizeof msg, "The update stopped half-way.\n\n  %.60s and\n  %.60s\n  are on the SD card.",
                         o ? o + 1 : old, n ? n + 1 : nw);
                Screen(msg);
            }
            return;
        }
        Log("rom swap: %s -> %s, %s -> %s", fin, old, nw, fin);
    }
    remove(marker);
    Log("rom swap: updated to %s; stopping (this run is still %s)", ver, GAME_VERSION);
    char msg[64];
    snprintf(msg, sizeof msg, "Updated to %s.\n\n  Restart the game.", ver);
    Screen(msg);
}
