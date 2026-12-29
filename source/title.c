// Title screen: an optional intro video, then the title art on top and Continue / New
// Game on the bottom screen. Runs before the game sets up its own video (Gfx_Init / Ui_Init redo it all).
// Art: nitrofs/title/ from tools/pack_title.py (Blender renders go in assets_test/title/).
#include "film.h"
#include "title.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <maxmod9.h>
#include "asset.h"
#include "patch.h"
#include "save.h"
#include "sfx.h"
#include "soundbank.h"
#include "music.h"
#include "titlemenu.h"
#include "updater.h"
#include "update.h"
#include "lid.h"
#include "log.h"
#include "testmode.h"

#define PIC_BYTES (256 * 192)
// keep in step with tools/pack_title.py
#define BTN_X  64
#define BTN_W  128
#define BTN_H  26
#define BTN_Y0 92
#define BTN_Y1 130
#define CF_Y   130
#define CF_W   80
#define CF_X0  40
#define CF_X1  136
#define HI_GOLD 254                     // palette entries pack_title.py leaves for the highlight
#define HI_CREAM 255

static int sBgMain, sBgSub;
static u8 *sSubPic;                     // the bottom picture as loaded (to erase the highlight)

static void (*sFadeHook)(int f, int frames);            // runs every step of a Fade (the intro score fades with it)

static void Fade(int from, int to, int frames)          // master brightness on both screens: -16 = black
{
    for (int f = 0; f <= frames; f++) {
        int v = from + (to - from) * f / frames;
        setBrightness(3, v);
        swiWaitForVBlank();
        if (sFadeHook)
            sFadeHook(f, frames);
    }
}

// u16 pal[256] + u8 px[256*192] -> one screen's bitmap BG. Keeps the sub screen's pixels for redraws.
static bool ShowPic(const char *name, bool sub)
{
    char path[40];
    snprintf(path, sizeof path, "title/%s", name);
    u8 *b = Asset_Load(path, NULL);
    if (!b)
        return false;
    // (bughunt) unpacked by the CPU into cache: flush before the DMA, or on hardware the picture's last few
    // KB (still dirty in the 4 KB data cache) come out as old RAM (melonDS doesn't model the cache)
    DC_FlushRange(b, 512 + PIC_BYTES);
    dmaCopy(b, sub ? BG_PALETTE_SUB : BG_PALETTE, 512);
    dmaCopy(b + 512, bgGetGfxPtr(sub ? sBgSub : sBgMain), PIC_BYTES);
    if (sub) {
        free(sSubPic);
        sSubPic = b;
    } else {
        free(b);
    }
    return true;
}

// highlight frame around a button (2 px, gold) or erase it from the kept picture
static void Frame(int x, int y, int w, int h, bool on)
{
    u16 *vram = (u16 *)bgGetGfxPtr(sBgSub);
    x -= 3; y -= 3; w += 6; h += 6;
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x & ~1; xx < x + w; xx += 2) {
            bool edge = yy < y + 2 || yy >= y + h - 2 || xx < x + 2 || xx >= x + w - 2;
            if (!edge || yy < 0 || yy >= 192 || xx < 0 || xx >= 256)
                continue;
            const u8 *src = sSubPic + 512 + yy * 256 + xx;
            u8 a = on ? HI_GOLD : src[0], b = on ? HI_GOLD : src[1];
            vram[(yy * 256 + xx) >> 1] = a | (b << 8);   // VRAM takes 16-bit writes only
        }
}

static bool In(const touchPosition *t, int x, int y, int w, int h)
{
    return t->px >= x && t->px < x + w && t->py >= y && t->py < y + h;
}

static volatile u32 sTicks;                             // vblanks while the intro plays
static void Tick(void) { sTicks++; }

