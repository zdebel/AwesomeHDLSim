// Build pipeline: project file -> Yosys -> CXXRTL -> one library per module
// specialization, plus the netlist and manifest the engine loads.
#pragma once
#include <cstddef>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ahs {

enum class Language { Verilog, SystemVerilog, Vhdl };

struct SourceFile {
  std::filesystem::path path;
  Language language = Language::SystemVerilog;
  std::string library = "work";  // VHDL only
};

// A VHDL entity that Verilog code instantiates. Verilog cannot pass VHDL
// generics, so every set of generics needs its own name.
struct VhdlUnit {
  std::string entity;
  std::string name;  // module name seen by Verilog
  std::vector<std::pair<std::string, std::string>> generics;
};

// The build related part of a project file. All paths are absolute.
struct BuildSettings {
  std::filesystem::path project_dir;
  std::string top;
  std::vector<SourceFile> sources;  // VHDL files in analysis order
  std::vector<std::filesystem::path> include_dirs;
  std::vector<std::pair<std::string, std::string>> defines;
  std::vector<std::pair<std::string, std::string>> parameters;  // of the top module
  std::vector<std::string> fused;  // instance paths whose subtrees are flattened
  // Empty: entities named in Verilog code are made visible under their own name.
  std::vector<VhdlUnit> vhdl_units;
  std::string vhdl_standard = "08";
  // Further options of GHDL, e.g. -fsynopsys.
  std::vector<std::string> ghdl_flags;
  // Further options of read_slang, e.g. --single-unit.
  std::vector<std::string> slang_flags;
  // Files the build reads that the dependency scan cannot find.
  std::vector<std::filesystem::path> dependencies;
};

// Throws Error.
BuildSettings load_build_settings(const std::filesystem::path& project_file);

struct Toolchain {
  std::filesystem::path oss_cad_root;
  std::filesystem::path cxx;
  std::filesystem::path ninja;
  std::filesystem::path sdk_include;
  std::filesystem::path runtime_include;

  // Fills the fields that are empty from the environment (AHS_OSS_CAD_ROOT, CXX,
  // AHS_NINJA, AHS_SDK_INCLUDE, AHS_RUNTIME_INCLUDE), the PATH and the defaults.
  // Throws Error naming whatever cannot be found.
  static Toolchain detect(Toolchain preset = {});

  std::filesystem::path yosys() const;
  std::filesystem::path cxxrtl_include() const;
};

struct Diagnostic {
  enum class Severity { Warning, Error };
  Severity severity = Severity::Error;
  std::filesystem::path file;  // empty if the message has no location
  int line = 0;                // 1-based, 0 if unknown
  int column = 0;
  std::string message;

  // "file:line:column: error: message"
  std::string to_string() const;
};

struct Progress {
  std::string stage;  // "elaborate", "generate" or "compile"
  std::size_t done = 0;
  std::size_t total = 0;  // 0 if not countable
  std::string text;
};

struct BuildOptions {
  std::filesystem::path cache_dir;  // default: <project dir>/.cache
  unsigned jobs = 0;                // parallel compilations, 0: let Ninja decide
  std::function<void(const Progress&)> progress;
  std::stop_token stop;  // cancels the build, killing running tools
};

struct BuildResult {
  bool success = false;
  bool up_to_date = false;  // nothing had changed, no tool was run
  bool cancelled = false;
  std::vector<Diagnostic> diagnostics;
  std::filesystem::path manifest;     // set on success
  std::vector<std::string> compiled;  // libraries compiled by this build
  std::size_t reused = 0;             // libraries taken from the cache
};

// Runs synchronously; call it from a worker thread to build in the background.
// Problems in the design are reported in the result, problems with the setup
// (toolchain, file system) throw Error. A failed build leaves the previous
// successful one in the cache untouched.
BuildResult build(const BuildSettings& settings, const Toolchain& toolchain,
                  const BuildOptions& options);

// File extension of a loadable module library on this platform.
std::string_view module_library_extension();

}  // namespace ahs
