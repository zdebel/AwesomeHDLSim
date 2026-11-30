// The edge times of a periodic clock, used by the clock component and by whoever
// counts or steps its cycles.
//
// The output starts low. Period k (from 0) is low first and ends high: it rises
// at phase + (k + 1 - duty) * T and falls at phase + (k + 1) * T. Edges are
// numbered from 0 and alternate, so even ones rise. Times are computed from the
// number, so rounding does not accumulate.
#pragma once
#include <cmath>
#include <limits>
#include <stdexcept>

#include "awesomehdlsim/sim_types.h"

namespace ahs {

struct ClockParams {
  double freq_hz = 0;
  double duty = 0.5;  // fraction of the period spent high
  Time phase = 0;     // delay of the whole waveform
};

// Throws std::invalid_argument for a clock that cannot be simulated.
inline void check_clock(const ClockParams& p) {
  if (!(p.freq_hz > 0) || !std::isfinite(p.freq_hz))
    throw std::invalid_argument("clock frequency must be positive");
  if (!(p.duty > 0 && p.duty < 1))
    throw std::invalid_argument("clock duty cycle must be between 0 and 1");
  if (p.phase < 0) throw std::invalid_argument("clock phase must not be negative");
  const long double period = static_cast<long double>(kSecond) / p.freq_hz;
  const long double high = period * p.duty;
  // Both halves must span at least one time unit.
  if (high < 1 || period - high < 1)
    throw std::invalid_argument("clock is faster than the time resolution");
}

// When edge `index` happens; saturates at the largest time. The parameters of
// both functions must pass check_clock().
inline Time clock_edge_time(const ClockParams& p, std::uint64_t index) {
  constexpr Time kForever = std::numeric_limits<Time>::max();
  const long double period = static_cast<long double>(kSecond) / p.freq_hz;
  const long double low = period - period * p.duty;
  const long double when = static_cast<long double>(p.phase) +
                           static_cast<long double>(index / 2) * period +
                           (index % 2 ? period : low);
  if (when >= static_cast<long double>(kForever)) return kForever;
  return static_cast<Time>(std::llroundl(when));
}

// Number of edges, of both directions, at or before `time`.
inline std::uint64_t clock_edges(const ClockParams& p, Time time) {
  const long double period = static_cast<long double>(kSecond) / p.freq_hz;
  const long double first = static_cast<long double>(p.phase) + period - period * p.duty;
  const long double periods = std::floor((static_cast<long double>(time) - first) / period);
  std::uint64_t n = periods > 0 ? 2 * static_cast<std::uint64_t>(periods) : 0;
  // The estimate and the rounding of edge times can both be slightly off.
  while (n > 0 && clock_edge_time(p, n - 1) > time) --n;
  while (clock_edge_time(p, n) <= time &&
         clock_edge_time(p, n) != std::numeric_limits<Time>::max())
    ++n;
  return n;
}

}  // namespace ahs
