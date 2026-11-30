#include <algorithm>

#include "../common/look.h"
#include "awesomehdlsim/component_view.h"

namespace {

class MatrixView final : public ahs::ComponentView {
 public:
  explicit MatrixView(const ahs::ParamValues& p)
      : rows_(static_cast<int>(p.integer("rows"))),
        cols_(static_cast<int>(p.integer("cols"))),
        color_(ahs::look::named_color(p.text("color"))),
        pitch_(std::max(rows_, cols_) > 16 ? 10 : 18) {}
  QSizeF size() const override { return {20.0 + pitch_ * cols_, 20.0 + pitch_ * rows_}; }
  void paint(QPainter& painter, const QPalette&, const ahs::ComponentState& state) override {
    ahs::look::socket(painter, QRectF(QPointF(4, 4), size() - QSizeF(8, 8)), 8,
                      QColor(14, 14, 18));
    // Row 0 on top, column 0 on the left.
    for (int r = 0; r < rows_; ++r)
      for (int c = 0; c < cols_; ++c) {
        const auto i = static_cast<std::size_t>(r * cols_ + c);
        const double b = i < state.size() ? std::clamp(state[i], 0.0, 1.0) : 0.0;
        ahs::look::led(painter,
                       QPointF(10 + pitch_ * c + pitch_ / 2.0, 10 + pitch_ * r + pitch_ / 2.0),
                       pitch_ * 0.38, color_, b);
      }
  }

 private:
  const int rows_, cols_;
  const QColor color_;
  const int pitch_;
};

}  // namespace

AHS_COMPONENT_VIEW("led_matrix", MatrixView)
