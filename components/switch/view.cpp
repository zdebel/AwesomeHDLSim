#include "awesomehdlsim/component_view.h"

namespace {

class SwitchView final : public ahs::ComponentView {
 public:
  explicit SwitchView(const ahs::ParamValues& p) : initial_(p.boolean("on")) {}
  QSizeF size() const override { return {64, 34}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const bool on = state.empty() ? initial_ : state[0] != 0;
    painter.setPen(palette.color(QPalette::Text));
    painter.setBrush(on ? QColor(30, 150, 70) : palette.color(QPalette::Mid));
    painter.drawRoundedRect(kTrack, 11, 11);
    painter.setBrush(palette.color(QPalette::Base));
    painter.drawEllipse(QPointF(on ? kTrack.right() - 11 : kTrack.left() + 11, 17), 9, 9);
  }
  bool press(const QPointF& at, const ahs::ComponentState&,
             ahs::ComponentViewContext& context) override {
    if (!kTrack.contains(at)) return false;
    context.send({"toggle", 0});
    return true;
  }

 private:
  static constexpr QRectF kTrack{10, 6, 44, 22};
  const bool initial_;
};

}  // namespace

AHS_COMPONENT_VIEW("switch", SwitchView)
