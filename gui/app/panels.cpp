#include "app/panels.h"

#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QFileInfo>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QSpinBox>

#include "app/qt_util.h"
#include "awesomehdlsim/library.h"

namespace ahs::gui {

namespace {

enum ItemKind { kGroup = 1, kProjectFile, kSource, kComponent, kInstance };
constexpr int kKindRole = Qt::UserRole;
constexpr int kPathRole = Qt::UserRole + 1;    // file of a source or library
constexpr int kIndexRole = Qt::UserRole + 2;   // component index
constexpr int kModuleRole = Qt::UserRole + 3;  // module of an instance
constexpr int kInstanceRole = Qt::UserRole + 4;  // hierarchical path of an instance
// Deeper hierarchies are shown only as far as this.
constexpr int kDepthLimit = 64;

QTreeWidgetItem* group(QTreeWidget* tree, const QString& name) {
  auto* item = new QTreeWidgetItem(tree, {name});
  item->setData(0, kKindRole, kGroup);
  QFont font = item->font(0);
  font.setBold(true);
  item->setFont(0, font);
  item->setExpanded(true);
  return item;
}

QIcon lamp(bool on) {
  QPixmap pixmap(14, 14);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QColor(90, 90, 90));
  painter.setBrush(on ? QColor(40, 200, 70) : QColor(60, 70, 62));
  painter.drawEllipse(1, 1, 12, 12);
  return QIcon(pixmap);
}

}  // namespace

// --- Properties --------------------------------------------------------------

PropertiesPanel::PropertiesPanel(QWidget* parent) : QTreeWidget(parent) {
  setHeaderLabels({tr("Property"), tr("Value")});
  setRootIsDecorated(false);
  header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
}

void PropertiesPanel::show_properties(const Properties& properties) {
  clear();
  for (const auto& [name, value] : properties) {
    auto* item = new QTreeWidgetItem(this, {name, value});
    item->setToolTip(1, value);
  }
}

void PropertiesPanel::show_editor(
    const QString& id, const ComponentType& type, const ParamTexts& texts,
    std::function<void(const QString&, const QString&)> change) {
  clear();
  new QTreeWidgetItem(this, {tr("Id"), id});
  new QTreeWidgetItem(this, {tr("Type"), QString::fromUtf8(type.title)});
  for (const ParamDesc& p : type.params) {
    const QString name = qs(p.name);
    const auto given = texts.find(p.name);
    const QString value = qs(given == texts.end() ? p.fallback : given->second);
    auto* item = new QTreeWidgetItem(this, {qs(p.label)});
    item->setData(0, Qt::UserRole, name);
    // Delivered after the editor's own handler: the change replaces the editor.
    auto report = [this, change, name](const QString& text) {
      QMetaObject::invokeMethod(
          this, [change, name, text] { change(name, text); }, Qt::QueuedConnection);
    };
    QWidget* editor = nullptr;
    if (p.type == ParamType::Boolean) {
      auto* box = new QCheckBox;
      box->setChecked(value == "true" || value == "1");
      connect(box, &QCheckBox::toggled, this, [report](bool on) {
        report(on ? QStringLiteral("true") : QStringLiteral("false"));
      });
      editor = box;
    } else if (p.type == ParamType::Choice) {
      auto* box = new QComboBox;
      for (const std::string& choice : p.choices) box->addItem(qs(choice));
      box->setCurrentText(value);
      connect(box, &QComboBox::currentTextChanged, this, report);
      editor = box;
    } else if (p.type == ParamType::Integer && p.minimum < p.maximum) {
      auto* box = new QSpinBox;
      box->setRange(static_cast<int>(p.minimum), static_cast<int>(p.maximum));
      box->setValue(value.toInt());
      box->setKeyboardTracking(false);
      connect(box, &QSpinBox::valueChanged, this,
              [report](int v) { report(QString::number(v)); });
      editor = box;
    } else {
      auto* edit = new QLineEdit(value);
      connect(edit, &QLineEdit::editingFinished, this, [report, edit, value] {
        if (edit->text() != value && edit->isModified()) report(edit->text());
        edit->setModified(false);
      });
      editor = edit;
    }
    editor->setObjectName(name);
    setItemWidget(item, 1, editor);
  }
}

QWidget* PropertiesPanel::editor(const QString& name) const {
  for (int i = 0; i < topLevelItemCount(); ++i)
    if (topLevelItem(i)->data(0, Qt::UserRole).toString() == name)
      return itemWidget(topLevelItem(i), 1);
  return nullptr;
}

// --- Project -----------------------------------------------------------------

