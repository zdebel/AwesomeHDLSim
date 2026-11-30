// A row of switches driving one bus, bit 0 rightmost.
#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

class Dip final : public Component {
 public:
  explicit Dip(const ParamValues& p)
      : count_(static_cast<std::uint32_t>(p.integer("count"))),
        value_(static_cast<std::uint64_t>(p.integer("value"))),
        active_low_(p.boolean("active_low")) {}

  void start(ComponentContext& context) override {
    context_ = &context;
    drive();
  }

  // Commands: "toggle" with the bit as value, or "set" with the whole value.
  void command(const ComponentCommand& c) override {
    if (c.name == "toggle" && c.value >= 0 && c.value < count_)
      value_ ^= std::uint64_t{1} << static_cast<unsigned>(c.value);
    else if (c.name == "set" && c.value >= 0)
      value_ = static_cast<std::uint64_t>(c.value);
    else
      return;
    drive();
  }

  // State: one number per switch, 1 if it is on.
  void snapshot(ComponentState& state) override {
    state.resize(count_);
    for (std::uint32_t i = 0; i < count_; ++i) state[i] = value_ >> i & 1;
  }

 private:
  void drive() {
    const std::uint64_t mask = (std::uint64_t{1} << count_) - 1;
    value_ &= mask;
    context_->set_output(0, Value(count_, active_low_ ? ~value_ & mask : value_));
  }

  const std::uint32_t count_;
  std::uint64_t value_;
  const bool active_low_;
  ComponentContext* context_ = nullptr;
};

std::vector<ComponentPort> ports(const ParamValues& p) {
  return {{"out", true, static_cast<std::uint32_t>(p.integer("count"))}};
}

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "dip",
      "DIP switches",
      {{"count", "Number of switches", ParamType::Integer, "8", false, 1, 32, {}},
       {"value", "Initial value", ParamType::Integer, "0", false, 0, 4294967295.0, {}},
       {"active_low", "Active low", ParamType::Boolean, "false", false, 0, 0, {}}},
      ports,
      ahs::ComponentFactory<Dip>::create,
      ahs::ComponentFactory<Dip>::destroy};
  return &type;
}
