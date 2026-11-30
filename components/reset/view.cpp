#include <QString>

#include "awesomehdlsim/component_view.h"

namespace {

class ResetView final : public ahs::ComponentView {
 public:
  explicit ResetView(const ahs::ParamValues& p) : active_low_(p.boolean("active_low")) {}
  QSizeF size() const override { return {90, 34}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const bool active = !state.empty() && (state[0] != 0) != active_low_;
    painter.setPen(palette.color(QPalette::Text));
    painter.setBrush(active ? QColor(220, 140, 30) : palette.color(QPalette::Button));
    painter.drawRoundedRect(QRectF(10, 6, 70, 22), 4, 4);
    painter.drawText(QRectF(10, 6, 70, 22), Qt::AlignCenter, QStringLiteral("RESET"));
  }

 private:
  const bool active_low_;
};

}  // namespace

AHS_COMPONENT_VIEW("reset", ResetView)