ProjectPanel::ProjectPanel(QWidget* parent) : QTreeWidget(parent) {
  setHeaderHidden(true);
  setContextMenuPolicy(Qt::CustomContextMenu);
  connect(this, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
    const int kind = item->data(0, kKindRole).toInt();
    if (kind == kSource || kind == kProjectFile)
      Q_EMIT open_requested(item->data(0, kPathRole).toString());
    if (kind == kInstance)
      Q_EMIT instance_requested(item->data(0, kInstanceRole).toString());
  });
  connect(this, &QTreeWidget::currentItemChanged, this,
          [this](QTreeWidgetItem* item) { Q_EMIT selected(describe(item)); });
  connect(this, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& at) {
    QTreeWidgetItem* item = itemAt(at);
    if (!item || item->data(0, kKindRole).toInt() != kSource) return;
    const QString file = item->data(0, kPathRole).toString();
    QMenu menu(this);
    menu.addAction(tr("Open"), this, [this, file] { Q_EMIT open_requested(file); });
    menu.addAction(tr("Remove from Project"), this,
                   [this, file] { Q_EMIT remove_requested(file); });
    menu.exec(viewport()->mapToGlobal(at));
  });
}

void ProjectPanel::clear_project() {
  clear();
  project_ = sources_ = board_ = design_ = nullptr;
  overview_ = {};
}

void ProjectPanel::show_project(const QString& project_file, const ProjectOverview& overview) {
  if (!project_) {
    project_ = new QTreeWidgetItem(this);
    project_->setData(0, kKindRole, kProjectFile);
    sources_ = group(this, tr("Sources"));
    board_ = group(this, tr("Board"));
    design_ = group(this, tr("Design"));
  }
  overview_ = overview;
  project_->setText(0, QFileInfo(project_file).fileName());
  project_->setData(0, kPathRole, project_file);
  project_->setToolTip(0, project_file);
  qDeleteAll(sources_->takeChildren());
  for (const auto& source : overview.sources) {
    const QString file = qs(source);
    auto* item = new QTreeWidgetItem(sources_, {QFileInfo(file).fileName()});
    item->setData(0, kKindRole, kSource);
    item->setData(0, kPathRole, file);
    item->setToolTip(0, file);
    if (!QFileInfo::exists(file)) item->setForeground(0, Qt::red);
  }
  qDeleteAll(board_->takeChildren());
  for (std::size_t i = 0; i < overview.components.size(); ++i) {
    const auto& c = overview.components[i];
    auto* item =
        new QTreeWidgetItem(board_, {QStringLiteral("%1 (%2)").arg(qs(c.id), qs(c.type))});
    item->setData(0, kKindRole, kComponent);
    item->setData(0, kIndexRole, static_cast<int>(i));
  }
}

void ProjectPanel::show_design(const Design& design) {
  if (!design_) return;
  qDeleteAll(design_->takeChildren());
  if (design.top.empty()) return;
  add_instance(design_, design, qs(design.top), design.top, 0);
  design_->child(0)->setExpanded(true);
}

void ProjectPanel::add_instance(QTreeWidgetItem* parent, const Design& design,
                                const QString& name, const std::string& module, int depth) {
  const DesignModule& entry = design.modules.at(module);
  const std::string base = module.substr(0, module.find('$'));
  auto* item =
      new QTreeWidgetItem(parent, {QStringLiteral("%1 : %2").arg(name, qs(base))});
  item->setData(0, kKindRole, kInstance);
  item->setData(0, kPathRole, qs(entry.library));
  item->setData(0, kModuleRole, qs(base));
  const QString above = parent->data(0, kInstanceRole).toString();
  item->setData(0, kInstanceRole, above.isEmpty() ? name : above + "." + name);
  if (depth >= kDepthLimit) return;
  for (const DesignModule::Child& child : entry.children)
    add_instance(item, design, qs(child.instance), child.module, depth + 1);
}

QString ProjectPanel::selected_source() const {
  const QTreeWidgetItem* item = currentItem();
  if (!item || item->data(0, kKindRole).toInt() != kSource) return {};
  return item->data(0, kPathRole).toString();
}

Properties ProjectPanel::describe(const QTreeWidgetItem* item) const {
  Properties p;
  if (!item) return p;
  const int kind = item->data(0, kKindRole).toInt();
  const QString path = item->data(0, kPathRole).toString();
  if (kind == kProjectFile) {
    p << qMakePair(tr("Project file"), path) << qMakePair(tr("Top module"), qs(overview_.top))
      << qMakePair(tr("Sources"), QString::number(overview_.sources.size()));
  } else if (kind == kSource) {
    const QFileInfo info(path);
    p << qMakePair(tr("File"), path)
      << qMakePair(tr("Size"), info.exists() ? tr("%1 bytes").arg(info.size()) : tr("missing"));
  } else if (kind == kComponent) {
    const auto index = static_cast<std::size_t>(item->data(0, kIndexRole).toInt());
    if (index >= overview_.components.size()) return p;
    const auto& c = overview_.components[index];
    p << qMakePair(tr("Id"), qs(c.id)) << qMakePair(tr("Type"), qs(c.type));
    for (const auto& [name, value] : c.params) p << qMakePair(qs(name), qs(value));
  } else if (kind == kInstance) {
    p << qMakePair(tr("Module"), item->data(0, kModuleRole).toString())
      << qMakePair(tr("Library"), path);
    try {
      const auto library = ModuleLibrary::load(to_path(path));
      const ahs_module_vtable& vt = library->vtable();
      for (std::uint32_t i = 0; i < vt.n_ports; ++i) {
        const QString name = QString::fromUtf8(vt.ports[i].name);
        // "child.port" entries are connections to children, not ports.
        bool connection = false;
        for (int c = 0; c < item->childCount(); ++c)
          connection |= name.startsWith(item->child(c)->text(0).section(" : ", 0, 0) + ".");
        if (connection) continue;
        p << qMakePair(name, QStringLiteral("%1, %2 bit")
                                 .arg(vt.ports[i].dir == AHS_IN ? tr("input") : tr("output"))
                                 .arg(vt.ports[i].width));
      }
    } catch (const std::exception& e) {
      p << qMakePair(tr("Error"), QString::fromUtf8(e.what()));
    }
  }
  return p;
}

