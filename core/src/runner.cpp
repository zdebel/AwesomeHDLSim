#include "awesomehdlsim/runner.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <set>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/project.h"


namespace ahs {

namespace {

using namespace std::chrono_literals;

// How long the thread simulates before looking at commands again, how often it
// publishes while running, and over which interval it measures speed.
constexpr auto kSlice = 5ms;
constexpr auto kPublishInterval = 15ms;
constexpr auto kRateInterval = 500ms;
// Time steps between looks at the wall clock.
constexpr int kBatch = 64;
// How far, in wall clock seconds, a slow simulation may lag and still catch up.
constexpr double kMostOwed = 0.05;
// How long, in wall clock seconds, a viewer perceives as one moment.
constexpr double kMoment = 0.03;

constexpr Time kForever = std::numeric_limits<Time>::max();

Time add_saturated(Time a, Time b) { return b > kForever - a ? kForever : a + b; }

std::uint64_t add_saturated(std::uint64_t a, std::uint64_t b) {
  constexpr std::uint64_t kMost = std::numeric_limits<std::uint64_t>::max();
  return b > kMost - a ? kMost : a + b;
}

}  // namespace

SessionFactory project_session(const std::filesystem::path& manifest,
                               const std::filesystem::path& project_file,
                               std::shared_ptr<const ComponentRegistry> registry) {
  if (!registry) registry = ComponentRegistry::load_default();
  // Read once: a reset restarts the same design even if the files have changed.
  auto project = std::make_shared<const Project>(load_project(project_file));
  auto design = std::make_shared<const Design>(load_design(manifest));
  if (design->top != project->top)
    throw Error("the project's top module is " + project->top + " but the design was built for " +
                design->top);
  auto libraries = std::make_shared<LibraryCache>();
  // Keeps the libraries loaded between sessions, even if a rebuild removes them.
  auto loaded = std::make_shared<std::vector<std::shared_ptr<ModuleLibrary>>>();
  for (const auto& entry : design->modules)
    loaded->push_back(libraries->load(entry.second.library));

  return [project, design, libraries, loaded, registry](Simulator& simulator) {
    const InstanceId root = elaborate(simulator, *design, *libraries);
    SessionInfo info;
    info.board = std::make_shared<Board>(simulator, *project, root, registry);
    info.clock = info.board->reference_clock();
    for (const Board::ComponentInfo& c : info.board->components())
      for (const ComponentPort& p : c.ports)
        if (p.output) info.watch.push_back(c.id + "." + p.name);
    for (const Signal& s : simulator.signals())
      if (s.is_port && s.instance == root) info.watch.push_back(s.path);
    return info;
  };
}

SimulationRunner::SimulationRunner(SessionFactory factory) : factory_(std::move(factory)) {
  session_ = make_session();
  attach_wave();
  for (const Signal& s : session_.watched) signals_.push_back({s.path, s.width});
  for (const Signal& s : session_.simulator->signals()) {
    // "_123_" and "$..." are made up by the synthesis: nobody wants to look at them.
    const std::size_t dot = s.path.rfind('.');
    const std::string name = s.path.substr(dot == std::string::npos ? 0 : dot + 1);
    const bool made_up =
        name.empty() || name[0] == '$' ||
        (name.size() > 2 && name.front() == '_' && name.back() == '_' &&
         std::all_of(name.begin() + 1, name.end() - 1,
                     [](unsigned char c) { return std::isdigit(c) != 0; }));
    if (!made_up) all_signals_.push_back({s.path, s.width});
  }
  has_clock_ = session_.info.clock.has_value();
  if (has_clock_) clock_hz_ = session_.info.clock->freq_hz;
  for (const auto& [path, m] : session_.memories) memory_list_.push_back({path, m.width, m.depth});
  if (session_.info.board) components_ = session_.info.board->components();
  publish();
  thread_ = std::jthread([this](std::stop_token stop) { thread_main(stop); });
}

SimulationRunner::~SimulationRunner() {
  thread_.request_stop();
  wake_.release();
}

SimulationRunner::Session SimulationRunner::make_session() {
  Session session;
  session.simulator = std::make_unique<Simulator>();
  session.simulator->on_message([this](const Message& message) {
    const std::lock_guard lock(message_mutex_);
    // A terminal sends its text byte by byte: collect it.
    constexpr std::size_t kLongest = 65536;
    if (message.from_component && !messages_.list.empty()) {
      Message& last = messages_.list.back();
      if (last.from_component && last.instance == message.instance &&
          last.text.size() < kLongest) {
        last.text += message.text;
        return;
      }
    }
    if (messages_.list.size() < kMessageLimit)
      messages_.list.push_back(message);
    else
      ++messages_.dropped;
  });
  session.info = factory_(*session.simulator);
  const std::vector<Signal> all = session.simulator->signals();
  for (const std::string& path : session.info.watch) {
    const auto it = std::find_if(all.begin(), all.end(),
                                 [&](const Signal& s) { return s.path == path; });
    if (it == all.end()) throw Error("no signal " + path);
    session.watched.push_back(*it);
  }
  for (MemoryInfo& m : session.simulator->memories()) {
    std::string path = m.path;
    session.memories.emplace(std::move(path), std::move(m));
  }
  // Settle the initial state, including events due at time 0.
  session.simulator->run_until(0);
  return session;
}

SimulationRunner::Messages SimulationRunner::take_messages() {
  const std::lock_guard lock(message_mutex_);
  return std::exchange(messages_, {});
}

bool SimulationRunner::send(Command command) {
  if (!commands_.push(std::move(command))) return false;
  ++sent_;
  wake_.release();
  return true;
}

bool SimulationRunner::run() { return send(Run{}); }
bool SimulationRunner::pause() { return send(Pause{}); }
bool SimulationRunner::step_cycles(std::uint64_t count) { return send(StepCycles{count}); }
bool SimulationRunner::step_edges(std::uint64_t count) { return send(StepEdges{count}); }
bool SimulationRunner::step_time(Time duration) { return send(StepTime{duration}); }
bool SimulationRunner::reset() { return send(Reset{}); }
bool SimulationRunner::set_speed(double ratio) { return send(SetSpeed{ratio}); }
bool SimulationRunner::command_component(std::string id, ComponentCommand command) {
  return send(ToComponent{std::move(id), std::move(command)});
}
std::uint64_t SimulationRunner::watch_memory(std::vector<MemoryRegion> regions) {
  if (!send(WatchMemory{std::move(regions), memories_sent_ + 1})) return 0;
  return ++memories_sent_;
}
std::uint64_t SimulationRunner::probe(std::vector<std::string> paths) {
  if (!send(Probe{std::move(paths), probes_sent_ + 1})) return 0;
  return ++probes_sent_;
}

void SimulationRunner::rebase_pacing() {
  pace_wall_ = rate_wall_ = Clock::now();
  pace_time_ = rate_time_ = session_.simulator->now();
  rate_cycles_ = cycles_at(rate_time_);
}

// A cycle begins with its rising edge.
std::uint64_t SimulationRunner::cycles_at(Time time) const {
  return session_.info.clock ? (clock_edges(*session_.info.clock, time) + 1) / 2 : 0;
}

void SimulationRunner::fail(const std::string& message) {
  state_ = RunState::Failed;
  message_ = message;
  target_.reset();
}

const Signal* SimulationRunner::find_signal(const std::string& path) {
  if (session_.all.empty())
    for (Signal& s : session_.simulator->signals()) {
      std::string key = s.path;
      session_.all.emplace(std::move(key), std::move(s));
    }
  const auto it = session_.all.find(path);
  return it == session_.all.end() ? nullptr : &it->second;
}

void SimulationRunner::resolve_wave(bool keep) {
  wave_signals_.clear();
  wave_instances_.clear();
  std::vector<std::pair<std::string, std::uint32_t>> list;
  std::set<InstanceId> refresh;
  for (const std::string& path : wave_paths_) {
    const Signal* s = find_signal(path);
    wave_signals_.push_back(s);
    list.emplace_back(path, s ? s->width : 0);
    if (s && !s->is_port && !s->source) refresh.insert(s->instance);
  }
  wave_instances_.assign(refresh.begin(), refresh.end());
  wave_values_.assign(wave_paths_.size(), 0);
  wave_.start(std::move(list), keep);
  Simulator& sim = *session_.simulator;
  sample_wave(sim.now());
}

void SimulationRunner::sample_wave(Time time) {
  if (wave_signals_.empty()) return;
  Simulator& sim = *session_.simulator;
  for (InstanceId id : wave_instances_) sim.refresh(id);
  for (std::size_t i = 0; i < wave_signals_.size(); ++i)
    wave_values_[i] = wave_signals_[i] ? sim.read(*wave_signals_[i]).to_uint64() : 0;
  wave_.sample(time, wave_values_);
}

void SimulationRunner::attach_wave() {
  resolve_wave(false);
  session_.simulator->on_step([this](Time t) { sample_wave(t); });
}

bool SimulationRunner::record(std::vector<std::string> paths) {
  return send(Record{std::move(paths)});
}

void SimulationRunner::resolve_probes() {
  probed_.assign(probe_paths_.size(), std::nullopt);
  probe_instances_.clear();
  if (probe_paths_.empty()) return;
  find_signal(probe_paths_.front());  // fills session_.all
  std::set<InstanceId> refresh;
  for (std::size_t i = 0; i < probe_paths_.size(); ++i) {
    const auto it = session_.all.find(probe_paths_[i]);
    if (it == session_.all.end()) continue;
    probed_[i] = it->second;
    // Ports and external nets are always current; internal signals may not be.
    if (!it->second.is_port && !it->second.source) refresh.insert(it->second.instance);
  }
  probe_instances_.assign(refresh.begin(), refresh.end());
}

void SimulationRunner::apply(const Command& command) {
  if (const auto* watch = std::get_if<WatchMemory>(&command)) {
    regions_ = watch->regions;
    memory_set_ = watch->id;
    return;
  }
  if (const auto* probe = std::get_if<Probe>(&command)) {
    probe_paths_ = probe->paths;
    probe_set_ = probe->id;
    resolve_probes();
    return;
  }
  if (const auto* record = std::get_if<Record>(&command)) {
    wave_paths_ = record->paths;
    resolve_wave(true);
    return;
  }
  if (std::holds_alternative<Reset>(command)) {
    state_ = RunState::Paused;
    message_.clear();
    target_.reset();
    cycles_per_second_ = time_per_second_ = 0;
    try {
      session_ = make_session();
      resolve_probes();
      attach_wave();
    } catch (const std::exception& e) {
      fail(e.what());
    }
    return;
  }
  if (const auto* speed = std::get_if<SetSpeed>(&command)) {
    speed_ = std::isfinite(speed->ratio) && speed->ratio > 0 ? speed->ratio : 0;
    if (state_ == RunState::Running) rebase_pacing();
    return;
  }
  // A failed simulation is in an undefined state until it is reset.
  if (state_ == RunState::Failed) return;
  if (const auto* action = std::get_if<ToComponent>(&command)) {
    if (session_.info.board) {
      try {
        session_.info.board->command(action->id, action->command);
      } catch (const std::exception& e) {
        fail(e.what());
      }
    }
    return;
  }

  if (std::holds_alternative<Pause>(command)) {
    state_ = RunState::Paused;
    target_.reset();
    return;
  }
  const Time now = session_.simulator->now();
  if (std::holds_alternative<Run>(command)) {
    target_.reset();
  } else if (const auto* time = std::get_if<StepTime>(&command)) {
    if (time->duration <= 0) return;
    target_ = add_saturated(now, time->duration);
  } else {
    const auto* by_edges = std::get_if<StepEdges>(&command);
    const std::uint64_t count =
        by_edges ? by_edges->count : std::get<StepCycles>(command).count;
    if (count == 0) return;
    if (!session_.info.clock) {
      message_ = "there is no clock to step by";
      return;
    }
    const ClockParams& clock = *session_.info.clock;
    // Index of the last edge to be reached.
    std::uint64_t last = 0;
    if (by_edges) {
      last = add_saturated(clock_edges(clock, now), count - 1);
    } else {
      // Rising edges have even indices.
      const std::uint64_t cycle = add_saturated(cycles_at(now), count - 1);
      last = add_saturated(cycle, cycle);
    }
    target_ = clock_edge_time(clock, last);
  }
  message_.clear();
  state_ = RunState::Running;
  rebase_pacing();
}

// Simulates for at most one slice of wall clock time.
void SimulationRunner::advance() {
  Simulator& sim = *session_.simulator;
  const auto start = Clock::now();
  // How far pacing allows the simulation to be by now.
  Time allowed = kForever;
  const double rate = speed_ > 0 ? speed_ : kFastest;
  if (!target_) {
    const double elapsed = std::chrono::duration<double>(start - pace_wall_).count();
    const double ahead = elapsed * rate * static_cast<double>(kSecond);
    allowed = ahead >= static_cast<double>(kForever - pace_time_)
                  ? kForever
                  : pace_time_ + static_cast<Time>(ahead);
  }
  const Time limit = target_ ? *target_ : allowed;

  while (true) {
    for (int i = 0; i < kBatch; ++i) {
      const std::optional<Time> next = sim.next_event();
      if (!next || *next > limit) {
        if (target_) {
          sim.run_until(*target_);
          target_.reset();
          state_ = RunState::Paused;
        } else if (next ? *next <= kForever - 1 : speed_ > 0) {
          // Caught up with the wall clock: wait for it, or for a command. A
          // permit taken here is not missed: the thread keeps running and looks
          // at the queue next.
          sim.run_until(std::max(limit, sim.now()));
          static_cast<void>(wake_.try_acquire_for(kSlice));
        } else if (!next) {
          state_ = RunState::Paused;
          // A clock stops scheduling when its next edge is out of range.
          message_ = session_.info.clock && sim.now() > kForever / 2
                         ? "the end of the simulated time range (2.5 hours) has been reached: "
                           "reset to start over"
                         : "nothing is left to simulate: no clock or other event is pending";
        } else {
          // Time itself is exhausted.
          state_ = RunState::Paused;
          message_ = "the end of the simulation time range has been reached";
        }
        return;
      }
      sim.run_until(*next);
    }
    if (Clock::now() - start >= kSlice) break;
  }
  // Too slow for the requested speed: forget what is owed beyond a moment, so as
  // not to catch up in a burst later. Forgetting all of it would let the next
  // slice believe it is on time, and wait.
  if (!target_) {
    const auto now = Clock::now();
    const double owed = std::chrono::duration<double>(now - pace_wall_).count() * rate *
                            static_cast<double>(kSecond) -
                        static_cast<double>(sim.now() - pace_time_);
    const double most = kMostOwed * rate * static_cast<double>(kSecond);
    if (owed > most) {
      pace_wall_ = now;
      pace_time_ = most >= static_cast<double>(kForever - sim.now())
                       ? kForever
                       : sim.now() + static_cast<Time>(most);
    }
  }
}

void SimulationRunner::publish() {
  Snapshot& s = snapshots_.back();
  Simulator& sim = *session_.simulator;
  wave_.extend(sim.now());
  s.state = state_;
  s.time = sim.now();
  s.edges = session_.info.clock ? clock_edges(*session_.info.clock, s.time) : 0;
  s.cycles = cycles_at(s.time);
  s.cycles_per_second = cycles_per_second_;
  s.time_per_second = time_per_second_;
  s.values.clear();
  // After a failure signals may be inconsistent, but they are still readable.
  for (const Signal& signal : session_.watched) s.values.push_back(sim.read(signal));
  s.probe_set = probe_set_;
  s.probes.clear();
  for (InstanceId id : probe_instances_) sim.refresh(id);
  for (const std::optional<Signal>& signal : probed_)
    s.probes.push_back(signal ? sim.read(*signal) : Value());
  s.components.clear();
  if (session_.info.board) {
    // Running continuously, components blend what changes faster than the eye;
    // standing still or stepping, they show the present.
    double blend = 0;
    if (state_ == RunState::Running && !target_)
      blend = (speed_ > 0 ? speed_ : time_per_second_) * kMoment;
    session_.info.board->set_visual_window(
        static_cast<Time>(blend * static_cast<double>(kSecond)));
    session_.info.board->snapshot(s.components);
    session_.info.board->frames(s.frames);
  } else {
    s.frames.clear();
  }
  s.memory_set = memory_set_;
  s.memories.resize(regions_.size());
  for (std::size_t i = 0; i < regions_.size(); ++i) {
    MemoryWords& words = s.memories[i];
    const MemoryRegion& region = regions_[i];
    const auto it = session_.memories.find(region.path);
    words.chunks.clear();
    words.width = 0;
    words.first = 0;
    if (it == session_.memories.end()) continue;
    const MemoryInfo& m = it->second;
    const std::uint64_t first = std::min<std::uint64_t>(region.first, m.depth);
    const std::uint64_t count = std::min<std::uint64_t>(region.count, m.depth - first);
    const std::size_t stride = Value::chunks_for(m.width);
    words.width = m.width;
    words.first = static_cast<std::uint32_t>(first);
    if (m.word_bytes == 0) {
      words.chunks.assign(m.data + first * stride, m.data + (first + count) * stride);
    } else {
      // Words of the bytes of the model, as chunks.
      words.chunks.assign(count * stride, 0);
      const auto* bytes = reinterpret_cast<const unsigned char*>(m.data);
      const std::size_t take = std::min<std::size_t>(m.word_bytes, stride * sizeof(std::uint32_t));
      for (std::uint64_t k = 0; k < count; ++k)
        std::memcpy(&words.chunks[k * stride], bytes + (first + k) * m.word_bytes, take);
    }
  }
  s.message = message_;
  s.commands = commands_done_;
  snapshots_.publish();
}

void SimulationRunner::thread_main(std::stop_token stop) {
  auto published = Clock::now();
  while (!stop.stop_requested()) {
    bool changed = false;
    for (Command command; commands_.pop(command);) {
      apply(command);
      ++commands_done_;
      changed = true;
    }
    const bool was_running = state_ == RunState::Running;
    if (was_running) {
      try {
        advance();
      } catch (const std::exception& e) {
        fail(e.what());
      }
    }
    const auto now = Clock::now();
    if (state_ == RunState::Running && now - rate_wall_ >= kRateInterval) {
      const double seconds = std::chrono::duration<double>(now - rate_wall_).count();
      const Time time = session_.simulator->now();
      const std::uint64_t cycles = cycles_at(time);
      cycles_per_second_ = static_cast<double>(cycles - rate_cycles_) / seconds;
      time_per_second_ =
          static_cast<double>(time - rate_time_) / static_cast<double>(kSecond) / seconds;
      rate_wall_ = now;
      rate_time_ = time;
      rate_cycles_ = cycles;
    }
    const bool stopped = was_running && state_ != RunState::Running;
    if (changed || stopped || (was_running && now - published >= kPublishInterval)) {
      publish();
      published = now;
    }
    // Every command released the semaphore once. Permits left over from commands
    // handled while running only cause extra turns of this loop.
    if (state_ != RunState::Running) wake_.acquire();
  }
}

}  // namespace ahs
