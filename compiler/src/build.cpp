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
constexpr const char* kFormat = "ahs-cache-3";

// CXXRTL_ASSERT: an address outside a memory aborts the process by default. As in
// Verilog, such a read gives a fixed value (0 here) and such a write does nothing.
const std::vector<std::string> kCompileFlags = {
    "-std=c++20",          "-O2",
    "-fPIC",               "-shared",
    "-fvisibility=hidden", "-fvisibility-inlines-hidden",
    "-DCXXRTL_ASSERT(x)="};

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
  list("ghdl_flags", s.ghdl_flags.size());
  for (const std::string& f : s.ghdl_flags) hash.add(f);
  list("slang_flags", s.slang_flags.size());
  for (const std::string& f : s.slang_flags) hash.add(f);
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
      if (d.message.find("$midff") != std::string::npos)
        d.message =
            "a VHDL process using both clock edges cannot be synthesized by GHDL; use one "
            "process for rising_edge and another for falling_edge";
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

  // The sources that the frontend rejects but other tools accept, as they are changed to: see
  // fix_sources_from(). Keyed by the original file.
  std::map<fs::path, std::string> promoted_;

  // Corrects the sources where the frontend refuses what other tools accept: see
  // source_fixes.cpp. Takes one kind of correction at a time, since each moves the positions
  // of the next. Returns false if there is nothing to do.
  bool fix_sources_from(const std::vector<Diagnostic>& found) {
    using Positions = std::map<fs::path, std::vector<std::pair<int, int>>>;
    Positions nets, mixed, ramstyle, pulled;
    for (const Diagnostic& d : found) {
      if (d.severity != Diagnostic::Severity::Error || d.file.empty() || d.line <= 0) continue;
      const auto has = [&](const char* text) { return d.message.find(text) != std::string::npos; };
      if (has("cannot assign to a net within a procedural context"))
        nets[d.file].emplace_back(d.line, d.column);
      else if (has("is not supported after previous"))
        mixed[d.file].emplace_back(d.line, d.column);
      else if (has("cannot infer memory from a variable despite 'ramstyle'"))
        ramstyle[d.file].emplace_back(d.line, d.column);
      else if (has("net type 'tri0' unsupported") || has("net type 'tri1' unsupported"))
        pulled[d.file].emplace_back(d.line, d.column);
    }
    using Fix = std::optional<std::string> (*)(const std::string&,
                                               const std::vector<std::pair<int, int>>&);
    for (const auto& [positions, fix] :
         {std::pair<const Positions*, Fix>{&nets, detail::promote_nets},
          {&mixed, detail::unify_assignments},
          {&ramstyle, detail::drop_ramstyle},
          {&pulled, detail::lower_pulled_nets}}) {
      bool changed = false;
      for (const auto& [file, at] : *positions) {
        if (!fs::is_regular_file(file)) continue;
        // The positions refer to what the frontend read.
        std::string text = promoted_.count(file) ? promoted_[file] : read_file(file);
        if (auto joined = detail::join_both_edges(text)) text = std::move(*joined);
        if (auto fixed = fix(text, at)) {
          promoted_[file] = std::move(*fixed);
          changed = true;
        }
      }
      if (changed) return true;
    }
    return false;
  }

  detail::Netlist elaborate() {
    // Elaborating again with promoted nets is quick, and the first attempt shows them all.
    for (int attempt = 0;; ++attempt) {
      const std::size_t before = result_.diagnostics.size();
      try {
        return elaborate_once();
      } catch (const Failed&) {
        const std::vector<Diagnostic> found(result_.diagnostics.begin() + before,
                                            result_.diagnostics.end());
        if (attempt >= 6 || !fix_sources_from(found)) throw;
        result_.diagnostics.resize(before);
      }
    }
  }

  detail::Netlist elaborate_once() {
    check_cancelled();
    progress("elaborate", 0, 0, settings_.top);
    const fs::path work = cache_ / "work";
    fs::remove_all(work);
    fs::create_directories(work);
    detail::ScriptPaths paths(settings_.project_dir, work / "links");
    const BuildSettings staged = stage_sources(paths);
    const std::vector<detail::VhdlEntity> parametric = detail::parametric_vhdl_entities(staged);
    if (parametric.empty()) {
      yosys("elaborate", detail::elaboration_script(staged, paths, work), paths, "elaborate", 0);
    } else {
      // VHDL entities that Verilog gives parameters to: see internal.h.
      detail::ElaborationStubs stubs;
      stubs.file = work / "vhdl_stubs.sv";
      std::string text;
      for (const detail::VhdlEntity& e : parametric) {
        stubs.entities.push_back(e.name);
        text += detail::verilog_stub(e);
      }
      write_if_changed(stubs.file, text);
      yosys("elaborate", detail::elaboration_script(staged, paths, work, &stubs), paths,
            "elaborate", 0);
      check_cancelled();
      progress("elaborate", 0, 0, "generics of VHDL entities");
      const std::vector<detail::VhdlSpecialization> specializations =
          detail::collect_specializations(read_file(work / "netlist_stub.json"), parametric);
      // One process per entity: see specialization_units_script().
      std::vector<std::vector<detail::VhdlSpecialization>> groups;
      for (const detail::VhdlSpecialization& spec : specializations) {
        auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& g) {
          return g.front().entity == spec.entity;
        });
        if (group == groups.end())
          groups.push_back({spec});
        else
          group->push_back(spec);
      }
      for (std::size_t i = 0; i < groups.size(); ++i) {
        check_cancelled();
        progress("elaborate", i, groups.size(), groups[i].front().entity);
        yosys("specialize" + std::to_string(i),
              detail::specialization_units_script(staged, paths, work, groups[i], parametric, i),
              paths, "elaborate", 0);
      }
      yosys("specialize",
            detail::specialization_script(staged, paths, work, specializations, groups.size()),
            paths, "elaborate", 0);
    }
    netlist_full_ = read_file(work / "netlist_full.json");
    rewrite_netlist(paths);
    return detail::parse_netlist(netlist_full_);
  }

  // Rewrites logic on both clock edges, which the frontend alone gets wrong, and tri-state
  // logic, which the simulation has no states for.
  void rewrite_netlist(detail::ScriptPaths& paths) {
    std::string json = netlist_full_;
    bool changed = false;
    const std::string dual = lower_dual_edges(paths);
    if (!dual.empty()) {
      json = dual;
      changed = true;
    }
    const detail::TriStateResult tri = detail::lower_tristate(json, settings_.top);
    if (!tri.netlist.empty()) {
      json = tri.netlist;
      changed = true;
    }
    if (!changed) return;
    const fs::path work = cache_ / "work";
    write_if_changed(work / "lowered.json", json);
    yosys("lower",
          "read_json " + paths.file(work / "lowered.json") + "\nwrite_rtlil " +
              paths.file(work / "elab.il") + "\n",
          paths, "elaborate", 0);
    netlist_full_ = json;
  }

  // The netlist with the registers and effects on both clock edges rewritten, empty if there
  // are none.
  std::string lower_dual_edges(detail::ScriptPaths& paths) {
    std::map<fs::path, std::string> texts;
    std::vector<detail::ClockedEffect> both;
    for (const detail::ClockedEffect& effect : detail::clocked_effects(netlist_full_)) {
      const fs::path file =
          paths.real((settings_.project_dir / effect.file).lexically_normal());
      if (!texts.count(file)) {
        std::string text = fs::is_regular_file(file) ? read_file(file) : std::string();
        // Positions refer to what the frontend read.
        if (auto joined = detail::join_both_edges(text)) text = std::move(*joined);
        texts[file] = std::move(text);
      }
      if (detail::in_dual_edge_process(texts[file], effect.line, effect.column))
        both.push_back(effect);
    }

    return detail::lower_dual_edge(netlist_full_, both).netlist;
  }

  // The settings to elaborate with. Verilog files that name both edges separately
  // are replaced by rewritten copies, inside a mirror of their directory so that
  // the files they refer to are still found next to them.
  BuildSettings stage_sources(detail::ScriptPaths& paths) {
    auto is_verilog = [](const fs::path& p) {
      const std::string e = p.extension().string();
      return e == ".v" || e == ".sv" || e == ".vh" || e == ".svh" || e == ".inc";
    };
    std::set<fs::path> candidates = detail::find_dependencies(settings_);
    for (const SourceFile& f : settings_.sources)
      if (f.language != Language::Vhdl) candidates.insert(f.path);
    std::map<fs::path, std::string> rewritten;
    for (const fs::path& file : candidates) {
      const bool source = std::any_of(
          settings_.sources.begin(), settings_.sources.end(),
          [&](const SourceFile& f) { return f.path == file && f.language != Language::Vhdl; });
      if ((!source && !is_verilog(file)) || !fs::is_regular_file(file)) continue;
      const std::string original = read_file(file);
      std::string text = promoted_.count(file) ? promoted_[file] : original;
      if (auto joined = detail::join_both_edges(text)) text = std::move(*joined);
      if (text != original) rewritten.emplace(file, std::move(text));
    }
    BuildSettings staged = settings_;
    if (rewritten.empty()) return staged;

    auto below = [](const fs::path& path, const fs::path& directory) {
      const fs::path relative = path.lexically_relative(directory);
      return !relative.empty() && *relative.begin() != "..";
    };
    std::vector<fs::path> roots;
    for (const auto& entry : rewritten) roots.push_back(entry.first.parent_path());
    std::sort(roots.begin(), roots.end());
    std::vector<std::pair<fs::path, fs::path>> mirrors;  // original, stand-in
    for (const fs::path& directory : roots) {
      if (std::any_of(mirrors.begin(), mirrors.end(), [&](const auto& m) {
            return directory == m.first || below(directory, m.first);
          }))
        continue;
      const fs::path stand_in =
          cache_ / "work" / ("staged" + std::to_string(mirrors.size()));
      mirror(directory, stand_in, rewritten);
      paths.alias(stand_in, directory);
      mirrors.emplace_back(directory, stand_in);
    }
    auto moved = [&](const fs::path& path) {
      for (const auto& [original, stand_in] : mirrors) {
        if (path == original) return stand_in;
        if (below(path, original)) return stand_in / path.lexically_relative(original);
      }
      return path;
    };
    for (SourceFile& f : staged.sources)
      if (f.language != Language::Vhdl) f.path = moved(f.path);
    for (fs::path& d : staged.include_dirs) d = moved(d);
    return staged;
  }

  // Links to everything in `from`, except that rewritten files (and directories
  // containing them) are real.
  static void mirror(const fs::path& from, const fs::path& to,
                     const std::map<fs::path, std::string>& rewritten) {
    fs::create_directories(to);
    for (const fs::directory_entry& entry : fs::directory_iterator(from)) {
      const fs::path& path = entry.path();
      const fs::path target = to / path.filename();
      if (const auto it = rewritten.find(path); it != rewritten.end()) {
        write_if_changed(target, it->second);
        continue;
      }
      const bool holds = entry.is_directory() &&
                         std::any_of(rewritten.begin(), rewritten.end(), [&](const auto& r) {
                           const fs::path relative = r.first.lexically_relative(path);
                           return !relative.empty() && *relative.begin() != "..";
                         });
      if (holds)
        mirror(path, target, rewritten);
      else if (entry.is_directory())
        fs::create_directory_symlink(path, target);
      else
        fs::create_symlink(path, target);
    }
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
    for (const std::string& f : kCompileFlags) flags += shell_quote(f) + " ";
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
