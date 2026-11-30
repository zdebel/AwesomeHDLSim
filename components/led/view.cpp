#include <algorithm>

#include "../common/look.h"
#include "awesomehdlsim/component_view.h"

namespace {

class LedView final : public ahs::ComponentView {
 public:
  explicit LedView(const ahs::ParamValues& p)
      : count_(static_cast<int>(p.integer("count"))),
        color_(ahs::look::named_color(p.text("color"))) {}
  // Up to 16 LEDs in a row.
  QSizeF size() const override {
    return {12.0 + kPitch * std::min(count_, kRow), 12.0 + kPitch * ((count_ + kRow - 1) / kRow)};
  }
  void paint(QPainter& painter, const QPalette&, const ahs::ComponentState& state) override {
    for (int i = 0; i < count_; ++i) {
      // Bit 0 is the rightmost LED, as numbers are written.
      const int position = count_ - 1 - i;
      const double b = i < static_cast<int>(state.size())
                           ? std::clamp(state[static_cast<std::size_t>(i)], 0.0, 1.0)
                           : 0.0;
      ahs::look::led(painter,
                     QPointF(6 + kPitch * (position % kRow) + kPitch / 2.0,
                             6 + kPitch * (position / kRow) + kPitch / 2.0),
                     8.5, color_, b);
    }
  }

 private:
  static constexpr int kRow = 16;
  static constexpr int kPitch = 24;
  const int count_;
  const QColor color_;
};

}  // namespace

AHS_COMPONENT_VIEW("led_bar", LedView)
