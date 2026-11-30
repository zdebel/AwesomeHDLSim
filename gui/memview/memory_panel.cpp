#include "memview/memory_panel.h"

#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>

#include "app/qt_util.h"
#include "awesomehdlsim/memory_file.h"

namespace ahs::gui {

namespace {

const QColor kChanged(255, 190, 40, 110);
// Rows asked for beyond the visible ones, so that scrolling a little shows
// values at once.
constexpr int kMargin = 8;

}  // namespace

void MemoryModel::set_layout(const MemoryView& view, std::uint32_t word_width,
                             std::uint32_t depth) {
  beginResetModel();
  view_ = view;
  width_ = word_width;
  depth_ = depth;
  now_ = before_ = {};
  endResetModel();
}

void MemoryModel::update(const MemoryWords& words, bool moved) {
  const bool same_place = words.first == now_.first && words.size() == now_.size();
  if (words == now_) {
    if (!moved) return;
    before_ = now_;
  } else {
    before_ = same_place ? now_ : words;
    now_ = words;
  }
  if (rowCount() && columnCount())
    Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
}

bool MemoryModel::changed(std::uint64_t word) const {
  return word >= now_.first && word - now_.first < now_.size() && word >= before_.first &&
         word - before_.first < before_.size() && now_.word(word) != before_.word(word);
}

int MemoryModel::rowCount(const QModelIndex& parent) const {
  if (parent.isValid() || !width_) return 0;
  return static_cast<int>((static_cast<std::uint64_t>(depth_) + view_.width - 1) / view_.width);
}

int MemoryModel::columnCount(const QModelIndex& parent) const {
  if (parent.isValid() || !width_) return 0;
  return static_cast<int>(view_.width) + (text_column() ? 1 : 0);
}

QVariant MemoryModel::data(const QModelIndex& index, int role) const {
  const std::uint64_t first = static_cast<std::uint64_t>(index.row()) * view_.width;
  if (text_column() && index.column() == static_cast<int>(view_.width)) {
    if (role != Qt::DisplayRole) return {};
    QString text;
    for (std::uint64_t w = first; w < first + view_.width && w < depth_; ++w)
      if (w >= now_.first && w - now_.first < now_.size())
        text += qs(word_characters(now_.word(w)));
    return text;
  }
  const std::uint64_t word = first + static_cast<std::uint64_t>(index.column());
  if (word >= depth_) return {};
  if (role == Qt::TextAlignmentRole) return QVariant::fromValue(Qt::Alignment(Qt::AlignCenter));
  if (role == Qt::BackgroundRole) return changed(word) ? QVariant(kChanged) : QVariant();
  if (role != Qt::DisplayRole) return {};
  if (word < now_.first || word - now_.first >= now_.size()) return QString();
  return qs(format_word(view_, now_.word(word)));
}

QVariant MemoryModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (role != Qt::DisplayRole) return {};
  if (orientation == Qt::Vertical)
    return QStringLiteral("%1").arg(static_cast<qulonglong>(section) * view_.width, 4, 16,
                                    QLatin1Char('0'));
  if (text_column() && section == static_cast<int>(view_.width)) return tr("text");
  return QStringLiteral("%1").arg(section, 0, 16);
}

// -----------------------------------------------------------------------------

