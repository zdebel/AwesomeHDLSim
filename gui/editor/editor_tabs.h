// The open source files.
#pragma once
#include <QStringList>
#include <QTabWidget>
#include <functional>
#include <vector>

#include "editor/code_editor.h"

namespace ahs::gui {

enum class SaveAnswer { Save, Discard, Cancel };

class EditorTabs : public QTabWidget {
  Q_OBJECT
 public:
  explicit EditorTabs(QWidget* parent = nullptr);

  // Asked before unsaved changes would be lost. Defaults to a message box.
  std::function<SaveAnswer(const QStringList& files)> ask_to_save;

  // Shows the file, opening it if needed. Returns nullptr and reports on failure.
  CodeEditor* open_file(const QString& path);
  CodeEditor* current() const;
  CodeEditor* find(const QString& path) const;

  bool save_current();
  bool save_all();
  // Saves or discards after asking. Return false if the user cancelled.
  bool close_tab(int index);
  bool close_all();

 Q_SIGNALS:
  void message(const QString& text);
  void file_saved(const QString& path);

 private:
  CodeEditor* editor(int index) const;
  bool save(CodeEditor* editor);
  bool confirm(const std::vector<CodeEditor*>& modified);
  void update_title(CodeEditor* editor);
};

}  // namespace ahs::gui
