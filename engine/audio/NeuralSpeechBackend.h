// Neural voices for SpeechPlayer: Piper / VITS models through SYNAPSE (engine/audio/speech/NeuralVoice.h), rendered
// on one background thread so a game frame never waits for a line.
//
//   speech.setReader(platform::readContentFile);
//   speech.setNeural(audio::makeNeuralSpeechBackend(platform::readContentFile));
//
// Models load on first use (<model> and <model>.json through the reader; a failed load is remembered and reported
// for every line of that model) and stay loaded. Lines render in submission order; render() runs on the calling
// thread after the line in progress. Web builds without threads render inside submit() (the frame waits; prefer
// "baked" lines there).
#pragma once
#include "SpeechPlayer.h"

#include <functional>
#include <memory>
#include <string>

namespace aiverse::audio {

struct NeuralSpeechOptions {
    size_t lanes = 0;            // worker threads of the model (0 = half the hardware threads)
    int maxIds = 256;            // see speech::NeuralVoiceOptions
    uint32_t maxPlans = 1;
    uint32_t seed = 1;
};

std::shared_ptr<SpeechNeuralBackend> makeNeuralSpeechBackend(std::function<bool(const std::string& path, std::string& out)> reader,
                                                             const NeuralSpeechOptions& options = {});

} // namespace aiverse::audio
