// The interfaces of VHDL entities as Verilog black boxes, and the generics that
// Verilog instantiates them with. See internal.h.
#include <algorithm>
#include <cctype>
#include <cstring>
#include <nlohmann/json.hpp>
#include <set>

#include "awesomehdlsim/error.h"
#include "internal.h"

namespace ahs::detail {

namespace {

using Kind = VhdlGeneric::Kind;

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(const std::string& s) {
  std::size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

// The text without comments. String literals stay as they are. (Not done with
// std::regex, which recurses per character and overflows on long text.)
std::string strip_comments(const std::string& v) {
  std::string out;
  const std::size_t n = v.size();
  for (std::size_t i = 0; i < n;) {
    if (v[i] == '"') {
      out += v[i++];
      while (i < n) {
        out += v[i];
        if (v[i++] == '"') {
          if (i < n && v[i] == '"') {  // "" is a quote in the string
            out += v[i++];
            continue;
          }
          break;
        }
      }
    } else if (v.compare(i, 2, "--") == 0) {
      i = std::min(v.find('\n', i), n);
    } else if (v.compare(i, 2, "/*") == 0) {
      const std::size_t end = v.find("*/", i + 2);
      i = end == std::string::npos ? n : end + 2;
      out += ' ';
    } else if (v[i] == '\'' && i + 2 < n && v[i + 2] == '\'') {
      out.append(v, i, 3);  // a character literal such as '-' or '('
      i += 3;
    } else {
      out += v[i++];
    }
  }
  return out;
}

// Where `i` is in a string literal, a character literal or neither: the length of the
// literal starting at `i`, or 0.
std::size_t literal_length(const std::string& t, std::size_t i) {
  if (t[i] == '"') {
    std::size_t j = i + 1;
    while (j < t.size()) {
      if (t[j] == '"') {
        if (j + 1 < t.size() && t[j + 1] == '"') {
          j += 2;
          continue;
        }
        return j + 1 - i;
      }
      ++j;
    }
    return t.size() - i;
  }
  if (t[i] == '\'' && i + 2 < t.size() && t[i + 2] == '\'') return 3;
  return 0;
}

void skip_space(const std::string& t, std::size_t& i) {
  while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
}

// Reads an identifier at `i` (with dots, for qualified names).
std::string read_name(const std::string& t, std::size_t& i, bool dots = false) {
  const std::size_t start = i;
  while (i < t.size() && (word_char(t[i]) || (dots && t[i] == '.'))) ++i;
  return t.substr(start, i - start);
}

// Whether the word `w` (any case) is at `i`, as a whole word. Moves `i` past it.
bool take_word(const std::string& t, std::size_t& i, const std::string& w) {
  if (i + w.size() > t.size() || lower(t.substr(i, w.size())) != w) return false;
  if (i + w.size() < t.size() && word_char(t[i + w.size()])) return false;
  i += w.size();
  return true;
}

// The text inside the parentheses that start at `i`; moves `i` past the closing one.
std::string read_parenthesized(const std::string& t, std::size_t& i) {
  if (i >= t.size() || t[i] != '(') throw Error("VHDL: '(' expected");
  int depth = 0;
  const std::size_t start = i + 1;
  while (i < t.size()) {
    if (const std::size_t n = literal_length(t, i)) {
      i += n;
      continue;
    }
    if (t[i] == '(') ++depth;
    if (t[i] == ')' && --depth == 0) {
      const std::string inner = t.substr(start, i - start);
      ++i;
      return inner;
    }
    ++i;
  }
  throw Error("VHDL: unbalanced parentheses");
}

// Splits at `separator` where no parenthesis or literal is open.
std::vector<std::string> split_top(const std::string& t, char separator) {
  std::vector<std::string> parts;
  int depth = 0;
  std::size_t start = 0;
  for (std::size_t i = 0; i < t.size();) {
    if (const std::size_t n = literal_length(t, i)) {
      i += n;
      continue;
    }
    if (t[i] == '(') ++depth;
    if (t[i] == ')') --depth;
    if (t[i] == separator && depth == 0) {
      parts.push_back(t.substr(start, i - start));
      start = i + 1;
    }
    ++i;
  }
  parts.push_back(t.substr(start));
  return parts;
}

// The position of the top-level word (any case), or npos.
std::size_t find_top_word(const std::string& t, const std::string& w) {
  int depth = 0;
  for (std::size_t i = 0; i < t.size();) {
    if (const std::size_t n = literal_length(t, i)) {
      i += n;
      continue;
    }
    if (t[i] == '(') ++depth;
    if (t[i] == ')') --depth;
    if (depth == 0 && (i == 0 || !word_char(t[i - 1]))) {
      std::size_t j = i;
      if (take_word(t, j, w)) return i;
    }
    ++i;
  }
  return std::string::npos;
}

struct Declaration {
  std::vector<std::string> names;
  std::string mode;
  std::string type;
  std::string init;
};

Declaration parse_declaration(const std::string& text) {
  Declaration d;
  std::size_t colon = std::string::npos;
  int depth = 0;
  for (std::size_t i = 0; i < text.size();) {
    if (const std::size_t n = literal_length(text, i)) {
      i += n;
      continue;
    }
    if (text[i] == '(') ++depth;
    if (text[i] == ')') --depth;
    if (text[i] == ':' && depth == 0 && (i + 1 >= text.size() || text[i + 1] != '=')) {
      colon = i;
      break;
    }
    ++i;
  }
  if (colon == std::string::npos) throw Error("VHDL: ':' expected in '" + trim(text) + "'");
  std::string left = trim(text.substr(0, colon));
  // "signal clk" and "constant n"
  for (const char* cls : {"signal", "constant", "variable"}) {
    std::size_t i = 0;
    if (take_word(left, i, cls)) left = trim(left.substr(i));
  }
  for (const std::string& name : split_top(left, ',')) d.names.push_back(trim(name));
  std::string right = trim(text.substr(colon + 1));
  for (const char* mode : {"inout", "in", "out", "buffer", "linkage"}) {
    std::size_t i = 0;
    if (take_word(right, i, mode)) {
      d.mode = mode;
      right = trim(right.substr(i));
      break;
    }
  }
  // ":=" outside parentheses
  depth = 0;
  std::size_t assign = std::string::npos;
  for (std::size_t i = 0; i + 1 < right.size();) {
    if (const std::size_t n = literal_length(right, i)) {
      i += n;
      continue;
    }
    if (right[i] == '(') ++depth;
    if (right[i] == ')') --depth;
    if (depth == 0 && right[i] == ':' && right[i + 1] == '=') {
      assign = i;
      break;
    }
    ++i;
  }
  if (assign == std::string::npos) {
    d.type = right;
  } else {
    d.type = trim(right.substr(0, assign));
    d.init = trim(right.substr(assign + 2));
  }
  return d;
}

// The position just after "entity <name> is", or npos. `declared` gets the name as written.
std::size_t find_entity(const std::string& text, const std::string& name,
                        std::string* declared = nullptr) {
  const std::string wanted = lower(name);
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (i > 0 && word_char(text[i - 1])) continue;
    std::size_t j = i;
    if (!take_word(text, j, "entity")) continue;
    skip_space(text, j);
    const std::string found = read_name(text, j);
    if (lower(found) != wanted) continue;
    skip_space(text, j);
    if (take_word(text, j, "is")) {
      if (declared) *declared = found;
      return j;
    }
  }
  return std::string::npos;
}

// The text inside the parentheses of `generic (...)` or `port (...)` after `pos`, which
// moves past it. Empty and unmoved if the clause is absent.
std::optional<std::string> read_clause(const std::string& text, std::size_t& pos,
                                       const std::string& keyword) {
  std::size_t i = pos;
  skip_space(text, i);
  if (!take_word(text, i, keyword)) return std::nullopt;
  skip_space(text, i);
  std::string inner = read_parenthesized(text, i);
  skip_space(text, i);
  if (i < text.size() && text[i] == ';') ++i;
  pos = i;
  return inner;
}

const std::set<std::string>& verilog_keywords() {
  static const std::set<std::string> words = {
      "always", "and", "assign", "automatic", "begin", "bit", "buf", "byte", "case", "class",
      "const", "default", "do", "edge", "else", "end", "event", "for", "force", "function",
      "genvar", "if", "initial", "inout", "input", "int", "integer", "logic", "longint",
      "module", "nand", "negedge", "nor", "not", "or", "output", "parameter", "posedge",
      "real", "realtime", "reg", "release", "repeat", "return", "shortint", "signed",
      "static", "string", "struct", "supply0", "supply1", "task", "time", "tri", "type",
      "union", "unsigned", "var", "void", "wait", "while", "wire", "xnor", "xor", "cell",
      "config", "design", "library", "use", "instance", "liblist", "specify", "table",
      "primitive", "global", "local", "this", "super", "null", "ref", "alias", "final",
      "bind", "chandle", "checker", "clocking", "cover", "forever", "join", "let", "matches",
      "new", "package", "priority", "program", "property", "randomize", "sequence", "solve",
      "unique", "virtual", "with", "within"};
  return words;
}

std::string sv_name(const std::string& name) {
  if (verilog_keywords().count(name)) return "\\" + name + " ";
  return name;
}

// A VHDL expression of generics as a Verilog one. Identifiers must be generics (their
// spelling is the declared one). Returns false if it cannot.
bool translate_expression(const std::string& text, const std::vector<std::string>& generics,
                          const VhdlConstants& constants, std::string& out) {
  out.clear();
  const std::string whole = trim(text);
  {  // (others => '0')
    std::string compact;
    for (char c : whole)
      if (!std::isspace(static_cast<unsigned char>(c))) compact += static_cast<char>(std::tolower(c));
    if (compact == "(others=>'0')") {
      out = "'0";
      return true;
    }
    if (compact == "(others=>'1')") {
      out = "'1";
      return true;
    }
  }
  const std::size_t n = whole.size();
  for (std::size_t i = 0; i < n;) {
    const char c = whole[i];
    if (std::isspace(static_cast<unsigned char>(c))) {
      out += ' ';
      ++i;
    } else if (std::isdigit(static_cast<unsigned char>(c))) {
      const std::size_t start = i;
      while (i < n && (std::isdigit(static_cast<unsigned char>(whole[i])) || whole[i] == '_')) ++i;
      if (i < n && (whole[i] == '#' || whole[i] == '.')) return false;  // based or real
      out += whole.substr(start, i - start);
    } else if (std::isalpha(static_cast<unsigned char>(c))) {
      std::string id = read_name(whole, i);
      // A constant of a package may be written with the package: pkg.name
      while (i + 1 < n && whole[i] == '.' && word_char(whole[i + 1])) {
        ++i;
        id = read_name(whole, i);
      }
      if (id.size() == 1 && i < n && whole[i] == '"' && std::strchr("xXbBoO", id[0])) {
        const std::size_t length = literal_length(whole, i);
        std::string digits;
        for (std::size_t k = i + 1; k + 1 < i + length; ++k)
          if (whole[k] != '_') digits += whole[k];
        const char base = static_cast<char>(std::tolower(id[0]));
        const std::size_t bits = digits.size() * (base == 'x' ? 4 : base == 'o' ? 3 : 1);
        if (bits == 0) return false;
        out += std::to_string(bits) + "'" + (base == 'x' ? 'h' : base) + digits;
        i += length;
        continue;
      }
      const std::string l = lower(id);
      if (l == "mod" || l == "rem") {
        out += '%';
      } else if (l == "true" || l == "false") {
        out += l == "true" ? "1'b1" : "1'b0";
      } else {
        const auto it = std::find_if(generics.begin(), generics.end(),
                                     [&](const std::string& g) { return lower(g) == l; });
        if (it != generics.end()) {
          out += sv_name(*it);
        } else if (const auto c = constants.find(l); c != constants.end()) {
          out += "(" + c->second + ")";
        } else {
          return false;
        }
      }
    } else if (c == '"') {
      const std::size_t length = literal_length(whole, i);
      out += whole.substr(i, length);
      i += length;
    } else if (c == '\'') {
      const std::size_t length = literal_length(whole, i);
      if (length != 3 || (whole[i + 1] != '0' && whole[i + 1] != '1')) return false;
      out += std::string("1'b") + whole[i + 1];
      i += 3;
    } else if (c == '*' && i + 1 < n && whole[i + 1] == '*') {
      out += "**";
      i += 2;
    } else if (std::string_view("+-*/()").find(c) != std::string_view::npos) {
      out += c;
      ++i;
    } else {
      return false;
    }
  }
  return !trim(out).empty();
}

struct TypeInfo {
  Kind kind = Kind::Unsupported;
  std::string range;  // vectors: "high:low", with the expressions as translated
  bool constrained = true;
};

TypeInfo classify(const std::string& type, const std::vector<std::string>& generics,
                  const VhdlConstants& constants) {
  TypeInfo info;
  std::size_t i = 0;
  const std::string text = trim(type);
  const std::string qualified = read_name(text, i, true);
  const std::string base = lower(qualified.substr(qualified.rfind('.') + 1));
  std::string rest = trim(text.substr(i));
  if (base == "integer" || base == "natural" || base == "positive") {
    info.kind = Kind::Integer;
  } else if (base == "boolean") {
    info.kind = Kind::Boolean;
  } else if (base == "std_logic" || base == "std_ulogic" || base == "bit") {
    info.kind = Kind::Bit;
  } else if (base == "string") {
    info.kind = Kind::String;
  } else if (base == "std_logic_vector" || base == "std_ulogic_vector" || base == "unsigned" ||
             base == "signed" || base == "bit_vector") {
    if (rest.empty() || rest.front() != '(') {
      info.constrained = false;
      return info;
    }
    std::size_t k = 0;
    const std::string inner = read_parenthesized(rest, k);
    std::size_t direction = find_top_word(inner, "downto");
    std::size_t length = 6;
    if (direction == std::string::npos) {
      direction = find_top_word(inner, "to");
      length = 2;
    }
    if (direction == std::string::npos) return info;
    std::string high, low;
    if (!translate_expression(inner.substr(0, direction), generics, constants, high) ||
        !translate_expression(inner.substr(direction + length), generics, constants, low))
      return info;
    info.kind = Kind::Vector;
    info.range = trim(high) + ":" + trim(low);
  }
  return info;
}

std::string clean(const std::string& vhdl) { return strip_comments(vhdl); }

// The default of a generic as a Verilog expression, empty if it cannot be said.
std::string translate_default(const VhdlGeneric& g, const std::string& init,
                              const std::vector<std::string>& names,
                              const VhdlConstants& constants) {
  if (init.empty()) return "";
  std::string out;
  if (!translate_expression(init, names, constants, out)) return "";
  if (g.kind == Kind::Bit && out.size() > 1 && out[0] == '\'') return "";
  return out;
}

}  // namespace

void collect_vhdl_constants(const std::string& vhdl, VhdlConstants& constants) {
  const std::string text = clean(vhdl);
  // A constant may use one declared after it: repeat until nothing is added.
  for (int pass = 0; pass < 4; ++pass) {
    const std::size_t before = constants.size();
    for (std::size_t i = 0; i < text.size(); ++i) {
      if (i > 0 && word_char(text[i - 1])) continue;
      std::size_t j = i;
      if (!take_word(text, j, "constant")) continue;
      const std::size_t end = text.find(';', j);
      if (end == std::string::npos) break;
      try {
        const Declaration d = parse_declaration(text.substr(j, end - j));
        std::size_t k = 0;
        const std::string type = lower(read_name(d.type, k, true));
        const bool integer = type == "integer" || type == "natural" || type == "positive";
        std::string value;
        if (integer && !d.init.empty() && translate_expression(d.init, {}, constants, value))
          for (const std::string& name : d.names) constants.emplace(lower(name), value);
      } catch (const Error&) {
        // not a declaration we understand
      }
    }
    if (constants.size() == before) break;
  }
}

std::optional<VhdlEntity> parse_vhdl_generics(const std::string& vhdl, const std::string& name,
                                              const VhdlConstants& constants) {
  const std::string text = clean(vhdl);
  VhdlEntity entity;
  std::size_t pos = find_entity(text, name, &entity.name);
  if (pos == std::string::npos) return std::nullopt;
  const std::optional<std::string> clause = read_clause(text, pos, "generic");
  if (!clause) return entity;

  std::vector<Declaration> declarations;
  std::vector<std::string> names;
  for (const std::string& part : split_top(*clause, ';')) {
    if (trim(part).empty()) continue;
    declarations.push_back(parse_declaration(part));
    for (const std::string& n : declarations.back().names) names.push_back(n);
  }
  for (const Declaration& d : declarations) {
    for (const std::string& n : d.names) {
      VhdlGeneric g;
      g.name = n;
      g.type = d.type;
      const TypeInfo info = classify(d.type, names, constants);
      g.kind = info.kind;
      g.range = info.range;
      g.default_value = translate_default(g, d.init, names, constants);
      entity.generics.push_back(std::move(g));
    }
  }
  return entity;
}

void parse_vhdl_ports(const std::string& vhdl, VhdlEntity& entity,
                      const VhdlConstants& constants, const std::set<std::string>& connected) {
  const std::string text = clean(vhdl);
  std::size_t pos = find_entity(text, entity.name);
  if (pos == std::string::npos) throw Error("no entity '" + entity.name + "' in the VHDL sources");
  const std::string where = "VHDL entity '" + entity.name + "': ";
  const std::string advice = "; list it under \"vhdl_units\" instead";
  for (const VhdlGeneric& g : entity.generics)
    if (g.kind == Kind::Unsupported)
      throw Error(where + "generic '" + g.name + "' has the type '" + g.type +
                  "', which Verilog cannot set" + advice);
  read_clause(text, pos, "generic");
  const std::optional<std::string> clause = read_clause(text, pos, "port");
  entity.ports.clear();
  if (!clause) return;
  std::vector<std::string> names;
  for (const VhdlGeneric& g : entity.generics) names.push_back(g.name);
  for (const std::string& part : split_top(*clause, ';')) {
    if (trim(part).empty()) continue;
    const Declaration d = parse_declaration(part);
    if (d.mode == "inout" || d.mode == "linkage")
      throw Error(where + "port '" + d.names.front() + "' is bidirectional, which is not supported");
    const TypeInfo info = classify(d.type, names, constants);
    VhdlPort port;
    port.output = d.mode == "out" || d.mode == "buffer";
    switch (info.kind) {
      case Kind::Bit:
      case Kind::Boolean:
        break;
      case Kind::Integer:
        port.range = "31:0";
        break;
      case Kind::Vector:
        port.range = info.range;
        break;
      default: {
        // Left out if nobody connects it by name.
        const bool unused = !connected.empty() &&
                            std::none_of(d.names.begin(), d.names.end(), [&](const std::string& n) {
                              return connected.count(lower(n)) > 0;
                            });
        if (unused) continue;
        throw Error(where + "port '" + d.names.front() + "' has the type '" + d.type +
                    "', which a Verilog stub cannot describe" + advice);
      }
    }
    for (const std::string& n : d.names) {
      port.name = port.declared = n;
      entity.ports.push_back(port);
    }
  }
}

std::string verilog_stub(const VhdlEntity& e) {
  std::string out = "(* blackbox *) module " + sv_name(e.name);
  if (!e.generics.empty()) {
    out += " #(\n";
    for (std::size_t i = 0; i < e.generics.size(); ++i) {
      const VhdlGeneric& g = e.generics[i];
      out += "    parameter ";
      switch (g.kind) {
        case Kind::Integer:
          out += "integer ";
          break;
        case Kind::Boolean:
        case Kind::Bit:
          out += "bit ";
          break;
        case Kind::Vector:
          out += "[" + g.range + "] ";
          break;
        case Kind::String:
          out += "string ";
          break;
        case Kind::Unsupported:
          break;
      }
      out += sv_name(g.name);
      if (!g.default_value.empty()) out += " = " + g.default_value;
      out += i + 1 < e.generics.size() ? ",\n" : "\n";
    }
    out += ")";
  }
  out += " (\n";
  for (std::size_t i = 0; i < e.ports.size(); ++i) {
    const VhdlPort& p = e.ports[i];
    out += std::string("    ") + (p.output ? "output " : "input ");
    if (!p.range.empty()) out += "[" + p.range + "] ";
    out += sv_name(p.name);
    out += i + 1 < e.ports.size() ? ",\n" : "\n";
  }
  out += ");\nendmodule\n";
  return out;
}

void use_verilog_spelling(VhdlEntity& entity, const ConnectionNames& names) {
  for (VhdlPort& p : entity.ports)
    if (const auto it = names.ports.find(lower(p.declared)); it != names.ports.end())
      p.name = it->second;
  for (VhdlGeneric& g : entity.generics)
    if (const auto it = names.parameters.find(lower(g.name)); it != names.parameters.end())
      g.name = it->second;
}

bool verilog_overrides_parameters(const std::string& verilog, const std::string& identifier) {
  const std::string wanted = lower(identifier);
  const std::size_t n = verilog.size();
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
    } else if (word_char(verilog[i]) || verilog[i] == '$') {
      std::size_t end = i;
      while (end < n && (word_char(verilog[end]) || verilog[end] == '$')) ++end;
      if (lower(verilog.substr(i, end - i)) == wanted && (i == 0 || verilog[i - 1] != '.')) {
        std::size_t k = end;
        skip_space(verilog, k);
        if (k < n && verilog[k] == '#') return true;
      }
      i = end;
    } else {
      ++i;
    }
  }
  return false;
}

