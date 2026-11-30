// Built once per specialization; AHS_PARAMS is the parameter signature.
#include AHS_DESIGN_HEADER
#include "cxxrtl_wrap.h"

using Top = cxxrtl_design::p_stage;

static const ahs_port_desc ports[] = {
    {"clk", 1, AHS_IN}, {"d", 32, AHS_IN}, {"q", 32, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_d);
    case 2: return spike::raw(m.p_q);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "stage", AHS_PARAMS, ports, port_ptr)
