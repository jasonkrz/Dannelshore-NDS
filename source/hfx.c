#include "hfx.h"
#include "gfx.h"

// sin(i * 2pi / 64) * 64, one period
static const s8 kSin[64] = {
    0, 6, 12, 19, 24, 30, 36, 41, 45, 49, 53, 56, 59, 61, 63, 64,
    64, 64, 63, 61, 59, 56, 53, 49, 45, 41, 36, 30, 24, 19, 12, 6,
    0, -6, -12, -19, -24, -30, -36, -41, -45, -49, -53, -56, -59, -61, -63, -64,
    -64, -64, -63, -61, -59, -56, -53, -49, -45, -41, -36, -30, -24, -19, -12, -6,
};

static u16 sBase[4];                    // scroll x per BG for the frame being drawn (latched at vblank)
static u16 sPend[4];                    // what the game set for the next frame (Hfx_SetBase, mid-frame)
static u8 sMask;                        // BGs the HBlank handler rewrites: bit n = BGn
static s8 sOff[2][193];                 // per line offset: [0] world layers, [1] backdrop only
static bool sOn;                        // HBlank IRQ enabled
static u8 sRippleLeft, sRippleTotal, sRippleAmp;
static bool sDream, sHaze;
static u16 sPhase;
static u8 sMosaic;                      // mosaic size left (0 = off)

// Runs on every scanline while an effect is on: ARM code in fast ITCM, not Thumb in main RAM.
ITCM_CODE ARM_CODE static void OnHBlank(void)
{
    int line = REG_VCOUNT + 1;          // set up the line about to be drawn
    if (line >= 192)
        return;
    s32 w = sOff[0][line], b = sOff[1][line];
    if (sMask & BIT(1))
        REG_BG1HOFS = (u16)(sBase[1] + w);
    if (sMask & BIT(2))
        REG_BG2HOFS = (u16)(sBase[2] + w);
    if (sMask & BIT(3))
        REG_BG3HOFS = (u16)(sBase[3] + w + b);
}

void Hfx_Init(void)
{
    irqSet(IRQ_HBLANK, OnHBlank);
    irqDisable(IRQ_HBLANK);
}

void Hfx_SetBase(int bg, s32 x)
{
    if (bg >= 1 && bg <= 3)
        sPend[bg] = (u16)x;             // used from the next vblank on: never mid-frame (that sheared tiles)
}

void Hfx_Ripple(u8 amplitude, u8 frames)
{
    if (sRippleLeft && amplitude < sRippleAmp * sRippleLeft / sRippleTotal)
        return;                         // a weaker ripple never cuts a strong one short
    sRippleAmp = amplitude;
    sRippleLeft = sRippleTotal = frames ? frames : 1;
}

void Hfx_Dream(bool on) { sDream = on; }
void Hfx_Haze(bool on) { sHaze = on; }

void Hfx_MosaicIn(void)
{
    sMosaic = 12;
    REG_BG1CNT |= BG_MOSAIC_ON;
    REG_BG2CNT |= BG_MOSAIC_ON;
    REG_BG3CNT |= BG_MOSAIC_ON;
}

static void Mosaic(void)
{
    if (!sMosaic)
        return;
    sMosaic--;
    u8 m = sMosaic;                     // block size - 1: 11 .. 0
    REG_MOSAIC = (u16)(m | (m << 4));
    if (!sMosaic) {
        REG_BG1CNT &= ~BG_MOSAIC_ON;
        REG_BG2CNT &= ~BG_MOSAIC_ON;
        REG_BG3CNT &= ~BG_MOSAIC_ON;
    }
}

void Hfx_Vblank(void)
{
    Mosaic();
    sPhase++;
    for (int i = 1; i <= 3; i++)
        sBase[i] = sPend[i];            // the scroll bgUpdate() just wrote for this frame
    bool want = sRippleLeft || sDream || sHaze;
    if (!want) {
        if (sOn) {                      // last warped frame: put the plain scroll back
            irqDisable(IRQ_HBLANK);
            sOn = false;
            REG_BG1HOFS = sBase[1];
            REG_BG2HOFS = sBase[2];
            REG_BG3HOFS = sBase[3];
        }
        return;
    }
    // Build the offsets for the frame about to be drawn.
    s32 ramp = sRippleLeft ? sRippleAmp * sRippleLeft / sRippleTotal : 0;
    // the shockwave front travels down the screen as it fades
    s32 front = sRippleLeft ? (sRippleTotal - sRippleLeft) * 192 / sRippleTotal : 0;
    for (int y = 0; y < 192; y++) {
        s32 w = 0, b = 0;
        if (ramp) {
            s32 d = y - front;
            s32 env = d < 0 ? 64 + d : 64 - d / 2;          // strongest at the front, trailing tail
            if (env > 0)
                w += kSin[(y * 3 + sPhase * 5) & 63] * ramp * env / (64 * 64);
        }
        if (sDream)
            w += kSin[(y + sPhase) & 63] * 3 / 64 + kSin[(y * 2 - sPhase) & 63] / 64;
        if (sHaze)
            b += kSin[(y * 4 + sPhase * 2) & 63] / 40;
        sOff[0][y] = (s8)w;
        sOff[1][y] = (s8)b;
    }
    if (sRippleLeft)
        sRippleLeft--;
    // line 0 is drawn before the first HBlank of the frame: set it now
    if (sRippleLeft || sDream) {
        REG_BG1HOFS = (u16)(sBase[1] + sOff[0][0]);
        REG_BG2HOFS = (u16)(sBase[2] + sOff[0][0]);
    }
    REG_BG3HOFS = (u16)(sBase[3] + sOff[0][0] + sOff[1][0]);
    sMask = (u8)((sRippleLeft || sDream) ? (BIT(1) | BIT(2) | BIT(3)) : BIT(3));   // haze: the backdrop only
    if (!sOn) {
        irqEnable(IRQ_HBLANK);
        sOn = true;
    }
}
