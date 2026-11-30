#include "board/board_panel.h"

#include <dlfcn.h>

#include <QDrag>
#include <QDragEnterEvent>
#include <QFontDatabase>
#include <QGraphicsItem>
#include <QGraphicsSceneMouseEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <QWheelEvent>
#include <algorithm>

#include "app/qt_util.h"

namespace ahs::gui {

namespace {

const char* const kMime = "application/x-ahs-component";
constexpr double kPitch = 20;
constexpr double kHeader = 22;
constexpr double kPinReach = 8;
constexpr int kBlockType = QGraphicsItem::UserType + 1;
constexpr int kWireType = QGraphicsItem::UserType + 2;
// Where components go that have not been put anywhere.
constexpr double kSourceColumn = 20, kSinkColumn = 420, kFirstRow = 40;

QFont board_font(bool bold = false) {
  QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
  font.setPixelSize(12);
  font.setBold(bold);
  return font;
}

QString end_text(const QString& name, const QString& port, int low, int width, int port_width) {
  QString text = name + "." + port;
  if (width == port_width) return text;
  if (width == 1) return text + QStringLiteral("[%1]").arg(low);
  return text + QStringLiteral("[%1:%2]").arg(low + width - 1).arg(low);
}

class Canvas : public QGraphicsView {
 public:
  Canvas(BoardPanel* panel, QGraphicsScene* scene) : QGraphicsView(scene), panel_(panel) {
    setAcceptDrops(true);
  }

 protected:
  void wheelEvent(QWheelEvent* event) override {
    const double factor = std::pow(1.0015, event->angleDelta().y());
    const double now = transform().m11() * factor;
    if (now > 0.2 && now < 5) scale(factor, factor);
    event->accept();
  }
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
      panel_->delete_selection();
    else
      QGraphicsView::keyPressEvent(event);
  }
  void dragEnterEvent(QDragEnterEvent* event) override {
    if (event->mimeData()->hasFormat(kMime)) event->acceptProposedAction();
  }
  void dragMoveEvent(QDragMoveEvent* event) override {
    if (event->mimeData()->hasFormat(kMime)) event->acceptProposedAction();
  }
  void dropEvent(QDropEvent* event) override {
    if (!event->mimeData()->hasFormat(kMime)) return;
    panel_->add_component(QString::fromUtf8(event->mimeData()->data(kMime)),
                          mapToScene(event->position().toPoint()));
    event->acceptProposedAction();
  }

 private:
  BoardPanel* panel_;
};

class Palette : public QListWidget {
 protected:
  QStringList mimeTypes() const override { return {QString::fromLatin1(kMime)}; }
  QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override {
    if (items.isEmpty()) return nullptr;
    auto* data = new QMimeData;
    data->setData(kMime, items.first()->data(Qt::UserRole).toString().toUtf8());
    return data;
  }
};

}  // namespace

// The design or a component: a box with a title, pins on both sides and, for a
// component, the area its view draws.
class BlockItem : public QGraphicsItem, public ComponentViewContext {
 public:
  struct Pin {
    QString port;
    bool output;
    std::uint32_t width;
    QPointF at;  // local
  };

