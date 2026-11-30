// The build pipeline and its cache.
//
// Layout of the cache directory:
//   design.json, netlist.json   what the engine loads
//   netlist_full.json           the unflattened hierarchy (for the schematic)
//   lib/<module>_<hash>.so      module libraries, never overwritten
//   gen/<hash>/                 their C++ sources
//   work/                       scripts and intermediate files of the last build
//   state.json                  key of the last successful build
//
// A build whose inputs are unchanged runs no tool. Otherwise the whole design is
// elaborated and generated again, which is quick; compilation, the slow part, is
// skipped for every module whose generated code is already in the cache.
#include <algorithm>
#include <nlohmann/json.hpp>
#include <regex>

#include "awesomehdlsim/compiler.h"
#include "awesomehdlsim/error.h"
#include "internal.h"

namespace ahs {

namespace {

namespace fs = std::filesystem;
using detail::Hash;
using detail::read_file;
using detail::write_if_changed;

// Change when the generated code or the cache layout changes.
constexpr const char* kFormat = "ahs-cache-1";

const std::vector<std::string> kCompileFlags = {
    "-std=c++20", "-O2", "-fPIC", "-shared", "-fvisibility=hidden", "-fvisibility-inlines-hidden"};

struct Cancelled {};

// Identifies a tool without running it.
void add_file_identity(Hash& hash, const fs::path& path) {
  std::error_code ec;
  const fs::path real = fs::canonical(path, ec);
  hash.add(ec ? path.string() : real.string());
  if (ec) return;
  hash.add(std::to_string(fs::file_size(real, ec)));
  hash.add(std::to_string(fs::last_write_time(real, ec).time_since_epoch().count()));
}

// Everything besides the generated code that influences a compiled library.
std::string toolchain_key(const Toolchain& t) {
  Hash hash;
  hash.add(kFormat);
  add_file_identity(hash, t.yosys());
  add_file_identity(hash, t.oss_cad_root / "libexec/yosys");
  add_file_identity(hash, t.oss_cad_root / "VERSION");
  add_file_identity(hash, t.cxxrtl_include() / "cxxrtl/cxxrtl.h");
  add_file_identity(hash, t.cxx);
  for (const std::string& flag : kCompileFlags) hash.add(flag);
  hash.add(read_file(t.sdk_include / "awesomehdlsim/ahs_module.h"));
  hash.add(read_file(t.runtime_include / "awesomehdlsim/cxxrtl_wrapper.h"));
  return hash.hex();
}

std::string input_key(const BuildSettings& s, const std::string& tools) {
  Hash hash;
  hash.add(tools).add(s.project_dir.string()).add(s.top).add(s.vhdl_standard);
  auto list = [&](const char* name, std::size_t size) {
    hash.add(name).add(std::to_string(size));
  };
  list("sources", s.sources.size());
  for (const SourceFile& f : s.sources) {
    hash.add(f.path.string()).add(std::to_string(static_cast<int>(f.language))).add(f.library);
    hash.add(fs::is_regular_file(f.path) ? read_file(f.path) : "");
  }
  list("include", s.include_dirs.size());
  for (const fs::path& d : s.include_dirs) hash.add(d.string());
  for (const auto* pairs : {&s.defines, &s.parameters}) {
    list("pairs", pairs->size());
    for (const auto& [name, value] : *pairs) hash.add(name).add(value);
  }
  list("fused", s.fused.size());
  for (const std::string& f : s.fused) hash.add(f);
  list("units", s.vhdl_units.size());
  for (const VhdlUnit& u : s.vhdl_units) {
    hash.add(u.entity).add(u.name);
    list("generics", u.generics.size());
    for (const auto& [name, value] : u.generics) hash.add(name).add(value);
  }
  std::set<fs::path> dependencies = detail::find_dependencies(s);
  dependencies.insert(s.dependencies.begin(), s.dependencies.end());
  list("dependencies", dependencies.size());
  for (const fs::path& d : dependencies)
    hash.add(d.string()).add(fs::is_regular_file(d) ? read_file(d) : "");
  return hash.hex();
}

// Quoting for the shell Ninja runs commands with.
std::string shell_quote(const std::string& s) {
  std::string out = "'";
  for (char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
  return out + "'";
}

std::string ninja_escape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '$' || c == ' ' || c == ':') out += '$';
    out += c;
  }
  return out;
}

