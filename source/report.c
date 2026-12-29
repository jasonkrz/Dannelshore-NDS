// Bug reports: see report.h and docs/BUG_REPORT.md.
#include "report.h"
#include "testmode.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "asset.h"
#include "autohunt.h"
#include "bossfight.h"
#include "enhance.h"
#include "game.h"
#include "gfx.h"
#include "inventory.h"
#include "level.h"
#include "log.h"
#include "mob.h"
#include "npc.h"
#include "patch.h"
#include "player.h"
#include "quest.h"
#include "save.h"
#include "scene.h"
#include "sfx.h"
#include "text.h"
#include "ui_common.h"
#include "update.h"
#include "version.h"
#include "voice.h"
#include "wardrobe.h"
#include "watchdog.h"

const char *const gRepKind[RKINDS] = { "Graphics", "Sound", "Item", "Quest", "Stuck", "Other" };

#define PIECE       4096
#define FRESH_S     (30 * 60)
#define PART_BYTES  16384                   // one POST (update.c's buffer)
#define TICKET_MAX  (512u * 1024)           // tools/ticket_host refuses more
#define PART_TRIES  3

// now.bin: CapHead, then the top screen's (palettes, sprites, banks A B E F G), the photo, the bottom's (palettes, sprites,
// banks C D H I), the two thumbnails. tools/ticket_read.py reads the same offsets.
typedef struct {
    char magic[4];                          // "DCAP"
    u16 version;
    u8 bottom, photo;                       // what is in it
    u32 when;
    u32 dispcnt[2];                         // main, sub
    u16 bgcnt[8];                           // main 0-3, sub 0-3
    s32 bg[8][5];                           // angle, scaleX, scaleY, scrollX, scrollY (libnds bgState: the registers can't be read)
    s32 bgCentre[8][2];
    u16 win[2][6];                          // sub: H0 H1 V0 V1; both: WININ, WINOUT
    u16 blend[2][3];                        // BLDCNT, BLDALPHA, brightness
    u8 _p[512 - 296];
} CapHead;
_Static_assert(sizeof(CapHead) == 512, "tools/ticket_read.py CAP");

typedef struct { u32 lcd, bytes; u8 bank; } Bank;
#define KB(n) ((n) * 1024u)
static const Bank kBank[9] = {
    { 0x06800000, KB(128), 'A' }, { 0x06820000, KB(128), 'B' }, { 0x06880000, KB(64), 'E' }, { 0x06890000, KB(16), 'F' },
    { 0x06894000, KB(16), 'G' }, { 0x06840000, KB(128), 'C' }, { 0x06860000, KB(128), 'D' }, { 0x06898000, KB(32), 'H' },
    { 0x068A0000, KB(16), 'I' },
};
#define TOP_BANKS  5
#define TOP_AT     512u
#define TOP_LEN    (2048u + KB(352))        // palettes 1 KB, sprites 1 KB, A B E F G
#define PHOTO_AT   (TOP_AT + TOP_LEN)
#define PHOTO_LEN  (256u * 192 * 2)
#define BOT_AT     (PHOTO_AT + PHOTO_LEN)
#define BOT_LEN    (2048u + KB(304))
#define THUMB_AT   (BOT_AT + BOT_LEN)
#define THUMB_LEN  (REP_THUMB_W * REP_THUMB_H * 2u)

static u32 sWhen;                           // the picture's time (0 = none this run)
static bool sBottom, sPhoto;

static const char *Path(const char *name)
{
    static char p[160];
    snprintf(p, sizeof p, "%s/report/%s", Patch_Root(), name);
    return p;
}

static bool Folder(void)
{
    if (!Patch_Root()[0])
        return false;
    mkdir(Patch_Root(), 0777);
    char p[128];
    snprintf(p, sizeof p, "%s/report", Patch_Root());
    mkdir(p, 0777);                         // (fails harmlessly when it's there)
    return true;
}

// ------------------------------------------------------------------ L + R + Start

#define L_WAIT 30                           // L's item, when it can't be taken back, is used as L comes up; held alone, after this
static u8 sLWait;
static bool sLSip;                          // this press of L drank something that can be put back

u16 Report_Keys(u16 held, u16 down)
{
    if (!(held & KEY_L)) {
        sLSip = false;
        if (sLWait) {                       // let go: it was only L
            sLWait = 0;
            down |= KEY_L;
        }
    } else if (down & KEY_L) {
        // a plain potion is drunk at once; anything else, or L pressed with R already down, waits for L to come up
        if ((held & KEY_R) || !Player_SipPlain()) {
            sLWait = L_WAIT;
            down &= ~KEY_L;
        } else {
            Player_SipArm();
            sLSip = true;
        }
    } else if (sLWait && !(held & KEY_R) && !--sLWait)
        down |= KEY_L;
#if !defined(MG_TOUR) && !defined(UI_TOUR)
    if ((down & KEY_START) && (held & (KEY_L | KEY_R)) == (KEY_L | KEY_R)) {
        down &= ~(KEY_START | KEY_L);
        sLWait = 0;
        if (sLSip)
            Player_SipUndo();
        sLSip = false;
        bool ok = Report_Take(true);
        Ui_ToastNow(ok ? "Picture taken" : "Couldn't write to the SD card", ok ? TC_GREEN : TC_RED);
    }
#endif
    return down;
}

// ------------------------------------------------------------------ what a screen shows, sampled in software (thumbnails)

typedef struct {
    u32 dc;
    volatile u16 *cnt;
    u32 bgv, objv;                          // VRAM as the engine sees it
    const u16 *bgp, *objp, *bgx, *objx;     // palettes, extended palettes (LCD mode; NULL = none)
    const u16 *oam;
    const BgState *st;
} Engine;

