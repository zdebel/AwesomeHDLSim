// A value set by sliding, like a potentiometer behind an ideal converter.
#include <algorithm>
#include <cmath>

#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

class Slider final : public Component {
 public:
  explicit Slider(const ParamValues& p)
      : width_(static_cast<std::uint32_t>(p.integer("width"))),
        most_((std::uint64_t{1} << width_) - 1),
        value_(std::min(static_cast<std::uint64_t>(p.integer("value")), most_)) {}

  void start(ComponentContext& context) override {
    context_ = &context;
    context.set_output(0, Value(width_, value_));
  }

  // Command "set": the position from 0 to 1.
  void command(const ComponentCommand& c) override {
    if (c.name != "set" || !(c.value >= 0)) return;
    value_ = static_cast<std::uint64_t>(
        std::llround(std::min(c.value, 1.0) * static_cast<double>(most_)));
    context_->set_output(0, Value(width_, value_));
  }

  // State: the value, and the position from 0 to 1.
  void snapshot(ComponentState& state) override {
    state = {static_cast<double>(value_),
             static_cast<double>(value_) / static_cast<double>(most_)};
  }

 private:
  const std::uint32_t width_;
  const std::uint64_t most_;
  std::uint64_t value_;
  ComponentContext* context_ = nullptr;
};

std::vector<ComponentPort> ports(const ParamValues& p) {
  return {{"out", true, static_cast<std::uint32_t>(p.integer("width"))}};
}

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "slider",
      "Slider",
      {{"width", "Width", ParamType::Integer, "8", false, 1, 32, {}},
       {"value", "Initial value", ParamType::Integer, "0", false, 0, 4294967295.0, {}}},
      ports,
      ahs::ComponentFactory<Slider>::create,
      ahs::ComponentFactory<Slider>::destroy};
  return &type;
}
