#pragma once
#include <QAction>
#include <QComboBox>
#include <QSlider>
#include <QLabel>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QSpinBox>

#include "app/build_controller.h"
#include "app/panels.h"
#include "app/simulation_controller.h"
#include "board/board_panel.h"
#include "editor/editor_tabs.h"
#include "memview/memory_panel.h"
#include "memview/terminal_panel.h"
#include "schematic/schematic_panel.h"
#include "wave/wave_panel.h"

namespace ahs::gui {

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;

  // Closes the current project first. Returns false if the user cancelled or the
  // file cannot be read.
  bool open_project(const QString& file);
  bool new_project(const QString& file);
  bool close_project();
  void add_files(const QStringList& files);
  void remove_file(const QString& file);
  // Saves all files, then builds; the simulation is loaded when it succeeds.
  void build();

  const QString& project_file() const { return project_; }
  EditorTabs& editors() { return *editors_; }
  SchematicPanel& schematic() { return *schematic_; }
  BoardPanel& board() { return *board_; }
  PropertiesPanel& properties() { return *properties_; }
  void set_top_module(const QString& top);
  BuildController& builder() { return *builder_; }
  SimulationController& simulation() { return *simulation_; }
  ProjectPanel& project_panel() { return *project_panel_; }
  ProblemsPanel& problems() { return *problems_; }
  SignalsPanel& signal_values() { return *signals_; }
  QPlainTextEdit& log() { return *log_; }
  MemoryPanel& memory() { return *memory_; }
  WavePanel& waves() { return *waves_; }
  TerminalPanel& terminal() { return *terminal_; }

 protected:
  void closeEvent(QCloseEvent* event) override;

 private:
  void create_actions();
  void create_docks();
  void create_status_bar();
  void say(const QString& text);
  void report(const QString& error);
  void show_message(const Message& message);
  int assertions_listed_ = 0;
  void refresh_project();
  void build_finished(const BuildOutcome& outcome);
  void step();
  void run_or_build();
  void apply_speed();
  void choose_theme(const QString& id);
  void show_board_values();
  void choose_wave_signals();
  void open_source(const QString& file, int line = 0, int column = 0);
  bool release_project_file();
  void edit_memory_views(const std::function<void(const std::filesystem::path&)>& change);
  void load_top_ports(const std::filesystem::path& netlist);
  void load_simulation();
  void edit_component(const QString& id);
  void update_actions();
  void update_status();

  QString project_;
  QTabWidget* views_;  // board, schematic, memory and source editors
  BoardPanel* board_;
  SchematicPanel* schematic_;
  std::shared_ptr<const ComponentRegistry> components_;
  std::filesystem::path manifest_;  // of the last successful build, or empty
  QString edited_component_;
  EditorTabs* editors_;
  BuildController* builder_;
  SimulationController* simulation_;
  MemoryPanel* memory_;
  WavePanel* waves_;
  TerminalPanel* terminal_;
  ProjectPanel* project_panel_;
  PropertiesPanel* properties_;
  SignalsPanel* signals_;
  ProblemsPanel* problems_;
  QPlainTextEdit* log_;
  QDockWidget* problems_dock_;
  QDockWidget* log_dock_;

  QAction *new_, *open_, *close_, *add_, *top_, *save_, *save_all_, *settings_, *quit_;
  QAction *build_, *cancel_, *run_, *pause_, *step_, *reset_, *auto_run_;
  bool run_when_built_ = false;
  QSpinBox* step_count_;
  QComboBox* step_unit_;
  QComboBox* speed_;
  QLabel *state_label_, *time_label_, *rate_label_;
};

QString format_simulation_time(Time time);

}  // namespace ahs::gui
