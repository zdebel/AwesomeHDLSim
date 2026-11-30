#include "awesomehdlsim/project.h"

#include "awesomehdlsim/error.h"
#include "json_file.h"

namespace ahs {

Project load_project(const std::filesystem::path& path) {
  const nlohmann::json j = read_json_file(path);
  try {
    Project project;
    project.directory = std::filesystem::absolute(path).parent_path();
    project.name = j.value("name", path.stem().string());
    project.top = j.at("top").get<std::string>();
    const nlohmann::json board = j.value("board", nlohmann::json::object());
    for (const auto& c : board.value("components", nlohmann::json::array())) {
      BoardComponent component;
      component.id = c.at("id").get<std::string>();
      component.type = c.at("type").get<std::string>();
      const nlohmann::json params = c.value("params", nlohmann::json::object());
      for (const auto& [name, value] : params.items()) {
        if (value.is_structured() || value.is_null())
          throw Error("component " + component.id + ": parameter '" + name +
                      "' must be a single value");
        component.params[name] = value.is_string() ? value.get<std::string>() : value.dump();
      }
      project.components.push_back(std::move(component));
    }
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

}  // namespace ahs