MemoryPanel::MemoryPanel(SimulationController& simulation, QWidget* parent)
    : QWidget(parent), simulation_(simulation), model_(new MemoryModel(this)) {
  auto* layout = new QVBoxLayout(this);
  auto* top = new QHBoxLayout;
  auto labeled = [this](QHBoxLayout* row, const QString& text, QWidget* widget,
                        std::vector<ViewType> when = {}) {
    auto* box = new QWidget;
    auto* inner = new QHBoxLayout(box);
    inner->setContentsMargins(0, 0, 8, 0);
    inner->addWidget(new QLabel(text));
    inner->addWidget(widget);
    row->addWidget(box);
    if (!when.empty()) options_.emplace_back(box, std::move(when));
  };
  auto combo = [](const char* name) {
    auto* box = new QComboBox;
    box->setObjectName(QString::fromLatin1(name));
    box->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    return box;
  };
  auto spin = [](const char* name, int low, int high, int value) {
    auto* box = new QSpinBox;
    box->setObjectName(QString::fromLatin1(name));
    box->setRange(low, high);
    box->setValue(value);
    box->setKeyboardTracking(false);
    return box;
  };

  memory_ = combo("memory");
  type_ = combo("type");
  type_->addItems({tr("hex"), tr("ASCII"), tr("bits"), tr("numbers"), tr("image"),
                   tr("text screen")});
  saved_ = combo("saved");
  save_ = new QPushButton(tr("Save View…"));
  remove_ = new QPushButton(tr("Delete View"));
  labeled(top, tr("Memory:"), memory_);
  labeled(top, tr("Show as:"), type_);
  top->addStretch();
  labeled(top, tr("Saved:"), saved_);
  top->addWidget(save_);
  top->addWidget(remove_);
  layout->addLayout(top);

  using enum ViewType;
  const std::vector<ViewType> tables = {Hex, Ascii, Bits, Numbers};
  auto* bar = new QHBoxLayout;
  base_ = spin("base", 0, std::numeric_limits<int>::max(), 0);
  base_->setDisplayIntegerBase(16);
  base_->setPrefix(QStringLiteral("0x"));
  width_ = spin("width", 1, 4096, 16);
  height_ = spin("height", 1, 4096, 16);
  stride_ = spin("stride", 0, 1 << 24, 0);
  stride_->setSpecialValueText(tr("packed"));
  format_ = combo("format");
  for (int f = 0; f <= static_cast<int>(PixelFormat::Palette8); ++f)
    format_->addItem(QString::fromLatin1(to_string(static_cast<PixelFormat>(f))));
  format_->setCurrentIndex(static_cast<int>(PixelFormat::RGB332));
  scale_ = spin("scale", 1, 32, 1);
  signed_ = new QCheckBox(tr("signed"));
  signed_->setObjectName(QStringLiteral("signed"));
  msb_first_ = new QCheckBox(tr("high bits first"));
  msb_first_->setObjectName(QStringLiteral("msbFirst"));
  font_ = combo("font");
  font_->setEditable(true);
  font_->setInsertPolicy(QComboBox::NoInsert);
  font_->setMinimumWidth(200);
  font_->setToolTip(tr("A memory of the design, or a file relative to the project"));
  glyph_width_ = spin("glyphWidth", 1, 64, 8);
  glyph_height_ = spin("glyphHeight", 1, 64, 16);
  labeled(bar, tr("Address:"), base_);
  labeled(bar, tr("Columns:"), width_);
  labeled(bar, tr("Rows:"), height_, {Image, TextMode});
  labeled(bar, tr("Pixels:"), format_, {Image});
  labeled(bar, tr("Words per row:"), stride_, {Image});
  labeled(bar, QString(), msb_first_, {Image});
  labeled(bar, QString(), signed_, {Numbers});
  labeled(bar, tr("Font:"), font_, {TextMode});
  labeled(bar, tr("Glyph:"), glyph_width_, {TextMode});
  labeled(bar, QStringLiteral("×"), glyph_height_, {TextMode});
  labeled(bar, tr("Zoom:"), scale_, {Image, TextMode});
  bar->addStretch();
  layout->addLayout(bar);

  problem_ = new QLabel;
  problem_->setWordWrap(true);
  layout->addWidget(problem_);
  pages_ = new QStackedWidget;
  table_ = new QTableView;
  table_->setModel(model_);
  table_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  table_->verticalHeader()->setDefaultSectionSize(
      QFontMetrics(table_->font()).height() + 6);
  picture_ = new QLabel;
  picture_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  auto* scroll = new QScrollArea;
  scroll->setWidget(picture_);
  scroll->setWidgetResizable(true);
  pages_->addWidget(table_);
  pages_->addWidget(scroll);
  layout->addWidget(pages_, 1);

  auto changed = [this] {
    if (!applying_) apply();
  };
  connect(memory_, &QComboBox::currentIndexChanged, this, [this, changed] {
    if (!applying_) wanted_ = memory_->currentText();
    changed();
  });
  for (QComboBox* box : {type_, format_})
    connect(box, &QComboBox::currentIndexChanged, this, changed);
  connect(font_, &QComboBox::currentTextChanged, this, changed);
  for (QSpinBox* box : {width_, height_, stride_, scale_, glyph_width_, glyph_height_})
    connect(box, &QSpinBox::valueChanged, this, changed);
  for (QCheckBox* box : {signed_, msb_first_})
    connect(box, &QCheckBox::toggled, this, changed);
  connect(base_, &QSpinBox::valueChanged, this, [this] {
    if (applying_) return;
    if (pages_->currentIndex() == 0)
      go_to_base();
    else
      apply();
  });
  connect(table_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { request(); });
  connect(save_, &QPushButton::clicked, this, [this] {
    bool ok = false;
    const QString id = QInputDialog::getText(this, tr("Save View"), tr("Name of the view:"),
                                             QLineEdit::Normal, saved_->currentText(), &ok);
    if (ok && !id.trimmed().isEmpty()) save_as(id.trimmed());
  });
  connect(remove_, &QPushButton::clicked, this, [this] {
    if (saved_->currentIndex() >= 0) Q_EMIT remove_requested(saved_->currentText());
  });
  connect(saved_, &QComboBox::activated, this, [this](int i) {
    if (i >= 0 && i < static_cast<int>(saved_views_.size()))
      set_view(saved_views_[static_cast<std::size_t>(i)]);
  });
  connect(&simulation_, &SimulationController::loaded_changed, this, [this] { list_memories(); });
  connect(&simulation_, &SimulationController::updated, this, [this] { refresh(); });
  show_project(QString(), {});
  apply();
}

