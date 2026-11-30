// Flip-flops on both clock edges.
//
// read_slang builds the register Q of an "@(edge clk)" process from a rising and
// a falling edge flip-flop with the same input, selected by the clock:
//
//     P <= D (rising)     N <= D (falling)     Q = clk ? P : N
//
// In a simulation without delays that is wrong whenever D depends on Q: at an
// edge the multiplexer switches before the flip-flop samples, so it reads the
// stale half. It is replaced by a circuit with no clock in its data path:
//
//     P <= D ^ N (rising)     N <= D ^ P (falling)     Q = P ^ N
//
// After either edge Q equals D, and Q depends on registers only.
//
// Memory write ports, $display and assertions of such a process exist for one
// edge only; a copy for the other edge is added.
#include <algorithm>
#include <bitset>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <set>

#include "awesomehdlsim/error.h"
#include "internal.h"

namespace ahs::detail {

namespace {

using Json = nlohmann::ordered_json;

// Parameter values appear as numbers or as strings of bits.
bool is_one(const Json& value) {
  if (value.is_number()) return value.get<long long>() == 1;
  const std::string s = value.get<std::string>();
  return !s.empty() && s.back() == '1' && s.find('1') == s.size() - 1;
}

bool flip_flop(const Json& cell) {
  const std::string type = cell.at("type").get<std::string>();
  return type == "$dff" || type == "$aldff";
}

// The two halves must differ in the clock edge and in their output only.
bool twins(const Json& rising, const Json& falling) {
  if (!flip_flop(rising) || rising.at("type") != falling.at("type")) return false;
  if (!is_one(rising.at("parameters").at("CLK_POLARITY")) ||
      is_one(falling.at("parameters").at("CLK_POLARITY")))
    return false;
  for (const auto& [port, bits] : rising.at("connections").items())
    if (port != "Q" && falling.at("connections").at(port) != bits) return false;
  if (rising.at("type") == "$aldff" && rising.at("parameters").at("ALOAD_POLARITY") !=
                                           falling.at("parameters").at("ALOAD_POLARITY"))
    return false;
  return true;
}

Json xor_cell(const Json& a, const Json& b, const Json& y) {
  const std::size_t width = y.size();
  return {{"hide_name", 1},
          {"type", "$xor"},
          {"parameters",
           {{"A_SIGNED", 0}, {"A_WIDTH", width}, {"B_SIGNED", 0}, {"B_WIDTH", width},
            {"Y_WIDTH", width}}},
          {"attributes", Json::object()},
          {"port_directions", {{"A", "input"}, {"B", "input"}, {"Y", "output"}}},
          {"connections", {{"A", a}, {"B", b}, {"Y", y}}}};
}

// The highest signal number in use in a module.
long long last_bit(const Json& module) {
  long long last = 1;
  auto look = [&](const Json& bits) {
    for (const Json& bit : bits)
      if (bit.is_number()) last = std::max(last, bit.get<long long>());
  };
  for (const char* section : {"ports", "netnames", "cells"}) {
    if (!module.contains(section)) continue;
    for (const Json& entry : module.at(section)) {
      if (entry.contains("bits")) look(entry.at("bits"));
      if (!entry.contains("connections")) continue;
      for (const Json& connection : entry.at("connections")) look(connection);
    }
  }
  return last;
}

// Initial values are recorded on the net Q, which is no longer a register. They
// move to P; N starts at 0.
void move_initial_values(Json& module, const Json& q, const Json& p, const Json& n) {
  if (!module.contains("netnames")) return;
  std::string for_p(q.size(), 'x');  // least significant bit first
  bool any = false;
  for (auto& [name, net] : module["netnames"].items()) {
    if (!net.contains("attributes") || !net["attributes"].contains("init")) continue;
    std::string init = net["attributes"]["init"].get<std::string>();
    const Json& bits = net.at("bits");
    for (std::size_t i = 0; i < bits.size() && i < init.size(); ++i) {
      const auto at = std::find(q.begin(), q.end(), bits[i]);
      if (at == q.end()) continue;
      char& value = init[init.size() - 1 - i];  // written most significant first
      if (value == 'x') continue;
      for_p[static_cast<std::size_t>(at - q.begin())] = value;
      value = 'x';
      any = true;
    }
    if (init.find_first_not_of('x') == std::string::npos)
      net["attributes"].erase("init");
    else
      net["attributes"]["init"] = init;
  }
  if (!any) return;
  auto set_init = [&](const Json& bits, const std::string& value) {
    for (auto& [name, net] : module["netnames"].items()) {
      if (net.at("bits") != bits) continue;
      net["attributes"]["init"] = std::string(value.rbegin(), value.rend());
      return;
    }
    throw Error("dual-edge register: no net to hold its initial value");
  };
  set_init(p, for_p);
  std::string zero = for_p;
  for (char& c : zero)
    if (c != 'x') c = '0';
  set_init(n, zero);
}

long long unsigned_value(const Json& value) {
  if (value.is_number()) return value.get<long long>();
  return std::strtoll(value.get<std::string>().c_str(), nullptr, 2);
}

std::string bits_of(long long value) { return std::bitset<32>(value).to_string(); }

// Copies the cells named in `names` for the opposite clock edge.
std::size_t add_other_edge(Json& module, const std::vector<std::string>& names) {
  if (names.empty()) return 0;
  Json& cells = module.at("cells");
  std::map<std::string, std::vector<std::string>> writes;  // memory -> cells
  std::size_t added = 0;
  for (const std::string& name : names) {
    const Json& cell = cells.at(name);
    const std::string type = cell.at("type").get<std::string>();
    if (type == "$memwr_v2") {
      writes[cell.at("parameters").at("MEMID").get<std::string>()].push_back(name);
      continue;
    }
    Json copy = cell;
    Json& polarity = copy.at("parameters").at("TRG_POLARITY");
    polarity = is_one(polarity) ? "0" : "1";
    cells[name + "$other_edge"] = std::move(copy);
    ++added;
  }
  for (auto& [memory, ports] : writes) {
    std::sort(ports.begin(), ports.end(), [&](const std::string& a, const std::string& b) {
      return unsigned_value(cells.at(a).at("parameters").at("PORTID")) <
             unsigned_value(cells.at(b).at("parameters").at("PORTID"));
    });
    long long count = 0;  // write ports of this memory
    for (const Json& cell : cells)
      if (cell.at("type") == "$memwr_v2" && cell.at("parameters").at("MEMID") == memory)
        count = std::max(count, unsigned_value(cell.at("parameters").at("PORTID")) + 1);
    std::map<long long, long long> copies;  // original port -> its copy
    for (const std::string& name : ports) {
      Json copy = cells.at(name);
      Json& parameters = copy.at("parameters");
      const long long original = unsigned_value(parameters.at("PORTID"));
      const long long id = count++;
      // A port has priority over earlier ports of the same process; the copies
      // keep that order among themselves. Bit i of the mask is port i.
      const std::string mask = parameters.at("PRIORITY_MASK").is_string()
                                   ? parameters.at("PRIORITY_MASK").get<std::string>()
                                   : std::string();
      std::string priority(static_cast<std::size_t>(id), '0');
      for (const auto& [from, to] : copies)
        if (from < static_cast<long long>(mask.size()) && mask[mask.size() - 1 - from] == '1')
          priority[priority.size() - 1 - to] = '1';
      copies[original] = id;
      parameters["PORTID"] = bits_of(id);
      parameters["PRIORITY_MASK"] = priority;
      parameters["CLK_POLARITY"] = is_one(parameters.at("CLK_POLARITY")) ? "0" : "1";
      cells[name + "$other_edge"] = std::move(copy);
      ++added;
    }
    // Masks of read ports have one bit per write port, if they have any.
    for (Json& cell : cells) {
      if (cell.at("type") != "$memrd_v2" || cell.at("parameters").at("MEMID") != memory)
        continue;
      for (const char* key : {"TRANSPARENCY_MASK", "COLLISION_X_MASK"}) {
        Json& mask = cell.at("parameters").at(key);
        if (!mask.is_string() || mask.get<std::string>().empty()) continue;
        const std::string old = mask.get<std::string>();
        if (old.size() < static_cast<std::size_t>(count))
          mask = std::string(static_cast<std::size_t>(count) - old.size(), '0') + old;
      }
    }
  }
  return added;
}

// Returns the number of registers rewritten.
std::size_t lower_module(const std::string& module_name, Json& module) {
  if (!module.contains("cells")) return 0;
  Json& cells = module["cells"];
  std::vector<std::string> registers;  // "$driver$<name>$"
  std::set<std::string> handled;
  constexpr std::string_view kMux = "$mux";
  for (const auto& [name, cell] : cells.items()) {
    if (!name.starts_with("$driver$") || !name.ends_with(kMux)) continue;
    const std::string stem = name.substr(0, name.size() - kMux.size());
    if (cells.contains(stem + "$pos") && cells.contains(stem + "$neg"))
      registers.push_back(stem);
  }
  long long bit = registers.empty() ? 0 : last_bit(module);
  for (const std::string& stem : registers) {
    Json rising = cells.at(stem + "$pos"), falling = cells.at(stem + "$neg");
    const Json mux = cells.at(stem + std::string(kMux));
    const Json& c = mux.at("connections");
    if (mux.at("type") != "$mux" || !twins(rising, falling) ||
        c.at("S") != rising.at("connections").at("CLK") ||
        c.at("A") != falling.at("connections").at("Q") ||
        c.at("B") != rising.at("connections").at("Q"))
      continue;  // reported below
    const Json d = rising.at("connections").at("D");
    const Json p = rising.at("connections").at("Q");
    const Json n = falling.at("connections").at("Q");
    const Json q = c.at("Y");
    Json into_p = Json::array(), into_n = Json::array();
    for (std::size_t i = 0; i < q.size(); ++i) into_p.push_back(++bit);
    for (std::size_t i = 0; i < q.size(); ++i) into_n.push_back(++bit);
    rising["connections"]["D"] = into_p;
    falling["connections"]["D"] = into_n;
    // An asynchronous load sets Q through P alone.
    if (falling.at("type") == "$aldff")
      falling["connections"]["AD"] = Json(std::vector<std::string>(q.size(), "0"));
    cells[stem + "$pos"] = std::move(rising);
    cells[stem + "$neg"] = std::move(falling);
    cells[stem + std::string(kMux)] = xor_cell(n, p, q);
    cells[stem + "$into_pos"] = xor_cell(d, n, into_p);
    cells[stem + "$into_neg"] = xor_cell(d, p, into_n);
    move_initial_values(module, q, p, n);
    handled.insert(stem);
  }
  // A pair of twins left over is a form this code does not know: better to stop
  // than to simulate it wrongly.
  for (const auto& [name, cell] : cells.items()) {
    if (!name.starts_with("$driver$") || !name.ends_with("$pos")) continue;
    const std::string stem = name.substr(0, name.size() - 4);
    if (handled.count(stem) || !cells.contains(stem + "$neg")) continue;
    if (twins(cell, cells.at(stem + "$neg")))
      throw Error("module " + base_name(module_name) +
                  ": unrecognised form of a register on both clock edges (" +
                  stem.substr(8) + ")");
  }
  return handled.size();
}

}  // namespace

DualEdgeResult lower_dual_edge(const std::string& netlist_json,
                               const std::vector<ClockedEffect>& effects) {
  try {
    Json netlist = Json::parse(netlist_json);
    DualEdgeResult result;
    for (auto& [name, module] : netlist.at("modules").items()) {
      std::vector<std::string> both;
      for (const ClockedEffect& e : effects)
        if (e.module == name) both.push_back(e.cell);
      result.effects += add_other_edge(module, both);
      result.registers += lower_module(name, module);
    }
    if (result.registers || result.effects) result.netlist = netlist.dump();
    return result;
  } catch (const nlohmann::json::exception& e) {
    throw Error(std::string("unreadable netlist: ") + e.what());
  }
}

std::vector<ClockedEffect> clocked_effects(const std::string& netlist_json) {
  try {
    const Json netlist = Json::parse(netlist_json);
    std::vector<ClockedEffect> effects;
    for (const auto& [name, module] : netlist.at("modules").items()) {
      const Json cells = module.value("cells", Json::object());
      for (const auto& [cell_name, cell] : cells.items()) {
        const std::string type = cell.at("type").get<std::string>();
        if (type != "$memwr_v2" && type != "$print" && type != "$check") continue;
        const Json attributes = cell.value("attributes", Json::object());
        std::string source = attributes.value("src", std::string());
        source = source.substr(0, source.find('|'));
        // "file:line.column" optionally followed by "-line.column"
        const std::size_t colon = source.rfind(':');
        if (colon == std::string::npos) continue;
        ClockedEffect effect;
        effect.module = name;
        effect.cell = cell_name;
        effect.file = source.substr(0, colon);
        const std::string position = source.substr(colon + 1);
        effect.line = std::atoi(position.c_str());
        const std::size_t dot = position.find('.');
        if (dot != std::string::npos) effect.column = std::atoi(position.c_str() + dot + 1);
        effects.push_back(std::move(effect));
      }
    }
    return effects;
  } catch (const nlohmann::json::exception& e) {
    throw Error(std::string("unreadable netlist: ") + e.what());
  }
}

}  // namespace ahs::detail