namespace {

bool is_binary_text(const std::string& s) {
  return std::all_of(s.begin(), s.end(), [](char c) { return std::strchr("01xzXZ", c) != nullptr; });
}

std::string decode_value(const VhdlGeneric& g, const std::string& entity, const std::string& value) {
  const std::string what = "generic '" + g.name + "' of the VHDL entity '" + entity + "'";
  auto defined_bits = [&] {
    if (value.empty() || value.find_first_not_of("01") != std::string::npos)
      throw Error(what + " is set to a value that is not a known number");
    return value;
  };
  switch (g.kind) {
    case Kind::Integer: {
      const std::string bits = defined_bits();
      if (bits.size() > 64) throw Error(what + " is set to a number that does not fit in 64 bits");
      unsigned long long u = 0;
      for (char c : bits) u = (u << 1) | (c == '1' ? 1u : 0u);
      long long v = static_cast<long long>(u);
      if (bits.size() < 64 && bits.front() == '1') v = static_cast<long long>(u) - (1LL << bits.size());
      return std::to_string(v);
    }
    case Kind::Boolean:
      return defined_bits().find('1') == std::string::npos ? "false" : "true";
    case Kind::Bit:
      return std::string("'") + defined_bits().back() + "'";
    case Kind::Vector:
      return defined_bits();
    case Kind::String: {
      // A string of only 0 1 x z is marked with a space at the end.
      if (value.size() > 1 && value.back() == ' ' && is_binary_text(value.substr(0, value.size() - 1)))
        return value.substr(0, value.size() - 1);
      return value;
    }
    case Kind::Unsupported:
      break;
  }
  throw Error(what + " cannot be set from Verilog");
}

}  // namespace

