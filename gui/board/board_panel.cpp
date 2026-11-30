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
#include <QKeySequence>
#include <QRegularExpression>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <QWheelEvent>
#include <algorithm>

#include "app/panels.h"
#include "app/qt_util.h"
#include "app/theme.h"

namespace ahs::gui {

namespace {

const char* const kMime = "application/x-ahs-component";
constexpr double kPitch = 22;
constexpr double kHeader = 26;
constexpr double kGrid = 10;  // dropped blocks snap to it
constexpr double kPinReach = 8;
constexpr int kBlockType = QGraphicsItem::UserType + 1;
constexpr int kWireType = QGraphicsItem::UserType + 2;
// Where components go that have not been put anywhere.
constexpr double kSourceColumn = 20, kSinkColumn = 430, kFirstRow = 40;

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

// The color of a signal: a single bit high or low, a bus, or unknown.
// A key as its cap shows it.
QString cap_text(const QString& key) {
  if (key == QLatin1String("LEFT")) return QString::fromUtf8("←");
  if (key == QLatin1String("RIGHT")) return QString::fromUtf8("→");
  if (key == QLatin1String("UP")) return QString::fromUtf8("↑");
  if (key == QLatin1String("DOWN")) return QString::fromUtf8("↓");
  return key;
}

double cap_width(const QString& key) {
  return std::max(18.0, QFontMetricsF(board_font()).horizontalAdvance(cap_text(key)) + 10);
}

QColor signal_color(const Value& value, std::uint32_t width) {
  if (!value.width()) return theme().dim;
  if (width == 1) return value.bit(0) ? theme().high : theme().low;
  return value == Value(value.width()) ? theme().low : theme().bus;
}

Value bits_of(const Value& value, std::uint32_t high, std::uint32_t low) {
  if (high >= value.width() || low > high) return {};
  Value result(high - low + 1);
  for (std::uint32_t i = 0; i <= high - low; ++i) result.set_bit(i, value.bit(low + i));
  return result;
}

class Canvas : public QGraphicsView {
 public:
  Canvas(BoardPanel* panel, QGraphicsScene* scene) : QGraphicsView(scene), panel_(panel) {
    setAcceptDrops(true);
    setDragMode(ScrollHandDrag);  // dragging the empty board pans it
    setAlignment(Qt::AlignCenter);
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QGraphicsView::resizeEvent(event);
    panel_->view_resized();
  }
  void mousePressEvent(QMouseEvent* event) override {
    if (!itemAt(event->position().toPoint())) panel_->keep_view();
    QGraphicsView::mousePressEvent(event);
  }
  void drawBackground(QPainter* painter, const QRectF& area) override {
    painter->fillRect(area, theme().canvas);
    if (transform().m11() < 0.45) return;  // the dots would merge
    constexpr double step = 20;
    QVector<QPointF> dots;
    for (double x = std::floor(area.left() / step) * step; x <= area.right(); x += step)
      for (double y = std::floor(area.top() / step) * step; y <= area.bottom(); y += step)
        dots.append({x, y});
    painter->setPen(QPen(theme().grid, 2.2, Qt::SolidLine, Qt::RoundCap));
    painter->drawPoints(dots.data(), static_cast<int>(dots.size()));
  }
  void wheelEvent(QWheelEvent* event) override {
    const double factor = std::pow(1.0015, event->angleDelta().y());
    const double now = transform().m11() * factor;
    if (now > 0.2 && now < 5) scale(factor, factor);
    panel_->keep_view();
    event->accept();
  }
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
      panel_->delete_selection();
    else if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier) ||
             (event->isAutoRepeat() ? !panel_->key_of_code(event->key())
                                    : !panel_->key(event->key(), true)))
      QGraphicsView::keyPressEvent(event);
  }
  void keyReleaseEvent(QKeyEvent* event) override {
    if (event->isAutoRepeat() || !panel_->key(event->key(), false))
      QGraphicsView::keyReleaseEvent(event);
  }
  // A key let go elsewhere would never be heard of.
  void focusOutEvent(QFocusEvent* event) override {
    panel_->release_keys();
    QGraphicsView::focusOutEvent(event);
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
            ComponentView* view, const ComponentViewType* view_type, const QPalette& palette,
            QString key = QString())
      : panel_(panel), name_(std::move(name)), title_(std::move(title)), view_(view),
        view_type_(view_type), palette_(palette), key_(std::move(key)) {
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
        std::max({QFontMetricsF(board_font(true)).horizontalAdvance(title_) +
                      (key_.isEmpty() ? 24 : 2 * cap_width(key_) + 32),
                  left + right + 34 + (view_ ? body.width() : 0), 100.0});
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

  // The values at the pins, in the order of pins().
  void set_pin_values(std::vector<Value> values) {
    if (values == pin_values_) return;
    pin_values_ = std::move(values);
    update();
  }

  QRectF boundingRect() const override {
    return QRectF(QPointF(), size_).adjusted(-9, -9, 9, 9);
  }

  void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
    const QRectF box(QPointF(), size_);
    const Theme& look = theme();
    const QColor text = palette_.color(QPalette::Text);
    // A soft shadow.
    painter->setPen(Qt::NoPen);
    for (int i = 3; i >= 1; --i) {
      painter->setBrush(QColor(0, 0, 0, look.dark() ? 26 : 12));
      painter->drawRoundedRect(box.translated(0, 3).adjusted(-i, -i, i, i), 11 + i, 11 + i);
    }
    const QColor body = view_ ? look.block : look.chip;
    QLinearGradient shade(box.topLeft(), box.bottomLeft());
    shade.setColorAt(0, body.lighter(look.dark() ? 118 : 100));
    shade.setColorAt(1, body);
    painter->setBrush(shade);
    // The design is the chip on the board and stands out.
    QColor edge = isSelected() || !view_ ? look.accent : look.border;
    painter->setPen(QPen(edge, isSelected() ? 2.4 : view_ ? 1 : 1.6));
    painter->drawRoundedRect(box, 10, 10);
    painter->setPen(QPen(look.border, 1));
    painter->drawLine(QPointF(8, kHeader - 1), QPointF(size_.width() - 8, kHeader - 1));
    painter->setFont(board_font(true));
    painter->setPen(text);
    painter->drawText(QRectF(0, 3, size_.width(), kHeader - 5), Qt::AlignCenter, title_);
    painter->setFont(board_font());
    if (!key_.isEmpty()) {
      // A key cap.
      const double w = cap_width(key_);
      const QRectF cap(size_.width() - w - 6, 5, w, 16);
      painter->setPen(QPen(look.border, 1));
      painter->setBrush(look.button);
      painter->drawRoundedRect(cap, 4, 4);
      painter->setPen(look.accent);
      painter->drawText(cap, Qt::AlignCenter, cap_text(key_));
    }
    if (view_) {
      painter->save();
      painter->translate(body_);
      view_->paint(*painter, palette_, state_);
      painter->restore();
    }
    for (std::size_t i = 0; i < pins_.size(); ++i) {
      const Pin& p = pins_[i];
      painter->setPen(text);
      const QRectF row(11, p.at.y() - 9, size_.width() - 22, 18);
      painter->drawText(row, (p.output ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter,
                        label(p.port, p.width));
      const Value value = i < pin_values_.size() ? pin_values_[i] : Value();
      const QColor color = value.width() ? signal_color(value, p.width) : look.accent;
      if (p.width == 1 && value.width() && value.bit(0)) {
        painter->setPen(Qt::NoPen);
        QColor halo = color;
        halo.setAlpha(70);
        painter->setBrush(halo);
        painter->drawEllipse(p.at, 8.5, 8.5);
      }
      painter->setPen(QPen(look.canvas, 1.5));
      painter->setBrush(color);
      painter->drawEllipse(p.at, 5, 5);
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
    if (wiring_) {
      panel_->drag_wire(event->scenePos());
    } else if (pressed_) {
      view_->drag(event->pos() - body_, *this);
      update();
    } else {
      QGraphicsItem::mouseMoveEvent(event);
    }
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
    setPos(std::round(pos().x() / kGrid) * kGrid, std::round(pos().y() / kGrid) * kGrid);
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
  QString key_;
  std::vector<Value> pin_values_;
  ComponentState state_;
  std::shared_ptr<const ComponentFrame> frame_;
  std::vector<Pin> pins_;
  QSizeF size_;
  QPointF body_;
  bool wiring_ = false, pressed_ = false, moved_ = false;
};

class BoardWireItem : public QGraphicsPathItem {
 public:
  BoardWireItem(QString from, QString to, std::uint32_t width)
      : from(std::move(from)), to(std::move(to)), width_(width) {
    setFlag(ItemIsSelectable);
    show_value({});
  }
  int type() const override { return kWireType; }

  void route(const QPointF& a, const QPointF& b) {
    QPainterPath path(a);
    if (b.x() >= a.x() + 30) {
      const double bend = std::max(40.0, (b.x() - a.x()) / 2);
      path.cubicTo(a.x() + bend, a.y(), b.x() - bend, b.y(), b.x(), b.y());
    } else {
      // Backwards: out to the right, round below or between, and in from the left.
      const double between = std::abs(b.y() - a.y()) > 70 ? (a.y() + b.y()) / 2
                                                          : std::max(a.y(), b.y()) + 70;
      const double middle = (a.x() + b.x()) / 2;
      path.cubicTo(a.x() + 60, a.y(), a.x() + 60, between, middle, between);
      path.cubicTo(b.x() - 60, between, b.x() - 60, b.y(), b.x(), b.y());
    }
    setPath(path);
  }

  // An empty value: unknown.
  void show_value(const Value& value) {
    if (value == value_ && !toolTip().isEmpty()) return;
    value_ = value;
    QString tip = from + QString::fromUtf8(" → ") + to;
    if (value_.width()) tip += "\n" + format_value(value_);
    setToolTip(tip);
    prepareGeometryChange();
    update();
  }
  bool active() const { return value_.width() && !(value_ == Value(value_.width())); }
  void set_flow(double phase) {
    if (phase == flow_) return;
    flow_ = phase;
    if (active() || phase < 0) update();
  }

  QRectF boundingRect() const override {
    return path().boundingRect().adjusted(-40, -14, 40, 14);
  }

  QPainterPath shape() const override {
    QPainterPathStroker stroker;
    stroker.setWidth(10);
    return stroker.createStroke(path());
  }

  void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
    const Theme& look = theme();
    const bool bus = width_ > 1;
    const QColor color = signal_color(value_, width_);
    const double thick = bus ? 4 : 2.4;
    painter->setBrush(Qt::NoBrush);
    auto stroke = [&](QColor c, double width, int alpha) {
      c.setAlpha(alpha);
      painter->setPen(QPen(c, width, Qt::SolidLine, Qt::RoundCap));
      painter->drawPath(path());
    };
    if (isSelected()) stroke(look.accent, thick + 8, 110);
    if (active()) stroke(color, thick + 6, 55);  // a glow
    stroke(color, thick, 255);
    if (active() && flow_ >= 0) {
      QPen dashes(color.lighter(165), thick * 0.7, Qt::CustomDashLine, Qt::RoundCap);
      dashes.setDashPattern({1.2, 6});
      dashes.setDashOffset(-flow_);
      painter->setPen(dashes);
      painter->drawPath(path());
    }
    // Buses say what they carry.
    if (bus && value_.width()) {
      QString text = format_value(value_);
      if (text.size() > 12) text = QString::fromUtf8("…") + text.right(9);
      painter->setFont(board_font());
      const double w = QFontMetricsF(board_font()).horizontalAdvance(text) + 12;
      const QPointF at = path().pointAtPercent(label_at_);
      const QRectF pill(at.x() - w / 2, at.y() - 9, w, 18);
      painter->setPen(QPen(color, 1));
      painter->setBrush(look.block);
      painter->drawRoundedRect(pill, 9, 9);
      painter->setPen(look.text);
      painter->drawText(pill, Qt::AlignCenter, text);
    }
  }

  // Where along the wire the value is written.
  void set_label_place(double share) { label_at_ = share; }

  const QString from, to;

 private:
  double label_at_ = 0.5;
  std::uint32_t width_;
  Value value_;
  double flow_ = -1;
};

// -----------------------------------------------------------------------------

BoardPanel::BoardPanel(QWidget* parent)
    : QWidget(parent), palette_(new Palette), scene_(new QGraphicsScene(this)),
      view_(new Canvas(this, scene_)) {
  view_->setRenderHint(QPainter::Antialiasing);
  view_->setFrameShape(QFrame::NoFrame);
  palette_->setDragEnabled(true);
  palette_->setFixedWidth(170);
  palette_->setToolTip(tr("Drag a component onto the board, or double-click it"));
  connect(palette_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
    add_component(item->data(Qt::UserRole).toString());
  });
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  auto* side = new QVBoxLayout;
  side->setContentsMargins(6, 6, 6, 6);
  side->setSpacing(6);
  connect_ = new QPushButton(tr("Auto-connect"));
  connect_->setObjectName(QStringLiteral("autoConnect"));
  connect_->setToolTip(
      tr("Give every unwired port of the design a clock, buttons, switches or lamps"));
  connect(connect_, &QPushButton::clicked, this, [this] {
    const int added = auto_connect();
    Q_EMIT message(added ? tr("Components added: %1").arg(added)
                         : tr("Nothing to add: build first, or all ports are wired"));
  });
  auto* hint = new QLabel(tr("Keys 1–9 press buttons and flip switches. Space runs "
                             "and pauses."));
  hint->setWordWrap(true);
  hint->setForegroundRole(QPalette::PlaceholderText);
  side->addWidget(connect_);
  side->addWidget(palette_, 1);
  side->addWidget(hint);
  layout->addLayout(side);
  layout->addWidget(view_, 1);
  view_->setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
  animation_.setInterval(40);
  connect(&animation_, &QTimer::timeout, this, [this] { animate(); });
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
  const bool other = project_file != project_;
  if (other) {
    top_.clear();
    top_ports_.clear();
    auto_fit_ = true;
  }
  project_ = project_file;
  reload();
  if (other) fit();
}