class Builder {
 public:
  Builder(const BuildSettings& settings, const Toolchain& tools, const BuildOptions& options)
      : settings_(settings),
        tools_(tools),
        options_(options),
        cache_(fs::absolute(options.cache_dir.empty() ? settings.project_dir / ".cache"
                                                      : options.cache_dir)
                   .lexically_normal()) {}

  BuildResult run() {
    fs::create_directories(cache_);
    const detail::FileLock lock(cache_ / "lock");
    const std::string tools = toolchain_key(tools_);
    const std::string key = input_key(settings_, tools);
    if (is_up_to_date(key)) {
      result_.success = result_.up_to_date = true;
      result_.manifest = cache_ / "design.json";
      return std::move(result_);
    }
    try {
      const detail::Netlist netlist = elaborate();
      const std::set<std::string> fused = detail::fused_modules(netlist, settings_.fused);
      const std::vector<std::string> modules = detail::modules_to_build(netlist, fused);
      const std::map<std::string, std::string> libraries =
          generate(netlist, modules, fused, tools);
      compile(libraries);
      publish(netlist, fused, libraries, key);
      result_.success = true;
      result_.manifest = cache_ / "design.json";
    } catch (const Cancelled&) {
      result_.cancelled = true;
    } catch (const Failed&) {
      // The diagnostics are already in the result.
    } catch (const Error& e) {
      // A problem found in the design, such as a bad "fused" path.
      error(e.what());
    }
    return std::move(result_);
  }

 private:
  struct Failed {};

  void error(const std::string& message) {
    Diagnostic d;
    d.message = message;
    result_.diagnostics.push_back(std::move(d));
  }

  void progress(const std::string& stage, std::size_t done, std::size_t total,
                const std::string& text) {
    if (options_.progress) options_.progress({stage, done, total, text});
  }

  void check_cancelled() const {
    if (options_.stop.stop_requested()) throw Cancelled();
  }

  bool is_up_to_date(const std::string& key) {
    try {
      const auto state = nlohmann::json::parse(read_file(cache_ / "state.json"));
      if (state.at("key").get<std::string>() != key) return false;
      for (const auto& library : state.at("libraries"))
        if (!fs::is_regular_file(cache_ / library.get<std::string>())) return false;
      result_.reused = state.at("libraries").size();
      return fs::is_regular_file(cache_ / "design.json") &&
             fs::is_regular_file(cache_ / "netlist.json");
    } catch (const std::exception&) {
      return false;  // no or damaged state: build
    }
  }

  // Runs Yosys on a script in the project directory.
  void yosys(const std::string& name, const std::string& script,
             const detail::ScriptPaths& paths, const std::string& stage, std::size_t total) {
    const fs::path file = cache_ / "work" / (name + ".ys");
    write_if_changed(file, script);
    std::vector<std::string> output;
    std::size_t done = 0;
    const detail::ProcessResult r = detail::run_process(
        {tools_.yosys().string(), "-Q", "-T", "-l", (cache_ / "work" / (name + ".log")).string(),
         "-s", file.string()},
        settings_.project_dir,
        [&](const std::string& line) {
          if (line.starts_with("AHS module "))
            progress(stage, ++done, total, line.substr(11));
          else
            output.push_back(line);
        },
        options_.stop);
    if (r.cancelled) throw Cancelled();

    // read_slang reports locations with columns in its JSON file; its text
    // messages repeat them.
    std::vector<Diagnostic> found;
    const fs::path slang = cache_ / "work" / "slang.json";
    const bool has_slang = name == "elaborate" && fs::is_regular_file(slang);
    if (has_slang) found = detail::parse_slang_json(read_file(slang), settings_.project_dir);
    const bool slang_failed = std::any_of(found.begin(), found.end(), [](const Diagnostic& d) {
      return d.severity == Diagnostic::Severity::Error;
    });
    for (const std::string& line : output) {
      Diagnostic d;
      if (!detail::parse_diagnostic_line(line, settings_.project_dir, d)) continue;
      // Analysing the same files for several VHDL units warns about each one.
      if (d.message.find("[-Wlibrary]") != std::string::npos) continue;
      if (slang_failed && d.message.find("elaboration failed") != std::string::npos) continue;
      if (has_slang && !d.file.empty() &&
          std::any_of(found.begin(), found.end(), [&](const Diagnostic& s) {
            return s.file == d.file && s.line == d.line;
          }))
        continue;
      found.push_back(std::move(d));
    }
    // "vhdl import failed" adds nothing to a located message.
    const bool located_error = std::any_of(found.begin(), found.end(), [](const Diagnostic& d) {
      return d.severity == Diagnostic::Severity::Error && !d.file.empty();
    });
    for (Diagnostic& d : found) {
      if (located_error && d.file.empty() && d.message.find("import failed") != std::string::npos)
        continue;
      d.file = paths.real(d.file);
      result_.diagnostics.push_back(std::move(d));
    }
    if (r.exit_code != 0) {
      const bool explained = std::any_of(
          result_.diagnostics.begin(), result_.diagnostics.end(),
          [](const Diagnostic& d) { return d.severity == Diagnostic::Severity::Error; });
      if (!explained)
        error("Yosys failed with exit code " + std::to_string(r.exit_code) + ", see " +
              (cache_ / "work" / (name + ".log")).string());
      throw Failed();
    }
  }

