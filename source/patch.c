// Content patches from the SD card: see patch.h and docs/PATCHING.md.
#include "patch.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "version.h"

#define MANIFEST_MAX (256 * 1024)
#define MAX_FILES    4096

typedef struct {
    char *full;              // "<root>/patch/<rel>" (rel = full + sRelOff)
    u32 hash, size, crc;
} PatchFile;

static char sRoot[32] = "fat:/dannelshore";
static char sRom[200];           // argv[0] ("" if the loader passed none)
static char sDir[48];
static u16 sRelOff;
static PatchStatus sStatus;
static char sVersion[24];
static PatchFile *sFiles;
static int sCount;           // files in use (0 = no patch on: Patch_Path returns at once)
static u16 *sTable;          // open addressing: index + 1, 0 = empty
static u32 sMask;

static u32 Hash(const char *s)
{
    u32 h = 2166136261u;     // FNV-1a
    while (*s)
        h = (h ^ (u8)*s++) * 16777619u;
    return h;
}

static const char *Rel(const char *p)
{
    if (!strncmp(p, "nitro:", 6))
        p += 6;
    while (*p == '/')
        p++;
    if (p[0] == '.' && p[1] == '/')
        p += 2;
    return p;
}

static const PatchFile *Lookup(const char *rel)
{
    if (!sCount)
        return NULL;
    u32 h = Hash(rel);
    for (u32 i = h & sMask;; i = (i + 1) & sMask) {
        u16 k = sTable[i];
        if (!k)
            return NULL;
        const PatchFile *f = &sFiles[k - 1];
        if (f->hash == h && !strcmp(f->full + sRelOff, rel))
            return f;
    }
}

// the packed files opened last, newest first, for a bug report (report.c)
#define RECENT 40
#define RECENT_LEN 40
static char sRecent[RECENT][RECENT_LEN];
static u8 sRecentAt;
static void Remember(const char *path)
{
    if (!strncmp(path, "nitro:/", 7))
        path += 7;
    const char *last = sRecent[(sRecentAt + RECENT - 1) % RECENT];
    if (!strncmp(last, path, RECENT_LEN - 1))
        return;
    strncpy(sRecent[sRecentAt], path, RECENT_LEN - 1);
    sRecentAt = (u8)((sRecentAt + 1) % RECENT);
}
const char *Patch_Recent(int i)
{
    const char *p = i < RECENT ? sRecent[(sRecentAt + 2 * RECENT - 1 - i) % RECENT] : "";
    return p[0] ? p : NULL;
}

const char *Patch_Path(const char *path)
{
    Remember(path);
    if (!sCount)
        return path;
    const PatchFile *f = Lookup(Rel(path));
    return f ? f->full : path;
}

const char *Patch_Find(const char *rel, u32 *size, u32 *crc)
{
    const PatchFile *f = Lookup(Rel(rel));
    if (!f)
        return NULL;
    if (size) *size = f->size;
    if (crc) *crc = f->crc;
    return f->full;
}

PatchStatus Patch_Status(void) { return sStatus; }
const char *Patch_ContentVersion(void) { return sStatus == PATCH_ON ? sVersion : GAME_VERSION; }
const char *Patch_FoundVersion(void) { return sVersion; }
int Patch_FileCount(void) { return sCount; }
const char *Patch_Root(void) { return sRoot; }
const char *Patch_RomPath(void) { return sRom; }

int Patch_VersionCmp(const char *a, const char *b)
{
    for (;;) {                        // number by number; anything but a digit separates them ("v1.0.3")
        while (*a && (*a < '0' || *a > '9')) a++;
        while (*b && (*b < '0' || *b > '9')) b++;
        if (!*a && !*b)
            return 0;
        char *ea, *eb;
        unsigned long x = strtoul(a, &ea, 10), y = strtoul(b, &eb, 10);   // (an empty side counts as 0)
        if (x != y)
            return x < y ? -1 : 1;
        a = ea;
        b = eb;
    }
}

