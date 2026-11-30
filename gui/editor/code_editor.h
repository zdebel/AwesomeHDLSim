// A source file in a text editor with line numbers and syntax highlighting.
#pragma once
#include <QPlainTextEdit>
#include <QString>

namespace KSyntaxHighlighting {
class SyntaxHighlighter;
}

namespace ahs::gui {

class CodeEditor : public QPlainTextEdit {
  Q_OBJECT
 public:
  explicit CodeEditor(QWidget* parent = nullptr);

  // On failure returns false and says why in `error`. A file that is not valid
  // UTF-8 is shown read-only, so that saving cannot damage it.
  bool load(const QString& path, QString& error);
  // Keeps the line ending style the file had.
  bool save(QString& error);
  const QString& path() const { return path_; }
  // Puts the cursor on a 1-based line and column; 0 means unknown.
  void go_to(int line, int column = 0);

  int line_number_width() const;
  void paint_line_numbers(QPaintEvent* event);

 protected:
  void resizeEvent(QResizeEvent* event) override;
  void changeEvent(QEvent* event) override;

 private:
  void update_margin();
  void apply_colors();
  void highlight_current_line();

  QString path_;
  bool crlf_ = false;
  QWidget* numbers_;
  KSyntaxHighlighting::SyntaxHighlighter* highlighter_ = nullptr;
};

}  // namespace ahs::gui
