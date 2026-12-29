// NPC voices, Animal Crossing style. While a speaker's
// words appear (the talk page's and the scene bubble's text reveal), short syllables play in that speaker's voice,
// their pitch following the sentence: a statement falls at its end, a question rises, "!" is higher and louder,
// "..." slower and lower, an ALL CAPS word jumps up, sad words sink and happy ones bounce. The same line always
// sounds the same (the jitter's seed is the text).
//   banks:   tools/voice_bank_2026_12_08.py -> audio/voice/*.wav (soundbank) + gen/voice_bank.c
//   who:     tools/npc_voices_2026_12_08.py -> content/voices.json + gen/npc_voice.c (by the name shown)
// One sound channel; a timbre's 12 samples (~21 KB) are in RAM only while one of its speakers talks. The music
// ducks about 4 dB meanwhile (music.c Music_Duck). Save & Options: Voices Full / Blip (one syllable a sentence) / Off.
#pragma once
#include <nds.h>

#define VOICE_TIMBRES 8
#define VOICE_SYLS 12            // a0 a1 e0 e1 i0 i1 o0 o1 u0 u1 m0 m1 (vowel x soft / hard attack, two hums)
enum { VOICE_SOFT, VOICE_CHIRP, VOICE_GRUFF, VOICE_SQUEAK, VOICE_HUM, VOICE_METAL, VOICE_HOLLOW, VOICE_BUBBLY };
#define VOICE_NONE 0xFF          // a silent speaker (objects, notices, the hero)

typedef struct { u8 timbre; s8 pitch; u8 speed; } VoiceDef;      // pitch: semitones; speed: x/16
typedef struct { const char *name; VoiceDef v; } VoiceName;
extern const u16 gVoiceSample[VOICE_TIMBRES][VOICE_SYLS];          // gen/voice_bank.c: soundbank SFX_* ids
extern const u16 gVoiceBytes[VOICE_TIMBRES];
extern const VoiceName gVoiceNames[];                              // gen/npc_voice.c
extern const u16 gVoiceNameCount;

enum { VOICES_FULL, VOICES_BLIP, VOICES_OFF };
extern u8 gVoiceMode;                    // Save & Options (save.h SAVEOPT_VOICE_*)
// Save & Options "Text": how fast a page is said (Reveal_Tick); 0 = Normal so older saves keep it
enum { TEXT_SPEED_NORMAL, TEXT_SPEED_SLOW, TEXT_SPEED_FAST, TEXT_SPEED_INSTANT };
extern u8 gTextSpeed;                    // (save.h SAVEOPT2_TEXT_*)

// The speaker of the next lines, by the name shown (an NPC, a scene speaker); NULL / the hero's own name: silent.
void Voice_Speaker(const char *name);
void Voice_Prefetch(const char *name);   // (wave 4F) name's syllables read ahead, one a call (scene.c, between lines)
// A page of text as the reveal counts it (text.c Text_RevealUnits): plans its syllables, pitches and pacing.
void Voice_Plan(const char *units, int n);
u8 Voice_Delay(int unit);                // quarter-frames to wait after this unit before the next appears
void Voice_Unit(int unit);               // this unit has just appeared: its syllable, if it has one
bool Voice_GiveBack(void);               // a load found no memory: the voice's samples go (false: none in RAM)
void Voice_End(void);                    // the talk is over: quiet, its samples out of RAM, the music back up

// The text reveal (about 34 letters a second, the voice's pace and pauses): a page of speech appears a few letters a
// frame, each fading in (WoW style). The music ducks while the page is being said.
// Reveal_Text draws the page's text in place of Text_DrawLines (lines 0: all of it, wrapped) and returns the same rest;
// the same text drawn again at the same place carries on where it was. Reveal_Tick each frame adds the next letters;
// skip (A / a tap) shows the whole page at once, cuts the voice and returns true (the press is used; a press once the
// words are all out isn't, so it turns the page). A page that redraws without
// speech calls Reveal_Clear first, so the reveal stops drawing over it; Reveal_Forget at the end of a talk.
const char *Reveal_Text(int x, int y, int w, const char *text, int lines);
bool Reveal_Tick(bool skip);
bool Reveal_Busy(void);
void Reveal_Clear(void);
void Reveal_Forget(void);
