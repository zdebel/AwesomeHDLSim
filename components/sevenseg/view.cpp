#include <algorithm>

#include "awesomehdlsim/component_view.h"

namespace {

class SevenSegmentView final : public ahs::ComponentView {
 public:
  explicit SevenSegmentView(const ahs::ParamValues& p)
      : digits_(static_cast<int>(p.integer("digits"))) {}
  QSizeF size() const override { return {12.0 + kWidth * digits_, 76}; }
  void paint(QPainter& painter, const QPalette&, const ahs::ComponentState& state) override {
    painter.fillRect(QRectF(QPointF(2, 2), size() - QSizeF(4, 4)), QColor(22, 18, 18));
    painter.setPen(Qt::NoPen);
    // a, b, c, d, e, f, g within a digit of 24 x 48.
    static const QRectF segments[7] = {{4, 0, 18, 5},  {20, 3, 5, 21}, {20, 26, 5, 21},
                                       {4, 45, 18, 5}, {1, 26, 5, 21}, {1, 3, 5, 21},
                                       {4, 22.5, 18, 5}};
    for (int digit = 0; digit < digits_; ++digit) {
      const QPointF origin(10 + kWidth * digit, 13);
      for (int s = 0; s < 8; ++s) {
        const auto index = static_cast<std::size_t>(digit * 8 + s);
        const double b = index < state.size() ? std::clamp(state[index], 0.0, 1.0) : 0.0;
        painter.setBrush(QColor(static_cast<int>(52 + 203 * b), static_cast<int>(28 + 30 * b),
                                static_cast<int>(28 + 12 * b)));
        if (s < 7)
          painter.drawRoundedRect(segments[s].translated(origin), 2, 2);
        else
          painter.drawEllipse(origin + QPointF(29, 48), 3, 3);
      }
    }
  }

 private:
  static constexpr int kWidth = 36;
  const int digits_;
};

}  // namespace

AHS_COMPONENT_VIEW("seven_segment", SevenSegmentView)
