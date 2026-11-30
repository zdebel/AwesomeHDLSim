// A matrix of LEDs, scanned by rows: an LED is lit while its row and its column
// are both active. Persistence keeps a multiplexed picture visible.
#include <algorithm>
#include <cmath>

#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

class Matrix final : public Component {
 public:
  explicit Matrix(const ParamValues& p)
      : rows_(static_cast<std::size_t>(p.integer("rows"))),
        cols_(static_cast<std::size_t>(p.integer("cols"))),
        row_low_(p.boolean("row_active_low")),
        col_low_(p.boolean("col_active_low")),
        persistence_(p.time("persistence")),
        lit_(rows_ * cols_, false),
        seen_(rows_ * cols_, 0) {
    if (persistence_ < 0) throw std::invalid_argument("persistence must not be negative");
  }

  void start(ComponentContext& context) override {
    context_ = &context;
    updated_ = context.now();
    read();
  }

  void input_changed(std::size_t) override {
    decay();  // of what was lit until now
    read();
  }

  // State: the brightness of each LED, row by row; column 0 first.
  void snapshot(ComponentState& state) override {
    decay();
    state.assign(seen_.begin(), seen_.end());
  }

 private:
  void decay() {
    const Time now = context_->now();
    const Time hold = std::max(persistence_, context_->visual_window());
    const double fade =
        hold > 0 ? std::exp(-static_cast<double>(now - updated_) / static_cast<double>(hold))
                 : 0.0;
    for (std::size_t i = 0; i < seen_.size(); ++i)
      seen_[i] = lit_[i] ? 1.0 : seen_[i] * fade;
    updated_ = now;
  }

  void read() {
    const Value& row = context_->input(0);
    const Value& col = context_->input(1);
    for (std::size_t r = 0; r < rows_; ++r)
      for (std::size_t c = 0; c < cols_; ++c) {
        const bool on = row.bit(static_cast<std::uint32_t>(r)) != row_low_ &&
                        col.bit(static_cast<std::uint32_t>(c)) != col_low_;
        lit_[r * cols_ + c] = on;
        if (on) seen_[r * cols_ + c] = 1;
      }
  }

  const std::size_t rows_, cols_;
  const bool row_low_, col_low_;
  const Time persistence_;
  ComponentContext* context_ = nullptr;
  Time updated_ = 0;
  std::vector<bool> lit_;
  std::vector<double> seen_;
};

std::vector<ComponentPort> ports(const ParamValues& p) {
  return {{"row", false, static_cast<std::uint32_t>(p.integer("rows"))},
          {"col", false, static_cast<std::uint32_t>(p.integer("cols"))}};
}

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "led_matrix",
      "LED matrix",
      {{"rows", "Rows", ParamType::Integer, "8", false, 1, 32, {}},
       {"cols", "Columns", ParamType::Integer, "8", false, 1, 32, {}},
       {"color", "Color", ParamType::Choice, "red", false, 0, 0,
        {"red", "green", "yellow", "blue", "white"}},
       {"row_active_low", "Rows active low", ParamType::Boolean, "false", false, 0, 0, {}},
       {"col_active_low", "Columns active low", ParamType::Boolean, "false", false, 0, 0, {}},
       {"persistence", "Persistence", ParamType::Time, "20ms", false, 0, 0, {}}},
      ports,
      ahs::ComponentFactory<Matrix>::create,
      ahs::ComponentFactory<Matrix>::destroy};
  return &type;
}