// The intro score: a Sonic Pi recording (ferry_to_dannelshore),
// trimmed so the score's beat 0 is frame 0 (tools/intro/pack_intro_audio.py -> title/intro_audio.pcm: "PCM1",
// u32 rate, u32 samples, s16 mono). Streamed by maxmod in manual mode, so the file is read from the intro loop and
// never from an interrupt. While it plays the frames are paced by the stream's sample clock: picture and music can't
// drift apart (the DS vblank is 59.83 Hz, not 60). Music level Off: no stream, the old vblank pacing.
#define AUD_BUFFER 16384                                // samples (0.5 s at 32 kHz: covers a slow frame unpack)
static FILE *sAudF;
static u32 sAudRate, sAudTotal, sAudLeft;
static u32 sAudDone, sAudT0;                            // samples handed over; sTicks when the stream opened
static u8 sAudVol;                                      // 0..127 (mmStreamVolume)

static mm_word AudFill(mm_word length, mm_addr dest, mm_stream_formats format)
{
    (void)format;
    s16 *d = dest;
    u32 got = 0;
    // fell behind the vblank clock (an underrun: a fill came late, the hardware replayed old data)? skip the file
    // ahead to where the music should be, so the score keeps its place on the picture (59.8261 vblanks a second)
    u32 expect = (u32)((u64)(sTicks - sAudT0) * sAudRate * 10000u / 598261u);
    if (sAudF && sAudLeft && expect > sAudDone + sAudRate / 4) {
        u32 skip = expect - sAudDone < sAudLeft ? expect - sAudDone : sAudLeft;
        fseek(sAudF, (long)skip * 2, SEEK_CUR);
        sAudLeft -= skip;
        sAudDone += skip;
    }
    sAudDone += length;
    if (sAudF && sAudLeft) {
        got = fread(d, 2, length < sAudLeft ? length : sAudLeft, sAudF);
        sAudLeft = got ? sAudLeft - got : 0;
    }
    for (u32 i = got; i < length; i++)
        d[i] = 0;
    return length;
}

static bool Aud_Open(void)
{
    if (!gMusicLevel)
        return false;
    FILE *f = fopen(Patch_Path("title/intro_audio.pcm"), "rb");
    if (!f)
        return false;
    u8 h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "PCM1", 4)) {
        fclose(f);
        return false;
    }
    sAudRate = h[4] | h[5] << 8 | h[6] << 16 | (u32)h[7] << 24;
    sAudTotal = sAudLeft = h[8] | h[9] << 8 | h[10] << 16 | (u32)h[11] << 24;
    if (!sAudRate || !sAudTotal) {
        fclose(f);
        return false;
    }
    sAudF = f;
    sAudDone = 0;
    sAudT0 = sTicks;
    mm_stream s = {
        .sampling_rate = sAudRate, .buffer_length = AUD_BUFFER, .callback = AudFill,
        .format = MM_STREAM_16BIT_MONO, .timer = MM_TIMER2, .manual = true,
    };
    mmStreamOpen(&s);
    sAudVol = (u8)(Sound_MusicVolume() * 127u / 1024u);
    mmStreamVolume(sAudVol);
    return true;
}

static void Aud_FadeHook(int f, int frames)             // the score fades out with the picture
{
    mmStreamUpdate();
    mmStreamVolume((u8)(sAudVol * (frames - f) / frames));
}

static void Aud_Close(void)
{
    mmStreamClose();
    fclose(sAudF);
    sAudF = NULL;
}

