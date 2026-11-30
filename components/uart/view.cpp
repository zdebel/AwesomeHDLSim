#include <QString>

#include "awesomehdlsim/component_view.h"

namespace {

class UartView final : public ahs::ComponentView {
 public:
  explicit UartView(const ahs::ParamValues& p)
      : format_(QStringLiteral("%1 %2%3%4")
                    .arg(p.real("baud"), 0, 'f', 0)
                    .arg(p.integer("data_bits"))
                    .arg(QString::fromStdString(p.text("parity")).left(1).toUpper())
                    .arg(p.integer("stop_bits"))) {}
  QSizeF size() const override { return {130, 42}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    painter.setPen(palette.color(QPalette::Text));
    painter.drawText(QRectF(4, 2, 122, 18), Qt::AlignCenter, format_);
    painter.setPen(palette.color(QPalette::PlaceholderText));
    if (state.size() > 2)
      painter.drawText(QRectF(4, 20, 122, 18), Qt::AlignCenter,
                       QStringLiteral("in %1  out %2")
                           .arg(state[0], 0, 'f', 0)
                           .arg(state[1], 0, 'f', 0));
  }

 private:
  const QString format_;
};

}  // namespace

AHS_COMPONENT_VIEW("uart", UartView)
