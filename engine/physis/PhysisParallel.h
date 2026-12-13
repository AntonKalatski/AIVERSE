// PHYSIS parallel grid update (2026-11-22).
//
// The per-tick grid passes (atmosphere, surface, disasters read/compute/commit)
// write each cell exactly once from values that do not depend on other cells'
// writes in the same pass, so they can run on several threads and still give
// BIT-IDENTICAL results to the serial order: no reductions over floats, no
// shared accumulators (flood transfer is gathered per receiving cell, integer
// sums are order independent). Tests: tests/physis_parallel_test.cpp.
//
// Opt-in and ambient: a host installs an executor for the duration of one
// PHYSIS system call with ScopedCellExecutor; every pass then splits its cell
// range. Without an executor (default) everything runs serially as before.
// physis::install creates one ThreadPoolCellExecutor when
// InstallOptions::workerThreads != 1 (map "physis.workerThreads").
//
// Rules for custom forcing / surface providers passed to advanceWith while an
// executor is active: they are called concurrently and must only READ World
// (tryGetConst / eachExistingConst / resourceConst), like the built-in ones.
#pragma once
#include "engine/core/WorkerPool.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace aiverse::physis {

using CellRangeFn = std::function<void(std::size_t begin, std::size_t end)>;

class CellExecutor {
public:
    virtual ~CellExecutor() = default;
    virtual unsigned lanes() const = 0;
    // Calls fn over disjoint ranges covering [0, count); returns when all are
    // done. Rethrows the first exception thrown by fn.
    virtual void run(std::size_t count, std::size_t grain, const CellRangeFn& fn) const = 0;
};

namespace parallel_detail {
inline thread_local const CellExecutor* tlsExecutor = nullptr;
} // namespace parallel_detail

inline const CellExecutor* currentCellExecutor() { return parallel_detail::tlsExecutor; }

class ScopedCellExecutor {
public:
    explicit ScopedCellExecutor(const CellExecutor* executor)
        : previous_(parallel_detail::tlsExecutor) { parallel_detail::tlsExecutor = executor; }
    ~ScopedCellExecutor() { parallel_detail::tlsExecutor = previous_; }
    ScopedCellExecutor(const ScopedCellExecutor&) = delete;
    ScopedCellExecutor& operator=(const ScopedCellExecutor&) = delete;
private:
    const CellExecutor* previous_;
};

// Below this many cells per lane a pass stays serial (thread wake-up costs
// more than the work).
inline constexpr std::size_t kMinParallelCells = 2048;

// True when the next forEachCellRange(count) would actually split.
inline bool cellPassIsParallel(std::size_t count) {
    const auto* e = currentCellExecutor();
    return e && e->lanes() > 1 && count >= 2 * kMinParallelCells;
}

template<class Fn>
inline void forEachCellRange(std::size_t count, Fn&& fn) {
    if (!cellPassIsParallel(count)) { if (count) fn(std::size_t(0), count); return; }
    const auto* e = currentCellExecutor();
    const std::size_t grain = std::max(kMinParallelCells / 2, count / (std::size_t(e->lanes()) * 4));
    e->run(count, grain, [&fn](std::size_t b, std::size_t end) { fn(b, end); });
}

// Persistent worker threads on the engine WorkerPool (engine/core/WorkerPool.h); the calling thread works too. Falls
// back to a single lane when threads cannot be created (e.g. WebAssembly without pthreads), which keeps results
// identical.
class ThreadPoolCellExecutor final : public CellExecutor {
public:
    // workers: total lanes incl. the caller; 0 = hardware concurrency (max 16).
    explicit ThreadPoolCellExecutor(unsigned workers = 0)
        : pool_(std::clamp(workers ? workers : std::thread::hardware_concurrency(), 1u, 16u) - 1) {}
    ThreadPoolCellExecutor(const ThreadPoolCellExecutor&) = delete;
    ThreadPoolCellExecutor& operator=(const ThreadPoolCellExecutor&) = delete;

    unsigned lanes() const override { return unsigned(pool_.lanes()); }

    void run(std::size_t count, std::size_t grain, const CellRangeFn& fn) const override {
        pool_.parallelForRanges(count, grain, fn);
    }

private:
    mutable WorkerPool pool_;
};

} // namespace aiverse::physis
