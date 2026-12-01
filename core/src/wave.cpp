#include "awesomehdlsim/wave.h"

#include <algorithm>

namespace ahs {

void WaveStore::start(std::vector<std::pair<std::string, std::uint32_t>> signals, bool keep) {
  const std::lock_guard lock(mutex_);
  std::vector<Channel> old;
  if (keep) old.swap(channels_);
  channels_.clear();
  channels_.reserve(signals.size());
  bool retained = false;
  for (auto& [path, width] : signals) {
    const auto it = std::find_if(old.begin(), old.end(), [&, &p = path, w = width](const Channel& c) {
      return c.path == p && c.width == w;
    });
    if (it != old.end()) {
      channels_.push_back(std::move(*it));
      retained = true;
      continue;
    }
    Channel c;
    c.path = std::move(path);
    c.width = width;
    channels_.push_back(std::move(c));
  }
  ++generation_;
  if (!retained) {
    begin_ = end_ = 0;
    started_ = false;
  }
}

void WaveStore::sample(Time time, const std::vector<std::uint64_t>& values) {
  const std::lock_guard lock(mutex_);
  if (!started_) {
    begin_ = time;
    started_ = true;
  }
  end_ = time;
  for (std::size_t i = 0; i < channels_.size() && i < values.size(); ++i) {
    Channel& c = channels_[i];
    if (c.width == 0) continue;
    if (c.seen && values[i] == c.last) continue;
    c.seen = true;
    c.last = values[i];
    c.changes.push_back({time, values[i]});
    if (c.changes.size() > kLimit) {
      c.changes.erase(c.changes.begin(), c.changes.begin() + kLimit / 4);
      // What happened before this point is no longer known for this signal.
      begin_ = std::max(begin_, c.changes.front().time);
      ++generation_;
    }
  }
}

void WaveStore::extend(Time time) {
  const std::lock_guard lock(mutex_);
  if (started_ && time > end_) end_ = time;
}

std::uint64_t WaveStore::generation() const {
  const std::lock_guard lock(mutex_);
  return generation_;
}

std::size_t WaveStore::size() const {
  const std::lock_guard lock(mutex_);
  return channels_.size();
}

Time WaveStore::end() const {
  const std::lock_guard lock(mutex_);
  return end_;
}

WaveWindow WaveStore::read(Time from, Time to, int pixels) const {
  const std::lock_guard lock(mutex_);
  WaveWindow window;
  window.generation = generation_;
  window.begin = begin_;
  window.end = end_;
  const std::size_t limit = 4 * static_cast<std::size_t>(std::max(pixels, 1));
  // At most `pixels` buckets cover the window.
  const Time columns = std::max(pixels, 1);
  const Time bucket = std::max<Time>((to - from) / columns + 1, 1);
  const auto by_time = [](const WaveChange& c, Time t) { return c.time < t; };
  const auto after = [](Time t, const WaveChange& c) { return t < c.time; };
  for (const Channel& c : channels_) {
    WaveTrace trace;
    trace.path = c.path;
    trace.width = c.width;
    trace.truncated = c.width > 64;
    const auto lo = std::lower_bound(c.changes.begin(), c.changes.end(), from, by_time);
    const auto hi = std::upper_bound(lo, c.changes.end(), to, after);
    if (lo != c.changes.begin()) {
      trace.has_initial = true;
      trace.initial = (lo - 1)->value;
    }
    if (static_cast<std::size_t>(hi - lo) <= limit) {
      trace.changes.assign(lo, hi);
    } else {
      trace.thinned = true;
      for (auto it = lo; it != hi; ++it) {
        const Time b = (it->time - from) / bucket;
        const bool first = it == lo || (std::prev(it)->time - from) / bucket != b;
        const bool last = std::next(it) == hi || (std::next(it)->time - from) / bucket != b;
        if (first || last) trace.changes.push_back(*it);
      }
    }
    window.traces.push_back(std::move(trace));
  }
  return window;
}

}  // namespace ahs