  detail::Netlist elaborate() {
    check_cancelled();
    progress("elaborate", 0, 0, settings_.top);
    const fs::path work = cache_ / "work";
    fs::remove_all(work);
    fs::create_directories(work);
    detail::ScriptPaths paths(settings_.project_dir, work / "links");
    yosys("elaborate", detail::elaboration_script(settings_, paths, work), paths, "elaborate", 0);
    netlist_full_ = read_file(work / "netlist_full.json");
    return detail::parse_netlist(netlist_full_);
  }

  // Generates the C++ of every module. Returns module name -> library path
  // relative to the cache.
  std::map<std::string, std::string> generate(const detail::Netlist& netlist,
                                              const std::vector<std::string>& modules,
                                              const std::set<std::string>& fused,
                                              const std::string& tools) {
    check_cancelled();
    const fs::path work = cache_ / "work";
    detail::ScriptPaths paths(settings_.project_dir, work / "links");
    std::vector<detail::ModuleJob> jobs;
    for (std::size_t i = 0; i < modules.size(); ++i) {
      detail::ModuleJob job;
      job.module = modules[i];
      job.fused = fused.count(modules[i]) > 0;
      if (!job.fused) {
        std::set<std::string> children;
        for (const auto& cell : netlist.modules.at(modules[i]).children)
          children.insert(cell.module);
        job.child_modules.assign(children.begin(), children.end());
      }
      const fs::path dir = work / ("m" + std::to_string(i));
      fs::create_directories(dir);
      job.directory = paths.directory(dir);
      jobs.push_back(std::move(job));
    }
    progress("generate", 0, jobs.size(), "");
    yosys("generate", detail::module_script(paths.file(work / "elab.il"), jobs), paths,
          "generate", jobs.size());

    std::map<std::string, std::string> libraries;
    for (std::size_t i = 0; i < jobs.size(); ++i) {
      const fs::path dir = work / ("m" + std::to_string(i));
      const std::string name = detail::base_name(jobs[i].module);
      const std::string header = read_file(dir / "module.h");
      const std::string code = read_file(dir / "module.cc");
      std::string wrapper;
      try {
        wrapper = detail::wrapper_source(
            name, detail::parse_ports(read_file(dir / "ports.json"), "ahs_top"));
      } catch (const Error& e) {
        throw Error("module " + name + ": " + e.what());
      }
      const std::string hash = Hash().add(tools).add(header).add(code).add(wrapper).hex();
      const fs::path gen = cache_ / "gen" / hash;
      fs::create_directories(gen);
      write_if_changed(gen / "module.h", header);
      write_if_changed(gen / "module.cc", code);
      write_if_changed(gen / "wrapper.cpp", wrapper);
      std::string file_name;
      for (char c : name)
        file_name += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
      libraries[jobs[i].module] =
          "lib/" + file_name + "_" + hash + std::string(module_library_extension());
    }
    return libraries;
  }

