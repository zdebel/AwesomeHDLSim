// Corrections of Verilog that other tools accept and the frontend does not, made in the copy of
// the source that is elaborated, at the places where the frontend complained.
//
// 1. Nets written to in procedural code.
//
// Quartus and other tools take `wire x; always @* x = ...;` and `output [3:0] q` with
// `always @(posedge clk) q <= ...` to mean variables; the frontend follows the standard
// and rejects them. The compiler asks the frontend where it did, and declares those
// nets as variables in the copy of the source it elaborates.
#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "internal.h"

namespace ahs::detail {

namespace {

struct Token {
  std::size_t offset = 0;
  std::string text;
  bool word = false;
};

bool word_start(char c) {
  return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$';
}
bool word_char(char c) { return word_start(c) || std::isdigit(static_cast<unsigned char>(c)); }

// Words and single punctuation characters, without comments and string literals.
std::vector<Token> tokenize(const std::string& v) {
  std::vector<Token> tokens;
  const std::size_t n = v.size();
  for (std::size_t i = 0; i < n;) {
    if (v.compare(i, 2, "//") == 0) {
      i = std::min(v.find('\n', i), n);
    } else if (v.compare(i, 2, "/*") == 0) {
      const std::size_t end = v.find("*/", i + 2);
      i = end == std::string::npos ? n : end + 2;
    } else if (v[i] == '"') {
      for (++i; i < n && v[i] != '"' && v[i] != '\n'; ++i)
        if (v[i] == '\\') ++i;
      if (i < n && v[i] == '"') ++i;
    } else if (word_start(v[i]) || v[i] == '`') {
      std::size_t end = i + 1;
      while (end < n && word_char(v[end])) ++end;
      tokens.push_back({i, v.substr(i, end - i), true});
      i = end;
    } else if (std::isdigit(static_cast<unsigned char>(v[i]))) {
      // numbers, with sizes and bases, are skipped as one piece
      std::size_t end = i;
      while (end < n && (word_char(v[end]) || v[end] == '\'')) ++end;
      i = end;
    } else if (std::isspace(static_cast<unsigned char>(v[i]))) {
      ++i;
    } else {
      tokens.push_back({i, std::string(1, v[i]), false});
      ++i;
    }
  }
  return tokens;
}

bool is_open(const std::string& s) { return s == "(" || s == "[" || s == "{"; }
bool is_close(const std::string& s) { return s == ")" || s == "]" || s == "}"; }

const std::set<std::string>& variable_types() {
  static const std::set<std::string> words = {"reg",  "logic",    "bit", "byte", "int",
                                              "integer", "shortint", "longint", "var", "time",
                                              "real", "realtime"};
  return words;
}

const std::set<std::string>& not_names() {
  static const std::set<std::string> words = {"signed", "unsigned", "wire", "tri", "wand", "wor",
                                              "supply0", "supply1", "input", "output", "inout",
                                              "reg", "logic", "var", "bit"};
  return words;
}

struct Edit {
  std::size_t offset;
  std::size_t length;
  std::string replacement;
};

// The names a declaration statement or port item declares: the words outside brackets
// that are not keywords and do not belong to an initial value.
std::set<std::string> declared_names(const std::vector<Token>& t, std::size_t begin,
                                     std::size_t end) {
  std::set<std::string> names;
  int depth = 0;
  bool in_initializer = false;
  for (std::size_t i = begin; i < end; ++i) {
    const std::string& s = t[i].text;
    if (is_open(s)) ++depth;
    if (is_close(s)) --depth;
    if (depth != 0) continue;
    if (s == ",") in_initializer = false;
    if (s == "=") in_initializer = true;
    if (!t[i].word || in_initializer || not_names().count(s)) continue;
    names.insert(s);
  }
  return names;
}

struct Module {
  std::size_t first = 0;       // the token "module"
  std::size_t body = 0;        // after the header's ';'
  std::size_t end = 0;         // the token "endmodule"
  std::size_t ports_begin = 0, ports_end = 0;  // inside the port parentheses, if any
};

std::vector<Module> find_modules(const std::vector<Token>& t) {
  std::vector<Module> modules;
  for (std::size_t i = 0; i < t.size(); ++i) {
    if (!t[i].word || (t[i].text != "module" && t[i].text != "macromodule")) continue;
    Module m;
    m.first = i;
    std::size_t k = i + 1;
    int depth = 0;
    // The header: up to the ';' outside parentheses. The last parenthesized group
    // after the name (and an optional #(...) list) holds the ports.
    bool seen_hash = false;
    for (; k < t.size(); ++k) {
      if (depth == 0 && t[k].text == ";") break;
      if (depth == 0 && t[k].text == "#") seen_hash = true;
      if (is_open(t[k].text)) {
        if (depth == 0 && t[k].text == "(") {
          // find the matching parenthesis
          std::size_t j = k;
          int d = 0;
          for (; j < t.size(); ++j) {
            if (is_open(t[j].text)) ++d;
            if (is_close(t[j].text) && --d == 0) break;
          }
          if (seen_hash) {
            seen_hash = false;  // the parameter list
          } else {
            m.ports_begin = k + 1;
            m.ports_end = j;
          }
          k = j;
          continue;
        }
        ++depth;
      }
      if (is_close(t[k].text)) --depth;
    }
    m.body = k + 1;
    std::size_t e = k;
    while (e < t.size() && !(t[e].word && t[e].text == "endmodule")) ++e;
    m.end = e;
    modules.push_back(m);
    i = e;
  }
  return modules;
}

}  // namespace

std::optional<std::string> promote_nets(const std::string& verilog,
                                        const std::vector<std::pair<int, int>>& positions) {
  const std::vector<Token> t = tokenize(verilog);
  std::vector<std::size_t> line_start{0};
  for (std::size_t i = 0; i < verilog.size(); ++i)
    if (verilog[i] == '\n') line_start.push_back(i + 1);

  // The identifiers written to, with the module they are in.
  const std::vector<Module> modules = find_modules(t);
  std::map<std::size_t, std::set<std::string>> targets;  // module index -> names
  for (const auto& [line, column] : positions) {
    if (line < 1 || static_cast<std::size_t>(line) > line_start.size() || column < 1) continue;
    const std::size_t offset = line_start[static_cast<std::size_t>(line) - 1] + column - 1;
    const auto token = std::find_if(t.begin(), t.end(),
                                    [&](const Token& x) { return x.offset == offset; });
    if (token == t.end() || !token->word) continue;
    const std::size_t index = static_cast<std::size_t>(token - t.begin());
    for (std::size_t m = 0; m < modules.size(); ++m)
      if (index > modules[m].first && index < modules[m].end) targets[m].insert(token->text);
  }

  std::vector<Edit> edits;
  auto make_variable = [&](std::size_t keyword) {  // a `wire` token
    edits.push_back({t[keyword].offset, 4, "reg "});
  };
  for (const auto& [m, names] : targets) {
    const Module& mod = modules[m];
    auto wanted = [&](const std::set<std::string>& declared) {
      return std::any_of(declared.begin(), declared.end(),
                         [&](const std::string& n) { return names.count(n) > 0; });
    };

    // ANSI ports: items between commas; an item without a direction takes the one before.
    if (mod.ports_end > mod.ports_begin) {
      std::vector<std::pair<std::size_t, std::size_t>> items;
      std::size_t start = mod.ports_begin;
      int depth = 0;
      for (std::size_t i = mod.ports_begin; i <= mod.ports_end; ++i) {
        if (i < mod.ports_end) {
          if (is_open(t[i].text)) ++depth;
          if (is_close(t[i].text)) --depth;
        }
        if (i == mod.ports_end || (depth == 0 && t[i].text == ",")) {
          items.emplace_back(start, i);
          start = i + 1;
        }
      }
      std::pair<std::size_t, std::size_t> owner{0, 0};
      bool output = false;
      for (const auto& [b, e] : items) {
        for (std::size_t i = b; i < e; ++i)
          if (t[i].word && (t[i].text == "input" || t[i].text == "output" || t[i].text == "inout")) {
            owner = {b, e};
            output = t[i].text == "output";
            break;
          }
        if (!output || !wanted(declared_names(t, b, e))) continue;
        bool typed = false;
        for (std::size_t i = owner.first; i < owner.second; ++i) {
          if (t[i].word && t[i].text == "wire") {
            make_variable(i);
            typed = true;
            break;
          }
          if (t[i].word && variable_types().count(t[i].text)) typed = true;
        }
        if (typed) continue;
        for (std::size_t i = owner.first; i < owner.second; ++i)
          if (t[i].word && t[i].text == "output") {
            edits.push_back({t[i].offset + 6, 0, " reg"});
            break;
          }
      }
    }

    // Declarations in the body: `wire ...;` and non-ANSI `output ...;`.
    for (std::size_t i = mod.body; i < mod.end; ++i) {
      if (!t[i].word || (t[i].text != "wire" && t[i].text != "output")) continue;
      if (i > 0 && t[i - 1].text == ".") continue;
      // a port direction before `wire` belongs to the same declaration
      std::size_t first = i;
      if (t[i].text == "wire" && i > mod.body && t[i - 1].word &&
          (t[i - 1].text == "output" || t[i - 1].text == "input" || t[i - 1].text == "inout"))
        first = i - 1;
      std::size_t end = i;
      int depth = 0;
      for (; end < mod.end; ++end) {
        if (is_open(t[end].text)) ++depth;
        if (is_close(t[end].text)) --depth;
        if (depth == 0 && t[end].text == ";") break;
      }
      if (t[first].text == "input" || t[first].text == "inout") {
        i = end;
        continue;
      }
      if (!wanted(declared_names(t, first, end))) {
        i = end;
        continue;
      }
      std::size_t wire = mod.end;
      bool typed = false;
      for (std::size_t k = first; k < end; ++k) {
        if (t[k].word && t[k].text == "wire" && wire == mod.end) wire = k;
        if (t[k].word && variable_types().count(t[k].text)) typed = true;
      }
      if (wire != mod.end) {
        make_variable(wire);
      } else if (!typed && t[first].text == "output") {
        edits.push_back({t[first].offset + 6, 0, " reg"});
      }
      i = end;
    }
  }

  if (edits.empty()) return std::nullopt;
  std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) {
    return a.offset > b.offset;
  });
  edits.erase(std::unique(edits.begin(), edits.end(),
                          [](const Edit& a, const Edit& b) { return a.offset == b.offset; }),
              edits.end());
  std::string out = verilog;
  for (const Edit& e : edits) out.replace(e.offset, e.length, e.replacement);
  return out;
}

