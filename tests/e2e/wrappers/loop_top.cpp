#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

#ifdef AHS_CUT
// Own logic only; the connections of each child are extra ports.
AHS_CXXRTL_MODULE(cxxrtl_design::p_loop__top, "loop_top", "",
    AHS_PORT_IN("en", p_en),
    AHS_PORT_OUT("out", p_out),
    AHS_PORT_OUT("u_inv.a", p_u__inv_2e_a),
    AHS_PORT_OUT("u_inv.en", p_u__inv_2e_en),
    AHS_PORT_IN("u_inv.y", p_u__inv_2e_y))
#else
AHS_CXXRTL_MODULE(cxxrtl_design::p_loop__top, "loop_top", "",
    AHS_PORT_IN("en", p_en),
    AHS_PORT_OUT("out", p_out))
#endif
