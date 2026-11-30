#include <algorithm>

#include "../common/look.h"
#include "awesomehdlsim/component_view.h"

namespace {

class SevenSegmentView final : public ahs::ComponentView {
 public:
  explicit SevenSegmentView(const ahs::ParamValues& p)
      : digits_(static_cast<int>(p.integer("digits"))) {}
  QSizeF size() const override { return {16.0 + kWidth * digits_, 100}; }
  void paint(QPainter& painter, const QPalette&, const ahs::ComponentState& state) override {
    ahs::look::socket(painter, QRectF(QPointF(2, 4), size() - QSizeF(4, 8)), 8,
                      QColor(18, 10, 12));
    painter.save();
    painter.setPen(Qt::NoPen);
    // a, b, c, d, e, f, g within a digit of 34 x 68.
    static const QRectF segments[7] = {{6, 0, 24, 7},   {28, 4, 7, 28}, {28, 36, 7, 28},
                                       {6, 61, 24, 7},  {1, 36, 7, 28}, {1, 4, 7, 28},
                                       {6, 30.5, 24, 7}};
    for (int digit = 0; digit < digits_; ++digit) {
      const QPointF origin(13 + kWidth * digit, 16);
      painter.save();
      // Slanted, as such displays are.
      painter.translate(origin + QPointF(4, 0));
      painter.shear(-0.07, 0);
      for (int s = 0; s < 8; ++s) {
        const auto index = static_cast<std::size_t>(digit * 8 + s);
        const double b = index < state.size() ? std::clamp(state[index], 0.0, 1.0) : 0.0;
        const QPointF dot(41, 65);
        const QPointF center = s < 7 ? segments[s].center() : dot;
        ahs::look::glow(painter, center, 18, QColor(255, 50, 40), b * 0.55);
        painter.setBrush(ahs::look::mixed(QColor(52, 22, 24), QColor(255, 72, 52), b));
        if (s < 7)
          painter.drawRoundedRect(segments[s], 3.5, 3.5);
        else
          painter.drawEllipse(dot, 3.5, 3.5);
      }
      painter.restore();
    }
    painter.restore();
  }

 private:
  static constexpr int kWidth = 50;
  const int digits_;
};

}  // namespace

AHS_COMPONENT_VIEW("seven_segment", SevenSegmentView)
