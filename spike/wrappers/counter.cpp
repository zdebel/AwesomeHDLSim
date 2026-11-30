// Built once per specialization; AHS_WIDTH selects the value of WIDTH.
#include AHS_DESIGN_HEADER
#include "cxxrtl_wrap.h"

using Top = cxxrtl_design::p_counter;

#define AHS_STR2(x) #x
#define AHS_STR(x) AHS_STR2(x)

static const ahs_port_desc ports[] = {
    {"clk", 1, AHS_IN}, {"rst", 1, AHS_IN}, {"q", AHS_WIDTH, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_rst);
    case 2: return spike::raw(m.p_q);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "counter", "WIDTH=" AHS_STR(AHS_WIDTH), ports, port_ptr)
