// Three builds of comb_top:
//   flattened             (no macro)
//   AHS_BLACKBOX          children are CXXRTL black boxes
//   AHS_CUT               own logic only; child connections become extra ports
#include AHS_DESIGN_HEADER
#include "cxxrtl_wrap.h"

#ifdef AHS_BLACKBOX
#include "child_adapter.h"
AHS_SPIKE_PARENT

namespace cxxrtl_design {
#define AHS_ADDER_BOX(CLASS)                                                             \
  std::unique_ptr<CLASS> CLASS::create(std::string name, metadata_map, metadata_map) {   \
    auto c = std::make_unique<spike::Child<CLASS>>(name);                                \
    c->connect({spike::input("a", c->p_a), spike::input("b", c->p_b),                    \
                spike::output("sum", c->p_sum)});                                        \
    return c;                                                                            \
  }
AHS_ADDER_BOX(bb_p_adder__u__first)
AHS_ADDER_BOX(bb_p_adder__u__second)
}  // namespace cxxrtl_design
#endif

using Top = cxxrtl_design::p_comb__top;

static const ahs_port_desc ports[] = {
    {"clk", 1, AHS_IN},
    {"a", 8, AHS_IN},
    {"b", 8, AHS_IN},
    {"out", 8, AHS_OUT},
    {"out_q", 8, AHS_OUT},
#ifdef AHS_CUT
    {"u_first.a", 8, AHS_OUT},
    {"u_first.b", 8, AHS_OUT},
    {"u_first.sum", 8, AHS_IN},
    {"u_second.a", 8, AHS_OUT},
    {"u_second.b", 8, AHS_OUT},
    {"u_second.sum", 8, AHS_IN},
#endif
};

static uint32_t* port_ptr(Top& m, uint32_t i) {
  switch (i) {
    case 0: return spike::raw(m.p_clk);
    case 1: return spike::raw(m.p_a);
    case 2: return spike::raw(m.p_b);
    case 3: return spike::raw(m.p_out);
    case 4: return spike::raw(m.p_out__q);
#ifdef AHS_CUT
    case 5: return spike::raw(m.p_u__first_2e_a);
    case 6: return spike::raw(m.p_u__first_2e_b);
    case 7: return spike::raw(m.p_u__first_2e_sum);
    case 8: return spike::raw(m.p_u__second_2e_a);
    case 9: return spike::raw(m.p_u__second_2e_b);
    case 10: return spike::raw(m.p_u__second_2e_sum);
#endif
    default: return nullptr;
  }
}

AHS_SPIKE_MODULE(Top, "comb_top", "", ports, port_ptr)
