#include "app/simulation_controller.h"

namespace ahs::gui {

namespace {
constexpr int kFrameMilliseconds = 33;
}

SimulationController::SimulationController(QObject* parent) : QObject(parent) {
  timer_.setInterval(kFrameMilliseconds);
  connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
}

void SimulationController::load(SessionFactory factory) {
  unload();
  runner_ = std::make_unique<SimulationRunner>(std::move(factory));
  runner_->set_speed(speed_);
  probe_set_ = runner_->probe(probes_);
  memory_set_ = runner_->watch_memory(regions_);
  if (!recorded_.empty()) runner_->record(recorded_);
  state_ = runner_->snapshot();
  timer_.start();
  Q_EMIT loaded_changed();
  Q_EMIT updated();
}

void SimulationController::unload() {
  if (!runner_) return;
  timer_.stop();
  runner_.reset();
  state_ = Snapshot();
  probe_set_ = 0;
  memory_set_ = 0;
  Q_EMIT loaded_changed();
  Q_EMIT updated();
}

void SimulationController::poll() {
  // The snapshot first: messages that led to the state in it are then in hand.
  const Snapshot& s = runner_->snapshot();
  const SimulationRunner::Messages messages = runner_->take_messages();
  for (const Message& m : messages.list) Q_EMIT design_message(m);
  if (messages.dropped) Q_EMIT messages_dropped(messages.dropped);
  if (s.state == state_.state && s.time == state_.time && s.commands == state_.commands &&
      s.message == state_.message && s.cycles_per_second == state_.cycles_per_second &&
      s.values == state_.values && s.probe_set == state_.probe_set && s.probes == state_.probes &&
      s.components == state_.components && s.frames == state_.frames &&
      s.memory_set == state_.memory_set && s.memories == state_.memories)
    return;
  state_ = s;
  Q_EMIT updated();
}

void SimulationController::run() {
  if (runner_) runner_->run();
}
void SimulationController::pause() {
  if (runner_) runner_->pause();
}
void SimulationController::step_cycles(std::uint64_t count) {
  if (runner_) runner_->step_cycles(count);
}
void SimulationController::step_edges(std::uint64_t count) {
  if (runner_) runner_->step_edges(count);
}
void SimulationController::step_time(Time duration) {
  if (runner_) runner_->step_time(duration);
}
void SimulationController::command_component(const QString& id,
                                             const ComponentCommand& command) {
  if (runner_) runner_->command_component(id.toStdString(), command);
}
void SimulationController::reset() {
  if (runner_) runner_->reset();
}
std::uint64_t SimulationController::set_probes(std::vector<std::string> paths) {
  probes_ = std::move(paths);
  probe_set_ = runner_ ? runner_->probe(probes_) : 0;
  return probe_set_;
}
void SimulationController::record(std::vector<std::string> paths) {
  recorded_ = std::move(paths);
  if (runner_) runner_->record(recorded_);
}
std::uint64_t SimulationController::watch_memory(std::vector<MemoryRegion> regions) {
  regions_ = std::move(regions);
  memory_set_ = runner_ ? runner_->watch_memory(regions_) : 0;
  return memory_set_;
}
void SimulationController::set_speed(double ratio) {
  speed_ = ratio;
  if (runner_) runner_->set_speed(ratio);
}

}  // namespace ahs::gui
