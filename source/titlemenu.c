// The title's bottom-screen extras: see titlemenu.h.
#include "titlemenu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "asset.h"
#include "gen/assets.h"
#include "log.h"
#include "patch.h"
#include "sfx.h"
#include "text.h"
#include "title.h"
#include "update.h"
#include "version.h"

#define NOTES_MAX   (96 * 1024)
#define BODY_Y      22
#define LINE_H      11
#define BODY_X      10
#define BODY_W      236
#define INDENT      10

// the Patch notes page:
// an unrolled parchment scroll (tools/notes_scroll_2026_11_19.py ->
// nitrofs/title/notes_scroll.bin, its own palette while it shows; the layout there must match), the notes in ink in a
// window on the paper that scrolls: drag the stylus (it coasts on release), Up / Down, L / R or Left / Right a page;
// the wax seal or B closes it
#define SCROLL_PIC  "title/notes_scroll.bin"
#define WIN_X       26                  // the text window (even x and width: rows go to VRAM in 16-bit copies)
#define WIN_Y       42
#define WIN_W       196
#define WIN_H       130
#define TITLE_Y     20
#define TRACK_X     232                 // the scroll bar, in the paper's right margin
#define TRACK_Y0    44
#define TRACK_Y1    170
#define SEAL_X      226
#define SEAL_Y      27
#define SEAL_R      12                  // (touch radius)
#define PAPER_X0    14
#define PAPER_X1    242
#define INK_BODY    240                 // the scroll picture's ink colours (notes_scroll INKS)
#define INK_HEAD    241
#define INK_SUB     242
#define INK_FADE    243
#define INK_THUMB   244
#define INK_TRACK   246

// the main view's buttons:
// two icon squares in the bottom-right corner, a red "!" badge on
// each when there's something new (notes not read yet for this version / a newer version on the server)
#define ICON_Y      158
#define ICON_BOX    28
#define ICON_PX     24
#define NOTES_X     190
#define SYNC_X      222
#define NOTES_ICON  UI_ICON_QUEST_NOTICE        // a scroll
#define SYNC_ICON   UI_ICON_QUEST_SIDE          // a sealed letter
#define SEEN_FILE   "notes_seen.txt"            // under Patch_Root(): the content version whose notes were opened
// the update page's bottom row
#define ROW_Y       168
#define ROW_H       20
#define BACK_X      188
#define BACK_W      58
#define ACT_X       10                  // Check / Download on the update page
#define ACT_W       96

enum { VIEW_MAIN, VIEW_NOTES, VIEW_SYNC };

static u16 *sVram;
static const u8 *sPic;
static u8 sGold, sCream, sDark, sMuted, sEdge, sRed;
static int sView;
static bool sFlag;                      // "Update available" is showing
static bool sNotesNew;                  // the notes' badge is showing
static char sSeen[24];                  // SEEN_FILE's version ("" = never opened)

// notes: the text and its wrapped lines
typedef struct { const char *s; u16 len; u8 kind, indent; } Line;
enum { L_TEXT, L_HEAD, L_SUB, L_BULLET, L_BLANK };
static char *sNotes;
static Line *sLines;
static int sLineCount;
static u16 *sLineY;                     // each line's top in the notes (px), [sLineCount] = the total height
static u8 *sScrollPic;                  // SCROLL_PIC while the page shows (NULL: plain fallback)
static u8 *sWin;                        // WIN_W x WIN_H: the window composed before it goes to VRAM
static int sScrollFx, sVelFx, sMaxScroll;   // scroll position / coasting speed (px x 16), the most it scrolls (px)
static int sShownScroll = -1;
static bool sDrag;
static int sDragY, sDragFrom, sDragLast;

static char sShownLine[160];            // the update page as last drawn
static UpdState sShownState;
static int sShownPct = -1;

// ------------------------------------------------------------------ drawing into the 8bpp bitmap

