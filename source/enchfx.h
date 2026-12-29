// Scroll result effect over the player's head (MapleStory Enchant Success / Failure,
// restyled by tools/make_fx.py into fx/enchant/<k>.bin). Frames are uploaded to sprite
// VRAM only while it plays (~14 x 2 KB) and freed right after; if VRAM is too full
// at that moment the effect is skipped (the result toast still shows).
#pragma once
#include <nds.h>

void EnchFx_Play(bool success);
// MapleStory's LEVEL UP (Effect.wz/BasicEff.img/LevelUp): the light pillars + the green banner
enum { ENCH_SUCCESS, ENCH_FAILURE, ENCH_LEVELUP, ENCH_REAPER };   // fx/enchant/<k>.bin (pack_assets ENCH_NAMES)
// an anim with flags 1 is drawn at 2x (affine, double-size) and faces the way the hero does: the
// Necromancer's Grim Reaper (Reaper's Harvest; skills.json "big_effect")
void EnchFx_PlayKind(u8 kind);
void EnchFx_Update(void);
void EnchFx_Draw(void);