// VID2 (the Blender intro): the top screen or both, a palette (pair) per scene. Double-buffered: each
// frame is unpacked into the hidden half of the 128 KB bitmap VRAM (map base 0 / 4 = 0 / 64 KB) while the other shows,
// then the screens flip (and change palettes at a scene cut) together in the vertical blank: no tearing.
static void PlayIntro2(u8 *hdr, u32 n)
{
    u16 frames = hdr[4] | (hdr[5] << 8), fps = hdr[6] | (hdr[7] << 8), scenes = hdr[8] | (hdr[9] << 8);
    u16 screens = hdr[10] | (hdr[11] << 8);
    if (screens != 1)
        screens = 2;                                        // (0: the first VID2 packs, both screens)
    if (n < 12u + scenes * screens * 512u + frames)
        return;
    const u16 *pals = (const u16 *)(hdr + 12);
    DC_FlushRange(hdr, n);                                  // (bughunt) the scene palettes are DMA'd
    const u8 *sceneOf = hdr + 12 + scenes * screens * 512;
    if (screens == 1)
        dmaFillHalfWords(0, BG_PALETTE_SUB, 512);           // the bottom screen stays dark under a top-only clip
    u32 every = fps ? 60u / fps : 4u;                       // vblanks per frame, paced by the vblank count, so a
    if (!every) every = 1;                                  // slow unpack doesn't slow the clip down (it catches up)
    sTicks = 0;
    irqSet(IRQ_VBLANK, Tick);
    irqEnable(IRQ_VBLANK);
    int back = 1, scene = -1;
    bool aud = false, skipped = false;
    for (u16 i = 0; i < frames; i++) {
        char path[40];
        snprintf(path, sizeof path, "title/intro_%04u.bin", i);
        u8 *px = Asset_Load(path, NULL);
        if (px) {
            DC_FlushRange(px, screens * PIC_BYTES);
            dmaCopy(px, (u8 *)BG_BMP_RAM(back * 4), PIC_BYTES);
            if (screens == 2)
                dmaCopy(px + PIC_BYTES, (u8 *)BG_BMP_RAM_SUB(back * 4), PIC_BYTES);
            free(px);
        }
        u32 due = aud ? (u32)((u64)i * sAudRate / (fps ? fps : 15)) : 0;
        do {                                                // until this frame's moment (at least one vblank)
            swiWaitForVBlank();
            if (aud)
                mmStreamUpdate();
        } while (aud ? mmStreamGetPosition() < due : sTicks < every * i);
        int s = sceneOf[i] < scenes ? sceneOf[i] : 0;
        if (s != scene) {                                   // a scene cut: its palettes
            dmaCopy(pals + s * screens * 256, BG_PALETTE, 512);
            if (screens == 2)
                dmaCopy(pals + s * 512 + 256, BG_PALETTE_SUB, 512);
            scene = s;
        }
        bgSetMapBase(sBgMain, back * 4);
        bgSetMapBase(sBgSub, back * 4);
        bgUpdate();
        back ^= 1;
        if (i == 0) {
            Fade(-16, 0, 12);
            sTicks = 0;                                     // the clock starts once the first frame is up
            aud = Aud_Open();                               // (and the score with it)
        }
        scanKeys();
        if (keysDown() & (KEY_A | KEY_B | KEY_START | KEY_TOUCH)) {
            skipped = true;
            break;                                          // skip
        }
    }
    if (aud && !skipped)                                    // the last frame holds while the final chord rings out
        while (mmStreamGetPosition() < sAudTotal) {
            swiWaitForVBlank();
            mmStreamUpdate();
            scanKeys();
            if (keysDown() & (KEY_A | KEY_B | KEY_START | KEY_TOUCH))
                break;
        }
    if (aud)
        sFadeHook = Aud_FadeHook;
    Fade(0, -16, 12);
    sFadeHook = NULL;
    if (aud)
        Aud_Close();
    irqSet(IRQ_VBLANK, NULL);
    bgSetMapBase(sBgMain, 0);                               // the title pictures go to the first half
    bgSetMapBase(sBgSub, 0);
    bgUpdate();
}

static void PlayIntro(void)
{
    cpuStartTiming(0);                                      // (the log's unpack times, as Film_RunPending)
    bool film = Film_PlayFile("title/intro.flm", KEY_A | KEY_B | KEY_START | KEY_TOUCH);      // tools/intro/pack_intro_film.py
    cpuEndTiming();
    if (film)
        return;
    u32 n;
    u8 *hdr = Asset_Load("title/intro.bin", &n);
    if (hdr && n >= 12 && !memcmp(hdr, "VID2", 4)) {
        PlayIntro2(hdr, n);
        free(hdr);
        return;
    }
    if (!hdr || n < 8 + 512 || memcmp(hdr, "VID1", 4)) {
        free(hdr);
        return;
    }
    u16 frames = hdr[4] | (hdr[5] << 8), fps = hdr[6] | (hdr[7] << 8);
    int every = fps ? 60 / fps : 4;
    if (every < 1) every = 1;
    DC_FlushRange(hdr + 8, 512);                     // (bughunt: as ShowPic)
    dmaCopy(hdr + 8, BG_PALETTE, 512);
    free(hdr);
    dmaFillHalfWords(0, BG_PALETTE_SUB, 512);        // bottom screen stays black during the video
    for (u16 i = 0; i < frames; i++) {
        char path[40];
        snprintf(path, sizeof path, "title/intro_%04u.bin", i);
        u8 *px = Asset_Load(path, NULL);
        if (px) {
            swiWaitForVBlank();
            DC_FlushRange(px, PIC_BYTES);           // (bughunt: as ShowPic)
            dmaCopy(px, bgGetGfxPtr(sBgMain), PIC_BYTES);
            free(px);
        }
        if (i == 0)
            Fade(-16, 0, 12);
        for (int w = 1; w < every; w++)
            swiWaitForVBlank();
        scanKeys();
        if (keysDown() & (KEY_A | KEY_B | KEY_START | KEY_TOUCH))
            break;                                  // skip
    }
    Fade(0, -16, 12);
}

