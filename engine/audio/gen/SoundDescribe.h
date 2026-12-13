// Sound generation: words -> layered synth recipe (the built-in "sfx.procedural" provider).
//
// The description is split into words (English and Russian; case-insensitive, word stems so "explosions" and
// "взрыва" match). Archetype words pick the shape of the sound (explosion, laser, coin, footstep, wind, ...);
// modifier words bend it (heavy, short, distant, retro, metallic, high, soft, ...). Unknown words are reported,
// never fatal: an empty or unknown description gives a neutral blip. The same text + seed always gives the same
// layers, and variations differ by small seeded jitter, so a bank can hold several takes of one description.
//
// The recipe is ordinary Synth.h layers: it renders with renderSynth and serialises to the audio.json "synth"
// shape, so an agent or a person can take a generated sound and keep tuning it by hand.
//
// GPU-TWIN: exempt — control: word matching and a few dozen parameters per sound; rendering is Synth.h (exempt,
// see there) or the note renderer (NoteRender.h, GPU twin).
#pragma once
#include "../Synth.h"
#include <cstdint>
#include <string>
#include <vector>

namespace aiverse {
class Json;
}

namespace aiverse::audio::gen {

struct EffectRecipe {
    std::string archetype;              // e.g. "explosion"; "blip" when nothing matched
    std::vector<SynthLayer> layers;
    bool loop = false;                  // ambience (wind, rain, engine) is meant to loop
    std::vector<std::string> matched;   // words that chose or changed the sound
    std::vector<std::string> ignored;   // words that did nothing
};

// `variation` 0.. gives distinct takes of the same description; `duration` > 0 stretches the result to that length.
EffectRecipe describeEffect(const std::string& text, uint32_t seed, int variation = 0, float duration = 0);

// Lower-case words of `text` (ASCII and Cyrillic folded), split on anything that is not a letter or digit.
std::vector<std::string> describeWords(const std::string& text);

// The audio.json "synth" value for these layers (array of layer objects).
Json synthToJson(const std::vector<SynthLayer>& layers);

// Archetype names the vocabulary knows (for docs, Studio hints and tests).
std::vector<std::string> effectArchetypes();

} // namespace aiverse::audio::gen