static void BgLine(const Engine *e, int n, int y, u16 *col, u8 *pri, int step)
{
    u16 c = e->cnt[n];
    int mode = (int)(e->dc & 7);
    bool text = n < 2 || (n == 2 && (mode == 0 || mode == 1 || mode == 3)) || (n == 3 && mode == 0);
    bool sub = e->cnt == (volatile u16 *)0x04001008;
    u32 mapB = e->bgv + (c >> 8 & 31) * 2048 + (sub || !text ? 0 : (e->dc >> 27 & 7) * 65536);
    u32 tileB = e->bgv + (c >> 2 & 15) * 16384 + (sub ? 0 : (e->dc >> 24 & 7) * 65536);
    u8 p = c & 3;
    if (text) {
        int w = c & 0x4000 ? 512 : 256, h = c & 0x8000 ? 512 : 256;
        int sy = (y + (int)(e->st[n].scrollY >> 8)) & (h - 1), sx0 = (int)(e->st[n].scrollX >> 8);
        int slot = n + (n < 2 && (c & 0x2000) ? 2 : 0);
        const u16 *x8 = (e->dc & BIT(30)) && e->bgx ? e->bgx + slot * 4096 : NULL;
        for (int i = 0; i < 256 / step; i++) {
            int sx = (sx0 + i * step) & (w - 1);
            u32 blk = (u32)(sx >> 8) + (sy >> 8) * (w == 512 ? 2 : 1);
            u16 m = ((const volatile u16 *)(mapB + blk * 2048))[(sy >> 3 & 31) * 32 + (sx >> 3 & 31)];
            int tx = m & 0x400 ? 7 - (sx & 7) : sx & 7, ty = m & 0x800 ? 7 - (sy & 7) : sy & 7, pal = m >> 12;
            u32 v;
            u16 rgb;
            if (c & 0x80) {
                v = ((const volatile u16 *)(tileB + (m & 1023) * 64))[(ty * 8 + tx) >> 1] >> (tx & 1) * 8 & 255;
                rgb = x8 ? x8[pal * 256 + v] : e->bgp[v];
            } else {
                v = ((const volatile u16 *)(tileB + (m & 1023) * 32))[(ty * 8 + tx) >> 2] >> (tx & 3) * 4 & 15;
                rgb = e->bgp[pal * 16 + v];
            }
            if (v && p <= pri[i]) {
                col[i] = rgb;
                pri[i] = p;
            }
        }
    } else if (c & 0x80) {                  // a bitmap: 16 bit or 256 colours
        static const u16 kW[4] = { 128, 256, 512, 512 }, kH[4] = { 128, 256, 256, 512 };
        int w = kW[c >> 14], h = kH[c >> 14];
        u32 base = e->bgv + (c >> 8 & 31) * 16384;
        int sy = (int)((e->st[n].scrollY + y * e->st[n].scaleY) >> 8);
        for (int i = 0; i < 256 / step; i++) {
            int sx = (int)((e->st[n].scrollX + i * step * e->st[n].scaleX) >> 8), qy = sy;
            if (c & 0x2000) {
                sx &= w - 1;
                qy &= h - 1;
            } else if (sx < 0 || qy < 0 || sx >= w || qy >= h)
                continue;
            u16 v = ((const volatile u16 *)base)[c & 4 ? qy * w + sx : (qy * w + sx) >> 1];
            if (!(c & 4))
                v = v >> (sx & 1) * 8 & 255;
            if ((c & 4 ? v & 0x8000 : v) && p <= pri[i]) {
                col[i] = c & 4 ? v : e->bgp[v];
                pri[i] = p;
            }
        }
    }
}

static void ObjLine(const Engine *e, int y, u16 *col, u8 *pri, int step)
{
    static const u8 kW[3][4] = { { 8, 16, 32, 64 }, { 16, 32, 32, 64 }, { 8, 8, 16, 32 } };
    u32 unit = 32u << (e->dc >> 20 & 3);
    for (int i = 127; i >= 0; i--) {
        u16 a0 = e->oam[i * 4], a1 = e->oam[i * 4 + 1], a2 = e->oam[i * 4 + 2];
        bool aff = a0 & 0x100;
        int shape = a0 >> 14, size = a1 >> 14;
        if (shape == 3 || (!aff && (a0 & 0x200)) || (a0 >> 10 & 3) >= 2)
            continue;
        int w = kW[shape][size], h = kW[shape == 0 ? 0 : 3 - shape][size], bw = w, bh = h;
        if (aff && (a0 & 0x200)) {
            bw *= 2;
            bh *= 2;
        }
        int oy = a0 & 255, ox = a1 & 511;
        if (ox >= 256)
            ox -= 512;
        int ly = (y - oy) & 255;
        if (ly >= bh)
            continue;
        s32 pa = 256, pb = 0, pc = 0, pd = 256;
        if (aff) {
            const s16 *m = (const s16 *)(e->oam + (a1 >> 9 & 31) * 16);
            pa = m[3], pb = m[7], pc = m[11], pd = m[15];
        } else {
            if (a1 & 0x1000) pa = -256;
            if (a1 & 0x2000) pd = -256;
        }
        u8 p = a2 >> 10 & 3;
        u32 base = e->objv + (a2 & 1023) * unit;
        for (int k = ox <= 0 ? 0 : (ox + step - 1) / step; k < 256 / step && k * step < ox + bw; k++) {
            if (p > pri[k])
                continue;
            int dx = k * step - ox - bw / 2, dy = ly - bh / 2, tx, ty;
            if (aff) {
                tx = (int)((pa * dx + pb * dy) >> 8) + w / 2;
                ty = (int)((pc * dx + pd * dy) >> 8) + h / 2;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h)
                    continue;
            } else {
                tx = pa < 0 ? w - 1 - (k * step - ox) : k * step - ox;
                ty = pd < 0 ? h - 1 - ly : ly;
            }
            u32 t = (u32)((ty >> 3) * (w >> 3) + (tx >> 3)), v;
            u16 rgb;
            if (a0 & 0x2000) {
                v = ((const volatile u16 *)(base + t * 64))[((ty & 7) * 8 + (tx & 7)) >> 1] >> (tx & 1) * 8 & 255;
                rgb = (e->dc & BIT(31)) && e->objx ? e->objx[(a2 >> 12) * 256 + v] : e->objp[v];
            } else {
                v = ((const volatile u16 *)(base + t * 32))[((ty & 7) * 8 + (tx & 7)) >> 2] >> (tx & 3) * 4 & 15;
                rgb = e->objp[(a2 >> 12) * 16 + v];
            }
            if (v) {
                col[k] = rgb;
                pri[k] = p;
            }
        }
    }
}

// 64 x 48 averaged from every second pixel, a row of it at a time
static bool ThumbOf(bool sub, FILE *f)
{
    Engine e = sub ? (Engine){ REG_DISPCNT_SUB, (volatile u16 *)0x04001008, 0x06200000, 0x06600000, BG_PALETTE_SUB, SPRITE_PALETTE_SUB,
                               VRAM_H, VRAM_I, OAM_SUB, bgState + 4 }
                   : (Engine){ REG_DISPCNT, (volatile u16 *)0x04000008, 0x06000000, 0x06400000, BG_PALETTE, SPRITE_PALETTE, NULL, VRAM_F,
                               OAM, bgState };
    if (sub) {
        vramSetBankH(VRAM_H_LCD);
        vramSetBankI(VRAM_I_LCD);
    } else
        vramSetBankF(VRAM_F_LCD);
    bool ok = true;
    for (int y = 0; ok && y < REP_THUMB_H; y++) {
        u16 out[REP_THUMB_W], col[2][128];
        for (int r = 0; r < 2; r++) {
            u8 pri[128];
            for (int i = 0; i < 128; i++) {
                col[r][i] = e.bgp[0];
                pri[i] = 4;
            }
            for (int n = 3; n >= 0; n--)
                if (e.dc & BIT(8 + n))
                    BgLine(&e, n, y * 4 + r * 2 + 1, col[r], pri, 2);
            if (e.dc & BIT(12))
                ObjLine(&e, y * 4 + r * 2 + 1, col[r], pri, 2);
        }
        for (int x = 0; x < REP_THUMB_W; x++) {
            u32 a = 0, b = 0, c = 0;
            for (int k = 0; k < 4; k++) {
                u16 q = col[k >> 1][x * 2 + (k & 1)];
                a += q & 31;
                b += q >> 5 & 31;
                c += q >> 10 & 31;
            }
            out[x] = (u16)((a + 2) / 4 | ((b + 2) / 4) << 5 | ((c + 2) / 4) << 10);
        }
        ok = fwrite(out, 1, sizeof out, f) == sizeof out;
    }
    if (sub) {
        vramSetBankH(VRAM_H_SUB_BG_EXT_PALETTE);
        vramSetBankI(VRAM_I_SUB_SPRITE_EXT_PALETTE);
    } else
        vramSetBankF(VRAM_F_SPRITE_EXT_PALETTE);
    return ok;
}

