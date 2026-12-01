#include "wave/wave_panel.h"

#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "app/qt_util.h"
#include "app/theme.h"

namespace ahs::gui {

namespace {

constexpr int kRow = 26;
constexpr int kAxis = 24;
constexpr int kNames = 170;
constexpr int kValues = 90;
constexpr int kLeft = kNames + kValues;

// 1, 2 or 5 times a power of ten that is at least `raw`.
double nice_step(double raw) {
  const double power = std::pow(10.0, std::floor(std::log10(std::max(raw, 1.0))));
  for (double m : {1.0, 2.0, 5.0})
    if (m * power >= raw) return m * power;
  return 10 * power;
}

}  // namespace

QString format_wave_time(Time time) {
  struct Unit {
    double size;
    const char* name;
  };
  static constexpr Unit units[] = {{1e15, "s"},  {1e12, "ms"}, {1e9, "us"},
                                   {1e6, "ns"},  {1e3, "ps"},  {1, "fs"}};
  const double t = static_cast<double>(time);
  for (const Unit& u : units)
    if (std::abs(t) >= u.size || u.size == 1)
      return QString::number(t / u.size, 'g', 6) + QLatin1Char(' ') + QLatin1String(u.name);
  return {};
}

// --- The drawing -------------------------------------------------------------

class WaveCanvas : public QWidget {
 public:
  explicit WaveCanvas(WavePanel& panel) : panel_(panel) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
  }

  int wave_width() const { return std::max(width() - kLeft, 1); }
  void update_size() { setMinimumHeight(kAxis + kRow * std::max<int>(panel_.paths_.size(), 1)); }

  Time time_at(int x) const {
    const double span = static_cast<double>(panel_.end_ - panel_.begin_);
    return panel_.begin_ + static_cast<Time>(span * (x - kLeft) / wave_width());
  }
  double x_of(Time t) const {
    const double span = static_cast<double>(panel_.end_ - panel_.begin_);
    return kLeft + static_cast<double>(t - panel_.begin_) * wave_width() / span;
  }

 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* e) override {
    press_ = drag_from_ = e->position().toPoint();
    drag_begin_ = panel_.begin_;
    moved_ = false;
    if (e->position().x() < kNames && e->position().y() >= kAxis) {
      selected_ = (static_cast<int>(e->position().y()) - kAxis) / kRow;
      if (selected_ >= panel_.paths_.size()) selected_ = -1;
      update();
    }
    setFocus();
  }
  void mouseMoveEvent(QMouseEvent* e) override {
    if (!(e->buttons() & Qt::LeftButton) || press_.x() < kLeft) return;
    const QPoint p = e->position().toPoint();
    if (!moved_ && std::abs(p.x() - press_.x()) < 4) return;
    moved_ = true;
    const double span = static_cast<double>(panel_.end_ - panel_.begin_);
    const Time delta = static_cast<Time>(span * (drag_from_.x() - p.x()) / wave_width());
    panel_.set_view(drag_begin_ + delta, drag_begin_ + delta + (panel_.end_ - panel_.begin_));
    panel_.follow_->setChecked(false);
    // The view moved, so the origin of the drag moves with it.
    drag_from_ = p;
    drag_begin_ = panel_.begin_;
  }
  void mouseReleaseEvent(QMouseEvent* e) override {
    if (moved_ || press_.x() < kLeft) return;
    const Time t = std::max<Time>(time_at(static_cast<int>(e->position().x())), 0);
    if (e->modifiers() & Qt::ShiftModifier)
      panel_.set_cursors(panel_.a_, t);
    else
      panel_.set_cursors(t, std::nullopt);
  }
  void wheelEvent(QWheelEvent* e) override {
    if (e->position().x() < kLeft) {
      e->ignore();  // scrolls the rows
      return;
    }
    const double steps = e->angleDelta().y() / 120.0;
    if (steps == 0) return;
    panel_.zoom(std::pow(0.7, steps), time_at(static_cast<int>(e->position().x())));
    e->accept();
  }
  void keyPressEvent(QKeyEvent* e) override {
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && selected_ >= 0 &&
        selected_ < panel_.paths_.size())
      panel_.remove_signal(panel_.paths_[selected_]);
    else
      QWidget::keyPressEvent(e);
  }

 private:
  void draw_axis(QPainter& p);
  void draw_trace(QPainter& p, const WaveTrace& trace, int top);
  void draw_cursor(QPainter& p, std::optional<Time> t, const QColor& color, const QString& tag);

  WavePanel& panel_;
  QPoint press_, drag_from_;
  Time drag_begin_ = 0;
  bool moved_ = false;
  int selected_ = -1;
};

