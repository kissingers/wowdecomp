#ifndef ENGINE_SOURCE_BASE_JOBSYSTEM_H
#define ENGINE_SOURCE_BASE_JOBSYSTEM_H

#include <cstdint>

namespace RenderJobSystem {

using ParallelForFn = void (*)(uint32_t begin, uint32_t end, uint32_t workerIndex, void* userData);

// Initialize the persistent worker pool.
// requestedWorkers < 0  : auto = clamp(availableCPUs - 1, 1, 8)
// requestedWorkers == 0 : disabled (ParallelFor executes inline on caller thread)
// requestedWorkers > 0  : explicit worker count, clamped to [1, 16]
// Pass INT32_MIN to use the previously configured worker count (e.g. from CVar).
void Initialize(int32_t requestedWorkers = -2147483647 - 1);
void Shutdown();

// Configure worker count (safe before Initialize, or at runtime on main thread outside ParallelFor).
void SetWorkerCount(int32_t requestedWorkers);

// Number of background worker threads currently running (0 if disabled/uninitialized).
uint32_t GetWorkerCount();

// Total participating threads in ParallelFor (background workers + 1 main thread).
uint32_t GetTotalThreadCount();

// Execute fn(begin, end, workerIndex, userData) over [0, count) in dynamic chunks of grainSize.
// Main thread participates as workerIndex == 0; workers use workerIndex in [1..GetWorkerCount()].
// Blocks until all work completes. Zero heap allocations per dispatch.
void ParallelFor(uint32_t count, uint32_t grainSize, ParallelForFn fn, void* userData);

template <typename Fn>
inline void ParallelFor(uint32_t count, uint32_t grainSize, Fn&& fn) {
    if (count == 0) {
        return;
    }

    if (grainSize == 0) {
        grainSize = 1;
    }

    if (count <= grainSize || GetWorkerCount() == 0) {
        fn(0, count, 0);
        return;
    }

    struct Wrapper {
        Fn* fn;
        static void Invoke(uint32_t begin, uint32_t end, uint32_t workerIndex, void* ctx) {
            (*static_cast<Wrapper*>(ctx)->fn)(begin, end, workerIndex);
        }
    };

    Wrapper wrapper{ &fn };
    ParallelFor(count, grainSize, &Wrapper::Invoke, &wrapper);
}

} // namespace RenderJobSystem

#endif
