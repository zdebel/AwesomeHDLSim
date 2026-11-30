// The parts of the project file (project.ahs.json) the engine needs: the top
// module and the board. The build settings are read by the compiler.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "awesomehdlsim/components.h"

namespace ahs {

struct BoardComponent {
  std::string id;
  std::string type;
  ParamTexts params;
};

// Connects bits of a source (an output of a component or of the top module) to
// bits of a destination (an input of either). An end is written "name.port", or
// with a range "name.port[7:4]" or "name.port[3]".
struct BoardWire {
  std::string from;
  std::string to;
};

struct Project {
  std::string name;
  std::string top;
  std::vector<BoardComponent> components;
  std::vector<BoardWire> wires;
  std::vector<std::string> trace;  // signal patterns to record
  std::filesystem::path directory;  // of the project file
};

// Throws Error, naming the file. Component types and parameters are checked
// when the board is built.
Project load_project(const std::filesystem::path& path);

}  // namespace ahs
