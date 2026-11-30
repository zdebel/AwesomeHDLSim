// Decodes a VGA signal into pictures. It needs no pixel clock: the position of a
// pixel follows from its time since the last horizontal sync, with the length of
// a pixel measured from the distance between syncs. So a design running from
// 25 MHz is shown as well as one running from the exact 25.175 MHz.
#include <algorithm>
#include <array>
#include <cmath>

#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

// Pixels (horizontally) and lines (vertically) of a standard timing.
struct Timing {
  const char* name;
  std::uint32_t h_visible, h_front, h_sync, h_back;
  std::uint32_t v_visible, v_front, v_sync, v_back;
  bool positive_sync;
  std::uint32_t h_total() const { return h_visible + h_front + h_sync + h_back; }
};

constexpr std::array<Timing, 3> kTimings = {{
    {"640x480@60", 640, 16, 96, 48, 480, 10, 2, 33, false},
    {"800x600@60", 800, 40, 128, 88, 600, 1, 4, 23, true},
    {"1024x768@60", 1024, 24, 136, 160, 768, 3, 6, 29, false},
}};

const Timing& timing_named(const std::string& name) {
  for (const Timing& t : kTimings)
    if (name == t.name) return t;
  throw std::invalid_argument("unknown timing " + name);
}

class Vga final : public Component {
 public:
  explicit Vga(const ParamValues& p)
      : timing_(timing_named(p.text("timing"))), bits_(std::stoi(p.text("color_bits"))) {
    next_.width = timing_.h_visible;
    next_.height = timing_.v_visible;
    next_.pixels.assign(static_cast<std::size_t>(next_.width) * next_.height, 0xff000000);
  }

  void start(ComponentContext& context) override {
    context_ = &context;
    painted_ = context.now();
  }

  void input_changed(std::size_t port) override {
    const Time now = context_->now();
    paint(now);  // the color held until now
    const bool level = context_->input(port).bit(0);
    if (port == 2) {
      color_ = decode(static_cast<std::uint32_t>(context_->input(2).to_uint64()));
      return;
    }
    const bool active = level == timing_.positive_sync;
    bool& previous = port == 0 ? hsync_ : vsync_;
    const bool leading = active && !previous && seen_[port];
    seen_[port] = true;
    previous = active;
    if (!leading) return;
    if (port == 0) {
      if (line_start_ >= 0) pixel_ = static_cast<double>(now - line_start_) / timing_.h_total();
      line_start_ = now;
      ++line_;
    } else {
      // A picture is complete once it was scanned from one vsync to the next.
      if (synced_ && drawn_) {
        ++next_.serial;
        done_ = next_;
        if (frame_start_ >= 0) period_ = now - frame_start_;
      }
      synced_ = true;
      drawn_ = false;
      frame_start_ = now;
      line_ = 0;
    }
  }

  // State: pictures completed, and pictures per simulated second.
  void snapshot(ComponentState& state) override {
    state = {static_cast<double>(done_.serial),
             period_ > 0 ? static_cast<double>(kSecond) / static_cast<double>(period_) : 0.0};
  }

  const ComponentFrame* frame() const override { return done_.serial ? &done_ : nullptr; }

 private:
  // Fills the pixels scanned since the last call with the current color.
  void paint(Time now) {
    const Time from = painted_;
    painted_ = now;
    if (!synced_ || pixel_ <= 0 || line_start_ < 0) return;
    const std::int64_t row = static_cast<std::int64_t>(line_) -
                             static_cast<std::int64_t>(timing_.v_sync + timing_.v_back);
    if (row < 0 || row >= timing_.v_visible) return;
    // Column of a moment, relative to the first visible pixel of this line.
    auto column = [&](Time t) {
      const double x = static_cast<double>(t - line_start_) / pixel_ -
                       static_cast<double>(timing_.h_sync + timing_.h_back);
      return static_cast<std::int64_t>(
          std::clamp(std::floor(x + 0.5), 0.0, static_cast<double>(timing_.h_visible)));
    };
    const std::int64_t first = column(from), end = column(now);
    if (end <= first) return;
    const auto begin = next_.pixels.begin() + row * next_.width;
    std::fill(begin + first, begin + end, color_);
    drawn_ = true;
  }

  std::uint32_t decode(std::uint32_t raw) const {
    // Bits per channel, red highest.
    const int r = bits_ == 3 ? 1 : bits_ == 6 ? 2 : bits_ == 8 ? 3 : bits_ == 12 ? 4
                  : bits_ == 16 ? 5 : 8;
    const int g = bits_ == 16 ? 6 : bits_ == 8 ? 3 : r;
    const int b = bits_ - r - g;
    auto channel = [&](int shift, int width) {
      const std::uint32_t most = (1u << width) - 1u;
      return (raw >> shift & most) * 255 / most;
    };
    return 0xff000000 | channel(g + b, r) << 16 | channel(b, g) << 8 | channel(0, b);
  }

  const Timing& timing_;
  const int bits_;
  ComponentContext* context_ = nullptr;
  Time painted_ = 0, line_start_ = -1, frame_start_ = -1, period_ = 0;
  double pixel_ = 0;  // duration of a pixel
  std::uint64_t line_ = 0;  // syncs since the vertical sync
  bool hsync_ = false, vsync_ = false, synced_ = false, drawn_ = false;
  bool seen_[3] = {};
  std::uint32_t color_ = 0xff000000;
  ComponentFrame next_, done_;
};

std::vector<ComponentPort> ports(const ParamValues& p) {
  return {{"hsync", false, 1},
          {"vsync", false, 1},
          {"rgb", false, static_cast<std::uint32_t>(std::stoi(p.text("color_bits")))}};
}

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "vga",
      "VGA monitor",
      {{"timing", "Timing", ParamType::Choice, "640x480@60", false, 0, 0,
        {"640x480@60", "800x600@60", "1024x768@60"}},
       {"color_bits", "Color bits", ParamType::Choice, "3", false, 0, 0,
        {"3", "6", "8", "12", "16", "24"}},
       {"zoom", "Size on the board", ParamType::Choice, "half", false, 0, 0,
        {"quarter", "half", "full"}}},
      ports,
      ahs::ComponentFactory<Vga>::create,
      ahs::ComponentFactory<Vga>::destroy};
  return &type;
}
