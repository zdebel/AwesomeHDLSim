#include "awesomehdlsim/component_view.h"

namespace {

class ButtonView final : public ahs::ComponentView {
 public:
  explicit ButtonView(const ahs::ParamValues&) {}
  QSizeF size() const override { return {64, 56}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const bool down = held_ || (!state.empty() && state[0] != 0);
    painter.setPen(palette.color(QPalette::Text));
    painter.setBrush(palette.color(QPalette::Button));
    painter.drawRoundedRect(QRectF(10, 6, 44, 44), 6, 6);
    painter.setBrush(down ? QColor(150, 30, 30) : QColor(220, 60, 50));
    painter.drawEllipse(QPointF(32, 28), down ? 13 : 16, down ? 13 : 16);
  }
  bool press(const QPointF& at, const ahs::ComponentState&,
             ahs::ComponentViewContext& context) override {
    const QPointF d = at - QPointF(32, 28);
    if (QPointF::dotProduct(d, d) > 17 * 17) return false;  // the rim drags the block
    held_ = true;
    context.send({"press", 1});
    return true;
  }
  void release(ahs::ComponentViewContext& context) override {
    held_ = false;
    context.send({"press", 0});
  }

 private:
  bool held_ = false;
};

}  // namespace

AHS_COMPONENT_VIEW("button", ButtonView)