// ------------------------------------------------------------------ the capture

static u32 BankMapped(const Bank *b)        // where the CPU reads it while the screens go on (0: only in LCD mode)
{
    switch (b->bank) {
    case 'A': return 0x06000000;
    case 'B': return 0x06420000;
    case 'E': return 0x06400000;
    case 'G': return 0x06410000;
    case 'C': return 0x06200000;
    case 'D': return 0x06600000;
    default:  return 0;
    }
}

static void Lcd(u8 bank, bool on)
{
    if (bank == 'F')
        vramSetBankF(on ? VRAM_F_LCD : VRAM_F_SPRITE_EXT_PALETTE);
    else if (bank == 'H')
        vramSetBankH(on ? VRAM_H_LCD : VRAM_H_SUB_BG_EXT_PALETTE);
    else if (bank == 'I')
        vramSetBankI(on ? VRAM_I_LCD : VRAM_I_SUB_SPRITE_EXT_PALETTE);
}

static void Copy16(volatile u16 *d, const volatile u16 *s, u32 bytes)
{
    for (u32 i = 0; i < bytes / 2; i++)
        d[i] = s[i];
}

static bool Put(FILE *f, const volatile void *src, u32 bytes, u16 *buf)
{
    for (u32 at = 0; at < bytes; at += PIECE) {
        u32 n = bytes - at < PIECE ? bytes - at : PIECE;
        Copy16(buf, (const volatile u16 *)((const volatile u8 *)src + at), n);
        if (fwrite(buf, 1, n, f) != n)
            return false;
    }
    return true;
}

static bool PutBank(FILE *f, const Bank *b, u16 *buf)
{
    u32 at = BankMapped(b);
    Watchdog_Feed();
    if (at)
        return Put(f, (const volatile void *)at, b->bytes, buf);
    for (u32 o = 0; o < b->bytes; o += PIECE) {     // an extended palette: out of the screens' hands within the vblank
        Update_WaitVBlank();
        Lcd(b->bank, true);
        dmaCopyWords(3, (const void *)(b->lcd + o), buf, PIECE);
        Lcd(b->bank, false);
        if (fwrite(buf, 1, PIECE, f) != PIECE)
            return false;
    }
    return true;
}

// Bank C (the bottom screen) as the card has it, compared with (put = false) or put back into (true) VRAM
static bool CardC(FILE *f, bool put, u16 *buf)
{
    volatile u16 *v = (volatile u16 *)(put ? 0x06840000 : 0x06200000);
    if (fseek(f, (long)(BOT_AT + 2048), SEEK_SET))
        return false;
    for (u32 o = 0; o < KB(128); o += PIECE) {
        if (fread(buf, 1, PIECE, f) != PIECE)
            return false;
        if (put)
            Copy16(v + o / 2, buf, PIECE);
        else
            for (int i = 0; i < PIECE / 2; i++)
                if (v[o / 2 + i] != buf[i])
                    return false;
    }
    return true;
}

// The top screen as it really was, per-line effects and all: bank C is lent to the display capture for one frame. Only
// when the card gives it back exactly.
static bool Photo(FILE *f, u16 *buf)
{
    if (!CardC(f, false, buf)) {
        Log("report: no photo, the card's copy differs");
        return false;
    }
    vramSetBankC(VRAM_C_LCD);
    Update_WaitVBlank();
    REG_DISPCAPCNT = DCAP_ENABLE | DCAP_MODE(DCAP_MODE_A) | DCAP_SRC_A(DCAP_SRC_A_COMPOSITED) | DCAP_SIZE(DCAP_SIZE_256x192) |
                     DCAP_OFFSET(0) | DCAP_BANK(DCAP_BANK_VRAM_C) | DCAP_A(16);
    for (int k = 0; k < 4 && (k < 1 || (REG_DISPCAPCNT & DCAP_ENABLE)); k++)
        Update_WaitVBlank();
    const volatile u16 *px = (const volatile u16 *)0x06840000;
    bool ok = !(REG_DISPCAPCNT & DCAP_ENABLE) && !fseek(f, (long)PHOTO_AT, SEEK_SET) && Put(f, px, PHOTO_LEN, buf);
    if (ok && !fseek(f, (long)THUMB_AT, SEEK_SET))      // 4 x 4 averaged
        for (int y = 0; ok && y < REP_THUMB_H; y++) {
            for (int x = 0; x < REP_THUMB_W; x++) {
                u32 a = 0, b = 0, c = 0;
                for (int k = 0; k < 16; k++) {
                    u16 q = px[(y * 4 + (k >> 2)) * 256 + x * 4 + (k & 3)];
                    a += q & 31;
                    b += q >> 5 & 31;
                    c += q >> 10 & 31;
                }
                buf[x] = (u16)((a + 8) / 16 | ((b + 8) / 16) << 5 | ((c + 8) / 16) << 10);
            }
            ok = fwrite(buf, 2, REP_THUMB_W, f) == REP_THUMB_W;
        }
    bool back = false;
    for (int k = 0; k < 3 && !back; k++) {
        clearerr(f);
        back = CardC(f, true, buf);
    }
    if (!back)
        Log("report: the bottom screen didn't come back from the card");
    vramSetBankC(VRAM_C_SUB_BG);
    return ok;
}

static void WriteState(const char *when);
static void WriteSound(void);
static void WriteFiles(void);

