#include "awesomehdlsim/components.h"

#include <dlfcn.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/time.h"

namespace ahs {

namespace {

namespace fs = std::filesystem;

ParamValues::Value parse_value(const ParamDesc& p, const std::string& text) {
  const char* end = text.data() + text.size();
  auto in_range = [&](double v) {
    if (p.minimum < p.maximum && !(v >= p.minimum && v <= p.maximum))
      throw Error(p.name + " must be between " + std::to_string(p.minimum).substr(0, 8) +
                  " and " + std::to_string(p.maximum).substr(0, 8));
  };
  switch (p.type) {
    case ParamType::Boolean:
      if (text == "true" || text == "1") return true;
      if (text == "false" || text == "0") return false;
      throw Error(p.name + " must be true or false");
    case ParamType::Integer: {
      std::int64_t v = 0;
      const auto [rest, error] = std::from_chars(text.data(), end, v);
      if (error != std::errc() || rest != end) throw Error(p.name + " must be a whole number");
      in_range(static_cast<double>(v));
      return v;
    }
    case ParamType::Real: {
      double v = 0;
      const auto [rest, error] = std::from_chars(text.data(), end, v);
      if (error != std::errc() || rest != end || !std::isfinite(v))
        throw Error(p.name + " must be a number");
      in_range(v);
      return v;
    }
    case ParamType::Time:
      return std::int64_t{parse_time(text)};
    case ParamType::Choice:
      if (std::find(p.choices.begin(), p.choices.end(), text) == p.choices.end()) {
        std::string all;
        for (const std::string& c : p.choices) all += (all.empty() ? "" : ", ") + c;
        throw Error(p.name + " must be one of: " + all);
      }
      return text;
    case ParamType::Text:
      return text;
  }
  throw Error(p.name + ": unknown parameter type");
}

}  // namespace

ComponentRegistry::~ComponentRegistry() {
  types_.clear();
  for (void* handle : handles_) dlclose(handle);
}

fs::path ComponentRegistry::default_directory() {
  const char* chosen = std::getenv("AHS_COMPONENT_DIR");
  return chosen && *chosen ? fs::path(chosen) : fs::path(AHS_COMPONENT_DIR);
}

std::shared_ptr<const ComponentRegistry> ComponentRegistry::load_default() {
  auto registry = std::make_shared<ComponentRegistry>();
  registry->load_directory(default_directory());
  return registry;
}

void ComponentRegistry::load_directory(const fs::path& directory) {
  std::error_code error;
  std::vector<fs::path> files;
  for (const fs::directory_entry& entry : fs::directory_iterator(directory, error)) {
    const std::string name = entry.path().filename().string();
    if (name.starts_with("ahs_comp_") && entry.path().extension() == ".so")
      files.push_back(fs::absolute(entry.path()));
  }
  if (error) throw Error("cannot read the component directory " + directory.string());
  std::sort(files.begin(), files.end());
  for (const fs::path& file : files) {
    void* handle = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) throw Error(std::string("cannot load component: ") + dlerror());
    handles_.push_back(handle);
    auto get = reinterpret_cast<decltype(&ahs_get_component_plugin)>(
        dlsym(handle, "ahs_get_component_plugin"));
    if (!get) throw Error(file.string() + ": not a component (no plugin symbol)");
    const ComponentType* type = get();
    if (!type || type->api_version != kComponentApiVersion)
      throw Error(file.string() + ": built for another version of the component interface");
    add(type);
  }
}

void ComponentRegistry::add(const ComponentType* type) {
  if (!type->type || !type->title || !type->ports || !type->create || !type->destroy)
    throw Error("incomplete component type");
  if (!types_.emplace(type->type, type).second)
    throw Error(std::string("two components of the type ") + type->type);
}

const ComponentType* ComponentRegistry::find(const std::string& type) const {
  const auto it = types_.find(type);
  return it == types_.end() ? nullptr : it->second;
}

std::vector<const ComponentType*> ComponentRegistry::types() const {
  std::vector<const ComponentType*> result;
  for (const auto& entry : types_) result.push_back(entry.second);
  return result;
}

ParamValues ComponentRegistry::parse(const ComponentType& type, const ParamTexts& texts) {
  for (const auto& [name, text] : texts)
    if (std::none_of(type.params.begin(), type.params.end(),
                     [&n = name](const ParamDesc& p) { return p.name == n; }))
      throw Error("unknown parameter '" + name + "'");
  ParamValues values;
  for (const ParamDesc& p : type.params) {
    const auto given = texts.find(p.name);
    if (given == texts.end() && p.required) throw Error("missing parameter '" + p.name + "'");
    values.set(p.name, parse_value(p, given == texts.end() ? p.fallback : given->second));
  }
  return values;
}

}  // namespace ahs
