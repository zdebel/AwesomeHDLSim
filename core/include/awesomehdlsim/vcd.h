// Value Change Dump output.
#pragma once
#include <ostream>
#include <string>
#include <vector>

#include "awesomehdlsim/simulator.h"

namespace ahs {

// Writes a VCD with a timescale of 1 fs. Declare all variables, then call
// sample() with non-decreasing times. The output depends only on the calls.
class VcdWriter {
 public:
  explicit VcdWriter(std::ostream& out) : out_(out) {}

  // `path` is split at dots into scopes. Returns the variable index.
  std::size_t add(const std::string& path, std::uint32_t width);
  // Records the values of all variables, in the order of their indices. Only
  // changes are written.
  void sample(Time time, const std::vector<Value>& values);
  // Marks the end of the recorded interval.
  void finish(Time end);

 private:
  struct Variable {
    std::string path;
    std::uint32_t width;
    std::string code;
    Value last;
  };
  void write_header();
  void write_value(const Variable& v);

  std::ostream& out_;
  std::vector<Variable> variables_;
  bool started_ = false;
  Time written_ = 0;
};

// Records selected signals of a simulator after every time step.
class Tracer {
 public:
  // Patterns match whole signal paths; '*' stands for any characters and '?' for
  // one. Throws Error if a pattern matches nothing. The tracer must outlive all
  // further runs of the simulator, and be attached before the first run.
  Tracer(Simulator& simulator, std::ostream& out, const std::vector<std::string>& patterns);
  void finish();

  const std::vector<Signal>& signals() const { return signals_; }

 private:
  void sample(Time time);

  Simulator& simulator_;
  VcdWriter writer_;
  std::vector<Signal> signals_;
  std::vector<InstanceId> to_refresh_;
};

bool matches_pattern(const std::string& pattern, const std::string& text);

}  // namespace ahs