void BoardPanel::set_top_ports(const QString& top, std::vector<TopPort> ports) {
  top_ = top;
  top_ports_ = std::move(ports);
  rebuild();
  if (auto_fit_) fit();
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
  connect_->setEnabled(!project_.isEmpty() && !top_.isEmpty());
  assign_keys();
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

  // Components without a position of their own are stacked below the placed ones:
  // sources left of the design, the rest right of it.
  double next_left = kFirstRow, next_right = kFirstRow;
  std::vector<std::pair<BlockItem*, bool>> loose;  // and whether it is a source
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
                               view ? plugin->second : nullptr, palette(), keys_.value(id));
    const bool source = std::all_of(ports.begin(), ports.end(),
                                    [](const ComponentPort& p) { return p.output; });
    place(item, id, {0, 0});
    if (!overview_.positions.count(c.id)) {
      loose.emplace_back(item, source);
      continue;
    }
    // Where this block ends, in the column it is in.
    double& next = item->pos().x() < 200 ? next_left : next_right;
    next = std::max(next, item->sceneBoundingRect().bottom() + 12);
  }
  double left_edge = 0;  // where the widest source ends
  for (const auto& [item, source] : loose) {
    if (!source) continue;
    item->setPos(kSourceColumn, next_left);
    next_left += item->boundingRect().height() + 12;
    left_edge = std::max(left_edge, item->sceneBoundingRect().right());
  }
  double right_column = kSinkColumn;
  if (const auto it = blocks_.find(top_); it != blocks_.end()) {
    // Without a place of its own the design makes room for the sources.
    if (!overview_.positions.count(top_.toStdString()))
      it->second->setPos(std::max(220.0, std::ceil((left_edge + 80) / kGrid) * kGrid), 40);
    right_column = std::max(right_column, it->second->sceneBoundingRect().right() + 90);
  }
  for (const auto& [item, source] : loose) {
    if (source) continue;
    item->setPos(right_column, next_right);
    next_right += item->boundingRect().height() + 12;
  }
  for (const auto& [from, to] : overview_.wires) {
    std::uint32_t width = 1;
    try {
      const Endpoint end = parse_endpoint(from);
      if (const auto spec = port_spec(end))
        width = end.bits ? end.bits->first - end.bits->second + 1 : spec->width;
    } catch (const std::exception&) {
    }
    auto* wire = new BoardWireItem(qs(from), qs(to), width);
    // Neighbours write at different places, so that crossing wires stay legible.
    wire->set_label_place(0.32 + 0.18 * static_cast<double>(wires_.size() % 3));
    wires_.push_back(wire);
    scene_->addItem(wire);
  }
  route_wires();
  apply_states();
  show_values();
  if (blocks_.count(chosen)) blocks_[chosen]->setSelected(true);
  // Room to pan beyond the blocks.
  const QPointF center = view_->mapToScene(view_->viewport()->rect().center());
  scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-500, -400, 500, 400) |
                       QRectF(0, 0, 700, 420));
  if (!auto_fit_) view_->centerOn(center);
}

