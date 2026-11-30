// A mechanical contact driving a 1-bit output, with bounce: after a change the
// output flickers for a while before it stays at the new level.
#pragma once
#include <algorithm>
#include <random>
#include <vector>

#include "awesomehdlsim/component.h"

namespace ahs {

class Contact : public Component {
 public:
  explicit Contact(const ParamValues& p)
      : bounce_(p.time("bounce")), active_low_(p.boolean("active_low")) {
    if (bounce_ < 0) throw std::invalid_argument("bounce time must not be negative");
  }

  void start(ComponentContext& context) override {
    context_ = &context;
    drive(closed_);
  }

  // State: whether the contact is closed.
  void snapshot(ComponentState& state) override { state = {closed_ ? 1.0 : 0.0}; }

 protected:
  bool closed() const { return closed_; }

  void set_closed(bool closed) {
    if (closed == closed_) return;
    closed_ = closed;
    const std::uint64_t change = ++change_;  // cancels earlier bouncing
    if (bounce_ == 0) {
      drive(closed);
      return;
    }
    // The first touch, then a few pairs of flickers, ending at the new level.
    drive(closed);
    const Time now = context_->now();
    std::uniform_int_distribution<Time> within(1, bounce_);
    std::uniform_int_distribution<int> pairs(2, 5);
    std::vector<Time> flips(2 * static_cast<std::size_t>(pairs(random_)));
    for (Time& t : flips) t = now + within(random_);
    std::sort(flips.begin(), flips.end());
    for (std::size_t i = 0; i < flips.size(); ++i) {
      const bool level = i % 2 == 0 ? !closed : closed;
      context_->schedule(flips[i], EventKind::Data, [this, change, level] {
        if (change == change_) drive(level);
      });
    }
  }

 private:
  void drive(bool closed) { context_->set_output(0, Value(1, closed != active_low_)); }

  const Time bounce_;
  const bool active_low_;
  ComponentContext* context_ = nullptr;
  bool closed_ = false;
  std::uint64_t change_ = 0;
  std::mt19937 random_{12345};  // the same bounces in every run
};

inline std::vector<ParamDesc> contact_params() {
  return {{"active_low", "Active low", ParamType::Boolean, "false", false, 0, 0, {}},
          {"bounce", "Bounce time", ParamType::Time, "0s", false, 0, 0, {}},
          {"key", "Keyboard key", ParamType::Text, "", false, 0, 0, {}}};
}

inline std::vector<ComponentPort> contact_ports(const ParamValues&) { return {{"out", true, 1}}; }

}  // namespace ahs
