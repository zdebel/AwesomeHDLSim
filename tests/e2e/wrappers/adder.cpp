#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

AHS_CXXRTL_MODULE(cxxrtl_design::p_adder, "adder", AHS_PARAMS,
    AHS_PORT_IN("a", p_a),
    AHS_PORT_IN("b", p_b),
    AHS_PORT_OUT("sum", p_sum))
