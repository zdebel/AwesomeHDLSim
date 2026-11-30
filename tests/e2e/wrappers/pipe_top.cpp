#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

#ifdef AHS_CUT
// Own logic only; the connections of each child are extra ports.
AHS_CXXRTL_MODULE(cxxrtl_design::p_pipe__top, "pipe_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("d", p_d),
    AHS_PORT_OUT("q", p_q),
    AHS_PORT_OUT("u0.clk", p_u0_2e_clk),
    AHS_PORT_OUT("u0.d", p_u0_2e_d),
    AHS_PORT_IN("u0.q", p_u0_2e_q),
    AHS_PORT_OUT("u1.clk", p_u1_2e_clk),
    AHS_PORT_OUT("u1.d", p_u1_2e_d),
    AHS_PORT_IN("u1.q", p_u1_2e_q),
    AHS_PORT_OUT("u2.clk", p_u2_2e_clk),
    AHS_PORT_OUT("u2.d", p_u2_2e_d),
    AHS_PORT_IN("u2.q", p_u2_2e_q),
    AHS_PORT_OUT("u3.clk", p_u3_2e_clk),
    AHS_PORT_OUT("u3.d", p_u3_2e_d),
    AHS_PORT_IN("u3.q", p_u3_2e_q),
    AHS_PORT_OUT("u4.clk", p_u4_2e_clk),
    AHS_PORT_OUT("u4.d", p_u4_2e_d),
    AHS_PORT_IN("u4.q", p_u4_2e_q),
    AHS_PORT_OUT("u5.clk", p_u5_2e_clk),
    AHS_PORT_OUT("u5.d", p_u5_2e_d),
    AHS_PORT_IN("u5.q", p_u5_2e_q),
    AHS_PORT_OUT("u6.clk", p_u6_2e_clk),
    AHS_PORT_OUT("u6.d", p_u6_2e_d),
    AHS_PORT_IN("u6.q", p_u6_2e_q),
    AHS_PORT_OUT("u7.clk", p_u7_2e_clk),
    AHS_PORT_OUT("u7.d", p_u7_2e_d),
    AHS_PORT_IN("u7.q", p_u7_2e_q))
#else
AHS_CXXRTL_MODULE(cxxrtl_design::p_pipe__top, "pipe_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("d", p_d),
    AHS_PORT_OUT("q", p_q))
#endif