  BlockItem(BoardPanel* panel, QString name, QString title, const std::vector<TopPort>& ports,
            ComponentView* view, const ComponentViewType* view_type, const QPalette& palette)
      : panel_(panel), name_(std::move(name)), title_(std::move(title)), view_(view),
        view_type_(view_type), palette_(palette) {
    const QFontMetricsF metrics(board_font());
    double left = 0, right = 0;
    int inputs = 0, outputs = 0;
    for (const TopPort& p : ports) {
      const double w = metrics.horizontalAdvance(label(p.name, p.width));
      (p.output ? right : left) = std::max(p.output ? right : left, w);
      (p.output ? outputs : inputs)++;
    }
    const QSizeF body = view_ ? view_->size() : QSizeF(0, 0);
    // A component with a view keeps its port names beside the drawing.
    const double width =
        std::max({QFontMetricsF(board_font(true)).horizontalAdvance(title_) + 20,
                  left + right + 30 + (view_ ? body.width() : 0), 90.0});
    const double rows = std::max({inputs, outputs, 1});
    const double height = kHeader + std::max(rows * kPitch + 4, body.height());
    size_ = {width, height};
    body_ = QPointF(std::clamp((width - body.width()) / 2, left + 12, width), kHeader);
    int in = 0, out = 0;
    for (const TopPort& p : ports) {
      const int row = p.output ? out++ : in++;
      pins_.push_back({p.name, p.output, p.width,
                       {p.output ? width : 0, kHeader + row * kPitch + kPitch / 2}});
    }
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    setZValue(1);
  }
  ~BlockItem() override {
    if (view_) view_type_->destroy(view_);
  }

  int type() const override { return kBlockType; }
  const QString& name() const { return name_; }
  const std::vector<Pin>& pins() const { return pins_; }
  const ComponentState& state() const { return state_; }
  bool is_component() const { return view_ != nullptr; }
  QPointF view_origin() const { return body_; }

  void set_state(const ComponentState& state) {
    if (state == state_) return;
    state_ = state;
    update();
  }
  void set_frame(const std::shared_ptr<const ComponentFrame>& frame) {
    if (!view_ || frame == frame_) return;
    frame_ = frame;
    view_->set_frame(frame_.get());
    update();
  }

  void send(const ComponentCommand& command) override { panel_->send(name_, command); }

  QRectF boundingRect() const override {
    return QRectF(QPointF(), size_).adjusted(-7, -3, 7, 3);
  }

  void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
    const QRectF box(QPointF(), size_);
    const QColor text = palette_.color(QPalette::Text);
    painter->setPen(QPen(isSelected() ? palette_.color(QPalette::Highlight) : text,
                         isSelected() ? 2 : 1));
    painter->setBrush(view_ ? palette_.color(QPalette::Base) : palette_.color(QPalette::Button));
    painter->drawRoundedRect(box, 6, 6);
    painter->setFont(board_font(true));
    painter->setPen(text);
    painter->drawText(QRectF(0, 3, size_.width(), kHeader - 4), Qt::AlignCenter, title_);
    painter->setFont(board_font());
    if (view_) {
      painter->save();
      painter->translate(body_);
      view_->paint(*painter, palette_, state_);
      painter->restore();
    }
    for (const Pin& p : pins_) {
      painter->setPen(text);
      const QRectF row(8, p.at.y() - 9, size_.width() - 16, 18);
      painter->drawText(row, (p.output ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter,
                        label(p.port, p.width));
      painter->setBrush(palette_.color(QPalette::Highlight));
      painter->drawEllipse(p.at, 4.5, 4.5);
    }
  }

