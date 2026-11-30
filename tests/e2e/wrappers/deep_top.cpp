#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

#ifdef AHS_CUT
// Own logic only; the connections of each child are extra ports.
AHS_CXXRTL_MODULE(cxxrtl_design::p_deep__top, "deep_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("rst", p_rst),
    AHS_PORT_IN("in", p_in),
    AHS_PORT_OUT("mix_x", p_mix__x),
    AHS_PORT_OUT("mix_y", p_mix__y),
    AHS_PORT_OUT("total", p_total),
    AHS_PORT_OUT("u_x.clk", p_u__x_2e_clk),
    AHS_PORT_OUT("u_x.rst", p_u__x_2e_rst),
    AHS_PORT_OUT("u_x.offset", p_u__x_2e_offset),
    AHS_PORT_IN("u_x.low", p_u__x_2e_low),
    AHS_PORT_IN("u_x.mix", p_u__x_2e_mix),
    AHS_PORT_OUT("u_y.clk", p_u__y_2e_clk),
    AHS_PORT_OUT("u_y.rst", p_u__y_2e_rst),
    AHS_PORT_OUT("u_y.offset", p_u__y_2e_offset),
    AHS_PORT_IN("u_y.low", p_u__y_2e_low),
    AHS_PORT_IN("u_y.mix", p_u__y_2e_mix))
#else
AHS_CXXRTL_MODULE(cxxrtl_design::p_deep__top, "deep_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("rst", p_rst),
    AHS_PORT_IN("in", p_in),
    AHS_PORT_OUT("mix_x", p_mix__x),
    AHS_PORT_OUT("mix_y", p_mix__y),
    AHS_PORT_OUT("total", p_total))
#endif
