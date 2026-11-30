// Clock and reset sources driven by the engine itself, for programs that set up
// a simulator without a board (boards use the clock and reset components).
#pragma once
#include "awesomehdlsim/clock.h"
#include "awesomehdlsim/simulator.h"

namespace ahs {

// Drives a 1-bit source with a clock. Throws Error.
void start_clock(Simulator& simulator, SourceId output, const ClockParams& params);

struct ResetParams {
  Time duration = 0;
  bool active_low = false;
};

// Active from time 0, released at `duration`. A release that falls on a clock
// edge is seen by that edge.
void start_reset(Simulator& simulator, SourceId output, const ResetParams& params);

}  // namespace ahs