bool Report_Take(bool bottom)
{
    if (!Folder())
        return false;
    CapHead *h = malloc(PIECE);
    if (!h)
        return false;
    u16 *buf = (u16 *)h;
    if (gTest.on)
        cpuStartTiming(2);
    WriteSound();                                       // (before the shutter)
    Sfx_Play(SND_CONFIRM);
    sWhen = 0;
    remove(Path("now.bin"));
    FILE *f = fopen(Path("now.bin"), "wb+");
    if (!f) {
        free(h);
        return false;
    }
    setvbuf(f, NULL, _IONBF, 0);
    memset(h, 0, sizeof *h);
    memcpy(h->magic, "DCAP", 4);
    h->version = 1;
    h->bottom = bottom;
    h->photo = 0;
    h->when = (u32)time(NULL);
    h->dispcnt[0] = REG_DISPCNT;
    h->dispcnt[1] = REG_DISPCNT_SUB;
    for (int i = 0; i < 8; i++) {
        h->bgcnt[i] = ((volatile u16 *)(i < 4 ? 0x04000008 : 0x04001008))[i & 3];
        const BgState *b = &bgState[i];
        const s32 v[5] = { b->angle, b->scaleX, b->scaleY, b->scrollX, b->scrollY };
        memcpy(h->bg[i], v, sizeof v);
        h->bgCentre[i][0] = b->centerX;
        h->bgCentre[i][1] = b->centerY;
    }
    if (gBackdropW) {                                   // two scrolls that bypass bgState: Camera_Apply's, Ui_SkyScroll's
        h->bg[3][3] = clamp_s32(gCamera.x / 6, 0, gBackdropW > 256 ? gBackdropW - 256 : 0) << 8;
        h->bg[3][4] = clamp_s32(gCamera.y / 8, 0, gBackdropH > 192 ? gBackdropH - 192 : 0) << 8;
    }
    h->bg[6][3] = gUiSkyX << 8;
    h->bg[6][4] = gUiSkyY << 8;
    Ui_SubWindowShadow(&h->win[1][0], &h->win[1][2]);
    for (int s = 0; s < 2; s++) {
        volatile u16 *r = (volatile u16 *)(s ? 0x04001000 : 0x04000000);
        h->win[s][4] = r[0x48 / 2];
        h->win[s][5] = r[0x4A / 2];
        h->blend[s][0] = r[0x50 / 2];
        h->blend[s][1] = r[0x52 / 2];
        h->blend[s][2] = r[0x6C / 2];
    }
    u32 when = h->when;
    bool ok = fwrite(h, 1, 512, f) == 512;
    for (int s = 0; ok && s < 2; s++) {
        if (s) {                                        // (the photo's place, filled below)
            memset(buf, 0, PIECE);
            for (u32 o = 0; ok && o < PHOTO_LEN; o += PIECE)
                ok = fwrite(buf, 1, PIECE, f) == PIECE;
        }
        ok = ok && Put(f, s ? BG_PALETTE_SUB : BG_PALETTE, 512, buf) && Put(f, s ? SPRITE_PALETTE_SUB : SPRITE_PALETTE, 512, buf) &&
             Put(f, s ? OAM_SUB : OAM, 1024, buf);
        for (int i = s ? TOP_BANKS : 0; ok && i < (s ? 9 : TOP_BANKS); i++)
            ok = PutBank(f, &kBank[i], buf);
    }
    if (ok) {
        memset(buf, 0, PIECE);
        ok = fwrite(buf, 1, PIECE, f) == PIECE && fwrite(buf, 1, PIECE, f) == PIECE && fwrite(buf, 1, PIECE, f) == PIECE;
    }
    sPhoto = false;
    if (ok) {
        u16 bright = REG_MASTER_BRIGHT_SUB;             // the bottom screen is dark while its bank is away
        REG_MASTER_BRIGHT_SUB = 2 << 14 | 16;
        sPhoto = Photo(f, buf);
        if (!sPhoto)
            ok = !fseek(f, (long)THUMB_AT, SEEK_SET) && ThumbOf(false, f);
        ok = ok && !fseek(f, (long)(THUMB_AT + THUMB_LEN), SEEK_SET) && ThumbOf(true, f);
        REG_MASTER_BRIGHT_SUB = bright;
        u8 yes = sPhoto;
        ok = ok && !fseek(f, 7, SEEK_SET) && fwrite(&yes, 1, 1, f) == 1;
    }
    free(h);
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(Path("now.bin"));
        Log("report: the picture couldn't be written");
        return false;
    }
    char b[64];
    time_t t = (time_t)when;
    struct tm *lt = localtime(&t);
    snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d", lt ? lt->tm_year + 1900 : 0, lt ? lt->tm_mon + 1 : 0, lt ? lt->tm_mday : 0,
             lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0);
    WriteState(b);
    WriteFiles();
    sWhen = when;
    sBottom = bottom;
    Log("report: picture taken (%s%s)", bottom ? "both screens" : "top screen", sPhoto ? "" : ", no photo");
    if (gTest.on)
        Log("test: the picture took %lu ms", (unsigned long)(cpuGetTiming() / 33514));
    return true;
}

bool Report_Fresh(void)
{
    u32 now = (u32)time(NULL);
    return sWhen && now >= sWhen && now - sWhen < FRESH_S;
}
bool Report_HasBottom(void) { return sWhen && sBottom; }
bool Report_HasTop(void) { return sWhen != 0; }

void Report_TakenAt(char *b, int n)
{
    time_t t = (time_t)sWhen;
    struct tm *lt = localtime(&t);
    snprintf(b, (size_t)n, "%02d:%02d", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0);
}

bool Report_Thumb(int screen, u16 *px)
{
    FILE *f = sWhen ? fopen(Path("now.bin"), "rb") : NULL;
    if (!f)
        return false;
    bool ok = !fseek(f, (long)(THUMB_AT + (screen ? THUMB_LEN : 0)), SEEK_SET) && fread(px, 1, THUMB_LEN, f) == THUMB_LEN;
    fclose(f);
    return ok;
}

// ------------------------------------------------------------------ what the game was doing, as text

static void Look(FILE *f, const char *slot, u16 item, const ItemEnh *e)
{
    if (item >= ITEM_COUNT)
        return;
    fprintf(f, "%s=%u %s", slot, item, gItems[item].name);
    if (e && !Enh_Empty(e)) {
        fprintf(f, " | used %u ok %u rf %u |", e->used, e->ok, e->rf);
        for (int i = 0; i < ENH_STATS; i++)
            if (e->v[i])
                fprintf(f, " %s%+d", gStatLabel[kEnhStat[i]], e->v[i]);
        for (int k = 0; k < ENH_BONUS; k++)
            if (e->bv[k]) {
                char b[48];
                Enh_BonusLabel(e, k, b, sizeof b);
                fprintf(f, " | %s T%d", b, Enh_Tier(e, k));
            }
    }
    fputc('\n', f);
}

