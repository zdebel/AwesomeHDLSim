#include <cstdio>

#include "awesomehdlsim/core.h"

int main() {
  std::fprintf(stderr,
               "ahs-run (module ABI %u): headless simulation is not implemented yet.\n",
               static_cast<unsigned>(ahs::supported_abi_version()));
  return 2;
}