 protected:
  QVariant itemChange(GraphicsItemChange change, const QVariant& value) override {
    if (change == ItemPositionHasChanged) {
      moved_ = true;
      panel_->block_moved();
    }
    return QGraphicsItem::itemChange(change, value);
  }
  void mousePressEvent(QGraphicsSceneMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) {
      for (const Pin& p : pins_) {
        if (QLineF(event->pos(), p.at).length() > kPinReach) continue;
        wiring_ = true;
        panel_->begin_wire(name_ + "." + p.port, mapToScene(p.at));
        event->accept();
        return;
      }
      if (view_ && !state_.empty() && view_->press(event->pos() - body_, state_, *this)) {
        pressed_ = true;
        update();
        event->accept();
        return;
      }
    }
    moved_ = false;
    QGraphicsItem::mousePressEvent(event);
    panel_->block_selected(name_);
  }
  void mouseMoveEvent(QGraphicsSceneMouseEvent* event) override {
    if (wiring_)
      panel_->drag_wire(event->scenePos());
    else if (!pressed_)
      QGraphicsItem::mouseMoveEvent(event);
  }
  void mouseReleaseEvent(QGraphicsSceneMouseEvent* event) override {
    if (wiring_) {
      wiring_ = false;
      // Finishing may rebuild the board and delete this item: do it afterwards.
      BoardPanel* panel = panel_;
      const QPointF at = event->scenePos();
      QMetaObject::invokeMethod(panel, [panel, at] { panel->finish_wire(at); },
                                Qt::QueuedConnection);
      return;
    }
    if (pressed_) {
      pressed_ = false;
      view_->release(*this);
      update();
      return;
    }
    QGraphicsItem::mouseReleaseEvent(event);
    if (!moved_) return;
    moved_ = false;
    BoardPanel* panel = panel_;
    const QString name = name_;
    const QPointF at = pos();
    QMetaObject::invokeMethod(panel, [panel, name, at] { panel->block_dropped(name, at); },
                              Qt::QueuedConnection);
  }

 private:
  static QString label(const QString& port, std::uint32_t width) {
    return width > 1 ? QStringLiteral("%1[%2:0]").arg(port).arg(width - 1) : port;
  }

  BoardPanel* panel_;
  QString name_, title_;
  ComponentView* view_;
  const ComponentViewType* view_type_;
  QPalette palette_;
  ComponentState state_;
  std::shared_ptr<const ComponentFrame> frame_;
  std::vector<Pin> pins_;
  QSizeF size_;
  QPointF body_;
  bool wiring_ = false, pressed_ = false, moved_ = false;
};

class BoardWireItem : public QGraphicsPathItem {
 public:
  BoardWireItem(QString from, QString to, std::uint32_t width, const QPalette& palette)
      : from(std::move(from)), to(std::move(to)), width_(width), palette_(palette) {
    setFlag(ItemIsSelectable);
    setToolTip(this->from + QString::fromUtf8(" → ") + this->to);
  }
  int type() const override { return kWireType; }

  void route(const QPointF& a, const QPointF& b) {
    QPainterPath path(a);
    const double stub = 14;
    if (b.x() >= a.x() + 2 * stub) {
      const double middle = (a.x() + b.x()) / 2;
      path.lineTo(middle, a.y());
      path.lineTo(middle, b.y());
    } else {
      const double between = std::abs(b.y() - a.y()) > 50 ? (a.y() + b.y()) / 2
                                                          : std::max(a.y(), b.y()) + 55;
      path.lineTo(a.x() + stub, a.y());
      path.lineTo(a.x() + stub, between);
      path.lineTo(b.x() - stub, between);
      path.lineTo(b.x() - stub, b.y());
    }
    path.lineTo(b);
    setPath(path);
  }

  QPainterPath shape() const override {
    QPainterPathStroker stroker;
    stroker.setWidth(10);
    return stroker.createStroke(path());
  }

  void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
    const QColor color = isSelected() ? palette_.color(QPalette::Highlight)
                                      : palette_.color(QPalette::PlaceholderText);
    painter->setPen(QPen(color, (width_ > 1 ? 3.5 : 1.8) + (isSelected() ? 1 : 0)));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path());
  }

  const QString from, to;

 private:
  std::uint32_t width_;
  QPalette palette_;
};

// -----------------------------------------------------------------------------

BoardPanel::BoardPanel(QWidget* parent)
    : QWidget(parent), palette_(new Palette), scene_(new QGraphicsScene(this)),
      view_(new Canvas(this, scene_)) {
  view_->setRenderHint(QPainter::Antialiasing);
  view_->setFrameShape(QFrame::NoFrame);
  view_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  palette_->setDragEnabled(true);
  palette_->setFixedWidth(160);
  palette_->setToolTip(tr("Drag a component onto the board, or double-click it"));
  connect(palette_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
    add_component(item->data(Qt::UserRole).toString());
  });
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(palette_);
  layout->addWidget(view_, 1);
  ask_bit = [this](const QString& question, int suggested, int maximum) -> std::optional<int> {
    bool ok = false;
    const int bit = QInputDialog::getInt(this, tr("Choose Bits"), question, suggested, 0,
                                         maximum, 1, &ok);
    if (!ok) return std::nullopt;
    return bit;
  };
}

