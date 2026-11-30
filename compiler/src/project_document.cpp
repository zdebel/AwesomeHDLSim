#include "awesomehdlsim/project_document.h"

#include <algorithm>
#include <cmath>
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

// A parameter as it is best written: "5" and "true" as number and boolean.
Json typed(const std::string& text) {
  const Json parsed = Json::parse(text, nullptr, /*allow_exceptions=*/false);
  if (parsed.is_number() || parsed.is_boolean()) return parsed;
  return text;
}

// The list of wires or components of the board, created if needed.
Json& board_list(Json& project, const char* name) {
  if (!project.contains("board")) project["board"] = Json::object();
  if (!project["board"].contains(name)) project["board"][name] = Json::array();
  return project["board"][name];
}

// Whether a wire end "name.port..." belongs to the component.
bool belongs(const std::string& end, const std::string& id) {
  return end.starts_with(id + ".");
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
    for (const Json& w : board.value("wires", Json::array()))
      overview.wires.emplace_back(w.value("from", std::string()), w.value("to", std::string()));
    const Json layout = j.value("layout", Json::object());
    const Json positions = layout.value("board", Json::object());
    for (const auto& [name, at] : positions.items())
      if (at.is_array() && at.size() == 2 && at[0].is_number() && at[1].is_number())
        overview.positions[name] = {at[0].get<double>(), at[1].get<double>()};
    for (const Json& view : j.value("memory_views", Json::array()))
      overview.memory_views.push_back(view.dump());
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

void add_board_component(const fs::path& project_file, const std::string& id,
                         const std::string& type,
                         const std::vector<std::pair<std::string, std::string>>& params) {
  edit(project_file, [&](Json& j, const fs::path&) {
    Json component = {{"id", id}, {"type", type}};
    for (const auto& [name, value] : params) component["params"][name] = typed(value);
    board_list(j, "components").push_back(std::move(component));
  });
}

void remove_board_component(const fs::path& project_file, const std::string& id) {
  edit(project_file, [&](Json& j, const fs::path&) {
    Json kept = Json::array();
    for (const Json& c : board_list(j, "components"))
      if (c.value("id", std::string()) != id) kept.push_back(c);
    board_list(j, "components") = std::move(kept);
    Json wires = Json::array();
    for (const Json& w : board_list(j, "wires"))
      if (!belongs(w.value("from", std::string()), id) &&
          !belongs(w.value("to", std::string()), id))
        wires.push_back(w);
    board_list(j, "wires") = std::move(wires);
    if (j.contains("layout") && j["layout"].contains("board")) j["layout"]["board"].erase(id);
  });
}

void set_board_parameter(const fs::path& project_file, const std::string& id,
                         const std::string& name, const std::string& value) {
  edit(project_file, [&](Json& j, const fs::path&) {
    for (Json& c : board_list(j, "components"))
      if (c.value("id", std::string()) == id) {
        c["params"][name] = typed(value);
        return;
      }
    throw Error("no component " + id);
  });
}

void add_board_wire(const fs::path& project_file, const std::string& from,
                    const std::string& to) {
  edit(project_file, [&](Json& j, const fs::path&) {
    board_list(j, "wires").push_back({{"from", from}, {"to", to}});
  });
}

void remove_board_wire(const fs::path& project_file, const std::string& from,
                       const std::string& to) {
  edit(project_file, [&](Json& j, const fs::path&) {
    Json kept = Json::array();
    for (const Json& w : board_list(j, "wires"))
      if (w.value("from", std::string()) != from || w.value("to", std::string()) != to)
        kept.push_back(w);
    board_list(j, "wires") = std::move(kept);
  });
}

void set_board_position(const fs::path& project_file, const std::string& name, double x,
                        double y) {
  edit(project_file, [&](Json& j, const fs::path&) {
    j["layout"]["board"][name] = {std::llround(x), std::llround(y)};
  });
}

void set_memory_view(const fs::path& project_file, const std::string& view) {
  edit(project_file, [&](Json& j, const fs::path&) {
    const Json added = Json::parse(view);
    const std::string id = added.at("id").get<std::string>();
    if (!j.contains("memory_views")) j["memory_views"] = Json::array();
    for (Json& v : j["memory_views"])
      if (v.value("id", std::string()) == id) {
        v = added;
        return;
      }
    j["memory_views"].push_back(added);
  });
}

void remove_memory_view(const fs::path& project_file, const std::string& id) {
  edit(project_file, [&](Json& j, const fs::path&) {
    Json kept = Json::array();
    for (const Json& v : j.value("memory_views", Json::array()))
      if (v.value("id", std::string()) != id) kept.push_back(v);
    j["memory_views"] = std::move(kept);
  });
}

}  // namespace ahs