ConnectionNames verilog_connection_names(const std::string& verilog,
                                         const std::string& identifier) {
  auto lower = [](std::string x) {
    std::transform(x.begin(), x.end(), x.begin(), [](unsigned char c) { return std::tolower(c); });
    return x;
  };
  const std::string wanted = lower(identifier);
  const std::vector<Token> t = tokenize(verilog);
  ConnectionNames result;
  // The index after the group that opens at `i`, whose named connections go to `into`.
  // The index after the group that opens at `i`. Named connections go to `into`;
  // `positional` is set if an item is anything else.
  auto group = [&](std::size_t i, std::map<std::string, std::string>& into, bool* positional) {
    int depth = 0;
    std::size_t first = i + 1;  // the first token of the item
    for (; i < t.size(); ++i) {
      const std::string& s = t[i].text;
      if (depth == 1 && i == first && s != ")") {
        if (s == ".") {
          if (i + 1 < t.size() && t[i + 1].word) into.emplace(lower(t[i + 1].text), t[i + 1].text);
        } else if (positional) {
          *positional = true;
        }
      }
      if (is_open(s)) {
        if (depth == 0) first = i + 1;
        ++depth;
      } else if (is_close(s)) {
        if (--depth == 0) return i + 1;
      } else if (depth == 1 && s == ",") {
        first = i + 1;
      }
    }
    return i;
  };
  for (std::size_t i = 0; i < t.size(); ++i) {
    if (!t[i].word || lower(t[i].text) != wanted || (i > 0 && t[i - 1].text == ".")) continue;
    std::size_t k = i + 1;
    std::map<std::string, std::string> parameters, ports;
    if (k + 1 < t.size() && t[k].text == "#" && t[k + 1].text == "(")
      k = group(k + 1, parameters, nullptr);
    // the instance name, and perhaps a range
    if (k >= t.size() || !t[k].word) continue;
    ++k;
    if (k < t.size() && t[k].text == "[") {
      int depth = 0;
      for (; k < t.size(); ++k) {
        if (is_open(t[k].text)) ++depth;
        if (is_close(t[k].text) && --depth == 0) {
          ++k;
          break;
        }
      }
    }
    if (k >= t.size() || t[k].text != "(") continue;
    bool positional = false;
    group(k, ports, &positional);
    if (positional) result.positional = true;
    for (const auto& [name, spelling] : ports) result.ports.emplace(name, spelling);
    for (const auto& [name, spelling] : parameters) result.parameters.emplace(name, spelling);
  }
  return result;
}


