#include "awesomehdlsim/clock.h"
#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

class Clock final : public Component {
 public:
  explicit Clock(const ParamValues& p)
      : params_{p.real("freq_hz"), p.real("duty"), p.time("phase")} {
    check_clock(params_);
  }

  void start(ComponentContext& context) override {
    context_ = &context;
    context.set_output(0, Value(1, 0));
    // A clock added to a running design joins its own grid.
    schedule(clock_edges(params_, context.now()));
  }

  void snapshot(ComponentState& state) override { state = {static_cast<double>(level_)}; }

 private:
  void schedule(std::uint64_t edge) {
    const Time when = clock_edge_time(params_, edge);
    if (when == std::numeric_limits<Time>::max()) return;
    context_->schedule(when, EventKind::Clock, [this, edge] {
      level_ = edge % 2 == 0;
      context_->set_output(0, Value(1, level_));
      schedule(edge + 1);
    });
  }

  const ClockParams params_;
  ComponentContext* context_ = nullptr;
  bool level_ = false;
};

std::vector<ComponentPort> ports(const ParamValues&) { return {{"out", true, 1}}; }

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "clock",
      "Clock",
      {{"freq_hz", "Frequency (Hz)", ParamType::Real, "1000000", true, 0, 0, {}},
       {"duty", "Duty cycle", ParamType::Real, "0.5", false, 0, 1, {}},
       {"phase", "Phase", ParamType::Time, "0s", false, 0, 0, {}}},
      ports,
      ahs::ComponentFactory<Clock>::create,
      ahs::ComponentFactory<Clock>::destroy};
  return &type;
}
