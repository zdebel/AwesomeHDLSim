#include <QString>
#include <algorithm>

#include "../common/look.h"
#include "awesomehdlsim/component_view.h"

namespace {

class DipView final : public ahs::ComponentView {
 public:
  explicit DipView(const ahs::ParamValues& p)
      : count_(static_cast<int>(p.integer("count"))),
        initial_(static_cast<std::uint64_t>(p.integer("value"))) {}
  QSizeF size() const override {
    return {16.0 + kPitch * std::min(count_, kRow), 4.0 + kHeight * rows()};
  }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const QColor lit(50, 220, 120);
    painter.save();
    QFont small = painter.font();
    small.setPixelSize(9);
    painter.setFont(small);
    for (int bit = 0; bit < count_; ++bit) {
      const bool on = bit < static_cast<int>(state.size())
                          ? state[static_cast<std::size_t>(bit)] != 0
                          : (initial_ >> bit & 1) != 0;
      const QRectF slot = this->slot(bit);
      if (on) ahs::look::glow(painter, slot.center(), 24, lit, 0.7);
      ahs::look::socket(painter, slot, 5,
                        on ? lit.darker(160) : palette.color(QPalette::Window).darker(135));
      ahs::look::raised(
          painter, QRectF(slot.left() + 2, on ? slot.top() + 2 : slot.bottom() - 17, 14, 15), 3,
          on ? QColor(235, 240, 248) : QColor(150, 156, 170));
      painter.setPen(palette.color(QPalette::PlaceholderText));
      painter.drawText(QRectF(slot.left() - 3, slot.bottom() + 1, kPitch + 2, 12),
                       Qt::AlignCenter, QString::number(bit));
    }
    painter.restore();
  }
  bool press(const QPointF& at, const ahs::ComponentState&,
             ahs::ComponentViewContext& context) override {
    for (int bit = 0; bit < count_; ++bit)
      if (slot(bit).adjusted(-2, -2, 2, 2).contains(at)) {
        context.send({"toggle", static_cast<double>(bit)});
        return true;
      }
    return false;
  }

 private:
  static constexpr int kRow = 16, kPitch = 24, kHeight = 54;
  int rows() const { return (count_ + kRow - 1) / kRow; }
  QRectF slot(int bit) const {
    const int position = count_ - 1 - bit;
    return QRectF(11 + kPitch * (position % kRow), 5 + kHeight * (position / kRow), 18, 36);
  }
  const int count_;
  const std::uint64_t initial_;
};

}  // namespace

AHS_COMPONENT_VIEW("dip", DipView)
