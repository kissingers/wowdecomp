#include "Engine/Source/Base/JobSystem.h"
#include "Engine/Source/Base/Prop.h"

#include <atomic>
#include <cstdint>
#include <emmintrin.h>
#include <process.h>
#include <windows.h>

namespace RenderJobSystem {

namespace {

constexpr uint32_t kMaxWorkers = 16;
constexpr uint32_t kDefaultMaxAutoWorkers = 8;
constexpr uint32_t kMainSpinIterations = 256;

SRWLOCK s_lock = SRWLOCK_INIT;
CONDITION_VARIABLE s_wakeWorkers = CONDITION_VARIABLE_INIT;
CONDITION_VARIABLE s_wakeMain = CONDITION_VARIABLE_INIT;

HANDLE s_workerHandles[kMaxWorkers] = {};
uint32_t s_workerCount = 0;
int32_t s_requestedWorkers = -1;
bool s_initialized = false;
bool s_shutdown = false;
HPROPCONTEXT s_propContext = nullptr;

uint64_t s_generation = 0;
ParallelForFn s_jobFn = nullptr;
void* s_jobUserData = nullptr;
uint32_t s_jobCount = 0;
uint32_t s_jobGrainSize = 1;

alignas(64) std::atomic<uint32_t> s_nextIndex{ 0 };
alignas(64) std::atomic<uint32_t> s_remainingWorkers{ 0 };

thread_local bool tl_inWorker = false;

struct WorkerStartParam {
    uint32_t workerIndex;
    HPROPCONTEXT propContext;
};

WorkerStartParam s_workerParams[kMaxWorkers] = {};

uint32_t ComputeWorkerCount(int32_t requested) {
    if (requested == 0) {
        return 0;
    }

    if (requested > 0) {
        uint32_t count = static_cast<uint32_t>(requested);
        return count > kMaxWorkers ? kMaxWorkers : count;
    }

    uint32_t availableCpus = 0;
    DWORD_PTR processMask = 0;
    DWORD_PTR systemMask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) && processMask != 0) {
        DWORD_PTR mask = processMask;
        while (mask != 0) {
            mask &= (mask - 1);
            availableCpus++;
        }
    }

    if (availableCpus == 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        availableCpus = si.dwNumberOfProcessors;
    }

    if (availableCpus <= 1) {
        return 0;
    }

    uint32_t workers = availableCpus - 1;
    if (workers > kDefaultMaxAutoWorkers) {
        workers = kDefaultMaxAutoWorkers;
    }

    return workers;
}

unsigned __stdcall WorkerThreadProc(void* rawParam) {
    const WorkerStartParam* param = static_cast<const WorkerStartParam*>(rawParam);
    const uint32_t workerIndex = param->workerIndex;
    tl_inWorker = true;

    if (param->propContext) {
        PropSelectContext(param->propContext);
    }

    uint64_t localGen = 0;

    for (;;) {
        ParallelForFn fn = nullptr;
        void* userData = nullptr;
        uint32_t count = 0;
        uint32_t grainSize = 1;

        AcquireSRWLockExclusive(&s_lock);
        while (!s_shutdown && s_generation == localGen) {
            SleepConditionVariableSRW(&s_wakeWorkers, &s_lock, INFINITE, 0);
        }

        if (s_shutdown) {
            ReleaseSRWLockExclusive(&s_lock);
            break;
        }

        localGen = s_generation;
        fn = s_jobFn;
        userData = s_jobUserData;
        count = s_jobCount;
        grainSize = s_jobGrainSize;
        ReleaseSRWLockExclusive(&s_lock);

        for (;;) {
            uint32_t begin = s_nextIndex.fetch_add(grainSize, std::memory_order_relaxed);
            if (begin >= count) {
                break;
            }
            uint32_t end = begin + grainSize;
            if (end > count) {
                end = count;
            }
            fn(begin, end, workerIndex, userData);
        }

        if (s_remainingWorkers.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            AcquireSRWLockExclusive(&s_lock);
            ReleaseSRWLockExclusive(&s_lock);
            WakeConditionVariable(&s_wakeMain);
        }
    }

    tl_inWorker = false;
    return 0;
}

