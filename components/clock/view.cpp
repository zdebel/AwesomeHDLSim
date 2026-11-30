#include <QString>

#include "awesomehdlsim/component_view.h"

namespace {

class ClockView final : public ahs::ComponentView {
 public:
  explicit ClockView(const ahs::ParamValues& p) {
    const double f = p.real("freq_hz");
    text_ = f >= 1e6   ? QStringLiteral("%1 MHz").arg(f / 1e6)
            : f >= 1e3 ? QStringLiteral("%1 kHz").arg(f / 1e3)
                       : QStringLiteral("%1 Hz").arg(f);
  }
  QSizeF size() const override { return {90, 44}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const bool high = !state.empty() && state[0] != 0;
    painter.setPen(QPen(high ? QColor(30, 170, 75) : palette.color(QPalette::Text), 2));
    // A square wave.
    const QPointF wave[] = {{14, 20}, {28, 20}, {28, 6},  {44, 6},
                            {44, 20}, {60, 20}, {60, 6},  {76, 6}};
    painter.drawPolyline(wave, 8);
    painter.setPen(palette.color(QPalette::Text));
    painter.drawText(QRectF(0, 24, 90, 18), Qt::AlignCenter, text_);
  }

 private:
  QString text_;
};

}  // namespace

AHS_COMPONENT_VIEW("clock", ClockView)