void BoardPanel::fit() {
  const QRectF content = scene_->itemsBoundingRect().adjusted(-20, -20, 20, 20);
  if (scene_->items().isEmpty()) return;
  const QSizeF room = view_->viewport()->size();
  const double scale = std::clamp(
      std::min(room.width() / content.width(), room.height() / content.height()), 0.3, 1.0);
  view_->resetTransform();
  view_->scale(scale, scale);
  view_->centerOn(content.center());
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
      {"vga", "vga"}, {"dip", "dip"}, {"slider", "slider"}, {"led_matrix", "matrix"}};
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

// --- Keys --------------------------------------------------------------------

// Buttons and switches get the key their "key" parameter names, the others the
// digits in the order of the project.
void BoardPanel::assign_keys() {
  keys_.clear();
  held_.clear();
  QStringList taken;
  auto operable = [](const ProjectOverview::Component& c) {
    return c.type == "button" || c.type == "switch";
  };
  for (const auto& c : overview_.components) {
    if (!operable(c)) continue;
    for (const auto& [name, value] : c.params)
      if (name == "key" && !value.empty()) {
        keys_[qs(c.id)] = qs(value).toUpper();
        taken << qs(value).toUpper();
      }
  }
  QStringList digits = QStringLiteral("1 2 3 4 5 6 7 8 9 0").split(' ');
  for (const QString& d : std::as_const(taken)) digits.removeAll(d);
  for (const auto& c : overview_.components)
    if (operable(c) && !keys_.contains(qs(c.id)) && !digits.isEmpty())
      keys_[qs(c.id)] = digits.takeFirst();
}