void WaveCanvas::draw_axis(QPainter& p) {
  const Theme& t = theme();
  const double span = static_cast<double>(panel_.end_ - panel_.begin_);
  const double step = nice_step(span / std::max(wave_width() / 110.0, 1.0));
  p.setPen(t.border);
  p.drawLine(0, kAxis - 1, width(), kAxis - 1);
  for (double tick = std::ceil(panel_.begin_ / step) * step; tick <= panel_.end_; tick += step) {
    const double x = x_of(static_cast<Time>(tick));
    p.setPen(t.grid);
    p.drawLine(QPointF(x, kAxis), QPointF(x, height()));
    p.setPen(t.dim);
    p.drawText(QRectF(x + 3, 0, 120, kAxis - 2), Qt::AlignVCenter | Qt::AlignLeft,
               format_wave_time(static_cast<Time>(tick)));
  }
}

void WaveCanvas::draw_cursor(QPainter& p, std::optional<Time> time, const QColor& color,
                             const QString& tag) {
  if (!time || *time < panel_.begin_ || *time > panel_.end_) return;
  const double x = x_of(*time);
  p.setPen(QPen(color, 1.5));
  p.drawLine(QPointF(x, 0), QPointF(x, height()));
  // A flag on the line, so that it does not run into the labels of the axis.
  const QRectF flag(x, kAxis - 15, 14, 14);
  p.fillRect(flag, color);
  p.setPen(theme().canvas);
  p.drawText(flag, Qt::AlignCenter, tag);
}

void WaveCanvas::draw_trace(QPainter& p, const WaveTrace& trace, int top) {
  const Theme& t = theme();
  const double left = kLeft;
  // Nothing is known beyond the end of the recording: the lines stop there.
  const double right = std::clamp(x_of(panel_.window_.end), left, double(kLeft + wave_width()));
  const double y_high = top + 6, y_low = top + kRow - 6, y_mid = top + kRow / 2.0;
  const bool bit = trace.width == 1;

  struct Step {
    double x;
    std::uint64_t value;
  };
  std::vector<Step> steps;
  if (trace.has_initial) steps.push_back({left, trace.initial});
  for (const WaveChange& c : trace.changes)
    steps.push_back({std::clamp(x_of(c.time), left, right), c.value});
  if (steps.empty()) return;

  if (bit) {
    p.setPen(QPen(t.high, 1.5));
    double y = steps.front().value ? y_high : y_low;
    double x = steps.front().x;
    for (std::size_t i = 1; i < steps.size(); ++i) {
      const double ny = steps[i].value ? y_high : y_low;
      p.drawLine(QPointF(x, y), QPointF(steps[i].x, y));
      if (ny != y) p.drawLine(QPointF(steps[i].x, y), QPointF(steps[i].x, ny));
      x = steps[i].x;
      y = ny;
    }
    p.drawLine(QPointF(x, y), QPointF(right, y));
    return;
  }

  // A bus: a box from change to change, with the value in it if there is room.
  p.setPen(QPen(t.bus, 1.2));
  const QFontMetrics fm(p.font());
  for (std::size_t i = 0; i < steps.size(); ++i) {
    const double x0 = steps[i].x;
    const double x1 = i + 1 < steps.size() ? steps[i + 1].x : right;
    if (x1 - x0 < 1.5) {
      p.drawLine(QPointF(x0, y_high), QPointF(x0, y_low));
      continue;
    }
    const double bevel = std::min(3.0, (x1 - x0) / 2);
    QPolygonF box;
    box << QPointF(x0, y_mid) << QPointF(x0 + bevel, y_high) << QPointF(x1 - bevel, y_high)
        << QPointF(x1, y_mid) << QPointF(x1 - bevel, y_low) << QPointF(x0 + bevel, y_low);
    p.drawPolygon(box);
    QString text = panel_.format(steps[i].value, trace.width);
    if (trace.truncated) text += QStringLiteral("…");
    if (fm.horizontalAdvance(text) + 6 < x1 - x0) {
      p.save();
      p.setPen(t.text);
      p.drawText(QRectF(x0, top, x1 - x0, kRow), Qt::AlignCenter, text);
      p.restore();
    }
  }
}