void StartPool(uint32_t targetWorkers) {
    s_shutdown = false;
    s_generation = 0;
    s_workerCount = 0;
    s_propContext = PropGetSelectedContext();

    for (uint32_t i = 0; i < targetWorkers; i++) {
        s_workerParams[i].workerIndex = i + 1;
        s_workerParams[i].propContext = s_propContext;

        uintptr_t handle = _beginthreadex(nullptr, 0, &WorkerThreadProc, &s_workerParams[i], 0, nullptr);
        if (handle == 0) {
            break;
        }
        s_workerHandles[s_workerCount++] = reinterpret_cast<HANDLE>(handle);
    }
}

void StopPool() {
    if (s_workerCount == 0) {
        return;
    }

    AcquireSRWLockExclusive(&s_lock);
    s_shutdown = true;
    ReleaseSRWLockExclusive(&s_lock);
    WakeAllConditionVariable(&s_wakeWorkers);

    WaitForMultipleObjects(s_workerCount, s_workerHandles, TRUE, INFINITE);

    for (uint32_t i = 0; i < s_workerCount; i++) {
        CloseHandle(s_workerHandles[i]);
        s_workerHandles[i] = nullptr;
    }

    s_workerCount = 0;
    s_shutdown = false;
    s_generation = 0;
}

} // namespace

void Initialize(int32_t requestedWorkers) {
    if (requestedWorkers != (-2147483647 - 1)) {
        s_requestedWorkers = requestedWorkers;
    }

    if (s_initialized) {
        return;
    }

    s_initialized = true;
    uint32_t targetWorkers = ComputeWorkerCount(s_requestedWorkers);
    if (targetWorkers > 0) {
        StartPool(targetWorkers);
    }
}

void Shutdown() {
    if (!s_initialized) {
        return;
    }

    StopPool();
    s_initialized = false;
}

void SetWorkerCount(int32_t requestedWorkers) {
    s_requestedWorkers = requestedWorkers;

    if (!s_initialized) {
        return;
    }

    uint32_t targetWorkers = ComputeWorkerCount(requestedWorkers);
    if (targetWorkers == s_workerCount) {
        return;
    }

    StopPool();
    if (targetWorkers > 0) {
        StartPool(targetWorkers);
    }
}

uint32_t GetWorkerCount() {
    return s_workerCount;
}

uint32_t GetTotalThreadCount() {
    return s_workerCount + 1;
}

void ParallelFor(uint32_t count, uint32_t grainSize, ParallelForFn fn, void* userData) {
    if (count == 0 || !fn) {
        return;
    }

    if (grainSize == 0) {
        grainSize = 1;
    }

    // Re-entrant calls from inside a worker, disabled pool, or single-chunk ranges execute inline.
    if (tl_inWorker || s_workerCount == 0 || count <= grainSize) {
        fn(0, count, 0, userData);
        return;
    }

    AcquireSRWLockExclusive(&s_lock);
    s_jobFn = fn;
    s_jobUserData = userData;
    s_jobCount = count;
    s_jobGrainSize = grainSize;
    s_nextIndex.store(0, std::memory_order_relaxed);
    s_remainingWorkers.store(s_workerCount, std::memory_order_release);
    s_generation++;
    ReleaseSRWLockExclusive(&s_lock);

    WakeAllConditionVariable(&s_wakeWorkers);

    // Main thread participates as workerIndex == 0.
    for (;;) {
        uint32_t begin = s_nextIndex.fetch_add(grainSize, std::memory_order_relaxed);
        if (begin >= count) {
            break;
        }
        uint32_t end = begin + grainSize;
        if (end > count) {
            end = count;
        }
        fn(begin, end, 0, userData);
    }

    // Short spin wait before falling back to condition variable wait.
    for (uint32_t spin = 0; spin < kMainSpinIterations; spin++) {
        if (s_remainingWorkers.load(std::memory_order_acquire) == 0) {
            return;
        }
        _mm_pause();
    }

    if (s_remainingWorkers.load(std::memory_order_acquire) > 0) {
        AcquireSRWLockExclusive(&s_lock);
        while (s_remainingWorkers.load(std::memory_order_acquire) > 0) {
            SleepConditionVariableSRW(&s_wakeMain, &s_lock, INFINITE, 0);
        }
        ReleaseSRWLockExclusive(&s_lock);
    }
}

} // namespace RenderJobSystem