bool BoardPanel::key_of_code(int code) const {
  const QString name = QKeySequence(code).toString(QKeySequence::PortableText).toUpper();
  if (code == Qt::Key_Space) return true;
  for (const QString& k : keys_)
    if (k == name) return true;
  return false;
}

bool BoardPanel::key(int code, bool down) {
  if (code == Qt::Key_Space) {
    if (down) Q_EMIT run_toggle_requested();
    return true;
  }
  if (!down) {
    const QString id = held_.take(code);
    if (id.isEmpty()) return key_of_code(code);
    Q_EMIT command(id, {"press", 0});
    return true;
  }
  const QString name = QKeySequence(code).toString(QKeySequence::PortableText).toUpper();
  bool used = false;
  // Several components may share a key.
  for (auto it = keys_.cbegin(); it != keys_.cend(); ++it) {
    if (it.value() != name) continue;
    const auto* c = find_component(it.key());
    if (!c) continue;
    used = true;
    if (c->type == "button") {
      held_.insert(code, it.key());
      Q_EMIT command(it.key(), {"press", 1});
    } else {
      Q_EMIT command(it.key(), {"toggle", 0});
    }
  }
  return used;
}

void BoardPanel::release_keys() {
  for (const QString& id : std::as_const(held_)) Q_EMIT command(id, {"press", 0});
  held_.clear();
}

