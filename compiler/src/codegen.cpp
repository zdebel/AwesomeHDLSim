// Netlist analysis and generation of module wrappers.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <nlohmann/json.hpp>

#include "awesomehdlsim/error.h"
#include "internal.h"

namespace ahs::detail {

namespace {

// Yosys writes attribute values as strings of bits.
bool attribute_set(const nlohmann::json& module, const char* name) {
  if (!module.contains("attributes") || !module["attributes"].contains(name)) return false;
  const nlohmann::json& v = module["attributes"][name];
  if (v.is_number()) return v.get<long long>() != 0;
  return v.get<std::string>().find('1') != std::string::npos;
}

std::string c_string(const std::string& s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 0x20 || c >= 0x7f) {
      char escape[5];
      std::snprintf(escape, sizeof escape, "\\%03o", c);
      out += escape;
    } else {
      out += static_cast<char>(c);
    }
  }
  return out + "\"";
}

}  // namespace

Netlist parse_netlist(const std::string& text) {
  try {
    const nlohmann::json j = nlohmann::json::parse(text);
    const nlohmann::json& modules = j.at("modules");
    Netlist netlist;
    for (const auto& [name, module] : modules.items()) {
      NetlistModule& entry = netlist.modules[name];
      entry.blackbox = attribute_set(module, "blackbox");
      if (attribute_set(module, "top")) netlist.top = name;
      const nlohmann::json ports = module.value("ports", nlohmann::json::object());
      for (const auto& [port_name, port] : ports.items())
        if (port.at("direction").get<std::string>() == "inout")
          entry.unsupported = "inout port '" + port_name + "'";
      const nlohmann::json cells = module.value("cells", nlohmann::json::object());
      for (const auto& [instance, cell] : cells.items()) {
        const std::string type = cell.at("type").get<std::string>();
        // Everything else is a logic primitive.
        if (modules.contains(type))
          entry.children.push_back({instance, type});
        else if (type == "$tribuf")
          if (entry.unsupported.empty()) entry.unsupported = "tri-state logic";
      }
    }
    if (netlist.top.empty()) throw Error("the netlist has no top module");
    return netlist;
  } catch (const nlohmann::json::exception& e) {
    throw Error(std::string("unreadable netlist: ") + e.what());
  }
}

std::set<std::string> fused_modules(const Netlist& netlist,
                                    const std::vector<std::string>& paths) {
  std::set<std::string> result;
  for (const std::string& path : paths) {
    std::string module = netlist.top;
    bool found = path == netlist.top || path.starts_with(netlist.top + ".");
    std::size_t at = netlist.top.size();
    while (found && at < path.size()) {
      ++at;  // the dot
      found = false;
      // Instance names may contain dots ("g[0].u"): take the one that fits.
      for (const NetlistModule::Cell& cell : netlist.modules.at(module).children) {
        const std::size_t end = at + cell.instance.size();
        if (path.compare(at, cell.instance.size(), cell.instance) == 0 &&
            (end == path.size() || path[end] == '.')) {
          module = cell.module;
          at = end;
          found = true;
          break;
        }
      }
    }
    if (!found) throw Error("fused: no instance '" + path + "' in the design");
    result.insert(module);
  }
  return result;
}

std::vector<std::string> modules_to_build(const Netlist& netlist,
                                          const std::set<std::string>& fused) {
  std::set<std::string> seen;
  std::vector<std::string> pending{netlist.top};
  auto check_name = [](const std::string& name) {
    if (name.find_first_of(" \t\r\n;#\"") != std::string::npos || name.starts_with("ahs_"))
      throw Error("unsupported module name '" + name + "'");
  };
  auto check_module = [&](const std::string& name) {
    const NetlistModule& module = netlist.modules.at(name);
    if (module.blackbox) throw Error("module " + base_name(name) + " has no implementation");
    if (!module.unsupported.empty())
      throw Error("module " + base_name(name) + ": " + module.unsupported + " is not supported");
  };
  while (!pending.empty()) {
    const std::string name = pending.back();
    pending.pop_back();
    if (!seen.insert(name).second) continue;
    check_name(name);
    check_module(name);
    const NetlistModule& module = netlist.modules.at(name);
    if (fused.count(name)) {
      // Everything below ends up inside this module and must be implemented.
      std::vector<std::string> below{name};
      std::set<std::string> inside;
      while (!below.empty()) {
        const std::string m = below.back();
        below.pop_back();
        if (!inside.insert(m).second) continue;
        check_module(m);
        for (const auto& cell : netlist.modules.at(m).children) below.push_back(cell.module);
      }
      continue;
    }
    for (const NetlistModule::Cell& cell : module.children) pending.push_back(cell.module);
  }
  return {seen.begin(), seen.end()};
}

std::vector<PortInfo> parse_ports(const std::string& text, const std::string& name) {
  try {
    const nlohmann::ordered_json j = nlohmann::ordered_json::parse(text);
    std::vector<PortInfo> ports;
    for (const auto& [port_name, port] : j.at("modules").at(name).at("ports").items()) {
      const std::string direction = port.at("direction").get<std::string>();
      if (direction != "input" && direction != "output")
        throw Error("port " + port_name + ": inout ports are not supported");
      ports.push_back({port_name, static_cast<std::uint32_t>(port.at("bits").size()),
                       direction == "output"});
    }
    return ports;
  } catch (const nlohmann::json::exception& e) {
    throw Error(std::string("unreadable port list: ") + e.what());
  }
}

std::string cxxrtl_name(const std::string& hdl_name) {
  // The rule of CXXRTL's mangle_name() for public identifiers.
  std::string result = "p_";
  for (unsigned char c : hdl_name) {
    if (std::isalnum(c) && c < 0x80) {
      result += static_cast<char>(c);
    } else if (c == '_') {
      result += "__";
    } else {
      char hex[5];
      std::snprintf(hex, sizeof hex, "_%02x_", c);
      result += hex;
    }
  }
  return result;
}

std::string wrapper_source(const std::string& module_name, const std::vector<PortInfo>& ports) {
  if (ports.empty()) throw Error("module " + module_name + " has no ports");
  std::string text =
      "// Generated by the AwesomeHDLSim compiler.\n"
      "#include \"module.h\"\n"
      "#include \"awesomehdlsim/cxxrtl_wrapper.h\"\n\n"
      "AHS_CXXRTL_MODULE(cxxrtl_design::" +
      cxxrtl_name("ahs_top") + ", " + c_string(module_name) + ", \"\"";
  for (const PortInfo& p : ports)
    text += std::string(",\n    AHS_PORT_") + (p.output ? "OUT" : "IN") + "(" + c_string(p.name) +
            ", " + cxxrtl_name(p.name) + ")";
  return text + ")\n";
}

std::string base_name(const std::string& module) {
  const std::size_t dollar = module.find('$');
  return dollar == 0 || dollar == std::string::npos ? module : module.substr(0, dollar);
}

}  // namespace ahs::detail
