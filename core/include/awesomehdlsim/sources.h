// Built-in signal sources: clock and reset. Both drive a 1-bit source net and
// keep working for as long as the simulator runs.
#pragma once
#include "awesomehdlsim/simulator.h"
#include "awesomehdlsim/time.h"

namespace ahs {

struct ClockParams {
  double freq_hz = 0;
  double duty = 0.5;  // fraction of the period spent high
  Time phase = 0;     // delay of the whole waveform
};

// The output starts low. Period k (from 0) is low first and ends high:
// it rises at phase + (k + 1 - duty) * T and falls at phase + (k + 1) * T.
// Edge times are computed from k, so rounding does not accumulate.
void start_clock(Simulator& simulator, SourceId output, const ClockParams& params);

// Edges are numbered from 0 and alternate: even ones rise, odd ones fall.
// The parameters of both functions must be ones start_clock() accepts.

// When edge `index` happens; saturates at the largest time.
Time clock_edge_time(const ClockParams& params, std::uint64_t index);
// Number of edges, of both directions, at or before `time`.
std::uint64_t clock_edges(const ClockParams& params, Time time);

struct ResetParams {
  Time duration = 0;
  bool active_low = false;
};

// Active from time 0, released at `duration`. A release that falls on a clock
// edge is seen by that edge.
void start_reset(Simulator& simulator, SourceId output, const ResetParams& params);

}  // namespace ahs
