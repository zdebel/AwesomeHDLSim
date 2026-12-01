// The dockable views of the main window.
#pragma once
#include <QList>
#include <QPair>
#include <QTreeWidget>
#include <functional>
#include <vector>

#include "awesomehdlsim/compiler.h"
#include "awesomehdlsim/components.h"
#include "awesomehdlsim/design.h"
#include "awesomehdlsim/project_document.h"
#include "awesomehdlsim/runner.h"

namespace ahs::gui {

// Name/value rows describing the selected object.
using Properties = QList<QPair<QString, QString>>;

class PropertiesPanel : public QTreeWidget {
  Q_OBJECT
 public:
  explicit PropertiesPanel(QWidget* parent = nullptr);
  void show_properties(const Properties& properties);
  // Editors for the parameters of a component, built from their description.
  // `change` is called with the name and new text of an edited one.
  void show_editor(const QString& id, const ComponentType& type, const ParamTexts& texts,
                   std::function<void(const QString& name, const QString& value)> change);
  // The editor widget of a parameter, or null (for the tests).
  QWidget* editor(const QString& name) const;
};

// Project files, board components and the instance hierarchy of the last build.
class ProjectPanel : public QTreeWidget {
  Q_OBJECT
 public:
  explicit ProjectPanel(QWidget* parent = nullptr);

  void show_project(const QString& project_file, const ProjectOverview& overview);
  // An empty design clears the hierarchy.
  void show_design(const Design& design);
  void clear_project();

  // The selected source file, or empty.
  QString selected_source() const;

 Q_SIGNALS:
  void open_requested(const QString& file);
  void remove_requested(const QString& file);
  void instance_requested(const QString& path);  // "top.u_a"
  void selected(const ahs::gui::Properties& properties);

 private:
  void add_instance(QTreeWidgetItem* parent, const Design& design, const QString& name,
                    const std::string& module, int depth);
  Properties describe(const QTreeWidgetItem* item) const;

  QTreeWidgetItem* project_ = nullptr;
  QTreeWidgetItem* sources_ = nullptr;
  QTreeWidgetItem* board_ = nullptr;
  QTreeWidgetItem* design_ = nullptr;
  ProjectOverview overview_;
};

// Diagnostics of the last build; activating one asks for its source line.
class ProblemsPanel : public QTreeWidget {
  Q_OBJECT
 public:
  explicit ProblemsPanel(QWidget* parent = nullptr);
  void add(const Diagnostic& diagnostic);

 Q_SIGNALS:
  void location_requested(const QString& file, int line, int column);
};

// Current values of the watched signals.
class SignalsPanel : public QTreeWidget {
  Q_OBJECT
 public:
  explicit SignalsPanel(QWidget* parent = nullptr);
  void set_signals(const std::vector<WatchedSignal>& signals_);
  void set_values(const std::vector<Value>& values);
  // The displayed value of a signal, empty if it is not listed.
  QString value_of(const QString& path) const;

 Q_SIGNALS:
  // The user wants these signals in the waveform viewer.
  void wave_requested(const QStringList& paths);

 protected:
  void contextMenuEvent(QContextMenuEvent* event) override;
};

QString format_value(const Value& value);

}  // namespace ahs::gui
