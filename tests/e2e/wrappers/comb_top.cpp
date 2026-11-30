#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

#ifdef AHS_CUT
// Own logic only; the connections of each child are extra ports.
AHS_CXXRTL_MODULE(cxxrtl_design::p_comb__top, "comb_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("a", p_a),
    AHS_PORT_IN("b", p_b),
    AHS_PORT_OUT("out", p_out),
    AHS_PORT_OUT("out_q", p_out__q),
    AHS_PORT_OUT("u_first.a", p_u__first_2e_a),
    AHS_PORT_OUT("u_first.b", p_u__first_2e_b),
    AHS_PORT_IN("u_first.sum", p_u__first_2e_sum),
    AHS_PORT_OUT("u_second.a", p_u__second_2e_a),
    AHS_PORT_OUT("u_second.b", p_u__second_2e_b),
    AHS_PORT_IN("u_second.sum", p_u__second_2e_sum))
#else
AHS_CXXRTL_MODULE(cxxrtl_design::p_comb__top, "comb_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("a", p_a),
    AHS_PORT_IN("b", p_b),
    AHS_PORT_OUT("out", p_out),
    AHS_PORT_OUT("out_q", p_out__q))
#endif
