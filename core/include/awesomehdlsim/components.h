// The component plugins available to boards.
#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "awesomehdlsim/component.h"

namespace ahs {

// Parameter values as written in a project file: name -> text.
using ParamTexts = std::map<std::string, std::string>;

class ComponentRegistry {
 public:
  ComponentRegistry() = default;
  ComponentRegistry(const ComponentRegistry&) = delete;
  ComponentRegistry& operator=(const ComponentRegistry&) = delete;
  // The plugins stay loaded as long as the registry lives.
  ~ComponentRegistry();

  // AHS_COMPONENT_DIR, or where the build put the built-in components.
  static std::filesystem::path default_directory();
  // A registry with the plugins of the default directory. Throws Error.
  static std::shared_ptr<const ComponentRegistry> load_default();

  // Loads every "ahs_comp_*" library of a directory. Throws Error.
  void load_directory(const std::filesystem::path& directory);
  // A type already in memory (tests). It must outlive the registry.
  void add(const ComponentType* type);

  const ComponentType* find(const std::string& type) const;
  std::vector<const ComponentType*> types() const;  // ordered by name

  // Values of all parameters of a type, from texts and defaults. Throws Error for
  // unknown names, missing required values and values out of range.
  static ParamValues parse(const ComponentType& type, const ParamTexts& texts);

 private:
  std::map<std::string, const ComponentType*> types_;
  std::vector<void*> handles_;
};

}  // namespace ahs