u32 Patch_Crc32(u32 crc, const void *data, u32 n)
{
    static u32 table[256];
    if (!table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    const u8 *p = data;
    crc = ~crc;
    while (n--)
        crc = table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static bool Exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

void Patch_RemoveTree(const char *path)
{
    DIR *d = opendir(path);
    if (!d) {
        remove(path);
        return;
    }
    char sub[320];
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
        struct stat st;
        if (stat(sub, &st) == 0 && S_ISDIR(st.st_mode)) {
            closedir(d);              // (one handle open at a time: recurse, then start the listing over)
            Patch_RemoveTree(sub);
            d = opendir(path);
            if (!d)
                break;
        } else {
            remove(sub);
        }
    }
    if (d)
        closedir(d);
    rmdir(path);
}

// A finished download (patch.new/patch.txt, written last) becomes the patch. Each step can be cut off by a power
// loss and redone at the next boot: patch -> patch.old, patch.new -> patch, then patch.old goes.
static void SwapInDownload(void)
{
    char nw[64], nwMan[80], old[64];
    snprintf(nw, sizeof nw, "%s/patch.new", sRoot);
    snprintf(nwMan, sizeof nwMan, "%s/patch.txt", nw);
    snprintf(old, sizeof old, "%s/patch.old", sRoot);
    if (Exists(nwMan)) {
        if (Exists(sDir)) {
            if (Exists(old))
                Patch_RemoveTree(old);
            rename(sDir, old);
        }
        rename(nw, sDir);
    } else if (Exists(nw)) {
        Patch_RemoveTree(nw);         // a download that never finished
    }
    if (Exists(old))
        Patch_RemoveTree(old);
}

static char *ReadText(const char *path, u32 max)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = (n >= 0 && (u32)n <= max) ? malloc((size_t)n + 1) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    if (b)
        b[n] = 0;
    return b;
}

static void Drop(void)
{
    for (int i = 0; i < sCount; i++)
        free(sFiles[i].full);
    free(sFiles);
    free(sTable);
    sFiles = NULL;
    sTable = NULL;
    sCount = 0;
}

void Patch_Init(const char *romPath)
{
    const char *colon = romPath ? strchr(romPath, ':') : NULL;
    if (colon)
        snprintf(sRom, sizeof sRom, "%s", romPath);
    if (colon && colon - romPath < 8)
        snprintf(sRoot, sizeof sRoot, "%.*s:/dannelshore", (int)(colon - romPath), romPath);
    snprintf(sDir, sizeof sDir, "%s/patch", sRoot);
    sRelOff = (u16)(strlen(sDir) + 1);
    SwapInDownload();

    char man[80];
    snprintf(man, sizeof man, "%s/patch.txt", sDir);
    char *txt = ReadText(man, MANIFEST_MAX);
    if (!txt) {
        sStatus = Exists(man) ? PATCH_BAD_MANIFEST : PATCH_NONE;
        return;
    }
    char base[24] = "";
    int n = 0, cap = 0;
    bool ok = !strncmp(txt, "dannelshore-patch 1", 19), broken = false;
    for (char *line = txt, *next; ok && line && *line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        char *cr = strchr(line, '\r');
        if (cr)
            *cr = 0;
        unsigned long size, crc;
        char rel[160];
        if (!strncmp(line, "version ", 8)) {
            snprintf(sVersion, sizeof sVersion, "%s", line + 8);
        } else if (!strncmp(line, "base ", 5)) {
            snprintf(base, sizeof base, "%s", line + 5);
        } else if (!strncmp(line, "file ", 5)) {
            if (sscanf(line + 5, "%lu %lx %159s", &size, &crc, rel) != 3 || n >= MAX_FILES) {
                ok = false;
                break;
            }
            if (n == cap) {
                cap = cap ? cap * 2 : 64;
                PatchFile *g = realloc(sFiles, sizeof *g * (size_t)cap);
                if (!g) { ok = false; break; }
                sFiles = g;
            }
            size_t len = sRelOff + strlen(rel) + 1;
            PatchFile *f = &sFiles[n];
            if (!(f->full = malloc(len))) { ok = false; break; }
            n++;
            snprintf(f->full, len, "%s/%s", sDir, Rel(rel));
            f->hash = Hash(f->full + sRelOff);
            f->size = (u32)size;
            f->crc = (u32)crc;
            struct stat st;
            if (stat(f->full, &st) != 0 || (u32)st.st_size != f->size)
                broken = true;
        }
    }
    free(txt);
    sCount = n;
    if (!ok || !sVersion[0] || !base[0]) {
        sStatus = PATCH_BAD_MANIFEST;
        Drop();
        return;
    }
    if (strcmp(base, GAME_VERSION)) {
        sStatus = PATCH_OTHER_BASE;
        Drop();
        return;
    }
    if (broken) {
        sStatus = PATCH_BROKEN;
        Drop();
        return;
    }
    u32 slots = 16;
    while (slots < (u32)n * 2)
        slots <<= 1;
    sTable = calloc(slots, sizeof *sTable);
    if (!sTable) {
        sStatus = PATCH_BAD_MANIFEST;
        Drop();
        return;
    }
    sMask = slots - 1;
    for (int i = 0; i < n; i++) {
        u32 j = sFiles[i].hash & sMask;
        while (sTable[j])
            j = (j + 1) & sMask;
        sTable[j] = (u16)(i + 1);
    }
    sStatus = PATCH_ON;
}
