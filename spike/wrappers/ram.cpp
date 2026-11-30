#include "ram.h"
#include "cxxrtl_wrap.h"

using Top = cxxrtl_design::p_ram;

static const ahs_port_desc ports[] = {{"clk", 1, AHS_IN},
                                      {"we", 1, AHS_IN},
                                      {"addr", 8, AHS_IN},
                                      {"wdata", 8, AHS_IN},
                                      {"rdata", 8, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_we);
    case 2: return spike::raw(m.p_addr);
    case 3: return spike::raw(m.p_wdata);
    case 4: return spike::raw(m.p_rdata);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "ram", "", ports, port_ptr)
