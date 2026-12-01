#include "matrix/jobs/job_system.hpp"

#include <algorithm>
#include <chrono>

namespace Matrix::Jobs {

namespace {
thread_local std::uint32_t tlWorkerIndex = UINT32_MAX;
} // namespace

JobSystem::~JobSystem() {
    shutdown();
}

void JobSystem::initialize(std::uint32_t requestedWorkers) {
    if (running_.load(std::memory_order_acquire)) {
        return;
    }

    std::uint32_t count = requestedWorkers;
    if (count == 0) {
        const unsigned int hw = std::thread::hardware_concurrency();
        count = (hw > 1u) ? (hw - 1u) : 1u;
    }
    count = std::clamp(count, 1u, 32u);

    queues_.clear();
    workers_.clear();
    queues_.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        queues_.push_back(std::make_unique<WorkerQueue>());
    }

    tasksCompleted_.store(0, std::memory_order_relaxed);
    tasksStolen_.store(0, std::memory_order_relaxed);
    pendingTasks_.store(0, std::memory_order_relaxed);
    running_.store(true, std::memory_order_release);

    workers_.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        workers_.emplace_back([this, i]() { workerLoop(i); });
    }
}

void JobSystem::shutdown() noexcept {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    wakeCv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) {
            t.join();
        }
    }
    workers_.clear();
    queues_.clear();
    {
        std::lock_guard<std::mutex> lock(mainMutex_);
        mainTasks_.clear();
    }
}

JobHandle JobSystem::schedule(std::function<void()> task,
                              const std::vector<JobHandle>& dependencies) {
    auto counter = std::make_shared<std::atomic<std::uint32_t>>(1);
    if (!running_.load(std::memory_order_acquire)) {
        for (const auto& dep : dependencies) {
            wait(dep);
        }
        if (task) {
            task();
        }
        counter->store(0, std::memory_order_release);
        tasksCompleted_.fetch_add(1, std::memory_order_relaxed);
        return JobHandle{counter};
    }

    const std::uint32_t idx =
        submitCursor_.fetch_add(1, std::memory_order_relaxed) %
        static_cast<std::uint32_t>(queues_.size());
    pendingTasks_.fetch_add(1, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lock(queues_[idx]->mutex);
        queues_[idx]->tasks.push_back(TaskItem{std::move(task), counter, dependencies});
    }
    wakeCv_.notify_one();
    return JobHandle{counter};
}

void JobSystem::parallelFor(std::size_t itemCount,
                            std::size_t grainSize,
                            const std::function<void(std::size_t begin, std::size_t end)>& fn) {
    if (itemCount == 0) {
        return;
    }
    const std::size_t grain = std::max<std::size_t>(1, grainSize);
    if (!running_.load(std::memory_order_acquire) || itemCount <= grain) {
        fn(0, itemCount);
        return;
    }

    const std::size_t chunks = (itemCount + grain - 1u) / grain;
    auto sharedCounter = std::make_shared<std::atomic<std::uint32_t>>(
        static_cast<std::uint32_t>(chunks));

    for (std::size_t c = 0; c < chunks; ++c) {
        const std::size_t begin = c * grain;
        const std::size_t end = std::min(itemCount, begin + grain);
        const std::uint32_t qIdx =
            submitCursor_.fetch_add(1, std::memory_order_relaxed) %
            static_cast<std::uint32_t>(queues_.size());
        pendingTasks_.fetch_add(1, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(queues_[qIdx]->mutex);
            queues_[qIdx]->tasks.push_back(TaskItem{
                [&fn, begin, end]() { fn(begin, end); },
                sharedCounter,
                {},
            });
        }
    }
    wakeCv_.notify_all();
    wait(JobHandle{sharedCounter});
}

void JobSystem::wait(const JobHandle& handle) {
    if (!handle.counter) {
        return;
    }
    const std::uint32_t helperIdx =
        (tlWorkerIndex != UINT32_MAX)
            ? tlWorkerIndex
            : (submitCursor_.fetch_add(1, std::memory_order_relaxed) %
               std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(queues_.size())));
    while (handle.counter->load(std::memory_order_acquire) > 0) {
        TaskItem item;
        if (running_.load(std::memory_order_acquire) && tryPopTask(helperIdx, item)) {
            executeTask(item);
        } else {
            std::this_thread::yield();
        }
    }
}

