#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

AHS_CXXRTL_MODULE(cxxrtl_design::p_inverter, "inverter", AHS_PARAMS,
    AHS_PORT_IN("a", p_a),
    AHS_PORT_OUT("y", p_y))
