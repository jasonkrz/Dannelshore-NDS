// NPC voices (voice.h). The reveal (ui_talk.c, scene.c) hands over a page's text once as "units" (the letters,
// spaces and item links in the order they appear) and then calls Voice_Unit as each appears; this plans, per unit,
// the syllable it plays (if any), its pitch and loudness, and how long the reveal waits after it.
#include "voice.h"
#include <maxmod9.h>
#include <string.h>

#include "log.h"
#include "music.h"
#include "player.h"
#include "sfx.h"
#include "soundbank.h"
#include "text.h"

u8 gVoiceMode = VOICES_FULL;

#define MAXU 640                    // units a page (a scene page: 7 lines of ~45)
#define NO_SYL 0xFF
#define BASE_QF 7                   // quarter-frames a unit at speed 1: 1.75 frames, ~34 letters a second (speech)
#define PAUSE_COMMA 24              // 6 frames after , ; :
#define PAUSE_STOP 48               // 12 frames after . ? !
#define VOL 112                     // 0..255, under the effects level (mmSetEffectsVolume)

static VoiceDef sV;
static bool sOn;                    // this speaker has a voice (and voices are on)
static int sLoaded = -1;            // the timbre in RAM, -1 none
static mm_sfxhand sHand;
static int sN;
static u8 sSyl[MAXU], sVol[MAXU], sDelay[MAXU];
static s8 sSemi[MAXU];

// 1024 * 2^(s/12), s = -12..12: maxmod's effect rate (1024 = as recorded)
static const u16 kRate[25] = { 512, 542, 575, 609, 645, 683, 724, 767, 813, 861, 912, 967, 1024, 1085, 1149, 1218,
                               1290, 1367, 1448, 1534, 1625, 1722, 1825, 1933, 2048 };

// (perf, wave 4F) a scene reads its next speaker's syllables ahead, one a frame while nobody is talking
// (Voice_Prefetch): the first line no longer stops for all of them at once (~12 ms). sPreT: the timbre part-way in,
// its first sPreI syllables loaded.
static int sPreT = -1, sPreI;
static u16 sHave;                                   // the syllables that are in: one there was no memory for is silent
_Static_assert(VOICE_SYLS <= 16, "sHave: a bit a syllable");

#define VOICE_KEEP_KB 12                            // never the last of the memory: a scene's next person needs ~8 KB, and must load
static void Read(int t, int i)
{
    if (Log_HeapFreeKb() >= VOICE_KEEP_KB && !mmLoadEffect(gVoiceSample[t][i]))
        sHave |= (u16)(1u << i);
    else
        Log("voice %d: no memory for syllable %d, heap free %lu KB", t, i, (unsigned long)Log_HeapFreeKb());
}

static void Unload(void)
{
    Sfx_Settle();                                   // (starts don't wait for their handle, sfx.c)
    Sfx_Cancel(&sHand);
    if (sPreT >= 0) {
        for (int i = 0; i < sPreI; i++)
            if (sHave & (1u << i))
                mmUnloadEffect(gVoiceSample[sPreT][i]);
        sPreT = -1;
        sHave = 0;
    }
    if (sLoaded < 0)
        return;
    for (int i = 0; i < VOICE_SYLS; i++)
        if (sHave & (1u << i))
            mmUnloadEffect(gVoiceSample[sLoaded][i]);
    sHave = 0;
    Log("voice %d unloaded, heap free %lu KB", sLoaded, (unsigned long)Log_HeapFreeKb());
    sLoaded = -1;
}

// no memory for a picture, even with the music out (asset.c Asset_Alloc): the voice's samples go, and this
// speaker is silent till the next one. False: none in RAM.
bool Voice_GiveBack(void)
{
    if (!sHave)
        return false;
    int t = sLoaded >= 0 ? sLoaded : sPreT;
    Unload();
    sLoaded = t;
    Log("voice %d put out for memory, heap free %lu KB", t, (unsigned long)Log_HeapFreeKb());
    return true;
}

static void Load(int t)
{
    if (t == sLoaded)
        return;
    int from = 0;
    if (sPreT == t) {                               // part of it is in already
        from = sPreI;
        sPreT = -1;
    } else {
        Unload();
    }
    for (int i = from; i < VOICE_SYLS; i++)
        Read(t, i);
    sLoaded = t;
    Log("voice %d loaded (%u B), heap free %lu KB", t, gVoiceBytes[t], (unsigned long)Log_HeapFreeKb());
}

