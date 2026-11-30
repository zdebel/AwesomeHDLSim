#include "awesomehdlsim/design.h"

#include <algorithm>

#include "awesomehdlsim/error.h"
#include "json_file.h"

namespace ahs {

namespace {

// Yosys writes attribute values as strings of bits.
bool attribute_set(const nlohmann::json& module, const char* name) {
  if (!module.contains("attributes") || !module["attributes"].contains(name)) return false;
  const nlohmann::json& v = module["attributes"][name];
  if (v.is_number()) return v.get<long long>() != 0;
  return v.get<std::string>().find('1') != std::string::npos;
}

void add_subtree(Simulator& sim, const Design& design, LibraryCache& libraries,
                 InstanceId parent, const std::string& module_name,
                 std::vector<std::string>& ancestors) {
  const DesignModule& module = design.modules.at(module_name);
  ancestors.push_back(module_name);
  for (const DesignModule::Child& child : module.children) {
    if (std::find(ancestors.begin(), ancestors.end(), child.module) != ancestors.end())
      throw Error("module " + child.module + " instantiates itself");
    const std::string path = sim.instance_path(parent) + "." + child.instance;
    const InstanceId id =
        sim.add_instance(libraries.load(design.modules.at(child.module).library), path);

    const ahs_module_vtable& outer = sim.library(parent).vtable();
    const ahs_module_vtable& inner = sim.library(id).vtable();
    const std::string prefix = child.instance + ".";
    for (std::uint32_t p = 0; p < inner.n_ports; ++p) {
      const ahs_port_desc& port = inner.ports[p];
      if (port.dir == AHS_INOUT) throw Error(path + "." + port.name + ": inout is not supported");
      const int exposed = sim.library(parent).find_port(prefix + port.name);
      if (exposed < 0) continue;  // the instantiation leaves this port unconnected
      const PortRef in_parent{parent, exposed}, in_child{id, static_cast<int>(p)};
      if (port.dir == AHS_IN)
        sim.connect(in_parent, in_child);
      else
        sim.connect(in_child, in_parent);
    }
    // Anything the parent exposes for this child must exist in the child.
    for (std::uint32_t p = 0; p < outer.n_ports; ++p) {
      const std::string name = outer.ports[p].name;
      if (name.compare(0, prefix.size(), prefix) == 0 &&
          sim.library(id).find_port(name.substr(prefix.size())) < 0)
        throw Error(sim.instance_path(parent) + ": library expects port " + name +
                    ", which " + child.module + " does not have (stale build?)");
    }
    add_subtree(sim, design, libraries, id, child.module, ancestors);
  }
  ancestors.pop_back();
}

}  // namespace

Design load_design(const std::filesystem::path& manifest) {
  const std::filesystem::path base = manifest.parent_path();
  const nlohmann::json m = read_json_file(manifest);
  try {
    const std::filesystem::path netlist_path = base / m.at("netlist").get<std::string>();
    const nlohmann::json netlist = read_json_file(netlist_path);
    const nlohmann::json& modules = netlist.at("modules");
    const nlohmann::json& libraries = m.at("libraries");

    Design design;
    for (const auto& [name, module] : modules.items()) {
      if (attribute_set(module, "top")) {
        if (!design.top.empty()) throw Error(netlist_path.string() + ": several top modules");
        design.top = name;
      }
    }
    if (design.top.empty()) throw Error(netlist_path.string() + ": no top module");

    std::vector<std::string> pending{design.top};
    while (!pending.empty()) {
      const std::string name = pending.back();
      pending.pop_back();
      if (design.modules.count(name)) continue;
      if (attribute_set(modules.at(name), "blackbox"))
        throw Error("module " + name + " has no implementation (black box)");
      if (!libraries.contains(name))
        throw Error(manifest.string() + ": no library for module " + name);
      DesignModule& entry = design.modules[name];
      entry.library = base / libraries.at(name).get<std::string>();
      // Cells whose type is a module of the netlist are instances; the rest are
      // logic primitives.
      const nlohmann::json cells = modules.at(name).value("cells", nlohmann::json::object());
      for (const auto& [instance, cell] : cells.items()) {
        const std::string type = cell.at("type").get<std::string>();
        if (!modules.contains(type)) continue;
        entry.children.push_back({instance, type});
        pending.push_back(type);
      }
    }
    return design;
  } catch (const nlohmann::json::exception& e) {
    throw Error(manifest.string() + ": " + e.what());
  }
}

InstanceId elaborate(Simulator& simulator, const Design& design, LibraryCache& libraries) {
  const InstanceId root = simulator.add_instance(
      libraries.load(design.modules.at(design.top).library), design.top);
  std::vector<std::string> ancestors;
  add_subtree(simulator, design, libraries, root, design.top, ancestors);
  return root;
}

}  // namespace ahs