// 2. Variables written both with = and with <= in one process.

namespace {

// The index after the statement that starts at token `i`.
std::size_t statement_end(const std::vector<Token>& t, std::size_t i) {
  auto word = [&](std::size_t k, const char* w) { return k < t.size() && t[k].word && t[k].text == w; };
  auto skip_group = [&](std::size_t k) {  // k is at an opening bracket
    int depth = 0;
    for (; k < t.size(); ++k) {
      if (is_open(t[k].text)) ++depth;
      if (is_close(t[k].text) && --depth == 0) return k + 1;
    }
    return k;
  };
  if (i >= t.size()) return i;
  if (word(i, "begin")) {
    int depth = 0;
    for (; i < t.size(); ++i) {
      if (word(i, "begin")) ++depth;
      if (word(i, "end") && --depth == 0) return i + 1;
    }
    return i;
  }
  if (word(i, "if")) {
    std::size_t k = skip_group(i + 1);
    k = statement_end(t, k);
    if (word(k, "else")) return statement_end(t, k + 1);
    return k;
  }
  if (word(i, "case") || word(i, "casez") || word(i, "casex")) {
    for (; i < t.size(); ++i)
      if (word(i, "endcase")) return i + 1;
    return i;
  }
  if (word(i, "for") || word(i, "while") || word(i, "repeat") || word(i, "foreach"))
    return statement_end(t, skip_group(i + 1));
  if (word(i, "forever")) return statement_end(t, i + 1);
  int depth = 0;
  for (; i < t.size(); ++i) {
    if (is_open(t[i].text)) ++depth;
    if (is_close(t[i].text)) --depth;
    if (depth == 0 && t[i].text == ";") return i + 1;
  }
  return i;
}

bool is_always(const Token& tok) {
  return tok.word && (tok.text == "always" || tok.text == "always_ff" ||
                      tok.text == "always_comb" || tok.text == "always_latch");
}

}  // namespace

