#include "schematic/schematic_panel.h"

#include <QFontDatabase>
#include <QGraphicsItem>
#include <QGraphicsSceneMouseEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>

#include "app/qt_util.h"
#include "app/theme.h"

namespace ahs::gui {

using schematic::NodeKind;

namespace {

constexpr double kMargin = 30;
// Text sizes that fit the character width the layout assumes.
constexpr int kFontPixels = 11;

QFont schematic_font(bool bold = false) {
  QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  font.setPixelSize(kFontPixels);
  font.setBold(bold);
  return font;
}

QPointF qp(const schematic::Point& p) { return {p.x, p.y}; }

class View : public QGraphicsView {
 public:
  using QGraphicsView::QGraphicsView;

 protected:
  void wheelEvent(QWheelEvent* event) override {
    const double factor = std::pow(1.0015, event->angleDelta().y());
    const double scale_now = transform().m11() * factor;
    if (scale_now > 0.05 && scale_now < 8) scale(factor, factor);
    event->accept();
  }
};

}  // namespace

class NodeItem : public QGraphicsItem {
 public:
  void set_palette(const QPalette& palette) {
    palette_ = palette;
    update();
  }

  NodeItem(SchematicPanel* panel, std::size_t index, const schematic::Node& node,
           const schematic::PlacedNode& placed, const QPalette& palette)
      : panel_(panel), index_(index), node_(node), palette_(palette),
        size_(placed.box.width, placed.box.height) {
    for (const schematic::Point& p : placed.ports)
      ports_.push_back(qp(p) - QPointF(placed.box.x, placed.box.y));
    setPos(placed.box.x, placed.box.y);
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    setZValue(1);
    if (node.kind == NodeKind::Instance)
      setToolTip(QObject::tr("%1 : %2\ndouble-click to open").arg(qs(node.name), qs(node.label)));
    else if (node.kind == NodeKind::Cell)
      setToolTip(qs(node.label));
  }

  QRectF boundingRect() const override {
    return QRectF(QPointF(), size_).adjusted(-2, -2, 2, 2);
  }

  void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
    const QRectF box(QPointF(), size_);
    const QColor text = palette_.color(QPalette::Text);
    const QColor line = isSelected() ? palette_.color(QPalette::Highlight) : text;
    painter->setPen(QPen(line, isSelected() ? 2 : 1));
    painter->setFont(schematic_font());

    if (node_.kind == NodeKind::Input || node_.kind == NodeKind::Output) {
      // A flag pointing the way the signal runs.
      QPainterPath flag;
      flag.moveTo(box.topLeft());
      flag.lineTo(box.right() - 8, box.top());
      flag.lineTo(box.right(), box.center().y());
      flag.lineTo(box.right() - 8, box.bottom());
      flag.lineTo(box.bottomLeft());
      flag.closeSubpath();
      painter->setBrush(palette_.color(QPalette::AlternateBase));
      painter->drawPath(flag);
      painter->drawText(box.adjusted(4, 0, -8, 0), Qt::AlignCenter, qs(node_.label));
      return;
    }
    if (node_.kind == NodeKind::Constant) {
      painter->setPen(palette_.color(QPalette::PlaceholderText));
      painter->drawText(box.adjusted(0, 0, -4, 0), Qt::AlignRight | Qt::AlignVCenter,
                        qs(node_.label));
      return;
    }
    const bool instance = node_.kind == NodeKind::Instance;
    painter->setBrush(instance ? palette_.color(QPalette::Button)
                               : palette_.color(QPalette::Base));
    painter->drawRoundedRect(box, instance ? 6 : 2, instance ? 6 : 2);
    painter->setPen(text);
    if (instance) {
      painter->setFont(schematic_font(true));
      painter->drawText(QRectF(0, 3, box.width(), 15), Qt::AlignCenter, qs(node_.name));
      painter->setFont(schematic_font());
      painter->setPen(palette_.color(QPalette::PlaceholderText));
      painter->drawText(QRectF(0, 18, box.width(), 15), Qt::AlignCenter, qs(node_.label));
      painter->setPen(text);
    } else {
      painter->setFont(schematic_font(true));
      painter->drawText(QRectF(0, 3, box.width(), 16), Qt::AlignCenter, qs(node_.label));
      painter->setFont(schematic_font());
    }
    for (std::size_t i = 0; i < node_.ports.size(); ++i) {
      const schematic::Port& p = node_.ports[i];
      const QRectF row(4, ports_[i].y() - 8, box.width() - 8, 16);
      painter->drawText(row, (p.output ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter,
                        qs(p.name));
    }
  }