// --- Live values -------------------------------------------------------------

void BoardPanel::set_values(const QMap<QString, Value>& values) {
  if (values == values_) return;
  values_ = values;
  show_values();
}

void BoardPanel::show_values() {
  // Pins of inputs show what the wires bring them.
  QMap<QString, Value> pins = values_;
  for (BoardWireItem* wire : wires_) {
    Value carried;
    try {
      const Endpoint from = parse_endpoint(wire->from.toStdString());
      const Endpoint to = parse_endpoint(wire->to.toStdString());
      const auto source = values_.constFind(qs(from.name) + "." + qs(from.port));
      if (source != values_.cend()) {
        carried = from.bits ? bits_of(*source, from.bits->first, from.bits->second) : *source;
        const QString target = qs(to.name) + "." + qs(to.port);
        const auto spec = port_spec(to);
        if (spec && carried.width() && !pins.contains(target)) pins[target] = Value();
        if (spec && carried.width() && !values_.contains(target)) {
          Value& all = pins[target];
          if (!all.width()) all = Value(spec->width);
          const std::uint32_t low = to.bits ? to.bits->second : 0;
          for (std::uint32_t i = 0; i < carried.width() && low + i < all.width(); ++i)
            all.set_bit(low + i, carried.bit(i));
        }
      }
    } catch (const std::exception&) {
    }
    wire->show_value(carried);
  }
  for (const auto& [name, item] : blocks_) {
    std::vector<Value> shown;
    for (const BlockItem::Pin& p : item->pins())
      shown.push_back(pins.value(name + "." + p.port));
    item->set_pin_values(std::move(shown));
  }
}

