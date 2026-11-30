// Shows a memory of the running design: as a table of words, as a picture or as
// a text screen.
#pragma once
#include <QAbstractTableModel>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableView>
#include <QWidget>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "app/simulation_controller.h"
#include "awesomehdlsim/memory_view.h"

namespace ahs::gui {

// The whole memory as rows of words. Only the words handed to update() are
// known; the panel asks for the visible ones.
class MemoryModel : public QAbstractTableModel {
 public:
  using QAbstractTableModel::QAbstractTableModel;

  void set_layout(const MemoryView& view, std::uint32_t word_width, std::uint32_t depth);
  // New words. Those differing from the ones before are highlighted until the
  // simulation moves on; `moved` says it has since the last call.
  void update(const MemoryWords& words, bool moved);
  bool changed(std::uint64_t word) const;

  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role) const override;
  QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

 private:
  bool text_column() const { return view_.type == ViewType::Hex; }

  MemoryView view_;
  std::uint32_t width_ = 0, depth_ = 0;
  MemoryWords now_, before_;
};

class MemoryPanel : public QWidget {
  Q_OBJECT
 public:
  explicit MemoryPanel(SimulationController& simulation, QWidget* parent = nullptr);

  // The project's directory resolves font files; the views are those saved in it.
  void show_project(const QString& project_file, const std::vector<std::string>& views);

  // The view as the controls describe it, and its application to them.
  MemoryView view() const;
  void set_view(const MemoryView& view);

  QComboBox* memory_box() const { return memory_; }
  QComboBox* saved_box() const { return saved_; }
  const MemoryModel& model() const { return *model_; }
  // The picture of an image or text view, null if there is none.
  const QImage& image() const { return image_; }
  // Asks for the view to be saved under a name, as the button does.
  void save_as(const QString& id);

 Q_SIGNALS:
  void save_requested(const QString& view);
  void remove_requested(const QString& id);
  void message(const QString& text);

 protected:
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;

 private:
  void list_memories();
  // The controls changed: lay out the display and ask for what it needs.
  void apply();
  void request();
  void refresh();
  void go_to_base();
  const WatchedMemory* find_memory(const std::string& path) const;
  // The glyphs of a text view when they come from a file.
  const MemoryWords* font_file(const MemoryView& view);

  SimulationController& simulation_;
  std::filesystem::path directory_;
  std::vector<MemoryView> saved_views_;
  std::vector<WatchedMemory> memories_;
  QString wanted_;  // the memory to show once it exists
  bool applying_ = false;
  std::vector<std::uint32_t> palette_;  // of the loaded view; not editable here

  QComboBox *saved_, *memory_, *type_, *format_;
  QComboBox* font_;
  QSpinBox *base_, *width_, *height_, *stride_, *scale_, *glyph_width_, *glyph_height_;
  QCheckBox *signed_, *msb_first_;
  QPushButton *save_, *remove_;
  std::vector<std::pair<QWidget*, std::vector<ViewType>>> options_;  // when shown
  QStackedWidget* pages_;
  QTableView* table_;
  MemoryModel* model_;
  QLabel *picture_, *problem_;
  QImage image_;

  std::uint64_t set_ = 0;  // the words asked for
  std::vector<MemoryRegion> asked_;
  Time shown_time_ = -1;
  std::map<std::string, MemoryWords> fonts_;  // by file and shape
};

}  // namespace ahs::gui
