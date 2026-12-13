#include "JitterBuffer.h"

#include <algorithm>
#include <cmath>

namespace aiverse::voice {

JitterBuffer::JitterBuffer(JitterSettings s) : settings_(s) {
    for (auto& sl : slots_) sl.payload.reserve(kVoiceMaxPayload);
    stats_.targetFrames = settings_.minFrames;
}

void JitterBuffer::reset() {
    for (auto& sl : slots_) { sl.valid = false; sl.payload.clear(); }
    playing_ = haveFirst_ = haveArrival_ = false;
    missingRun_ = 0;
    jitter_ = 0.f;
    lateBoost_ = sinceLate_ = 0;
    stats_ = {};
    stats_.targetFrames = settings_.minFrames;
    decoder_.reset();
}

int JitterBuffer::buffered() const {
    const uint16_t base = playing_ ? nextSeq_ : firstSeq_;
    int n = 0;
    for (const auto& sl : slots_)
        if (sl.valid && seqDelta(base, sl.seq) >= 0) ++n;
    return n;
}

int JitterBuffer::span() const {
    const uint16_t base = playing_ ? nextSeq_ : firstSeq_;
    int n = 0;
    for (const auto& sl : slots_)
        if (sl.valid) n = std::max(n, seqDelta(base, sl.seq) + 1);
    return n;
}

void JitterBuffer::stop() {
    playing_ = false;
    haveFirst_ = false;
    missingRun_ = 0;
    for (auto& sl : slots_) {
        if (!sl.valid) continue;
        if (seqDelta(nextSeq_, sl.seq) < 0) { sl.valid = false; continue; }
        // Packets already queued after the gap start the next talk spurt.
        if (!haveFirst_ || seqDelta(firstSeq_, sl.seq) < 0) { firstSeq_ = sl.seq; haveFirst_ = true; }
    }
}

void JitterBuffer::updateTarget() {
    const int base = int(std::ceil((2.f * jitter_ + float(kVoiceFrameMs)) / float(kVoiceFrameMs)));
    stats_.targetFrames = std::clamp(base + lateBoost_, settings_.minFrames, settings_.maxFrames);
}

void JitterBuffer::push(const VoicePacket& p, uint64_t arrivalMs) {
    ++stats_.received;
    // Interarrival jitter, RFC 3550: D = (arrival delta) - (send delta).
    if (haveArrival_) {
        const int ds = seqDelta(lastArrivalSeq_, p.seq);
        if (ds > 0) {
            const float d = float(int64_t(arrivalMs) - int64_t(lastArrivalMs_)) - float(ds * kVoiceFrameMs);
            jitter_ += (std::fabs(d) - jitter_) / 16.f;
            lastArrivalMs_ = arrivalMs;
            lastArrivalSeq_ = p.seq;
        }
    } else {
        haveArrival_ = true;
        lastArrivalMs_ = arrivalMs;
        lastArrivalSeq_ = p.seq;
    }
    stats_.jitterMs = jitter_;
    updateTarget();

    if (playing_) {
        const int d = seqDelta(nextSeq_, p.seq);
        if (d < 0) {
            ++stats_.late;
            // A frame we already played around: the delay is too short for this path, raise the target.
            if (lateBoost_ < settings_.maxFrames) ++lateBoost_;
            sinceLate_ = 0;
            updateTarget();
            return;
        }
        if (d >= kSlots) { stop(); }          // a jump past the window: start over on this packet
    }
    if (!playing_) {
        if (!haveFirst_ || seqDelta(firstSeq_, p.seq) < 0) {
            if (haveFirst_ && seqDelta(p.seq, firstSeq_) >= kSlots) return; // far older than what we hold
            firstSeq_ = p.seq;
            haveFirst_ = true;
        } else if (seqDelta(firstSeq_, p.seq) >= kSlots) {
            for (auto& sl : slots_) sl.valid = false;
            firstSeq_ = p.seq;
        }
    }
    Slot& sl = slot(p.seq);
    if (sl.valid && sl.seq == p.seq) { ++stats_.duplicates; return; }
    sl.valid = true;
    sl.seq = p.seq;
    sl.flags = p.flags;
    sl.payload.assign(p.payload.begin(), p.payload.end());
}

FrameKind JitterBuffer::pull(std::span<float> out) {
    std::fill(out.begin(), out.end(), 0.f);
    if (out.size() != size_t(kVoiceFrameSamples)) return FrameKind::Silence;
    if (!playing_) {
        if (!haveFirst_ || buffered() < stats_.targetFrames) { stats_.bufferedFrames = buffered(); return FrameKind::Silence; }
        playing_ = true;
        nextSeq_ = firstSeq_;
        missingRun_ = 0;
        ++stats_.talkSpurts;
    }
    // Too much queued (the network sped up after a stall): drop the oldest frame to bring the delay back.
    if (span() > stats_.targetFrames + 3) {
        Slot& old = slot(nextSeq_);
        if (old.valid && old.seq == nextSeq_) old.valid = false;
        ++nextSeq_;
        ++stats_.dropped;
    }
    if (lateBoost_ > 0 && ++sinceLate_ >= kLateDecayFrames) { --lateBoost_; sinceLate_ = 0; updateTarget(); }
    FrameKind kind;
    Slot& cur = slot(nextSeq_);
    bool endOfTalk = false;
    const bool due = cur.valid && cur.seq == nextSeq_;
    if (!due) {
        const int queued = span();
        if (queued < stats_.targetFrames) {
            // Grow the delay: wait one frame for the missing packet instead of skipping it.
            decoder_.conceal(out);
            ++stats_.concealed;
            ++stats_.held;
            if (queued == 0 && ++missingRun_ >= kMaxConcealFrames) stop(); // nothing coming: the talker went quiet
            stats_.bufferedFrames = buffered();
            return FrameKind::Concealed;
        }
    }
    if (due) {
        cur.valid = false;
        missingRun_ = 0;
        endOfTalk = (cur.flags & VoiceFlagEndOfTalk) != 0;
        if (cur.payload.empty()) { kind = FrameKind::Silence; endOfTalk = true; }
        else if (decoder_.decode(cur.payload, out)) { kind = FrameKind::Decoded; ++stats_.decoded; }
        else { decoder_.conceal(out); kind = FrameKind::Concealed; ++stats_.concealed; }
    } else {
        const uint16_t after = uint16_t(nextSeq_ + 1);
        Slot& nx = slot(after);
        if (nx.valid && nx.seq == after && !nx.payload.empty()) {
            decoder_.decodeFec(nx.payload, out);
            kind = FrameKind::Fec;
            ++stats_.fec;
            missingRun_ = 0; // the talker is still sending: a recovered frame is not a gap
        } else {
            decoder_.conceal(out);
            kind = FrameKind::Concealed;
            ++stats_.concealed;
            ++missingRun_;
        }
    }
    ++nextSeq_;
    if (endOfTalk || missingRun_ >= kMaxConcealFrames) stop();
    stats_.bufferedFrames = buffered();
    return kind;
}

} // namespace aiverse::voice