BoardPanel::~BoardPanel() {
  // Items destroy their views, which live in the plugins.
  scene_->clear();
  for (void* handle : view_handles_) dlclose(handle);
}

void BoardPanel::set_registry(std::shared_ptr<const ComponentRegistry> registry,
                              const std::filesystem::path& directory) {
  registry_ = std::move(registry);
  palette_->clear();
  if (!registry_) return;
  for (const ComponentType* type : registry_->types()) {
    auto* item = new QListWidgetItem(QString::fromUtf8(type->title), palette_);
    item->setData(Qt::UserRole, QString::fromUtf8(type->type));
  }
  std::error_code ignored;
  for (const auto& entry : std::filesystem::directory_iterator(directory, ignored)) {
    const std::string name = entry.path().filename().string();
    if (!name.starts_with("ahs_view_") || entry.path().extension() != ".so") continue;
    void* handle = dlopen(std::filesystem::absolute(entry.path()).c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
      Q_EMIT message(tr("Cannot load a component view: %1").arg(QString::fromUtf8(dlerror())));
      continue;
    }
    auto get = reinterpret_cast<decltype(&ahs_get_component_view)>(
        dlsym(handle, "ahs_get_component_view"));
    const ComponentViewType* type = get ? get() : nullptr;
    if (!type || type->api_version != kComponentViewApiVersion) {
      Q_EMIT message(tr("%1 is not a usable component view").arg(qs(name)));
      dlclose(handle);
      continue;
    }
    view_handles_.push_back(handle);
    views_[type->type] = type;
  }
}

void BoardPanel::show_project(const QString& project_file) {
  if (project_file != project_) {
    top_.clear();
    top_ports_.clear();
  }
  project_ = project_file;
  reload();
}

void BoardPanel::set_top_ports(const QString& top, std::vector<TopPort> ports) {
  top_ = top;
  top_ports_ = std::move(ports);
  rebuild();
}

void BoardPanel::reload() {
  overview_ = {};
  if (!project_.isEmpty()) {
    try {
      overview_ = read_project_overview(to_path(project_));
    } catch (const std::exception& e) {
      Q_EMIT error(QString::fromUtf8(e.what()));
    }
  }
  rebuild();
}

std::vector<ComponentPort> BoardPanel::ports_of(const ProjectOverview::Component& component,
                                                QString* problem) const {
  const ComponentType* type = registry_ ? registry_->find(component.type) : nullptr;
  if (!type) {
    if (problem) *problem = tr("unknown component type '%1'").arg(qs(component.type));
    return {};
  }
  try {
    const ParamTexts texts(component.params.begin(), component.params.end());
    return type->ports(ComponentRegistry::parse(*type, texts));
  } catch (const std::exception& e) {
    if (problem) *problem = QString::fromUtf8(e.what());
    return {};
  }
}

