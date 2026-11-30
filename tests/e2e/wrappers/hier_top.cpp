#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

#ifdef AHS_CUT
// Own logic only; the connections of each child are extra ports.
AHS_CXXRTL_MODULE(cxxrtl_design::p_hier__top, "hier_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("rst", p_rst),
    AHS_PORT_OUT("q_a", p_q__a),
    AHS_PORT_OUT("q_b", p_q__b),
    AHS_PORT_OUT("u_a.clk", p_u__a_2e_clk),
    AHS_PORT_OUT("u_a.rst", p_u__a_2e_rst),
    AHS_PORT_IN("u_a.q", p_u__a_2e_q),
    AHS_PORT_OUT("u_b.clk", p_u__b_2e_clk),
    AHS_PORT_OUT("u_b.rst", p_u__b_2e_rst),
    AHS_PORT_IN("u_b.q", p_u__b_2e_q))
#else
AHS_CXXRTL_MODULE(cxxrtl_design::p_hier__top, "hier_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("rst", p_rst),
    AHS_PORT_OUT("q_a", p_q__a),
    AHS_PORT_OUT("q_b", p_q__b))
#endif
