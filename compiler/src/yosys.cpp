// Generation of the Yosys scripts.
#include <algorithm>
#include <cctype>

#include "awesomehdlsim/error.h"
#include "internal.h"

namespace ahs::detail {

namespace {

namespace fs = std::filesystem;

bool plain_word(const std::string& s) {
  if (s.empty() || s[0] == '-') return false;
  return std::all_of(s.begin(), s.end(), [](unsigned char c) {
    return std::isalnum(c) || std::string_view("_./+-:@,=~()%").find(c) != std::string_view::npos ||
           c >= 0x80;
  });
}

// Anything that goes into a script as one argument.
const std::string& checked(const std::string& word, const std::string& what) {
  if (word.empty() || word.find_first_of(" \t\r\n;#\"") != std::string::npos)
    throw Error(what + " '" + word + "' contains characters a Yosys script cannot carry");
  return word;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return s;
}

// The VHDL analysis command up to the unit to elaborate.
std::string ghdl_command(const BuildSettings& s, ScriptPaths& paths,
                         const std::vector<const SourceFile*>& vhdl,
                         const std::vector<std::pair<std::string, std::string>>& generics) {
  std::string command = "ghdl --std=" + checked(s.vhdl_standard, "VHDL standard");
  for (const std::string& flag : s.ghdl_flags) command += " " + checked(flag, "GHDL option");
  for (const auto& [name, value] : generics)
    command += " " + checked("-g" + name + "=" + value, "generic");
  std::string library;
  for (const SourceFile* f : vhdl) {
    if (f->library != library || command.find("--work=") == std::string::npos) {
      library = f->library;
      command += " --work=" + checked(library, "VHDL library");
    }
    command += " " + paths.file(f->path);
  }
  // The unit to elaborate is looked up in the work library.
  if (library != "work") command += " --work=work";
  return command;
}

// A name in a Yosys selection: the characters of its patterns match themselves.
std::string select_literal(const std::string& name) {
  std::string out;
  for (char c : name) {
    if (std::string_view("[]*?\\").find(c) != std::string_view::npos) out += '\\';
    out += c;
  }
  return out;
}

}  // namespace

ScriptPaths::ScriptPaths(fs::path project_dir, fs::path link_dir)
    : project_dir_(std::move(project_dir)), link_dir_(std::move(link_dir)) {}

bool ScriptPaths::plain(const fs::path& path, std::string& word) const {
  // Relative to the project directory first: its own name then does not matter.
  const std::string relative = path.lexically_relative(project_dir_).generic_string();
  if (!relative.empty() && !relative.starts_with("..") && plain_word(relative)) {
    word = relative;
    return true;
  }
  if (plain_word(path.generic_string())) {
    word = path.generic_string();
    return true;
  }
  return false;
}

std::string ScriptPaths::directory(const fs::path& path) {
  std::string word;
  if (plain(path, word)) return word;
  fs::path link;
  for (const auto& [l, target] : links_)
    if (target == path) link = l;
  if (link.empty()) {
    link = link_dir_ / ("d" + std::to_string(links_.size()));
    fs::create_directories(link_dir_);
    fs::remove(link);
    fs::create_directory_symlink(path, link);
    links_.emplace(link, path);
  }
  if (!plain(link, word))
    throw Error("the cache directory " + link_dir_.string() +
                " must not contain spaces unless it lies inside the project");
  return word;
}

std::string ScriptPaths::file(const fs::path& path) {
  std::string word;
  if (plain(path, word)) return word;
  const std::string name = path.filename().string();
  if (!plain_word(name))
    throw Error("unsupported characters in the file name " + path.string());
  return directory(path.parent_path()) + "/" + name;
}

fs::path ScriptPaths::real(const fs::path& path) const {
  for (const auto& [link, target] : links_) {
    const fs::path relative = path.lexically_relative(link);
    if (!relative.empty() && *relative.begin() != "..") return (target / relative).lexically_normal();
  }
  return path;
}

std::string elaboration_script(const BuildSettings& s, ScriptPaths& paths,
                               const fs::path& out_dir, const ElaborationStubs* stubs) {
  std::vector<const SourceFile*> verilog, vhdl;
  for (const SourceFile& f : s.sources)
    (f.language == Language::Vhdl ? vhdl : verilog).push_back(&f);
  for (const SourceFile& f : s.sources)
    if (!fs::is_regular_file(f.path)) throw Error("source file not found: " + f.path.string());

  std::vector<std::string> entities;
  for (const SourceFile* f : vhdl)
    for (std::string& name : declared_entities(read_file(f->path)))
      entities.push_back(std::move(name));
  auto declared = [&](const std::string& name) -> std::string {
    for (const std::string& e : entities)
      if (lower(e) == lower(name)) return e;
    return "";
  };

  std::string script;
  auto line = [&](const std::string& text) { script += text + "\n"; };

  auto ghdl = [&](const std::vector<std::pair<std::string, std::string>>& generics) {
    return ghdl_command(s, paths, vhdl, generics);
  };

  const std::string top_entity = declared(s.top);
  const bool vhdl_top = !top_entity.empty();
  if (vhdl_top && top_entity != s.top)
    throw Error("the top entity is declared as '" + top_entity + "', the project says '" + s.top +
                "'");
  if (!vhdl_top && verilog.empty()) throw Error("no entity '" + s.top + "' in the VHDL sources");
  if (vhdl_top && !verilog.empty())
    throw Error("a VHDL top entity with Verilog sources is not supported");

  if (!verilog.empty()) line("plugin -i slang");
  if (!vhdl.empty()) line("plugin -i ghdl");

  if (vhdl_top) {
    line(ghdl(s.parameters) + " -e " + top_entity);
  } else {
    std::vector<VhdlUnit> units = s.vhdl_units;
    if (units.empty() && !vhdl.empty()) {
      for (const std::string& entity : entities) {
        // Those with generics are elaborated in the second step.
        if (stubs && std::any_of(stubs->entities.begin(), stubs->entities.end(),
                                 [&](const std::string& e) { return lower(e) == lower(entity); }))
          continue;
        for (const SourceFile* f : verilog)
          if (verilog_mentions(read_file(f->path), entity)) {
            units.push_back({entity, entity, {}});
            break;
          }
      }
    }
    // Each unit is elaborated into a design of its own and merged afterwards:
    // units sharing a VHDL submodule would otherwise collide.
    for (std::size_t i = 0; i < units.size(); ++i) {
      const std::string entity = declared(units[i].entity);
      if (entity.empty())
        throw Error("vhdl_units: no entity '" + units[i].entity + "' in the VHDL sources");
      line(ghdl(units[i].generics) + " -e " + entity);
      if (units[i].name != entity)
        line("rename " + entity + " " + checked(units[i].name, "unit name"));
      line("design -stash ahs_vhdl" + std::to_string(i));
    }
    for (std::size_t i = 0; i < units.size(); ++i)
      line("design -copy-from ahs_vhdl" + std::to_string(i) + " *");

    // Registers on both edges are rewritten afterwards, see dual_edge.cpp.
    std::string slang = "read_slang --keep-hierarchy --allow-dual-edge-ff --diag-column-unit byte "
                        "--error-limit 1000 --diag-json " +
                        paths.file(out_dir / "slang.json") + " --top " + checked(s.top, "top");
    for (const std::string& flag : s.slang_flags) slang += " " + checked(flag, "slang option");
    for (const fs::path& dir : s.include_dirs) slang += " -I " + paths.directory(dir);
    for (const auto& [name, value] : s.defines)
      slang += " -D " + checked(name + "=" + value, "define");
    for (const auto& [name, value] : s.parameters)
      slang += " -G " + checked(name + "=" + value, "parameter");
    for (const SourceFile* f : verilog) slang += " " + paths.file(f->path);
    if (stubs) slang += " " + paths.file(stubs->file);
    line(slang);
  }
  line("hierarchy -check -top " + checked(s.top, "top"));
  line("proc");
  line("tribuf");  // `en ? v : 'z` becomes a tri-state buffer: see tristate.cpp
  line("write_rtlil " + paths.file(out_dir / (stubs ? "elab_stub.il" : "elab.il")));
  line("write_json " + paths.file(out_dir / (stubs ? "netlist_stub.json" : "netlist_full.json")));
  return script;
}

std::string specialization_units_script(const BuildSettings& s, ScriptPaths& paths,
                                        const fs::path& out_dir,
                                        const std::vector<VhdlSpecialization>& specializations,
                                        const std::vector<VhdlEntity>& entities,
                                        std::size_t index) {
  std::vector<const SourceFile*> vhdl;
  for (const SourceFile& f : s.sources)
    if (f.language == Language::Vhdl) vhdl.push_back(&f);
  std::string script;
  auto line = [&](const std::string& text) { script += text + "\n"; };

  // GHDL keeps the generics it was given for the commands that follow in the same process,
  // so every entity has a process of its own; those of one entity set the same generics.
  line("plugin -i ghdl");
  for (std::size_t i = 0; i < specializations.size(); ++i) {
    const VhdlSpecialization& spec = specializations[i];
    line(ghdl_command(s, paths, vhdl, spec.generics) + " -e " + checked(spec.entity, "entity"));
    line("rename " + spec.entity + " " + checked(spec.unit, "unit name"));
    // The ports are named as the Verilog instances write them.
    for (const VhdlEntity& e : entities)
      if (e.name == spec.entity)
        for (const VhdlPort& p : e.ports)
          if (p.name != p.declared)
            line("cd " + spec.unit + "\nrename " + checked(p.declared, "port name") + " " +
                 checked(p.name, "port name") + "\ncd ..");
    line("design -stash ahs_spec" + std::to_string(i));
  }
  for (std::size_t i = 0; i < specializations.size(); ++i)
    line("design -copy-from ahs_spec" + std::to_string(i) + " *");
  line("write_rtlil " + paths.file(out_dir / ("spec_" + std::to_string(index) + ".il")));
  return script;
}

std::string specialization_script(const BuildSettings& s, ScriptPaths& paths,
                                  const fs::path& out_dir,
                                  const std::vector<VhdlSpecialization>& specializations,
                                  std::size_t unit_files) {
  std::string script;
  auto line = [&](const std::string& text) { script += text + "\n"; };
  line("read_rtlil " + paths.file(out_dir / "elab_stub.il"));
  // Submodules that several entities share are the same in every file.
  for (std::size_t i = 0; i < unit_files; ++i)
    line("read_rtlil -overwrite " + paths.file(out_dir / ("spec_" + std::to_string(i) + ".il")));
  // Every instance of a stub becomes an instance of its unit, without the parameters
  // the stub had and the unit has not.
  for (const VhdlSpecialization& spec : specializations) {
    std::string cells;
    for (const auto& [module, cell] : spec.cells)
      cells += " " + checked(module, "module name") + "/c:" +
               checked(select_literal(cell), "instance name");
    line("chtype -set " + spec.unit + cells);
    for (const auto& [name, value] : spec.generics)
      line("setparam -unset " + checked(name, "generic name") + cells);
  }
  line("hierarchy -check -top " + checked(s.top, "top"));
  line("tribuf");
  line("write_rtlil " + paths.file(out_dir / "elab.il"));
  line("write_json " + paths.file(out_dir / "netlist_full.json"));
  return script;
}

std::vector<VhdlEntity> parametric_vhdl_entities(const BuildSettings& s) {
  // Units named in the project are the user's business.
  if (!s.vhdl_units.empty()) return {};
  std::vector<std::string> verilog, vhdl_texts;
  for (const SourceFile& f : s.sources) {
    if (!fs::is_regular_file(f.path)) continue;
    if (f.language == Language::Vhdl)
      vhdl_texts.push_back(read_file(f.path));
    else
      verilog.push_back(read_file(f.path));
  }
  VhdlConstants constants;
  for (const std::string& text : vhdl_texts) collect_vhdl_constants(text, constants);
  std::vector<VhdlEntity> result;
  for (const std::string& text : vhdl_texts) {
    for (const std::string& name : declared_entities(text)) {
      const bool used = std::any_of(verilog.begin(), verilog.end(), [&](const std::string& v) {
        return verilog_mentions(v, name);
      });
      if (!used) continue;
      std::optional<VhdlEntity> entity = parse_vhdl_generics(text, name, constants);
      if (!entity) continue;
      const bool undefaulted = std::any_of(
          entity->generics.begin(), entity->generics.end(),
          [&](const VhdlGeneric& g) { return !entity->has_default(g); });
      const bool overridden = std::any_of(verilog.begin(), verilog.end(), [&](const std::string& v) {
        return verilog_overrides_parameters(v, name);
      });
      // Verilog may spell the names differently: VHDL does not tell the cases apart.
      ConnectionNames names;
      for (const std::string& v : verilog) {
        const ConnectionNames found = verilog_connection_names(v, name);
        names.positional = names.positional || found.positional;
        for (const auto& [lowered, spelling] : found.ports) names.ports.emplace(lowered, spelling);
        for (const auto& [lowered, spelling] : found.parameters)
          names.parameters.emplace(lowered, spelling);
      }
      // With defaults only, no parameters in the instances and the ports spelled as declared,
      // one elaboration will do.
      std::set<std::string> connected;
      for (const auto& [lowered, spelling] : names.ports) connected.insert(lowered);
      // GHDL does not keep the order of the ports, which a positional connection depends on.
      bool needed = undefaulted || overridden || names.positional;
      if (!needed) {
        try {
          VhdlEntity probe = *entity;
          parse_vhdl_ports(text, probe, constants, connected);
          for (const VhdlPort& p : probe.ports) {
            const auto it = names.ports.find(lower(p.declared));
            if (it != names.ports.end() && it->second != p.declared) needed = true;
          }
        } catch (const Error&) {
          // an interface this cannot describe, and nothing asks for it
        }
      }
      if (!needed) continue;
      parse_vhdl_ports(text, *entity, constants, connected);
      use_verilog_spelling(*entity, names);
      result.push_back(std::move(*entity));
    }
  }
  return result;
}

std::string module_script(const std::string& elaborated, const std::vector<ModuleJob>& jobs) {
  std::string script;
  auto line = [&](const std::string& text) { script += text + "\n"; };
  line("read_rtlil " + elaborated);
  line("design -save ahs_elaborated");
  for (const ModuleJob& job : jobs) {
    line("log AHS module " + job.module);
    line("design -load ahs_elaborated");
    // Fixed names make equal modules produce equal code.
    if (job.module != "ahs_top") line("rename " + job.module + " ahs_top");
    if (job.fused) {
      line("setattr -mod -unset keep_hierarchy *");
      line("setattr -unset keep_hierarchy */*");
      line("flatten ahs_top");
    }
    for (std::size_t i = 0; i < job.child_modules.size(); ++i) {
      const std::string alias = "ahs_c" + std::to_string(i);
      line("rename " + job.child_modules[i] + " " + alias);
      line("chtype -map " + job.child_modules[i] + " " + alias);
    }
    // Turn the child instances into ports of this module.
    if (!job.child_modules.empty()) line("expose -evert ahs_top/t:ahs_c*");
    line("hierarchy -top ahs_top");
    line("setattr -mod -unset src *");
    line("setattr -unset src */*");
    // A memory nobody in the design reads would be removed, though the memory
    // viewer reads it.
    line("memory_collect");  // one cell per memory, which can then be kept
    line("setattr -set keep 1 t:$mem_v2");
    line("opt_clean");
    line("rename -enumerate");
    line("write_json " + job.directory + "/ports.json");
    line("write_cxxrtl -header " + job.directory + "/module.cc");
  }
  return script;
}

}  // namespace ahs::detail