std::vector<VhdlSpecialization> collect_specializations(const std::string& netlist_json,
                                                        const std::vector<VhdlEntity>& entities) {
  std::map<std::string, const VhdlEntity*> by_name;
  for (const VhdlEntity& e : entities) by_name[e.name] = &e;
  std::vector<VhdlSpecialization> result;
  std::map<std::string, std::size_t> index;  // key -> position in result
  nlohmann::json json;
  try {
    json = nlohmann::json::parse(netlist_json);
  } catch (const std::exception& e) {
    throw Error(std::string("unreadable netlist: ") + e.what());
  }
  for (const auto& [module_name, module] : json.at("modules").items()) {
    if (!module.contains("cells")) continue;
    for (const auto& [cell_name, cell] : module.at("cells").items()) {
      const auto it = by_name.find(cell.at("type").get<std::string>());
      if (it == by_name.end()) continue;
      const VhdlEntity& entity = *it->second;
      const auto& parameters = cell.at("parameters");
      std::vector<std::pair<std::string, std::string>> generics;
      std::string key = entity.name;
      for (const VhdlGeneric& g : entity.generics) {
        if (!parameters.contains(g.name)) continue;
        const auto& raw = parameters.at(g.name);
        const std::string value = decode_value(
            g, entity.name, raw.is_string() ? raw.get<std::string>() : raw.dump());
        generics.emplace_back(g.name, value);
        key += '|' + g.name + '=' + value;
      }
      auto found = index.find(key);
      if (found == index.end()) {
        VhdlSpecialization spec;
        spec.entity = entity.name;
        spec.unit = entity.name + "__" + Hash().add(key).hex().substr(0, 8);
        spec.generics = std::move(generics);
        found = index.emplace(key, result.size()).first;
        result.push_back(std::move(spec));
      }
      result[found->second].cells.emplace_back(module_name, cell_name);
    }
  }
  return result;
}

}  // namespace ahs::detail