  void compile(const std::map<std::string, std::string>& libraries) {
    check_cancelled();
    // Equal modules share one library.
    std::map<std::string, std::string> targets;  // library -> module name
    for (const auto& [module, library] : libraries)
      targets.emplace(library, detail::base_name(module));

    std::string flags;
    for (const std::string& f : kCompileFlags) flags += f + " ";
    flags += "-I " + shell_quote(tools_.sdk_include.string()) + " -I " +
             shell_quote(tools_.runtime_include.string()) + " -isystem " +
             shell_quote(tools_.cxxrtl_include().string());
    std::string cxx = shell_quote(tools_.cxx.string());
    // "$" starts a variable in a Ninja file.
    auto literal = [](const std::string& s) {
      std::string out;
      for (char c : s) out += c == '$' ? std::string("$$") : std::string(1, c);
      return out;
    };
    std::string ninja =
        "# Generated by the AwesomeHDLSim compiler.\n"
        "ninja_required_version = 1.5\n"
        "cxx = " + literal(cxx) + "\n"
        "flags = " + literal(flags) + "\n"
        "rule library\n"
        // A library appears under its final name only when complete: a killed
        // linker must not leave something the cache would take for finished.
        "  command = $cxx $flags -o $out.tmp $in && mv $out.tmp $out\n"
        "  description = CXX $name\n";
    std::vector<std::string> missing;
    for (const auto& [library, module] : targets) {
      const std::string gen =
          "gen/" + library.substr(library.rfind('_') + 1,
                                  library.rfind('.') - library.rfind('_') - 1);
      ninja += "build " + ninja_escape(library) + ": library " + gen + "/module.cc " + gen +
               "/wrapper.cpp\n  name = " + literal(module) + "\n";
      if (fs::is_regular_file(cache_ / library))
        ++result_.reused;
      else
        missing.push_back(library);
    }
    write_if_changed(cache_ / "build.ninja", ninja);
    if (missing.empty()) return;

    fs::create_directories(cache_ / "lib");
    std::vector<std::string> command{tools_.ninja.string()};
    if (options_.jobs) command.push_back("-j" + std::to_string(options_.jobs));
    command.insert(command.end(), missing.begin(), missing.end());
    progress("compile", 0, missing.size(), "");
    static const std::regex status(R"(^\[(\d+)/(\d+)\] (.*)$)");
    std::size_t errors_before = result_.diagnostics.size();
    std::vector<std::string> output;
    const detail::ProcessResult r = detail::run_process(
        command, cache_,
        [&](const std::string& line) {
          std::smatch m;
          if (std::regex_match(line, m, status)) {
            progress("compile", std::stoul(m[1]), std::stoul(m[2]), m[3]);
            return;
          }
          output.push_back(line);
          Diagnostic d;
          if (detail::parse_diagnostic_line(line, cache_, d) && !d.file.empty())
            result_.diagnostics.push_back(std::move(d));
        },
        options_.stop);
    if (r.cancelled) throw Cancelled();
    if (r.exit_code != 0) {
      std::string log;
      for (const std::string& line : output) log += line + "\n";
      write_if_changed(cache_ / "work" / "compile.log", log);
      if (result_.diagnostics.size() == errors_before)
        error("compiling the modules failed, see " + (cache_ / "work/compile.log").string());
      throw Failed();
    }
    result_.compiled = missing;
  }

  void publish(const detail::Netlist& netlist, const std::set<std::string>& fused,
               const std::map<std::string, std::string>& libraries, const std::string& key) {
    nlohmann::json modules = nlohmann::json::object();
    nlohmann::json manifest_libraries = nlohmann::json::object();
    for (const auto& [name, library] : libraries) {
      nlohmann::json cells = nlohmann::json::object();
      if (!fused.count(name))
        for (const auto& cell : netlist.modules.at(name).children)
          cells[cell.instance] = {{"type", cell.module}};
      modules[name] = {{"cells", cells}, {"attributes", nlohmann::json::object()}};
      if (name == netlist.top) modules[name]["attributes"]["top"] = 1;
      manifest_libraries[name] = library;
    }
    // The old state must not vouch for a half replaced set of files.
    fs::remove(cache_ / "state.json");
    write_if_changed(cache_ / "netlist_full.json", netlist_full_);
    write_if_changed(cache_ / "netlist.json",
                     nlohmann::json{{"modules", modules}}.dump(2) + "\n");
    write_if_changed(
        cache_ / "design.json",
        nlohmann::json{{"netlist", "netlist.json"}, {"libraries", manifest_libraries}}.dump(2) +
            "\n");
    std::set<std::string> used;
    for (const auto& entry : libraries) used.insert(entry.second);
    write_if_changed(cache_ / "state.json",
                     nlohmann::json{{"key", key}, {"libraries", used}}.dump(2) + "\n");
  }

  const BuildSettings& settings_;
  const Toolchain& tools_;
  const BuildOptions& options_;
  const fs::path cache_;
  BuildResult result_;
  std::string netlist_full_;
};

}  // namespace

BuildResult build(const BuildSettings& settings, const Toolchain& toolchain,
                  const BuildOptions& options) {
  try {
    return Builder(settings, toolchain, options).run();
  } catch (const fs::filesystem_error& e) {
    throw Error(e.what());
  }
}

std::string_view module_library_extension() {
#if defined(_WIN32)
  return ".dll";
#else
  return ".so";
#endif
}

}  // namespace ahs
