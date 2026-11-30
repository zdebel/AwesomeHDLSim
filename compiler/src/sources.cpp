// Looking into HDL text: dependencies and names, without parsing the languages.
#include <algorithm>
#include <cctype>
#include <regex>

#include "internal.h"

namespace ahs::detail {

namespace {

namespace fs = std::filesystem;

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return s;
}

bool is_hdl(const fs::path& p) {
  const std::string e = lower(p.extension().string());
  return e == ".v" || e == ".sv" || e == ".vh" || e == ".svh" || e == ".vhd" || e == ".vhdl" ||
         e == ".inc";
}

// The contents of every "..." on one line.
std::vector<std::string> string_literals(const std::string& text) {
  std::vector<std::string> result;
  for (std::size_t open = text.find('"'); open != std::string::npos;) {
    const std::size_t close = text.find_first_of("\"\n", open + 1);
    if (close == std::string::npos) break;
    if (text[close] == '"') {
      if (close > open + 1 && close - open < 1024)
        result.push_back(text.substr(open + 1, close - open - 1));
      open = text.find('"', close + 1);
    } else {
      open = text.find('"', close + 1);
    }
  }
  return result;
}

}  // namespace

std::set<fs::path> find_dependencies(const BuildSettings& settings) {
  std::set<fs::path> found;
  std::set<fs::path> sources;
  std::vector<std::pair<fs::path, bool>> pending;  // file, whether to scan it
  for (const SourceFile& s : settings.sources) {
    sources.insert(s.path);
    pending.push_back({s.path, true});
  }
  std::set<fs::path> scanned;
  while (!pending.empty()) {
    const auto [file, scan] = pending.back();
    pending.pop_back();
    if (!scan || !scanned.insert(file).second || !fs::is_regular_file(file)) continue;
    for (const std::string& name : string_literals(read_file(file))) {
      std::vector<fs::path> bases{file.parent_path(), settings.project_dir};
      bases.insert(bases.end(), settings.include_dirs.begin(), settings.include_dirs.end());
      // Every candidate counts: which one a tool picks is its business.
      for (const fs::path& base : bases) {
        const fs::path candidate = (base / name).lexically_normal();
        std::error_code ec;
        if (!fs::is_regular_file(candidate, ec)) continue;
        if (!sources.count(candidate)) found.insert(candidate);
        pending.push_back({candidate, is_hdl(candidate)});
      }
    }
  }
  return found;
}

std::vector<std::string> declared_entities(const std::string& vhdl) {
  // Comments would otherwise contribute names. (Not done with std::regex, which
  // recurses per character in libstdc++ and overflows on long comments.)
  std::string text;
  for (std::size_t i = 0; i < vhdl.size();) {
    if (vhdl.compare(i, 2, "--") == 0) {
      i = std::min(vhdl.find('\n', i), vhdl.size());
    } else if (vhdl.compare(i, 2, "/*") == 0) {
      const std::size_t end = vhdl.find("*/", i + 2);
      i = end == std::string::npos ? vhdl.size() : end + 2;
      text += ' ';
    } else {
      text += vhdl[i++];
    }
  }
  static const std::regex declaration(R"(\bentity\s+([A-Za-z]\w*)\s+is\b)",
                                      std::regex::icase);
  std::vector<std::string> names;
  for (std::sregex_iterator it(text.begin(), text.end(), declaration), end; it != end; ++it)
    names.push_back((*it)[1]);
  return names;
}

bool verilog_mentions(const std::string& verilog, const std::string& identifier) {
  const std::string wanted = lower(identifier);
  const std::size_t n = verilog.size();
  auto word = [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$';
  };
  for (std::size_t i = 0; i < n;) {
    if (verilog.compare(i, 2, "//") == 0) {
      i = std::min(verilog.find('\n', i), n);
    } else if (verilog.compare(i, 2, "/*") == 0) {
      const std::size_t end = verilog.find("*/", i + 2);
      i = end == std::string::npos ? n : end + 2;
    } else if (verilog[i] == '"') {
      for (++i; i < n && verilog[i] != '"' && verilog[i] != '\n'; ++i)
        if (verilog[i] == '\\') ++i;
      ++i;
    } else if (word(verilog[i])) {
      std::size_t end = i;
      while (end < n && word(verilog[end])) ++end;
      if (end - i == wanted.size() && lower(verilog.substr(i, end - i)) == wanted) return true;
      i = end;
    } else {
      ++i;
    }
  }
  return false;
}

}  // namespace ahs::detail