static void WriteState(const char *when)
{
    FILE *f = fopen(Path("now_state.txt"), "w");
    if (!f)
        return;
    const LevelInfo *in = gLevel.info;
    fprintf(f, "taken=%s\ngame=%s\ncontent=%s\nconsole=%s\n", when, GAME_VERSION, Patch_ContentVersion(), isDSiMode() ? "DSi" : "DS");
    fprintf(f, "heap_free_kb=%lu\nheap_largest_kb=%lu\n", (unsigned long)Log_HeapFreeKb(), (unsigned long)Log_HeapLargestKb());
    fprintf(f, "map=%u %s\nmap_changes=%u\nmap_cause=%s\ncamera=%ld,%ld\n", in ? in->zone : 0, in ? in->name : "", gMapChanges,
            gMapCause ? gMapCause : "", (long)gCamera.x, (long)gCamera.y);
    fprintf(f, "page=%p\ntalking=%d\nscene=%d\nauto_hunt=%d\n", (const void *)Ui_CurrentPage(), Npc_Talking(), Scene_Active(),
            gAutoHunt.enabled);                         // (the page's address: ticket_read.py names it from the build's map)
    fprintf(f, "\n[hero]\nname=%s\nclass=%s\nlevel=%u\nexp=%lu\nhp=%ld/%ld\nmp=%ld/%ld\nmeso=%lu\n", gPlayer.name,
            gClasses[gPlayer.classId].name, gPlayer.level, (unsigned long)gPlayer.exp, (long)gPlayer.hp, (long)Player_MaxHp(),
            (long)gPlayer.mp, (long)Player_MaxMp(), (unsigned long)gPlayer.meso);
    const Body *b = &gPlayer.body;
    fprintf(f, "at=%ld,%ld\nspeed=%ld,%ld\ngrounded=%d\nfacing=%d\nstate=%u\nanim=%u step %u frame %u\nform=%u\n", (long)FX_INT(b->x),
            (long)FX_INT(b->y), (long)b->vx, (long)b->vy, b->grounded, gPlayer.facing, gPlayer.state, gPlayer.anim, gPlayer.animStep,
            gPlayer.curFrame, gPlayer.formAnim);
    const PlayerLook *k = &gPlayer.look;
    fprintf(f, "look=gender %u skin %u hair %u/%u face %u eyes %u\nequip_mask=%08lx\n", k->gender, k->skin, k->hair, k->hairColor, k->face,
            k->eyeColor, (unsigned long)gPlayer.equipMask);
    fputs("stats=", f);
    for (int i = 0; i < STAT_COUNT; i++)
        if (gPlayer.stats.v[i])
            fprintf(f, "%s %ld, ", gStatLabel[i], (long)gPlayer.stats.v[i]);
    fputs("\n\n[worn]\n", f);
    for (int s = 0; s < SLOT_COUNT; s++)
        Look(f, gSlotInfo[s].name, gPlayer.equip[s], &gPlayer.equipEnh[s]);
    fputs("\n[looks]\n", f);
    for (int s = 0; s < SLOT_COUNT; s++)
        Look(f, gSlotInfo[s].name, gPlayer.cosmetic[s], NULL);
    fputs("\n[monsters]\n", f);
    for (int i = 0; i < gMobCount; i++) {
        const Mob *m = &gMobs[i];
        fprintf(f, "%d=%s lv %u hp %ld state %u at %ld,%ld sprite %d%s%s\n", i, gMobNames[m->species], m->lv, (long)m->hp, m->state,
                (long)FX_INT(m->body.x), (long)FX_INT(m->body.y), Mobs_OamOf(i), m->boss ? " boss" : "", m->shiny ? " shiny" : "");
    }
    fputs("\n[people]\n", f);
    for (int i = 0; i < Npc_Shown(); i++) {
        const NpcPlace *p = Npc_ShownPlace(i);
        if (p)
            fprintf(f, "%d=%s at %d,%d look %u\n", i, gNpcs[p->npc].name, p->x, p->y, p->look);
    }
    fputs("\n[quests]\n", f);
    for (int q = 0; q < QUEST_COUNT; q++)
        if (gQuest.state[q] == QS_ACTIVE)
            fprintf(f, "%d=%s %u %u %u\n", q, gQuests[q].name, gQuest.kills[q][0], gQuest.kills[q][1], gQuest.kills[q][2]);
    u32 bytes = 0, cells = Gfx_StreamCells(&bytes);
    fprintf(f, "\n[graphics]\nsprite_cells=%lu\nsprite_kb=%lu\npalettes_free=%u\nbackdrop=%ux%u\n", (unsigned long)cells,
            (unsigned long)(bytes / 1024), Pal_FreeCount(), gBackdropW, gBackdropH);
    fclose(f);
}

static void WriteSound(void)
{
    FILE *f = fopen(Path("now_sound.txt"), "w");
    if (!f)
        return;
    fprintf(f, "song=%ld\nmusic=%u\neffects=%u\nvoices=%u\nmonster_samples_kb=%lu\nskill_samples_kb=%lu\n", (long)Sound_MusicNow(),
            gMusicLevel, gSfxLevel, gVoiceMode, (unsigned long)(Sfx_MobRamBytes() / 1024), (unsigned long)(Sfx_SkillRamBytes() / 1024));
    fputs("\n[last sounds: frames ago, effect, rate, volume, side]\n", f);
    u16 id, rate;
    u8 vol, pan;
    for (int i = 0; ; i++) {
        s32 ago = Sfx_Recent(i, &id, &rate, &vol, &pan);
        if (ago < 0)
            break;
        fprintf(f, "%ld %u %u %u %u\n", (long)ago, id, rate, vol, pan);
    }
    fclose(f);
}

static void WriteFiles(void)                            // the paths only: their sums are taken while packing
{
    FILE *f = fopen(Path("now_paths.txt"), "w");
    if (!f)
        return;
    const char *p;
    for (int i = 0; (p = Patch_Recent(i)); i++)
        fprintf(f, "%s\n", p);
    fclose(f);
}

// The log since this start of the game, at most LOG_KEEP of its end, without folders, addresses or other heroes
#define LOG_KEEP 22528
static bool LineOk(const char *s)
{
    static const char *const kNot[] = { "hero loaded", "wifi", "Wi-Fi", "http", "server", "lid:" };
    for (unsigned i = 0; i < sizeof kNot / sizeof kNot[0]; i++)
        if (strstr(s, kNot[i]))
            return false;
    return true;
}

static void WriteLog(void)
{
    char line[288];
    snprintf(line, sizeof line, "%s/log.txt", Patch_Root());
    FILE *f = fopen(line, "r"), *o = f ? fopen(Path("now_log.txt"), "w") : NULL;
    if (o) {
        long boot = 0, end;
        while (fgets(line, sizeof line, f))
            if (strstr(line, "---- boot"))
                boot = ftell(f);                        // (the boot line itself holds the ROM's folder: after it)
        end = ftell(f);
        fseek(f, end - boot > LOG_KEEP ? end - LOG_KEEP : boot, SEEK_SET);
        if (end - boot > LOG_KEEP)
            (void)!fgets(line, sizeof line, f);
        while (fgets(line, sizeof line, f)) {
            if (!LineOk(line))
                continue;
            for (char *p; (p = strstr(line, ":/")); ) { // a path: its last name stays
                char *a = p, *z = p + 2;
                while (a > line && a[-1] != ' ' && a[-1] != '"' && a[-1] != '(')
                    a--;
                char *last = z;
                for (; *z && *z != '"' && *z != ' ' && *z != '\n' && *z != ')'; z++)
                    if (*z == '/')
                        last = z + 1;
                memmove(a, last, strlen(last) + 1);
            }
            fputs(line, o);
        }
        fclose(o);
    }
    if (f)
        fclose(f);
}

// ------------------------------------------------------------------ packing: a small LZ, a piece at a time
//
// A flag byte for eight tokens (bit set = a copy): a plain byte, or u16 = distance - 1 (12 bits) | (length - 3) << 12; a length
// code of 15 is followed by bytes added to it, each 255 going on. 4 KB of history (tools/ticket_read.py unpack).

#define HIST 4096
#define HASHES 2048
typedef struct {
    u8 buf[HIST + PIECE];
    u16 hash[HASHES];                       // the last place (low 16 bits) of each 3-byte start
    u8 out[1024];
    u32 pos, crc;                           // raw bytes so far
    u32 made;                               // packed bytes
    u16 outN, flagAt;
    u8 bit;
    bool bad;
    FILE *f;
} Lz;

static void LzOut(Lz *z, u8 b)
{
    z->out[z->outN++] = b;
}