// The title's top screen:
// title/loop.bin, a seamless VID2 loop (top screen, one
// palette) from tools/intro/beat_title.py with the logo laid over it, played round and round until a key or a touch.
// Double-buffered like the intro. The bottom picture is already up; both fade in on the first frame.
// -> false when no loop is packed (the still title shows instead).
static bool PlayTitleLoopFlm(void)                         // the same loop as title/loop.flm: only the blocks that move
{
    if (!FilmLoop_Open("title/loop.flm"))
        return false;
    u32 every = 60u / FilmLoop_Fps();
    if (!every) every = 1;
    sTicks = 0;
    irqSet(IRQ_VBLANK, Tick);
    irqEnable(IRQ_VBLANK);
    int back = 1;
    bool faded = false;
    static u16 pal[256];
    for (u32 k = 0;; k++) {
        bool newPal = FilmLoop_Next((const u8 *)BG_BMP_RAM((back ^ 1) * 4), (u8 *)BG_BMP_RAM(back * 4), pal);
        bool go = false;
        do {
            Update_WaitVBlank();
            Update_Tick();
            scanKeys();
            Lid_Check(false);
            go |= TitleMenu_Update();
        } while (sTicks < every * k);
        if (newPal)
            for (int c = 0; c < 256; c++)
                BG_PALETTE[c] = pal[c];
        bgSetMapBase(sBgMain, back * 4);
        bgUpdate();
        back ^= 1;
        if (!faded) {
            Fade(-16, 0, 16);
            faded = true;
            sTicks = every * k;
        }
        if (go)
            break;
    }
    FilmLoop_Close();
    Log("title: begin, heap free %lu KB", (unsigned long)Log_HeapFreeKb());
    Fade(0, -16, 16);
    irqSet(IRQ_VBLANK, NULL);
    bgSetMapBase(sBgMain, 0);
    bgUpdate();
    return true;
}

static bool PlayTitleLoop(void)
{
    Log("title screen, heap free %lu KB", (unsigned long)Log_HeapFreeKb());
    if (PlayTitleLoopFlm())
        return true;
    u32 n;
    u8 *hdr = Asset_Load("title/loop.bin", &n);
    if (!hdr || n < 12 || memcmp(hdr, "VID2", 4)) {
        free(hdr);
        return false;
    }
    u16 frames = hdr[4] | (hdr[5] << 8), fps = hdr[6] | (hdr[7] << 8);
    if (!frames || n < 12u + 512u) {
        free(hdr);
        return false;
    }
    DC_FlushRange(hdr + 12, 512);                           // (bughunt: as ShowPic)
    dmaCopy(hdr + 12, BG_PALETTE, 512);
    free(hdr);
    u32 every = fps ? 60u / fps : 4u;
    if (!every) every = 1;
    sTicks = 0;
    irqSet(IRQ_VBLANK, Tick);
    irqEnable(IRQ_VBLANK);
    int back = 1;
    bool faded = false;
    for (u32 k = 0;; k++) {
        char path[40];
        snprintf(path, sizeof path, "title/loop_%04u.bin", (unsigned)(k % frames));
        u8 *px = Asset_Load(path, NULL);
        if (px) {
            DC_FlushRange(px, PIC_BYTES);
            dmaCopy(px, (u8 *)BG_BMP_RAM(back * 4), PIC_BYTES);
            free(px);
        }
        bool go = false;
        do {                                                // until this frame's moment (watching the keys)
            Update_WaitVBlank();                            // (the quiet update check runs meanwhile: update.h)
            Update_Tick();
            scanKeys();
            Lid_Check(false);
            go |= TitleMenu_Update();                       // Patch notes / Sync, or a tap or key to begin
        } while (sTicks < every * k);
        bgSetMapBase(sBgMain, back * 4);
        bgUpdate();
        back ^= 1;
        if (!faded) {
            Fade(-16, 0, 16);
            faded = true;
            sTicks = every * k;
        }
        if (go)
            break;
    }
    Log("title: begin, heap free %lu KB", (unsigned long)Log_HeapFreeKb());
    Fade(0, -16, 16);
    irqSet(IRQ_VBLANK, NULL);
    bgSetMapBase(sBgMain, 0);
    bgUpdate();
    return true;
}