void MemoryPanel::show_project(const QString& project_file,
                               const std::vector<std::string>& views) {
  const std::filesystem::path directory =
      project_file.isEmpty() ? std::filesystem::path() : to_path(project_file).parent_path();
  const bool other = directory != directory_;
  directory_ = directory;
  fonts_.clear();
  const QString chosen = saved_->currentText();
  saved_views_.clear();
  const QSignalBlocker block(saved_);
  saved_->clear();
  for (const std::string& json : views) {
    try {
      saved_views_.push_back(parse_memory_view(json));
      saved_->addItem(qs(saved_views_.back().id));
    } catch (const std::exception& e) {
      Q_EMIT message(QString::fromUtf8(e.what()));
    }
  }
  saved_->setCurrentIndex(saved_->findText(chosen));
  save_->setEnabled(!project_file.isEmpty());
  remove_->setEnabled(!saved_views_.empty());
  // Another project: start with its first view.
  if (other) {
    wanted_.clear();
    if (!saved_views_.empty()) {
      saved_->setCurrentIndex(0);
      set_view(saved_views_.front());
    }
  }
}

MemoryView MemoryPanel::view() const {
  MemoryView v;
  v.id = saved_->currentText().toStdString();
  v.memory = (memory_->currentIndex() >= 0 ? memory_->currentText() : wanted_).toStdString();
  v.type = static_cast<ViewType>(type_->currentIndex());
  v.base = static_cast<std::uint32_t>(base_->value());
  v.width = static_cast<std::uint32_t>(width_->value());
  v.height = static_cast<std::uint32_t>(height_->value());
  v.stride = static_cast<std::uint32_t>(stride_->value());
  v.format = static_cast<PixelFormat>(format_->currentIndex());
  v.msb_first = msb_first_->isChecked();
  v.palette = palette_;
  v.scale = static_cast<std::uint32_t>(scale_->value());
  v.is_signed = signed_->isChecked();
  v.font = font_->currentText().toStdString();
  v.glyph_width = static_cast<std::uint32_t>(glyph_width_->value());
  v.glyph_height = static_cast<std::uint32_t>(glyph_height_->value());
  return v;
}

