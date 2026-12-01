// Tri-state logic.
//
// The simulation has two states and every net one driver. A bus that several modules
// drive, each only while it is enabled (`assign o = enable ? v : 8'hZ`), is therefore
// turned into plain logic:
//
//  * a module output driven by a tri-state buffer gets a second output, "<port>_ahs_oe",
//    carrying the buffer's enable, and delivers its data as before;
//  * where such outputs meet in a net, a circuit takes their place:
//        net = any_enabled ? OR(enable_i & data_i) : pull
//    The pull is the `ahs_pull` attribute of the net (see lower_pulled_nets()), else 0.
//
// Several drivers enabled at once are not an error here: their data is combined with OR.
#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>
#include <set>

#include "awesomehdlsim/error.h"
#include "internal.h"

namespace ahs::detail {

namespace {

using Json = nlohmann::ordered_json;

constexpr const char* kEnableSuffix = "_ahs_oe";

std::string bits32(unsigned value) {
  std::string s(32, '0');
  for (int i = 0; i < 32; ++i)
    if (value >> i & 1u) s[31 - i] = '1';
  return s;
}

// The member, or an empty object: a reference, so that it can be iterated over.
const Json& member(const Json& json, const char* key) {
  static const Json empty = Json::object();
  return json.contains(key) ? json.at(key) : empty;
}

bool is_id(const Json& bit) { return bit.is_number_integer(); }

bool is_module(const Json& modules, const std::string& type) { return modules.contains(type); }

class Module {
 public:
  Module(Json& json, const std::map<std::string, std::set<std::string>>& tri, bool top)
      : json_(json), tri_(tri), top_(top) {
    next_ = 2;
    auto scan = [&](const Json& bits) {
      for (const Json& b : bits)
        if (is_id(b)) next_ = std::max<long long>(next_, b.get<long long>() + 1);
    };
    for (const auto& [n, p] : member(json_, "ports").items()) scan(p.at("bits"));
    for (const auto& [n, c] : member(json_, "cells").items())
      for (const auto& [port, bits] : c.at("connections").items()) scan(bits);
    for (const auto& [n, w] : member(json_, "netnames").items()) scan(w.at("bits"));
  }

