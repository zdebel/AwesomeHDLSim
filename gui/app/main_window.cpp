#include "app/main_window.h"

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QInputDialog>
#include <QLineEdit>
#include <QMap>
#include <QListWidget>
#include <QMenuBar>
#include <QSettings>
#include <QStatusBar>
#include <QStyle>
#include <QToolBar>
#include <QVBoxLayout>

#include "app/qt_util.h"
#include "app/settings.h"
#include "app/theme.h"

namespace ahs::gui {

namespace {

constexpr int kStatusMilliseconds = 8000;
// Step units other than a duration.
constexpr qlonglong kStepEdges = -1;
constexpr qlonglong kStepCycles = 0;
// Speeds are simulated seconds per second, 0 for the maximum; negative ones are
// cycles of the reference clock per second.
constexpr double kRealTime = 1;

QString project_filter() { return MainWindow::tr("Projects (*.ahs.json);;All files (*)"); }
QString source_filter() {
  return MainWindow::tr("HDL sources (*.v *.sv *.vhd *.vhdl);;All files (*)");
}

QString format_rate(double per_second) {
  if (per_second >= 1e6) return QStringLiteral("%1 M").arg(per_second / 1e6, 0, 'f', 2);
  if (per_second >= 1e3) return QStringLiteral("%1 k").arg(per_second / 1e3, 0, 'f', 1);
  return QStringLiteral("%1 ").arg(per_second, 0, 'f', 0);
}

}  // namespace

QString format_simulation_time(Time time) {
  static constexpr struct {
    Time size;
    const char* unit;
  } units[] = {{kSecond, "s"},
               {kMillisecond, "ms"},
               {kMicrosecond, "µs"},
               {kNanosecond, "ns"},
               {kPicosecond, "ps"}};
  for (const auto& u : units)
    if (time >= u.size)
      return QStringLiteral("%1 %2")
          .arg(static_cast<double>(time) / static_cast<double>(u.size), 0, 'f', 3)
          .arg(QString::fromUtf8(u.unit));
  return QStringLiteral("%1 fs").arg(time);
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      views_(new QTabWidget),
      board_(new BoardPanel),
      schematic_(new SchematicPanel),
      editors_(new EditorTabs),
      builder_(new BuildController(this)),
      simulation_(new SimulationController(this)),
      memory_(new MemoryPanel(*simulation_)),
      waves_(new WavePanel(*simulation_)),
      terminal_(new TerminalPanel(*simulation_)) {
  views_->addTab(board_, tr("Board"));
  views_->addTab(schematic_, tr("Schematic"));
  views_->addTab(memory_, tr("Memory"));
  views_->addTab(waves_, tr("Waves"));
  views_->addTab(editors_, tr("Sources"));
  views_->setCurrentWidget(editors_);
  views_->setDocumentMode(true);
  setCentralWidget(views_);
  // Before the actions, whose icons take their colors from the theme.
  apply_theme(QSettings().value("ui/theme").toString());
  resize(1280, 820);
  create_docks();
  create_actions();
  create_status_bar();

  connect(editors_, &EditorTabs::message, this, [this](const QString& t) { say(t); });
  connect(editors_, &EditorTabs::currentChanged, this, [this] { update_actions(); });
  connect(editors_, &EditorTabs::file_saved, this, [this](const QString& file) {
    if (QFileInfo(file) != QFileInfo(project_)) return;
    refresh_project();
    board_->show_project(project_);
    load_simulation();
  });
  connect(memory_, &MemoryPanel::save_requested, this, [this](const QString& view) {
    edit_memory_views([&](const std::filesystem::path& file) {
      set_memory_view(file, view.toStdString());
    });
  });
  connect(memory_, &MemoryPanel::remove_requested, this, [this](const QString& id) {
    edit_memory_views([&](const std::filesystem::path& file) {
      remove_memory_view(file, id.toStdString());
    });
  });
  connect(memory_, &MemoryPanel::message, this, [this](const QString& t) { say(t); });
  try {
    components_ = ComponentRegistry::load_default();
    board_->set_registry(components_, ComponentRegistry::default_directory());
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
  }
  board_->before_edit = [this] { return release_project_file(); };
  connect(board_, &BoardPanel::message, this, [this](const QString& t) { say(t); });
  connect(board_, &BoardPanel::error, this, [this](const QString& t) { report(t); });
  connect(board_, &BoardPanel::board_changed, this, [this] {
    refresh_project();
    load_simulation();
    // Show the parameters as they are now.
    edit_component(edited_component_);
  });
  connect(board_, &BoardPanel::component_selected, this,
          [this](const QString& id) { edit_component(id); });
  connect(board_, &BoardPanel::run_toggle_requested, this, [this] {
    if (pause_->isEnabled())
      pause_->trigger();
    else if (run_->isEnabled())
      run_->trigger();
  });
  connect(simulation_, &SimulationController::loaded_changed, this, [this] { apply_speed(); });
  connect(board_, &BoardPanel::command, this,
          [this](const QString& id, const ComponentCommand& c) {
            simulation_->command_component(id, c);
          });
  connect(project_panel_, &ProjectPanel::open_requested, this,
          [this](const QString& file) { open_source(file); });
  connect(project_panel_, &ProjectPanel::instance_requested, this, [this](const QString& path) {
    schematic_->show_instance(path);
    views_->setCurrentWidget(schematic_);
  });
  connect(schematic_, &SchematicPanel::selected, properties_,
          &PropertiesPanel::show_properties);
  connect(schematic_, &SchematicPanel::message, this, [this](const QString& t) { say(t); });
  connect(schematic_, &SchematicPanel::probes_changed, this,
          [this] { simulation_->set_probes(schematic_->probe_paths()); });
  connect(waves_, &WavePanel::paths_changed, this, [this] {
    std::vector<std::string> paths;
    for (const QString& p : waves_->paths()) paths.push_back(p.toStdString());
    simulation_->record(std::move(paths));
  });
  connect(waves_, &WavePanel::add_requested, this, [this] { choose_wave_signals(); });
  connect(signals_, &SignalsPanel::wave_requested, this, [this](const QStringList& paths) {
    for (const QString& p : paths) waves_->add_signal(p);
    views_->setCurrentWidget(waves_);
  });
  connect(project_panel_, &ProjectPanel::remove_requested, this,
          [this](const QString& file) { remove_file(file); });
  connect(project_panel_, &ProjectPanel::selected, properties_,
          &PropertiesPanel::show_properties);
  connect(problems_, &ProblemsPanel::location_requested, this,
          [this](const QString& file, int line, int column) {
            open_source(file, line, column);
          });
  connect(builder_, &BuildController::progress, this, [this](const QString& text) {
    log_->appendPlainText(text);
    statusBar()->showMessage(tr("Building: %1").arg(text));
  });
  connect(builder_, &BuildController::finished, this,
          [this](const BuildOutcome& o) { build_finished(o); });
  connect(simulation_, &SimulationController::loaded_changed, this, [this] {
    signals_->set_signals(simulation_->loaded() ? simulation_->runner().signals()
                                                : std::vector<WatchedSignal>());
    waves_->reset_view();
    update_actions();
  });
  connect(simulation_, &SimulationController::design_message, this,
          [this](const Message& m) { show_message(m); });
  connect(simulation_, &SimulationController::messages_dropped, this, [this](quint64 count) {
    log_->appendPlainText(tr("... %1 more messages of the design were not shown").arg(count));
  });
  connect(simulation_, &SimulationController::updated, this, [this] {
    signals_->set_values(simulation_->state().values);
    if (simulation_->loaded())
      board_->set_states(simulation_->runner().components(), simulation_->state().components,
                         simulation_->state().frames);
    else
      board_->set_states({}, {}, {});
    show_board_values();
    waves_->refresh();
    const Snapshot& s = simulation_->state();
    if (!simulation_->loaded())
      schematic_->set_values({});
    else if (s.probe_set == simulation_->probe_set())
      schematic_->set_values(s.probes);
    update_status();
    update_actions();
  });

  const QSettings settings;
  restoreGeometry(settings.value("window/geometry").toByteArray());
  restoreState(settings.value("window/state").toByteArray());
  update_actions();
  update_status();
  setWindowTitle(QStringLiteral("AwesomeHDLSim"));
}

MainWindow::~MainWindow() {
  // Child widgets emit while they are destroyed; this object is no longer a
  // MainWindow by then.
  for (QObject* child : findChildren<QObject*>()) child->disconnect(this);
}

void MainWindow::choose_wave_signals() {
  // Everything in the design: also what is inside modules, and inside those that
  // were fused into their parent and so have no block in the schematic.
  QMap<QString, quint32> candidates;
  if (simulation_->loaded()) {
    for (const WatchedSignal& s : simulation_->runner().signals()) candidates[qs(s.path)] = s.width;
    for (const WatchedSignal& s : simulation_->runner().all_signals())
      candidates[qs(s.path)] = s.width;
  }
  for (const QString& p : waves_->paths()) candidates.remove(p);

  QDialog dialog(this);
  dialog.setWindowTitle(tr("Add signals to the waves"));
  auto* filter = new QLineEdit;
  filter->setPlaceholderText(tr("Filter"));
  auto* list = new QListWidget;
  list->setSelectionMode(QAbstractItemView::ExtendedSelection);
  for (auto it = candidates.begin(); it != candidates.end(); ++it) {
    auto* item = new QListWidgetItem(QStringLiteral("%1  [%2]").arg(it.key()).arg(it.value()));
    item->setData(Qt::UserRole, it.key());
    list->addItem(item);
  }
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  auto* layout = new QVBoxLayout(&dialog);
  layout->addWidget(filter);
  layout->addWidget(list);
  layout->addWidget(buttons);
  connect(filter, &QLineEdit::textChanged, &dialog, [list](const QString& text) {
    for (int i = 0; i < list->count(); ++i)
      list->item(i)->setHidden(!list->item(i)->text().contains(text, Qt::CaseInsensitive));
  });
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(list, &QListWidget::itemActivated, &dialog, &QDialog::accept);
  dialog.resize(420, 480);
  if (dialog.exec() != QDialog::Accepted) return;
  for (const QListWidgetItem* item : list->selectedItems())
    waves_->add_signal(item->data(Qt::UserRole).toString());
}

void MainWindow::create_docks() {
  auto dock = [this](const QString& title, const char* name, QWidget* widget,
                     Qt::DockWidgetArea area) {
    auto* d = new QDockWidget(title, this);
    d->setObjectName(QString::fromLatin1(name));
    d->setWidget(widget);
    addDockWidget(area, d);
    return d;
  };
  project_panel_ = new ProjectPanel;
  properties_ = new PropertiesPanel;
  signals_ = new SignalsPanel;
  problems_ = new ProblemsPanel;
  log_ = new QPlainTextEdit;
  log_->setReadOnly(true);
  log_->setMaximumBlockCount(10000);
  log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

  QDockWidget* project = dock(tr("Project"), "project", project_panel_, Qt::LeftDockWidgetArea);
  QDockWidget* values = dock(tr("Signals"), "signals", signals_, Qt::RightDockWidgetArea);
  dock(tr("Properties"), "properties", properties_, Qt::RightDockWidgetArea);
  log_dock_ = dock(tr("Log"), "log", log_, Qt::BottomDockWidgetArea);
  problems_dock_ = dock(tr("Problems"), "problems", problems_, Qt::BottomDockWidgetArea);
  tabifyDockWidget(log_dock_, problems_dock_);
  tabifyDockWidget(problems_dock_,
                   dock(tr("Terminal"), "terminal", terminal_, Qt::BottomDockWidgetArea));
  log_dock_->raise();
  resizeDocks({project, values}, {240, 340}, Qt::Horizontal);
  resizeDocks({log_dock_}, {200}, Qt::Vertical);
}

void MainWindow::create_actions() {
  auto action = [this](const QString& text, const QKeySequence& key, auto slot,
                       std::optional<Glyph> icon = std::nullopt) {
    auto* a = new QAction(text, this);
    if (!key.isEmpty()) a->setShortcut(key);
    if (icon) {
      a->setData(static_cast<int>(*icon));
      a->setIcon(glyph_icon(*icon));
    }
    connect(a, &QAction::triggered, this, slot);
    return a;
  };
  new_ = action(tr("&New Project…"), QKeySequence::New, [this] {
    QString file =
        QFileDialog::getSaveFileName(this, tr("New Project"), QString(), project_filter());
    if (file.isEmpty()) return;
    if (!file.endsWith(QLatin1String(".ahs.json"))) file += QStringLiteral(".ahs.json");
    new_project(file);
  });
  open_ = action(
      tr("&Open Project…"), QKeySequence::Open,
      [this] {
        const QString file =
            QFileDialog::getOpenFileName(this, tr("Open Project"), QString(), project_filter());
        if (!file.isEmpty()) open_project(file);
      },
      Glyph::Open);
  close_ = action(tr("&Close Project"), {}, [this] { close_project(); });
  add_ = action(tr("&Add Files…"), {}, [this] {
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Add Source Files"), QFileInfo(project_).path(), source_filter());
    if (!files.isEmpty()) add_files(files);
  });
  top_ = action(tr("Set &Top Module…"), {}, [this] {
    QString current;
    try {
      current = qs(read_project_overview(to_path(project_)).top);
    } catch (const std::exception& e) {
      report(QString::fromUtf8(e.what()));
      return;
    }
    bool ok = false;
    const QString top =
        QInputDialog::getText(this, tr("Top Module"), tr("Name of the top module or entity:"),
                              QLineEdit::Normal, current, &ok);
    if (ok) set_top_module(top.trimmed());
  });
  save_ = action(
      tr("&Save"), QKeySequence::Save, [this] { editors_->save_current(); },
      Glyph::Save);
  save_all_ = action(tr("Save A&ll"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S),
                     [this] { editors_->save_all(); });
  settings_ = action(tr("Se&ttings…"), {}, [this] { show_settings_dialog(this); });
  quit_ = action(tr("&Quit"), QKeySequence::Quit, [this] { close(); });

  build_ = action(
      tr("&Build"), QKeySequence(Qt::Key_F7), [this] { build(); }, Glyph::Build);
  cancel_ = action(tr("&Cancel Build"), {}, [this] { builder_->cancel(); },
                   Glyph::Cancel);
  run_ = action(
      tr("&Run"), QKeySequence(Qt::Key_F5), [this] { run_or_build(); }, Glyph::Run);
  pause_ = action(
      tr("&Pause"), QKeySequence(Qt::Key_F6), [this] { simulation_->pause(); },
      Glyph::Pause);
  step_ = action(
      tr("&Step"), QKeySequence(Qt::Key_F10), [this] { step(); }, Glyph::Step);
  reset_ = action(
      tr("R&eset"), QKeySequence(Qt::SHIFT | Qt::Key_F5), [this] { simulation_->reset(); },
      Glyph::Reset);

  auto_run_ = new QAction(tr("Run &After Building"), this);
  auto_run_->setCheckable(true);
  auto_run_->setChecked(QSettings().value("ui/runAfterBuild", false).toBool());
  connect(auto_run_, &QAction::toggled, this,
          [](bool on) { QSettings().setValue("ui/runAfterBuild", on); });

  QMenu* file = menuBar()->addMenu(tr("&File"));
  file->addActions({new_, open_, close_});
  file->addSeparator();
  file->addActions({save_, save_all_});
  file->addSeparator();
  file->addActions({settings_, quit_});
  QMenu* project = menuBar()->addMenu(tr("&Project"));
  project->addActions({add_, top_, build_, cancel_});
  QMenu* simulate = menuBar()->addMenu(tr("&Simulation"));
  simulate->addActions({run_, pause_, step_, reset_});
  simulate->addSeparator();
  simulate->addAction(auto_run_);
  QMenu* view = menuBar()->addMenu(tr("&View"));
  for (QDockWidget* d : findChildren<QDockWidget*>()) view->addAction(d->toggleViewAction());
  view->addSeparator();
  QMenu* looks = view->addMenu(tr("&Theme"));
  auto* choice = new QActionGroup(this);
  for (const Theme& t : themes()) {
    QAction* a = looks->addAction(t.name);
    a->setData(t.id);
    a->setCheckable(true);
    a->setChecked(t.id == theme().id);
    choice->addAction(a);
    connect(a, &QAction::triggered, this, [this, id = t.id] { choose_theme(id); });
  }

  QToolBar* bar = addToolBar(tr("Main"));
  bar->setObjectName(QStringLiteral("main"));
  bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  bar->addActions({open_, save_});
  bar->addSeparator();
  bar->addActions({build_, cancel_});
  bar->addSeparator();
  bar->addActions({run_, pause_, reset_});
  bar->addSeparator();
  bar->addAction(step_);
  step_count_ = new QSpinBox;
  step_count_->setRange(1, 1'000'000'000);
  step_count_->setToolTip(tr("Step size"));
  bar->addWidget(step_count_);
  step_unit_ = new QComboBox;
  step_unit_->setObjectName(QStringLiteral("stepUnit"));
  step_unit_->addItem(tr("clock edges"), QVariant::fromValue(kStepEdges));
  step_unit_->addItem(tr("cycles"), QVariant::fromValue(kStepCycles));
  step_unit_->addItem(QStringLiteral("ns"), QVariant::fromValue<qlonglong>(kNanosecond));
  step_unit_->addItem(QString::fromUtf8("µs"), QVariant::fromValue<qlonglong>(kMicrosecond));
  step_unit_->addItem(QStringLiteral("ms"), QVariant::fromValue<qlonglong>(kMillisecond));
  step_unit_->setToolTip(
      tr("Clock edges: half a cycle each, rising and falling.\n"
         "Cycles: stops after a rising edge."));
  bar->addWidget(step_unit_);
  bar->addSeparator();
  bar->addWidget(new QLabel(tr(" Speed: ")));
  speed_ = new QComboBox;
  speed_->setObjectName(QStringLiteral("speed"));
  speed_->setToolTip(
      tr("How fast to run: simulated time, or clock cycles, per second of real time"));
  speed_->addItem(tr("real time"), kRealTime);
  speed_->addItem(tr("maximum"), 0.0);
  speed_->addItem(tr("1 cycle/s"), -1.0);
  for (const int cycles : {4, 10, 100, 1000, 10000})
    speed_->addItem(tr("%1 cycles/s").arg(cycles), -static_cast<double>(cycles));
  speed_->addItem(QStringLiteral("1 ms/s"), 1e-3);
  speed_->addItem(QString::fromUtf8("10 µs/s"), 1e-5);
  speed_->addItem(QString::fromUtf8("1 µs/s"), 1e-6);
  speed_->addItem(QStringLiteral("100 ns/s"), 1e-7);
  speed_->addItem(QStringLiteral("20 ns/s"), 2e-8);
  speed_->setMaxVisibleItems(20);
  speed_->setCurrentIndex(std::max(
      speed_->findText(QSettings().value("ui/speed").toString()), 0));
  connect(speed_, &QComboBox::currentTextChanged, this, [this](const QString& text) {
    QSettings().setValue("ui/speed", text);
    apply_speed();
  });
  apply_speed();
  bar->addWidget(speed_);
}

void MainWindow::create_status_bar() {
  state_label_ = new QLabel;
  time_label_ = new QLabel;
  rate_label_ = new QLabel;
  time_label_->setMinimumWidth(210);
  rate_label_->setMinimumWidth(150);
  statusBar()->addPermanentWidget(state_label_);
  statusBar()->addPermanentWidget(time_label_);
  statusBar()->addPermanentWidget(rate_label_);
}

void MainWindow::say(const QString& text) {
  log_->appendPlainText(text);
  statusBar()->showMessage(text, kStatusMilliseconds);
}

void MainWindow::report(const QString& error) {
  say(tr("Error: %1").arg(error));
  Diagnostic d;
  d.message = error.toStdString();
  problems_->add(d);
  problems_dock_->raise();
}

void MainWindow::show_message(const Message& m) {
  if (m.from_component) return;  // shown by the terminal
  QString text = qs(m.text);
  while (text.endsWith(QLatin1Char('\n'))) text.chop(1);
  const QString where =
      QStringLiteral("[%1] %2").arg(format_simulation_time(m.time), qs(m.instance));
  if (!m.assertion) {
    log_->appendPlainText(where + ": " + text);
    return;
  }
  const QString failed = tr("%1: assertion failed %2").arg(where, text).trimmed();
  log_->appendPlainText(failed);
  // A failing assertion tends to repeat on every cycle.
  constexpr int kListed = 100;
  if (assertions_listed_ >= kListed) return;
  Diagnostic d;
  d.message = failed.toStdString();
  problems_->add(d);
  if (assertions_listed_++ == 0) problems_dock_->raise();
}

// Editing the project file on disk must not clash with unsaved changes in a tab.
bool MainWindow::release_project_file() {
  CodeEditor* e = editors_->find(project_);
  return !e || editors_->close_tab(editors_->indexOf(e));
}

void MainWindow::set_top_module(const QString& top) {
  if (project_.isEmpty() || !release_project_file()) return;
  try {
    set_project_top(to_path(project_), top.toStdString());
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
  }
  refresh_project();
}

void MainWindow::edit_memory_views(
    const std::function<void(const std::filesystem::path&)>& change) {
  if (project_.isEmpty() || !release_project_file()) return;
  try {
    change(to_path(project_));
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
  }
  refresh_project();
}

void MainWindow::load_top_ports(const std::filesystem::path& netlist) {
  try {
    const schematic::Netlist design = schematic::Netlist::load(netlist);
    std::vector<TopPort> ports;
    for (const schematic::Port& p : design.ports(design.top()))
      ports.push_back({qs(p.name), p.output, p.width});
    board_->set_top_ports(qs(design.top()), std::move(ports));
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
  }
}

// (Re)creates the simulation from the last build, keeping it running.
void MainWindow::load_simulation() {
  if (manifest_.empty()) return;
  const bool running = simulation_->loaded() && simulation_->state().state == RunState::Running;
  try {
    simulation_->load(project_session(manifest_, to_path(project_), components_));
    if (running) simulation_->run();
  } catch (const std::exception& e) {
    simulation_->unload();
    report(QString::fromUtf8(e.what()));
  }
  update_actions();
  update_status();
}

void MainWindow::edit_component(const QString& id) {
  edited_component_ = id;
  const ComponentType* type = board_->component_type(id);
  if (!type) {
    edited_component_.clear();
    properties_->show_properties({});
    return;
  }
  properties_->show_editor(id, *type, board_->parameter_texts(id),
                           [this, id](const QString& name, const QString& value) {
                             // A refused value is replaced by the old one again.
                             if (!board_->set_parameter(id, name, value)) edit_component(id);
                           });
}

void MainWindow::open_source(const QString& file, int line, int column) {
  CodeEditor* editor = editors_->open_file(file);
  if (!editor) return;
  views_->setCurrentWidget(editors_);
  if (line) editor->go_to(line, column);
}

bool MainWindow::open_project(const QString& file) {
  const QString absolute = QFileInfo(file).absoluteFilePath();
  ProjectOverview overview;
  try {
    overview = read_project_overview(to_path(absolute));
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
    return false;
  }
  if (!close_project()) return false;
  project_ = absolute;
  project_panel_->show_project(project_, overview);
  board_->show_project(project_);
  memory_->show_project(project_, overview.memory_views);
  // The ports of an earlier build, so that the board can be wired right away.
  const std::filesystem::path netlist =
      to_path(project_).parent_path() / ".cache" / "netlist_full.json";
  if (std::filesystem::exists(netlist)) load_top_ports(netlist);
  setWindowTitle(QStringLiteral("%1 — AwesomeHDLSim").arg(QFileInfo(project_).fileName()));
  say(tr("Opened %1").arg(project_));
  update_actions();
  return true;
}

bool MainWindow::new_project(const QString& file) {
  try {
    create_project(to_path(file));
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
    return false;
  }
  return open_project(file);
}

bool MainWindow::close_project() {
  if (!editors_->close_all()) return false;
  builder_->cancel();
  manifest_.clear();
  simulation_->unload();
  edit_component(QString());
  board_->show_project(QString());
  memory_->show_project(QString(), {});
  terminal_->clear();
  schematic_->clear();
  views_->setCurrentWidget(editors_);
  project_.clear();
  project_panel_->clear_project();
  properties_->show_properties({});
  problems_->clear();
  setWindowTitle(QStringLiteral("AwesomeHDLSim"));
  update_actions();
  return true;
}

void MainWindow::refresh_project() {
  try {
    const ProjectOverview overview = read_project_overview(to_path(project_));
    project_panel_->show_project(project_, overview);
    memory_->show_project(project_, overview.memory_views);
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
  }
}

void MainWindow::add_files(const QStringList& files) {
  if (project_.isEmpty() || !release_project_file()) return;
  std::vector<std::filesystem::path> paths;
  for (const QString& f : files) paths.push_back(to_path(f));
  try {
    add_project_sources(to_path(project_), paths);
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
  }
  refresh_project();
}

void MainWindow::remove_file(const QString& file) {
  if (project_.isEmpty() || !release_project_file()) return;
  try {
    remove_project_source(to_path(project_), to_path(file));
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
  }
  refresh_project();
}

void MainWindow::build() {
  if (project_.isEmpty() || builder_->running()) return;
  if (!editors_->save_all()) return;
  // The running simulation belongs to the previous sources.
  run_when_built_ = false;
  manifest_.clear();
  simulation_->unload();
  schematic_->set_values({});
  project_panel_->show_design({});
  problems_->clear();
  terminal_->clear();
  assertions_listed_ = 0;
  log_->clear();
  log_dock_->raise();
  say(tr("Building %1").arg(project_));
  builder_->start(project_, toolchain_settings());
  update_actions();
}

void MainWindow::build_finished(const BuildOutcome& outcome) {
  update_actions();
  // The project may have been closed or replaced while the build ran.
  if (project_.isEmpty() || outcome.project_file != project_) return;
  if (!outcome.error.isEmpty()) {
    report(outcome.error);
    return;
  }
  const BuildResult& r = outcome.result;
  for (const Diagnostic& d : r.diagnostics) {
    log_->appendPlainText(qs(d.to_string()));
    problems_->add(d);
  }
  if (r.cancelled) {
    say(tr("Build cancelled"));
    return;
  }
  if (!r.success) {
    say(tr("Build failed"));
    problems_dock_->raise();
    return;
  }
  say(r.up_to_date ? tr("Build up to date")
                   : tr("Built in %1 s: %2 libraries compiled, %3 reused")
                         .arg(outcome.seconds, 0, 'f', 1)
                         .arg(r.compiled.size())
                         .arg(r.reused));
  try {
    project_panel_->show_design(load_design(r.manifest));
    // Chosen block positions are kept beside the project file.
    std::filesystem::path positions = to_path(project_);
    positions.replace_extension(".layout.json");
    schematic_->load(r.manifest.parent_path() / "netlist_full.json", positions);
    if (views_->currentWidget() == editors_) views_->setCurrentWidget(schematic_);
    load_top_ports(r.manifest.parent_path() / "netlist_full.json");
    manifest_ = r.manifest;
    load_simulation();
    if (simulation_->loaded() && (run_when_built_ || auto_run_->isChecked()))
      simulation_->run();
  } catch (const std::exception& e) {
    report(QString::fromUtf8(e.what()));
  }
  update_actions();
  update_status();
}

void MainWindow::apply_speed() {
  double speed = speed_->currentData().toDouble();
  if (speed < 0) {
    // Cycles per second need the clock; without one, real time.
    const double hz = simulation_->loaded() ? simulation_->runner().clock_hz() : 0;
    speed = hz > 0 ? -speed / hz : kRealTime;
  }
  simulation_->set_speed(speed);
}

// Run also builds what has not been built.
void MainWindow::run_or_build() {
  if (simulation_->loaded()) {
    simulation_->run();
    return;
  }
  build();
  run_when_built_ = builder_->running();
}

void MainWindow::choose_theme(const QString& id) {
  QSettings().setValue("ui/theme", id);
  apply_theme(id);
  for (QAction* a : findChildren<QAction*>())
    if (a->data().typeId() == QMetaType::Int)
      a->setIcon(glyph_icon(static_cast<Glyph>(a->data().toInt())));
  board_->restyle();
  schematic_->restyle();
  waves_->restyle();
}

// Outputs of components and ports of the design are what drives the board.
void MainWindow::show_board_values() {
  QMap<QString, Value> values;
  if (simulation_->loaded()) {
    const std::vector<WatchedSignal>& signals_ = simulation_->runner().signals();
    const std::vector<Value>& now = simulation_->state().values;
    for (std::size_t i = 0; i < signals_.size() && i < now.size(); ++i)
      values[qs(signals_[i].path)] = now[i];
  }
  board_->set_values(values);
  board_->set_running(simulation_->loaded() &&
                      simulation_->state().state == RunState::Running);
}

void MainWindow::step() {
  const Time unit = step_unit_->currentData().toLongLong();
  const auto count = static_cast<std::uint64_t>(step_count_->value());
  if (unit == kStepEdges)
    simulation_->step_edges(count);
  else if (unit == kStepCycles)
    simulation_->step_cycles(count);
  else
    simulation_->step_time(unit * static_cast<Time>(count));
}

void MainWindow::update_actions() {
  const bool open = !project_.isEmpty();
  const bool building = builder_->running();
  const bool loaded = simulation_->loaded();
  const RunState state = simulation_->state().state;
  close_->setEnabled(open);
  add_->setEnabled(open && !building);
  top_->setEnabled(open && !building);
  save_->setEnabled(editors_->current() != nullptr);
  save_all_->setEnabled(editors_->count() > 0);
  build_->setEnabled(open && !building);
  cancel_->setEnabled(building);
  run_->setEnabled(loaded ? state == RunState::Paused : open && !building);
  pause_->setEnabled(loaded && state == RunState::Running);
  step_->setEnabled(loaded && state == RunState::Paused);
  reset_->setEnabled(loaded);
}

void MainWindow::update_status() {
  static const char* const kShown = "shownMessage";
  if (!simulation_->loaded()) {
    state_label_->setProperty(kShown, QString());
    state_label_->setText(tr("no simulation"));
    time_label_->clear();
    rate_label_->clear();
    return;
  }
  const Snapshot& s = simulation_->state();
  state_label_->setText(s.state == RunState::Running  ? tr("running")
                        : s.state == RunState::Paused ? tr("paused")
                                                      : tr("failed"));
  QString time = tr("t = %1").arg(format_simulation_time(s.time));
  if (simulation_->runner().has_clock()) {
    time += tr(", cycle %1").arg(s.cycles);
    // Which edge of the clock came last.
    if (s.edges) time += QString::fromUtf8(s.edges % 2 ? " ↑" : " ↓");
  }
  time_label_->setText(time);
  rate_label_->setText(s.state == RunState::Running && simulation_->runner().has_clock()
                           ? tr("%1cycles/s").arg(format_rate(s.cycles_per_second))
                           : QString());
  // Say why a simulation stopped, once.
  const QString message = qs(s.message);
  if (message != state_label_->property(kShown).toString()) {
    state_label_->setProperty(kShown, message);
    if (message.isEmpty()) return;
    if (s.state == RunState::Failed)
      report(message);
    else
      say(message);
  }
}

void MainWindow::closeEvent(QCloseEvent* event) {
  QSettings settings;
  settings.setValue("window/geometry", saveGeometry());
  settings.setValue("window/state", saveState());
  if (!close_project()) {
    event->ignore();
    return;
  }
  event->accept();
}

}  // namespace ahs::gui