void BoardPanel::set_running(bool running) {
  if (running == animation_.isActive()) return;
  if (running) {
    animation_.start();
  } else {
    animation_.stop();
    for (BoardWireItem* wire : wires_) wire->set_flow(-1);
  }
}

void BoardPanel::animate() {
  if (!isVisible()) return;
  flow_ = std::fmod(flow_ + 0.6, 7.2 * 100);
  for (BoardWireItem* wire : wires_) wire->set_flow(flow_);
}

// --- Auto-connect ------------------------------------------------------------

int BoardPanel::auto_connect() {
  if (project_.isEmpty() || top_.isEmpty() || !registry_) return 0;
  // Ports without any wire.
  std::vector<TopPort> open;
  for (const TopPort& p : top_ports_) {
    const std::string end = (top_ + "." + p.name).toStdString();
    auto here = [&](const std::string& w) { return w == end || w.starts_with(end + "["); };
    const bool wired = std::any_of(
        overview_.wires.begin(), overview_.wires.end(),
        [&](const auto& wire) { return here(wire.first) || here(wire.second); });
    if (!wired) open.push_back(p);
  }
  struct Part {
    QString id, type;
    std::vector<std::pair<std::string, std::string>> params;
  };
  std::vector<Part> parts;
  std::vector<std::pair<QString, QString>> wires;
  QStringList ids = component_ids();
  auto add = [&](const QString& type, const QString& stem,
                 std::vector<std::pair<std::string, std::string>> params) {
    QString id;
    for (int n = 0;; ++n) {
      id = stem + QString::number(n);
      if (!ids.contains(id) && id != top_) break;
    }
    ids << id;
    parts.push_back({id, type, std::move(params)});
    return id;
  };
  // The first open port whose name matches, with this direction.
  auto take = [&](const char* pattern, bool output) -> std::optional<TopPort> {
    const QRegularExpression expression(QString::fromLatin1(pattern),
                                        QRegularExpression::CaseInsensitiveOption);
    for (auto it = open.begin(); it != open.end(); ++it)
      if (it->output == output && expression.match(it->name).hasMatch()) {
        const TopPort found = *it;
        open.erase(it);
        return found;
      }
    return std::nullopt;
  };
  auto top = [&](const TopPort& p) { return top_ + "." + p.name; };

  // A video signal.
  bool video = false;
  {
    const auto before = open;
    const auto h = take("h_?sync", true), v = take("v_?sync", true);
    const auto rgb = take("rgb|color|colour|pixel", true);
    const QList<std::uint32_t> depths{3, 6, 8, 12, 16, 24};
    if (h && v && rgb && depths.contains(rgb->width)) {
      const QString id = add("vga", "vga", {{"color_bits", std::to_string(rgb->width)}});
      wires.push_back({top(*h), id + ".hsync"});
      wires.push_back({top(*v), id + ".vsync"});
      wires.push_back({top(*rgb), id + ".rgb"});
      video = true;
    } else {
      open = before;
    }
  }
  // A serial port.
  {
    const auto before = open;
    const auto rx = take("^(i_)?(uart_?)?rxd?(_i)?$", false);
    const auto tx = take("^(o_)?(uart_?)?txd?(_o)?$", true);
    if (rx && tx && rx->width == 1 && tx->width == 1) {
      const QString id = add("uart", "uart", {});
      wires.push_back({id + ".tx", top(*rx)});
      wires.push_back({top(*tx), id + ".rx"});
    } else {
      open = before;
    }
  }
  // A multiplexed seven segment display.
  {
    const auto before = open;
    const auto seg = take("seg", true);
    const auto select = take("sel|^an|digit|anode", true);
    if (seg && select && (seg->width == 7 || seg->width == 8) && select->width <= 8) {
      const QString id = add("seven_segment", "display",
                             {{"digits", std::to_string(select->width)}});
      wires.push_back({top(*seg), id + ".seg" + (seg->width == 7 ? "[6:0]" : "")});
      wires.push_back({top(*select), id + ".sel"});
    } else {
      open = before;
    }
  }
  // Clocks: one component serves them all.
  QString clock;
  for (const auto& c : overview_.components)
    if (c.type == "clock") clock = qs(c.id);
  while (const auto p = take("clk|clock", false)) {
    if (p->width != 1) continue;
    if (clock.isEmpty())
      clock = add("clock", "clk", {{"freq_hz", video ? "25000000" : "1000"}});
    wires.push_back({clock + ".out", top(*p)});
  }
  // Resets, on a button with the key R.
  while (const auto p = take("rst|reset", false)) {
    if (p->width != 1) continue;
    const bool low = QRegularExpression("(_?n|_b|_ni)$|^n_?(rst|reset)",
                                        QRegularExpression::CaseInsensitiveOption)
                         .match(p->name)
                         .hasMatch();
    std::vector<std::pair<std::string, std::string>> params = {{"key", "R"}};
    if (low) params.push_back({"active_low", "true"});
    wires.push_back({add("button", "reset_button", params) + ".out", top(*p)});
  }
  // Everything else.
  for (const TopPort& p : open) {
    const std::string width = std::to_string(p.width);
    if (!p.output) {
      if (p.width == 1)
        wires.push_back({add("switch", "sw", {}) + ".out", top(p)});
      else if (p.width <= 16)
        wires.push_back({add("dip", "dip", {{"count", width}}) + ".out", top(p)});
      else if (p.width <= 32)
        wires.push_back({add("slider", "slider", {{"width", width}}) + ".out", top(p)});
    } else if (p.width <= 64) {
      wires.push_back({top(p), add("led_bar", "led",
                                   {{"count", width},
                                    {"color", p.width == 1 ? "green" : "red"}}) +
                                   ".in"});
    }
  }
  if (wires.empty()) return 0;
  const bool added = edit(
      [&](const std::filesystem::path& file) {
        for (const Part& part : parts)
          add_board_component(file, part.id.toStdString(), part.type.toStdString(),
                              part.params);
        for (const auto& [from, to] : wires)
          add_board_wire(file, from.toStdString(), to.toStdString());
      },
      false);
  if (!added) return 0;
  // Keep the places the new blocks got.
  std::vector<std::pair<QString, QPointF>> places;
  QStringList placed{top_};
  for (const Part& part : parts) placed << part.id;
  for (const QString& id : std::as_const(placed))
    if (const auto it = blocks_.find(id); it != blocks_.end())
      places.emplace_back(id, it->second->pos());
  edit(
      [&](const std::filesystem::path& file) {
        for (const auto& [id, at] : places)
          set_board_position(file, id.toStdString(), at.x(), at.y());
      },
      true);
  auto_fit_ = true;
  fit();
  return static_cast<int>(parts.size());
}

ComponentState BoardPanel::state_of(const QString& id) const {
  const auto it = blocks_.find(id);
  return it == blocks_.end() ? ComponentState() : it->second->state();
}

}  // namespace ahs::gui