static u8 Nearest(int r, int g, int b)  // the picture's own colour closest to r, g, b (0..31)
{
    const u16 *pal = (const u16 *)sPic;
    int best = 0, bestD = 1 << 30;
    for (int i = 0; i < 256; i++) {
        int pr = pal[i] & 31, pg = (pal[i] >> 5) & 31, pb = (pal[i] >> 10) & 31;
        int d = (pr - r) * (pr - r) * 3 + (pg - g) * (pg - g) * 4 + (pb - b) * (pb - b) * 2;
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    return (u8)best;
}

static inline void Px(int x, int y, u8 c)
{
    if ((unsigned)x >= 256 || (unsigned)y >= 192)
        return;
    u16 *p = &sVram[(y * 256 + x) >> 1];        // VRAM takes 16-bit writes only
    *p = (x & 1) ? (u16)((*p & 0x00FF) | (c << 8)) : (u16)((*p & 0xFF00) | c);
}

static void Fill(int x, int y, int w, int h, u8 c)
{
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            Px(xx, yy, c);
}

static void Restore(int x, int y, int w, int h)  // the picture back over a box
{
    const u8 *px = (sView == VIEW_NOTES && sScrollPic ? sScrollPic : sPic) + 512;
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            if ((unsigned)xx < 256 && (unsigned)yy < 192)
                Px(xx, yy, px[yy * 256 + xx]);
}

static void RestoreAll(void)
{
    DC_FlushRange(sPic + 512, 256 * 192);
    dmaCopy(sPic + 512, sVram, 256 * 192);
}

static int GlyphW(u8 ch) { return gFontAdvance[Text_GlyphIndex(ch)]; }

static int TextW(const char *s, int n)
{
    int w = 0;
    for (int i = 0; i < n && s[i]; i++)
        w += GlyphW((u8)s[i]);
    return w;
}

static int Txt(int x, int y, const char *s, int n, u8 c)       // with a 1 px shadow; returns the x after it
{
    for (int pass = 0; pass < 2; pass++) {
        int cx = x + (pass ? 0 : 1), cy = y + (pass ? 0 : 1);
        u8 col = pass ? c : sDark;
        for (int i = 0; i < n && s[i]; i++) {
            int g = Text_GlyphIndex((u8)s[i]);
            const u8 *rows = &gFontRows[g * FONT_CELL_H];
            for (int r = 0; r < FONT_CELL_H; r++)
                for (int b = 0, bits = rows[r]; bits; b++, bits = (bits << 1) & 0xFF)
                    if (bits & 0x80)
                        Px(cx + b, cy + r, col);
            cx += gFontAdvance[g];
        }
    }
    return x + TextW(s, n);
}

static void TxtRight(int rx, int y, const char *s, u8 c) { Txt(rx - TextW(s, 999), y, s, 999, c); }

static void Pill(int x, int y, int w, int h, const char *label)
{
    for (int yy = 0; yy < h; yy++) {            // rounded ends: 2 px cut at the corners
        int cut = (yy == 0 || yy == h - 1) ? 2 : (yy == 1 || yy == h - 2) ? 1 : 0;
        for (int xx = cut; xx < w - cut; xx++) {
            bool edge = yy == 0 || yy == h - 1 || xx == cut || xx == w - 1 - cut;
            Px(x + xx, y + yy, edge ? sGold : sDark);
        }
    }
    int tw = TextW(label, 999);
    Txt(x + (w - tw) / 2, y + (h - FONT_CELL_H) / 2 + 1, label, 999, sCream);
}

static bool Hit(int tx, int ty, int x, int y, int w, int h) { return tx >= x && tx < x + w && ty >= y && ty < y + h; }

static void Disc(int cx, int cy, int r, u8 c)
{
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r + r)
                Px(cx + dx, cy + dy, c);
}

