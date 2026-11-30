// Built flattened and, with AHS_BLACKBOX, with all stages as black boxes.
#include AHS_DESIGN_HEADER
#include "cxxrtl_wrap.h"

#ifdef AHS_BLACKBOX
#include "child_adapter.h"
AHS_SPIKE_PARENT

namespace cxxrtl_design {
#define AHS_STAGE_BOX(CLASS)                                                             \
  std::unique_ptr<CLASS> CLASS::create(std::string name, metadata_map, metadata_map) {   \
    auto c = std::make_unique<spike::Child<CLASS>>(name);                                \
    c->connect({spike::input("clk", c->p_clk), spike::input("d", c->p_d),                \
                spike::output("q", c->p_q)});                                            \
    return c;                                                                            \
  }
AHS_STAGE_BOX(bb_p_stage__u0)
AHS_STAGE_BOX(bb_p_stage__u1)
AHS_STAGE_BOX(bb_p_stage__u2)
AHS_STAGE_BOX(bb_p_stage__u3)
AHS_STAGE_BOX(bb_p_stage__u4)
AHS_STAGE_BOX(bb_p_stage__u5)
AHS_STAGE_BOX(bb_p_stage__u6)
AHS_STAGE_BOX(bb_p_stage__u7)
}  // namespace cxxrtl_design
#endif

using Top = cxxrtl_design::p_pipe__top;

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

AHS_SPIKE_MODULE(Top, "pipe_top", AHS_PARAMS, ports, port_ptr)
