// Editing a project file, for the GUI. Unlike the loaders of the engine and the
// compiler, reading is lenient, so that an incomplete project can be opened and
// completed. Writing keeps unknown keys and their order but drops comments.
#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ahs {

struct ProjectOverview {
  std::string top;
  std::vector<std::filesystem::path> sources;  // absolute
  struct Component {
    std::string id;
    std::string type;
    std::vector<std::pair<std::string, std::string>> params;
  };
  std::vector<Component> components;
  std::vector<std::pair<std::string, std::string>> wires;  // from, to
  // Where blocks of the board were put, by component id or top module name.
  std::map<std::string, std::pair<double, double>> positions;
  // The saved memory views, each as the JSON text of one.
  std::vector<std::string> memory_views;
};

// All functions throw Error if the file cannot be read, parsed or written.
ProjectOverview read_project_overview(const std::filesystem::path& project_file);

// A new project without sources.
void create_project(const std::filesystem::path& project_file);

// Adds the files that are not listed yet; paths are stored relative to the
// project directory.
void add_project_sources(const std::filesystem::path& project_file,
                         const std::vector<std::filesystem::path>& files);
void remove_project_source(const std::filesystem::path& project_file,
                           const std::filesystem::path& file);
void set_project_top(const std::filesystem::path& project_file, const std::string& top);

// --- The board. Parameter values are texts; numbers and booleans are written as
// such. ---

void add_board_component(const std::filesystem::path& project_file, const std::string& id,
                         const std::string& type,
                         const std::vector<std::pair<std::string, std::string>>& params);
// Removes the component, its wires and its position.
void remove_board_component(const std::filesystem::path& project_file, const std::string& id);
void set_board_parameter(const std::filesystem::path& project_file, const std::string& id,
                         const std::string& name, const std::string& value);
void add_board_wire(const std::filesystem::path& project_file, const std::string& from,
                    const std::string& to);
void remove_board_wire(const std::filesystem::path& project_file, const std::string& from,
                       const std::string& to);
void set_board_position(const std::filesystem::path& project_file, const std::string& name,
                        double x, double y);

// --- Memory views. A view is a JSON object with an "id". ---

// Adds the view, or replaces the one with the same id.
void set_memory_view(const std::filesystem::path& project_file, const std::string& view);
void remove_memory_view(const std::filesystem::path& project_file, const std::string& id);

}  // namespace ahs
