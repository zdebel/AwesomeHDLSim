// A waveform viewer: the recorded changes of selected signals against time.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
#include <QWidget>
#include <optional>

#include "app/simulation_controller.h"
#include "awesomehdlsim/wave.h"

namespace ahs::gui {

class WaveCanvas;

class WavePanel : public QWidget {
  Q_OBJECT
 public:
  explicit WavePanel(SimulationController& simulation, QWidget* parent = nullptr);

  // The signals shown, in order.
  QStringList paths() const { return paths_; }
  void add_signal(const QString& path);
  void remove_signal(const QString& path);
  void set_paths(const QStringList& paths);

  // The visible stretch of time.
  Time view_begin() const { return begin_; }
  Time view_end() const { return end_; }
  void set_view(Time begin, Time end);
  // Everything recorded.
  void fit();
  // Makes the view `factor` times as long, keeping `around` where it is on screen.
  void zoom(double factor, Time around);
  void pan(Time delta);
  // Cursor A is set by a click, B by a shift click; both are cleared by nullopt.
  std::optional<Time> cursor_a() const { return a_; }
  std::optional<Time> cursor_b() const { return b_; }
  void set_cursors(std::optional<Time> a, std::optional<Time> b);

  enum class Radix { Hex, Decimal, Binary };
  Radix radix() const { return radix_; }
  void set_radix(Radix radix);
  bool follow() const { return follow_->isChecked(); }

  // The value of a shown signal at a time within the view, as text: "-" if it is not
  // known.
  QString value_at(const QString& path, Time time) const;
  // The last data read from the recording.
  const WaveWindow& window() const { return window_; }

  // Takes the recording as it is now. Called as the simulation advances.
  void refresh();
  void restyle();
  // A new simulation was loaded: forget the view and the cursors, keep the signals.
  void reset_view();

 Q_SIGNALS:
  // The user changed the list: the simulation should record these.
  void paths_changed();
  void add_requested();

 protected:
  void showEvent(QShowEvent* event) override;

 private:
  friend class WaveCanvas;
  const WaveTrace* trace_for(const QString& path) const;
  void update_labels();
  QString format(std::uint64_t value, std::uint32_t width) const;

  SimulationController& simulation_;
  WaveCanvas* canvas_;
  QScrollArea* scroll_;
  QCheckBox* follow_;
  QComboBox* radix_box_;
  QLabel* info_;
  QStringList paths_;
  WaveWindow window_;
  Time begin_ = 0, end_ = 1000;
  std::optional<Time> a_, b_;
  Radix radix_ = Radix::Hex;
  bool fitted_ = false;
};

// "1.5 ns", for the axis and the cursors.
QString format_wave_time(Time time);

}  // namespace ahs::gui
