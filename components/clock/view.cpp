#include <QString>

#include "../common/look.h"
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
  QSizeF size() const override { return {100, 56}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const bool high = !state.empty() && state[0] != 0;
    const QColor lit(55, 230, 140);
    ahs::look::socket(painter, QRectF(6, 4, 66, 30), 5,
                      palette.color(QPalette::Window).darker(135));
    painter.save();
    painter.setPen(QPen(high ? lit : palette.color(QPalette::PlaceholderText), 2.2,
                        Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF wave[] = {{12, 27}, {23, 27}, {23, 11}, {38, 11},
                            {38, 27}, {52, 27}, {52, 11}, {66, 11}};
    painter.drawPolyline(wave, 8);
    painter.setPen(palette.color(QPalette::Text));
    painter.drawText(QRectF(0, 37, 100, 18), Qt::AlignCenter, text_);
    painter.restore();
    // Follows the level: at slow clocks it blinks.
    ahs::look::led(painter, QPointF(86, 19), 6.5, lit, high ? 1 : 0);
  }

 private:
  QString text_;
};

}  // namespace

AHS_COMPONENT_VIEW("clock", ClockView)
