// MotionWeave worker pool: the engine WorkerPool (engine/core/WorkerPool.h) with MotionWeave's cap of 7 workers.
// Workers persist across animation frames; one caller thread participates.
// This scheduler is owned by a presentation host, never the simulation World.
#pragma once
#include "engine/core/WorkerPool.h"
#include <algorithm>
#include <cstddef>

namespace aiverse::lib::animation {
class MotionWeaveWorkerPool final : public ::aiverse::WorkerPool {
public:
    static constexpr size_t kMaxWorkers = 7;
    static size_t recommendedWorkers() noexcept { return ::aiverse::WorkerPool::recommendedWorkers(kMaxWorkers); }
    explicit MotionWeaveWorkerPool(size_t workers = recommendedWorkers())
        : ::aiverse::WorkerPool(std::min(workers, kMaxWorkers)) {}
};
} // namespace aiverse::lib::animation
