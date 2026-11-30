// A compiled design: the hierarchy from the Yosys netlist and the module
// library behind every module in it.
//
// The design manifest is a JSON file; paths in it are relative to its directory:
//   { "netlist": "netlist.json",
//     "libraries": { "<module name in the netlist>": "modules/counter_w4.so" } }
//
// The netlist is the unflattened `write_json` output. A parent library exposes
// the connections of each child instance as ports named "<instance>.<port>".
#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "awesomehdlsim/library.h"
#include "awesomehdlsim/simulator.h"

namespace ahs {

struct DesignModule {
  struct Child {
    std::string instance;
    std::string module;
  };
  std::vector<Child> children;
  std::filesystem::path library;
};

struct Design {
  std::string top;
  std::map<std::string, DesignModule> modules;
};

// Throws Error if the files are unreadable or inconsistent.
Design load_design(const std::filesystem::path& manifest);

// Creates every instance of the design and connects the hierarchy. The root
// instance path is the name of the top module. Returns the root instance.
InstanceId elaborate(Simulator& simulator, const Design& design, LibraryCache& libraries);

}  // namespace ahs
