#include "memview/terminal_panel.h"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollBar>
#include <QVBoxLayout>

#include "app/qt_util.h"

namespace ahs::gui {

namespace {
constexpr int kKept = 200'000;  // characters per terminal
}

TerminalPanel::TerminalPanel(SimulationController& simulation, QWidget* parent)
    : QWidget(parent), simulation_(simulation), component_(new QComboBox),
      ending_(new QComboBox), output_(new QPlainTextEdit), input_(new QLineEdit),
      send_(new QPushButton(tr("Send"))) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  output_->setReadOnly(true);
  output_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  layout->addWidget(output_, 1);
  auto* row = new QHBoxLayout;
  component_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  input_->setPlaceholderText(tr("Text to send to the design"));
  ending_->addItem(tr("no line end"), QString());
  ending_->addItem(QStringLiteral("LF"), QStringLiteral("\n"));
  ending_->addItem(QStringLiteral("CR"), QStringLiteral("\r"));
  ending_->addItem(QStringLiteral("CR+LF"), QStringLiteral("\r\n"));
  ending_->setCurrentIndex(1);
  auto* clear_button = new QPushButton(tr("Clear"));
  row->addWidget(component_);
  row->addWidget(input_, 1);
  row->addWidget(ending_);
  row->addWidget(send_);
  row->addWidget(clear_button);
  layout->addLayout(row);

  connect(component_, &QComboBox::currentTextChanged, this, [this] { show_current(); });
  connect(input_, &QLineEdit::returnPressed, this, [this] { send(); });
  connect(send_, &QPushButton::clicked, this, [this] { send(); });
  connect(clear_button, &QPushButton::clicked, this, [this] {
    texts_.remove(component_->currentText());
    show_current();
  });
  connect(&simulation_, &SimulationController::loaded_changed, this,
          [this] { list_components(); });
  connect(&simulation_, &SimulationController::design_message, this,
          [this](const Message& m) { receive(m); });
  list_components();
}

void TerminalPanel::clear() {
  texts_.clear();
  show_current();
}

// The terminals of the board; the texts of earlier sessions are kept.
void TerminalPanel::list_components() {
  const QString chosen = component_->currentText();
  component_->clear();
  if (simulation_.loaded())
    for (const Board::ComponentInfo& c : simulation_.runner().components())
      if (c.type == "uart") component_->addItem(qs(c.id));
  const int at = component_->findText(chosen);
  if (at >= 0) component_->setCurrentIndex(at);
  input_->setEnabled(component_->count() > 0);
  send_->setEnabled(component_->count() > 0);
  show_current();
}

void TerminalPanel::receive(const Message& m) {
  if (!m.from_component) return;
  const QString id = qs(m.instance);
  QString added = QString::fromUtf8(m.text.data(), static_cast<qsizetype>(m.text.size()));
  added.remove(QLatin1Char('\r'));
  added.replace(QChar(0), QChar(0x2400));
  if (component_->findText(id) < 0) component_->addItem(id);
  QString& text = texts_[id];
  text += added;
  if (text.size() > kKept) {
    text.remove(0, text.size() - kKept / 2);
    if (component_->currentText() == id) show_current();
    return;
  }
  if (component_->currentText() != id) return;
  QScrollBar* bar = output_->verticalScrollBar();
  const bool follow = bar->value() == bar->maximum();
  QTextCursor end(output_->document());
  end.movePosition(QTextCursor::End);
  end.insertText(added);
  if (follow) bar->setValue(bar->maximum());
}

void TerminalPanel::show_current() {
  output_->setPlainText(texts_.value(component_->currentText()));
  output_->verticalScrollBar()->setValue(output_->verticalScrollBar()->maximum());
}

void TerminalPanel::send() {
  if (component_->currentText().isEmpty()) return;
  const QString text = input_->text() + ending_->currentData().toString();
  if (text.isEmpty()) return;
  simulation_.command_component(component_->currentText(),
                                {"send", 0, text.toStdString()});
  input_->clear();
}

}  // namespace ahs::gui