static bool HasSave(void)
{
    struct stat st;
    return stat(Save_Path(), &st) == 0 && st.st_size > 0;
}

// Start over: the old save becomes <path>.bak (one backup kept) until character slots exist.
static void BackUpSave(void)
{
    char bak[96];
    snprintf(bak, sizeof bak, "%s.bak", Save_Path());
    remove(bak);
    rename(Save_Path(), bak);
}

void Title_Updating(void)                               // Download on the Sync page: the title goes
{
    setBrightness(3, -16);
    irqSet(IRQ_VBLANK, NULL);
    TitleMenu_Drop();
    FilmLoop_Close();
    free(sSubPic);
    sSubPic = NULL;
    Music_Hold(true);
    Sound_MusicStop();
    Updater_Run(true);
}

TitleChoice Title_Run(void)
{
    setBrightness(3, -16);
    videoSetMode(MODE_5_2D);
    videoSetModeSub(MODE_5_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankC(VRAM_C_SUB_BG);
    sBgMain = bgInit(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
    sBgSub = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 0, 0);
    dmaFillHalfWords(0, bgGetGfxPtr(sBgMain), PIC_BYTES);
    dmaFillHalfWords(0, bgGetGfxPtr(sBgSub), PIC_BYTES);

    if (gTest.boot) {                               // test mode boot=1: no intro, no title; the song plays
        Sound_MusicPlay(MOD_WISPLIGHT);             // (as it would through the character select) until the slot loads
        bgHide(sBgMain);
        bgHide(sBgSub);
        Log("title: skipped (test mode boot=1)");
        return TITLE_CONTINUE;
    }
    PlayIntro();
    // "Wisplight", the Cresthill title tune (tools/music/wisplight.py -> audio/wisplight.xm): the title and the
    // character select; Title_FadeOut takes it away with the picture as the game starts
    Sound_MusicPlay(MOD_WISPLIGHT);

    (void)HasSave; (void)BackUpSave; (void)Frame; (void)In;
    bool press = ShowPic("press.bin", true);
    if (press)                                              // the version, Patch notes and Sync (titlemenu.h)
        TitleMenu_Open((u16 *)bgGetGfxPtr(sBgSub), sSubPic);
    if (press && PlayTitleLoop()) {                         // the animated title, if packed
        TitleMenu_Close();
        free(sSubPic);
        sSubPic = NULL;
        bgHide(sBgMain);
        bgHide(sBgSub);
        return TITLE_CONTINUE;
    }
    if (!ShowPic("top.bin", false) || !press) {
        if (press)
            TitleMenu_Close();
        bgHide(sBgMain);                            // no title art packed: straight on
        bgHide(sBgSub);
        return TITLE_CONTINUE;
    }
    Fade(-16, 0, 16);
    Log("title screen, heap free %lu KB", (unsigned long)Log_HeapFreeKb());
    while (1) {                                     // touch / any button: the character select
        Update_WaitVBlank();
        Update_Tick();
        scanKeys();
        Lid_Check(false);
        if (TitleMenu_Update())
            break;
    }
    Log("title: begin");
    Fade(0, -16, 16);
    TitleMenu_Close();
    free(sSubPic);
    sSubPic = NULL;
    bgHide(sBgMain);
    bgHide(sBgSub);
    return TITLE_CONTINUE;
#if 0                                               // the old Continue / New Game menu (kept for reference)
    bool save = HasSave();
    int sel = save ? 0 : 1;
    bool confirm = false;
    TitleChoice out = TITLE_NEW;
    Frame(BTN_X, sel ? BTN_Y1 : BTN_Y0, BTN_W, BTN_H, true);
    Fade(-16, 0, 16);
    while (1) {
        swiWaitForVBlank();
        scanKeys();
        u16 down = keysDown();
        touchPosition t;
        touchRead(&t);
        bool tap = down & KEY_TOUCH;
        if (!confirm) {
            int was = sel;
            if ((down & KEY_UP) && save) sel = 0;
            if (down & KEY_DOWN) sel = 1;
            if (tap && save && In(&t, BTN_X, BTN_Y0, BTN_W, BTN_H)) sel = 0;
            if (tap && In(&t, BTN_X, BTN_Y1, BTN_W, BTN_H)) sel = 1;
            if (sel != was) {
                Frame(BTN_X, was ? BTN_Y1 : BTN_Y0, BTN_W, BTN_H, false);
                Frame(BTN_X, sel ? BTN_Y1 : BTN_Y0, BTN_W, BTN_H, true);
            }
            bool go = (down & (KEY_A | KEY_START)) ||
                      (tap && In(&t, BTN_X, sel ? BTN_Y1 : BTN_Y0, BTN_W, BTN_H));
            if (!go)
                continue;
            if (sel == 0) {
                out = TITLE_CONTINUE;
                break;
            }
            if (!save)
                break;                              // nothing to replace
            confirm = true;                         // New Game over a save: ask first
            ShowPic("confirm.bin", true);
            sel = 1;                                // default No
            Frame(CF_X1, CF_Y, CF_W, BTN_H, true);
        } else {
            int was = sel;
            if (down & KEY_LEFT) sel = 0;
            if (down & KEY_RIGHT) sel = 1;
            if (tap && In(&t, CF_X0, CF_Y, CF_W, BTN_H)) sel = 0;
            if (tap && In(&t, CF_X1, CF_Y, CF_W, BTN_H)) sel = 1;
            if (sel != was) {
                Frame(was ? CF_X1 : CF_X0, CF_Y, CF_W, BTN_H, false);
                Frame(sel ? CF_X1 : CF_X0, CF_Y, CF_W, BTN_H, true);
            }
            bool go = (down & (KEY_A | KEY_START)) || (tap && In(&t, sel ? CF_X1 : CF_X0, CF_Y, CF_W, BTN_H));
            if ((down & KEY_B) || (go && sel == 1)) {      // No / back: the menu again
                confirm = false;
                ShowPic("menu.bin", true);
                sel = 1;
                Frame(BTN_X, BTN_Y1, BTN_W, BTN_H, true);
                continue;
            }
            if (go) {
                BackUpSave();
                break;
            }
        }
    }
    Fade(0, -16, 16);
    free(sSubPic);
    sSubPic = NULL;
    bgHide(sBgMain);
    bgHide(sBgSub);
    // the game's Gfx_Init / Ui_Init set their own modes and banks; brightness comes back once they have
    return out;
#endif
}

static void Mus_FadeHook(int f, int frames)             // the title tune fades with the picture
{
    mmSetModuleVolume((mm_word)(Sound_MusicVolume() * (u32)(frames - f) / (u32)frames));
}

void Title_FadeOut(void)                                // (the end of the character select: the game starts)
{
    sFadeHook = Mus_FadeHook;
    Fade(0, -16, 16);
    sFadeHook = NULL;
    Sound_MusicStop();
    mmSetModuleVolume(Sound_MusicVolume());             // (the next tune starts at the Music level)
}

void Title_StopSong(void)
{
    Sound_MusicStop();
    mmSetModuleVolume(Sound_MusicVolume());
}

void Title_FadeIn(void)
{
    Fade(-16, 0, 16);
}
