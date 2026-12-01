#include "matrix/memory/memory.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <new>

namespace Matrix::Memory {

namespace {

struct AtomicTagCounters {
    std::atomic<std::uint64_t> liveBytes{0};
    std::atomic<std::uint64_t> peakBytes{0};
    std::atomic<std::uint64_t> allocationCount{0};
    std::atomic<std::uint64_t> budgetBytes{0};
};

std::array<AtomicTagCounters, static_cast<std::size_t>(Tag::Count)>& tagTable() noexcept {
    static std::array<AtomicTagCounters, static_cast<std::size_t>(Tag::Count)> table;
    return table;
}

} // namespace

const char* tagName(Tag tag) noexcept {
    switch (tag) {
    case Tag::Core: return "Core";
    case Tag::ECS: return "ECS";
    case Tag::Renderer: return "Renderer";
    case Tag::Physics: return "Physics";
    case Tag::Audio: return "Audio";
    case Tag::Scene: return "Scene";
    case Tag::Scripting: return "Scripting";
    case Tag::Network: return "Network";
    case Tag::Temp: return "Temp";
    case Tag::Count: return "Invalid";
    }
    return "Unknown";
}

void Tracker::recordAlloc(Tag tag, std::size_t bytes) noexcept {
    const auto idx = static_cast<std::size_t>(tag);
    if (idx >= static_cast<std::size_t>(Tag::Count)) {
        return;
    }
    auto& c = tagTable()[idx];
    const std::uint64_t live = c.liveBytes.fetch_add(bytes, std::memory_order_relaxed) + bytes;
    c.allocationCount.fetch_add(1, std::memory_order_relaxed);
    std::uint64_t peak = c.peakBytes.load(std::memory_order_relaxed);
    while (live > peak && !c.peakBytes.compare_exchange_weak(peak, live, std::memory_order_relaxed)) {
    }
}

void Tracker::recordFree(Tag tag, std::size_t bytes) noexcept {
    const auto idx = static_cast<std::size_t>(tag);
    if (idx >= static_cast<std::size_t>(Tag::Count)) {
        return;
    }
    auto& c = tagTable()[idx];
    std::uint64_t cur = c.liveBytes.load(std::memory_order_relaxed);
    while (cur > 0) {
        const std::uint64_t next = (cur > bytes) ? (cur - bytes) : 0;
        if (c.liveBytes.compare_exchange_weak(cur, next, std::memory_order_relaxed)) {
            break;
        }
    }
}

void Tracker::setBudget(Tag tag, std::uint64_t budgetBytes) noexcept {
    const auto idx = static_cast<std::size_t>(tag);
    if (idx < static_cast<std::size_t>(Tag::Count)) {
        tagTable()[idx].budgetBytes.store(budgetBytes, std::memory_order_relaxed);
    }
}

TagStats Tracker::stats(Tag tag) noexcept {
    const auto idx = static_cast<std::size_t>(tag);
    if (idx >= static_cast<std::size_t>(Tag::Count)) {
        return {};
    }
    const auto& c = tagTable()[idx];
    return TagStats{
        c.liveBytes.load(std::memory_order_relaxed),
        c.peakBytes.load(std::memory_order_relaxed),
        c.allocationCount.load(std::memory_order_relaxed),
        c.budgetBytes.load(std::memory_order_relaxed),
    };
}

std::uint64_t Tracker::totalLiveBytes() noexcept {
    std::uint64_t total = 0;
    for (const auto& c : tagTable()) {
        total += c.liveBytes.load(std::memory_order_relaxed);
    }
    return total;
}

bool Tracker::isOverBudget(Tag tag) noexcept {
    const auto s = stats(tag);
    return s.budgetBytes > 0 && s.liveBytes > s.budgetBytes;
}

LinearArena::LinearArena(std::size_t capacityBytes, Tag tag)
    : capacity_(std::max<std::size_t>(64, capacityBytes)), tag_(tag) {
    buffer_ = static_cast<std::uint8_t*>(::operator new(capacity_, std::align_val_t{64}));
    Tracker::recordAlloc(tag_, capacity_);
}

LinearArena::~LinearArena() {
    if (buffer_ != nullptr) {
        ::operator delete(buffer_, std::align_val_t{64});
        Tracker::recordFree(tag_, capacity_);
        buffer_ = nullptr;
    }
}

void* LinearArena::allocate(std::size_t sizeBytes, std::size_t alignment) noexcept {
    const std::size_t align = std::max<std::size_t>(1, alignment);
    if ((align & (align - 1u)) != 0u || sizeBytes > capacity_) {
        return nullptr;
    }
    const std::uintptr_t bufAddr = reinterpret_cast<std::uintptr_t>(buffer_);
    const std::uintptr_t base = bufAddr + offset_;
    const std::uintptr_t aligned = (base + align - 1u) & ~(align - 1u);
    const std::size_t alignedOffset = static_cast<std::size_t>(aligned - bufAddr);
    if (alignedOffset > capacity_ || sizeBytes > capacity_ - alignedOffset) {
        return nullptr;
    }
    offset_ = alignedOffset + sizeBytes;
    return reinterpret_cast<void*>(aligned);
}

PoolAllocator::PoolAllocator(std::size_t slotSize, std::size_t slotCount, Tag tag)
    : slotSize_(std::max<std::size_t>(sizeof(void*), (slotSize + 7u) & ~std::size_t{7})),
      slotCount_(std::max<std::size_t>(1, slotCount)),
      tag_(tag) {
    const std::size_t totalBytes = slotSize_ * slotCount_;
    buffer_ = static_cast<std::uint8_t*>(::operator new(totalBytes, std::align_val_t{16}));
    Tracker::recordAlloc(tag_, totalBytes);

    freeHead_ = nullptr;
    for (std::size_t i = slotCount_; i > 0; --i) {
        void* slot = buffer_ + (i - 1) * slotSize_;
        *reinterpret_cast<void**>(slot) = freeHead_;
        freeHead_ = slot;
    }
}

PoolAllocator::~PoolAllocator() {
    if (buffer_ != nullptr) {
        ::operator delete(buffer_, std::align_val_t{16});
        Tracker::recordFree(tag_, slotSize_ * slotCount_);
        buffer_ = nullptr;
    }
}

void* PoolAllocator::allocate() noexcept {
    if (freeHead_ == nullptr) {
        return nullptr;
    }
    void* slot = freeHead_;
    freeHead_ = *reinterpret_cast<void**>(slot);
    ++used_;
    return slot;
}

void PoolAllocator::deallocate(void* ptr) noexcept {
    if (ptr == nullptr || buffer_ == nullptr) {
        return;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(buffer_);
    const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    const auto end = base + slotSize_ * slotCount_;
    if (addr < base || addr >= end || ((addr - base) % slotSize_) != 0u) {
        return;
    }
    *reinterpret_cast<void**>(ptr) = freeHead_;
    freeHead_ = ptr;
    if (used_ > 0) {
        --used_;
    }
}

} // namespace Matrix::Memory
