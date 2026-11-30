#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

AHS_CXXRTL_MODULE(cxxrtl_design::p_counter, "counter", AHS_PARAMS,
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("rst", p_rst),
    AHS_PORT_OUT("q", p_q))
