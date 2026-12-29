// Gear on the Mob class form. The ribbon pig can't wear the hero's gear layers, so the visible
// hat, top and weapon (cosmetics over equipment) show as three small props built from the items' own icons by
// tools/form_gear.py (ui/formgear.raw): a hat on the head, the top as a little coat over the back, the weapon
// level in the mouth (head forward, the handle tucked behind the snout). Anchors are per frame of the form.
//
// They are composited straight into the form's frame: the pig's 4bpp frame is widened to 8bpp with its
// colours in bank 14 of the player's ext palette 0 and the props' in bank 15 (banks 0-13 are the hero's
// gear + look layers), so the form stays ONE sprite (OAM_PLAYER): no extra OAM entries, no pooled palette,
// 2 KB of stream VRAM instead of 1 KB. Only a class's own form shows gear (Druid's boar buff doesn't).
#pragma once
#include <nds.h>
#include "data_types.h"

// The 8bpp frame to show for this form frame, uploaded through the stream cell of oamId, or NULL when the
// form has no gear to show (draw the plain 16-colour frame then). Use ext palette 0, 256 colours, *size.
u16 *FormGear_Frame(int oamId, MobId species, u8 frame, SpriteSize *size);
// Composite form frame `frame` with the worn props into dst (w*h 8bpp tiles, colours 224+ / 240+) and give the
// 32 colours (bank 14 = the form, bank 15 = the props). False if this species has no form gear data.
bool FormGear_Compose(MobId species, u8 frame, u8 *dst, u16 *pal32);
// Same with explicit items (hat, top, weapon; ITEM_NONE = none) over the caller's 4bpp frame + palette, for the
// Class page preview (classprev.c); the worn-gear cache is not touched. FormGear_Size: the form's w, h.
bool FormGear_ComposeItems(MobId species, u8 frame, const u8 *src4, const u16 *formPal, const u16 items[3],
                           u8 *dst, u16 *pal32);
bool FormGear_Size(MobId species, u8 *w, u8 *h);