std::optional<std::string> unify_assignments(const std::string& verilog,
                                             const std::vector<std::pair<int, int>>& positions) {
  const std::vector<Token> t = tokenize(verilog);
  std::vector<std::size_t> line_start{0};
  for (std::size_t i = 0; i < verilog.size(); ++i)
    if (verilog[i] == '\n') line_start.push_back(i + 1);

  std::vector<Edit> edits;
  std::set<std::pair<std::size_t, std::string>> done;  // process, variable
  for (const auto& [line, column] : positions) {
    if (line < 1 || static_cast<std::size_t>(line) > line_start.size() || column < 1) continue;
    const std::size_t offset = line_start[static_cast<std::size_t>(line) - 1] + column - 1;
    const auto at = std::find_if(t.begin(), t.end(), [&](const Token& x) { return x.offset == offset; });
    if (at == t.end() || !at->word) continue;
    const std::size_t position = static_cast<std::size_t>(at - t.begin());
    const std::string name = at->text;

    // The process: the last `always` before the position whose statement reaches it.
    std::size_t process = t.size(), first = 0, last = 0;
    for (std::size_t i = position; i-- > 0;) {
      if (!is_always(t[i])) continue;
      std::size_t k = i + 1;
      bool clocked = t[i].text == "always_ff";
      if (k < t.size() && t[k].text == "@") {
        ++k;
        if (k < t.size() && t[k].text == "(") {
          const std::size_t close = [&] {
            int depth = 0;
            std::size_t j = k;
            for (; j < t.size(); ++j) {
              if (is_open(t[j].text)) ++depth;
              if (is_close(t[j].text) && --depth == 0) break;
            }
            return j;
          }();
          for (std::size_t j = k; j < close; ++j)
            if (t[j].word && (t[j].text == "posedge" || t[j].text == "negedge" || t[j].text == "edge"))
              clocked = true;
          k = close + 1;
        } else {
          ++k;  // @*
        }
      }
      const std::size_t end = statement_end(t, k);
      if (end > position) {
        process = i;
        first = k;
        last = end;
        // not clocked: the reverse change
        if (!clocked) process = i | (std::size_t(1) << 62);
        break;
      }
    }
    if (process == t.size() || !done.emplace(process, name).second) continue;
    const bool clocked = (process >> 62) == 0;

    // The statements of this process that assign to the variable.
    for (std::size_t i = first; i < last; ++i) {
      if (!t[i].word || t[i].text != name || i == 0) continue;
      const std::string& before = t[i - 1].text;
      const bool starts = before == ";" || before == ")" || before == ":" || before == "else" ||
                          t[i - 1].text == "begin" || t[i - 1].text == "end" || i == first;
      if (!starts) continue;
      std::size_t k = i + 1;
      while (k < last && t[k].text == "[") {
        int depth = 0;
        for (; k < last; ++k) {
          if (is_open(t[k].text)) ++depth;
          if (is_close(t[k].text) && --depth == 0) {
            ++k;
            break;
          }
        }
      }
      if (k + 1 >= last) continue;
      if (t[k].text == "<" && t[k + 1].text == "=" && t[k + 1].offset == t[k].offset + 1) {
        if (!clocked) edits.push_back({t[k].offset, 1, " "});  // <= becomes =
      } else if (t[k].text == "=" && !(k + 1 < last && t[k + 1].text == "=")) {
        if (clocked) edits.push_back({t[k].offset, 0, "<"});  // = becomes <=
      }
    }
  }
  if (edits.empty()) return std::nullopt;
  std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.offset > b.offset; });
  edits.erase(std::unique(edits.begin(), edits.end(),
                          [](const Edit& a, const Edit& b) { return a.offset == b.offset; }),
              edits.end());
  std::string out = verilog;
  for (const Edit& e : edits) out.replace(e.offset, e.length, e.replacement);
  return out;
}

