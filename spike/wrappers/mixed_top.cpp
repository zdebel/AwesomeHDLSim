// Built flattened and, with AHS_BLACKBOX, with the VHDL entity as a black box.
#include AHS_DESIGN_HEADER
#include "cxxrtl_wrap.h"

#ifdef AHS_BLACKBOX
#include "child_adapter.h"
AHS_SPIKE_PARENT

namespace cxxrtl_design {
std::unique_ptr<bb_p_debounce> bb_p_debounce::create(std::string name, metadata_map,
                                                     metadata_map) {
  auto c = std::make_unique<spike::Child<bb_p_debounce>>(name);
  c->connect({spike::input("clk", c->p_clk), spike::input("din", c->p_din),
              spike::output("dout", c->p_dout)});
  return c;
}
}  // namespace cxxrtl_design
#endif

using Top = cxxrtl_design::p_mixed__top;

static const ahs_port_desc ports[] = {
    {"clk", 1, AHS_IN}, {"button", 1, AHS_IN}, {"clean", 1, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_button);
    case 2: return spike::raw(m.p_clean);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "mixed_top", "", ports, port_ptr)
