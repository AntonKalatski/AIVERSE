#pragma once

#include "engine/platform/StagedWrite.h"
#include "engine/pulse/Recorder.h"

#if !defined(__EMSCRIPTEN__)
#include <condition_variable>
#include <mutex>
#include <thread>

namespace aiverse::client {

// GPU-TWIN: exempt — bounded diagnostic snapshots and file I/O.
// A signal handler cannot safely serialize a trace. Keep the last complete
// checkpoint in an exclusive directory even if the process never shuts down.
class ClientPulseRecovery {
    std::filesystem::path dir_;
    pulse::Recorder snapshot_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool ready_ = false, queued_ = false, stopping_ = false, failed_ = false;
    std::thread worker_;

    void writeLoop() noexcept {
        std::unique_lock lock(mutex_);
        ready_ = true;
        wake_.notify_one();
        while (true) {
            wake_.wait(lock, [&] { return queued_ || stopping_; });
            if (!queued_) return;
            // Hold the writer lock through publication. The owner uses try_lock
            // and skips this sample if a previous write is still in flight.
            try {
                std::ostringstream bytes;
                if (!snapshot_.writeJsonl(bytes)) throw std::runtime_error("invalid trace");
                platform::stagedWrite(dir_, "recent.jsonl", "writing.tmp", bytes.str(), "PULSE");
            } catch (...) {
                failed_ = true;
                std::fprintf(stderr, "[pulse] recovery checkpoint unavailable\n");
                return;
            }
            queued_ = false;
            if (stopping_) return;
        }
    }

public:
    explicit ClientPulseRecovery(const char* root) : dir_(root) {
        if (!snapshot_.start({.preFrames=119, .postFrames=0, .thresholdMs=0}) ||
            !std::filesystem::create_directory(dir_) || !platform::plainDirectory(dir_))
            throw std::runtime_error("cannot start recovery");
        snapshot_.stop();
        // Complete startup before the owner can offer the first interval.
        // Reacquiring this lock means the writer has entered its wait and
        // released the mutex. Frame offers still never wait for file I/O.
        std::unique_lock lock(mutex_);
        worker_ = std::thread([this] { writeLoop(); });
        wake_.wait(lock, [this] { return ready_; });
    }

    void offer(const pulse::Recorder& source) noexcept {
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock || failed_ || queued_ || !source.snapshotTo(snapshot_)) return;
        queued_ = true;
        wake_.notify_one();
    }

    ~ClientPulseRecovery() {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_one();
        worker_.join();
    }
};
} // namespace aiverse::client
#endif
