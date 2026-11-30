#pragma once
#include <stdexcept>

namespace ahs {

// Every failure the engine reports to its user.
class Error : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

}  // namespace ahs
