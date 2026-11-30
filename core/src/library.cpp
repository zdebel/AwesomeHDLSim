#include "awesomehdlsim/library.h"

#include <dlfcn.h>

#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

void check_vtable(const ahs_module_vtable* vt, const std::string& origin) {
  if (!vt) throw Error(origin + ": ahs_get_module returned null");
  // The version is the first member; nothing else may be read before it matches.
  if (vt->abi_version != AHS_ABI_VERSION)
    throw Error(origin + ": module ABI version " + std::to_string(vt->abi_version) +
                ", this engine needs " + std::to_string(AHS_ABI_VERSION));
  if (!vt->module_name || !vt->param_signature || (vt->n_ports && !vt->ports) || !vt->create ||
      !vt->destroy || !vt->eval || !vt->commit || !vt->port_ptr || !vt->enum_debug ||
      !vt->reset || !vt->refresh_debug || !vt->set_message_handler)
    throw Error(origin + ": incomplete module vtable");
  for (uint32_t i = 0; i < vt->n_ports; ++i)
    if (!vt->ports[i].name || vt->ports[i].width == 0)
      throw Error(origin + ": invalid description of port " + std::to_string(i));
}

}  // namespace

ModuleLibrary::ModuleLibrary(void* handle, const ahs_module_vtable* vtable,
                             const std::string& origin)
    : handle_(handle), vtable_(vtable) {
  check_vtable(vtable, origin);
  name_ = vtable->module_name;
  for (uint32_t i = 0; i < vtable->n_ports; ++i)
    if (!ports_.emplace(vtable->ports[i].name, static_cast<int>(i)).second)
      throw Error(origin + ": duplicate port " + vtable->ports[i].name);
}

ModuleLibrary::~ModuleLibrary() {
  if (handle_) dlclose(handle_);
}

std::shared_ptr<ModuleLibrary> ModuleLibrary::load(const std::filesystem::path& path) {
  // A path without a slash would make dlopen search the system directories.
  const std::string file = std::filesystem::absolute(path).string();
  void* handle = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!handle) throw Error(std::string("cannot load module library: ") + dlerror());
  try {
    auto get = reinterpret_cast<decltype(&ahs_get_module)>(dlsym(handle, "ahs_get_module"));
    if (!get) throw Error(file + ": not a module library (ahs_get_module not found)");
    return std::shared_ptr<ModuleLibrary>(new ModuleLibrary(handle, get(), file));
  } catch (...) {
    dlclose(handle);
    throw;
  }
}

std::shared_ptr<ModuleLibrary> ModuleLibrary::adopt(const ahs_module_vtable* vtable) {
  return std::shared_ptr<ModuleLibrary>(new ModuleLibrary(nullptr, vtable, "built-in module"));
}

int ModuleLibrary::find_port(const std::string& name) const {
  const auto it = ports_.find(name);
  return it == ports_.end() ? -1 : it->second;
}

std::shared_ptr<ModuleLibrary> LibraryCache::load(const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::path key = std::filesystem::canonical(path, ec);
  if (ec) throw Error("module library not found: " + path.string());
  const std::lock_guard lock(mutex_);
  if (auto library = loaded_[key].lock()) return library;
  auto library = ModuleLibrary::load(key);
  loaded_[key] = library;
  return library;
}

}  // namespace ahs
