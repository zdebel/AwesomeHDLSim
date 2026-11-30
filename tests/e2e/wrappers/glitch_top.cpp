#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

#ifdef AHS_CUT
// Own logic only; the connections of each child are extra ports.
AHS_CXXRTL_MODULE(cxxrtl_design::p_glitch__top, "glitch_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_OUT("pulses", p_pulses),
    AHS_PORT_OUT("u_inv.a", p_u__inv_2e_a),
    AHS_PORT_IN("u_inv.y", p_u__inv_2e_y))
#else
AHS_CXXRTL_MODULE(cxxrtl_design::p_glitch__top, "glitch_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_OUT("pulses", p_pulses))
#endif
