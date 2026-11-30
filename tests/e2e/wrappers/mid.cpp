// The middle level of deep_top, with its counter cut out.
#include AHS_DESIGN_HEADER
#include "awesomehdlsim/cxxrtl_wrapper.h"

AHS_CXXRTL_MODULE(cxxrtl_design::p_mid, "mid", "",
    AHS_PORT_IN("clk", p_clk),
    AHS_PORT_IN("rst", p_rst),
    AHS_PORT_IN("offset", p_offset),
    AHS_PORT_OUT("low", p_low),
    AHS_PORT_OUT("mix", p_mix),
    AHS_PORT_OUT("u_c.clk", p_u__c_2e_clk),
    AHS_PORT_OUT("u_c.rst", p_u__c_2e_rst),
    AHS_PORT_IN("u_c.q", p_u__c_2e_q))
