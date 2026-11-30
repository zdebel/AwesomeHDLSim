#include <QFileInfo>
#include <QString>

#include "awesomehdlsim/component_view.h"

namespace {

class RomView final : public ahs::ComponentView {
 public:
  explicit RomView(const ahs::ParamValues& p)
      : file_(QFileInfo(QString::fromStdString(p.text("file"))).fileName()),
        target_(QString::fromStdString(p.text("memory"))) {}
  QSizeF size() const override { return {150, 42}; }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    painter.setPen(palette.color(QPalette::Text));
    painter.drawText(QRectF(4, 2, 142, 18), Qt::AlignCenter, file_);
    painter.setPen(palette.color(QPalette::PlaceholderText));
    const QString below = !target_.isEmpty() ? QStringLiteral("fills ") + target_
                          : state.size() > 1
                              ? QStringLiteral("address %1").arg(state[1], 0, 'f', 0)
                              : QString();
    painter.drawText(QRectF(4, 20, 142, 18), Qt::AlignCenter, below);
  }

 private:
  const QString file_, target_;
};

}  // namespace

AHS_COMPONENT_VIEW("rom", RomView)