void WaveCanvas::paintEvent(QPaintEvent*) {
  const Theme& t = theme();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, false);
  p.fillRect(rect(), t.canvas);
  p.setPen(t.text);

  const int rows = static_cast<int>(panel_.paths_.size());
  if (rows == 0) {
    p.setPen(t.dim);
    p.drawText(rect(), Qt::AlignCenter,
               tr("Add signals with the button above, or from the Signals list"));
    return;
  }
  draw_axis(p);
  // Hatching where the simulation has not been yet.
  const double known = std::clamp(x_of(panel_.window_.end), double(kLeft), double(width()));
  p.fillRect(QRectF(known, kAxis, width() - known, rows * kRow),
             QBrush(t.grid, Qt::BDiagPattern));
  const std::optional<Time> now = panel_.a_;
  for (int r = 0; r < rows; ++r) {
    const int top = kAxis + r * kRow;
    if (r == selected_) p.fillRect(QRect(0, top, kLeft, kRow), t.alternate);
    p.setPen(t.grid);
    p.drawLine(0, top + kRow - 1, width(), top + kRow - 1);
    const QString& path = panel_.paths_[r];
    const WaveTrace* trace = panel_.trace_for(path);
    const bool known = !trace || trace->width != 0;
    p.setPen(known ? t.text : t.dim);
    p.drawText(QRect(6, top, kNames - 12, kRow), Qt::AlignVCenter | Qt::AlignLeft,
               p.fontMetrics().elidedText(path, Qt::ElideLeft, kNames - 12));
    p.setPen(t.dim);
    p.drawText(QRect(kNames, top, kValues - 6, kRow), Qt::AlignVCenter | Qt::AlignRight,
               known ? panel_.value_at(path, now ? *now : panel_.window_.end)
                     : QStringLiteral("no signal"));
    if (trace && known) {
      p.setClipRect(QRect(kLeft, top, wave_width(), kRow));
      draw_trace(p, *trace, top);
      p.setClipping(false);
    }
  }
  p.setPen(t.border);
  p.drawLine(kNames, 0, kNames, height());
  p.drawLine(kLeft, 0, kLeft, height());
  draw_cursor(p, panel_.a_, t.accent, QStringLiteral("A"));
  draw_cursor(p, panel_.b_, QColor(220, 160, 40), QStringLiteral("B"));
}

// --- The panel ---------------------------------------------------------------

WavePanel::WavePanel(SimulationController& simulation, QWidget* parent)
    : QWidget(parent), simulation_(simulation) {
  canvas_ = new WaveCanvas(*this);
  scroll_ = new QScrollArea;
  scroll_->setWidgetResizable(true);
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setWidget(canvas_);

  auto* add = new QPushButton(tr("Add signals…"));
  auto* remove = new QPushButton(tr("Remove all"));
  auto button = [this](const QString& text, const QString& tip) {
    auto* b = new QToolButton;
    b->setText(text);
    b->setToolTip(tip);
    return b;
  };
  auto* in = button(QStringLiteral("+"), tr("Zoom in"));
  auto* out = button(QStringLiteral("−"), tr("Zoom out"));
  auto* all = button(tr("Fit"), tr("Show everything recorded"));
  follow_ = new QCheckBox(tr("Follow"));
  follow_->setToolTip(tr("Keep the newest time in view while the simulation runs"));
  follow_->setChecked(true);
  radix_box_ = new QComboBox;
  radix_box_->addItems({tr("Hex"), tr("Decimal"), tr("Binary")});
  info_ = new QLabel;

  auto* bar = new QHBoxLayout;
  for (QWidget* w : std::initializer_list<QWidget*>{add, remove, in, out, all, follow_, radix_box_})
    bar->addWidget(w);
  bar->addWidget(info_, 1);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(4, 4, 4, 0);
  layout->addLayout(bar);
  layout->addWidget(scroll_, 1);

  connect(add, &QPushButton::clicked, this, [this] { Q_EMIT add_requested(); });
  connect(remove, &QPushButton::clicked, this, [this] { set_paths({}); });
  connect(in, &QToolButton::clicked, this, [this] { zoom(0.5, begin_ + (end_ - begin_) / 2); });
  connect(out, &QToolButton::clicked, this, [this] { zoom(2, begin_ + (end_ - begin_) / 2); });
  connect(all, &QToolButton::clicked, this, [this] {
    follow_->setChecked(false);
    fit();
  });
  connect(radix_box_, &QComboBox::currentIndexChanged, this,
          [this](int i) { set_radix(static_cast<Radix>(i)); });
  update_labels();
}

void WavePanel::add_signal(const QString& path) {
  if (paths_.contains(path)) return;
  paths_.push_back(path);
  canvas_->update_size();
  canvas_->update();
  Q_EMIT paths_changed();
}

void WavePanel::remove_signal(const QString& path) {
  if (!paths_.removeOne(path)) return;
  canvas_->update_size();
  canvas_->update();
  Q_EMIT paths_changed();
}

void WavePanel::set_paths(const QStringList& paths) {
  if (paths == paths_) return;
  paths_ = paths;
  canvas_->update_size();
  canvas_->update();
  Q_EMIT paths_changed();
}

