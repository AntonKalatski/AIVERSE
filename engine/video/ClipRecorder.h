// REEL clip recording (docs/video.md, stage V4): pictures and game sound into one MP4 / MOV file.
//
// The host (game client, Studio, a tool) hands over presented frames as top-down RGBA8 (gfx::Device::
// captureNextFrame) or ready NV12, plus the mixed game sound (audio::AudioEngine::outputTap), with times on one
// recording clock that starts at start(). A worker thread fits each picture (2x2 box halving until it fits the
// size limit, even width/height), converts it to the encoder's layout, encodes and muxes; the caller's frame never
// waits for an encoder. When the worker falls behind, new pictures are dropped (counted in ClipStatus::dropped) and
// the previous picture stays on screen longer: the clip keeps real time.
//
// Codecs: the best encoder of the build (createVideoEncoder / createAudioEncoder: platform H.264 + AAC where the
// platform has them, built-in Motion-JPEG + PCM otherwise). H.264 / HEVC with AAC goes into .mp4, anything with
// Motion-JPEG or PCM into .mov; the extension of ClipConfig::path is set to match.
//
// Sound: the first picture's time is the start of the clip; sound from before it is dropped, a clip with less
// sound than picture is padded with silence, so both tracks start and end together.
//
// Instant replay (ClipConfig::replaySeconds > 0): the same pictures and sound are encoded all the time, but kept in
// memory instead of a file: the last replaySeconds (from a sync picture, so a little more) of encoded samples.
// saveReplay(path) writes what the memory holds as one clip and recording simply goes on; stop() writes nothing.
//
// Without threads (web build, ClipConfig::threaded = false) the work runs in pump(), called once per frame; stop
// then finishes over the following pump() calls (asynchronous encoders) and finished() says when the file is done.
//
// GPU-TWIN: exempt — control and I/O: queueing, timing, encoder calls and muxing. The per-pixel work it runs has its
// twins: halving (video.rgba_halve) and RGBA -> NV12 (video.rgb_to_nv12) in GpuVideoColor.h. A frame whose size
// changed mid-recording is resampled to the clip size by nearest pixel (rare path: a window resize).
#pragma once
#include "VideoCodec.h"
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace aiverse::video {

struct ClipConfig {
    std::string path;                    // output file; its extension is replaced with .mp4 or .mov
    int fps = 30;                        // pictures per second taken from the frames (frameDue)
    int maxWidth = 1920, maxHeight = 1080;   // larger pictures are halved until they fit (built-in codec: 1280x720)
    int bitrateKbps = 8000;              // platform encoders
    int quality = 80;                    // built-in Motion-JPEG, 1..100
    Codec video = Codec::Unknown;        // Unknown = best available
    Codec audio = Codec::Unknown;
    bool sound = true;                   // false: no audio track
    uint32_t sampleRate = 48000;
    uint16_t channels = 2;
    size_t maxQueuedFrames = 6;          // pictures waiting for the worker; more are dropped
    double maxSeconds = 0;               // 0 = until stop(); otherwise pictures past this time are ignored
    double replaySeconds = 0;            // > 0: instant replay, keep the last N seconds in memory (saveReplay)
    bool threaded = true;
};

// The last saveReplay() result.
struct ReplayStatus {
    uint64_t saved = 0;                  // replays written so far (a new one finished when this grows)
    bool ok = true;
    std::string path;                    // the file written (extension set like a clip's)
    uint64_t frames = 0;
    int64_t durationUs = 0;
    uint64_t bytes = 0;
    std::string error;
};

struct ClipStatus {
    bool recording = false;              // between start() and stop()
    bool finished = false;               // the file is closed (after stop)
    bool ok = true;                      // false after an encoder or file error (see error)
    std::string path;                    // the file actually written
    std::string videoBackend, audioBackend;
    Codec videoCodec = Codec::Unknown, audioCodec = Codec::Unknown;
    int width = 0, height = 0;           // clip size (0 until the first picture)
    uint64_t frames = 0;                 // pictures written (replay: pictures held in memory)
    uint64_t dropped = 0;                // pictures dropped (worker behind, or after maxSeconds)
    uint64_t missed = 0;                 // fps slots no picture arrived for: the game drew fewer frames than the
                                         // clip's fps (slow or throttled window) or a read-back was still on its way;
                                         // the previous picture stays on screen longer, the clip keeps real time
    int64_t durationUs = 0;              // picture track length so far (replay: length held in memory)
    uint64_t bytes = 0;                  // file size so far (replay: bytes held in memory)
    std::string error;
};

class ClipRecorder {
public:
    ClipRecorder();
    ~ClipRecorder();   // stops and finishes a running recording
    ClipRecorder(const ClipRecorder&) = delete;
    ClipRecorder& operator=(const ClipRecorder&) = delete;

    // Opens the file and the encoders. False (nothing recording) with a reason when the file or an encoder
    // cannot start.
    bool start(const ClipConfig& config, std::string* error = nullptr);
    bool recording() const;

    // True when a picture at `timeUs` (recording clock, microseconds since start) is due for the clip's fps.
    bool frameDue(int64_t timeUs) const;
    // A presented frame, top-down RGBA8 bytes (width*height*4). False when it was not taken (not due, queue full,
    // past maxSeconds, not recording, bad size).
    bool pushFrame(int width, int height, std::vector<uint8_t> rgba, int64_t timeUs);
    // A picture already as a VideoFrame (Rgba8 or Nv12); its ptsUs is the recording time.
    bool pushFrame(VideoFrame frame);
    // Mixed game sound in order, interleaved floats at ClipConfig::sampleRate / channels, continuous since start().
    void pushSound(std::span<const float> interleaved);

    // Without threads: runs the queued work (call every frame). Threaded recorders do nothing here.
    void pump();
    // Ends the recording. Threaded (or synchronous encoders): drains, writes the index and closes the file before
    // returning. Unthreaded with an asynchronous encoder: returns at once; keep calling pump() until finished().
    bool stop(ClipStatus* result = nullptr);
    bool finished() const;

    ClipStatus status() const;

    // Instant replay: writes the last ClipConfig::replaySeconds to `path` (extension replaced like a clip's). Runs on
    // the worker after the pictures already handed over (unthreaded: in pump()); replayStatus().saved grows when the
    // file is closed. False when not recording in replay mode.
    bool saveReplay(const std::string& path);
    ReplayStatus replayStatus() const;

    struct Impl;
private:
    std::shared_ptr<Impl> impl_;
};

// The size a w x h picture is recorded at: halved until it fits maxW x maxH, then rounded down to even numbers
// (4:2:0 encoders). 0 x 0 when nothing fits (a picture smaller than 2x2).
void clipSize(int w, int h, int maxW, int maxH, int& outW, int& outH, int& halvings);

} // namespace aiverse::video
