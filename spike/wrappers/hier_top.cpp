// Built flattened and, with AHS_BLACKBOX, with both counters as black boxes.
#include AHS_DESIGN_HEADER
#include "cxxrtl_wrap.h"

#ifdef AHS_BLACKBOX
#include "child_adapter.h"
AHS_SPIKE_PARENT

namespace cxxrtl_design {
#define AHS_COUNTER_BOX(CLASS)                                                           \
  std::unique_ptr<CLASS> CLASS::create(std::string name, metadata_map, metadata_map) {   \
    auto c = std::make_unique<spike::Child<CLASS>>(name);                                \
    c->connect({spike::input("clk", c->p_clk), spike::input("rst", c->p_rst),            \
                spike::output("q", c->p_q)});                                            \
    return c;                                                                            \
  }
AHS_COUNTER_BOX(bb_p_counter__u__a)
AHS_COUNTER_BOX(bb_p_counter__u__b)
}  // namespace cxxrtl_design
#endif

using Top = cxxrtl_design::p_hier__top;

static const ahs_port_desc ports[] = {
    {"clk", 1, AHS_IN}, {"rst", 1, AHS_IN}, {"q_a", 4, AHS_OUT}, {"q_b", 8, AHS_OUT}};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_rst);
    case 2: return spike::raw(m.p_q__a);
    case 3: return spike::raw(m.p_q__b);
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "hier_top", "", ports, port_ptr)
