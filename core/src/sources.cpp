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

void schedule_edge(Simulator& simulator, std::shared_ptr<const Clock> clock, std::uint64_t n) {
  const long double when = clock->edge(n);
  if (when >= static_cast<long double>(std::numeric_limits<Time>::max())) return;
  simulator.schedule(static_cast<Time>(std::llroundl(when)), EventKind::Clock,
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
  schedule_edge(simulator,
                std::make_shared<const Clock>(Clock{output, params.phase, period, period - high}),
                0);
}

void start_reset(Simulator& simulator, SourceId output, const ResetParams& params) {
  if (params.duration < 0) throw Error("reset duration must not be negative");
  const bool active = !params.active_low;
  simulator.drive(output, Value(1, active));
  simulator.schedule(simulator.now() + params.duration, EventKind::Data,
                     [&simulator, output, active] { simulator.drive(output, Value(1, !active)); });
}

}  // namespace ahs
