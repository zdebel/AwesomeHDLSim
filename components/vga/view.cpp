#include <QImage>
#include <QString>

#include "awesomehdlsim/component_view.h"

namespace {

class VgaView final : public ahs::ComponentView {
 public:
  explicit VgaView(const ahs::ParamValues& p) {
    const QString timing = QString::fromStdString(p.text("timing"));
    const QString visible = timing.section('@', 0, 0);
    const double zoom = p.text("zoom") == "full" ? 1.0 : p.text("zoom") == "half" ? 0.5 : 0.25;
    screen_ = QSizeF(visible.section('x', 0, 0).toInt() * zoom,
                     visible.section('x', 1, 1).toInt() * zoom);
  }
  QSizeF size() const override { return screen_ + QSizeF(12, 28); }
  void paint(QPainter& painter, const QPalette& palette,
             const ahs::ComponentState& state) override {
    const QRectF area(QPointF(6, 4), screen_);
    painter.fillRect(area, QColor(12, 12, 16));
    if (!image_.isNull()) {
      painter.save();
      painter.setRenderHint(QPainter::SmoothPixmapTransform);
      painter.drawImage(area, image_);
      painter.restore();
    }
    painter.setPen(palette.color(QPalette::PlaceholderText));
    QString text = QStringLiteral("no signal");
    if (state.size() > 1 && state[0] > 0)
      text = QStringLiteral("frame %1, %2 Hz").arg(state[0], 0, 'f', 0).arg(state[1], 0, 'f', 1);
    painter.drawText(QRectF(6, area.bottom() + 2, screen_.width(), 18), Qt::AlignCenter, text);
  }
  void set_frame(const ahs::ComponentFrame* frame) override {
    if (!frame) {
      image_ = {};
      return;
    }
    // A copy: the frame is not ours to keep.
    image_ = QImage(reinterpret_cast<const uchar*>(frame->pixels.data()),
                    static_cast<int>(frame->width), static_cast<int>(frame->height),
                    QImage::Format_ARGB32)
                 .copy();
  }

 private:
  QSizeF screen_;
  QImage image_;
};

}  // namespace

AHS_COMPONENT_VIEW("vga", VgaView)
