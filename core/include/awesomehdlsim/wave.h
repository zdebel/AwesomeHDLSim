// The changes of selected signals over time, recorded by the simulation thread
// and copied out by the GUI thread for drawing.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "awesomehdlsim/time.h"

namespace ahs {

struct WaveChange {
  Time time = 0;
  std::uint64_t value = 0;  // the lowest 64 bits
};

// What read() returns for one signal.
struct WaveTrace {
  std::string path;
  std::uint32_t width = 0;  // 0 where there is no such signal
  // Wider than 64 bits: only the lowest 64 are recorded.
  bool truncated = false;
  // The value in effect at the start of the window, if the recording reaches back that far.
  bool has_initial = false;
  std::uint64_t initial = 0;
  // Within the window, in time order. If `thinned`, runs of changes closer than a
  // pixel are reduced to their first and last.
  std::vector<WaveChange> changes;
  bool thinned = false;
};

struct WaveWindow {
  std::uint64_t generation = 0;  // see WaveStore::generation()
  Time begin = 0;  // of the reliable recording: older history may have been dropped
  Time end = 0;    // the last time recorded
  std::vector<WaveTrace> traces;
};

// Thread safe: one thread records, another one reads. Neither holds the lock
// for longer than a copy.
class WaveStore {
 public:
  // Most changes kept per signal; beyond it the oldest quarter is dropped.
  static constexpr std::size_t kLimit = 1u << 18;

  // Records these signals from now on. With `keep`, the history of those that
  // were recorded before is kept; otherwise it is all discarded.
  void start(std::vector<std::pair<std::string, std::uint32_t>> signals, bool keep);
  // Records the values of all signals at `time`, in the order given to start().
  // Only changes are kept. Width 0 signals are ignored.
  void sample(Time time, const std::vector<std::uint64_t>& values);

  // The simulation has reached `time` without any further change: the recording
  // extends to there, and no further.
  void extend(Time time);

  // Incremented by start() and by every dropped quarter of the history.
  std::uint64_t generation() const;
  // The recording from `from` to `to` inclusive. `pixels` is the width of the
  // drawing: more changes than four per pixel are thinned out.
  WaveWindow read(Time from, Time to, int pixels) const;
  // Number of signals and the last time recorded, without copying.
  std::size_t size() const;
  Time end() const;

 private:
  struct Channel {
    std::string path;
    std::uint32_t width = 0;
    bool seen = false;
    std::uint64_t last = 0;
    std::vector<WaveChange> changes;
  };

  mutable std::mutex mutex_;
  std::vector<Channel> channels_;
  std::uint64_t generation_ = 0;
  Time begin_ = 0;
  Time end_ = 0;
  bool started_ = false;
};

}  // namespace ahs
