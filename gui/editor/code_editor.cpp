#include "editor/code_editor.h"

#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/SyntaxHighlighter>
#include <KSyntaxHighlighting/Theme>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QPainter>
#include <QSaveFile>
#include <QStringDecoder>
#include <QTextBlock>

namespace ahs::gui {

namespace {

class LineNumbers : public QWidget {
 public:
  explicit LineNumbers(CodeEditor* editor) : QWidget(editor), editor_(editor) {}
  QSize sizeHint() const override { return {editor_->line_number_width(), 0}; }

 protected:
  void paintEvent(QPaintEvent* event) override { editor_->paint_line_numbers(event); }

 private:
  CodeEditor* editor_;
};

KSyntaxHighlighting::Repository& repository() {
  static KSyntaxHighlighting::Repository instance;
  return instance;
}

}  // namespace

CodeEditor::CodeEditor(QWidget* parent) : QPlainTextEdit(parent), numbers_(new LineNumbers(this)) {
  setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  setLineWrapMode(QPlainTextEdit::NoWrap);
  setTabStopDistance(4 * fontMetrics().horizontalAdvance(QLatin1Char(' ')));
  connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { update_margin(); });
  connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
    if (dy)
      numbers_->scroll(0, dy);
    else
      numbers_->update(0, rect.y(), numbers_->width(), rect.height());
  });
  connect(this, &QPlainTextEdit::cursorPositionChanged, this,
          [this] { highlight_current_line(); });
  update_margin();
  highlight_current_line();
}

bool CodeEditor::load(const QString& path, QString& error) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    error = file.errorString();
    return false;
  }
  const QByteArray bytes = file.readAll();
  QStringDecoder decoder(QStringDecoder::Utf8);
  QString text = decoder.decode(bytes);
  const bool binary = decoder.hasError();
  crlf_ = text.contains(QLatin1String("\r\n"));
  text.replace(QLatin1String("\r\n"), QLatin1String("\n"));

  path_ = path;
  delete highlighter_;
  highlighter_ = new KSyntaxHighlighting::SyntaxHighlighter(document());
  apply_colors();
  QString name = QFileInfo(path).fileName();
  // The project file is JSON with comments.
  if (name.endsWith(QLatin1String(".ahs.json"))) name = QStringLiteral("project.json");
  highlighter_->setDefinition(repository().definitionForFileName(name));

  setPlainText(text);
  setReadOnly(binary);
  document()->setModified(false);
  if (binary) error = tr("The file is not valid UTF-8; it is shown read-only.");
  return true;
}

void CodeEditor::apply_colors() {
  if (!highlighter_) return;
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  highlighter_->setTheme(repository().defaultTheme(
      dark ? KSyntaxHighlighting::Repository::DarkTheme
           : KSyntaxHighlighting::Repository::LightTheme));
  highlighter_->rehighlight();
}

void CodeEditor::changeEvent(QEvent* event) {
  QPlainTextEdit::changeEvent(event);
  if (event->type() != QEvent::PaletteChange) return;
  apply_colors();
  highlight_current_line();
}

bool CodeEditor::save(QString& error) {
  if (isReadOnly()) {
    error = tr("The file is read-only.");
    return false;
  }
  QString text = toPlainText();
  if (crlf_) text.replace(QLatin1Char('\n'), QLatin1String("\r\n"));
  // Replaces the file only when it has been written completely.
  QSaveFile file(path_);
  if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0 || !file.commit()) {
    error = file.errorString();
    return false;
  }
  document()->setModified(false);
  return true;
}

void CodeEditor::go_to(int line, int column) {
  if (line > 0) {
    const QTextBlock block =
        document()->findBlockByNumber(std::min(line, document()->blockCount()) - 1);
    QTextCursor cursor(block);
    if (column > 1)
      cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor,
                          std::min<int>(column - 1, block.length() - 1));
    setTextCursor(cursor);
    centerCursor();
  }
  setFocus();
}

int CodeEditor::line_number_width() const {
  int digits = 1;
  for (int n = std::max(1, blockCount()); n >= 10; n /= 10) ++digits;
  return 10 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * std::max(digits, 3);
}

void CodeEditor::update_margin() { setViewportMargins(line_number_width(), 0, 0, 0); }

void CodeEditor::resizeEvent(QResizeEvent* event) {
  QPlainTextEdit::resizeEvent(event);
  const QRect area = contentsRect();
  numbers_->setGeometry(area.left(), area.top(), line_number_width(), area.height());
}

void CodeEditor::highlight_current_line() {
  QTextEdit::ExtraSelection line;
  QColor color = palette().color(QPalette::Highlight);
  color.setAlpha(35);
  line.format.setBackground(color);
  line.format.setProperty(QTextFormat::FullWidthSelection, true);
  line.cursor = textCursor();
  line.cursor.clearSelection();
  setExtraSelections({line});
}

void CodeEditor::paint_line_numbers(QPaintEvent* event) {
  QPainter painter(numbers_);
  painter.fillRect(event->rect(), palette().color(QPalette::AlternateBase));
  painter.setPen(palette().color(QPalette::PlaceholderText));
  QTextBlock block = firstVisibleBlock();
  int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
  while (block.isValid() && top <= event->rect().bottom()) {
    const int height = qRound(blockBoundingRect(block).height());
    if (block.isVisible() && top + height >= event->rect().top())
      painter.drawText(0, top, numbers_->width() - 5, height, Qt::AlignRight,
                       QString::number(block.blockNumber() + 1));
    block = block.next();
    top += height;
  }
}

}  // namespace ahs::gui
