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

std::optional<std::string> join_both_edges(const std::string& verilog) {
  if (verilog.find("posedge") == std::string::npos ||
      verilog.find("negedge") == std::string::npos)
    return std::nullopt;
  struct Token {
    std::size_t at, size;
    std::string_view text;
  };
  std::vector<Token> tokens;
  const std::size_t n = verilog.size();
  auto word = [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$' || c == '`';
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
    } else if (std::isspace(static_cast<unsigned char>(verilog[i]))) {
      ++i;
    } else {
      std::size_t end = i + 1;
      if (word(verilog[i]))
        while (end < n && word(verilog[end])) ++end;
      tokens.push_back({i, end - i, std::string_view(verilog).substr(i, end - i)});
      i = end;
    }
  }

  std::string result = verilog;
  bool changed = false;
  auto blank = [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i)
      if (result[i] != '\n' && result[i] != '\r') result[i] = ' ';
  };
  for (std::size_t t = 0; t + 1 < tokens.size(); ++t) {
    if (tokens[t].text != "@" || tokens[t + 1].text != "(") continue;
    // The items of the list, each a token range, and the separators between them.
    struct Item {
      std::size_t first, end;
    };
    std::vector<Item> items;
    std::size_t start = t + 2, k = t + 2;
    for (int depth = 0; k < tokens.size(); ++k) {
      const std::string_view s = tokens[k].text;
      if (s == "(" || s == "[") ++depth;
      if (depth == 0 && (s == ")" || s == "or" || s == ",")) {
        items.push_back({start, k});
        start = k + 1;
        if (s == ")") break;
      }
      if (s == ")" || s == "]") --depth;
    }
    auto signal = [&](const Item& item) {
      std::string text;
      for (std::size_t i = item.first + 1; i < item.end; ++i) text += tokens[i].text;
      return text;
    };
    std::vector<bool> used(items.size(), false);
    for (std::size_t a = 0; a < items.size(); ++a) {
      if (used[a] || items[a].end <= items[a].first + 1) continue;
      const std::string_view first = tokens[items[a].first].text;
      if (first != "posedge" && first != "negedge") continue;
      for (std::size_t b = a + 1; b < items.size(); ++b) {
        if (used[b] || items[b].end <= items[b].first + 1) continue;
        const std::string_view second = tokens[items[b].first].text;
        if ((second != "posedge" && second != "negedge") || second == first ||
            signal(items[a]) != signal(items[b]))
          continue;
        used[a] = used[b] = true;
        // "posedge" and "negedge" are 7 characters, "edge" is 4.
        result.replace(tokens[items[a].first].at, 7, "edge   ");
        // The second item goes, with the separator in front of it.
        const Token& separator = tokens[items[b].first - 1];
        const Token& last = tokens[items[b].end - 1];
        blank(separator.at, separator.at + separator.size);
        blank(tokens[items[b].first].at, last.at + last.size);
        changed = true;
        break;
      }
    }
    t = k;
  }
  if (!changed) return std::nullopt;
  return result;
}

bool in_dual_edge_process(const std::string& verilog, int line, int column) {
  const std::size_t n = verilog.size();
  auto word = [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$';
  };
  int at_line = 1;
  std::size_t line_start = 0;
  bool dual = false;       // of the process the scan is in
  bool expecting = false;  // "always" seen, its sensitivity list not yet
  int depth = 0;           // parentheses of that list
  for (std::size_t i = 0; i < n;) {
    if (at_line > line || (at_line == line && static_cast<int>(i - line_start) + 1 >= column))
      break;
    if (verilog[i] == '\n') {
      ++at_line;
      line_start = ++i;
    } else if (verilog.compare(i, 2, "//") == 0) {
      i = std::min(verilog.find('\n', i), n);
    } else if (verilog.compare(i, 2, "/*") == 0) {
      const std::size_t found = verilog.find("*/", i + 2);
      const std::size_t end = found == std::string::npos ? n : found + 2;
      for (; i < end; ++i)
        if (verilog[i] == '\n') {
          ++at_line;
          line_start = i + 1;
        }
    } else if (verilog[i] == '"') {
      for (++i; i < n && verilog[i] != '"' && verilog[i] != '\n'; ++i)
        if (verilog[i] == '\\') ++i;
      if (i < n && verilog[i] == '"') ++i;
    } else if (word(verilog[i])) {
      std::size_t end = i;
      while (end < n && word(verilog[end])) ++end;
      const std::string_view token(verilog.data() + i, end - i);
      if (depth > 0) {
        if (token == "edge") dual = true;
      } else if (token == "always" || token == "always_ff") {
        expecting = true;
        dual = false;
      } else if (token == "always_comb" || token == "always_latch" || token == "initial" ||
                 token == "assign" || token == "endmodule" || token == "function" ||
                 token == "task") {
        expecting = dual = false;
      }
      i = end;
    } else {
      if (expecting && verilog[i] == '(') ++depth;
      if (expecting && verilog[i] == ')' && depth > 0 && --depth == 0) expecting = false;
      ++i;
    }
  }
  return dual;
}

}  // namespace ahs::detail
