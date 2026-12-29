// The freeze screen: see watchdog.h.
#include "watchdog.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "text.h"
#include "version.h"
#include "gen/assets.h"

#define WD_TIMER 3                  // ARM9 timers: 0 maxmod, 2 dswifi (libnds timers.h); 0+1 / 2+3 only in profiling
#define WD_HZ    4                  // builds (DEBUG_PROF / DEBUG_UIPERF), which don't need the watchdog

static volatile u32 sFed;           // bumped by every alive frame
static u32 sSeen;                   // sFed at the last look
static volatile u32 sStill;         // looks in a row with no frame
static volatile bool sPaused, sShown;
static char sStep[96] = "boot";

extern char __sp_irq[];             // linker: the top of the IRQ stack (the BIOS saves the interrupted lr just below)

void Watchdog_Feed(void) { sFed++; }

void Watchdog_Step(const char *what)
{
    int irq = enterCriticalSection();   // (the timer reads it)
    snprintf(sStep, sizeof sStep, "%s", what ? what : "");
    leaveCriticalSection(irq);
}

void Watchdog_Pause(bool paused)
{
    sPaused = paused;
    sStill = 0;
    sSeen = sFed;
}

// The bottom screen as a plain 8-bit bitmap in VRAM C, the game's font drawn straight in (no stdio: the game may be
// stuck anywhere, and the console's stdout isn't set up here)
static u16 *sBmp;
static void Px(int x, int y, u8 c)
{
    if ((unsigned)x >= 256 || (unsigned)y >= 192)
        return;
    u16 *p = &sBmp[(y * 256 + x) >> 1];
    *p = (x & 1) ? (u16)((*p & 0x00FF) | (c << 8)) : (u16)((*p & 0xFF00) | c);
}

static int Line(int y, const char *s, u8 c)     // one line from x 6, clipped at the right edge
{
    int x = 6;
    for (; *s && x < 250; s++) {
        int g = Text_GlyphIndex((u8)*s);
        const u8 *rows = &gFontRows[g * FONT_CELL_H];
        for (int r = 0; r < FONT_CELL_H; r++)
            for (int b = 0, bits = rows[r]; bits; b++, bits = (bits << 1) & 0xFF)
                if (bits & 0x80)
                    Px(x + b, y + r, c);
        x += gFontAdvance[g];
    }
    return y + FONT_CELL_H + 1;
}

static void Screen(void)
{
    // The game is stuck: take the bottom screen (it isn't coming back) and keep the report there.
    REG_POWERCNT |= POWER_2D_B;
    vramSetBankC(VRAM_C_SUB_BG);
    videoSetModeSub(MODE_5_2D | DISPLAY_BG3_ACTIVE);
    REG_BG3CNT_SUB = BG_BMP8_256x256 | BG_BMP_BASE(0) | BG_PRIORITY(0);
    REG_BG3PA_SUB = 1 << 8;
    REG_BG3PB_SUB = 0;
    REG_BG3PC_SUB = 0;
    REG_BG3PD_SUB = 1 << 8;
    REG_BG3X_SUB = 0;
    REG_BG3Y_SUB = 0;
    REG_BLDCNT_SUB = 0;                 // (the game's fades and mosaic would hide the text)
    REG_BLDY_SUB = 0;
    REG_MOSAIC_SUB = 0;
    REG_MASTER_BRIGHT_SUB = 0;
    BG_PALETTE_SUB[0] = RGB15(5, 1, 1);
    BG_PALETTE_SUB[1] = RGB15(31, 31, 31);
    BG_PALETTE_SUB[2] = RGB15(31, 24, 10);
    BG_PALETTE_SUB[3] = RGB15(22, 22, 24);
    sBmp = (u16 *)BG_BMP_RAM_SUB(0);
    for (int i = 0; i < 256 * 192 / 2; i++)
        sBmp[i] = 0;
}

static void Show(u32 pc)
{
    Screen();
    char b[96];
    int y = Line(8, "Dannelshore stopped responding", 2);
    snprintf(b, sizeof b, "Version %s, %s mode", GAME_VERSION, isDSiMode() ? "DSi" : "DS");
    y = Line(y + 6, b, 1);
    y = Line(y + 6, "Last step:", 3);
    const char *s = sStep;                       // the step, 40 characters a line
    for (int n = (int)strlen(s), k = 0; n > 0 && k < 4; s += 40, n -= 40, k++) {
        snprintf(b, sizeof b, "%.40s", s);
        y = Line(y, b, 1);
    }
    snprintf(b, sizeof b, "Stuck at %08lx, frame %lu", (unsigned long)pc, (unsigned long)sFed);
    y = Line(y + 6, b, 1);
    y = Line(y + 10, "Take a photo of this screen,", 3);
    Line(y, "then turn the console off.", 3);
}

void Watchdog_Fatal(const char *what, const char *more)
{
    sPaused = true;                     // (this screen stays up: not the freeze report)
    irqDisable(IRQ_VBLANK | IRQ_HBLANK | IRQ_VCOUNT);   // the page's own frame work would draw over it
    for (int i = 0; i < 4; i++)
        DMA_CR(i) = 0;                  // ... and a page turn's line effects
    Screen();
    char b[96];
    int y = Line(8, "Dannelshore stopped", 2);
    snprintf(b, sizeof b, "Version %s, %s mode", GAME_VERSION, isDSiMode() ? "DSi" : "DS");
    y = Line(y + 6, b, 1);
    y = Line(y + 6, what, 1);
    y = Line(y, more ? more : "", 1);
    Line(y + 10, "Take a photo of this screen.", 3);
    while (1)
        ;
}

static void Look(void)
{
    if (sShown || sPaused)
        return;
    if (sFed != sSeen) {
        sSeen = sFed;
        sStill = 0;
        return;
    }
    if (++sStill < WATCHDOG_SECS * WD_HZ)
        return;
    sShown = true;
    u32 pc = *(volatile u32 *)((uintptr_t)__sp_irq - 4) - 4;   // the BIOS IRQ frame's lr: where the game was when
                                            // the timer fired (by address: the word below the stack's top, on purpose)
    Show(pc);
}

void Watchdog_Init(void)
{
    timerStart(WD_TIMER, ClockDivider_1024, TIMER_FREQ_1024(WD_HZ), Look);
}

// link-time wraps (Makefile: -Wl,--wrap=scanKeys,--wrap=swiWaitForVBlank): every call from the game feeds the watchdog
void __real_scanKeys(void);
void __wrap_scanKeys(void)
{
    sFed++;
    __real_scanKeys();
}

void __real_swiWaitForVBlank(void);
void __wrap_swiWaitForVBlank(void)
{
    sFed++;
    __real_swiWaitForVBlank();
}
