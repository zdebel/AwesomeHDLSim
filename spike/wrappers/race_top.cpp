// Three builds, as for comb_top: flattened, AHS_BLACKBOX, AHS_CUT.
#include AHS_DESIGN_HEADER
#include "cxxrtl_wrap.h"

#ifdef AHS_BLACKBOX
#include "child_adapter.h"
AHS_SPIKE_PARENT

namespace cxxrtl_design {
std::unique_ptr<bb_p_clkbuf__u__buf> bb_p_clkbuf__u__buf::create(std::string name, metadata_map,
                                                                 metadata_map) {
  auto c = std::make_unique<spike::Child<bb_p_clkbuf__u__buf>>(name);
  c->connect({spike::input("clk_in", c->p_clk__in), spike::output("clk_out", c->p_clk__out)});
  return c;
}
}  // namespace cxxrtl_design
#endif

using Top = cxxrtl_design::p_race__top;

static const ahs_port_desc ports[] = {
    {"clk", 1, AHS_IN},
    {"d", 8, AHS_IN},
    {"q_a", 8, AHS_OUT},
    {"q_b", 8, AHS_OUT},
#ifdef AHS_CUT
    {"u_buf.clk_in", 1, AHS_OUT},
    {"u_buf.clk_out", 1, AHS_IN},
#endif
};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_d);
    case 2: return spike::raw(m.p_q__a);
    case 3: return spike::raw(m.p_q__b);
#ifdef AHS_CUT
    case 4: return spike::raw(m.p_u__buf_2e_clk__in);
    case 5: return spike::raw(m.p_u__buf_2e_clk__out);
#endif
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "race_top", "", ports, port_ptr)
