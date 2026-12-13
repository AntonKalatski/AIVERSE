// AIVERSE VOICE · per-speaker adaptive jitter buffer with Opus FEC and concealment.
//
// push() takes packets as they arrive (any order, duplicates and late packets are dropped); pull() is called once per
// 20 ms of played audio and always yields exactly one frame. The playout delay adapts to the measured interarrival
// jitter (RFC 3550 estimator): target = 2 x jitter + one frame + late boost, clamped to [minFrames, maxFrames]. Each
// late packet adds one frame of boost (the mean-deviation estimate underrates wide jitter); the boost decays one frame
// per kLateDecayFrames without late packets. When the frame due is missing and less playout time than the target is queued,
// playout holds (one concealed frame, the sequence does not advance), which is how the delay grows to a raised target
// mid-spurt. Otherwise a missing frame is
// rebuilt from the next packet's in-band FEC when that packet is already here, otherwise concealed; after
// kMaxConcealFrames missing frames in a row, or an end-of-talk packet, the buffer goes quiet and rebuffers on the
// next talk spurt. Control code: no GPU twin (out of scope of the twin rule).
#pragma once
#include "VoiceCodec.h"
#include "VoiceFormat.h"
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::voice {

enum class FrameKind : uint8_t { Silence, Decoded, Fec, Concealed };

struct JitterSettings { int minFrames = 2, maxFrames = 10; };

struct JitterStats {
    uint32_t received = 0, decoded = 0, fec = 0, concealed = 0, late = 0, duplicates = 0, dropped = 0, talkSpurts = 0;
    uint32_t held = 0; // concealed frames inserted to grow the playout delay
    float jitterMs = 0.f;
    int targetFrames = 0;
    int bufferedFrames = 0;
};

class JitterBuffer {
public:
    static constexpr int kSlots = 64;
    static constexpr int kMaxConcealFrames = 5;
    static constexpr int kLateDecayFrames = 500; // 10 s

    explicit JitterBuffer(JitterSettings s = {});
    void push(const VoicePacket& p, uint64_t arrivalMs);
    FrameKind pull(std::span<float> out);
    bool playing() const { return playing_; }
    const JitterStats& stats() const { return stats_; }
    void reset();
private:
    struct Slot { bool valid = false; uint16_t seq = 0; uint8_t flags = 0; std::vector<uint8_t> payload; };
    Slot& slot(uint16_t seq) { return slots_[seq % kSlots]; }
    int buffered() const;
    int span() const; // frames of playout time queued: up to the newest packet held, gaps included
    void stop();
    void updateTarget();

    JitterSettings settings_;
    VoiceDecoder decoder_;
    std::array<Slot, kSlots> slots_{};
    JitterStats stats_;
    bool playing_ = false, haveFirst_ = false, haveArrival_ = false;
    uint16_t nextSeq_ = 0, firstSeq_ = 0, lastArrivalSeq_ = 0;
    uint64_t lastArrivalMs_ = 0;
    float jitter_ = 0.f;
    int missingRun_ = 0;
    int lateBoost_ = 0, sinceLate_ = 0;
};

} // namespace aiverse::voice
