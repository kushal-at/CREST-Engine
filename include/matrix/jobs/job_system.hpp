#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace Matrix::Jobs {

struct JobHandle {
    std::shared_ptr<std::atomic<std::uint32_t>> counter;

    [[nodiscard]] bool isDone() const noexcept {
        return !counter || counter->load(std::memory_order_acquire) == 0;
    }
};

struct JobStats {
    std::uint32_t workerCount = 0;
    std::uint64_t tasksCompleted = 0;
    std::uint64_t tasksStolen = 0;
};

/// Work-stealing multithreaded task scheduler with DAG dependencies, parallelFor,
/// and main-thread dispatch.
class JobSystem {
public:
    JobSystem() = default;
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    void initialize(std::uint32_t requestedWorkers = 0);
    void shutdown() noexcept;

    [[nodiscard]] bool isInitialized() const noexcept { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] std::uint32_t workerCount() const noexcept {
        return static_cast<std::uint32_t>(workers_.size());
    }

    [[nodiscard]] JobHandle schedule(std::function<void()> task,
                                     const std::vector<JobHandle>& dependencies = {});

    void parallelFor(std::size_t itemCount,
                     std::size_t grainSize,
                     const std::function<void(std::size_t begin, std::size_t end)>& fn);

    void wait(const JobHandle& handle);
    void waitAll();

    void dispatchMainThread(std::function<void()> task);
    void drainMainThread();

    [[nodiscard]] JobStats stats() const noexcept;

private:
    struct TaskItem {
        std::function<void()> fn;
        std::shared_ptr<std::atomic<std::uint32_t>> counter;
        std::vector<JobHandle> dependencies;
    };

    struct WorkerQueue {
        std::mutex mutex;
        std::deque<TaskItem> tasks;
    };

    void workerLoop(std::uint32_t workerIndex);
    bool tryPopTask(std::uint32_t workerIndex, TaskItem& outTask);
    void executeTask(TaskItem& item);

    std::vector<std::unique_ptr<WorkerQueue>> queues_;
    std::vector<std::thread> workers_;
    std::atomic<bool> running_{false};
    std::atomic<std::uint32_t> submitCursor_{0};
    std::atomic<std::uint64_t> pendingTasks_{0};
    std::atomic<std::uint64_t> readyEpoch_{0};
    std::atomic<std::uint64_t> tasksCompleted_{0};
    std::atomic<std::uint64_t> tasksStolen_{0};

    std::mutex wakeMutex_;
    std::condition_variable wakeCv_;

    std::mutex mainMutex_;
    std::deque<std::function<void()>> mainTasks_;
};

} // namespace Matrix::Jobs