 protected:
  QVariant itemChange(GraphicsItemChange change, const QVariant& value) override {
    if (change == ItemPositionHasChanged) {
      moved_ = true;
      panel_->node_moved(index_, pos());
    }
    return QGraphicsItem::itemChange(change, value);
  }
  void mousePressEvent(QGraphicsSceneMouseEvent* event) override {
    moved_ = false;
    QGraphicsItem::mousePressEvent(event);
    panel_->node_clicked(index_);
  }
  void mouseReleaseEvent(QGraphicsSceneMouseEvent* event) override {
    QGraphicsItem::mouseReleaseEvent(event);
    if (moved_) panel_->node_dropped(index_);
    moved_ = false;
  }
  void mouseDoubleClickEvent(QGraphicsSceneMouseEvent*) override {
    if (node_.kind != NodeKind::Instance) return;
    // Opening another level deletes this item, so not from within its handler.
    SchematicPanel* panel = panel_;
    const QString name = qs(node_.name);
    QMetaObject::invokeMethod(panel, [panel, name] { panel->open_node(name); },
                              Qt::QueuedConnection);
  }

 private:
  SchematicPanel* panel_;
  std::size_t index_;
  schematic::Node node_;
  QPalette palette_;
  QSizeF size_;
  std::vector<QPointF> ports_;
  bool moved_ = false;
};

// All wires of a net with its labels.
class WireItem : public QGraphicsItem {
 public:
  WireItem(const schematic::Net& net, bool constant, const QPalette& palette)
      : net_(net), constant_(constant), palette_(palette) {
    setAcceptHoverEvents(true);
    show_value({});
  }

  void set_route(const schematic::Wire& wire, const schematic::Layout& layout) {
    prepareGeometryChange();
    path_ = QPainterPath();
    for (const schematic::Line& l : wire.lines) {
      path_.moveTo(qp(l.from));
      path_.lineTo(qp(l.to));
    }
    junctions_.clear();
    for (const schematic::Point& p : wire.junctions) junctions_.push_back(qp(p));
    driver_ = qp(layout.nodes[net_.driver.node].ports[net_.driver.port]);
    slices_.clear();
    for (const schematic::Sink& s : net_.sinks) {
      if (s.width == net_.width) continue;
      QString text = QString::number(s.lsb + s.width - 1);
      if (s.width > 1) text += ":" + QString::number(s.lsb);
      slices_.push_back(
          {qp(layout.nodes[s.terminal.node].ports[s.terminal.port]), "[" + text + "]"});
    }
    bounds_ = path_.boundingRect();
    bounds_ |= label_rect();
    for (const auto& slice : slices_) bounds_ |= slice_rect(slice.first);
    bounds_.adjust(-4, -4, 4, 4);
    update();
  }

  // An empty value: the signal cannot be read.
  void show_value(const Value& value) {
    if (value == value_ && !toolTip().isEmpty()) return;
    value_ = value;
    QString tip = net_.name.empty() ? QObject::tr("unnamed net") : qs(net_.name);
    tip += QObject::tr(", %n bit(s)", nullptr, static_cast<int>(net_.width));
    if (value_.width()) {
      tip += "\n" + format_value(value_);
      if (value_.width() > 1 && value_.width() <= 64)
        tip += QStringLiteral(" = %1").arg(value_.to_uint64());
    }
    setToolTip(tip);
    prepareGeometryChange();
    bounds_ |= label_rect().adjusted(-4, -4, 4, 4);
    update();
  }

  void set_palette(const QPalette& palette) {
    palette_ = palette;
    update();
  }

  QString value_text() const { return value_.width() ? format_value(value_) : QString(); }
  const schematic::Net& net() const { return net_; }

  QRectF boundingRect() const override { return bounds_; }

  // Hovering reacts to the wires, not to the area between them.
  QPainterPath shape() const override {
    QPainterPathStroker stroker;
    stroker.setWidth(8);
    return stroker.createStroke(path_);
  }

  void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
    const bool bus = net_.width > 1;
    QColor color = palette_.color(QPalette::PlaceholderText);
    if (value_.width() == 1 && !bus)
      color = value_.bit(0) ? theme().high : theme().low;
    else if (value_.width())
      color = theme().bus;
    painter->setPen(QPen(color, bus ? 3 : 1.5, Qt::SolidLine, Qt::SquareCap));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path_);
    painter->setBrush(color);
    painter->setPen(Qt::NoPen);
    for (const QPointF& p : junctions_) painter->drawEllipse(p, bus ? 3.5 : 3, bus ? 3.5 : 3);

