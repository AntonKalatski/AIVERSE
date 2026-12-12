// One fork-join worker pool for the engine (moved from MotionWeaveWorkerPool; PHYSIS ThreadPoolCellExecutor and the
// cloth Batch now run on it too).
//
// Persistent worker threads; the calling thread is a lane too. The pool is owned by a host (presentation host, world
// integration, cloth batch), never by the simulation World and never global. Tasks of one dispatch must be
// independent: results do not depend on the number of lanes.
//
//   parallelFor(n, fn(i))                 each index once (MotionWeave); after an error the other indices still run
//   parallelForRanges(n, grain, fn(b, e)) chunks of `grain` indices (PHYSIS); an error stops handing out chunks
//   runOnThreads(lanes, fn(lane))         no pool: spawn lanes - 1 threads for one call, the caller runs lane 0
//
// Concurrent callers are serialized. Waiting for return is a barrier: no worker keeps task references afterwards. The
// first worker exception is rethrown on the caller after all lanes join. A nested call from inside a task of the same
// pool runs inline (re-locking the submission mutex would deadlock). If a worker thread cannot be created (e.g.
// WebAssembly without pthreads) the pool keeps the lanes that started; results stay identical.
// No GPU twin (outside the GPU-twin rule): scheduling (control), not a computational algorithm.
#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace aiverse {

class WorkerPool {
public:
    static constexpr size_t kMaxWorkers = 63;
    // Hardware threads minus the caller, at most `cap`; 0 on WebAssembly.
    static size_t recommendedWorkers(size_t cap = kMaxWorkers) noexcept {
#if defined(__EMSCRIPTEN__)
        (void)cap;
        return 0;
#else
        const unsigned hardware = std::thread::hardware_concurrency();
        return hardware > 1 ? std::min<size_t>(hardware - 1, cap) : 0;
#endif
    }
    explicit WorkerPool(size_t workers = recommendedWorkers()) {
        const size_t count = std::min(workers, kMaxWorkers);
        try {
            for (size_t i = 0; i < count; ++i) workers_.emplace_back([this] { runWorker(); });
        } catch (...) {
            // keep the lanes that started
        }
    }
    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;
    WorkerPool(WorkerPool&&) = delete;
    WorkerPool& operator=(WorkerPool&&) = delete;
    ~WorkerPool() { stopWorkers(); }

    size_t workerCount() const noexcept { return workers_.size(); }
    // Worker threads plus the caller.
    size_t lanes() const noexcept { return workers_.size() + 1; }

    template<class F> void parallelFor(size_t tasks, F&& action) {
        if (tasks == 0) return;
        if (dispatching() == this) {
            for (size_t i = 0; i < tasks; ++i) action(i);
            return;
        }
        std::unique_lock submission(submission_);
        const DispatchScope scope(this);
        if (workers_.empty() || tasks == 1) {
            for (size_t i = 0; i < tasks; ++i) action(i);
            return;
        }
        // A reference to this stack-owned callable is valid for the entire blocking dispatch.
        const std::function<void(size_t, size_t)> fn = [&action](size_t b, size_t) { action(b); };
        dispatch(fn, tasks, 1, false);
    }

    template<class F> void parallelForRanges(size_t count, size_t grain, F&& action) {
        if (count == 0) return;
        grain = std::max<size_t>(1, grain);
        if (dispatching() == this || workers_.empty() || count <= grain) {
            action(size_t(0), count);
            return;
        }
        std::unique_lock submission(submission_);
        const DispatchScope scope(this);
        const std::function<void(size_t, size_t)> fn = [&action](size_t b, size_t e) { action(b, e); };
        dispatch(fn, count, grain, true);
    }

private:
    using Job = std::function<void(size_t, size_t)>;
    static const WorkerPool*& dispatching() noexcept {
        thread_local const WorkerPool* active = nullptr;
        return active;
    }
    struct DispatchScope {
        explicit DispatchScope(const WorkerPool* pool) noexcept : previous(dispatching()) { dispatching() = pool; }
        ~DispatchScope() { dispatching() = previous; }
        DispatchScope(const DispatchScope&) = delete;
        DispatchScope& operator=(const DispatchScope&) = delete;
        const WorkerPool* previous;
    };
    void dispatch(const Job& fn, size_t count, size_t grain, bool stopOnError) {
        {
            std::lock_guard lock(mutex_);
            firstError_ = nullptr;
            next_.store(0, std::memory_order_relaxed);
            count_ = count;
            grain_ = grain;
            stopOnError_ = stopOnError;
            job_ = &fn;
            outstanding_ = workers_.size();
            ++epoch_;
        }
        wake_.notify_all();
        consume(fn, count, grain, stopOnError);
        std::exception_ptr failure;
        {
            std::unique_lock lock(mutex_);
            done_.wait(lock, [&] { return outstanding_ == 0; });
            failure = firstError_;
            job_ = nullptr;
        }
        if (failure) std::rethrow_exception(failure);
    }
    void consume(const Job& job, size_t count, size_t grain, bool stopOnError) noexcept {
        for (;;) {
            const size_t begin = next_.fetch_add(grain, std::memory_order_relaxed);
            if (begin >= count) break;
            const size_t end = std::min(count, begin + grain);
            try {
                job(begin, end);
            } catch (...) {
                std::lock_guard lock(mutex_);
                if (!firstError_) firstError_ = std::current_exception();
                if (stopOnError) next_.store(count, std::memory_order_relaxed);   // stop handing out work
            }
        }
    }
    void runWorker() noexcept {
        uint64_t seen = 0;
        for (;;) {
            const Job* fn = nullptr;
            size_t count = 0, grain = 1;
            bool stopOnError = false;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [&] { return stopping_ || epoch_ != seen; });
                if (stopping_) return;
                seen = epoch_;
                fn = job_;
                count = count_;
                grain = grain_;
                stopOnError = stopOnError_;
            }
            // The caller cannot clear *fn until outstanding_ reaches zero.
            {
                const DispatchScope scope(this);
                consume(*fn, count, grain, stopOnError);
            }
            {
                std::lock_guard lock(mutex_);
                if (--outstanding_ == 0) done_.notify_one();
            }
        }
    }
    void stopWorkers() noexcept {
        std::unique_lock submission(submission_);
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        for (auto& worker : workers_)
            if (worker.joinable()) worker.join();
        workers_.clear();
    }
    std::mutex submission_;
    std::mutex mutex_;
    std::condition_variable wake_, done_;
    std::vector<std::thread> workers_;
    const Job* job_ = nullptr;
    std::atomic<size_t> next_{0};
    size_t count_ = 0, grain_ = 1, outstanding_ = 0;
    uint64_t epoch_ = 0;
    std::exception_ptr firstError_;
    bool stopOnError_ = false, stopping_ = false;
};

// One-off fork-join without a pool: lanes - 1 threads for this call, the caller runs lane 0, then joins. For tools and
// loaders that run rarely (asset import, package writing); per-frame work uses a host-owned WorkerPool instead.
// std::thread + join, not std::jthread: Android NDK libc++ has no jthread.
template<class F> inline void runOnThreads(size_t lanes, F&& worker) {
    if (lanes <= 1) {
        worker(size_t(0));
        return;
    }
    std::vector<std::thread> threads;
    threads.reserve(lanes - 1);
    for (size_t i = 1; i < lanes; ++i) threads.emplace_back([&worker, i] { worker(i); });
    worker(size_t(0));
    for (auto& t : threads) t.join();
}

} // namespace aiverse
