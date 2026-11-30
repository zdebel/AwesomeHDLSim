#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

AHS_CXXRTL_MODULE(cxxrtl_design::p_clkbuf, "clkbuf", AHS_PARAMS,
    AHS_PORT_IN("clk_in", p_clk__in),
    AHS_PORT_OUT("clk_out", p_clk__out))
