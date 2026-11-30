#include <QString>
#include <algorithm>

#include "../common/look.h"
#include "awesomehdlsim/component_view.h"

namespace {

class SliderView final : public ahs::ComponentView {
 public:
  explicit SliderView(const ahs::ParamValues& p)
      : width_(static_cast<int>(p.integer("width"))),
        initial_(static_cast<double>(p.integer("value"))) {}
  QSizeF size() const override { return {180, 52}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const double most = static_cast<double>((std::uint64_t{1} << width_) - 1);
    const double value = state.size() > 1 ? state[0] : std::min(initial_, most);
    const double at = state.size() > 1 ? state[1] : value / most;
    const double x = kLeft + at * (kRight - kLeft);
    const QColor accent = palette.color(QPalette::Highlight);
    ahs::look::socket(painter, QRectF(kLeft - 4, 13, kRight - kLeft + 8, 8), 4,
                      palette.color(QPalette::Window).darker(135));
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    painter.drawRoundedRect(QRectF(kLeft - 3, 14, x - kLeft + 3, 6), 3, 3);
    painter.restore();
    ahs::look::glow(painter, QPointF(x, 17), 22, accent, 0.6);
    ahs::look::raised(painter, QRectF(x - 8, 6, 16, 22), 5, QColor(214, 218, 228));
    painter.save();
    painter.setPen(palette.color(QPalette::Text));
    painter.drawText(QRectF(0, 31, 180, 18), Qt::AlignCenter,
                     QStringLiteral("%1  (0x%2)")
                         .arg(value, 0, 'f', 0)
                         .arg(static_cast<qulonglong>(value), (width_ + 3) / 4, 16,
                              QLatin1Char('0')));
    painter.restore();
  }
  bool press(const QPointF& at, const ahs::ComponentState&,
             ahs::ComponentViewContext& context) override {
    if (at.y() < 2 || at.y() > 32 || at.x() < kLeft - 10 || at.x() > kRight + 10) return false;
    drag(at, context);
    return true;
  }
  void drag(const QPointF& at, ahs::ComponentViewContext& context) override {
    context.send({"set", std::clamp((at.x() - kLeft) / (kRight - kLeft), 0.0, 1.0)});
  }

 private:
  static constexpr double kLeft = 16, kRight = 164;
  const int width_;
  const double initial_;
};

}  // namespace

AHS_COMPONENT_VIEW("slider", SliderView)
