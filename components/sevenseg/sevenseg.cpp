// A 7-segment display of up to 8 digits.
//
// In "segments" mode the design drives the segments (bit 0 = a ... bit 6 = g,
// bit 7 = decimal point) and, with more than one digit, selects which digits
// show them, usually one after another. A segment keeps glowing for a while
// after it was last lit, so that such multiplexing looks steady. (In "hex" mode
// there is nothing to multiplex: the display shows the present value.)
// In "hex" mode the display decodes a binary value itself, 4 bits per digit.
#include <array>
#include <cmath>

#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

constexpr std::array<std::uint8_t, 16> kHexDigits = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d,
                                                     0x7d, 0x07, 0x7f, 0x6f, 0x77, 0x7c,
                                                     0x39, 0x5e, 0x79, 0x71};
constexpr std::size_t kSegments = 8;

class SevenSegment final : public Component {
 public:
  explicit SevenSegment(const ParamValues& p)
      : digits_(static_cast<std::size_t>(p.integer("digits"))),
        hex_(p.text("mode") == "hex"),
        active_low_(p.boolean("active_low")),
        persistence_(p.time("persistence")),
        lit_(digits_ * kSegments, false),
        darkened_(digits_ * kSegments, kNever) {}

  void start(ComponentContext& context) override {
    context_ = &context;
    read();
  }

  void input_changed(std::size_t) override { read(); }

  // State: 8 brightness values, 0 to 1, for every digit, the leftmost one first.
  void snapshot(ComponentState& state) override {
    state.assign(lit_.size(), 0);
    const Time now = context_->now();
    // At low speeds the eye follows the multiplexing; at high speeds the glow
    // must last at least as long as one moment of viewing.
    const double glow =
        hex_ ? 0
             : static_cast<double>(std::max(persistence_, context_->visual_window()));
    for (std::size_t i = 0; i < lit_.size(); ++i) {
      if (lit_[i])
        state[i] = 1;
      else if (darkened_[i] != kNever && glow > 0) {
        const double age = static_cast<double>(now - darkened_[i]) / glow;
        state[i] = age < 1 ? 1 : std::exp(-(age - 1) * 3);
        if (state[i] < 0.02) state[i] = 0;
      }
    }
  }

 private:
  static constexpr Time kNever = -1;

  void read() {
    const Time now = context_->now();
    for (std::size_t digit = 0; digit < digits_; ++digit) {
      std::uint8_t segments = 0;
      if (hex_) {
        const Value& value = context_->input(0);
        // The least significant digit is the rightmost one.
        const std::size_t from = (digits_ - 1 - digit) * 4;
        unsigned number = 0;
        for (unsigned b = 0; b < 4; ++b)
          number |= static_cast<unsigned>(value.bit(static_cast<std::uint32_t>(from + b))) << b;
        segments = kHexDigits[number];
      } else {
        const Value& seg = context_->input(0);
        const std::size_t position = digits_ - 1 - digit;  // bit of "sel"
        const bool selected =
            digits_ == 1 ||
            context_->input(1).bit(static_cast<std::uint32_t>(position)) != active_low_;
        if (selected)
          for (unsigned b = 0; b < kSegments; ++b)
            segments |= static_cast<unsigned>(seg.bit(b) != active_low_) << b;
      }
      for (std::size_t s = 0; s < kSegments; ++s) {
        const std::size_t i = digit * kSegments + s;
        const bool on = segments >> s & 1;
        if (lit_[i] && !on) darkened_[i] = now;
        lit_[i] = on;
      }
    }
  }

  const std::size_t digits_;
  const bool hex_, active_low_;
  const Time persistence_;
  ComponentContext* context_ = nullptr;
  std::vector<bool> lit_;
  std::vector<Time> darkened_;  // when an unlit segment was last lit
};

std::vector<ComponentPort> ports(const ParamValues& p) {
  const auto digits = static_cast<std::uint32_t>(p.integer("digits"));
  if (p.text("mode") == "hex") return {{"value", false, 4 * digits}};
  std::vector<ComponentPort> result{{"seg", false, 8}};
  if (digits > 1) result.push_back({"sel", false, digits});
  return result;
}

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "seven_segment",
      "7-segment display",
      {{"digits", "Digits", ParamType::Integer, "1", false, 1, 8, {}},
       {"mode", "Input", ParamType::Choice, "segments", false, 0, 0, {"segments", "hex"}},
       {"active_low", "Active low (segments mode)", ParamType::Boolean, "false", false, 0, 0, {}},
       {"persistence", "Persistence", ParamType::Time, "20ms", false, 0, 0, {}}},
      ports,
      ahs::ComponentFactory<SevenSegment>::create,
      ahs::ComponentFactory<SevenSegment>::destroy};
  return &type;
}
