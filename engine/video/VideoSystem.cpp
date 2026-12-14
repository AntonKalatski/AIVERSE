// REEL presentation system. See VideoSystem.h.
#include "VideoSystem.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace aiverse::video {

void VideoSystem::release(Instance& in, const Host& host) {
    if (host.audio && in.voice != audio::kNoVoice) host.audio->stop(in.voice, 0.05f);
    in.voice = audio::kNoVoice;
    in.texture.release();
    in.player.close();
}

void VideoSystem::clear(const Host& host) {
    for (auto& [k, in] : instances_) release(*in, host);
    instances_.clear();
}

const VideoSystem::Instance* VideoSystem::instance(Entity e) const {
    auto it = instances_.find(key(e));
    return it == instances_.end() ? nullptr : it->second.get();
}
gfx::TextureHandle VideoSystem::texture(Entity e) const {
    const Instance* in = instance(e);
    return in ? in->texture.texture() : gfx::TextureHandle{};
}

void VideoSystem::update(World& world, int64_t dtUs, const Host& host) {
    std::set<uint64_t> seen;
    world.each<VideoSource, VideoPlayback>([&](Entity e, VideoSource& src, VideoPlayback& pb) {
        const uint64_t k = key(e);
        seen.insert(k);
        auto& slot = instances_[k];
        if (slot && slot->openedPath != src.path) { release(*slot, host); slot.reset(); }   // path changed: reopen
        const bool fresh = !slot;
        if (fresh) slot = std::make_unique<Instance>();
        Instance& in = *slot;

        if (fresh) {
            in.openedPath = src.path;
            VideoPlayer::Options o;
            o.threaded = host.threaded;
            o.loop = src.loop;
            o.ratePermille = src.ratePermille;
            if (src.path.empty()) return;
            if (host.open) {
                auto bytes = host.open(src.path);
                if (!bytes) { in.error = "cannot open " + src.path; return; }
                if (!in.player.open(std::move(bytes), o, &in.error)) return;
            } else if (!in.player.open(host.resolve ? host.resolve(src.path) : src.path, o, &in.error)) return;
            in.clip = makeVideoClip(in.player);
            in.seekSerial = pb.seekSerial;
            if (pb.positionUs > 0) in.player.seek(pb.positionUs);
            if (src.autoplay && !pb.ended) pb.playing = true;
        }
        if (!in.player.isOpen()) return;

        // Settings that may change live.
        if (src.loop != in.applied.loop) in.player.setLoop(src.loop);
        if (src.ratePermille != in.applied.ratePermille) in.player.setRate(src.ratePermille);
        // Only a mixer that actually renders can be the clock (AIVERSE_AUDIO=off / no device: game time drives).
        const bool soundOn = host.audio && host.audio->running() && in.clip && !src.muted && src.ratePermille == 1000;

        // Seek request.
        if (pb.seekSerial != in.seekSerial) {
            in.seekSerial = pb.seekSerial;
            in.player.seek(pb.positionUs);
            pb.ended = false;
            if (in.voice != audio::kNoVoice) {
                host.audio->seekVoice(in.voice, float(double(in.player.clock().position()) / 1e6));
                in.voiceLoops = in.player.clock().loops();
                in.lastVoiceTime = float(double(in.player.clock().position()) / 1e6);
                in.seekPending = true;   // the mixer reports the old voice time until it applies the seek
            }
        }

        // Play / pause.
        if (pb.playing && !in.player.clock().playing()) {
            if (in.player.clock().ended()) in.player.seek(0);
            in.player.play();
        } else if (!pb.playing && in.player.clock().playing()) in.player.pause();

        // Sound voice follows the picture state.
        float px = 0, py = 0, pz = 0;
        const bool positional = src.positional && host.position && host.position(e, px, py, pz);
        if (soundOn && pb.playing && in.voice == audio::kNoVoice) {
            audio::PlayParams p;
            p.volume = float(std::clamp(src.volumePermille, 0, 4000)) / 1000.0f;
            p.loop = src.loop ? 1 : 0;
            p.startAt = float(double(in.player.clock().position()) / 1e6);
            p.positional = positional;
            p.x = px; p.y = py; p.z = pz;
            in.voice = host.audio->playClip(in.clip, p, audio::Bus::Voice);
            in.voiceLoops = in.player.clock().loops();
            in.lastVoiceTime = p.startAt;
        } else if (in.voice != audio::kNoVoice && (!soundOn)) {
            host.audio->stop(in.voice, 0.05f);
            in.voice = audio::kNoVoice;
        }
        if (in.voice != audio::kNoVoice) {
            host.audio->pauseVoice(in.voice, !pb.playing);
            if (src.volumePermille != in.applied.volumePermille) {
                audio::VoiceParams vp;
                vp.volume = float(std::clamp(src.volumePermille, 0, 4000)) / 1000.0f;
                host.audio->setVoice(in.voice, vp);
            }
            if (positional) host.audio->setVoicePosition(in.voice, px, py, pz);
        }

        // Clock: audio master while the voice plays, game time otherwise.
        int64_t heard = -1;
        if (in.voice != audio::kNoVoice && pb.playing) {
            const audio::VoiceState vs = host.audio->voiceState(in.voice);
            if (vs.playing && in.seekPending) {
                if (std::abs(vs.time - in.lastVoiceTime) < 0.1f) in.seekPending = false;   // seek applied
            } else if (vs.playing) {
                if (vs.time + 0.25f < in.lastVoiceTime) ++in.voiceLoops;   // the looping voice wrapped
                // A voice whose time stands still while the game runs (stalled or silent device) stops being the
                // clock after half a second, so the picture never freezes on a mixer that does not render.
                in.stallUs = vs.time == in.lastVoiceTime ? in.stallUs + dtUs : 0;
                in.lastVoiceTime = vs.time;
                if (in.stallUs < 500000 && host.audioClock) heard = heardMicroseconds(vs.time, in.voiceLoops, in.player.durationUs());
            } else if (!src.loop) {
                in.voice = audio::kNoVoice;   // the sound finished; the picture finishes on game time
            }
        }
        in.player.update(dtUs, heard);
        if (host.device) in.texture.sync(*host.device, in.player);

        pb.positionUs = in.player.clock().position();
        if (in.player.clock().ended()) { pb.ended = true; pb.playing = false; }
        in.applied = src;
    });
    // Entities that lost their components or died.
    for (auto it = instances_.begin(); it != instances_.end();) {
        if (seen.count(it->first)) { ++it; continue; }
        release(*it->second, host);
        it = instances_.erase(it);
    }
}

} // namespace aiverse::video