    painter->setFont(schematic_font());
    if (!label().isEmpty()) {
      QColor back = palette_.color(QPalette::Base);
      back.setAlpha(215);
      painter->fillRect(label_rect(), back);
    }
    painter->setPen(color.darker(palette_.color(QPalette::Base).lightness() > 128 ? 130 : 70));
    painter->drawText(label_rect(), Qt::AlignLeft | Qt::AlignBottom, label());
    painter->setPen(palette_.color(QPalette::Text));
    for (const auto& [at, text] : slices_)
      painter->drawText(slice_rect(at), Qt::AlignRight | Qt::AlignBottom, text);
  }

 private:
  // The width of a bus and its value; single bits show theirs by color.
  QString label() const {
    // A constant says what it is itself.
    if (net_.width == 1 || constant_) return {};
    QString text = QStringLiteral("[%1:0]").arg(net_.width - 1);
    if (value_.width()) {
      QString value = format_value(value_);
      if (value.size() > 18) value = QString::fromUtf8("0x…") + value.right(12);
      text += " " + value;
    }
    return text;
  }
  QRectF label_rect() const {
    const double width = QFontMetricsF(schematic_font()).horizontalAdvance(label()) + 2;
    return {driver_.x() + 4, driver_.y() - 15, width, 14};
  }
  static QRectF slice_rect(const QPointF& sink) {
    return {sink.x() - 52, sink.y() - 14, 50, 13};
  }

  schematic::Net net_;
  bool constant_;
  QPalette palette_;
  Value value_;
  QPainterPath path_;
  std::vector<QPointF> junctions_;
  std::vector<std::pair<QPointF, QString>> slices_;
  QPointF driver_;
  QRectF bounds_;
};

SchematicPanel::SchematicPanel(QWidget* parent)
    : QWidget(parent), scene_(new QGraphicsScene(this)), view_(new View(scene_)),
      breadcrumb_(new QHBoxLayout), show_logic_(new QCheckBox(tr("Show logic"))) {
  view_->setRenderHint(QPainter::Antialiasing);
  view_->setDragMode(QGraphicsView::ScrollHandDrag);
  view_->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
  view_->setFrameShape(QFrame::NoFrame);

  show_logic_->setChecked(true);
  show_logic_->setToolTip(tr("Draw every operator and register, or all logic as one block"));
  auto* fit_button = new QPushButton(tr("Fit"));
  auto* reset_button = new QPushButton(tr("Reset Layout"));
  reset_button->setToolTip(tr("Forget the positions of the blocks moved in this module"));
  connect(show_logic_, &QCheckBox::toggled, this, [this] { rebuild(); });
  connect(fit_button, &QPushButton::clicked, this, [this] { fit(); });
  connect(reset_button, &QPushButton::clicked, this, [this] { reset_positions(); });

  auto* bar = new QHBoxLayout;
  bar->setContentsMargins(6, 4, 6, 4);
  bar->addLayout(breadcrumb_);
  bar->addStretch();
  bar->addWidget(show_logic_);
  bar->addWidget(fit_button);
  bar->addWidget(reset_button);
  auto* all = new QVBoxLayout(this);
  all->setContentsMargins(0, 0, 0, 0);
  all->setSpacing(0);
  all->addLayout(bar);
  all->addWidget(view_);
}

// The scene is destroyed with the panel; its items call back while they live.
SchematicPanel::~SchematicPanel() { scene_->clear(); }

void SchematicPanel::load(const std::filesystem::path& netlist,
                          const std::filesystem::path& positions) {
  const std::vector<Level> before = levels_;
  netlist_ = schematic::Netlist::load(netlist);
  positions_file_ = positions;
  positions_ = schematic::load_positions(positions);
  levels_ = {{netlist_->top(), netlist_->top()}};
  // Return to where the user was, as far as it still exists.
  if (!before.empty() && before.front().instance == netlist_->top()) {
    for (std::size_t i = 1; i < before.size(); ++i) {
      const std::string module =
          netlist_->child_module(levels_.back().module, before[i].instance);
      if (module.empty()) break;
      levels_.push_back({before[i].instance, module});
    }
  }
  rebuild();
}

void SchematicPanel::clear() {
  netlist_.reset();
  levels_.clear();
  rebuild();
}

QString SchematicPanel::instance_path() const {
  QString path;
  for (const Level& l : levels_) path += (path.isEmpty() ? "" : ".") + qs(l.instance);
  return path;
}

