#include <QString>

#include "../common/look.h"
#include "awesomehdlsim/component_view.h"

namespace {

class ResetView final : public ahs::ComponentView {
 public:
  explicit ResetView(const ahs::ParamValues& p) : active_low_(p.boolean("active_low")) {}
  QSizeF size() const override { return {92, 36}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const bool active = !state.empty() && (state[0] != 0) != active_low_;
    const QColor amber(240, 160, 40);
    const QRectF key(10, 6, 72, 24);
    if (active) ahs::look::glow(painter, key.center(), 46, amber, 1);
    ahs::look::raised(painter, key, 12, active ? amber : palette.color(QPalette::Button));
    painter.save();
    painter.setPen(active ? QColor(30, 18, 0) : palette.color(QPalette::PlaceholderText));
    painter.drawText(key, Qt::AlignCenter, QStringLiteral("RESET"));
    painter.restore();
  }

 private:
  const bool active_low_;
};

}  // namespace

AHS_COMPONENT_VIEW("reset", ResetView)
