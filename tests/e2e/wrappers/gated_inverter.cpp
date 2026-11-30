#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

AHS_CXXRTL_MODULE(cxxrtl_design::p_gated__inverter, "gated_inverter", AHS_PARAMS,
    AHS_PORT_IN("a", p_a),
    AHS_PORT_IN("en", p_en),
    AHS_PORT_OUT("y", p_y))
