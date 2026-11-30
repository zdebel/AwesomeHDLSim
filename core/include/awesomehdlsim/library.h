// Loading of module libraries.
#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "awesomehdlsim/ahs_module.h"

namespace ahs {

// One module specialization. Held by shared_ptr: the shared library stays loaded
// while any instance or other owner refers to it.
class ModuleLibrary {
 public:
  // Loads a shared library and validates its vtable. Throws Error.
  static std::shared_ptr<ModuleLibrary> load(const std::filesystem::path& path);
  // Wraps a vtable that is already in memory (built-in modules and tests).
  // The vtable must outlive the object.
  static std::shared_ptr<ModuleLibrary> adopt(const ahs_module_vtable* vtable);

  ~ModuleLibrary();
  ModuleLibrary(const ModuleLibrary&) = delete;
  ModuleLibrary& operator=(const ModuleLibrary&) = delete;

  const ahs_module_vtable& vtable() const { return *vtable_; }
  const std::string& name() const { return name_; }
  // Index of a port, or -1.
  int find_port(const std::string& name) const;

 private:
  ModuleLibrary(void* handle, const ahs_module_vtable* vtable, const std::string& origin);

  void* handle_;
  const ahs_module_vtable* vtable_;
  std::string name_;
  std::map<std::string, int> ports_;
};

// Loads each file once and hands out the same library while somebody holds it.
class LibraryCache {
 public:
  std::shared_ptr<ModuleLibrary> load(const std::filesystem::path& path);

 private:
  std::mutex mutex_;
  std::map<std::filesystem::path, std::weak_ptr<ModuleLibrary>> loaded_;
};

}  // namespace ahs
