#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace Matrix {

/// Thread-safe queued event dispatcher that snapshots listeners before invoking callbacks
/// so subscribe/unsubscribe during dispatch cannot invalidate iteration.
template <typename EventT>
class EventChannel {
public:
    using Listener = std::function<void(const EventT&)>;

    std::uint64_t subscribe(Listener listener) {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::uint64_t id = nextId_++;
        listeners_.push_back(Subscription{id, std::move(listener)});
        return id;
    }

    void unsubscribe(std::uint64_t id) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (std::size_t i = 0; i < listeners_.size(); ++i) {
            if (listeners_[i].id == id) {
                listeners_.erase(listeners_.begin() + static_cast<std::ptrdiff_t>(i));
                return;
            }
        }
    }

    void enqueue(const EventT& ev) {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back(ev);
    }

    void dispatchAll() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            dispatching_.clear();
            dispatching_.swap(queue_);
            listenersSnapshot_ = listeners_;
        }
        for (const auto& ev : dispatching_) {
            for (const auto& sub : listenersSnapshot_) {
                if (sub.callback) {
                    sub.callback(ev);
                }
            }
        }
        listenersSnapshot_.clear();
    }

    void clear() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.clear();
    }

    [[nodiscard]] std::size_t pendingCount() const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }

private:
    struct Subscription {
        std::uint64_t id;
        Listener callback;
    };

    mutable std::mutex mutex_;
    std::uint64_t nextId_ = 1;
    std::vector<Subscription> listeners_;
    std::vector<Subscription> listenersSnapshot_;
    std::vector<EventT> queue_;
    std::vector<EventT> dispatching_;
};

} // namespace Matrix
