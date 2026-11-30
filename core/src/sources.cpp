#include "awesomehdlsim/sources.h"

#include <limits>

#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

void schedule_edge(Simulator& simulator, SourceId output, const ClockParams& clock,
                   std::uint64_t n) {
  const Time when = clock_edge_time(clock, n);
  if (when == std::numeric_limits<Time>::max()) return;
  simulator.schedule(when, EventKind::Clock, [&simulator, output, clock, n] {
    simulator.drive(output, Value(1, n % 2 == 0));
    schedule_edge(simulator, output, clock, n + 1);
  });
}

}  // namespace

void start_clock(Simulator& simulator, SourceId output, const ClockParams& params) {
  try {
    check_clock(params);
  } catch (const std::invalid_argument& e) {
    throw Error(e.what());
  }
  simulator.drive(output, Value(1, 0));
  schedule_edge(simulator, output, params, 0);
}

void start_reset(Simulator& simulator, SourceId output, const ResetParams& params) {
  if (params.duration < 0) throw Error("reset duration must not be negative");
  const bool active = !params.active_low;
  simulator.drive(output, Value(1, active));
  simulator.schedule(simulator.now() + params.duration, EventKind::Data,
                     [&simulator, output, active] { simulator.drive(output, Value(1, !active)); });
}

}  // namespace ahs
