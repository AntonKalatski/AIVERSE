// REEL: the sound of a video as a mixer clip (docs/video.md, stage V2). The clip is played as an ordinary voice of
// the AudioEngine (bus, volume, 3D position, ducking all apply), and the voice's play time is the audio master of
// the VideoPlayer clock, so the picture follows what the listener hears.
#pragma once
#include "VideoPlayer.h"
#include "engine/audio/Audio.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace aiverse::video {

// Whole sound of the clip as 16-bit PCM (nullptr without a decodable audio track). Long clips are streamed in a
// later stage; V2 decodes the full track once at open.
inline std::shared_ptr<audio::Clip> makeVideoClip(const VideoPlayer& p) {
    AudioBlock b;
    if (!p.readAllAudio(b) || !b.channels || !b.sampleRate) return nullptr;
    auto c = std::make_shared<audio::Clip>();
    c->channels = std::min<int>(b.channels, 2);
    c->sampleRate = int(b.sampleRate);
    const size_t frames = b.frames();
    c->pcm.resize(frames * size_t(c->channels));
    for (size_t i = 0; i < frames; ++i)
        for (int ch = 0; ch < c->channels; ++ch) {
            float v = b.samples[i * b.channels + size_t(ch)];
            if (b.channels > 2 && ch == 1) v = b.samples[i * b.channels + 1];   // keep front left/right of surround
            c->pcm[i * size_t(c->channels) + size_t(ch)] = int16_t(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
        }
    c->rms = audio::measureRms(*c);
    return c;
}

// Clip time the listener has heard, for VideoPlayer::update(dt, heardUs): voice time plus completed loops.
// Returns -1 when the voice is not playing (the player then falls back to game time).
inline int64_t heardMicroseconds(float voiceSeconds, uint32_t completedLoops, int64_t durationUs) {
    if (!(voiceSeconds >= 0)) return -1;
    return int64_t(completedLoops) * durationUs + int64_t(double(voiceSeconds) * 1e6);
}

} // namespace aiverse::video