  // Returns the names of the output ports that became tri-state, and how many nets were
  // resolved.
  std::pair<std::set<std::string>, std::size_t> run() {
    Json& cells = json_["cells"];
    struct Driver {
      Json data, enable;
    };
    std::map<long long, std::vector<Driver>> drivers;

    // Tri-state buffers.
    std::vector<std::string> buffers;
    for (const auto& [name, cell] : cells.items()) {
      if (cell.at("type").get<std::string>() != "$tribuf") continue;
      buffers.push_back(name);
      const Json& a = cell.at("connections").at("A");
      const Json& en = cell.at("connections").at("EN");
      const Json& y = cell.at("connections").at("Y");
      for (std::size_t i = 0; i < y.size(); ++i)
        if (is_id(y[i])) drivers[y[i].get<long long>()].push_back({a[i], en[0]});
    }
    for (const std::string& name : buffers) cells.erase(name);

    // Outputs of children that have become tri-state.
    for (auto& [name, cell] : cells.items()) {
      const std::string type = cell.at("type").get<std::string>();
      const auto found = tri_.find(type);
      if (found == tri_.end()) continue;
      for (const std::string& port : found->second) {
        Json& connections = cell["connections"];
        if (!connections.contains(port)) continue;
        Json data = Json::array(), enable = Json::array();
        for (const Json& bit : connections.at(port)) {
          const Json d = fresh(), e = fresh();
          if (is_id(bit)) drivers[bit.get<long long>()].push_back({d, e});
          data.push_back(d);
          enable.push_back(e);
        }
        connections[port] = data;
        connections[port + kEnableSuffix] = enable;
        cell["port_directions"][port + kEnableSuffix] = "output";
      }
    }
    if (drivers.empty()) return {{}, 0};

    // Pulls, and the output ports of this module.
    std::map<long long, int> pull;
    for (const auto& [name, net] : member(json_, "netnames").items()) {
      const Json attributes = net.value("attributes", Json::object());
      if (!attributes.contains("ahs_pull")) continue;
      const Json& v = attributes.at("ahs_pull");
      std::string s = v.is_string() ? v.get<std::string>() : v.dump();
      // a string of only 0 and 1 is marked by a space at the end
      while (!s.empty() && s.back() == ' ') s.pop_back();
      const int level = !s.empty() && s.back() == '1' ? 1 : 0;
      for (const Json& b : net.at("bits"))
        if (is_id(b)) pull[b.get<long long>()] = level;
    }
    std::map<long long, std::pair<std::string, std::size_t>> output_bit;  // id -> port, index
    for (const auto& [name, port] : json_.at("ports").items())
      if (port.at("direction") == "output")
        for (std::size_t i = 0; i < port.at("bits").size(); ++i)
          if (is_id(port.at("bits")[i])) output_bit[port.at("bits")[i].get<long long>()] = {name, i};

    std::set<std::string> exposed;
    std::map<std::string, std::vector<Json>> enables;  // port -> enable per bit
    for (const auto& [b, list] : drivers) {
      const bool port_bit = output_bit.count(b) > 0;
      const bool open = port_bit && !top_ && !pull.count(b);  // left to the parent
      Json value = list[0].data;
      Json any = list[0].enable;
      value = and_bit(list[0].data, list[0].enable);
      for (std::size_t i = 1; i < list.size(); ++i) {
        value = or_bit(value, and_bit(list[i].data, list[i].enable));
        any = or_bit(any, list[i].enable);
      }
      if (open) {
        buffer(value, Json(b));
        exposed.insert(output_bit[b].first);
        auto& e = enables[output_bit[b].first];
        e.resize(json_.at("ports").at(output_bit[b].first).at("bits").size());
        e[output_bit[b].second] = any;
      } else if (pull.count(b)) {
        mux(any, Json(pull[b] ? "1" : "0"), value, Json(b));
      } else {
        buffer(value, Json(b));
      }
    }

    // The enables of the ports left open: the other bits of such a port are always on.
    for (const std::string& port : exposed) {
      Json bits = Json::array();
      const std::vector<Json>& e = enables[port];
      for (std::size_t i = 0; i < e.size(); ++i) {
        const Json out = fresh();
        buffer(e[i].is_null() ? Json("1") : e[i], out);
        bits.push_back(out);
      }
      json_["ports"][port + kEnableSuffix] = {{"direction", "output"}, {"bits", bits}};
    }
    return {exposed, drivers.size()};
  }

 private:
  Json fresh() { return Json(next_++); }

  std::string cell_name() { return "$ahs_tri$" + std::to_string(counter_++); }

  Json new_cell(const std::string& type, const Json& parameters, const Json& directions,
                const Json& connections) {
    Json cell;
    cell["hide_name"] = 1;
    cell["type"] = type;
    cell["parameters"] = parameters;
    cell["attributes"] = Json::object();
    cell["port_directions"] = directions;
    cell["connections"] = connections;
    return cell;
  }

  void buffer(const Json& a, const Json& y) {
    json_["cells"][cell_name()] = new_cell(
        "$buf", {{"WIDTH", bits32(1)}}, {{"A", "input"}, {"Y", "output"}},
        {{"A", Json::array({a})}, {"Y", Json::array({y})}});
  }

  Json binary(const char* type, const Json& a, const Json& b) {
    const Json y = fresh();
    const Json one = bits32(1);
    json_["cells"][cell_name()] = new_cell(
        type, {{"A_SIGNED", bits32(0)}, {"B_SIGNED", bits32(0)}, {"A_WIDTH", one}, {"B_WIDTH", one},
               {"Y_WIDTH", one}},
        {{"A", "input"}, {"B", "input"}, {"Y", "output"}},
        {{"A", Json::array({a})}, {"B", Json::array({b})}, {"Y", Json::array({y})}});
    return y;
  }
  Json and_bit(const Json& a, const Json& b) { return binary("$and", a, b); }
  Json or_bit(const Json& a, const Json& b) { return binary("$or", a, b); }