void JobSystem::waitAll() {
    const std::uint32_t helperIdx =
        (tlWorkerIndex != UINT32_MAX)
            ? tlWorkerIndex
            : (submitCursor_.fetch_add(1, std::memory_order_relaxed) %
               std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(queues_.size())));
    while (pendingTasks_.load(std::memory_order_acquire) > 0) {
        TaskItem item;
        if (running_.load(std::memory_order_acquire) && tryPopTask(helperIdx, item)) {
            executeTask(item);
        } else {
            std::this_thread::yield();
        }
    }
}

void JobSystem::dispatchMainThread(std::function<void()> task) {
    std::lock_guard<std::mutex> lock(mainMutex_);
    mainTasks_.push_back(std::move(task));
}

void JobSystem::drainMainThread() {
    std::deque<std::function<void()>> local;
    {
        std::lock_guard<std::mutex> lock(mainMutex_);
        local.swap(mainTasks_);
    }
    for (auto& fn : local) {
        if (fn) {
            fn();
        }
    }
}

JobStats JobSystem::stats() const noexcept {
    return JobStats{
        static_cast<std::uint32_t>(workers_.size()),
        tasksCompleted_.load(std::memory_order_relaxed),
        tasksStolen_.load(std::memory_order_relaxed),
    };
}

bool JobSystem::tryPopTask(std::uint32_t workerIndex, TaskItem& outTask) {
    if (queues_.empty()) {
        return false;
    }
    const std::size_t n = queues_.size();
    const std::size_t home = workerIndex % n;
    {
        std::lock_guard<std::mutex> lock(queues_[home]->mutex);
        auto& q = queues_[home]->tasks;
        for (auto it = q.begin(); it != q.end(); ++it) {
            bool depsReady = true;
            for (const auto& dep : it->dependencies) {
                if (!dep.isDone()) {
                    depsReady = false;
                    break;
                }
            }
            if (depsReady) {
                outTask = std::move(*it);
                q.erase(it);
                return true;
            }
        }
    }

    // Work stealing from other queues
    for (std::size_t offset = 1; offset < n; ++offset) {
        const std::size_t victim = (home + offset) % n;
        std::lock_guard<std::mutex> lock(queues_[victim]->mutex);
        auto& q = queues_[victim]->tasks;
        for (auto it = q.rbegin(); it != q.rend(); ++it) {
            bool depsReady = true;
            for (const auto& dep : it->dependencies) {
                if (!dep.isDone()) {
                    depsReady = false;
                    break;
                }
            }
            if (depsReady) {
                outTask = std::move(*it);
                q.erase(std::next(it).base());
                if (tlWorkerIndex != UINT32_MAX && victim != home) {
                    tasksStolen_.fetch_add(1, std::memory_order_relaxed);
                }
                return true;
            }
        }
    }
    return false;
}

void JobSystem::executeTask(TaskItem& item) {
    if (item.fn) {
        item.fn();
    }
    if (item.counter) {
        item.counter->fetch_sub(1, std::memory_order_release);
    }
    tasksCompleted_.fetch_add(1, std::memory_order_relaxed);
    pendingTasks_.fetch_sub(1, std::memory_order_release);
    wakeCv_.notify_all();
}

void JobSystem::workerLoop(std::uint32_t workerIndex) {
    tlWorkerIndex = workerIndex;
    while (running_.load(std::memory_order_acquire)) {
        TaskItem item;
        if (tryPopTask(workerIndex, item)) {
            executeTask(item);
        } else {
            std::unique_lock<std::mutex> lock(wakeMutex_);
            wakeCv_.wait_for(lock, std::chrono::milliseconds(2), [&]() {
                return !running_.load(std::memory_order_acquire) ||
                       pendingTasks_.load(std::memory_order_acquire) > 0;
            });
        }
    }
}

} // namespace Matrix::Jobs
