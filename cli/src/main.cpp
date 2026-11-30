// ahs-run: builds a project and simulates it without a GUI.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "awesomehdlsim/board.h"
#include "awesomehdlsim/compiler.h"
#include "awesomehdlsim/design.h"
#include "awesomehdlsim/error.h"
#include "awesomehdlsim/project.h"
#include "awesomehdlsim/vcd.h"

namespace {

constexpr const char* kUsage =
    "usage: ahs-run <project.ahs.json> [--build] [--time <duration>] [options]\n"
    "  --build             compile the project's sources first\n"
    "  --time <duration>   simulate for this long, e.g. 500ns or 1ms\n"
    "  --vcd <file>        record signals to a VCD file\n"
    "  --trace <pattern>   signal to record, may be repeated; '*' and '?' are wildcards\n"
    "                      (default: the project's \"trace\" list, else the top ports)\n"
    "  --list-signals      print the signals of the design and exit\n"
    "  --cache <dir>       build directory (default: .cache next to the project)\n"
    "  --design <file>     design manifest to simulate (default: <cache>/design.json)\n"
    "  --jobs <n>          parallel compilations\n"
    "  --toolchain <dir>   OSS CAD Suite directory\n";

struct Options {
  std::string project;
  std::optional<ahs::Time> time;
  std::string vcd;
  std::string design;
  std::string cache;
  std::string toolchain;
  std::vector<std::string> trace;
  unsigned jobs = 0;
  bool build = false;
  bool list_signals = false;
};

// Returns nothing if help was requested.
std::optional<Options> parse_arguments(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    auto value = [&]() -> std::string {
      if (++i >= argc) throw ahs::Error(std::string(arg) + " needs a value");
      return argv[i];
    };
    if (arg == "--help" || arg == "-h") return std::nullopt;
    if (arg == "--time")
      options.time = ahs::parse_time(value());
    else if (arg == "--vcd")
      options.vcd = value();
    else if (arg == "--trace")
      options.trace.push_back(value());
    else if (arg == "--design")
      options.design = value();
    else if (arg == "--cache")
      options.cache = value();
    else if (arg == "--toolchain")
      options.toolchain = value();
    else if (arg == "--jobs") {
      const std::string text = value();
      if (text.empty() || text.size() > 4 ||
          text.find_first_not_of("0123456789") != std::string::npos || std::stoi(text) == 0)
        throw ahs::Error("--jobs needs a positive number");
      options.jobs = static_cast<unsigned>(std::stoi(text));
    } else if (arg == "--build")
      options.build = true;
    else if (arg == "--list-signals")
      options.list_signals = true;
    else if (arg.starts_with("-"))
      throw ahs::Error("unknown option " + std::string(arg));
    else if (options.project.empty())
      options.project = arg;
    else
      throw ahs::Error("more than one project file");
  }
  if (options.project.empty()) throw ahs::Error("no project file");
  if (!options.time && !options.list_signals && !options.build)
    throw ahs::Error("nothing to do: give --build, --time or --list-signals");
  if (!options.vcd.empty() && !options.time) throw ahs::Error("--vcd needs --time");
  if (!options.trace.empty() && options.vcd.empty()) throw ahs::Error("--trace needs --vcd");
  if (options.build && !options.design.empty())
    throw ahs::Error("--design cannot be combined with --build");
  return options;
}

std::atomic<bool> interrupted{false};

extern "C" void on_interrupt(int) { interrupted = true; }

// Turns Ctrl+C into a cancelled build: the tools run in process groups of their
// own and would otherwise keep running.
class InterruptibleBuild {
 public:
  InterruptibleBuild()
      : previous_int_(std::signal(SIGINT, on_interrupt)),
        previous_term_(std::signal(SIGTERM, on_interrupt)),
        watcher_([this](std::stop_token done) {
          while (!done.stop_requested()) {
            if (interrupted) source_.request_stop();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
          }
        }) {}
  ~InterruptibleBuild() {
    std::signal(SIGINT, previous_int_);
    std::signal(SIGTERM, previous_term_);
  }
  std::stop_token token() const { return source_.get_token(); }

 private:
  std::stop_source source_;
  void (*previous_int_)(int);
  void (*previous_term_)(int);
  std::jthread watcher_;
};