void MemoryPanel::set_view(const MemoryView& v) {
  applying_ = true;
  wanted_ = qs(v.memory);
  memory_->setCurrentIndex(memory_->findText(wanted_));
  type_->setCurrentIndex(static_cast<int>(v.type));
  base_->setValue(static_cast<int>(v.base));
  width_->setValue(static_cast<int>(v.width));
  height_->setValue(static_cast<int>(v.height));
  stride_->setValue(static_cast<int>(v.stride));
  format_->setCurrentIndex(static_cast<int>(v.format));
  msb_first_->setChecked(v.msb_first);
  palette_ = v.palette;
  scale_->setValue(static_cast<int>(v.scale));
  signed_->setChecked(v.is_signed);
  font_->setCurrentText(qs(v.font));
  glyph_width_->setValue(static_cast<int>(v.glyph_width));
  glyph_height_->setValue(static_cast<int>(v.glyph_height));
  applying_ = false;
  apply();
}

void MemoryPanel::save_as(const QString& id) {
  MemoryView v = view();
  v.id = id.toStdString();
  Q_EMIT save_requested(qs(memory_view_json(v)));
  saved_->setCurrentIndex(saved_->findText(id));
}

const WatchedMemory* MemoryPanel::find_memory(const std::string& path) const {
  for (const WatchedMemory& m : memories_)
    if (m.path == path) return &m;
  return nullptr;
}

void MemoryPanel::list_memories() {
  applying_ = true;
  fonts_.clear();  // the files may have changed
  memories_ = simulation_.loaded() ? simulation_.runner().memories()
                                   : std::vector<WatchedMemory>();
  const QString font = font_->currentText();
  memory_->clear();
  font_->clear();
  for (const WatchedMemory& m : memories_) {
    memory_->addItem(qs(m.path));
    memory_->setItemData(memory_->count() - 1,
                         tr("%1 words of %2 bits").arg(m.depth).arg(m.width), Qt::ToolTipRole);
    font_->addItem(qs(m.path));
  }
  font_->setCurrentText(font);
  const int wanted = memory_->findText(wanted_);
  memory_->setCurrentIndex(wanted >= 0 ? wanted : memories_.empty() ? -1 : 0);
  applying_ = false;
  shown_time_ = -1;
  apply();
}

void MemoryPanel::apply() {
  const MemoryView v = view();
  for (const auto& [widget, when] : options_)
    widget->setVisible(std::find(when.begin(), when.end(), v.type) != when.end());
  const bool picture = v.type == ViewType::Image || v.type == ViewType::TextMode;
  pages_->setCurrentIndex(picture ? 1 : 0);
  const WatchedMemory* m = find_memory(v.memory);
  model_->set_layout(v, m && !picture ? m->width : 0, m ? m->depth : 0);
  image_ = {};
  picture_->setPixmap({});
  problem_->setText(!simulation_.loaded()   ? tr("Build the project to see its memories.")
                    : memories_.empty()     ? tr("The design has no memories.")
                    : !m                    ? tr("The design has no memory %1.").arg(qs(v.memory))
                                            : QString());
  problem_->setVisible(!problem_->text().isEmpty());
  if (m && !picture) {
    table_->resizeColumnsToContents();
    // Room for any value of the memory.
    const QString sample = qs(format_word(v, Value(m->width)));
    const int digits = v.type == ViewType::Numbers
                           ? static_cast<int>(m->width / 3 + 2)
                           : static_cast<int>(sample.size());
    const int column =
        QFontMetrics(table_->font()).horizontalAdvance(QString(digits, '0')) + 14;
    for (std::uint32_t c = 0; c < v.width; ++c)
      table_->setColumnWidth(static_cast<int>(c), column);
    if (v.type == ViewType::Hex)
      table_->setColumnWidth(
          static_cast<int>(v.width),
          QFontMetrics(table_->font())
                  .horizontalAdvance(QString(
                      static_cast<int>(v.width * ((m->width + 7) / 8)), 'M')) +
              14);
    go_to_base();
  }
  request();
}

void MemoryPanel::go_to_base() {
  const int row = base_->value() / std::max(width_->value(), 1);
  if (row < model_->rowCount())
    table_->scrollTo(model_->index(row, 0), QAbstractItemView::PositionAtTop);
  request();
}

