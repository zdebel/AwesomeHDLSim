#include "../common/look.h"
#include "awesomehdlsim/component_view.h"

namespace {

class ButtonView final : public ahs::ComponentView {
 public:
  explicit ButtonView(const ahs::ParamValues&) {}
  QSizeF size() const override { return {64, 56}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const bool down = held_ || (!state.empty() && state[0] != 0);
    ahs::look::raised(painter, QRectF(8, 4, 48, 48), 10, palette.color(QPalette::Button));
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 90));
    painter.drawEllipse(kCenter, 19, 19);
    const QColor red(232, 56, 66);
    if (down) ahs::look::glow(painter, kCenter, 30, red, 1);
    // The cap stands out until it is pushed in.
    const QPointF cap = kCenter - QPointF(0, down ? 0 : 2.5);
    if (!down) {
      painter.setBrush(red.darker(210));
      painter.drawEllipse(kCenter, 16, 16);
    }
    QRadialGradient shade(cap - QPointF(5, 6), 22);
    shade.setColorAt(0, down ? red : red.lighter(145));
    shade.setColorAt(1, down ? red.darker(160) : red.darker(115));
    painter.setBrush(shade);
    painter.drawEllipse(cap, down ? 15 : 16, down ? 15 : 16);
    painter.restore();
  }
  bool press(const QPointF& at, const ahs::ComponentState&,
             ahs::ComponentViewContext& context) override {
    const QPointF d = at - kCenter;
    if (QPointF::dotProduct(d, d) > 20 * 20) return false;  // the rim drags the block
    held_ = true;
    context.send({"press", 1});
    return true;
  }
  void release(ahs::ComponentViewContext& context) override {
    held_ = false;
    context.send({"press", 0});
  }

 private:
  static constexpr QPointF kCenter{32, 28};
  bool held_ = false;
};

}  // namespace

AHS_COMPONENT_VIEW("button", ButtonView)