// name's voice; false: silent (voices off, the hero, objects and notices)
static bool VoiceOf(const char *name, VoiceDef *out)
{
    if (!name || !*name || gVoiceMode == VOICES_OFF || !gSfxLevel)
        return false;
    if ((gPlayer.name[0] && !strcmp(name, gPlayer.name)) || !strcmp(name, "You"))
        return false;                               // the hero's own lines are silent
    VoiceDef v = { VOICE_SOFT, 0, 16 };             // someone not in the table: a plain voice
    for (int i = 0; i < gVoiceNameCount; i++)
        if (!strcmp(gVoiceNames[i].name, name)) {
            v = gVoiceNames[i].v;
            break;
        }
    if (v.timbre >= VOICE_TIMBRES)
        return false;                               // objects, notices
    *out = v;
    return true;
}

void Voice_Prefetch(const char *name)
{
    VoiceDef v;
    if (!VoiceOf(name, &v) || v.timbre == sLoaded)
        return;
    if (sPreT != v.timbre) {                        // (another one part-way, or the last speaker's: out)
        Unload();
        sPreT = v.timbre;
        sPreI = 0;
    }
    if (sPreI < VOICE_SYLS) {
        Read(sPreT, sPreI);
        sPreI++;
    }
    if (sPreI == VOICE_SYLS) {
        sLoaded = sPreT;
        sPreT = -1;
        Log("voice %d loaded ahead, heap free %lu KB", sLoaded, (unsigned long)Log_HeapFreeKb());
    }
}

void Voice_Speaker(const char *name)
{
    sOn = false;
    sN = 0;
    sV = (VoiceDef){ VOICE_SOFT, 0, 16 };           // the pace even when silent
    VoiceDef v;
    if (!VoiceOf(name, &v))
        return;
    sV = v;
    if (!sV.speed)
        sV.speed = 16;
    Load(v.timbre);
    sOn = true;                                     // (the music ducks while a page is being said: Reveal_*)
}

void Voice_End(void)
{
    Unload();
    sOn = false;
    sN = 0;
    Music_Duck(false);
}

static bool VAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool VUpper(char c) { return c >= 'A' && c <= 'Z'; }
static char VLower(char c) { return VUpper(c) ? (char)(c + 32) : c; }
static int VowelOf(char c)
{
    switch (VLower(c)) {
    case 'a': return 0;
    case 'e': return 1;
    case 'i': case 'y': return 2;
    case 'o': return 3;
    case 'u': return 4;
    default: return -1;
    }
}

// a word's mood: -1 sad, +1 happy, 0 neither (a few common words; a prefix match: "sorry", "thanks", "thank you")
static int Mood(const char *w, int len)
{
    static const char *const kSad[] = { "sorry", "lost", "dead", "died", "die", "grief", "gone", "alone", "afraid",
                                        "never", "miss", "cold", "tired", "sad", "tears", "funeral", "fallen" };
    static const char *const kHappy[] = { "wonderful", "thank", "great", "happy", "lovely", "glad", "hooray", "yay",
                                          "welcome", "brilliant", "splendid", "marvel", "hello", "delight" };
    char b[16];
    if (len < 3 || len >= (int)sizeof b)
        return 0;
    for (int i = 0; i < len; i++)
        b[i] = VLower(w[i]);
    b[len] = 0;
    for (unsigned i = 0; i < sizeof kSad / sizeof kSad[0]; i++)
        if (!strncmp(b, kSad[i], strlen(kSad[i])) && len <= (int)strlen(kSad[i]) + 2)
            return -1;
    for (unsigned i = 0; i < sizeof kHappy / sizeof kHappy[0]; i++)
        if (!strncmp(b, kHappy[i], strlen(kHappy[i])))
            return 1;
    return 0;
}

