#include <algorithm>
#include <cctype>

#include "awesomehdlsim/compiler.h"
#include "awesomehdlsim/error.h"
#include "json_file.h"

namespace ahs {

namespace {

namespace fs = std::filesystem;

Language language_of(const nlohmann::json& source, const fs::path& path) {
  if (source.contains("lang")) {
    const std::string lang = source.at("lang").get<std::string>();
    if (lang == "sv") return Language::SystemVerilog;
    if (lang == "verilog") return Language::Verilog;
    if (lang == "vhdl") return Language::Vhdl;
    throw Error("unknown language '" + lang + "' (sv, verilog or vhdl)");
  }
  std::string extension = path.extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  if (extension == ".sv") return Language::SystemVerilog;
  if (extension == ".v") return Language::Verilog;
  if (extension == ".vhd" || extension == ".vhdl") return Language::Vhdl;
  throw Error(path.string() + ": unknown file type, add \"lang\"");
}

// Values of defines and parameters, written as JSON strings, numbers or booleans.
std::vector<std::pair<std::string, std::string>> name_values(const nlohmann::json& object) {
  std::vector<std::pair<std::string, std::string>> result;
  for (const auto& [name, value] : object.items()) {
    std::string text;
    if (value.is_string())
      text = value.get<std::string>();
    else if (value.is_boolean())
      text = value.get<bool>() ? "1" : "0";
    else if (value.is_number_integer())
      text = value.dump();
    else
      throw Error("value of '" + name + "' must be a string, integer or boolean");
    result.emplace_back(name, text);
  }
  return result;
}

}  // namespace

BuildSettings load_build_settings(const fs::path& project_file) {
  const nlohmann::json j = read_json_file(project_file);
  BuildSettings s;
  s.project_dir = fs::absolute(project_file).parent_path().lexically_normal();
  auto resolve = [&](const std::string& p) { return (s.project_dir / p).lexically_normal(); };
  try {
    s.top = j.at("top").get<std::string>();
    for (const auto& source : j.value("sources", nlohmann::json::array())) {
      SourceFile file;
      file.path = resolve(source.at("path").get<std::string>());
      file.language = language_of(source, file.path);
      file.library = source.value("library", file.library);
      if (file.language == Language::Vhdl && source.contains("std")) {
        const std::string standard = source.at("std").get<std::string>();
        const bool seen = std::any_of(s.sources.begin(), s.sources.end(), [](const auto& f) {
          return f.language == Language::Vhdl;
        });
        if (seen && standard != s.vhdl_standard)
          throw Error("all VHDL sources must use the same \"std\"");
        s.vhdl_standard = standard;
      }
      s.sources.push_back(std::move(file));
    }
    if (s.sources.empty()) throw Error("the project has no \"sources\"");
    for (const auto& d : j.value("include_dirs", std::vector<std::string>{}))
      s.include_dirs.push_back(resolve(d));
    s.defines = name_values(j.value("defines", nlohmann::json::object()));
    s.parameters = name_values(j.value("parameters", nlohmann::json::object()));
    s.fused = j.value("fused", std::vector<std::string>{});
    s.ghdl_flags = j.value("ghdl_flags", std::vector<std::string>{});
    s.slang_flags = j.value("slang_flags", std::vector<std::string>{});
    for (const auto* flags : {&s.ghdl_flags, &s.slang_flags})
      for (const std::string& flag : *flags)
        if (flag.empty()) throw Error("\"ghdl_flags\" and \"slang_flags\" must not hold empty words");
    for (const auto& u : j.value("vhdl_units", nlohmann::json::array())) {
      VhdlUnit unit;
      unit.entity = u.at("entity").get<std::string>();
      unit.name = u.value("name", unit.entity);
      unit.generics = name_values(u.value("generics", nlohmann::json::object()));
      s.vhdl_units.push_back(std::move(unit));
    }
    for (const auto& d : j.value("dependencies", std::vector<std::string>{}))
      s.dependencies.push_back(resolve(d));
  } catch (const nlohmann::json::exception& e) {
    throw Error(project_file.string() + ": " + e.what());
  } catch (const Error& e) {
    throw Error(project_file.string() + ": " + e.what());
  }
  return s;
}

}  // namespace ahs
