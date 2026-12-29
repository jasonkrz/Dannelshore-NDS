// Floating damage numbers (sprites, rising + fading), MapleStory style.
#pragma once
#include <nds.h>

// each status tick has its own colour: bleed dark red, burn orange, spores yellow-green, poison purple;
// heals green, MP blue. Fonts 0..4 are packed (gen_art.py); the rest are recoloured from them (dmgnum.c).
enum DmgStyle {
    DMG_NORMAL, DMG_CRIT, DMG_TAKEN, DMG_MISS, DMG_HEAL,
    DMG_BLEED, DMG_BURN, DMG_SPORE, DMG_POISON, DMG_MANA,
    DMG_STYLE_COUNT
};
#define DMG_WEAK     0x40       // or'ed into the style: a small arrow up after the number (the foe is weak to it)
#define DMG_RESIST   0x80       // ... down (it resists it)
#define DMG_SRC_MOB(i) ((u8)((i) + 1))   // a number's source: monster i (0 = unknown, placed by position)

void DmgNum_Init(void);
void DmgNum_Spawn(s32 worldX, s32 worldY, s32 value, u8 style);   // value ignored for DMG_MISS
// Same, from a known source: its multi-hit numbers stack in one column and other sources' numbers keep clear of it.
// Damage-over-time styles (bleed / burn / spore / poison) from a source show the first tick, then two ticks summed.
void DmgNum_SpawnFrom(u8 src, s32 worldX, s32 worldY, s32 value, u8 style);
void DmgNum_Flush(u8 src);    // a source died: show its held DoT tick now
void DmgNum_Update(void);
void DmgNum_Draw(void);
// (gfx.c Gfx_LineBudget) the number an OAM id shows: its age (false: none); drop it for good
bool DmgNum_AgeAt(int oamId, u8 *age);
void DmgNum_DropAt(int oamId);
