// The parts of the project file (project.ahs.json) the engine needs: the top
// module and the board. The build settings are read by the compiler.
#pragma once
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

#include "awesomehdlsim/simulator.h"
#include "awesomehdlsim/sources.h"

namespace ahs {

struct BoardComponent {
  std::string id;
  std::variant<ClockParams, ResetParams> params;
};

struct BoardWire {
  std::string from;  // "<component id>.out"
  std::string to;    // "<top module>.<input port>"
};

struct Project {
  std::string name;
  std::string top;
  std::vector<BoardComponent> components;
  std::vector<BoardWire> wires;
  std::vector<std::string> trace;  // signal patterns to record
};

// Throws Error, naming the file, on anything it cannot honour.
Project load_project(const std::filesystem::path& path);

// Creates the board of the project around an elaborated design and starts its
// components. Returns the paths of top-level inputs left unconnected.
std::vector<std::string> build_board(Simulator& simulator, const Project& project,
                                     InstanceId root);

}  // namespace ahs
