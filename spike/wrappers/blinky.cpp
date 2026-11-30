#include "blinky.h"
#include "cxxrtl_wrap.h"

using Top = cxxrtl_design::p_blinky;

static const ahs_port_desc ports[] = {
    {"clk", 1, AHS_IN}, {"rst", 1, AHS_IN}, {"led", 1, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_rst);
    case 2: return spike::raw(m.p_led);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "blinky", "WIDTH=4", ports, port_ptr)
