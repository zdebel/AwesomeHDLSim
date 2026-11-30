// Simulation engine: module loader, nets, scheduler. Filled in during phase 2.
#pragma once
#include <cstdint>

namespace ahs {

// Module ABI version this build of the engine understands.
std::uint32_t supported_abi_version();

}  // namespace ahs
