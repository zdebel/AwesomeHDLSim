// Drawing shared by the component views, so that they look like parts of one
// board.
#pragma once
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

namespace ahs::look {

inline QColor mixed(const QColor& a, const QColor& b, double share) {
  auto mix = [share](int x, int y) { return static_cast<int>(x + (y - x) * share); };
  return {mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue())};
}

inline QColor named_color(const std::string& name) {
  return name == "green"    ? QColor(50, 240, 110)
         : name == "yellow" ? QColor(255, 214, 40)
         : name == "blue"   ? QColor(70, 160, 255)
         : name == "white"  ? QColor(240, 245, 255)
                            : QColor(255, 60, 55);
}

// A soft halo around a light of brightness 0 to 1.
inline void glow(QPainter& painter, const QPointF& at, double radius, QColor color,
                 double brightness) {
  if (brightness <= 0) return;
  QRadialGradient halo(at, radius);
  color.setAlphaF(static_cast<float>(0.55 * brightness));
  halo.setColorAt(0, color);
  color.setAlphaF(0);
  halo.setColorAt(1, color);
  painter.save();
  painter.setPen(Qt::NoPen);
  painter.setBrush(halo);
  painter.drawEllipse(at, radius, radius);
  painter.restore();
}

// A domed lamp.
inline void led(QPainter& painter, const QPointF& at, double radius, const QColor& color,
                double brightness) {
  glow(painter, at, radius * 2.1, color, brightness);
  const QColor unlit = mixed(QColor(34, 36, 42), color, 0.14);
  // Dim levels are lifted: perceived brightness is not linear.
  const double seen = brightness > 0 ? 0.25 + 0.75 * brightness : 0;
  const QColor body = mixed(unlit, color, seen);
  QRadialGradient shade(at - QPointF(radius * 0.3, radius * 0.35), radius * 1.35);
  shade.setColorAt(0, mixed(body, QColor(255, 255, 255), 0.2 + 0.5 * seen));
  shade.setColorAt(0.55, body);
  shade.setColorAt(1, body.darker(150));
  painter.save();
  painter.setBrush(shade);
  painter.setPen(QPen(QColor(8, 9, 12), 1));
  painter.drawEllipse(at, radius, radius);
  painter.restore();
}

// A raised, shaded rounded rectangle: keys, knobs and sliders.
inline void raised(QPainter& painter, const QRectF& area, double corner, const QColor& color) {
  QLinearGradient shade(area.topLeft(), area.bottomLeft());
  shade.setColorAt(0, color.lighter(128));
  shade.setColorAt(1, color.darker(122));
  painter.save();
  painter.setBrush(shade);
  painter.setPen(QPen(color.darker(190), 1));
  painter.drawRoundedRect(area, corner, corner);
  painter.restore();
}

// A recess that something moves in.
inline void socket(QPainter& painter, const QRectF& area, double corner, const QColor& color) {
  painter.save();
  painter.setBrush(color);
  painter.setPen(QPen(QColor(0, 0, 0, 120), 1.2));
  painter.drawRoundedRect(area, corner, corner);
  painter.restore();
}

}  // namespace ahs::look