// a UI icon (asset.h Asset_UiIcon: 32x32, 4bpp, 16 colours each) shrunk to S px, each pixel the picture's
// nearest colour (the box filter of subgfx.c's TreePixels)
static void Icon(u16 icon, int x0, int y0, int S)
{
    u8 src[UI_ICON_BYTES];
    Asset_UiIcon(icon, src);
    const u16 *pal = Asset_UiIconPal(icon);
    for (int ty = 0; ty < S; ty++)
        for (int tx = 0; tx < S; tx++) {
            int n = 0, r = 0, g = 0, b = 0;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) {
                    int sx = (2 * (tx * 4 + i) + 1) * 32 / (8 * S), sy = (2 * (ty * 4 + j) + 1) * 32 / (8 * S);
                    u8 by = src[((sy >> 3) * 4 + (sx >> 3)) * 32 + (sy & 7) * 4 + ((sx & 7) >> 1)];
                    u8 k = sx & 1 ? by >> 4 : by & 15;
                    if (!k)
                        continue;
                    n++;
                    r += pal[k] & 31; g += (pal[k] >> 5) & 31; b += (pal[k] >> 10) & 31;
                }
            if (n < 7)
                continue;
            Px(x0 + tx, y0 + ty, Nearest((r + n / 2) / n, (g + n / 2) / n, (b + n / 2) / n));
        }
}

static void IconButton(int x, int y, u16 icon, bool alert)
{
    Restore(x - 2, y - 6, ICON_BOX + 8, ICON_BOX + 8);     // (the badge pokes out of the top-right corner)
    Pill(x, y, ICON_BOX, ICON_BOX, "");
    Icon(icon, x + (ICON_BOX - ICON_PX) / 2, y + (ICON_BOX - ICON_PX) / 2, ICON_PX);
    if (alert) {
        int bx = x + ICON_BOX - 2, by = y + 1;
        Disc(bx, by, 5, sDark);
        Disc(bx, by, 4, sRed);
        Txt(bx - TextW("!", 1) / 2, by - FONT_CELL_H / 2, "!", 1, sCream);
    }
}

// ------------------------------------------------------------------ the main view

static bool Offered(void)
{
    UpdState s = Update_State();
    return s == UPD_AVAILABLE || s == UPD_ROM_AVAILABLE || s == UPD_READY || s == UPD_ROM_READY ||
           (s == UPD_DOWNLOADING);
}

static bool Alerting(void)              // the update icon's badge: something to fetch (not once it's downloaded)
{
    UpdState s = Update_State();
    return s == UPD_AVAILABLE || s == UPD_ROM_AVAILABLE;
}

static void LoadSeen(void)
{
    sSeen[0] = 0;
    if (!Patch_Root()[0])
        return;
    char path[96];
    snprintf(path, sizeof path, "%s/" SEEN_FILE, Patch_Root());
    FILE *f = fopen(path, "rb");
    if (!f)
        return;
    size_t n = fread(sSeen, 1, sizeof sSeen - 1, f);
    fclose(f);
    sSeen[n] = 0;
    sSeen[strcspn(sSeen, "\r\n ")] = 0;
}

static void MarkSeen(void)              // the notes were opened: this version's are read
{
    Log("notes: marking %s seen", Patch_ContentVersion());
    snprintf(sSeen, sizeof sSeen, "%s", Patch_ContentVersion());
    if (!Patch_Root()[0])
        return;
    mkdir(Patch_Root(), 0777);                  // (fails harmlessly when it's there)
    char path[96];
    snprintf(path, sizeof path, "%s/" SEEN_FILE, Patch_Root());
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fputs(sSeen, f);
    fclose(f);
    Log("notes: marked");
}

static bool NotesNew(void) { return Patch_VersionCmp(Patch_ContentVersion(), sSeen[0] ? sSeen : "0") > 0; }

static void DrawMain(void)
{
    Restore(150, 0, 106, 30);
    char v[32];
    snprintf(v, sizeof v, "v%s", Patch_ContentVersion());
    TxtRight(250, 4, v, sMuted);
    sFlag = Offered();
    if (sFlag) {
        UpdState s = Update_State();
        TxtRight(250, 16, s == UPD_READY ? "Update downloaded" : s == UPD_ROM_READY ? "New .nds downloaded"
                          : "Update available", sGold);
    }
    sNotesNew = NotesNew();
    IconButton(NOTES_X, ICON_Y, NOTES_ICON, sNotesNew);
    IconButton(SYNC_X, ICON_Y, SYNC_ICON, Alerting());
}

// ------------------------------------------------------------------ patch notes

