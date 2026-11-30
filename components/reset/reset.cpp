#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

// Active from the start of the simulation, released after `duration`.
class Reset final : public Component {
 public:
  explicit Reset(const ParamValues& p)
      : duration_(p.time("duration")), active_(!p.boolean("active_low")) {}

  void start(ComponentContext& context) override {
    context_ = &context;
    set(context.now() < duration_ ? active_ : !active_);
    if (context.now() < duration_)
      context.schedule(duration_, EventKind::Data, [this] { set(!active_); });
  }

  void snapshot(ComponentState& state) override { state = {static_cast<double>(level_)}; }

 private:
  void set(bool level) {
    level_ = level;
    context_->set_output(0, Value(1, level));
  }

  const Time duration_;
  const bool active_;
  ComponentContext* context_ = nullptr;
  bool level_ = false;
};

std::vector<ComponentPort> ports(const ParamValues&) { return {{"out", true, 1}}; }

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "reset",
      "Power-on reset",
      {{"duration", "Duration", ParamType::Time, "100ns", true, 0, 0, {}},
       {"active_low", "Active low", ParamType::Boolean, "false", false, 0, 0, {}}},
      ports,
      ahs::ComponentFactory<Reset>::create,
      ahs::ComponentFactory<Reset>::destroy};
  return &type;
}
