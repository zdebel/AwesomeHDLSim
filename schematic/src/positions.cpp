#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/schematic_layout.h"

namespace ahs::schematic {

Positions load_positions(const std::filesystem::path& file) {
  Positions positions;
  std::ifstream in(file);
  if (!in) return positions;
  const nlohmann::json j = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/false);
  if (!j.is_object() || !j.contains("modules") || !j["modules"].is_object()) return positions;
  for (const auto& [module, nodes] : j["modules"].items()) {
    if (!nodes.is_object()) continue;
    for (const auto& [node, at] : nodes.items())
      if (at.is_array() && at.size() == 2 && at[0].is_number() && at[1].is_number())
        positions[module][node] = {at[0].get<double>(), at[1].get<double>()};
  }
  return positions;
}

void save_positions(const std::filesystem::path& file, const Positions& positions) {
  nlohmann::json modules = nlohmann::json::object();
  for (const auto& [module, nodes] : positions)
    for (const auto& [node, at] : nodes)
      modules[module][node] = {std::round(at.x), std::round(at.y)};
  std::filesystem::path temporary = file;
  temporary += ".tmp";
  {
    std::ofstream out(temporary, std::ios::trunc);
    out << nlohmann::json{{"modules", modules}}.dump(2) << '\n';
    if (!out.flush()) throw Error("cannot write " + file.string());
  }
  std::error_code error;
  std::filesystem::rename(temporary, file, error);
  if (error) throw Error("cannot write " + file.string() + ": " + error.message());
}

}  // namespace ahs::schematic
