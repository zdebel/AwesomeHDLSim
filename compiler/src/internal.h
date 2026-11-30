// Pieces of the compiler that are tested on their own.
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "awesomehdlsim/compiler.h"

namespace ahs::detail {

// --- Files and hashing -------------------------------------------------------

std::string read_file(const std::filesystem::path& path);
// Leaves the file and its time stamp alone if it already has this content.
void write_if_changed(const std::filesystem::path& path, const std::string& content);

// 128-bit FNV-1a style hash: not cryptographic, only a cache key.
class Hash {
 public:
  // Each piece is delimited, so ("ab", "c") and ("a", "bc") differ.
  Hash& add(std::string_view piece);
  std::string hex() const;

 private:
  std::uint64_t a_ = 0xcbf29ce484222325ULL;
  std::uint64_t b_ = 0x84222325cbf29ce4ULL;
};

// --- Sources -----------------------------------------------------------------

// Existing files named by string literals in the sources (`include, $readmemh,
// VHDL file names ...), followed through HDL files. Over-approximates.
std::set<std::filesystem::path> find_dependencies(const BuildSettings& settings);

// Names of the entities declared in VHDL text, as written.
std::vector<std::string> declared_entities(const std::string& vhdl);
// Whether the identifier occurs in Verilog text outside comments and strings,
// ignoring case (VHDL names are case insensitive).
bool verilog_mentions(const std::string& verilog, const std::string& identifier);

// Rewrites "posedge x or negedge x" in sensitivity lists to "edge x", which the
// frontend understands, keeping every line and column in place. Empty if there is
// nothing to rewrite.
std::optional<std::string> join_both_edges(const std::string& verilog);

// Whether the position (1-based) lies in an always block sensitive to both edges
// of a signal, written "@(edge clk)".
bool in_dual_edge_process(const std::string& verilog, int line, int column);

// --- Processes ---------------------------------------------------------------

struct ProcessResult {
  int exit_code = -1;  // 128 + signal number if killed
  bool cancelled = false;
};

// Runs a program in `directory`, passing its combined stdout and stderr to
// `on_line`. Throws Error if it cannot be started.
ProcessResult run_process(const std::vector<std::string>& command,
                          const std::filesystem::path& directory,
                          const std::function<void(const std::string&)>& on_line,
                          std::stop_token stop = {});

// Exclusive advisory lock on a file, held while the object lives.
class FileLock {
 public:
  explicit FileLock(const std::filesystem::path& path);  // throws Error if taken
  ~FileLock();
  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;

 private:
  int fd_ = -1;
};

// --- Diagnostics -------------------------------------------------------------

// Relative file names are resolved against `base`.
std::vector<Diagnostic> parse_slang_json(const std::string& json,
                                         const std::filesystem::path& base);
// A line of GHDL, C++ compiler or Yosys output. Returns false if it is none.
bool parse_diagnostic_line(const std::string& line, const std::filesystem::path& base,
                           Diagnostic& result);

// --- Yosys -------------------------------------------------------------------

// Turns absolute paths into words a Yosys script can carry: Yosys splits script
// lines at spaces and does not remove quotes. Scripts run in the project
// directory; directories with unsuitable names get a link in the cache.
class ScriptPaths {
 public:
  ScriptPaths(std::filesystem::path project_dir, std::filesystem::path link_dir);
  std::string file(const std::filesystem::path& path);
  std::string directory(const std::filesystem::path& path);
  // Makes real() map paths below `stand_in` to the same place below `original`.
  void alias(const std::filesystem::path& stand_in, const std::filesystem::path& original) {
    links_.emplace(stand_in, original);
  }
  // Replaces a path through a link by the real one.
  std::filesystem::path real(const std::filesystem::path& path) const;

 private:
  bool plain(const std::filesystem::path& path, std::string& word) const;
  std::filesystem::path project_dir_, link_dir_;
  std::map<std::filesystem::path, std::filesystem::path> links_;  // link -> target
};

std::string elaboration_script(const BuildSettings& settings, ScriptPaths& paths,
                               const std::filesystem::path& out_dir);

// --- Netlist -----------------------------------------------------------------

struct NetlistModule {
  struct Cell {
    std::string instance;
    std::string module;
  };
  std::vector<Cell> children;
  bool blackbox = false;
  std::string unsupported;  // why this module cannot be simulated, if it cannot
};

struct Netlist {
  std::string top;
  std::map<std::string, NetlistModule> modules;
};

// Reads `write_json` output. Throws Error.
Netlist parse_netlist(const std::string& json);

// The modules at the given instance paths ("top.cpu.alu"). Throws Error for a
// path that does not exist.
std::set<std::string> fused_modules(const Netlist& netlist,
                                    const std::vector<std::string>& paths);

// Modules that need a library: reachable from the top without entering a fused
// module. Throws Error for a black box or a name a script cannot carry.
std::vector<std::string> modules_to_build(const Netlist& netlist,
                                          const std::set<std::string>& fused);

struct ModuleJob {
  std::string module;
  std::vector<std::string> child_modules;  // distinct, sorted
  bool fused = false;
  std::string directory;  // relative to the project directory
};

std::string module_script(const std::string& elaborated, const std::vector<ModuleJob>& jobs);

// --- Logic on both clock edges (see dual_edge.cpp) ---------------------------

// Clocked operations that are not registers: memory writes, $display and
// assertions. In a process on both edges the frontend performs them on one edge
// only, without saying so.
struct ClockedEffect {
  std::string module;
  std::string cell;
  std::string file;  // as the tool saw it
  int line = 0;
  int column = 0;
};
std::vector<ClockedEffect> clocked_effects(const std::string& netlist_json);

struct DualEdgeResult {
  std::size_t registers = 0;
  std::size_t effects = 0;
  std::string netlist;  // rewritten `write_json` output, empty if nothing changed
};

// Rewrites the registers read_slang builds for processes on both edges, and adds
// the other edge to the `effects` that sit in such processes. Throws Error for a
// form it does not recognise.
DualEdgeResult lower_dual_edge(const std::string& netlist_json,
                               const std::vector<ClockedEffect>& effects = {});

// --- Code generation ---------------------------------------------------------

struct PortInfo {
  std::string name;
  std::uint32_t width = 0;
  bool output = false;
};

// Ports of module `name` in `write_json` output. Throws Error on inout ports.
std::vector<PortInfo> parse_ports(const std::string& json, const std::string& name);

// The C++ identifier CXXRTL gives a public HDL name.
std::string cxxrtl_name(const std::string& hdl_name);

std::string wrapper_source(const std::string& module_name, const std::vector<PortInfo>& ports);

// "counter$top.u_a" -> "counter"
std::string base_name(const std::string& module);

}  // namespace ahs::detail