void WavePanel::set_view(Time begin, Time end) {
  constexpr Time kShortest = 10;  // fs
  begin = std::max<Time>(begin, 0);
  end = std::max(end, begin + kShortest);
  begin_ = begin;
  end_ = end;
  update_labels();
  refresh();
}

void WavePanel::fit() {
  const WaveStore* store = simulation_.wave();
  Time begin = 0, end = 0;
  if (store) {
    const WaveWindow meta = store->read(0, 0, 1);
    begin = meta.begin;
    end = meta.end;
  }
  if (end <= begin) end = begin + 1000;  // 1 ps
  fitted_ = store != nullptr && store->end() > 0;
  set_view(begin, end + (end - begin) / 50);
}

void WavePanel::zoom(double factor, Time around) {
  const double span = static_cast<double>(end_ - begin_);
  const double ratio = std::clamp((static_cast<double>(around - begin_)) / span, 0.0, 1.0);
  const double longest = 1e15 * 9000;  // the range of simulated time
  const double now = std::clamp(span * factor, 10.0, longest);
  const Time begin = around - static_cast<Time>(ratio * now);
  set_view(begin, begin + static_cast<Time>(now));
}

void WavePanel::pan(Time delta) { set_view(begin_ + delta, end_ + delta); }

void WavePanel::set_cursors(std::optional<Time> a, std::optional<Time> b) {
  a_ = a;
  b_ = b;
  update_labels();
  canvas_->update();
}

void WavePanel::set_radix(Radix radix) {
  radix_ = radix;
  radix_box_->setCurrentIndex(static_cast<int>(radix));
  canvas_->update();
}

const WaveTrace* WavePanel::trace_for(const QString& path) const {
  const std::string key = path.toStdString();
  for (const WaveTrace& t : window_.traces)
    if (t.path == key) return &t;
  return nullptr;
}

QString WavePanel::format(std::uint64_t value, std::uint32_t width) const {
  const std::uint32_t bits = std::min<std::uint32_t>(width, 64);
  switch (radix_) {
    case Radix::Decimal:
      return QString::number(value);
    case Radix::Binary:
      return QStringLiteral("%1").arg(value, static_cast<int>(bits), 2, QLatin1Char('0'));
    case Radix::Hex:
      break;
  }
  return QStringLiteral("%1").arg(value, static_cast<int>((bits + 3) / 4), 16, QLatin1Char('0'))
      .toUpper();
}

QString WavePanel::value_at(const QString& path, Time time) const {
  const WaveTrace* trace = trace_for(path);
  if (!trace || trace->width == 0 || time < begin_ || time > end_ || time > window_.end)
    return QStringLiteral("-");
  std::optional<std::uint64_t> value;
  if (trace->has_initial) value = trace->initial;
  for (const WaveChange& c : trace->changes) {
    if (c.time > time) break;
    value = c.value;
  }
  return value ? format(*value, trace->width) : QStringLiteral("-");
}

void WavePanel::update_labels() {
  QString text = tr("view %1").arg(format_wave_time(end_ - begin_));
  if (a_) text += tr("   A %1").arg(format_wave_time(*a_));
  if (b_) text += tr("   B %1").arg(format_wave_time(*b_));
  if (a_ && b_) text += tr("   Δ %1").arg(format_wave_time(std::max(*a_, *b_) - std::min(*a_, *b_)));
  info_->setText(text);
}

void WavePanel::refresh() {
  const WaveStore* store = simulation_.wave();
  if (!store) {
    window_ = {};
    canvas_->update();
    return;
  }
  if (!isVisible()) return;
  const Time recorded = store->end();
  if (!fitted_ && recorded > 0) {
    // The first data: show all of it, but at least some clock cycles or a
    // microsecond, so that following the simulation shows something useful.
    fitted_ = true;
    const double hz = simulation_.loaded() ? simulation_.runner().clock_hz() : 0;
    const Time shortest = seconds_to_time(hz > 0 ? 40 / hz : 1e-6);
    set_view(0, std::max(recorded + recorded / 50, shortest));
    return;
  }
  if (follow() && recorded > end_) {
    const Time span = end_ - begin_;
    begin_ = recorded - span;
    end_ = recorded;
    begin_ = std::max<Time>(begin_, 0);
    end_ = begin_ + span;
    update_labels();
  }
  window_ = store->read(begin_, end_, canvas_->wave_width());
  canvas_->update();
}

void WavePanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  refresh();
}

void WavePanel::reset_view() {
  fitted_ = false;
  begin_ = 0;
  end_ = 1000;
  window_ = {};
  a_ = b_ = std::nullopt;
  update_labels();
  canvas_->update();
}

void WavePanel::restyle() { canvas_->update(); }

}  // namespace ahs::gui
