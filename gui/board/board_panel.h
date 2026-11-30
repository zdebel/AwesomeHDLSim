// The board editor: components dragged from a palette, wires drawn between pins,
// and the running components operated with the mouse. Every change is written to
// the project file at once.
#pragma once
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QLabel>
#include <QListWidget>
#include <QMap>
#include <QPushButton>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "awesomehdlsim/board.h"
#include "awesomehdlsim/component_view.h"
#include "awesomehdlsim/project_document.h"

namespace ahs::gui {

class BlockItem;
class BoardWireItem;

// A port of the design, as the board shows it.
struct TopPort {
  QString name;
  bool output = false;
  std::uint32_t width = 1;
};

class BoardPanel : public QWidget {
  Q_OBJECT
 public:
  explicit BoardPanel(QWidget* parent = nullptr);
  ~BoardPanel() override;

  // Loads the view plugins of the component directory next to the registry.
  void set_registry(std::shared_ptr<const ComponentRegistry> registry,
                    const std::filesystem::path& directory);
  // Shows the board of a project; an empty path clears it.
  void show_project(const QString& project_file);
  // The ports of the top module of the last build, empty before one.
  void set_top_ports(const QString& top, std::vector<TopPort> ports);

  // --- Editing. Each returns false and reports why if it cannot be done. ---

  // Called before the project file is written; returning false cancels.
  std::function<bool()> before_edit;
  // Asked which bits to use when the widths of a connection differ: the lowest
  // bit of the wider side, suggested one given. Defaults to an input dialog.
  std::function<std::optional<int>(const QString& question, int suggested, int maximum)>
      ask_bit;

  // Returns the id of the new component, empty on failure.
  QString add_component(const QString& type, const QPointF& at = QPointF());
  bool remove_component(const QString& id);
  // Ends are "name.port" or "name.port[high:low]"; either may be given first.
  bool connect_ends(const QString& a, const QString& b);
  bool remove_wire(const QString& from, const QString& to);
  bool set_parameter(const QString& id, const QString& name, const QString& value);
  void delete_selection();

  // --- Running. ---

  void set_states(const std::vector<Board::ComponentInfo>& components,
                  const std::vector<ComponentState>& states,
                  const std::vector<std::shared_ptr<const ComponentFrame>>& frames);

  // The values of the sources of wires, by "name.port": outputs of components
  // and ports of the design. Wires and pins light up accordingly.
  void set_values(const QMap<QString, Value>& values);
  // While running, signals that are high flow along their wires.
  void set_running(bool running);

  // --- Playing. ---

  // Adds a suitable component to every unwired port of the design: a clock,
  // buttons, switches, LEDs, displays... Returns how many were added.
  int auto_connect();
  // The key operating a button or switch, empty if it has none.
  QString key_of(const QString& id) const { return keys_.value(id); }
  // A key was pressed or let go on the board. Returns whether it did something.
  bool key(int code, bool down);
  void release_keys();
  bool key_of_code(int code) const;
  // Shows the whole board, never larger than life. It stays fitted to the
  // window until the user zooms or pans.
  void fit();
  void keep_view() { auto_fit_ = false; }
  void view_resized() {
    if (auto_fit_) fit();
  }
  // The colors have changed.
  void restyle() { rebuild(); }

  // --- Access for the tests and the main window. ---

  QGraphicsView* view() const { return view_; }
  QListWidget* palette_list() const { return palette_; }
  QStringList component_ids() const;
  int wire_count() const { return static_cast<int>(overview_.wires.size()); }
  // Where a pin is drawn, in scene coordinates.
  std::optional<QPointF> pin_position(const QString& name, const QString& port) const;
  QGraphicsItem* block(const QString& name) const;
  ComponentState state_of(const QString& id) const;
  // Type, parameters and current texts of a component.
  const ComponentType* component_type(const QString& id) const;
  ParamTexts parameter_texts(const QString& id) const;

  // Called by the items and the view.
  void block_dropped(const QString& name, const QPointF& at);
  void block_moved();
  void block_selected(const QString& name);
  void send(const QString& id, const ComponentCommand& command);
  void begin_wire(const QString& pin, const QPointF& at);
  void drag_wire(const QPointF& to);
  void finish_wire(const QPointF& at);

 Q_SIGNALS:
  // The board changed in a way the simulation must be rebuilt for.
  void board_changed();
  // The space bar: run or pause.
  void run_toggle_requested();
  void command(const QString& id, const ahs::ComponentCommand& command);
  // A component was selected, or nothing (empty).
  void component_selected(const QString& id);
  void message(const QString& text);
  void error(const QString& text);

 private:
  struct PortSpec {
    bool output;
    std::uint32_t width;
  };
  struct ViewPlugin {
    const ComponentViewType* type;
  };

  void reload();
  void rebuild();
  void apply_states();
  bool edit(const std::function<void(const std::filesystem::path&)>& change, bool rebuild_session);
  std::optional<PortSpec> port_spec(const Endpoint& end) const;
  std::vector<ComponentPort> ports_of(const ProjectOverview::Component& component,
                                      QString* error = nullptr) const;
  const ProjectOverview::Component* find_component(const QString& id) const;
  void route_wires();
  void assign_keys();
  void show_values();
  void animate();
  QString pin_at(const QPointF& at) const;

  QListWidget* palette_;
  QGraphicsScene* scene_;
  QGraphicsView* view_;
  std::shared_ptr<const ComponentRegistry> registry_;
  std::map<std::string, const ComponentViewType*> views_;
  std::vector<void*> view_handles_;

  QString project_;
  ProjectOverview overview_;
  QString top_;
  std::vector<TopPort> top_ports_;
  std::map<QString, BlockItem*> blocks_;
  // What the running components show, by id.
  std::map<QString, std::pair<ComponentState, std::shared_ptr<const ComponentFrame>>> shown_;
  std::vector<BoardWireItem*> wires_;
  QGraphicsPathItem* rubber_ = nullptr;
  QString wire_start_;
  QPushButton* connect_;
  QMap<QString, QString> keys_;  // component id -> key
  QMap<int, QString> held_;      // key code -> button held with it
  QMap<QString, Value> values_;
  QTimer animation_;
  bool auto_fit_ = true;
  double flow_ = 0;  // phase of the moving dashes
};

}  // namespace ahs::gui
