// Prints the interface of VHDL entities as JSON, with the parser of the compiler:
//   interface file.vhd... -- entity[=port,port...]...
// With a list of ports, those of a type that cannot be said in Verilog and not in the list are
// left out (nobody connects them by name).
// {"entity": {"generics": [{"name", "kind", "range", "default"}], "ports": [{"name", "out", "range"}]}}
// Widths are Verilog expressions of the generics, as the compiler's stubs have them.
#include <algorithm>
#include <cctype>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "awesomehdlsim/error.h"
#include "internal.h"

using namespace ahs;
using namespace ahs::detail;

static std::string quote(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + "\"";
}

int main(int argc, char** argv) {
  std::vector<std::string> texts, entities;
  std::map<std::string, std::set<std::string>> connected;
  bool names = false;
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == "--") {
      names = true;
    } else if (names) {
      std::string arg = argv[i];
      const std::size_t eq = arg.find('=');
      if (eq != std::string::npos) {
        std::string list = arg.substr(eq + 1);
        arg.resize(eq);
        for (std::size_t at = 0; at < list.size();) {
          const std::size_t comma = std::min(list.find(',', at), list.size());
          std::string port = list.substr(at, comma - at);
          for (char& c : port) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
          if (!port.empty()) connected[arg].insert(port);
          at = comma + 1;
        }
      }
      entities.push_back(arg);
    } else {
      texts.push_back(read_file(argv[i]));
    }
  }
  try {
    VhdlConstants constants;
    for (const std::string& t : texts) collect_vhdl_constants(t, constants);
    std::cout << "{";
    bool first_entity = true;
    for (const std::string& name : entities) {
      for (const std::string& text : texts) {
        std::optional<VhdlEntity> e = parse_vhdl_generics(text, name, constants);
        if (!e) continue;
        parse_vhdl_ports(text, *e, constants, connected[name]);
        std::cout << (first_entity ? "" : ",") << quote(name) << ": {\"generics\": [";
        first_entity = false;
        const char* kinds[] = {"int", "bool", "bit", "vector", "string", "unsupported"};
        for (std::size_t i = 0; i < e->generics.size(); ++i) {
          const VhdlGeneric& g = e->generics[i];
          std::cout << (i ? "," : "") << "{\"name\": " << quote(g.name) << ", \"kind\": "
                    << quote(kinds[static_cast<int>(g.kind)]) << ", \"range\": " << quote(g.range)
                    << ", \"default\": " << quote(g.default_value) << "}";
        }
        std::cout << "], \"ports\": [";
        for (std::size_t i = 0; i < e->ports.size(); ++i) {
          const VhdlPort& p = e->ports[i];
          std::cout << (i ? "," : "") << "{\"name\": " << quote(p.declared) << ", \"out\": "
                    << (p.output ? "true" : "false") << ", \"range\": " << quote(p.range) << "}";
        }
        std::cout << "]}";
        break;
      }
    }
    std::cout << "}\n";
  } catch (const std::exception& ex) {
    std::cerr << "error: " << ex.what() << "\n";
    return 1;
  }
}
