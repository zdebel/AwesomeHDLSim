// Build pipeline: Yosys/GHDL driver, ABI wrapper generator, cache. Filled in during phase 3.
#pragma once
#include <string_view>

namespace ahs {

// File extension of a loadable module library on this platform.
std::string_view module_library_extension();

}  // namespace ahs
