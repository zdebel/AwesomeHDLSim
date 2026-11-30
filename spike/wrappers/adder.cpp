#include "adder.h"
#include "cxxrtl_wrap.h"

using Top = cxxrtl_design::p_adder;

static const ahs_port_desc ports[] = {
    {"a", 8, AHS_IN}, {"b", 8, AHS_IN}, {"sum", 8, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_a);
    case 1: return spike::raw(m.p_b);
    case 2: return spike::raw(m.p_sum);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "adder", "", ports, port_ptr)