// Returns the manifest, or nothing if the build failed.
std::optional<std::filesystem::path> build(const Options& options) {
  const ahs::BuildSettings settings = ahs::load_build_settings(options.project);
  ahs::Toolchain preset;
  preset.oss_cad_root = options.toolchain;
  const ahs::Toolchain toolchain = ahs::Toolchain::detect(preset);
  ahs::BuildOptions build_options;
  build_options.cache_dir = options.cache;
  build_options.jobs = options.jobs;
  build_options.progress = [](const ahs::Progress& p) {
    if (p.total)
      std::fprintf(stderr, "ahs-run: %s %zu/%zu %s\n", p.stage.c_str(), p.done, p.total,
                   p.text.c_str());
    else
      std::fprintf(stderr, "ahs-run: %s %s\n", p.stage.c_str(), p.text.c_str());
  };

  const InterruptibleBuild interrupt;
  build_options.stop = interrupt.token();
  const auto start = std::chrono::steady_clock::now();
  const ahs::BuildResult result = ahs::build(settings, toolchain, build_options);
  const double seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  for (const ahs::Diagnostic& d : result.diagnostics)
    std::fprintf(stderr, "%s\n", d.to_string().c_str());
  if (!result.success) {
    std::fprintf(stderr, "ahs-run: build %s\n", result.cancelled ? "interrupted" : "failed");
    return std::nullopt;
  }
  if (result.up_to_date)
    std::fprintf(stderr, "ahs-run: up to date (%.3f s)\n", seconds);
  else
    std::fprintf(stderr, "ahs-run: built in %.2f s: %zu libraries compiled, %zu reused\n",
                 seconds, result.compiled.size(), result.reused);
  return result.manifest;
}

int run(const Options& options) {
  const std::filesystem::path project_path = options.project;
  std::filesystem::path manifest = options.design;
  if (options.build) {
    const auto built = build(options);
    if (!built) return 1;
    manifest = *built;
    if (!options.time && !options.list_signals) return 0;
  } else if (manifest.empty()) {
    const std::filesystem::path cache = options.cache.empty()
                                            ? project_path.parent_path() / ".cache"
                                            : std::filesystem::path(options.cache);
    manifest = cache / "design.json";
  }

  const ahs::Project project = ahs::load_project(project_path);
  const ahs::Design design = ahs::load_design(manifest);
  if (design.top != project.top)
    throw ahs::Error("the project's top module is " + project.top + " but the design was built for " +
                     design.top);

  ahs::LibraryCache libraries;
  ahs::Simulator simulator;
  const ahs::InstanceId root = ahs::elaborate(simulator, design, libraries);
  // Declared after the simulator, so destroyed before it.
  ahs::Board board(simulator, project, root, ahs::ComponentRegistry::load_default());
  for (const std::string& port : board.unconnected())
    std::fprintf(stderr, "ahs-run: warning: input %s is not connected and stays 0\n",
                 port.c_str());

  if (options.list_signals) {
    for (const ahs::Signal& s : simulator.signals())
      std::printf("%s [%u]\n", s.path.c_str(), s.width);
    return 0;
  }

  // Components send text piece by piece: it is printed line by line.
  std::map<std::string, std::string> lines;
  simulator.on_message([&lines](const ahs::Message& m) {
    if (m.from_component) {
      std::string& line = lines[m.instance];
      for (char c : m.text) {
        if (c == '\n') {
          std::printf("[%s] %s: %s\n", ahs::format_time(m.time).c_str(), m.instance.c_str(),
                      line.c_str());
          line.clear();
        } else if (c != '\r') {
          line += c;
        }
      }
      return;
    }
    std::string text = m.text;
    while (text.ends_with('\n')) text.pop_back();
    std::printf("[%s] %s: %s%s\n", ahs::format_time(m.time).c_str(), m.instance.c_str(),
                m.assertion ? "assertion failed " : "", text.c_str());
  });

  std::ofstream vcd;
  std::optional<ahs::Tracer> tracer;
  if (!options.vcd.empty()) {
    std::vector<std::string> patterns = options.trace.empty() ? project.trace : options.trace;
    if (patterns.empty()) {
      for (const ahs::Signal& s : simulator.signals())
        if (s.is_port && s.instance == root) patterns.push_back(s.path);
    }
    vcd.open(options.vcd, std::ios::binary);
    if (!vcd) throw ahs::Error("cannot write " + options.vcd);
    tracer.emplace(simulator, vcd, patterns);
  }

  const auto start = std::chrono::steady_clock::now();
  simulator.run_until(*options.time);
  const double seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

  for (const auto& [id, line] : lines)
    if (!line.empty()) std::printf("[end] %s: %s\n", id.c_str(), line.c_str());
  if (tracer) {
    tracer->finish();
    if (!vcd) throw ahs::Error("writing " + options.vcd + " failed");
  }
  const ahs::Statistics& s = simulator.statistics();
  std::fprintf(stderr,
               "ahs-run: simulated %s in %.3f s: %zu instances, %llu time steps, %llu deltas, "
               "%llu evals\n",
               ahs::format_time(simulator.now()).c_str(), seconds, simulator.instance_count(),
               static_cast<unsigned long long>(s.time_steps),
               static_cast<unsigned long long>(s.deltas),
               static_cast<unsigned long long>(s.evals));
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const std::optional<Options> options = parse_arguments(argc, argv);
    if (!options) {
      std::fputs(kUsage, stdout);
      return 0;
    }
    return run(*options);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "ahs-run: error: %s\n", e.what());
    if (argc < 2) std::fputs(kUsage, stderr);
    return 1;
  }
}
