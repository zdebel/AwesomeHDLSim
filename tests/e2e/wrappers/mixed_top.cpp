#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

#ifdef AHS_CUT
// Own logic only; the connections of each child are extra ports.
AHS_CXXRTL_MODULE(cxxrtl_design::p_mixed__top, "mixed_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("button", p_button),
    AHS_PORT_OUT("clean", p_clean),
    AHS_PORT_OUT("u_debounce.clk", p_u__debounce_2e_clk),
    AHS_PORT_OUT("u_debounce.din", p_u__debounce_2e_din),
    AHS_PORT_IN("u_debounce.dout", p_u__debounce_2e_dout))
#else
AHS_CXXRTL_MODULE(cxxrtl_design::p_mixed__top, "mixed_top", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("button", p_button),
    AHS_PORT_OUT("clean", p_clean))
#endif