void SchematicPanel::show_instance(const QString& path) {
  if (!netlist_) return;
  const std::string wanted = path.toStdString();
  std::vector<Level> levels{{netlist_->top(), netlist_->top()}};
  std::string at = netlist_->top();
  while (at != wanted) {
    if (!wanted.starts_with(at + ".")) return;
    // Instance names may contain dots: try every prefix of what is left.
    const std::string rest = wanted.substr(at.size() + 1);
    std::string name, module;
    for (std::size_t dot = rest.find('.');; dot = rest.find('.', dot + 1)) {
      name = rest.substr(0, dot);
      module = netlist_->child_module(levels.back().module, name);
      if (!module.empty() || dot == std::string::npos) break;
    }
    if (module.empty()) return;
    levels.push_back({name, module});
    at += "." + name;
  }
  levels_ = std::move(levels);
  rebuild();
}

void SchematicPanel::open_node(const QString& node) {
  if (!netlist_ || levels_.empty()) return;
  const std::string name = node.toStdString();
  const std::string module = netlist_->child_module(levels_.back().module, name);
  if (module.empty()) return;
  levels_.push_back({name, module});
  rebuild();
}

void SchematicPanel::set_show_logic(bool show) { show_logic_->setChecked(show); }

void SchematicPanel::restyle() {
  view_->setBackgroundBrush(theme().canvas);
  for (NodeItem* node : nodes_) node->set_palette(palette());
  for (WireItem* wire : wires_) wire->set_palette(palette());
}

void SchematicPanel::rebuild() {
  scene_->clear();
  nodes_.clear();
  wires_.clear();
  probes_.clear();
  net_probes_.clear();
  values_.clear();
  graph_ = {};
  layout_ = {};
  update_breadcrumb();
  show_logic_->setEnabled(netlist_.has_value());
  if (netlist_ && !levels_.empty()) {
    const std::string& module = levels_.back().module;
    graph_ = netlist_->graph(module, show_logic_->isChecked());
    layout_ = schematic::layout(graph_);
    const auto chosen = positions_.find(schematic::Netlist::title(module));
    if (chosen != positions_.end()) {
      for (std::size_t i = 0; i < graph_.nodes.size(); ++i) {
        const auto at = chosen->second.find(graph_.nodes[i].name);
        if (at != chosen->second.end())
          schematic::move_node(graph_, layout_, i, at->second);
      }
    }
    const std::string prefix = instance_path().toStdString() + ".";
    for (std::size_t n = 0; n < graph_.nets.size(); ++n) {
      const bool constant =
          graph_.nodes[graph_.nets[n].driver.node].kind == NodeKind::Constant;
      wires_.push_back(new WireItem(graph_.nets[n], constant, palette()));
      scene_->addItem(wires_.back());
      update_wire(n);
      const std::size_t first = probes_.size();
      for (const schematic::Probe& p : graph_.nets[n].probes)
        probes_.push_back(prefix + p.signal);
      net_probes_.push_back({first, probes_.size()});
    }
    for (std::size_t i = 0; i < graph_.nodes.size(); ++i) {
      auto* item = new NodeItem(this, i, graph_.nodes[i], layout_.nodes[i], palette());
      nodes_.push_back(item);
      scene_->addItem(item);
    }
    if (graph_.logic_collapsed && show_logic_->isChecked())
      Q_EMIT message(tr("%1 has too much logic to draw; it is shown as one block")
                         .arg(qs(schematic::Netlist::title(module))));
  }
  fit();
  Q_EMIT probes_changed();
}

void SchematicPanel::update_breadcrumb() {
  while (QLayoutItem* item = breadcrumb_->takeAt(0)) {
    if (item->widget()) item->widget()->deleteLater();
    delete item;
  }
  if (levels_.empty()) {
    breadcrumb_->addWidget(new QLabel(tr("Build the project to see its schematic.")));
    return;
  }
  QString path;
  for (std::size_t i = 0; i < levels_.size(); ++i) {
    path += (i ? "." : "") + qs(levels_[i].instance);
    if (i) breadcrumb_->addWidget(new QLabel(QString::fromUtf8("›")));
    auto* button = new QToolButton;
    button->setObjectName(QStringLiteral("breadcrumb"));
    button->setText(qs(levels_[i].instance));
    button->setToolTip(qs(schematic::Netlist::title(levels_[i].module)));
    button->setAutoRaise(true);
    button->setCheckable(true);
    button->setChecked(i + 1 == levels_.size());
    connect(
        button, &QToolButton::clicked, this, [this, path] { show_instance(path); },
        Qt::QueuedConnection);
    breadcrumb_->addWidget(button);
  }
}

void SchematicPanel::update_wire(std::size_t net) {
  wires_[net]->set_route(layout_.wires[net], layout_);
}

