// ahs-run: headless simulation of a compiled design.
#include <chrono>
#include <cstdio>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "awesomehdlsim/design.h"
#include "awesomehdlsim/error.h"
#include "awesomehdlsim/project.h"
#include "awesomehdlsim/vcd.h"

namespace {

constexpr const char* kUsage =
    "usage: ahs-run <project.ahs.json> --time <duration> [options]\n"
    "  --time <duration>   simulated time, e.g. 500ns or 1ms\n"
    "  --vcd <file>        record signals to a VCD file\n"
    "  --trace <pattern>   signal to record, may be repeated; '*' and '?' are wildcards\n"
    "                      (default: the project's \"trace\" list, else the top ports)\n"
    "  --design <file>     design manifest (default: .cache/design.json next to the project)\n"
    "  --list-signals      print the signals of the design and exit\n";

struct Options {
  std::string project;
  std::optional<ahs::Time> time;
  std::string vcd;
  std::string design;
  std::vector<std::string> trace;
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
  if (!options.time && !options.list_signals) throw ahs::Error("--time is required");
  if (!options.trace.empty() && options.vcd.empty()) throw ahs::Error("--trace needs --vcd");
  return options;
}

int run(const Options& options) {
  const std::filesystem::path project_path = options.project;
  const ahs::Project project = ahs::load_project(project_path);
  const std::filesystem::path manifest =
      options.design.empty() ? project_path.parent_path() / ".cache" / "design.json"
                             : std::filesystem::path(options.design);
  const ahs::Design design = ahs::load_design(manifest);
  if (design.top != project.top)
    throw ahs::Error("the project's top module is " + project.top + " but the design was built for " +
                     design.top);

  ahs::LibraryCache libraries;
  ahs::Simulator simulator;
  const ahs::InstanceId root = ahs::elaborate(simulator, design, libraries);
  for (const std::string& port : ahs::build_board(simulator, project, root))
    std::fprintf(stderr, "ahs-run: warning: input %s is not connected and stays 0\n",
                 port.c_str());

  if (options.list_signals) {
    for (const ahs::Signal& s : simulator.signals())
      std::printf("%s [%u]\n", s.path.c_str(), s.width);
    return 0;
  }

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