// notes.txt (tools/pack_notes.py from docs/PATCH_NOTES.md; a patch can bring a newer one): "# " a version heading,
// "= " a group (New / Changed / Fixed), "* " a bullet, anything else plain text, an empty line a gap
static int LineH(u8 kind) { return kind == L_HEAD ? 16 : kind == L_SUB ? 13 : kind == L_BLANK ? 5 : LINE_H; }

static bool LoadNotes(void)
{
    if (sNotes)
        return sLineCount > 0;
    FILE *f = fopen(Patch_Path("notes.txt"), "rb");
    if (!f)
        return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > NOTES_MAX || !(sNotes = malloc((size_t)n + 1))) {
        fclose(f);
        return false;
    }
    n = (long)fread(sNotes, 1, (size_t)n, f);
    fclose(f);
    sNotes[n] = 0;
    int cap = 256;
    sLines = malloc(sizeof *sLines * (size_t)cap);
    if (!sLines)
        return false;
    sLineCount = 0;
    for (char *p = sNotes; *p;) {
        char *e = strchr(p, '\n');
        if (!e)
            e = p + strlen(p);
        int len = (int)(e - p);
        if (len && p[len - 1] == '\r')
            len--;
        u8 kind = L_TEXT;
        if (!len) kind = L_BLANK;
        else if (p[0] == '#' && p[1] == ' ') { kind = L_HEAD; p += 2; len -= 2; }
        else if (p[0] == '=' && p[1] == ' ') { kind = L_SUB; p += 2; len -= 2; }
        else if (p[0] == '*' && p[1] == ' ') { kind = L_BULLET; p += 2; len -= 2; }
        // word-wrap into the window (bullets indented; headings are drawn bold: a pixel wider a glyph)
        bool first = true;
        do {
            int indent = kind == L_BULLET ? INDENT : 0, w = WIN_W - 4 - indent, take = 0, lastSpace = -1, px = 0;
            while (take < len) {
                int gw = GlyphW((u8)p[take]) + (kind == L_HEAD ? 1 : 0);
                if (px + gw > w)
                    break;
                if (p[take] == ' ')
                    lastSpace = take;
                px += gw;
                take++;
            }
            if (take < len && lastSpace > 0)
                take = lastSpace;
            if (sLineCount + 1 >= cap) {
                cap *= 2;
                Line *g = realloc(sLines, sizeof *g * (size_t)cap);
                if (!g)
                    return false;
                sLines = g;
            }
            sLines[sLineCount++] = (Line){ p, (u16)take, kind == L_BULLET && !first ? (u8)L_TEXT : kind, (u8)indent };
            first = false;
            p += take;
            len -= take;
            while (len && *p == ' ') { p++; len--; }
        } while (len > 0);
        p = *e ? e + 1 : e;
    }
    while (sLineCount && sLines[sLineCount - 1].kind == L_BLANK)   // no gap at the end
        sLineCount--;
    int skip = 0;                                                     // nor at the start
    while (skip < sLineCount && sLines[skip].kind == L_BLANK)
        skip++;
    memmove(sLines, sLines + skip, sizeof *sLines * (size_t)(sLineCount - skip));
    sLineCount -= skip;
    sLineY = malloc(sizeof *sLineY * (size_t)(sLineCount + 1));
    if (!sLineY)
        return false;
    int y = 0;
    for (int i = 0; i < sLineCount; i++) {
        if (sLines[i].kind == L_HEAD && i)
            y += 4;                                                   // a version starts a little apart
        sLineY[i] = (u16)y;
        y += LineH(sLines[i].kind);
    }
    sLineY[sLineCount] = (u16)y;
    return sLineCount > 0;
}

