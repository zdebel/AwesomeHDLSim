#include "awesomehdlsim/project_document.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>

#include "awesomehdlsim/error.h"
#include "internal.h"

namespace ahs {

namespace {

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

Json load(const fs::path& file) {
  try {
    Json j = Json::parse(detail::read_file(file), nullptr, true, /*ignore_comments=*/true);
    if (!j.is_object()) throw Error(file.string() + ": not a project file");
    return j;
  } catch (const nlohmann::json::exception& e) {
    throw Error(file.string() + ": " + e.what());
  }
}

fs::path directory_of(const fs::path& file) {
  return fs::absolute(file).parent_path().lexically_normal();
}

fs::path source_path(const Json& source, const fs::path& base) {
  return (base / source.at("path").get<std::string>()).lexically_normal();
}

void edit(const fs::path& file, const std::function<void(Json&, const fs::path&)>& change) {
  Json j = load(file);
  try {
    change(j, directory_of(file));
  } catch (const nlohmann::json::exception& e) {
    throw Error(file.string() + ": " + e.what());
  }
  detail::write_if_changed(file, j.dump(2) + "\n");
}

}  // namespace

ProjectOverview read_project_overview(const fs::path& project_file) {
  const Json j = load(project_file);
  const fs::path base = directory_of(project_file);
  ProjectOverview overview;
  try {
    overview.top = j.value("top", std::string());
    for (const Json& source : j.value("sources", Json::array()))
      overview.sources.push_back(source_path(source, base));
    const Json board = j.value("board", Json::object());
    for (const Json& c : board.value("components", Json::array())) {
      ProjectOverview::Component component;
      component.id = c.value("id", std::string());
      component.type = c.value("type", std::string());
      const Json params = c.value("params", Json::object());
      for (const auto& [name, value] : params.items())
        component.params.emplace_back(
            name, value.is_string() ? value.get<std::string>() : value.dump());
      overview.components.push_back(std::move(component));
    }
  } catch (const nlohmann::json::exception& e) {
    throw Error(project_file.string() + ": " + e.what());
  }
  return overview;
}

void create_project(const fs::path& project_file) {
  const Json j = {{"top", ""}, {"sources", Json::array()}};
  detail::write_if_changed(project_file, j.dump(2) + "\n");
}

void add_project_sources(const fs::path& project_file, const std::vector<fs::path>& files) {
  edit(project_file, [&](Json& j, const fs::path& base) {
    if (!j.contains("sources")) j["sources"] = Json::array();
    for (const fs::path& file : files) {
      const fs::path absolute = fs::absolute(file).lexically_normal();
      Json& sources = j["sources"];
      if (std::any_of(sources.begin(), sources.end(),
                      [&](const Json& s) { return source_path(s, base) == absolute; }))
        continue;
      const fs::path relative = absolute.lexically_relative(base);
      sources.push_back(
          {{"path", (relative.empty() ? absolute : relative).generic_string()}});
    }
  });
}

void remove_project_source(const fs::path& project_file, const fs::path& file) {
  edit(project_file, [&](Json& j, const fs::path& base) {
    const fs::path absolute = fs::absolute(file).lexically_normal();
    Json kept = Json::array();
    for (const Json& s : j.value("sources", Json::array()))
      if (source_path(s, base) != absolute) kept.push_back(s);
    j["sources"] = std::move(kept);
  });
}

void set_project_top(const fs::path& project_file, const std::string& top) {
  edit(project_file, [&](Json& j, const fs::path&) { j["top"] = top; });
}

}  // namespace ahs
