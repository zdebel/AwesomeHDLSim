#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

AHS_CXXRTL_MODULE(cxxrtl_design::p_debounce, "debounce", AHS_PARAMS,
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("din", p_din),
    AHS_PORT_OUT("dout", p_dout))
