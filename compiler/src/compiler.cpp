#include "awesomehdlsim/compiler.h"

namespace ahs {

std::string_view module_library_extension() {
#if defined(_WIN32)
  return ".dll";
#else
  return ".so";
#endif
}

}  // namespace ahs
