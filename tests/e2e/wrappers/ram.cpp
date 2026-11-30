#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

AHS_CXXRTL_MODULE(cxxrtl_design::p_ram, "ram", AHS_PARAMS,
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("we", p_we),
    AHS_PORT_IN("addr", p_addr),
    AHS_PORT_IN("wdata", p_wdata),
    AHS_PORT_OUT("rdata", p_rdata))
