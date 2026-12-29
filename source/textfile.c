// The long texts: see textfile.h.
// File: "TXT1", u32 count, u32 shape, u32 off[count + 1] (from the file's start), then the texts (no terminators).
#include "textfile.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "patch.h"
#include "player.h"
#include "quest.h"
#include "gen/assets.h"
#include "gen/tables.h"

typedef struct { const char *path; u32 count, shape; FILE *f; bool tried; } TextFile;
static TextFile sFile[2] = {
    { TEXT_FILE, TEXT_COUNT, TEXT_SHAPE, NULL, false },
    { CHAT_FILE, CHAT_COUNT, CHAT_SHAPE, NULL, false },
};

static FILE *OpenAt(const TextFile *t, const char *path)
{
    u32 h[3];
    FILE *f = fopen(path, "rb");
    if (f && fread(h, 4, 3, f) == 3 && !memcmp(h, "TXT1", 4) && h[1] == t->count && h[2] == t->shape)
        return f;
    Log("text: %s %s", path, f ? "is another version's" : "is missing");
    if (f)
        fclose(f);
    return NULL;
}

static FILE *Open(TextFile *t)                      // stays open: one handle a file for the whole run
{
    if (!t->f && !t->tried) {
        t->tried = true;
        const char *p = Patch_Path(t->path);
        t->f = OpenAt(t, p);
        if (!t->f && p != t->path)
            t->f = OpenAt(t, t->path);              // the patch's doesn't fit: the ROM's own
    }
    return t->f;
}

// Where a text is: its file positioned at it and its length, or -1
static int Seek(TextId id, FILE **out)
{
    TextFile *t = &sFile[id & TEXT_CHAT ? 1 : 0];
    u32 k = (u32)(id & ~TEXT_CHAT) - 1, at[2];
    FILE *f = k < t->count ? Open(t) : NULL;
    if (!f || fseek(f, 12 + (long)k * 4, SEEK_SET) != 0 || fread(at, 4, 2, f) != 2 || at[1] < at[0] ||
        at[1] - at[0] > 0xFFFF || fseek(f, (long)at[0], SEEK_SET) != 0)
        return -1;
    *out = f;
    return (int)(at[1] - at[0]);
}

static int Missing(TextId id, char *out, int n) { return snprintf(out, n, "(text missing: %u)", id); }

// (the Toll) {name} in dialogue (content.py TEXT_HERO): the hero's name, or "the Nameless" while the Toll
// keeps it (Quest_Nameless). Substituted as the text is read, so wrapping, the reveal and voices see plain words.
static const char *HeroName(void)
{
    if (Quest_Nameless())
        return "the Nameless";
    return gPlayer.name[0] ? gPlayer.name : "Hero";
}

// s (len bytes, terminated) with every TEXT_HERO replaced, into out (n bytes, cut to fit); the length written
static int Expand(const char *s, int len, char *out, int n)
{
    const char *nm = HeroName();
    int nl_ = (int)strlen(nm), o = 0;
    for (int i = 0; i < len && o < n - 1; i++) {
        if ((u8)s[i] == TEXT_HERO) {
            int k = nl_ < n - 1 - o ? nl_ : n - 1 - o;
            memcpy(out + o, nm, (size_t)k);
            o += k;
        } else
            out[o++] = s[i];
    }
    out[o] = 0;
    return o;
}

static int HeroCount(const char *s, int len)
{
    int c = 0;
    for (int i = 0; i < len; i++)
        c += (u8)s[i] == TEXT_HERO;
    return c;
}

void Text_Release(TextHold *h)
{
    free(h->s);
    h->s = NULL;
    h->id = 0;
}

const char *Text_Hold(TextHold *h, TextId id)
{
    if (!id)
        return NULL;
    if (h->s && h->id == id)
        return h->s;
    Text_Release(h);
    FILE *f = NULL;
    int n = Seek(id, &f);
    h->s = malloc(n < 0 ? 32 : (size_t)n + 1);
    if (!h->s)
        return "...";
    h->id = id;
    if (n >= 0 && fread(h->s, 1, (size_t)n, f) == (size_t)n) {
        h->s[n] = 0;
        int c = HeroCount(h->s, n);
        if (c) {                                    // {name}: a longer copy with the name written in
            int m = n + c * (int)sizeof gPlayer.name + 16;
            char *x = malloc((size_t)m);
            if (x) {
                Expand(h->s, n, x, m);
                free(h->s);
                h->s = x;
            }
        }
    } else {
        free(h->s);
        h->s = malloc(32);
        if (!h->s) {
            h->id = 0;
            return "...";
        }
        Missing(id, h->s, 32);
    }
    return h->s;
}

void Text_Copy(TextId id, char *out, int n)
{
    if (n <= 0)
        return;
    out[0] = 0;
    if (!id || n < 2)
        return;
    FILE *f = NULL;
    int len = Seek(id, &f);
    if (len > n - 1)
        len = n - 1;
    if (len >= 0 && fread(out, 1, (size_t)len, f) == (size_t)len) {
        out[len] = 0;
        int c = HeroCount(out, len);
        char *x = c ? malloc((size_t)len + 1) : NULL;
        if (x) {                                    // {name}: written in, cut to fit
            memcpy(x, out, (size_t)len + 1);
            Expand(x, len, out, n);
            free(x);
        }
    } else
        Missing(id, out, n);
}

const char *Item_Desc(u16 item)
{
    static TextHold hold[2];
    static u8 older;
    TextId id = item < ITEM_COUNT ? gItems[item].desc : 0;
    if (!id)
        return "";
    for (int i = 0; i < 2; i++)
        if (hold[i].s && hold[i].id == id) {
            older = (u8)(i ^ 1);
            return hold[i].s;
        }
    int i = older;
    older ^= 1;
    const char *s = Text_Hold(&hold[i], id);
    return s ? s : "";
}