void BoardPanel::rebuild() {
  const QString chosen = [this] {
    for (const auto& [name, item] : blocks_)
      if (item->isSelected()) return name;
    return QString();
  }();
  scene_->clear();
  blocks_.clear();
  wires_.clear();
  rubber_ = nullptr;
  wire_start_.clear();
  palette_->setEnabled(!project_.isEmpty());
  if (project_.isEmpty()) return;

  auto place = [this](BlockItem* item, const QString& name, const QPointF& otherwise) {
    const auto at = overview_.positions.find(name.toStdString());
    scene_->addItem(item);
    item->setPos(at != overview_.positions.end() ? QPointF(at->second.first, at->second.second)
                                                 : otherwise);
    blocks_[name] = item;
  };
  if (!top_.isEmpty())
    place(new BlockItem(this, top_, top_, top_ports_, nullptr, nullptr, palette()), top_,
          {220, 40});

  // Components without a position of their own (written by hand) are stacked:
  // sources left of the design, the rest right of it.
  double next_left = kFirstRow, next_right = kFirstRow;
  for (const ProjectOverview::Component& c : overview_.components) {
    QString problem;
    const std::vector<ComponentPort> ports = ports_of(c, &problem);
    if (!problem.isEmpty())
      Q_EMIT error(tr("Component %1: %2").arg(qs(c.id), problem));
    std::vector<TopPort> pins;
    for (const ComponentPort& p : ports) pins.push_back({qs(p.name), p.output, p.width});
    ComponentView* view = nullptr;
    const auto plugin = views_.find(c.type);
    if (plugin != views_.end() && problem.isEmpty()) {
      const ComponentType& type = *registry_->find(c.type);
      view = plugin->second->create(
          ComponentRegistry::parse(type, ParamTexts(c.params.begin(), c.params.end())));
    }
    const QString id = qs(c.id);
    auto* item = new BlockItem(this, id, problem.isEmpty() ? id : id + " (!)", pins, view,
                               view ? plugin->second : nullptr, palette());
    const bool source = std::all_of(ports.begin(), ports.end(),
                                    [](const ComponentPort& p) { return p.output; });
    double& next = source ? next_left : next_right;
    place(item, id, {source ? kSourceColumn : kSinkColumn, next});
    next = std::max(next, item->pos().y() + item->boundingRect().height() + 24);
  }
  for (const auto& [from, to] : overview_.wires) {
    std::uint32_t width = 1;
    try {
      const Endpoint end = parse_endpoint(from);
      if (const auto spec = port_spec(end))
        width = end.bits ? end.bits->first - end.bits->second + 1 : spec->width;
    } catch (const std::exception&) {
    }
    auto* wire = new BoardWireItem(qs(from), qs(to), width, palette());
    wires_.push_back(wire);
    scene_->addItem(wire);
  }
  route_wires();
  apply_states();
  if (blocks_.count(chosen)) blocks_[chosen]->setSelected(true);
  scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-40, -60, 200, 200) |
                       QRectF(0, 0, 700, 420));
}

void BoardPanel::route_wires() {
  for (BoardWireItem* wire : wires_) {
    std::optional<QPointF> a, b;
    try {
      const Endpoint from = parse_endpoint(wire->from.toStdString());
      const Endpoint to = parse_endpoint(wire->to.toStdString());
      a = pin_position(qs(from.name), qs(from.port));
      b = pin_position(qs(to.name), qs(to.port));
    } catch (const std::exception&) {
    }
    // A wire to something that is not shown (yet) is hidden, not lost.
    wire->setVisible(a && b);
    if (a && b) wire->route(*a, *b);
  }
}

std::optional<QPointF> BoardPanel::pin_position(const QString& name, const QString& port) const {
  const auto it = blocks_.find(name);
  if (it == blocks_.end()) return std::nullopt;
  for (const BlockItem::Pin& p : it->second->pins())
    if (p.port == port) return it->second->mapToScene(p.at);
  return std::nullopt;
}

QGraphicsItem* BoardPanel::block(const QString& name) const {
  const auto it = blocks_.find(name);
  return it == blocks_.end() ? nullptr : it->second;
}

QStringList BoardPanel::component_ids() const {
  QStringList ids;
  for (const auto& c : overview_.components) ids << qs(c.id);
  return ids;
}

const ProjectOverview::Component* BoardPanel::find_component(const QString& id) const {
  for (const auto& c : overview_.components)
    if (qs(c.id) == id) return &c;
  return nullptr;
}

const ComponentType* BoardPanel::component_type(const QString& id) const {
  const auto* c = find_component(id);
  return c && registry_ ? registry_->find(c->type) : nullptr;
}