static void LzRoom(Lz *z)                   // before a new flag byte: a group is at most 8 * (2 + 17) + 1
{
    if (z->outN > sizeof z->out - 160) {
        z->bad |= fwrite(z->out, 1, z->outN, z->f) != z->outN;
        z->made += z->outN;
        z->outN = 0;
    }
}

static void LzToken(Lz *z, bool copy)
{
    if (!z->bit) {
        LzRoom(z);
        z->flagAt = z->outN;
        LzOut(z, 0);
        z->bit = 1;
    }
    if (copy)
        z->out[z->flagAt] |= z->bit;
    z->bit <<= 1;
}

ARM_CODE __attribute__((optimize("O2"))) static void LzPiece(Lz *z, u32 n)     // buf[HIST ..+n) is new
{
    u8 *b = z->buf, *p = b + HIST, *end = p + n;
    while (p < end) {
        u32 len = 0, dist = 0;
        if (end - p >= 3) {
            u32 h = ((p[0] | p[1] << 8 | (u32)p[2] << 16) * 2654435761u) >> 21;
            u32 at = z->pos + (u32)(p - b - HIST), d = (u16)(at - z->hash[h]);
            z->hash[h] = (u16)at;
            if (d && d <= HIST && d <= at) {
                const u8 *q = p - d;
                while (p + len < end && q[len] == p[len])
                    len++;
                dist = d;
            }
        }
        if (len >= 3) {
            LzToken(z, true);
            u32 k = len - 3, c = k < 15 ? k : 15;
            LzOut(z, (u8)(dist - 1));
            LzOut(z, (u8)((dist - 1) >> 8 | c << 4));
            if (c == 15)
                for (k -= 15;; k -= 255) {
                    LzOut(z, k < 255 ? (u8)k : 255);
                    if (k < 255)
                        break;
                }
            p += len;
        } else {
            LzToken(z, false);
            LzOut(z, *p++);
        }
    }
    z->pos += n;
    memmove(b, b + n, HIST);                // (n < HIST: the old history slides along)
}

static void LzBegin(Lz *z, FILE *f)
{
    memset(z, 0, sizeof *z);
    z->f = f;
}

static bool LzEnd(Lz *z)
{
    if (z->outN) {
        z->bad |= fwrite(z->out, 1, z->outN, z->f) != z->outN;
        z->made += z->outN;
        z->outN = 0;
    }
    return !z->bad;
}

typedef struct { char tag[4]; u32 raw, packed, crc; } Sect;     // before each section's packed bytes in a ticket
static const char kTag[RPART_COUNT][5] = { "CAPH", "TOPS", "PHOT", "BOTM", "SAVE", "STAT", "SOUN", "FILE", "LOGT" };
static struct { u32 at; Sect s; } sPart[RPART_COUNT];
static Lz *sLz;
static FILE *sPackIn, *sPackOut, *sSums, *sSumIn;
static int sPackI;                          // the part being packed (-1 = not at it)
static u32 sLeft, sSumLen, sSumCrc;
static char sSumPath[64];

u32 Report_PartBytes(int part) { return part < RPART_COUNT ? sPart[part].s.packed : 0; }

void Report_PackStop(void)
{
    if (sPackIn) fclose(sPackIn);
    if (sPackOut) fclose(sPackOut);
    if (sSums) fclose(sSums);
    if (sSumIn) fclose(sSumIn);
    sPackIn = sPackOut = sSums = sSumIn = NULL;
    free(sLz);
    sLz = NULL;
}

bool Report_PackStart(void)
{
    Report_PackStop();
    memset(sPart, 0, sizeof sPart);
    if (!sWhen || !(sLz = malloc(sizeof *sLz)))
        return false;
    Save_Write();                           // the hero as they are now
    WriteLog();
    sSums = fopen(Path("now_paths.txt"), "r");
    sPackOut = fopen(Path("now_pack.bin"), "wb");
    if (!sPackOut) {
        Report_PackStop();
        return false;
    }
    sPackI = 0;
    remove(Path("now_files.txt"));
    return true;
}

// The packed files opened last: size, sum, and whether a patch supplied them. False = all done.
#define SUM_MAX (256 * 1024)
static bool SumTick(void)
{
    if (!sSums)
        return false;
    if (sSumIn) {
        u32 n = (u32)fread(sLz->buf, 1, PIECE, sSumIn);
        sSumCrc = Patch_Crc32(sSumCrc, sLz->buf, n);
        sSumLen += n;
        if (n == PIECE)
            return true;
        fclose(sSumIn);
        sSumIn = NULL;
    } else {
        if (!fgets(sSumPath, sizeof sSumPath, sSums)) {
            fclose(sSums);
            sSums = NULL;
            return false;
        }
        sSumPath[strcspn(sSumPath, "\r\n")] = 0;
        struct stat st;
        sSumLen = sSumCrc = 0;
        const char *full = Patch_Path(sSumPath);
        if (stat(full, &st) == 0 && st.st_size <= SUM_MAX && (sSumIn = fopen(full, "rb")))
            return true;
        sSumLen = stat(full, &st) == 0 ? (u32)st.st_size : 0;
    }
    FILE *o = fopen(Path("now_files.txt"), "a");
    if (o) {
        fprintf(o, "%s %lu %08lx%s\n", sSumPath, (unsigned long)sSumLen, (unsigned long)sSumCrc,
                Patch_Find(sSumPath, NULL, NULL) ? " patch" : sSumLen > SUM_MAX ? " unread" : "");
        fclose(o);
    }
    return true;
}

static bool PartOpen(int i)
{
    static const char *const kFile[RPART_COUNT] = { "now.bin", "now.bin", "now.bin", "now.bin", NULL, "now_state.txt", "now_sound.txt", "now_files.txt",
                                                    "now_log.txt" };
    u32 at = 0;
    sLeft = 0xFFFFFFFFu;
    if ((i == RPART_BOTTOM && !sBottom) || (i == RPART_PHOTO && !sPhoto))
        return false;
    if (i == RPART_CAP) sLeft = TOP_AT;
    if (i == RPART_TOP) at = TOP_AT, sLeft = TOP_LEN;
    if (i == RPART_PHOTO) at = PHOTO_AT, sLeft = PHOTO_LEN;
    if (i == RPART_BOTTOM) at = BOT_AT, sLeft = BOT_LEN;
    sPackIn = fopen(kFile[i] ? Path(kFile[i]) : Save_Path(), "rb");
    if (sPackIn && fseek(sPackIn, (long)at, SEEK_SET)) {
        fclose(sPackIn);
        sPackIn = NULL;
    }
    return sPackIn != NULL;
}

