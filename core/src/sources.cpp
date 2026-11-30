#include "awesomehdlsim/sources.h"

#include <cmath>
#include <limits>
#include <memory>

#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

struct Clock {
  SourceId output;
  Time phase;
  long double period;     // fs, not necessarily whole
  long double low_share;  // fs of each period spent low

  // Edge 2k is the rising edge of period k, edge 2k + 1 its falling edge.
  long double edge(std::uint64_t n) const {
    return static_cast<long double>(phase) + static_cast<long double>(n / 2) * period +
           (n % 2 ? period : low_share);
  }
};

Clock make_clock(SourceId output, const ClockParams& params) {
  const long double period = static_cast<long double>(kSecond) / params.freq_hz;
  const long double high = period * params.duty;
  return {output, params.phase, period, period - high};
}

constexpr Time kForever = std::numeric_limits<Time>::max();

Time edge_time(const Clock& clock, std::uint64_t n) {
  const long double when = clock.edge(n);
  if (when >= static_cast<long double>(kForever)) return kForever;
  return static_cast<Time>(std::llroundl(when));
}

void schedule_edge(Simulator& simulator, std::shared_ptr<const Clock> clock, std::uint64_t n) {
  const Time when = edge_time(*clock, n);
  if (when == kForever) return;
  simulator.schedule(when, EventKind::Clock,
                     [&simulator, clock, n] {
                       simulator.drive(clock->output, Value(1, n % 2 == 0));
                       schedule_edge(simulator, clock, n + 1);
                     });
}

}  // namespace

void start_clock(Simulator& simulator, SourceId output, const ClockParams& params) {
  if (!(params.freq_hz > 0) || !std::isfinite(params.freq_hz))
    throw Error("clock frequency must be positive");
  if (!(params.duty > 0 && params.duty < 1))
    throw Error("clock duty cycle must be between 0 and 1");
  if (params.phase < 0) throw Error("clock phase must not be negative");
  const long double period = static_cast<long double>(kSecond) / params.freq_hz;
  const long double high = period * params.duty;
  // Both halves must span at least one time unit.
  if (high < 1 || period - high < 1) throw Error("clock is faster than the time resolution");
  simulator.drive(output, Value(1, 0));
  schedule_edge(simulator, std::make_shared<const Clock>(make_clock(output, params)), 0);
}

Time clock_edge_time(const ClockParams& params, std::uint64_t index) {
  return edge_time(make_clock(0, params), index);
}

std::uint64_t clock_edges(const ClockParams& params, Time time) {
  const Clock clock = make_clock(0, params);
  const long double periods = std::floor((static_cast<long double>(time) - clock.edge(0)) /
                                         clock.period);
  std::uint64_t n = periods > 0 ? 2 * static_cast<std::uint64_t>(periods) : 0;
  // The estimate and the rounding of edge times can both be slightly off.
  while (n > 0 && edge_time(clock, n - 1) > time) --n;
  while (edge_time(clock, n) <= time && edge_time(clock, n) != kForever) ++n;
  return n;
}

void start_reset(Simulator& simulator, SourceId output, const ResetParams& params) {
  if (params.duration < 0) throw Error("reset duration must not be negative");
  const bool active = !params.active_low;
  simulator.drive(output, Value(1, active));
  simulator.schedule(simulator.now() + params.duration, EventKind::Data,
                     [&simulator, output, active] { simulator.drive(output, Value(1, !active)); });
}

}  // namespace ahs
