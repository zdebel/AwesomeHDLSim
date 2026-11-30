#include "awesomehdlsim/project.h"

#include <algorithm>
#include <initializer_list>
#include <map>

#include "awesomehdlsim/error.h"
#include "json_file.h"

namespace ahs {

namespace {

// Rejects misspelled parameters instead of silently using a default.
void check_keys(const nlohmann::json& object, const std::string& what,
                std::initializer_list<const char*> allowed) {
  for (const auto& [key, value] : object.items()) {
    if (std::none_of(allowed.begin(), allowed.end(),
                     [&k = key](const char* a) { return k == a; }))
      throw Error(what + ": unknown parameter '" + key + "'");
  }
}

BoardComponent parse_component(const nlohmann::json& c) {
  BoardComponent component;
  component.id = c.at("id").get<std::string>();
  const std::string type = c.at("type").get<std::string>();
  const nlohmann::json params = c.value("params", nlohmann::json::object());
  const std::string what = "component " + component.id;
  if (type == "clock") {
    check_keys(params, what, {"freq_hz", "duty", "phase"});
    ClockParams p;
    p.freq_hz = params.at("freq_hz").get<double>();
    p.duty = params.value("duty", p.duty);
    p.phase = parse_time(params.value("phase", std::string("0s")));
    component.params = p;
  } else if (type == "reset") {
    check_keys(params, what, {"duration", "active_low"});
    ResetParams p;
    p.duration = parse_time(params.at("duration").get<std::string>());
    p.active_low = params.value("active_low", p.active_low);
    component.params = p;
  } else {
    throw Error(what + ": component type '" + type +
                "' is not supported yet (available: clock, reset)");
  }
  return component;
}

}  // namespace

Project load_project(const std::filesystem::path& path) {
  const nlohmann::json j = read_json_file(path);
  try {
    Project project;
    project.name = j.value("name", path.stem().string());
    project.top = j.at("top").get<std::string>();
    const nlohmann::json board = j.value("board", nlohmann::json::object());
    for (const auto& c : board.value("components", nlohmann::json::array()))
      project.components.push_back(parse_component(c));
    for (const auto& w : board.value("wires", nlohmann::json::array()))
      project.wires.push_back({w.at("from").get<std::string>(), w.at("to").get<std::string>()});
    project.trace = j.value("trace", std::vector<std::string>{});
    return project;
  } catch (const nlohmann::json::exception& e) {
    throw Error(path.string() + ": " + e.what());
  } catch (const Error& e) {
    throw Error(path.string() + ": " + e.what());
  }
}

std::vector<std::string> build_board(Simulator& simulator, const Project& project,
                                     InstanceId root) {
  std::map<std::string, SourceId> outputs;
  for (const BoardComponent& c : project.components) {
    const std::string name = c.id + ".out";
    if (outputs.count(name)) throw Error("duplicate component id " + c.id);
    if (c.id == simulator.instance_path(root))
      throw Error("component id " + c.id + " collides with the top module name");
    outputs.emplace(name, simulator.add_source(name, 1));
  }

  for (const BoardWire& w : project.wires) {
    const auto from = outputs.find(w.from);
    if (from == outputs.end()) throw Error("wire from " + w.from + ": no such component output");
    const auto to = simulator.find_port(w.to);
    if (!to || to->instance != root)
      throw Error("wire to " + w.to + ": not a port of the top module " +
                  simulator.instance_path(root));
    simulator.connect_source(from->second, *to);
  }

  for (const BoardComponent& c : project.components) {
    const SourceId output = outputs.at(c.id + ".out");
    if (const auto* clock = std::get_if<ClockParams>(&c.params))
      start_clock(simulator, output, *clock);
    else
      start_reset(simulator, output, std::get<ResetParams>(c.params));
  }

  std::vector<std::string> unconnected;
  const ahs_module_vtable& top = simulator.library(root).vtable();
  for (std::uint32_t p = 0; p < top.n_ports; ++p) {
    if (top.ports[p].dir != AHS_IN) continue;
    if (simulator.is_driven({root, static_cast<int>(p)})) continue;
    const std::string name = top.ports[p].name;
    // "<child>.<port>" names are connections to children, not ports of the design.
    const std::size_t dot = name.rfind('.');
    if (dot != std::string::npos &&
        simulator.find_instance(simulator.instance_path(root) + "." + name.substr(0, dot)))
      continue;
    unconnected.push_back(simulator.instance_path(root) + "." + name);
  }
  return unconnected;
}

}  // namespace ahs