// ink glyphs (no shadow) into a byte buffer bw x bh, clipped; buf NULL = straight onto the screen. Returns the x after.
static int Ink(u8 *buf, int bw, int bh, int x, int y, const char *s, int n, u8 c, bool bold)
{
    for (int i = 0; i < n && s[i]; i++) {
        int g = Text_GlyphIndex((u8)s[i]);
        const u8 *rows = &gFontRows[g * FONT_CELL_H];
        for (int r = 0; r < FONT_CELL_H; r++) {
            int py = y + r;
            for (int b = 0, bits = rows[r]; bits; b++, bits = (bits << 1) & 0xFF)
                if (bits & 0x80)
                    for (int k = 0; k <= (bold ? 1 : 0); k++) {
                        int px = x + b + k;
                        if (!buf)
                            Px(px, py, c);
                        else if ((unsigned)px < (unsigned)bw && (unsigned)py < (unsigned)bh)
                            buf[py * bw + px] = c;
                    }
        }
        x += gFontAdvance[g] + (bold ? 1 : 0);
    }
    return x;
}

static int InkW(const char *s, bool bold) { return TextW(s, 999) + (bold ? (int)strlen(s) : 0); }

static void HLine(u8 *buf, int bw, int bh, int x0, int x1, int y, u8 c, int dash)
{
    if ((unsigned)y >= (unsigned)bh)
        return;
    for (int x = x0 < 0 ? 0 : x0; x < x1 && x < bw; x++)
        if (!dash || (x / dash) % 2 == 0)
            buf[y * bw + x] = c;
}

static void ComposeNotes(void)          // the window at the current scroll, then into VRAM
{
    int top = sScrollFx >> 4;
    const u8 *bg = sScrollPic + 512;
    for (int r = 0; r < WIN_H; r++)
        memcpy(&sWin[r * WIN_W], &bg[(WIN_Y + r) * 256 + WIN_X], WIN_W);
    for (int i = 0; i < sLineCount; i++) {
        int ly = sLineY[i] - top;
        if (ly >= WIN_H)
            break;
        if (ly + 16 <= 0)
            continue;
        const Line *l = &sLines[i];
        switch (l->kind) {
        case L_HEAD: {                                   // "1.0.3" in red ink, bold, a faded double rule after it
            int end = Ink(sWin, WIN_W, WIN_H, 0, ly + 2, l->s, l->len, INK_HEAD, true);
            HLine(sWin, WIN_W, WIN_H, end + 5, WIN_W - 4, ly + 2 + FONT_CELL_H / 2, INK_FADE, 0);
            HLine(sWin, WIN_W, WIN_H, end + 5, WIN_W - 4, ly + 4 + FONT_CELL_H / 2, INK_FADE, 2);
            break;
        }
        case L_SUB:
            Ink(sWin, WIN_W, WIN_H, 2, ly + 1, l->s, l->len, INK_SUB, false);
            break;
        case L_BULLET: {                                 // a small ink diamond
            int cx = 4, cy = ly + 5;
            for (int k = -2; k <= 2; k++) {
                int hw = 2 - (k < 0 ? -k : k);
                HLine(sWin, WIN_W, WIN_H, cx - hw, cx + hw + 1, cy + k, INK_SUB, 0);
            }
            Ink(sWin, WIN_W, WIN_H, l->indent, ly, l->s, l->len, INK_BODY, false);
            break;
        }
        case L_TEXT:
            Ink(sWin, WIN_W, WIN_H, l->indent, ly, l->s, l->len, INK_BODY, false);
            break;
        default:
            break;
        }
    }
    DC_FlushRange(sWin, WIN_W * WIN_H);
    for (int r = 0; r < WIN_H; r++)
        dmaCopyHalfWords(3, &sWin[r * WIN_W], &sVram[((WIN_Y + r) * 256 + WIN_X) >> 1], WIN_W);
    // the scroll bar: a thin track, a thumb as long as the window is of the whole
    Restore(TRACK_X - 2, TRACK_Y0, 5, TRACK_Y1 - TRACK_Y0);
    if (sMaxScroll > 0) {
        int th = TRACK_Y1 - TRACK_Y0, total = sLineY[sLineCount];
        int len = th * WIN_H / total;
        if (len < 12)
            len = 12;
        int at = TRACK_Y0 + (th - len) * top / sMaxScroll;
        Fill(TRACK_X, TRACK_Y0, 1, th, INK_TRACK);
        Fill(TRACK_X - 1, at, 3, len, INK_THUMB);
    }
    sShownScroll = top;
}

