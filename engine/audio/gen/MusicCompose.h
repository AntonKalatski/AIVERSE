// Sound generation: words -> music (the built-in "music.procedural" provider).
//
// planMusic reads the description (English and Russian) for mood (calm, happy, sad, tense, epic, battle, mysterious,
// victory, menu, explore), style (retro / chiptune, electronic, orchestral, ambient, lofi), tempo ("120 bpm"),
// length ("16 bars" / "16 тактов"), metre ("waltz" -> 3/4) and mode ("minor", "мажор"); request fields override.
// composeMusic turns the plan into synchronized stems (pad, bass, melody, drums), each a NoteRender.h Score of the
// same length: a chord progression per bar, a two-bar motif developed over the progression, a bass line and a drum
// pattern per mood. The stems loop seamlessly (release tails are folded back onto the start) and carry the adaptive
// intensity at which they fade in, so they drop into an audio.json "layers" playlist with its bpm grid.
//
// Deterministic: the same plan and seed give the same notes on every platform; rendering is NoteRender.h (CPU
// reference) or GpuNoteRender.h (GPU twin, tolerance-checked).
#pragma once
#include "NoteRender.h"
#include "SoundProvider.h"
#include <string>
#include <vector>

namespace aiverse::audio::gen {

struct MusicPlan {
    std::string mood = "calm";
    std::string style = "soft";       // soft, retro, electronic, orchestral, ambient, lofi
    float bpm = 96;
    int beatsPerBar = 4;
    int bars = 8;
    int root = 0;                     // pitch class of the key, C = 0
    std::string scaleName = "major";
    std::vector<int> scale;           // semitone offsets of the mode (7 entries)
    std::vector<int> progression;     // scale degree (0-based) of the chord of each bar, cycled
    float swing = 0;                  // 0..0.33: off-beat eighths are late by this fraction of a beat
    bool drums = true;
    std::vector<std::string> matched, ignored;
    std::string summary() const;      // "D minor, 140 bpm, 8 bars of 4/4, battle / electronic"
};

MusicPlan planMusic(const SoundRequest& request);

struct MusicStemScore {
    std::string name;
    float intensity = 0;
    Score score;
};

struct MusicScore {
    std::vector<MusicStemScore> stems;
    uint32_t loopFrames = 0;          // stems loop over [0, loopFrames); score.frames adds the release tail
};

MusicScore composeMusic(const MusicPlan& plan, uint32_t seed, int sampleRate);

// Folds everything after loopFrames back onto the start (seamless loop) and returns loopFrames * 2 values.
std::vector<float> foldLoop(const std::vector<float>& stereo, uint32_t loopFrames);

// Names of the moods / styles the vocabulary knows.
std::vector<std::string> musicMoods();
std::vector<std::string> musicStyles();

} // namespace aiverse::audio::gen
