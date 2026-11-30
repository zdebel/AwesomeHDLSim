#include "app/theme.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStyleFactory>

namespace ahs::gui {

namespace {

std::size_t current = 0;

QColor c(const char* name) { return QColor::fromString(QLatin1String(name)); }

QPalette palette_of(const Theme& t) {
  QPalette p;
  p.setColor(QPalette::Window, t.window);
  p.setColor(QPalette::WindowText, t.text);
  p.setColor(QPalette::Base, t.base);
  p.setColor(QPalette::AlternateBase, t.alternate);
  p.setColor(QPalette::Text, t.text);
  p.setColor(QPalette::Button, t.button);
  p.setColor(QPalette::ButtonText, t.text);
  p.setColor(QPalette::ToolTipBase, t.alternate);
  p.setColor(QPalette::ToolTipText, t.text);
  p.setColor(QPalette::PlaceholderText, t.dim);
  p.setColor(QPalette::Highlight, t.accent);
  p.setColor(QPalette::HighlightedText, t.accent_text);
  p.setColor(QPalette::Link, t.accent);
  p.setColor(QPalette::BrightText, t.high);
  p.setColor(QPalette::Light, t.button.lighter(130));
  p.setColor(QPalette::Midlight, t.button.lighter(115));
  p.setColor(QPalette::Mid, t.border);
  p.setColor(QPalette::Dark, t.window.darker(140));
  p.setColor(QPalette::Shadow, t.window.darker(200));
  for (const QPalette::ColorRole role :
       {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
    p.setColor(QPalette::Disabled, role, t.dim);
  return p;
}

QString style_sheet(const Theme& t) {
  QString s = QStringLiteral(R"(
QToolTip { color: @text; background: @alternate; border: 1px solid @border; padding: 4px; }
QMenuBar { background: @window; }
QMenuBar::item { padding: 4px 10px; border-radius: 4px; }
QMenuBar::item:selected { background: @button; }
QMenu { background: @alternate; border: 1px solid @border; padding: 4px; }
QMenu::item { padding: 5px 24px; border-radius: 4px; }
QMenu::item:selected { background: @accent; color: @accentText; }
QMenu::item:disabled { color: @dim; }
QToolBar { background: @window; border: none; border-bottom: 1px solid @border;
  padding: 4px; spacing: 4px; }
QToolBar::separator { width: 1px; background: @border; margin: 4px 6px; }
QToolButton { border: 1px solid transparent; border-radius: 7px; padding: 5px 9px; }
QToolButton:hover:enabled { background: @button; border-color: @border; }
QToolButton:pressed, QToolButton:checked { background: @accent; color: @accentText; }
QPushButton { background: @button; border: 1px solid @border; border-radius: 7px;
  padding: 5px 14px; }
QPushButton:hover:enabled { border-color: @accent; }
QPushButton:pressed { background: @accent; color: @accentText; }
QPushButton:disabled { color: @dim; }
QLineEdit, QComboBox { background: @base; border: 1px solid @border;
  border-radius: 6px; padding: 3px 6px; min-height: 18px; }
QLineEdit:focus, QComboBox:focus { border-color: @accent; }
QComboBox QAbstractItemView { background: @alternate; border: 1px solid @border;
  selection-background-color: @accent; selection-color: @accentText; }
QTabWidget::pane { border: 1px solid @border; border-radius: 6px; top: -1px; }
QTabBar::tab { background: transparent; color: @dim; padding: 7px 18px;
  border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: @text; border-bottom: 2px solid @accent; }
QTabBar::tab:hover:!selected { color: @text; }
QDockWidget::title { background: @window; padding: 6px 8px; border-bottom: 1px solid @border; }
QTreeView, QTableView, QListView, QPlainTextEdit { background: @base; border: 1px solid @border;
  border-radius: 6px; }
QListWidget::item { padding: 6px 8px; border-radius: 5px; margin: 1px 3px; }
QListWidget::item:hover { background: @button; }
QListWidget::item:selected { background: @accent; color: @accentText; }
QHeaderView::section { background: @alternate; color: @dim; border: none;
  border-right: 1px solid @border; border-bottom: 1px solid @border; padding: 4px 6px; }
QTableCornerButton::section { background: @alternate; border: none; }
QScrollBar:vertical { background: transparent; width: 12px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 0; }
QScrollBar::handle { background: @border; border-radius: 4px; margin: 2px;
  min-height: 28px; min-width: 28px; }
QScrollBar::handle:hover { background: @dim; }
QScrollBar::add-line, QScrollBar::sub-line, QScrollBar::add-page, QScrollBar::sub-page {
  background: none; border: none; width: 0; height: 0; }
QStatusBar { background: @window; border-top: 1px solid @border; color: @dim; }
QStatusBar QLabel { padding: 0 8px; }
QSplitter::handle, QMainWindow::separator { background: @window; width: 5px; height: 5px; }
QMainWindow::separator:hover { background: @accent; }
)");
  const std::pair<const char*, QColor> names[] = {
      // Longer names first: "@accent" is the start of "@accentText".
      {"@accentText", t.accent_text}, {"@accent", t.accent}, {"@alternate", t.alternate},
      {"@window", t.window},          {"@base", t.base},     {"@button", t.button},
      {"@border", t.border},          {"@text", t.text},     {"@dim", t.dim}};
  for (const auto& [name, color] : names) s.replace(QLatin1String(name), color.name());
  return s;
}

}  // namespace

const std::vector<Theme>& themes() {
  static const std::vector<Theme> list = {
      {"midnight", "Midnight (dark blue)",
       c("#151925"), c("#0f121b"), c("#1b2030"), c("#252b3d"), c("#e4e8f4"), c("#7f89a6"),
       c("#5b8cff"), c("#ffffff"), c("#323a52"),
       c("#10131d"), c("#2a3147"), c("#1e2435"), c("#232d4d"),
       c("#37e58a"), c("#46547a"), c("#4fc3f7")},
      {"graphite", "Graphite (dark gray)",
       c("#222222"), c("#1a1a1a"), c("#282828"), c("#333333"), c("#e6e6e6"), c("#8c8c8c"),
       c("#ff9f43"), c("#14100a"), c("#444444"),
       c("#181818"), c("#2e2e2e"), c("#292929"), c("#333029"),
       c("#7ee081"), c("#5a5a5a"), c("#ffb866")},
      {"circuit", "Circuit board (green)",
       c("#0e2018"), c("#0a1711"), c("#122a1f"), c("#1a3a2a"), c("#e6f4ea"), c("#7fa890"),
       c("#e8b339"), c("#1b1403"), c("#2b5540"),
       c("#0d3b26"), c("#1d5c3d"), c("#14291f"), c("#101512"),
       c("#ffd84d"), c("#2f7d55"), c("#f4a64a")},
      {"neon", "Neon",
       c("#150d24"), c("#0e0819"), c("#1d1233"), c("#2a1a47"), c("#f3eaff"), c("#9a82c4"),
       c("#ff3dbb"), c("#ffffff"), c("#43296e"),
       c("#0d0718"), c("#2b1a4d"), c("#1b1030"), c("#27104a"),
       c("#2dfdd1"), c("#5b3d93"), c("#ffd23f")},
      {"light", "Light",
       c("#eef1f6"), c("#ffffff"), c("#f4f6fa"), c("#e2e7f0"), c("#1d2433"), c("#6b7488"),
       c("#2f6fed"), c("#ffffff"), c("#c6cedd"),
       c("#f8f9fc"), c("#d3d9e6"), c("#ffffff"), c("#e8eefc"),
       c("#13a35b"), c("#8c9ab8"), c("#1976d2")},
  };
  return list;
}

const Theme& theme() { return themes()[current]; }

void apply_theme(const QString& id) {
  current = 0;
  for (std::size_t i = 0; i < themes().size(); ++i)
    if (themes()[i].id == id) current = i;
  // Fusion follows the palette everywhere, which native styles do not.
  QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
  QApplication::setPalette(palette_of(theme()));
  qApp->setStyleSheet(style_sheet(theme()));
}

QIcon glyph_icon(Glyph glyph) {
  const Theme& t = theme();
  auto draw = [&](const QColor& color) {
    QPixmap pixmap(48, 48);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2, 2);  // drawn in 24 x 24
    const QPen line(color, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    auto triangle = [&](double x, double width) {
      p.drawPolygon(QPolygonF({{x, 5}, {x + width, 12}, {x, 19}}));
    };
    switch (glyph) {
      case Glyph::Run:
        triangle(7, 12);
        break;
      case Glyph::Pause:
        p.drawRoundedRect(QRectF(6, 5, 4.5, 14), 1.5, 1.5);
        p.drawRoundedRect(QRectF(13.5, 5, 4.5, 14), 1.5, 1.5);
        break;
      case Glyph::Step:
        triangle(5, 10);
        p.drawRoundedRect(QRectF(16, 5, 3.5, 14), 1.2, 1.2);
        break;
      case Glyph::Reset: {
        p.setPen(line);
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(5, 5, 14, 14), 120 * 16, -300 * 16);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPolygon(QPolygonF({{3.5, 4}, {11, 4.5}, {6, 11}}));
        break;
      }
      case Glyph::Build: {  // a hammer
        p.save();
        p.translate(12, 12);
        p.rotate(45);
        p.drawRoundedRect(QRectF(-1.8, -4, 3.6, 14), 1.5, 1.5);
        p.drawRoundedRect(QRectF(-7, -9, 14, 6), 1.5, 1.5);
        p.restore();
        break;
      }
      case Glyph::Cancel:
        p.setPen(line);
        p.drawLine(QPointF(7, 7), QPointF(17, 17));
        p.drawLine(QPointF(17, 7), QPointF(7, 17));
        break;
      case Glyph::Open: {
        p.setPen(line);
        p.setBrush(Qt::NoBrush);
        QPainterPath folder;
        folder.addPolygon(QPolygonF(
            {{4, 6}, {10, 6}, {12, 8.5}, {20, 8.5}, {20, 18}, {4, 18}, {4, 6}}));
        p.drawPath(folder);
        break;
      }
      case Glyph::Save:
        p.setPen(line);
        p.setBrush(Qt::NoBrush);
        p.drawLine(QPointF(12, 4), QPointF(12, 14));
        p.drawPolyline(QPolygonF({{7.5, 10}, {12, 14.5}, {16.5, 10}}));
        p.drawPolyline(QPolygonF({{5, 16}, {5, 19}, {19, 19}, {19, 16}}));
        break;
      case Glyph::Connect:  // a lightning bolt
        p.drawPolygon(
            QPolygonF({{14, 2}, {5, 14}, {11, 14}, {10, 22}, {19, 10}, {13, 10}}));
        break;
    }
    p.end();
    return pixmap;
  };
  const QColor color = glyph == Glyph::Run       ? t.high
                       : glyph == Glyph::Connect ? t.accent
                                                 : t.text;
  QIcon icon;
  icon.addPixmap(draw(color), QIcon::Normal);
  icon.addPixmap(draw(t.dim.darker(t.dark() ? 135 : 80)), QIcon::Disabled);
  return icon;
}

}  // namespace ahs::gui
