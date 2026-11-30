#include <algorithm>

#include "awesomehdlsim/component_view.h"

namespace {

class LedView final : public ahs::ComponentView {
 public:
  explicit LedView(const ahs::ParamValues& p) : count_(static_cast<int>(p.integer("count"))) {
    const std::string& color = p.text("color");
    on_ = color == "green"    ? QColor(40, 220, 80)
          : color == "yellow" ? QColor(245, 215, 40)
          : color == "blue"   ? QColor(60, 140, 255)
          : color == "white"  ? QColor(250, 250, 240)
                              : QColor(255, 55, 45);
  }
  // Up to 16 LEDs in a row.
  QSizeF size() const override {
    return {8.0 + kPitch * std::min(count_, kRow), 8.0 + kPitch * ((count_ + kRow - 1) / kRow)};
  }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    painter.setPen(QPen(palette.color(QPalette::Text), 1));
    const QColor off(55, 55, 55);
    for (int i = 0; i < count_; ++i) {
      // Bit 0 is the rightmost LED, as numbers are written.
      const int position = count_ - 1 - i;
      const double b = i < static_cast<int>(state.size())
                           ? std::clamp(state[static_cast<std::size_t>(i)], 0.0, 1.0)
                           : 0.0;
      // Dim levels are lifted: perceived brightness is not linear.
      const double seen = b > 0 ? 0.2 + 0.8 * b : 0;
      auto mix = [&](int a, int z) { return static_cast<int>(a + (z - a) * seen); };
      painter.setBrush(QColor(mix(off.red(), on_.red()), mix(off.green(), on_.green()),
                              mix(off.blue(), on_.blue())));
      painter.drawEllipse(QPointF(4 + kPitch * (position % kRow) + kPitch / 2.0,
                                  4 + kPitch * (position / kRow) + kPitch / 2.0),
                          7, 7);
    }
  }

 private:
  static constexpr int kRow = 16;
  static constexpr int kPitch = 20;
  const int count_;
  QColor on_;
};

}  // namespace

AHS_COMPONENT_VIEW("led_bar", LedView)