static void DrawNotes(void)             // opens the page: the scroll picture and its palette, the title, the notes
{
    // (saw the first open freeze on hardware; each step is logged so log.txt's last line says where)
    Log("notes: open (update %d), heap free %lu KB", (int)Update_State(), (unsigned long)Log_HeapFreeKb());
    if (!sScrollPic)
        sScrollPic = Asset_Load(SCROLL_PIC, NULL);
    if (!sWin)
        sWin = malloc(WIN_W * WIN_H);
    Log("notes: picture %s", sScrollPic && sWin ? "loaded" : "MISSING");
    if (!sScrollPic || !sWin) {                          // (no picture: a plain dark page in the title's colours)
        free(sScrollPic);
        sScrollPic = NULL;
        Fill(0, 0, 256, 192, sDark);
        Txt(BODY_X, 4, "Patch notes", 999, sGold);
        Txt(BODY_X, BODY_Y, "No patch notes", 999, sMuted);
        return;
    }
    DC_FlushRange(sScrollPic, 512 + 256 * 192);
    dmaCopy(sScrollPic, BG_PALETTE_SUB, 512);
    dmaCopy(sScrollPic + 512, sVram, 256 * 192);
    Ink(NULL, 0, 0, 128 - InkW("Patch notes", true) / 2, TITLE_Y, "Patch notes", 999, INK_HEAD, true);
    sScrollFx = sVelFx = 0;
    sDrag = false;
    Log("notes: picture shown");
    bool any = LoadNotes();
    Log("notes: text %s, %d lines", any ? "loaded" : "MISSING", sLineCount);
    sMaxScroll = any ? sLineY[sLineCount] - WIN_H : 0;
    if (sMaxScroll < 0)
        sMaxScroll = 0;
    ComposeNotes();
    Log("notes: drawn");
    if (!any)
        Ink(NULL, 0, 0, 128 - InkW("No patch notes", false) / 2, WIN_Y + 8, "No patch notes", 999, INK_FADE, false);
}

static void ScrollTo(int fx)
{
    if (fx < 0) {
        fx = 0;
        sVelFx = 0;
    }
    if (fx > sMaxScroll * 16) {
        fx = sMaxScroll * 16;
        sVelFx = 0;
    }
    sScrollFx = fx;
}

// once a frame on the notes page: true = close it
static bool NotesUpdate(u16 down, u16 held)
{
    bool tap = down & KEY_TOUCH;
    touchPosition t = { 0 };
    if (held & KEY_TOUCH)
        touchRead(&t);
    int dx = t.px - SEAL_X, dy = t.py - SEAL_Y;
    if ((down & KEY_B) || (tap && dx * dx + dy * dy <= SEAL_R * SEAL_R))
        return true;
    if (!sScrollPic)
        return false;
    if (tap && t.px >= PAPER_X0 && t.px < PAPER_X1 && t.py >= WIN_Y - 4) {   // grab the paper
        sDrag = true;
        sDragY = sDragLast = t.py;
        sDragFrom = sScrollFx;
        sVelFx = 0;
    }
    if (sDrag && (held & KEY_TOUCH)) {
        ScrollTo(sDragFrom - (t.py - sDragY) * 16);
        sVelFx = (sDragLast - t.py) * 16;                  // this frame's movement: the coast on release
        sDragLast = t.py;
    } else {
        sDrag = false;
        if (held & (KEY_UP | KEY_DOWN)) {
            sVelFx = 0;
            ScrollTo(sScrollFx + (held & KEY_DOWN ? 48 : -48));
        } else if (down & (KEY_L | KEY_R | KEY_LEFT | KEY_RIGHT)) {
            sVelFx = 0;
            ScrollTo(sScrollFx + (down & (KEY_R | KEY_RIGHT) ? 1 : -1) * (WIN_H - 2 * LINE_H) * 16);
        } else if (sVelFx) {
            ScrollTo(sScrollFx + sVelFx);
            sVelFx = sVelFx * 7 / 8;
            if (sVelFx > -4 && sVelFx < 4)
                sVelFx = 0;
        }
    }
    if ((sScrollFx >> 4) != sShownScroll)
        ComposeNotes();
    return false;
}

