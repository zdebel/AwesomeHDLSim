// Internal helper: read a JSON file with errors that name it.
#pragma once
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "awesomehdlsim/error.h"

namespace ahs {

// Comments are allowed, as in the examples of the project file format.
inline nlohmann::json read_json_file(const std::filesystem::path& path) {
  std::ifstream in(path);
  if (!in) throw Error("cannot open " + path.string());
  try {
    return nlohmann::json::parse(in, nullptr, true, /*ignore_comments=*/true);
  } catch (const nlohmann::json::exception& e) {
    throw Error(path.string() + ": " + e.what());
  }
}

}  // namespace ahs
