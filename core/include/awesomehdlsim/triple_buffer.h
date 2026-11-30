// Hands the latest value from one writer thread to one reader thread without
// either of them ever waiting. Intermediate values may be skipped.
#pragma once
#include <array>
#include <atomic>

namespace ahs {

template <class T>
class TripleBuffer {
 public:
  // Writer: fill the buffer returned by back(), then publish() it.
  T& back() { return slots_[back_]; }
  void publish() {
    back_ = shared_.exchange(back_ | kFresh, std::memory_order_acq_rel) & kIndex;
  }

  // Reader: the most recently published value. The reference stays valid and
  // unchanged until the next call.
  const T& front() {
    if (shared_.load(std::memory_order_acquire) & kFresh)
      front_ = shared_.exchange(front_, std::memory_order_acq_rel) & kIndex;
    return slots_[front_];
  }

 private:
  static constexpr unsigned kIndex = 3, kFresh = 4;
  std::array<T, 3> slots_{};
  unsigned back_ = 0;   // owned by the writer
  unsigned front_ = 1;  // owned by the reader
  std::atomic<unsigned> shared_{2};
};

}  // namespace ahs
