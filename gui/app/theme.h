// The colors of the application. Widgets follow the palette; what is drawn by
// hand (board, schematic) takes further colors from the current theme.
#pragma once
#include <QColor>
#include <QIcon>
#include <QPalette>
#include <QString>
#include <vector>

namespace ahs::gui {

struct Theme {
  QString id;
  QString name;
  // The widgets.
  QColor window, base, alternate, button, text, dim, accent, accent_text, border;
  // The board and the schematic.
  QColor canvas, grid, block, chip;
  // Signals: a single bit at 1 and at 0, and a bus.
  QColor high, low, bus;

  bool dark() const { return base.lightness() < 128; }
};

// The themes to choose from; the first is the default.
const std::vector<Theme>& themes();
// The one applied last, at the start the default.
const Theme& theme();
// Styles the whole application. An unknown id chooses the default.
void apply_theme(const QString& id);

enum class Glyph { Open, Save, Build, Cancel, Run, Pause, Step, Reset, Connect };
// A toolbar icon drawn in the colors of the current theme.
QIcon glyph_icon(Glyph glyph);

}  // namespace ahs::gui