int Report_PackTick(void)
{
    if (!sLz)
        return sPackI == RPART_COUNT ? 1 : -1;
    for (int k = 0; k < 3; k++) {
        if (sPackI == RPART_COUNT) {
            bool ok = fflush(sPackOut) == 0 && fclose(sPackOut) == 0;
            sPackOut = NULL;
            Report_PackStop();
            return ok ? 1 : -1;
        }
        if (!sPackIn) {
            if (sPackI == RPART_FILES && SumTick())
                continue;
            if (!PartOpen(sPackI)) {
                sPackI++;
                continue;
            }
            LzBegin(sLz, sPackOut);
            sPart[sPackI].at = (u32)ftell(sPackOut);
        }
        u32 want = sLeft < PIECE ? sLeft : PIECE, n = want ? (u32)fread(sLz->buf + HIST, 1, want, sPackIn) : 0;
        sLz->crc = Patch_Crc32(sLz->crc, sLz->buf + HIST, n);
        LzPiece(sLz, n);
        sLeft -= n;
        if (n < PIECE || !sLeft) {
            fclose(sPackIn);
            sPackIn = NULL;
            if (!LzEnd(sLz)) {
                Report_PackStop();
                return -1;
            }
            Sect *s = &sPart[sPackI].s;
            memcpy(s->tag, kTag[sPackI], 4);
            s->raw = sLz->pos;
            s->packed = sLz->made;
            s->crc = sLz->crc;
            sPackI++;
        }
    }
    return 0;
}

// ------------------------------------------------------------------ tickets on the card

static const char *Slot(int k)
{
    char b[12];
    snprintf(b, sizeof b, "t%d.dtk", k);
    return Path(b);
}

static bool Read(int k, RepHead *h)
{
    FILE *f = fopen(Slot(k), "rb");
    if (!f)
        return false;
    struct stat st;
    bool ok = fread(h, 1, sizeof *h, f) == sizeof *h && !memcmp(h->magic, "DTK1", 4) && !fstat(fileno(f), &st) && (u32)st.st_size == h->bytes;
    fclose(f);
    h->words[sizeof h->words - 1] = h->map[sizeof h->map - 1] = 0;
    return ok;
}

static int Nth(int i, RepHead *h)           // the i-th there is: its slot, -1 = none
{
    for (int k = 0; k < REP_WAITING; k++)
        if (Read(k, h) && !i--)
            return k;
    return -1;
}

int Report_Waiting(void)
{
    RepHead h;
    int n = 0;
    for (int k = 0; k < REP_WAITING; k++)
        n += Read(k, &h);
    return n;
}

bool Report_Get(int i, RepHead *h) { return Nth(i, h) >= 0; }

void Report_Drop(int i)
{
    RepHead h;
    int k = Nth(i, &h);
    if (k >= 0)
        remove(Slot(k));
}

// this console's own number: random, made once, says nothing about the player
static void Install(char out[17])
{
    unsigned a = 0, b = 0;
    FILE *f = fopen(Path("id.txt"), "r");
    bool ok = f && fscanf(f, "%8x%8x", &a, &b) == 2;
    if (f)
        fclose(f);
    if (!ok) {
        a = Rng_Next() ^ (u32)time(NULL) * 2654435761u;
        b = Rng_Next() ^ (u32)REG_VCOUNT << 20 ^ gStreamFrame;
        if ((f = fopen(Path("id.txt"), "w"))) {
            fprintf(f, "%08x%08x\n", a, b);
            fclose(f);
        }
    }
    snprintf(out, 17, "%08x%08x", a, b);
}

static void HeadText(FILE *f, int kind, const char *words, const RepItem *it)
{
    fprintf(f, "kind=%s\nwords=%s\nversion=%s\ncontent=%s\n", gRepKind[kind], words, GAME_VERSION, Patch_ContentVersion());
    fprintf(f, "picture=%s\n", !sWhen ? "none" : sBottom ? "taken with L + R + Start" : "taken as the page opened, top screen only");
    if (kind != RKIND_ITEM || !it || it->item >= ITEM_COUNT)
        return;
    static const char *const kWhere[] = { "worn", "look", "bag", "wardrobe" };
    const ItemEnh *e = it->where == RITEM_WORN ? &gPlayer.equipEnh[it->slot] : it->where == RITEM_WARDROBE ? Wardrobe_Enh(it->item)
                     : it->where == RITEM_BAG && it->slot < INV_CAP && gInv.slot[ITYPE_EQUIP][it->slot].item == it->item ? &gInv.enh[it->slot]
                     : NULL;
    const ItemData *d = &gItems[it->item];
    fprintf(f, "\n[item]\nwhere=%s\nhash=%08lx\n", kWhere[it->where & 3], (unsigned long)gItemHash[it->item]);
    Look(f, "item", it->item, e);
    fprintf(f, "slot=%s\nicon=%u\nlayer=%s\nlevel=%u\nitem_level=%u\n", d->slot < SLOT_COUNT ? gSlotInfo[d->slot].name : "-", d->icon,
            d->layerFile ? d->layerFile : "none", d->reqLevel, d->ilvl);
    if (it->where == RITEM_WORN && gPlayer.cosmetic[it->slot] < ITEM_COUNT)
        Look(f, "look_over_it", gPlayer.cosmetic[it->slot], NULL);
}

static bool Append(FILE *o, FILE *in, u32 at, u32 n, u8 *buf)
{
    if (fseek(in, (long)at, SEEK_SET))
        return false;
    while (n) {
        u32 k = n < PIECE ? n : PIECE;
        if (fread(buf, 1, k, in) != k || fwrite(buf, 1, k, o) != k)
            return false;
        n -= k;
        Watchdog_Feed();
    }
    return true;
}

