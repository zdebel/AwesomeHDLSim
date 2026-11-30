#include "editor/editor_tabs.h"

#include <QFileInfo>
#include <QMessageBox>
#include <QTextDocument>

namespace ahs::gui {

namespace {

QString identity(const QString& path) {
  const QString canonical = QFileInfo(path).canonicalFilePath();
  return canonical.isEmpty() ? QFileInfo(path).absoluteFilePath() : canonical;
}

}  // namespace

EditorTabs::EditorTabs(QWidget* parent) : QTabWidget(parent) {
  setTabsClosable(true);
  setMovable(true);
  setDocumentMode(true);
  connect(this, &QTabWidget::tabCloseRequested, this, [this](int i) { close_tab(i); });
  ask_to_save = [this](const QStringList& files) {
    const auto button = QMessageBox::question(
        this, tr("Unsaved changes"), tr("Save changes to %1?").arg(files.join(", ")),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (button == QMessageBox::Save) return SaveAnswer::Save;
    return button == QMessageBox::Discard ? SaveAnswer::Discard : SaveAnswer::Cancel;
  };
}

CodeEditor* EditorTabs::editor(int index) const {
  return qobject_cast<CodeEditor*>(widget(index));
}

CodeEditor* EditorTabs::current() const { return editor(currentIndex()); }

CodeEditor* EditorTabs::find(const QString& path) const {
  const QString wanted = identity(path);
  for (int i = 0; i < count(); ++i)
    if (identity(editor(i)->path()) == wanted) return editor(i);
  return nullptr;
}

CodeEditor* EditorTabs::open_file(const QString& path) {
  if (CodeEditor* open = find(path)) {
    setCurrentWidget(open);
    return open;
  }
  auto* created = new CodeEditor;
  QString error;
  if (!created->load(path, error)) {
    delete created;
    Q_EMIT message(tr("Cannot open %1: %2").arg(path, error));
    return nullptr;
  }
  if (!error.isEmpty()) Q_EMIT message(path + ": " + error);
  addTab(created, QFileInfo(path).fileName());
  setTabToolTip(indexOf(created), path);
  connect(created->document(), &QTextDocument::modificationChanged, this,
          [this, created] { update_title(created); });
  setCurrentWidget(created);
  return created;
}

void EditorTabs::update_title(CodeEditor* e) {
  const int index = indexOf(e);
  if (index < 0) return;
  const QString name = QFileInfo(e->path()).fileName();
  setTabText(index, e->document()->isModified() ? name + " *" : name);
}

bool EditorTabs::save(CodeEditor* e) {
  if (!e->document()->isModified()) return true;
  QString error;
  if (!e->save(error)) {
    Q_EMIT message(tr("Cannot save %1: %2").arg(e->path(), error));
    return false;
  }
  Q_EMIT file_saved(e->path());
  return true;
}

bool EditorTabs::save_current() { return !current() || save(current()); }

bool EditorTabs::save_all() {
  bool saved = true;
  for (int i = 0; i < count(); ++i) saved &= save(editor(i));
  return saved;
}

bool EditorTabs::confirm(const std::vector<CodeEditor*>& modified) {
  if (modified.empty()) return true;
  QStringList names;
  for (CodeEditor* e : modified) names << QFileInfo(e->path()).fileName();
  switch (ask_to_save(names)) {
    case SaveAnswer::Cancel:
      return false;
    case SaveAnswer::Discard:
      return true;
    case SaveAnswer::Save:
      break;
  }
  bool saved = true;
  for (CodeEditor* e : modified) saved &= save(e);
  return saved;
}

bool EditorTabs::close_tab(int index) {
  CodeEditor* e = editor(index);
  if (!e) return true;
  if (e->document()->isModified() && !confirm({e})) return false;
  removeTab(indexOf(e));
  e->deleteLater();
  return true;
}

bool EditorTabs::close_all() {
  std::vector<CodeEditor*> modified;
  for (int i = 0; i < count(); ++i)
    if (editor(i)->document()->isModified()) modified.push_back(editor(i));
  if (!confirm(modified)) return false;
  while (count()) {
    CodeEditor* e = editor(0);
    removeTab(0);
    e->deleteLater();
  }
  return true;
}

}  // namespace ahs::gui
