// The GUI side of the simulation thread: sends commands and polls snapshots at
// the display rate.
#pragma once
#include <QObject>
#include <QString>
#include <QTimer>
#include <memory>

#include "awesomehdlsim/runner.h"

namespace ahs::gui {

class SimulationController : public QObject {
  Q_OBJECT
 public:
  explicit SimulationController(QObject* parent = nullptr);

  // Replaces the current simulation. Throws Error, leaving none loaded.
  void load(SessionFactory factory);
  void unload();
  bool loaded() const { return runner_ != nullptr; }
  // Only while loaded.
  const SimulationRunner& runner() const { return *runner_; }
  // The last snapshot passed to updated(); a default one while unloaded.
  const Snapshot& state() const { return state_; }

  void run();
  void pause();
  void step_cycles(std::uint64_t count);
  void step_edges(std::uint64_t count);
  void step_time(Time duration);
  void reset();
  void command_component(const QString& id, const ComponentCommand& command);
  // Kept across load().
  void set_speed(double ratio);
  // The signals whose values state().probes carries once state().probe_set is
  // the returned number. Returns 0 while nothing is loaded; kept across load().
  std::uint64_t set_probes(std::vector<std::string> paths);
  std::uint64_t probe_set() const { return probe_set_; }
  // Records the changes of these signals; kept across load(). The recording is
  // in wave() while loaded.
  void record(std::vector<std::string> paths);
  const WaveStore* wave() const { return runner_ ? &runner_->wave() : nullptr; }
  // Likewise for the memory words in state().memories.
  std::uint64_t watch_memory(std::vector<MemoryRegion> regions);
  std::uint64_t memory_set() const { return memory_set_; }

 Q_SIGNALS:
  void loaded_changed();
  void updated();
  void design_message(const ahs::Message& message);
  void messages_dropped(quint64 count);

 private:
  void poll();

  std::unique_ptr<SimulationRunner> runner_;
  Snapshot state_;
  double speed_ = 0;
  std::vector<std::string> probes_;
  std::uint64_t probe_set_ = 0;
  std::vector<std::string> recorded_;
  std::vector<MemoryRegion> regions_;
  std::uint64_t memory_set_ = 0;
  QTimer timer_;
};

}  // namespace ahs::gui
