#include "clkbuf.h"
#include "cxxrtl_wrap.h"

using Top = cxxrtl_design::p_clkbuf;

static const ahs_port_desc ports[] = {{"clk_in", 1, AHS_IN}, {"clk_out", 1, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk__in);
    case 1: return spike::raw(m.p_clk__out);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "clkbuf", "", ports, port_ptr)