// --- Problems ----------------------------------------------------------------

ProblemsPanel::ProblemsPanel(QWidget* parent) : QTreeWidget(parent) {
  setHeaderLabels({tr("Severity"), tr("Message"), tr("Location")});
  setRootIsDecorated(false);
  header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  header()->setStretchLastSection(false);
  header()->setSectionResizeMode(1, QHeaderView::Stretch);
  header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  connect(this, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
    const QString file = item->data(0, kPathRole).toString();
    if (!file.isEmpty())
      Q_EMIT location_requested(file, item->data(0, kIndexRole).toInt(),
                                item->data(0, kModuleRole).toInt());
  });
}

void ProblemsPanel::add(const Diagnostic& d) {
  const bool is_error = d.severity == Diagnostic::Severity::Error;
  QString location;
  if (!d.file.empty()) {
    location = QFileInfo(qs(d.file)).fileName();
    if (d.line) location += ":" + QString::number(d.line);
  }
  auto* item = new QTreeWidgetItem(
      this, {is_error ? tr("error") : tr("warning"), qs(d.message), location});
  item->setForeground(0, is_error ? QColor(200, 40, 40) : QColor(180, 120, 0));
  item->setToolTip(1, qs(d.to_string()));
  item->setData(0, kPathRole, qs(d.file));
  item->setData(0, kIndexRole, d.line);
  item->setData(0, kModuleRole, d.column);
}

// --- Signals -----------------------------------------------------------------

QString format_value(const Value& value) {
  if (value.width() == 1) return value.bit(0) ? QStringLiteral("1") : QStringLiteral("0");
  QString hex;
  for (std::size_t i = value.size(); i-- > 0;)
    hex += QStringLiteral("%1").arg(value.data()[i], 8, 16, QLatin1Char('0'));
  return "0x" + hex.right(static_cast<int>((value.width() + 3) / 4));
}

SignalsPanel::SignalsPanel(QWidget* parent) : QTreeWidget(parent) {
  setHeaderLabels({tr("Signal"), tr("Width"), tr("Value")});
  setRootIsDecorated(false);
  setSelectionMode(ExtendedSelection);
  setToolTip(tr("Right-click or double-click to add signals to the waves"));
  connect(this, &QTreeWidget::itemDoubleClicked, this,
          [this](QTreeWidgetItem* item) { Q_EMIT wave_requested({item->text(0)}); });
  header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
}

void SignalsPanel::set_signals(const std::vector<WatchedSignal>& signals_) {
  clear();
  for (const WatchedSignal& s : signals_)
    new QTreeWidgetItem(this, {qs(s.path), QString::number(s.width), QString()});
}

void SignalsPanel::set_values(const std::vector<Value>& values) {
  const int count = std::min(topLevelItemCount(), static_cast<int>(values.size()));
  for (int i = 0; i < count; ++i) {
    QTreeWidgetItem* item = topLevelItem(i);
    const QString text = format_value(values[static_cast<std::size_t>(i)]);
    if (item->text(2) == text) continue;
    item->setText(2, text);
    const Value& v = values[static_cast<std::size_t>(i)];
    if (v.width() == 1) item->setIcon(2, lamp(v.bit(0)));
    if (v.width() > 1 && v.width() <= 64)
      item->setToolTip(2, QString::number(v.to_uint64()));
  }
}

void SignalsPanel::contextMenuEvent(QContextMenuEvent* event) {
  QStringList paths;
  for (const QTreeWidgetItem* item : selectedItems()) paths << item->text(0);
  if (paths.isEmpty()) return;
  QMenu menu(this);
  connect(menu.addAction(tr("Add to waves")), &QAction::triggered, this,
          [this, paths] { Q_EMIT wave_requested(paths); });
  menu.exec(event->globalPos());
}

QString SignalsPanel::value_of(const QString& path) const {
  const auto found = findItems(path, Qt::MatchExactly, 0);
  return found.isEmpty() ? QString() : found.first()->text(2);
}

}  // namespace ahs::gui