ParamTexts BoardPanel::parameter_texts(const QString& id) const {
  const auto* c = find_component(id);
  return c ? ParamTexts(c->params.begin(), c->params.end()) : ParamTexts();
}

bool BoardPanel::edit(const std::function<void(const std::filesystem::path&)>& change,
                      bool rebuild_session) {
  if (project_.isEmpty() || (before_edit && !before_edit())) return false;
  try {
    change(to_path(project_));
  } catch (const std::exception& e) {
    Q_EMIT error(QString::fromUtf8(e.what()));
    return false;
  }
  reload();
  if (rebuild_session) Q_EMIT board_changed();
  return true;
}

QString BoardPanel::add_component(const QString& type_name, const QPointF& at) {
  const ComponentType* type = registry_ ? registry_->find(type_name.toStdString()) : nullptr;
  if (!type) {
    Q_EMIT error(tr("Unknown component type '%1'").arg(type_name));
    return {};
  }
  // "button0", "button1" ...
  static const std::map<QString, QString> stems = {
      {"clock", "clk"}, {"reset", "rst"}, {"led_bar", "led"}, {"seven_segment", "display"},
      {"button", "button"}, {"switch", "sw"}, {"rom", "rom"}, {"uart", "uart"},
      {"vga", "vga"}};
  const auto stem = stems.find(type_name);
  const QString base = stem != stems.end() ? stem->second : type_name;
  QString id;
  for (int n = 0;; ++n) {
    id = base + QString::number(n);
    if (!find_component(id) && id != top_) break;
  }
  // Required parameters are written out with their usual values.
  std::vector<std::pair<std::string, std::string>> params;
  for (const ParamDesc& p : type->params)
    if (p.required) params.emplace_back(p.name, p.fallback);
  // Without a wanted place, below everything in the column it belongs to.
  QPointF where = at;
  if (where.isNull()) {
    bool source = false;
    try {
      const std::vector<ComponentPort> ports =
          type->ports(ComponentRegistry::parse(*type, ParamTexts(params.begin(), params.end())));
      source = std::all_of(ports.begin(), ports.end(),
                           [](const ComponentPort& p) { return p.output; });
    } catch (const std::exception&) {
    }
    where = {source ? kSourceColumn : kSinkColumn, kFirstRow};
    for (const auto& [name, item] : blocks_) {
      const QRectF taken = item->sceneBoundingRect();
      if (taken.right() > where.x() && taken.left() < where.x() + 200 && name != top_)
        where.setY(std::max(where.y(), taken.bottom() + 20));
    }
  }
  const bool added = edit(
      [&](const std::filesystem::path& file) {
        add_board_component(file, id.toStdString(), type->type, params);
        set_board_position(file, id.toStdString(), where.x(), where.y());
      },
      true);
  return added ? id : QString();
}

bool BoardPanel::remove_component(const QString& id) {
  if (!find_component(id)) return false;
  const bool removed = edit(
      [&](const std::filesystem::path& file) {
        remove_board_component(file, id.toStdString());
      },
      true);
  if (removed) Q_EMIT component_selected(QString());
  return removed;
}

std::optional<BoardPanel::PortSpec> BoardPanel::port_spec(const Endpoint& end) const {
  const QString name = qs(end.name), port = qs(end.port);
  if (name == top_) {
    for (const TopPort& p : top_ports_)
      if (p.name == port) return PortSpec{p.output, p.width};
    return std::nullopt;
  }
  if (const auto* c = find_component(name))
    for (const ComponentPort& p : ports_of(*c))
      if (qs(p.name) == port) return PortSpec{p.output, p.width};
  return std::nullopt;
}