void SchematicPanel::fit() {
  if (nodes_.empty()) {
    scene_->setSceneRect({});
    return;
  }
  const QRectF area =
      scene_->itemsBoundingRect().adjusted(-kMargin, -kMargin, kMargin, kMargin);
  scene_->setSceneRect(area);
  view_->resetTransform();
  const double scale =
      std::min(view_->viewport()->width() / area.width(),
               view_->viewport()->height() / area.height());
  // Small schematics are not blown up.
  const double used = std::clamp(scale, 0.05, 1.3);
  view_->scale(used, used);
  view_->centerOn(area.center());
}

void SchematicPanel::node_moved(std::size_t node, const QPointF& to) {
  if (node >= nodes_.size()) return;
  schematic::move_node(graph_, layout_, node, {to.x(), to.y()});
  for (std::size_t n = 0; n < graph_.nets.size(); ++n) {
    const schematic::Net& net = graph_.nets[n];
    if (net.driver.node == node ||
        std::any_of(net.sinks.begin(), net.sinks.end(),
                    [&](const schematic::Sink& s) { return s.terminal.node == node; }))
      update_wire(n);
  }
}

void SchematicPanel::node_dropped(std::size_t node) {
  if (node >= nodes_.size() || levels_.empty()) return;
  scene_->setSceneRect(
      scene_->itemsBoundingRect().adjusted(-kMargin, -kMargin, kMargin, kMargin));
  const std::string& name = graph_.nodes[node].name;
  // Names the tools invent change from build to build.
  if (name.starts_with("$")) return;
  positions_[schematic::Netlist::title(levels_.back().module)][name] = {
      layout_.nodes[node].box.x, layout_.nodes[node].box.y};
  try {
    schematic::save_positions(positions_file_, positions_);
  } catch (const std::exception& e) {
    Q_EMIT message(QString::fromUtf8(e.what()));
  }
}

void SchematicPanel::reset_positions() {
  if (levels_.empty()) return;
  if (positions_.erase(schematic::Netlist::title(levels_.back().module))) {
    try {
      schematic::save_positions(positions_file_, positions_);
    } catch (const std::exception& e) {
      Q_EMIT message(QString::fromUtf8(e.what()));
    }
  }
  const std::vector<Value> values = values_;
  rebuild();
  set_values(values);
}

void SchematicPanel::node_clicked(std::size_t node) {
  if (node >= graph_.nodes.size()) return;
  const schematic::Node& n = graph_.nodes[node];
  Properties p;
  p << qMakePair(tr("Name"), qs(n.name)) << qMakePair(tr("Kind"), qs(n.label));
  for (const schematic::Port& port : n.ports)
    p << qMakePair(port.name.empty() ? tr("value") : qs(port.name),
                   QStringLiteral("%1, %2 bit")
                       .arg(port.output ? tr("output") : tr("input"))
                       .arg(port.width));
  Q_EMIT selected(p);
}

void SchematicPanel::set_values(const std::vector<Value>& values) {
  values_ = values;
  apply_values();
}

void SchematicPanel::apply_values() {
  const bool complete = values_.size() == probes_.size();
  for (std::size_t n = 0; n < wires_.size(); ++n) {
    const schematic::Net& net = graph_.nets[n];
    Value shown;
    const auto [first, end] = net_probes_[n];
    for (std::size_t i = first; complete && i < end; ++i) {
      const Value& signal = values_[i];
      const std::uint32_t lsb = net.probes[i - first].lsb;
      if (signal.width() < lsb + net.width) continue;
      shown = Value(net.width);
      for (std::uint32_t b = 0; b < net.width; ++b) shown.set_bit(b, signal.bit(lsb + b));
      break;
    }
    wires_[n]->show_value(shown);
  }
}

QGraphicsItem* SchematicPanel::node_item(const QString& node) const {
  for (std::size_t i = 0; i < nodes_.size(); ++i)
    if (qs(graph_.nodes[i].name) == node) return nodes_[i];
  return nullptr;
}

QStringList SchematicPanel::node_names() const {
  QStringList names;
  for (const schematic::Node& n : graph_.nodes) names << qs(n.name);
  return names;
}

QString SchematicPanel::net_value(const QString& node, const QString& port) const {
  for (std::size_t n = 0; n < wires_.size(); ++n) {
    const schematic::Node& driver = graph_.nodes[graph_.nets[n].driver.node];
    if (qs(driver.name) == node &&
        (port.isEmpty() || qs(driver.ports[graph_.nets[n].driver.port].name) == port))
      return wires_[n]->value_text();
  }
  return {};
}

}  // namespace ahs::gui
