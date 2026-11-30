#include "../common/look.h"
#include "awesomehdlsim/component_view.h"

namespace {

class SwitchView final : public ahs::ComponentView {
 public:
  explicit SwitchView(const ahs::ParamValues& p) : initial_(p.boolean("on")) {}
  QSizeF size() const override { return {72, 40}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const bool on = state.empty() ? initial_ : state[0] != 0;
    const QColor lit(50, 220, 120);
    if (on) ahs::look::glow(painter, kTrack.center(), 36, lit, 0.8);
    ahs::look::socket(painter, kTrack, 14,
                      on ? lit.darker(135) : palette.color(QPalette::Window).darker(135));
    const double x = on ? kTrack.right() - 14 : kTrack.left() + 14;
    ahs::look::raised(painter, QRectF(x - 12, 8, 24, 24), 12, QColor(214, 218, 228));
  }
  bool press(const QPointF& at, const ahs::ComponentState&,
             ahs::ComponentViewContext& context) override {
    if (!kTrack.contains(at)) return false;
    context.send({"toggle", 0});
    return true;
  }

 private:
  static constexpr QRectF kTrack{10, 6, 52, 28};
  const bool initial_;
};

}  // namespace

AHS_COMPONENT_VIEW("switch", SwitchView)