static void NotesClose(void)            // back to the title picture and its palette
{
    free(sScrollPic);
    sScrollPic = NULL;
    dmaCopy(sPic, BG_PALETTE_SUB, 512);
}

// ------------------------------------------------------------------ the update page

static const char *ActionLabel(void)
{
    switch (Update_State()) {
    case UPD_AVAILABLE:
    case UPD_ROM_AVAILABLE: return "Download";
    case UPD_CHECKING:
    case UPD_DOWNLOADING:
    case UPD_READY:
    case UPD_ROM_READY:     return NULL;
    default:                return Update_HasServer() ? "Check" : NULL;
    }
}

#define STATUS_Y (BODY_Y + 4 + 2 * LINE_H)

static void DrawSync(bool full)         // full: the whole page; else only the state below the version line
{
    if (full) {
        Fill(0, 0, 256, 192, sDark);
        Txt(BODY_X, 4, "Sync", 999, sGold);
        char buf[64];
        if (Patch_Status() == PATCH_ON)
            snprintf(buf, sizeof buf, "This version: %s (ROM %s)", Patch_ContentVersion(), GAME_VERSION);
        else
            snprintf(buf, sizeof buf, "This version: %s", GAME_VERSION);
        Txt(BODY_X, BODY_Y + 4, buf, 999, sCream);
        Txt(BODY_X, BODY_Y + 4 + LINE_H, Update_FreeLine(), 999, sMuted);   // the SD card's room
    } else {
        Fill(0, STATUS_Y, 256, 192 - STATUS_Y, sDark);
    }
    UpdState st = Update_State();
    const char *line = st == UPD_IDLE ? (Update_HasServer() ? "Not checked yet" : "No update server set") : Update_Line();
    // the state, wrapped
    int y = STATUS_Y;
    for (const char *p = line; *p && y < ROW_Y - 30;) {
        int n = (int)strlen(p), take = n, px = 0, sp = -1;
        for (int i = 0; i < n; i++) {
            px += GlyphW((u8)p[i]);
            if (p[i] == ' ')
                sp = i;
            if (px > BODY_W) {
                take = sp > 0 ? sp : i;
                break;
            }
        }
        u8 c = st == UPD_FAILED ? sMuted : (st == UPD_AVAILABLE || st == UPD_ROM_AVAILABLE) ? sGold : sCream;
        Txt(BODY_X, y, p, take, c);
        y += LINE_H;
        p += take;
        while (*p == ' ')
            p++;
    }
    if (st == UPD_DOWNLOADING) {                // a progress bar
        int w = 200, f = w * Update_Percent() / 100;
        Fill(BODY_X, y + 6, w, 6, sEdge);
        Fill(BODY_X, y + 6, f, 6, sGold);
        y += 14;
    }
    // (1.0.21) the connection, step by step: what worked, what it's on, where it stopped
    y += 4;
    for (int i = 0; y <= ROW_Y - 14; i++) {
        const char *name, *info;
        int s = Update_NetStep(i, &name, &info);
        if (s < 0)
            break;
        if (!s)
            continue;
        char b[64];
        snprintf(b, sizeof b, "%s %s: %s", s == 2 ? "+" : s == 3 ? "x" : "-", name, info);
        Txt(BODY_X, y, b, 999, s == 2 ? sCream : s == 3 ? sRed : sMuted);
        y += LINE_H;
    }
    const char *act = ActionLabel();
    if (act)
        Pill(ACT_X, ROW_Y, ACT_W, ROW_H, act);
    Pill(BACK_X, ROW_Y, BACK_W, ROW_H, "Back");
    snprintf(sShownLine, sizeof sShownLine, "%s", Update_Line());
    sShownState = st;
    sShownPct = Update_Percent();
}

// ------------------------------------------------------------------ open / update / close