bool BoardPanel::connect_ends(const QString& first, const QString& second) {
  auto fail = [this](const QString& why) {
    Q_EMIT error(why);
    return false;
  };
  Endpoint a, b;
  try {
    a = parse_endpoint(first.toStdString());
    b = parse_endpoint(second.toStdString());
  } catch (const std::exception& e) {
    return fail(QString::fromUtf8(e.what()));
  }
  auto sa = port_spec(a), sb = port_spec(b);
  if (!sa || !sb) return fail(tr("No such port: %1").arg(sa ? second : first));
  // Outputs of components and of the design drive; the other end receives.
  if (sa->output == sb->output)
    return fail(tr("A wire needs one output and one input: %1, %2").arg(first, second));
  if (!sa->output) {
    std::swap(a, b);
    std::swap(sa, sb);
  }
  if (qs(a.name) == top_ && qs(b.name) == top_)
    return fail(tr("The design cannot be wired to itself on the board"));

  // The bits of each destination bit already driven.
  auto taken = [&](std::uint32_t bit) {
    for (const auto& wire : overview_.wires) {
      try {
        const Endpoint to = parse_endpoint(wire.second);
        if (to.name != b.name || to.port != b.port) continue;
        if (!to.bits || (bit <= to.bits->first && bit >= to.bits->second)) return true;
      } catch (const std::exception&) {
      }
    }
    return false;
  };
  const int from_width = static_cast<int>(a.bits ? a.bits->first - a.bits->second + 1 : sa->width);
  const int to_width = static_cast<int>(b.bits ? b.bits->first - b.bits->second + 1 : sb->width);
  int from_low = a.bits ? static_cast<int>(a.bits->second) : 0;
  int to_low = b.bits ? static_cast<int>(b.bits->second) : 0;
  const int width = std::min(from_width, to_width);
  const QString source = qs(a.name) + "." + qs(a.port), target = qs(b.name) + "." + qs(b.port);
  if (from_width > to_width) {
    const auto low = ask_bit(tr("%1 has %2 bits, %3 takes %4.\nLowest bit of %1 to use:")
                                 .arg(source).arg(from_width).arg(target).arg(to_width),
                             from_low, from_low + from_width - width);
    if (!low) return false;
    from_low = *low;
  } else if (to_width > from_width) {
    // Suggest the first free place.
    int suggested = to_low;
    while (suggested + width < to_low + to_width) {
      bool free = true;
      for (int i = 0; i < width; ++i) free &= !taken(static_cast<std::uint32_t>(suggested + i));
      if (free) break;
      ++suggested;
    }
    const auto low = ask_bit(tr("%1 has %2 bit(s), %3 has %4.\nLowest bit of %3 to drive:")
                                 .arg(source).arg(from_width).arg(target).arg(to_width),
                             suggested, to_low + to_width - width);
    if (!low) return false;
    to_low = *low;
  }
  if (from_low < 0 || from_low + width > static_cast<int>(sa->width) || to_low < 0 ||
      to_low + width > static_cast<int>(sb->width))
    return fail(tr("The chosen bits do not exist"));
  for (int i = 0; i < width; ++i)
    if (taken(static_cast<std::uint32_t>(to_low + i)))
      return fail(tr("%1 already has a driver").arg(target));
  const QString from =
      end_text(qs(a.name), qs(a.port), from_low, width, static_cast<int>(sa->width));
  const QString to = end_text(qs(b.name), qs(b.port), to_low, width, static_cast<int>(sb->width));
  return edit(
      [&](const std::filesystem::path& file) {
        add_board_wire(file, from.toStdString(), to.toStdString());
      },
      true);
}

bool BoardPanel::remove_wire(const QString& from, const QString& to) {
  return edit(
      [&](const std::filesystem::path& file) {
        remove_board_wire(file, from.toStdString(), to.toStdString());
      },
      true);
}

