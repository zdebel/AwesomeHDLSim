// Built once per specialization; AHS_PARAMS is the parameter signature.
#include AHS_DESIGN_HEADER
#include "cxxrtl_wrap.h"

using Top = cxxrtl_design::p_debounce;

static const ahs_port_desc ports[] = {
    {"clk", 1, AHS_IN}, {"din", 1, AHS_IN}, {"dout", 1, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_din);
    case 2: return spike::raw(m.p_dout);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "debounce", AHS_PARAMS, ports, port_ptr)