void TitleMenu_Open(u16 *vram, const u8 *pic)
{
    sVram = vram;
    sPic = pic;
    sGold = Nearest(30, 24, 10);
    sCream = Nearest(31, 29, 24);
    sDark = Nearest(2, 3, 5);
    sMuted = Nearest(19, 19, 21);
    sEdge = Nearest(9, 10, 14);
    sRed = Nearest(27, 5, 4);
    LoadSeen();
    sView = VIEW_MAIN;
    // (the freezes on a real 3DS came with the quiet check every start ran;
    // Wi-Fi now comes on only for Check / Download on the Sync page or in Save & Options)
    DrawMain();
}

static void Show(int view)
{
    if (sView == VIEW_NOTES && view != VIEW_NOTES)
        NotesClose();
    sView = view;
    if (view == VIEW_MAIN) {
        RestoreAll();
        DrawMain();
    } else if (view == VIEW_NOTES) {
        DrawNotes();
    } else {
        DrawSync(true);
    }
}

bool TitleMenu_Update(void)
{
    u16 down = keysDown();
    touchPosition t = { 0 };
    bool tap = down & KEY_TOUCH;
    if (tap)
        touchRead(&t);
    switch (sView) {
    case VIEW_MAIN:
        if (Offered() != sFlag)
            DrawMain();                         // the quiet check answered
        if ((tap && Hit(t.px, t.py, NOTES_X - 2, ICON_Y - 4, ICON_BOX + 4, ICON_BOX + 8)) || (down & KEY_X)) {
            Sfx_Play(SND_MENU_OPEN);
            if (sNotesNew)
                MarkSeen();
            Show(VIEW_NOTES);
            return false;
        }
        if ((tap && Hit(t.px, t.py, SYNC_X - 2, ICON_Y - 4, ICON_BOX + 6, ICON_BOX + 8)) || (down & KEY_Y)) {
            Sfx_Play(SND_MENU_OPEN);
            UpdState s = Update_State();
            if (s == UPD_IDLE || s == UPD_FAILED || s == UPD_UP_TO_DATE)
                Update_Check();
            Show(VIEW_SYNC);
            return false;
        }
        return (down & (KEY_A | KEY_B | KEY_START)) || tap;
    case VIEW_NOTES:
        if (NotesUpdate(down, keysHeld())) {
            Sfx_Play(SND_MENU_CLOSE);
            Show(VIEW_MAIN);
        }
        return false;
    default:
        if ((down & KEY_B) || (tap && Hit(t.px, t.py, BACK_X, ROW_Y, BACK_W, ROW_H))) {
            Sfx_Play(SND_MENU_CLOSE);
            Show(VIEW_MAIN);
            return false;
        }
        if ((down & KEY_A) || (tap && Hit(t.px, t.py, ACT_X, ROW_Y, ACT_W, ROW_H))) {
            const char *act = ActionLabel();
            if (act) {
                Sfx_Play(SND_MENU_OPEN);
                if (Update_State() == UPD_AVAILABLE || Update_State() == UPD_ROM_AVAILABLE)
                    Title_Updating();       // everything let go, the Updating screen (never returns)
                else
                    Update_Check();
                DrawSync(false);
            }
            return false;
        }
        if (Update_State() != sShownState || strcmp(Update_Line(), sShownLine) ||
            (Update_State() == UPD_DOWNLOADING && Update_Percent() != sShownPct))
            DrawSync(Update_State() != sShownState);  // (a new state: the free space line too)
        return false;
    }
}

void TitleMenu_Drop(void)                       // the notes' memory (Title_Updating)
{
    if (sView == VIEW_NOTES)
        NotesClose();
    free(sNotes);
    free(sLines);
    free(sLineY);
    free(sWin);
    sNotes = NULL;
    sLines = NULL;
    sLineY = NULL;
    sWin = NULL;
}

void TitleMenu_Close(void)
{
    free(sNotes);
    free(sLines);
    free(sLineY);
    free(sWin);
    if (sView == VIEW_NOTES)
        NotesClose();
    sView = VIEW_MAIN;
    sNotes = NULL;
    sLines = NULL;
    sLineY = NULL;
    sWin = NULL;
    sLineCount = 0;
    Update_Stop();                              // Wi-Fi off unless a check or download is still going
}