void Voice_Plan(const char *u, int n)
{
    sN = n > MAXU ? MAXU : n;                       // (planned even when silent: the pace is the same)
    u32 seed = 2166136261u;                         // the jitter's seed: the text itself (FNV-1a)
    for (int i = 0; i < sN; i++)
        seed = (seed ^ (u8)u[i]) * 16777619u;
    int base = BASE_QF * 16 / sV.speed;
    for (int i = 0; i < sN; i++) {
        sSyl[i] = NO_SYL;
        sSemi[i] = 0;
        sVol[i] = VOL;
        sDelay[i] = (u8)base;
    }
    int s = 0;
    while (s < sN) {
        // one sentence: up to a run of . ? ! (and the spaces after), or the end
        int e = s;
        while (e < sN && !(u[e] == '.' || u[e] == '?' || u[e] == '!'))
            e++;
        int stop = e;                               // its terminator run [stop, e)
        while (e < sN && (u[e] == '.' || u[e] == '?' || u[e] == '!' || u[e] == '"' || u[e] == '\''))
            e++;
        bool q = false, ex = false, ell = false;
        for (int i = s; i < e; i++) {
            q |= u[i] == '?' && i >= stop;
            ex |= u[i] == '!';
            ell |= u[i] == '.' && i + 2 < sN && u[i + 1] == '.' && u[i + 2] == '.';
        }
        int played[MAXU / 2], np = 0, hum = 0;
        for (int i = s; i < e;) {                   // the words
            if (!VAlpha(u[i])) {
                if (u[i] == ',' || u[i] == ';' || u[i] == ':')
                    sDelay[i] = (u8)(sDelay[i] + PAUSE_COMMA);
                i++;
                continue;
            }
            int w0 = i;
            while (i < e && (VAlpha(u[i]) || u[i] == '\''))
                i++;
            int wl = i - w0, letters = 0, caps = 0;
            for (int k = w0; k < i; k++)
                if (VAlpha(u[k])) {
                    letters++;
                    caps += VUpper(u[k]);
                }
            bool loud = letters >= 2 && caps == letters;
            int mood = Mood(u + w0, wl);
            for (int k = w0, li = 0; k < i; k++) {
                if (!VAlpha(u[k]))
                    continue;
                if (mood < 0)
                    sDelay[k] = (u8)(sDelay[k] * 5 / 4);
                if (li++ % 2)
                    continue;                       // every second letter speaks
                int v = VowelOf(u[k]), hard = 0;
                if (v >= 0)
                    hard = k > w0 && VAlpha(u[k - 1]) && VowelOf(u[k - 1]) < 0;
                else {
                    for (int j = k + 1; j < i && v < 0; j++)
                        v = VowelOf(u[j]);
                    hard = 1;
                }
                sSyl[k] = (u8)(v >= 0 ? v * 2 + hard : 10 + (hum++ & 1));
                int st = (ex ? 2 : 0) + (ell ? -2 : 0) + (loud ? 4 : 0) + (mood < 0 ? -2 : mood > 0 ? 2 + (np & 1) : 0);
                seed = seed * 1664525u + 1013904223u;
                st += (int)((seed >> 16) % 3) - 1;  // a step either way
                sSemi[k] = (s8)st;
                int vol = VOL * (ex ? 5 : 4) / 4 * (loud ? 6 : 5) / 5 * (ell ? 3 : 4) / 4;
                sVol[k] = (u8)(vol > 200 ? 200 : vol);
                if (np < (int)(sizeof played / sizeof played[0]))
                    played[np++] = k;
            }
        }
        static const s8 kFall[3] = { -1, -2, -3 }, kRise[3] = { 1, 3, 4 };
        for (int j = 0; j < 3 && j < np; j++) {     // the sentence's last three syllables
            int k = played[np - 1 - j];
            sSemi[k] = (s8)(sSemi[k] + (q ? kRise[2 - j] : stop < sN && u[stop] == '.' && !ell ? kFall[2 - j] : 0));
        }
        if (gVoiceMode == VOICES_BLIP)              // one syllable a sentence
            for (int j = 1; j < np; j++)
                sSyl[played[j]] = NO_SYL;
        for (int i = s; i < e; i++) {               // the pace: faster when excited, slower trailing off
            if (ex)
                sDelay[i] = (u8)(sDelay[i] * 4 / 5);
            if (ell)
                sDelay[i] = (u8)(sDelay[i] * 2 > 255 ? 255 : sDelay[i] * 2);
        }
        if (stop < sN)
            sDelay[e - 1] = (u8)(sDelay[e - 1] + PAUSE_STOP > 255 ? 255 : sDelay[e - 1] + PAUSE_STOP);
        s = e;
    }
}

u8 Voice_Delay(int unit) { return unit >= 0 && unit < sN ? sDelay[unit] : BASE_QF; }

void Voice_Unit(int unit)
{
    if (!sOn || unit < 0 || unit >= sN || sSyl[unit] == NO_SYL || sLoaded < 0 || !(sHave & (1u << sSyl[unit])))
        return;
    int st = sV.pitch + sSemi[unit];
    st = st < -12 ? -12 : st > 12 ? 12 : st;
    Sfx_Cancel(&sHand);                             // one voice: the next syllable cuts the last
    mm_sound_effect e = { .id = gVoiceSample[sLoaded][sSyl[unit]], .rate = kRate[st + 12], .handle = 0,
                          .volume = sVol[unit], .panning = 128 };
    Sfx_Start(&e, &sHand);
}

// ---- the reveal (voice.h Reveal_*) ----
// Each letter fades in over
// FADE_STEP x 3 frames as it appears (text.h TEXT_FADE_*), at the voice's pace and pauses.
#define FADE_STEP 2                 // frames a fade step
static const char *sRText;          // the page's text, where it's drawn, and how many lines (0: all)
static s16 sRX, sRY, sRW;
static u8 sRLines;
static u32 sRHash;                  // the text and place: drawn again (a highlight moved), it carries on
static int sRShown, sRTotal, sRNeed;
static int sRFaded;                 // units before this one are whole
static bool sRLive;                 // drawn since the last Reveal_Clear
static u16 sRNow;                   // frames since the page began
static u16 sRAt[TEXT_REVEAL_MAX];   // the frame each unit appeared
static u8 sRStep[TEXT_REVEAL_MAX];

