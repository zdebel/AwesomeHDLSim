// The simulation side of a component (a simulated peripheral). A component is a
// shared library exporting ahs_get_component_plugin(). It is built with the same
// compiler as the application: this interface is C++.
//
// All calls into a component come from the simulation thread. A component throws
// std::exception for parameters it cannot work with.
#pragma once
#include <cstddef>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include "awesomehdlsim/ahs_module.h"  // AHS_EXPORT
#include "awesomehdlsim/sim_types.h"
#include "awesomehdlsim/value.h"

namespace ahs {

inline constexpr std::uint32_t kComponentApiVersion = 2;

struct ComponentPort {
  std::string name;
  bool output = false;  // driven by the component
  std::uint32_t width = 1;
};

// --- Parameters --------------------------------------------------------------

enum class ParamType { Boolean, Integer, Real, Time, Choice, Text };

// Describes one parameter; the application validates values against it and
// builds the property editor from it.
struct ParamDesc {
  std::string name;
  std::string label;
  ParamType type = ParamType::Text;
  std::string fallback;  // the default, written as in a project file
  bool required = false;
  double minimum = 0, maximum = 0;  // of Integer and Real, if minimum < maximum
  std::vector<std::string> choices;
};

// Parsed values of all parameters of a component.
class ParamValues {
 public:
  using Value = std::variant<bool, std::int64_t, double, std::string>;

  void set(const std::string& name, Value value) { values_[name] = std::move(value); }

  bool boolean(const std::string& name) const { return get<bool>(name); }
  std::int64_t integer(const std::string& name) const { return get<std::int64_t>(name); }
  double real(const std::string& name) const { return get<double>(name); }
  // A Time parameter, in femtoseconds.
  Time time(const std::string& name) const { return get<std::int64_t>(name); }
  // Of a Choice or Text parameter.
  const std::string& text(const std::string& name) const {
    return std::get<std::string>(values_.at(name));
  }

 private:
  template <class T>
  T get(const std::string& name) const {
    return std::get<T>(values_.at(name));
  }
  std::map<std::string, Value> values_;
};

// --- Behaviour ---------------------------------------------------------------

// A memory inside the design.
struct MemoryShape {
  std::uint32_t width = 0;
  std::uint32_t depth = 0;
};

// What the simulation offers a component. Ports are numbered as the component
// type describes them.
class ComponentContext {
 public:
  virtual Time now() const = 0;
  // Runs the action at time `when`, which must not lie in the past.
  virtual void schedule(Time when, EventKind kind, std::function<void()> action) = 0;
  // Drives an output. Only from start(), command() and scheduled actions.
  virtual void set_output(std::size_t port, const Value& value) = 0;
  // The present value of an input.
  virtual const Value& input(std::size_t port) const = 0;
  // The span of simulated time a viewer currently perceives as one moment:
  // faster signals look blended. Zero while the simulation stands still.
  virtual Time visual_window() const = 0;
  // A file named in the project, relative to the project's directory.
  virtual std::string resolve_path(const std::string& file) const = 0;
  // A memory of the design by its hierarchical path. Throws if there is none.
  virtual MemoryShape memory(const std::string& path) const = 0;
  // Replaces the contents of a memory: depth words of (width + 31) / 32 chunks.
  // From start(), command() and scheduled actions.
  virtual void write_memory(const std::string& path,
                            const std::vector<std::uint32_t>& chunks) = 0;
  // Text for the user, such as what a terminal receives.
  virtual void output_text(const std::string& text) = 0;

 protected:
  ~ComponentContext() = default;
};

// An action of the user, such as pressing a button.
struct ComponentCommand {
  std::string name;
  double value = 0;
  std::string text = {};
};

// What a component shows: numbers whose meaning it shares with its view.
using ComponentState = std::vector<double>;

// A picture a component produces, such as the screen of a video decoder.
struct ComponentFrame {
  std::uint64_t serial = 0;  // differs from picture to picture
  std::uint32_t width = 0, height = 0;
  std::vector<std::uint32_t> pixels;  // 0xAARRGGBB, row by row
};

class Component {
 public:
  virtual ~Component() = default;
  // The context outlives the component.
  virtual void start(ComponentContext& context) = 0;
  // An input has a new value, at the end of a time step.
  virtual void input_changed(std::size_t /*port*/) {}
  virtual void command(const ComponentCommand& /*command*/) {}
  virtual void snapshot(ComponentState& /*state*/) {}
  // The latest complete picture, or null. Read right after snapshot().
  virtual const ComponentFrame* frame() const { return nullptr; }
};

// --- The plugin --------------------------------------------------------------

struct ComponentType {
  std::uint32_t api_version;
  const char* type;   // as in project files, e.g. "led_bar"
  const char* title;  // for the palette
  std::vector<ParamDesc> params;
  std::vector<ComponentPort> (*ports)(const ParamValues& params);
  Component* (*create)(const ParamValues& params);
  void (*destroy)(Component* component);
};

// Creates and destroys a component class inside the plugin.
template <class T>
struct ComponentFactory {
  static Component* create(const ParamValues& params) { return new T(params); }
  static void destroy(Component* component) { delete component; }
};

}  // namespace ahs

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void);