  // y = s ? b : a
  void mux(const Json& s, const Json& a, const Json& b, const Json& y) {
    json_["cells"][cell_name()] = new_cell(
        "$mux", {{"WIDTH", bits32(1)}},
        {{"A", "input"}, {"B", "input"}, {"S", "input"}, {"Y", "output"}},
        {{"A", Json::array({a})}, {"B", Json::array({b})}, {"S", Json::array({s})},
         {"Y", Json::array({y})}});
  }

  Json& json_;
  const std::map<std::string, std::set<std::string>>& tri_;
  bool top_;
  long long next_ = 2;
  int counter_ = 0;
};

// An `inout` port is, as Quartus allows, often declared loosely: an input that nothing inside the
// module drives, or an output that only the module drives (the bus of a tri-state driver).
// Both are given their real direction, and the parents see it too (a driven port of the top
// module is left alone). Returns how many ports were changed.
std::size_t demote_inouts(Json& modules, const std::string& top) {
  std::size_t count = 0;
  for (bool changed = true; changed;) {
    changed = false;
    for (auto& [name, module] : modules.items()) {
      for (auto& [port_name, port] : module["ports"].items()) {
        if (port.at("direction") != "inout") continue;
        bool driven = false;
        for (const auto& [cell_name, cell] : member(module, "cells").items())
          for (const auto& [cell_port, bits] : cell.at("connections").items()) {
            const Json& directions = cell.at("port_directions");
            const std::string direction =
                directions.contains(cell_port) ? directions.at(cell_port).get<std::string>() : "";
            if (direction != "output" && direction != "inout") continue;
            for (const Json& bit : bits)
              if (is_id(bit) && std::find(port.at("bits").begin(), port.at("bits").end(), bit) !=
                                    port.at("bits").end())
                driven = true;
          }
        // At the edge of the design a pin that is driven stays what it is: it cannot be left
        // floating there.
        if (driven && name == top) continue;
        const char* direction = driven ? "output" : "input";
        port["direction"] = direction;
        for (auto& [other_name, other] : modules.items())
          for (auto& [cell_name, cell] : other["cells"].items())
            if (cell.at("type") == name && cell.at("port_directions").contains(port_name))
              cell["port_directions"][port_name] = direction;
        ++count;
        changed = true;
      }
    }
  }
  return count;
}

}  // namespace

TriStateResult lower_tristate(const std::string& netlist_json, const std::string& top) {
  try {
    Json netlist = Json::parse(netlist_json);
    Json& modules = netlist.at("modules");
    TriStateResult result;
    const std::size_t demoted = demote_inouts(modules, top);
    bool any = demoted > 0;
    for (const auto& [name, module] : modules.items())
      for (const auto& [cell, c] : member(module, "cells").items())
        if (c.at("type") == "$tribuf") any = true;
    if (!any) return result;

    // Children before their parents.
    std::vector<std::string> order;
    std::set<std::string> seen;
    auto visit = [&](auto&& self, const std::string& name) -> void {
      if (!seen.insert(name).second || !modules.contains(name)) return;
      for (const auto& [cell, c] : member(modules.at(name), "cells").items()) {
        const std::string type = c.at("type").get<std::string>();
        if (is_module(modules, type)) self(self, type);
      }
      order.push_back(name);
    };
    visit(visit, top);

    std::map<std::string, std::set<std::string>> tri;  // module -> output ports left open
    for (const std::string& name : order) {
      Module module(modules.at(name), tri, name == top);
      auto [open, resolved] = module.run();
      result.resolved += resolved;
      if (!open.empty()) tri[name] = std::move(open);
    }
    result.netlist = netlist.dump();
    return result;
  } catch (const nlohmann::json::exception& e) {
    throw Error(std::string("unreadable netlist: ") + e.what());
  }
}

}  // namespace ahs::detail
