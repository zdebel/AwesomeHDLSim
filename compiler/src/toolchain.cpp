#include <cstdlib>

#include "awesomehdlsim/compiler.h"
#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

namespace fs = std::filesystem;

std::string environment(const char* name) {
  const char* value = std::getenv(name);
  return value ? value : "";
}

#if defined(_WIN32)
constexpr char kPathSeparator = ';';
#else
constexpr char kPathSeparator = ':';
#endif

// A name without a directory is looked up in the PATH. Returns empty if absent.
fs::path find_program(const fs::path& program) {
  if (program.empty()) return {};
  if (program.has_parent_path())
    return fs::is_regular_file(program) ? fs::absolute(program) : fs::path();
  const std::string path = environment("PATH");
  for (std::size_t start = 0; start <= path.size();) {
    std::size_t end = path.find(kPathSeparator, start);
    if (end == std::string::npos) end = path.size();
    const fs::path candidate = fs::path(path.substr(start, end - start)) / program;
    if (end > start && fs::is_regular_file(candidate)) return fs::absolute(candidate);
    start = end + 1;
  }
  return {};
}

fs::path first_set(const fs::path& preset, const char* variable, const std::string& fallback) {
  if (!preset.empty()) return preset;
  const std::string value = environment(variable);
  return value.empty() ? fs::path(fallback) : fs::path(value);
}

}  // namespace

fs::path Toolchain::yosys() const { return oss_cad_root / "bin" / "yosys"; }

fs::path Toolchain::cxxrtl_include() const {
  return oss_cad_root / "share/yosys/include/backends/cxxrtl/runtime";
}

Toolchain Toolchain::detect(Toolchain t) {
  std::string fallback = environment("HOME") + "/tools/oss-cad-suite";
  if (!fs::exists(fallback)) {
    const fs::path yosys = find_program("yosys");
    if (!yosys.empty()) fallback = yosys.parent_path().parent_path().string();
  }
  t.oss_cad_root = fs::absolute(first_set(t.oss_cad_root, "AHS_OSS_CAD_ROOT", fallback));
  if (!fs::is_regular_file(t.yosys()) ||
      !fs::is_regular_file(t.cxxrtl_include() / "cxxrtl/cxxrtl.h"))
    throw Error("OSS CAD Suite not found in " + t.oss_cad_root.string() +
                " (set AHS_OSS_CAD_ROOT or use --toolchain)");

  auto program = [](const fs::path& wanted, const char* what, const char* variable) {
    const fs::path found = find_program(wanted);
    if (found.empty())
      throw Error(std::string(what) + " '" + wanted.string() + "' not found (set " + variable + ")");
    return found;
  };
  t.cxx = program(first_set(t.cxx, "CXX", "c++"), "C++ compiler", "CXX");
  t.ninja = program(first_set(t.ninja, "AHS_NINJA", "ninja"), "Ninja", "AHS_NINJA");

  t.sdk_include = fs::absolute(first_set(t.sdk_include, "AHS_SDK_INCLUDE", AHS_SDK_INCLUDE_DIR));
  t.runtime_include =
      fs::absolute(first_set(t.runtime_include, "AHS_RUNTIME_INCLUDE", AHS_RUNTIME_INCLUDE_DIR));
  for (const fs::path& header : {t.sdk_include / "awesomehdlsim/ahs_module.h",
                                 t.runtime_include / "awesomehdlsim/cxxrtl_wrapper.h"})
    if (!fs::is_regular_file(header)) throw Error("missing header " + header.string());
  return t;
}

}  // namespace ahs
