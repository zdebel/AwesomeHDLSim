// The schematic of one instance of the design, with live values, drill-down into
// child instances and blocks that can be moved.
#pragma once
#include <QCheckBox>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QStringList>
#include <QWidget>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "app/panels.h"
#include "awesomehdlsim/schematic.h"
#include "awesomehdlsim/schematic_layout.h"
#include "awesomehdlsim/value.h"

namespace ahs::gui {

class NodeItem;
class WireItem;

class SchematicPanel : public QWidget {
  Q_OBJECT
 public:
  explicit SchematicPanel(QWidget* parent = nullptr);
  ~SchematicPanel() override;

  // Reads a netlist and shows the instance shown before, or else the top.
  void load(const std::filesystem::path& netlist, const std::filesystem::path& positions);
  void clear();
  // "top.u_x.u_c". Does nothing if there is no such instance.
  void show_instance(const QString& path);
  // The instance shown, empty if none.
  QString instance_path() const;
  void set_show_logic(bool show);
  void reset_positions();
  void fit();
  // The colors have changed.
  void restyle();

  // The signals whose values the view wants, and their values in that order.
  std::vector<std::string> probe_paths() const { return probes_; }
  void set_values(const std::vector<Value>& values);

  // Access by node name, for the tests and for the items.
  QGraphicsItem* node_item(const QString& node) const;
  QStringList node_names() const;
  // Follows a double click: into a child instance.
  void open_node(const QString& node);
  // The value shown on the net driven by this port of a node, empty if none.
  QString net_value(const QString& node, const QString& port = QString()) const;
  QGraphicsView* view() const { return view_; }

  // Called by the items.
  void node_moved(std::size_t node, const QPointF& to);
  void node_dropped(std::size_t node);
  void node_clicked(std::size_t node);

 Q_SIGNALS:
  void probes_changed();
  void selected(const ahs::gui::Properties& properties);
  void message(const QString& text);

 private:
  struct Level {
    std::string instance;  // name within the level above, or the top module
    std::string module;
  };
  void rebuild();
  void update_breadcrumb();
  void update_wire(std::size_t net);
  void apply_values();

  QGraphicsScene* scene_;
  QGraphicsView* view_;
  QHBoxLayout* breadcrumb_;
  QCheckBox* show_logic_;

  std::optional<schematic::Netlist> netlist_;
  std::filesystem::path positions_file_;
  schematic::Positions positions_;
  std::vector<Level> levels_;  // from the top to the instance shown
  schematic::Graph graph_;
  schematic::Layout layout_;
  std::vector<NodeItem*> nodes_;
  std::vector<WireItem*> wires_;
  std::vector<std::string> probes_;
  std::vector<std::pair<std::size_t, std::size_t>> net_probes_;  // range in probes_
  std::vector<Value> values_;
};

}  // namespace ahs::gui
