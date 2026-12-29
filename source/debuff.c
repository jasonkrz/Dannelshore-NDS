// Debuffs explained (debuff.h).
#include "debuff.h"
#include <stdio.h>
#include <string.h>
#include "guide.h"
#include "save.h"
#include "testmode.h"
#include "text.h"
#include "ui_slots.h"
#include "gen/assets.h"

extern const u8 gAilIconPx[DEBUFF_COUNT][128];

u32 gDebuffSeen;
u32 gAfflictFrom[AFF_COUNT];
static MobId sFrom[AIL_COUNT];
static u32 sNote;                       // first-time notes waiting, a bit each

const char *Debuff_Name(int k) { return k < AIL_COUNT ? gAilmentName[k] : gAfflictionName[k - AIL_COUNT]; }
bool Debuff_On(int k) { return k < AIL_COUNT ? Ailment_Has((u8)k) : Affliction_Has((u8)(k - AIL_COUNT)); }
int Debuff_Secs(int k) { return k < AIL_COUNT ? (Ailment_Ticks((u8)k, NULL) + 59) / 60 : 0; }

void Debuff_Effect(int k, bool now, char *out, int n)
{
    static const char *const kAff[AFF_COUNT] = {
        "Attack speed -5%", "Max HP -5%", "Move -5%", "Healing -10%", "Move -10%, attack speed -10%",
        "Lose 0.5% of max HP every 2 s outside towns", "EXP -15%", "Max HP -8%, jump -10%", "Max HP -10%, healing -25%",
    };
    if (k >= AIL_COUNT)
        snprintf(out, n, "%s", kAff[k - AIL_COUNT]);
    else
        Ailment_EffectText((u8)k, now ? Ailment_Pow((u8)k) : 0, now, out, n);
}

bool Debuff_BossEffect(int k, char *out, int n)
{
    if (k >= AIL_COUNT || k == AIL_SEAL || k == AIL_STUN)
        return false;
    Ailment_EffectText((u8)k, 1, false, out, n);
    return true;
}

const char *Debuff_Cause(int k)
{
    if (k < AIL_COUNT)
        return Ailment_Has((u8)k) && sFrom[k] < MOB_SPECIES_COUNT ? gMobNames[sFrom[k]] : NULL;
    u32 h = gAfflictFrom[k - AIL_COUNT];
    for (int i = 0; h && i < MOB_SPECIES_COUNT; i++)
        if (gMobHash[i] == h)
            return gMobNames[i];
    return NULL;
}

void Debuff_Cures(int k, char *out, int n)
{
    int len = 0;
    out[0] = 0;
    for (int i = 0; i < ITEM_COUNT && len < n - 1; i++) {
        bool hit = false;
        const char *nm = gItems[i].name;
        if (nm[0] && nm[strlen(nm) - 1] == '\x84')  // (its star) a crafted better copy of the same thing
            continue;
        if (k < AIL_COUNT)
            hit = gItems[i].use->useCures & (1u << k);
        else {
            const AilItemDef *d = Affliction_ItemDef((u16)i);
            hit = d && (d->remedy & (1u << (k - AIL_COUNT)));
        }
        if (hit)
            len += snprintf(out + len, n - len, "%s%s", len ? ", " : "", gItems[i].name);
    }
}

// the top screen's icon in the text layer's colours (make_fx.py PAL -> the nearest TC_*)
void Debuff_DrawIcon(int k, int x, int y)
{
    static const u8 kCol[16] = { 0, TC_WHITE, TC_GOLD, TC_GOLD, TC_LEGEND, TC_RED, TC_RED, TC_GREEN, TC_UNCOMMON,
                                 TC_CHIP_ON, TC_EPIC, TC_EPIC, TC_CHIP_EDGE, TC_WHITE, TC_MUTED, TC_SHADOW };
    const u8 *px = gAilIconPx[k];
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 16; c++) {
            u8 b = px[((r >> 3) * 2 + (c >> 3)) * 32 + (r & 7) * 4 + (c & 7) / 2];
            b = c & 1 ? b >> 4 : b & 15;
            if (b)
                Text_FillRect(x + c, y + r, 1, 1, kCol[b]);
        }
}

u32 Debuff_Stamp(void)
{
    u32 h = gAfflictions;
    for (int k = 0; k < AIL_COUNT; k++)
        h = h * 31 + (u32)Debuff_Secs(k) * 4 + Ailment_Pow((u8)k);
    return h;
}

void Debuff_Landed(int k, MobId by)
{
    if (k < AIL_COUNT)
        sFrom[k] = by;
    else
        gAfflictFrom[k - AIL_COUNT] = by < MOB_SPECIES_COUNT ? gMobHash[by] : 0;
    if (Debuff_Seen(k))
        return;
    gDebuffSeen |= 1u << k;
    sNote |= 1u << k;
    Save_RequestSoon();
}

bool Debuff_Tick(void)
{
    if (!sNote || UiTip_Up())
        return false;
    int k = __builtin_ctz(sNote);
    sNote &= sNote - 1;
    char b[200], c[80];
    Debuff_Effect(k, true, b, sizeof b - 120);
    const char *by = Debuff_Cause(k);
    if (by) {
        strncat(b, "\nFrom: ", sizeof b - strlen(b) - 1);
        strncat(b, by, sizeof b - strlen(b) - 1);
    }
    Debuff_Cures(k, c, sizeof c);
    strncat(b, k < AIL_COUNT ? "\nCured by: " : "\nStays until cured.\nCured by: ", sizeof b - strlen(b) - 1);
    strncat(b, c, sizeof b - strlen(b) - 1);
    UiTip_ShowNoteFor(Debuff_Name(k), b, DEBUFF_NOTE_S * 60);
    return UiTip_Up();
}

void Debuff_Load(u32 seen, const u32 *from)
{
    sNote = 0;
    gDebuffSeen = (seen & ((1u << DEBUFF_COUNT) - 1)) | (u32)gAfflictions << AIL_COUNT;   // carried from an older save: met
    memset(gAfflictFrom, 0, sizeof gAfflictFrom);
    if (from)
        memcpy(gAfflictFrom, from, sizeof gAfflictFrom);
    for (int k = 0; k < AIL_COUNT; k++)
        sFrom[k] = MOB_NONE;
}

void Debuff_TestUpdate(void)
{
    static u16 sT;
    if (!gTest.ail || ++sT != 4 * 60)
        return;
    for (int k = 0; k < DEBUFF_COUNT; k++)
        if (gTest.ail & (1u << k))
            Ailment_Test((u8)k, MOB_GREEN_POISON_FROG);
}
