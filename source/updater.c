// The Updating screen: see updater.h.
#include "updater.h"
#include <stdio.h>
#include <string.h>
#include "gen/assets.h"
#include "lid.h"
#include "log.h"
#include "patch.h"
#include "text.h"
#include "update.h"
#include "version.h"

#define MARKER      "update_next.txt"
#define RETRY_FRAMES 300                // a retry waits this long for the last Wi-Fi session to wind down
#define BAR_X       28
#define BAR_Y       92
#define BAR_W       200
#define BAR_H       10
#define BTN_X       78
#define BTN_Y       164
#define BTN_W       100
#define BTN_H       20

enum { C_BACK, C_GOLD, C_CREAM, C_MUTED, C_EDGE, C_RED };

static u16 *sVram;

static void Px(int x, int y, u8 c)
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

static int TextW(const char *s, int n)
{
    int w = 0;
    for (int i = 0; i < n && s[i]; i++)
        w += gFontAdvance[Text_GlyphIndex((u8)s[i])];
    return w;
}

static void Mid(int y, const char *s, int n, u8 c)     // centred
{
    int x = (256 - TextW(s, n)) / 2;
    for (int i = 0; i < n && s[i]; i++) {
        int g = Text_GlyphIndex((u8)s[i]);
        const u8 *rows = &gFontRows[g * FONT_CELL_H];
        for (int r = 0; r < FONT_CELL_H; r++)
            for (int b = 0, bits = rows[r]; bits; b++, bits = (bits << 1) & 0xFF)
                if (bits & 0x80)
                    Px(x + b, y + r, c);
        x += gFontAdvance[g];
    }
}

static const char *Button(UpdState st)
{
    return st == UPD_FAILED ? "Try again" : st == UPD_AVAILABLE || st == UPD_ROM_AVAILABLE ? "Download" : NULL;
}

static void Draw(UpdState st, const char *line, int pct, bool full)
{
    if (full) {
        Fill(0, 0, 256, 192, C_BACK);
        Mid(26, st == UPD_FAILED ? "Update stopped" : st == UPD_READY || st == UPD_ROM_READY ? "Update ready"
                : st == UPD_UP_TO_DATE ? "Up to date" : "Updating", 99, C_GOLD);
        Fill(BAR_X, 42, BAR_W, 1, C_EDGE);
        const char *b = Button(st);
        if (b) {
            Fill(BTN_X, BTN_Y, BTN_W, BTN_H, C_GOLD);
            Fill(BTN_X + 1, BTN_Y + 1, BTN_W - 2, BTN_H - 2, C_BACK);
            Mid(BTN_Y + (BTN_H - FONT_CELL_H) / 2 + 1, b, 99, C_CREAM);
        }
        if (st == UPD_READY || st == UPD_ROM_READY || st == UPD_FAILED || st == UPD_UP_TO_DATE)
            Mid(146, "Restart the game to play", 99, C_MUTED);
        if (st == UPD_DOWNLOADING) {
            Fill(BAR_X, BAR_Y, BAR_W, BAR_H, C_EDGE);
            Fill(BAR_X + 1, BAR_Y + 1, BAR_W - 2, BAR_H - 2, C_BACK);
        }
    } else {
        Fill(0, 54, 256, 36, C_BACK);
    }
    int y = 56;
    for (const char *p = line; *p && y <= 78;) {       // wrapped to three lines
        int n = (int)strlen(p), take = n, px = 0, sp = -1;
        for (int i = 0; i < n; i++) {
            px += gFontAdvance[Text_GlyphIndex((u8)p[i])];
            if (p[i] == ' ')
                sp = i;
            if (px > 228) {
                take = sp > 0 ? sp : i;
                break;
            }
        }
        Mid(y, p, take, st == UPD_FAILED ? C_RED : C_CREAM);
        y += 11;
        p += take;
        while (*p == ' ')
            p++;
    }
    if (st == UPD_DOWNLOADING) {
        int w = (BAR_W - 4) * (pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100;
        Fill(BAR_X + 2, BAR_Y + 2, w, BAR_H - 4, C_GOLD);
        Fill(BAR_X + 2 + w, BAR_Y + 2, BAR_W - 4 - w, BAR_H - 4, C_BACK);
    }
}

void Updater_Run(bool start)
{
    Update_Alone();
    setBrightness(1, -16);                              // the top screen dark
    setBrightness(2, 0);
    videoSetMode(MODE_0_2D);
    videoSetModeSub(MODE_5_2D);
    vramSetBankC(VRAM_C_SUB_BG);
    sVram = (u16 *)bgGetGfxPtr(bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0));
    dmaFillHalfWords(0, sVram, 256 * 192);
    static const u16 kPal[] = { RGB15(2, 3, 5), RGB15(30, 24, 10), RGB15(31, 29, 24), RGB15(19, 19, 21),
                                RGB15(9, 10, 14), RGB15(31, 12, 9) };
    for (int i = 0; i < 6; i++)
        BG_PALETTE_SUB[i] = kPal[i];
    Log("updating screen (%s), heap free %lu KB, largest block %lu KB", start ? "title" : "start-up",
        (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());

    bool take = true;                                   // take the next offer; a whole .nds (minutes) only when asked
    int retry = start ? 0 : RETRY_FRAMES;
    UpdState shown = (UpdState)-1;
    char line[160] = "";
    int pct = -1;
    for (;;) {
        Update_WaitVBlank();
        Update_Tick();
        scanKeys();
        Lid_Check(false);
        UpdState st = Update_State();
        if (retry > 0) {                                // (nothing happens while the last session winds down)
            retry--;
            Update_Check();
            st = Update_State();
            if (st == UPD_CHECKING)
                retry = 0;
        }
        if (take && (st == UPD_AVAILABLE || (st == UPD_ROM_AVAILABLE && (start || Update_IsDelta())))) {
            take = start = false;
            Update_Download();
            st = Update_State();
        }
        u16 down = keysDown();
        if (down & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            if (t.px >= BTN_X && t.px < BTN_X + BTN_W && t.py >= BTN_Y && t.py < BTN_Y + BTN_H)
                down |= KEY_A;
        }
        if ((down & KEY_A) && Button(st)) {
            if (st == UPD_FAILED) {
                take = true;
                retry = RETRY_FRAMES;
            } else {
                Update_Download();
            }
            st = Update_State();
        }
        const char *now = Update_Line();
        int p = Update_Percent();
        if (st != shown || strcmp(now, line) || (st == UPD_DOWNLOADING && p != pct)) {
            bool full = st != shown;
            shown = st;
            pct = p;
            snprintf(line, sizeof line, "%s", now);
            Draw(st, line, pct, full);
        }
    }
}

static void MarkerPath(char *out, size_t n) { snprintf(out, n, "%s/" MARKER, Patch_Root()); }

bool Updater_AtNextStart(void)
{
    char path[96];
    MarkerPath(path, sizeof path);
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fprintf(f, "%s\n", GAME_VERSION) > 0;
    ok &= fclose(f) == 0;
    Log("updating at the next start: %s", ok ? "noted" : "couldn't write");
    return ok;
}

void Updater_Boot(void)
{
    char path[96], ver[24] = "";
    MarkerPath(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f)
        return;
    if (fgets(ver, sizeof ver, f))
        ver[strcspn(ver, "\r\n")] = 0;
    fclose(f);
    if (remove(path) != 0)                              // once: the start after this one plays, however it goes
        return;                                         // (a card that can't be written: straight into the game)
    if (!strcmp(ver, GAME_VERSION))                     // (else this ROM is another one by now)
        Updater_Run(false);
}