// Asks the simulation for the words on screen.
void MemoryPanel::request() {
  std::vector<MemoryRegion> regions;
  const MemoryView v = view();
  if (const WatchedMemory* m = find_memory(v.memory); m && isVisible()) {
    if (v.type == ViewType::Image || v.type == ViewType::TextMode) {
      regions.push_back({v.memory, v.base, words_shown(v, m->width)});
      if (v.type == ViewType::TextMode)
        if (const WatchedMemory* font = find_memory(v.font))
          regions.push_back({font->path, 0, font->depth});
    } else {
      const int row_height = std::max(table_->verticalHeader()->defaultSectionSize(), 1);
      const int first = std::max(table_->rowAt(0), 0);
      const int visible = table_->viewport()->height() / row_height + 1;
      const int from = std::max(first - kMargin, 0);
      regions.push_back({v.memory, static_cast<std::uint64_t>(from) * v.width,
                         static_cast<std::uint64_t>(first + visible + kMargin - from) *
                             v.width});
    }
  }
  const bool same = regions.size() == asked_.size() &&
                    std::equal(regions.begin(), regions.end(), asked_.begin(),
                               [](const MemoryRegion& a, const MemoryRegion& b) {
                                 return a.path == b.path && a.first == b.first &&
                                        a.count == b.count;
                               });
  if (!same || set_ != simulation_.memory_set()) {
    asked_ = regions;
    set_ = simulation_.watch_memory(std::move(regions));
  } else {
    refresh();
  }
}

const MemoryWords* MemoryPanel::font_file(const MemoryView& v) {
  if (v.font.empty() || directory_.empty()) return nullptr;
  const std::string key = v.font + "|" + std::to_string(v.glyph_width) + "x" +
                          std::to_string(v.glyph_height);
  const auto known = fonts_.find(key);
  if (known != fonts_.end()) return &known->second;
  MemoryWords words;
  try {
    words.chunks = load_memory_file(directory_ / v.font, v.glyph_width, 256 * v.glyph_height);
    words.width = v.glyph_width;
  } catch (const std::exception& e) {
    Q_EMIT message(QString::fromUtf8(e.what()));
  }
  // A file that cannot be read is complained about once.
  return &(fonts_[key] = std::move(words));
}

void MemoryPanel::refresh() {
  if (!simulation_.loaded()) return;
  const Snapshot& s = simulation_.state();
  if (set_ == 0 || s.memory_set != set_ || s.memories.empty()) return;
  const bool moved = s.time != shown_time_;
  shown_time_ = s.time;
  const MemoryView v = view();
  const MemoryWords& words = s.memories.front();
  if (v.type != ViewType::Image && v.type != ViewType::TextMode) {
    model_->update(words, moved);
    return;
  }
  Image image;
  try {
    if (v.type == ViewType::Image) {
      image = render_image(v, words);
    } else {
      const MemoryWords* font = s.memories.size() > 1 ? &s.memories[1] : font_file(v);
      if (!font || !font->width) {
        problem_->setText(tr("Choose a font: a memory of the design or a file."));
        problem_->setVisible(true);
        return;
      }
      problem_->setVisible(false);
      image = render_text_mode(v, words, *font);
    }
  } catch (const std::exception& e) {
    problem_->setText(QString::fromUtf8(e.what()));
    problem_->setVisible(true);
    return;
  }
  const QImage next = QImage(reinterpret_cast<const uchar*>(image.pixels.data()),
                             static_cast<int>(image.width), static_cast<int>(image.height),
                             QImage::Format_ARGB32)
                          .copy();
  if (next == image_ && !picture_->pixmap().isNull() &&
      picture_->pixmap().width() == next.width() * static_cast<int>(v.scale))
    return;
  image_ = next;
  picture_->setPixmap(QPixmap::fromImage(
      image_.scaled(image_.size() * static_cast<int>(v.scale), Qt::IgnoreAspectRatio,
                    Qt::FastTransformation)));
}

void MemoryPanel::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  request();
}
void MemoryPanel::hideEvent(QHideEvent* event) {
  QWidget::hideEvent(event);
  request();
}
void MemoryPanel::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  request();
}

}  // namespace ahs::gui