bool BoardPanel::set_parameter(const QString& id, const QString& name, const QString& value) {
  const auto* c = find_component(id);
  const ComponentType* type = component_type(id);
  if (!c || !type) return false;
  ParamTexts texts(c->params.begin(), c->params.end());
  texts[name.toStdString()] = value.toStdString();
  try {
    ComponentRegistry::parse(*type, texts);
  } catch (const std::exception& e) {
    Q_EMIT error(tr("Component %1: %2").arg(id, QString::fromUtf8(e.what())));
    return false;
  }
  return edit(
      [&](const std::filesystem::path& file) {
        set_board_parameter(file, id.toStdString(), name.toStdString(), value.toStdString());
      },
      true);
}

void BoardPanel::delete_selection() {
  QList<std::pair<QString, QString>> doomed_wires;
  QStringList doomed;
  for (QGraphicsItem* item : scene_->selectedItems()) {
    if (item->type() == kWireType) {
      auto* wire = static_cast<BoardWireItem*>(item);
      doomed_wires.append({wire->from, wire->to});
    } else if (item->type() == kBlockType) {
      auto* block = static_cast<BlockItem*>(item);
      if (find_component(block->name())) doomed << block->name();
    }
  }
  for (const auto& [from, to] : doomed_wires) remove_wire(from, to);
  for (const QString& id : doomed) remove_component(id);
}

void BoardPanel::block_moved() { route_wires(); }

void BoardPanel::block_dropped(const QString& name, const QPointF& at) {
  edit(
      [&](const std::filesystem::path& file) {
        set_board_position(file, name.toStdString(), at.x(), at.y());
      },
      false);
}

void BoardPanel::block_selected(const QString& name) {
  Q_EMIT component_selected(find_component(name) ? name : QString());
}

void BoardPanel::send(const QString& id, const ComponentCommand& c) { Q_EMIT command(id, c); }

void BoardPanel::begin_wire(const QString& pin, const QPointF& at) {
  wire_start_ = pin;
  delete rubber_;
  rubber_ = scene_->addPath(QPainterPath(at),
                            QPen(palette().color(QPalette::Highlight), 2, Qt::DashLine));
  rubber_->setZValue(5);
  rubber_->setData(0, at);
}

void BoardPanel::drag_wire(const QPointF& to) {
  if (!rubber_) return;
  QPainterPath path(rubber_->data(0).toPointF());
  path.lineTo(to);
  rubber_->setPath(path);
}

QString BoardPanel::pin_at(const QPointF& at) const {
  for (const auto& [name, item] : blocks_)
    for (const BlockItem::Pin& p : item->pins())
      if (QLineF(item->mapToScene(p.at), at).length() <= kPinReach * 1.5)
        return name + "." + p.port;
  return {};
}

void BoardPanel::finish_wire(const QPointF& at) {
  const QString start = std::exchange(wire_start_, QString());
  delete rubber_;
  rubber_ = nullptr;
  const QString end = pin_at(at);
  if (!start.isEmpty() && !end.isEmpty() && start != end) connect_ends(start, end);
}

void BoardPanel::set_states(
    const std::vector<Board::ComponentInfo>& components,
    const std::vector<ComponentState>& states,
    const std::vector<std::shared_ptr<const ComponentFrame>>& frames) {
  shown_.clear();
  for (std::size_t i = 0; i < components.size() && i < states.size(); ++i)
    shown_[qs(components[i].id)] = {states[i], i < frames.size() ? frames[i] : nullptr};
  apply_states();
}

// Also after the blocks were rebuilt, so that a paused board does not go blank.
void BoardPanel::apply_states() {
  for (const auto& [name, item] : blocks_) {
    const auto it = shown_.find(name);
    item->set_state(it == shown_.end() ? ComponentState() : it->second.first);
    item->set_frame(it == shown_.end() ? nullptr : it->second.second);
  }
}

ComponentState BoardPanel::state_of(const QString& id) const {
  const auto it = blocks_.find(id);
  return it == blocks_.end() ? ComponentState() : it->second->state();
}

}  // namespace ahs::gui
