#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Matrix::Memory {

enum class Tag : std::uint8_t {
    Core = 0,
    ECS = 1,
    Renderer = 2,
    Physics = 3,
    Audio = 4,
    Scene = 5,
    Scripting = 6,
    Network = 7,
    Temp = 8,
    Count
};

[[nodiscard]] const char* tagName(Tag tag) noexcept;

struct TagStats {
    std::uint64_t liveBytes = 0;
    std::uint64_t peakBytes = 0;
    std::uint64_t allocationCount = 0;
    std::uint64_t budgetBytes = 0;
};

/// Thread-safe tagged memory tracker and budget monitor.
class Tracker {
public:
    static void recordAlloc(Tag tag, std::size_t bytes) noexcept;
    static void recordFree(Tag tag, std::size_t bytes) noexcept;
    static void setBudget(Tag tag, std::uint64_t budgetBytes) noexcept;
    [[nodiscard]] static TagStats stats(Tag tag) noexcept;
    [[nodiscard]] static std::uint64_t totalLiveBytes() noexcept;
    [[nodiscard]] static bool isOverBudget(Tag tag) noexcept;
};

/// Fast alignment-aware bump allocator for per-frame or scoped allocations.
class LinearArena {
public:
    explicit LinearArena(std::size_t capacityBytes, Tag tag = Tag::Temp);
    ~LinearArena();

    LinearArena(const LinearArena&) = delete;
    LinearArena& operator=(const LinearArena&) = delete;

    [[nodiscard]] void* allocate(std::size_t sizeBytes, std::size_t alignment = alignof(std::max_align_t)) noexcept;

    template <typename T, typename... Args>
    [[nodiscard]] T* emplace(Args&&... args) {
        void* mem = allocate(sizeof(T), alignof(T));
        return mem ? new (mem) T(std::forward<Args>(args)...) : nullptr;
    }

    void reset() noexcept { offset_ = 0; }
    [[nodiscard]] std::size_t usedBytes() const noexcept { return offset_; }
    [[nodiscard]] std::size_t capacityBytes() const noexcept { return capacity_; }

private:
    std::uint8_t* buffer_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t offset_ = 0;
    Tag tag_ = Tag::Temp;
};

/// Fixed-slot O(1) pool allocator with intrusive free-list.
class PoolAllocator {
public:
    PoolAllocator(std::size_t slotSize, std::size_t slotCount, Tag tag = Tag::Core);
    ~PoolAllocator();

    PoolAllocator(const PoolAllocator&) = delete;
    PoolAllocator& operator=(const PoolAllocator&) = delete;

    [[nodiscard]] void* allocate() noexcept;
    void deallocate(void* ptr) noexcept;

    [[nodiscard]] std::size_t usedSlots() const noexcept { return used_; }
    [[nodiscard]] std::size_t capacitySlots() const noexcept { return slotCount_; }

private:
    std::uint8_t* buffer_ = nullptr;
    void* freeHead_ = nullptr;
    std::size_t slotSize_ = 0;
    std::size_t slotCount_ = 0;
    std::size_t used_ = 0;
    Tag tag_ = Tag::Core;
};

} // namespace Matrix::Memory
