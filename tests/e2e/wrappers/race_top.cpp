#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

#ifdef AHS_CUT
// Own logic only; the connections of each child are extra ports.
AHS_CXXRTL_MODULE(cxxrtl_design::p_race__top, "race_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("d", p_d),
    AHS_PORT_OUT("q_a", p_q__a),
    AHS_PORT_OUT("q_b", p_q__b),
    AHS_PORT_OUT("u_buf.clk_in", p_u__buf_2e_clk__in),
    AHS_PORT_IN("u_buf.clk_out", p_u__buf_2e_clk__out))
#else
AHS_CXXRTL_MODULE(cxxrtl_design::p_race__top, "race_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("d", p_d),
    AHS_PORT_OUT("q_a", p_q__a),
    AHS_PORT_OUT("q_b", p_q__b))
#endif