// 3. A memory the frontend is told to infer but cannot.

std::optional<std::string> drop_ramstyle(const std::string& verilog,
                                         const std::vector<std::pair<int, int>>& positions) {
  std::vector<std::size_t> line_start{0};
  for (std::size_t i = 0; i < verilog.size(); ++i)
    if (verilog[i] == '\n') line_start.push_back(i + 1);
  std::string out = verilog;
  bool changed = false;
  for (const auto& [line, column] : positions) {
    if (line < 1 || static_cast<std::size_t>(line) > line_start.size() || column < 1) continue;
    const std::size_t offset = line_start[static_cast<std::size_t>(line) - 1] + column - 1;
    // The attribute just before the declaration: "(* ramstyle = ... *)".
    const std::size_t open = out.rfind("(*", offset);
    if (open == std::string::npos) continue;
    const std::size_t close = out.find("*)", open);
    if (close == std::string::npos || close + 2 > offset) continue;
    if (out.find(';', close) < offset) continue;  // another statement in between
    if (out.substr(open, close + 2 - open).find("ramstyle") == std::string::npos) continue;
    for (std::size_t i = open; i < close + 2; ++i)
      if (out[i] != '\n') out[i] = ' ';
    changed = true;
  }
  if (!changed) return std::nullopt;
  return out;
}


// 4. Nets with a pull: tri0 and tri1.

std::optional<std::string> lower_pulled_nets(const std::string& verilog,
                                             const std::vector<std::pair<int, int>>& positions) {
  const std::vector<Token> t = tokenize(verilog);
  std::vector<std::size_t> line_start{0};
  for (std::size_t i = 0; i < verilog.size(); ++i)
    if (verilog[i] == '\n') line_start.push_back(i + 1);
  std::vector<Edit> edits;
  for (const auto& [line, column] : positions) {
    if (line < 1 || static_cast<std::size_t>(line) > line_start.size() || column < 1) continue;
    const std::size_t offset = line_start[static_cast<std::size_t>(line) - 1] + column - 1;
    const auto at = std::find_if(t.begin(), t.end(), [&](const Token& x) { return x.offset == offset; });
    if (at == t.end()) continue;
    // back to the keyword of the declaration
    for (std::size_t i = static_cast<std::size_t>(at - t.begin()) + 1; i-- > 0;) {
      if (t[i].text == ";") break;
      if (t[i].word && (t[i].text == "tri0" || t[i].text == "tri1")) {
        edits.push_back({t[i].offset, 4,
                         std::string("(* ahs_pull = \"") + t[i].text.back() + "\" *) wire"});
        break;
      }
    }
  }
  if (edits.empty()) return std::nullopt;
  std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.offset > b.offset; });
  edits.erase(std::unique(edits.begin(), edits.end(),
                          [](const Edit& a, const Edit& b) { return a.offset == b.offset; }),
              edits.end());
  std::string out = verilog;
  for (const Edit& e : edits) out.replace(e.offset, e.length, e.replacement);
  return out;
}

}  // namespace ahs::detail
