// Lock-free queue for exactly one producer thread and one consumer thread. T must
// be default constructible.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <utility>

namespace ahs {

template <class T, std::size_t Capacity>
class SpscQueue {
 public:
  // Producer. Returns false, leaving `item` alone, if the queue is full.
  bool push(T&& item) {
    const std::size_t tail = tail_.load(std::memory_order_relaxed);
    if (tail - head_.load(std::memory_order_acquire) == Capacity) return false;
    slots_[tail % Capacity] = std::move(item);
    tail_.store(tail + 1, std::memory_order_release);
    return true;
  }

  // Consumer. Returns false, leaving `item` alone, if the queue is empty.
  bool pop(T& item) {
    const std::size_t head = head_.load(std::memory_order_relaxed);
    if (head == tail_.load(std::memory_order_acquire)) return false;
    item = std::move(slots_[head % Capacity]);
    slots_[head % Capacity] = T();  // release what the item held
    head_.store(head + 1, std::memory_order_release);
    return true;
  }

 private:
  std::array<T, Capacity> slots_{};
  std::atomic<std::size_t> head_{0};
  std::atomic<std::size_t> tail_{0};
};

}  // namespace ahs
