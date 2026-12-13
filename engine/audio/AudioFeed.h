// Live PCM between threads: a single-producer / single-consumer ring of mono float samples.
//
// Two uses, one type:
//   * playback feed (AudioEngine::playFeed): the main thread writes, the audio thread reads — remote voice chat
//     speakers, any procedurally generated stream;
//   * capture (AudioCapture): the device thread writes microphone samples, the main thread reads.
// Lock-free, no allocation after construction. Overflow drops the newest samples (write returns fewer); underrun
// reads silence. Presentation only.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aiverse::audio {

class PcmFeed {
public:
    // capacity is rounded up to a power of two.
    explicit PcmFeed(int sampleRate = 48000, size_t capacity = 16384) : rate_(sampleRate) {
        size_t c = 1;
        while (c < capacity) c <<= 1;
        buf_.assign(c, 0.f);
        mask_ = c - 1;
    }
    int sampleRate() const { return rate_; }
    size_t capacity() const { return buf_.size(); }
    // Samples waiting to be read (approximate from the other thread).
    size_t available() const { return w_.load(std::memory_order_acquire) - r_.load(std::memory_order_acquire); }

    size_t write(const float* x, size_t n) {
        const size_t w = w_.load(std::memory_order_relaxed), r = r_.load(std::memory_order_acquire);
        n = std::min(n, buf_.size() - (w - r));
        for (size_t i = 0; i < n; ++i) buf_[(w + i) & mask_] = x[i];
        w_.store(w + n, std::memory_order_release);
        return n;
    }
    size_t read(float* x, size_t n) {
        const size_t r = r_.load(std::memory_order_relaxed), w = w_.load(std::memory_order_acquire);
        const size_t got = std::min(n, w - r);
        for (size_t i = 0; i < got; ++i) x[i] = buf_[(r + i) & mask_];
        r_.store(r + got, std::memory_order_release);
        underruns_.fetch_add(n - got, std::memory_order_relaxed);
        std::fill(x + got, x + n, 0.f);
        return got;
    }
    // Reader only: discard everything queued (a talk spurt ended; start fresh).
    void drain() { r_.store(w_.load(std::memory_order_acquire), std::memory_order_release); }
    uint64_t underruns() const { return underruns_.load(std::memory_order_relaxed); }

private:
    int rate_;
    std::vector<float> buf_;
    size_t mask_ = 0;
    alignas(64) std::atomic<size_t> w_{0};
    alignas(64) std::atomic<size_t> r_{0};
    std::atomic<uint64_t> underruns_{0};
};

} // namespace aiverse::audio