int Report_Save(int kind, const char *words, const RepItem *item, bool top, bool bottom)
{
    RepHead h;
    int k = 0;
    while (k < REP_WAITING && Read(k, &h))
        k++;
    if (k == REP_WAITING || !sWhen)
        return -1;
    FILE *t = fopen(Path("now_head.txt"), "w");
    if (!t)
        return -1;
    HeadText(t, kind, words, item);
    bool ok = fclose(t) == 0;
    Lz *z = malloc(sizeof *z);
    FILE *in = fopen(Path("now_pack.bin"), "rb"), *o = ok && z && in ? fopen(Path("new.dtk"), "wb") : NULL;
    ok = o != NULL;
    if (ok) {
        memset(&h, 0, sizeof h);
        memcpy(h.magic, "DTK1", 4);
        h.id[0] = Rng_Next() ^ (u32)time(NULL) * 2654435761u;
        h.id[1] = Rng_Next() ^ REG_VCOUNT << 16 ^ gStreamFrame;
        h.when = (u32)time(NULL);
        h.kind = (u8)kind;
        snprintf(h.words, sizeof h.words, "%.55s", words);
        snprintf(h.map, sizeof h.map, "%.39s", gLevel.info ? gLevel.info->name : "");
        ok = fwrite(&h, 1, sizeof h, o) == sizeof h;
        Sect s = { { 0 }, 0, 0, 0 };
        memcpy(s.tag, "HEAD", 4);
        long at = ftell(o);
        ok = ok && fwrite(&s, 1, sizeof s, o) == sizeof s;
        LzBegin(z, o);
        if ((t = fopen(Path("now_head.txt"), "rb"))) {
            u32 n = (u32)fread(z->buf + HIST, 1, PIECE, t);
            z->crc = Patch_Crc32(0, z->buf + HIST, n);
            LzPiece(z, n);
            fclose(t);
        }
        ok = LzEnd(z) && ok;
        s.raw = z->pos;
        s.packed = z->made;
        s.crc = z->crc;
        h.sections = 1;
        h.bytes = (u32)(sizeof h + sizeof s) + s.packed;
        fseek(o, at, SEEK_SET);
        ok = ok && fwrite(&s, 1, sizeof s, o) == sizeof s && !fseek(o, 0, SEEK_END);
        // the small parts first; the photo is what goes when it would be too big for the server
        static const u8 kOrder[] = { RPART_CAP, RPART_STATE, RPART_SAVE, RPART_LOG, RPART_SOUND, RPART_FILES, RPART_TOP, RPART_BOTTOM, RPART_PHOTO };
        for (unsigned i = 0; ok && i < sizeof kOrder; i++) {
            int p = kOrder[i];
            const Sect *q = &sPart[p].s;
            if (!q->packed || (!top && !bottom && p == RPART_CAP) || (!top && (p == RPART_TOP || p == RPART_PHOTO)) || (!bottom && p == RPART_BOTTOM))
                continue;
            if (h.bytes + sizeof *q + q->packed > TICKET_MAX) {
                Log("report: %.4s left out, %lu KB", q->tag, (unsigned long)(q->packed / 1024));
                continue;
            }
            ok = fwrite(q, 1, sizeof *q, o) == sizeof *q && Append(o, in, sPart[p].at, q->packed, z->buf);
            h.bytes += (u32)sizeof *q + q->packed;
            h.sections++;
        }
        ok = ok && !fseek(o, 0, SEEK_SET) && fwrite(&h, 1, sizeof h, o) == sizeof h;
        ok = fclose(o) == 0 && ok;
    }
    if (in)
        fclose(in);
    free(z);
    remove(Path("now_head.txt"));
    char from[160];
    snprintf(from, sizeof from, "%s", Path("new.dtk"));
    if (ok) {
        remove(Slot(k));
        ok = rename(from, Slot(k)) == 0;
    }
    if (!ok) {
        remove(from);
        Log("report: couldn't be saved");
        return -1;
    }
    Log("report: saved, %s, %lu KB", gRepKind[kind], (unsigned long)(h.bytes / 1024));
    int n = 0;                              // its place among the waiting ones
    RepHead q;
    for (int i = 0; i < k; i++)
        n += Read(i, &q);
    return n;
}

// ------------------------------------------------------------------ sending

enum { SS_OFF, SS_JOIN, SS_PART };
static u8 sSend, sTries;
static FILE *sTk;
static int sTkSlot;
static RepHead sTkHead;
static u32 sAt, sOf;                        // the part on its way, how many
static char sWhy[56], sNumber[12], sInst[17];

static bool Url(char *out, size_t n) { return Update_ServerFrom("ticket_url.txt", TICKET_DEFAULT_URL, out, n); }

bool Report_HasServer(void)
{
    char b[200];
    return Url(b, sizeof b);
}

const char *Report_SendLine(void) { return sWhy; }
const char *Report_Number(void) { return sNumber; }
void Report_SendProgress(u32 *done, u32 *all)
{
    *all = sTkHead.bytes;
    *done = sAt * PART_BYTES < sTkHead.bytes ? sAt * PART_BYTES : sTkHead.bytes;
}

void Report_SendStop(void)
{
    if (sTk)
        fclose(sTk);
    sTk = NULL;
    if (sSend)
        Update_PostEnd();
    sSend = SS_OFF;
}

static int SendFail(const char *why)
{
    snprintf(sWhy, sizeof sWhy, "%s", why);
    Log("report: not sent (%s)", why);
    Report_SendStop();
    return RSEND_FAILED;
}

bool Report_SendStart(int i)
{
    char url[200];
    Report_SendStop();
    sWhy[0] = sNumber[0] = 0;
    sTkSlot = Nth(i, &sTkHead);
    if (sTkSlot < 0 || !Url(url, sizeof url))
        return false;
    if (!(sTk = fopen(Slot(sTkSlot), "rb")))
        return false;
    if (!Update_PostStart(url)) {
        snprintf(sWhy, sizeof sWhy, Update_Busy() ? "An update is running" : "Not enough memory");
        Report_SendStop();
        return false;
    }
    Install(sInst);
    sOf = (sTkHead.bytes + PART_BYTES - 1) / PART_BYTES;
    sAt = 0;
    sTries = 0;
    sSend = SS_JOIN;
    return true;
}

static bool PostPart(void)
{
    u32 n = sTkHead.bytes - sAt * PART_BYTES;
    if (n > PART_BYTES)
        n = PART_BYTES;
    u8 *b = Update_PostBuf();
    if (fseek(sTk, (long)(sAt * PART_BYTES), SEEK_SET) || fread(b, 1, n, sTk) != n)
        return false;
    char path[64], head[80];
    snprintf(path, sizeof path, "v1/t/%08lx%08lx/%lu/%lu", (unsigned long)sTkHead.id[0], (unsigned long)sTkHead.id[1], (unsigned long)sAt,
             (unsigned long)sOf);
    snprintf(head, sizeof head, "X-Install: %s\r\nX-Crc: %08lx\r\n", sInst, (unsigned long)Patch_Crc32(0, b, n));
    Update_Post(path, head, n);
    sSend = SS_PART;
    return true;
}

int Report_SendTick(void)
{
    int code = 0;
    unsigned next = 0;
    char num[12] = "";
    if (sSend == SS_OFF)
        return sNumber[0] ? RSEND_DONE : RSEND_FAILED;
    const char *err = NULL, *reply = "";
    switch (Update_PostState(&code, &reply, &err)) {
    case POST_JOINING:
    case POST_SENDING:
        return RSEND_WORKING;
    case POST_READY:                        // Wi-Fi is up
        return PostPart() ? RSEND_WORKING : SendFail("Couldn't read the SD card");
    case POST_OK:
        sTries = 0;
        if (sscanf(reply, "done %11[0-9A-Z]", num) == 1) {
            snprintf(sNumber, sizeof sNumber, "%s", num);
            Log("report: sent, %s", num);
            Report_SendStop();
            remove(Slot(sTkSlot));
            FILE *f = fopen(Path("sent.txt"), "a");
            if (f) {
                fprintf(f, "%s %s %lu\n", num, gRepKind[sTkHead.kind % RKINDS], (unsigned long)sTkHead.when);
                fclose(f);
            }
            return RSEND_DONE;
        }
        if (sscanf(reply, "next %u", &next) != 1 || next >= sOf)
            return SendFail("The server sent something unreadable");
        sAt = next;
        return PostPart() ? RSEND_WORKING : SendFail("Couldn't read the SD card");
    default:
        if (code == 429)
            return SendFail("Daily limit reached");
        if (code == 413)
            return SendFail("Too big for the server");
        if (code >= 400 && code < 500) {
            char b[32];
            snprintf(b, sizeof b, "Server error %d", code);
            return SendFail(b);
        }
        if (err || ++sTries >= PART_TRIES)
            return SendFail(err ? err : "No answer from the server");
        return PostPart() ? RSEND_WORKING : SendFail("Couldn't read the SD card");
    }
}