static void Quiet(void)             // the page has been said (or skipped): the syllable cut, the music back up
{
    Sfx_Cancel(&sHand);
    Music_Duck(false);
}

static void Steps(int from, int to)
{
    for (int u = from; u < to && u < TEXT_REVEAL_MAX; u++) {
        int age = (u16)(sRNow - sRAt[u]) / FADE_STEP;
        sRStep[u] = (u8)(age >= TEXT_FADE_WHOLE ? TEXT_FADE_WHOLE : age);
    }
}

static const char *RDraw(int from, int to)
{
    Text_RevealBegin(from, to);
    Text_RevealSteps(sRStep);
    const char *rest = Text_DrawLines(sRX, sRY, sRW, sRText, TC_WHITE, sRLines ? sRLines : 99);
    int n = Text_RevealEnd();
    if (to == 0 && from == 0)
        sRTotal = n;
    return rest;
}

const char *Reveal_Text(int x, int y, int w, const char *text, int lines)
{
    u32 h = 2166136261u ^ (u32)(x * 31 + y * 7 + lines);
    for (const char *p = text; *p; p++)
        h = (h ^ (u8)*p) * 16777619u;
    sRText = text;
    sRX = (s16)x;
    sRY = (s16)y;
    sRW = (s16)w;
    sRLines = (u8)lines;
    sRLive = true;
    if (h == sRHash && sRTotal) {                   // the same page drawn again: what was showing, and on
        Steps(0, sRShown);
        return RDraw(0, sRShown);
    }
    sRHash = h;
    const char *rest = RDraw(0, 0);                 // counted, nothing drawn
    sRShown = sRNeed = sRFaded = 0;
    sRNow = 0;
    Voice_Plan(Text_RevealUnits(), sRTotal);
    if (sOn && sRTotal)
        Music_Duck(true);
    return rest;
}

void Reveal_Clear(void) { sRLive = false; }

void Reveal_Forget(void)
{
    sRLive = false;
    sRHash = 0;
    sRTotal = sRShown = sRFaded = 0;
}

bool Reveal_Busy(void) { return sRLive && sRShown < sRTotal; }

u8 gTextSpeed = TEXT_SPEED_NORMAL;

static void WholePage(void)         // every letter still to come, drawn whole
{
    for (int u = sRFaded; u < sRTotal && u < TEXT_REVEAL_MAX; u++)
        sRStep[u] = TEXT_FADE_WHOLE;
    Text_RevealBegin(sRFaded, sRTotal);
    Text_RevealSteps(sRStep);
    Text_DrawLines(sRX, sRY, sRW, sRText, TC_WHITE, sRLines ? sRLines : 99);
    Text_RevealEnd();
    sRShown = sRFaded = sRTotal;
}

bool Reveal_Tick(bool skip)
{
    if (!sRLive || sRFaded >= sRTotal)
        return false;
    bool saying = sRShown < sRTotal;
    sRNow++;
    if (skip && saying) {                           // the whole page at once, the voice cut
        WholePage();
        Quiet();
        return true;
    }
    if (gTextSpeed == TEXT_SPEED_INSTANT && saying) {   // Text speed Instant: the page at once,
        int first = sRShown;                             // one syllable for it (the press isn't used up)
        while (first < sRTotal && first < sN && sSyl[first] == NO_SYL)
            first++;
        WholePage();
        Music_Duck(false);
        if (first < sRTotal && first < sN)
            Voice_Unit(first);
        return false;
    }
    static const u8 kPace[4] = { 4, 3, 8, 4 };     // quarter-frames a frame: Normal, Slow, Fast, (Instant)
    sRNeed -= kPace[gTextSpeed & 3];
    while (sRShown < sRTotal && sRNeed <= 0) {
        Voice_Unit(sRShown);
        if (sRShown < TEXT_REVEAL_MAX)
            sRAt[sRShown] = sRNow;
        sRNeed += Voice_Delay(sRShown);
        sRShown++;
    }
    if (saying && sRShown >= sRTotal)
        Music_Duck(false);                          // said (its last syllable rings out)
    Steps(sRFaded, sRShown);
    if (sRShown > sRFaded) {
        Text_RevealBegin(sRFaded, sRShown);
        Text_RevealSteps(sRStep);
        Text_DrawLines(sRX, sRY, sRW, sRText, TC_WHITE, sRLines ? sRLines : 99);
        Text_RevealEnd();
    }
    while (sRFaded < sRShown && (sRFaded >= TEXT_REVEAL_MAX || sRStep[sRFaded] >= TEXT_FADE_WHOLE))
        sRFaded++;
    return false;
}
