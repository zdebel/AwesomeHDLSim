// Editing a project file, for the GUI. Unlike the loaders of the engine and the
// compiler, reading is lenient, so that an incomplete project can be opened and
// completed. Writing keeps unknown keys and their order but drops comments.
#pragma once
#include <filesystem>
#include <string>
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

}  // namespace ahs
