// A single LED or a bar of them. The brightness is the share of time an LED is
// lit, averaged the way an eye would: over the span currently perceived as one
// moment, so that pulse width modulation shows as dimming.
#include <cmath>

#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

class Leds final : public Component {
 public:
  explicit Leds(const ParamValues& p)
      : count_(static_cast<std::size_t>(p.integer("count"))),
        active_low_(p.boolean("active_low")),
        lit_(count_, false),
        average_(count_, 0) {}

  void start(ComponentContext& context) override {
    context_ = &context;
    updated_ = context.now();
    read();
  }

  void input_changed(std::size_t) override {
    average();  // of the levels held until now
    read();
  }

  // State: the brightness of each LED, 0 to 1.
  void snapshot(ComponentState& state) override {
    average();
    state.resize(count_);
    const bool still = context_->visual_window() <= 0;
    for (std::size_t i = 0; i < count_; ++i) state[i] = still ? lit_[i] : average_[i];
  }

 private:
  void average() {
    const Time now = context_->now(), window = context_->visual_window();
    const double elapsed = static_cast<double>(now - updated_);
    // How much of the old average the time since the last update replaces.
    const double share = window > 0 ? -std::expm1(-elapsed / static_cast<double>(window)) : 1.0;
    for (std::size_t i = 0; i < count_; ++i) average_[i] += (lit_[i] - average_[i]) * share;
    updated_ = now;
  }

  void read() {
    const Value& in = context_->input(0);
    for (std::size_t i = 0; i < count_; ++i)
      lit_[i] = in.bit(static_cast<std::uint32_t>(i)) != active_low_;
  }

  const std::size_t count_;
  const bool active_low_;
  ComponentContext* context_ = nullptr;
  Time updated_ = 0;
  std::vector<bool> lit_;
  std::vector<double> average_;
};

std::vector<ComponentPort> ports(const ParamValues& p) {
  return {{"in", false, static_cast<std::uint32_t>(p.integer("count"))}};
}

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "led_bar",
      "LEDs",
      {{"count", "Number of LEDs", ParamType::Integer, "1", false, 1, 64, {}},
       {"color", "Color", ParamType::Choice, "red", false, 0, 0,
        {"red", "green", "yellow", "blue", "white"}},
       {"active_low", "Active low", ParamType::Boolean, "false", false, 0, 0, {}}},
      ports,
      ahs::ComponentFactory<Leds>::create,
      ahs::ComponentFactory<Leds>::destroy};
  return &type;
}
