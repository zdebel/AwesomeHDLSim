// A serial terminal. "rx" is what the design sends, "tx" what the terminal sends
// to the design. Frames are a start bit, data bits least significant first, an
// optional parity bit and stop bits; the line rests high.
#include <cmath>
#include <deque>

#include "awesomehdlsim/component.h"

namespace {

using namespace ahs;

class Uart final : public Component {
 public:
  explicit Uart(const ParamValues& p)
      : bit_(static_cast<long double>(kSecond) / p.real("baud")),
        data_bits_(static_cast<int>(p.integer("data_bits"))),
        stop_bits_(static_cast<int>(p.integer("stop_bits"))),
        parity_(p.text("parity")) {
    if (bit_ < 2) throw std::invalid_argument("the baud rate is too high");
  }

  void start(ComponentContext& context) override {
    context_ = &context;
    context.set_output(1, Value(1, 1));
  }

  void input_changed(std::size_t) override {
    const bool level = context_->input(0).bit(0);
    // A falling edge while idle begins a frame.
    if (!receiving_ && line_ && !level) {
      receiving_ = true;
      started_ = context_->now();
      shift_ = 0;
      ones_ = 0;
      parity_ok_ = true;
      sample_at(0);
    }
    line_ = level;
  }

  // Command "send": the text, or else the byte given as value.
  void command(const ComponentCommand& c) override {
    if (c.name != "send") return;
    if (c.text.empty())
      queue_.push_back(static_cast<unsigned char>(c.value));
    else
      for (char ch : c.text) queue_.push_back(static_cast<unsigned char>(ch));
    if (!sending_) send_next();
  }

  // State: bytes received, bytes waiting to be sent, frames with errors.
  void snapshot(ComponentState& state) override {
    state = {static_cast<double>(received_), static_cast<double>(queue_.size() + sending_),
             static_cast<double>(errors_)};
  }

 private:
  Time offset(long double bits) const { return static_cast<Time>(std::llroundl(bits * bit_)); }
  int parity_bits() const { return parity_ == "none" ? 0 : 1; }

  // Samples bit `n` of the frame (0 is the start bit) in its middle.
  void sample_at(int n) {
    context_->schedule(started_ + offset(n + 0.5L), EventKind::Data, [this, n] { sample(n); });
  }

  void sample(int n) {
    const bool level = context_->input(0).bit(0);
    const int stop = 1 + data_bits_ + parity_bits();
    if (n == 0) {
      if (level) {  // a glitch, not a start bit
        receiving_ = false;
        return;
      }
    } else if (n <= data_bits_) {
      shift_ |= static_cast<unsigned>(level) << (n - 1);
      ones_ += level;
    } else if (n < stop) {
      parity_ok_ = (ones_ + level) % 2 == (parity_ == "odd" ? 1 : 0);
    } else {
      // The first stop bit ends the reception: the next start bit may follow.
      receiving_ = false;
      if (level && parity_ok_) {
        ++received_;
        context_->output_text(std::string(1, static_cast<char>(shift_)));
      } else {
        ++errors_;
        context_->output_text(level ? "[parity error]" : "[framing error]");
      }
      return;
    }
    sample_at(n + 1);
  }

  void send_next() {
    if (queue_.empty()) {
      sending_ = false;
      return;
    }
    sending_ = true;
    const unsigned byte = queue_.front() & ((1u << data_bits_) - 1u);
    queue_.pop_front();
    std::vector<bool> frame{false};
    int ones = 0;
    for (int i = 0; i < data_bits_; ++i) {
      frame.push_back(byte >> i & 1);
      ones += byte >> i & 1;
    }
    if (parity_bits()) frame.push_back(parity_ == "odd" ? ones % 2 == 0 : ones % 2 == 1);
    for (int i = 0; i < stop_bits_; ++i) frame.push_back(true);
    const Time begin = context_->now();
    for (std::size_t i = 0; i < frame.size(); ++i) {
      const bool level = frame[i];
      context_->schedule(begin + offset(static_cast<long double>(i)), EventKind::Data,
                         [this, level] { context_->set_output(1, Value(1, level)); });
    }
    context_->schedule(begin + offset(static_cast<long double>(frame.size())), EventKind::Data,
                       [this] { send_next(); });
  }

  const long double bit_;  // duration of one bit
  const int data_bits_, stop_bits_;
  const std::string parity_;
  ComponentContext* context_ = nullptr;
  bool line_ = false, receiving_ = false, sending_ = false, parity_ok_ = true;
  Time started_ = 0;
  unsigned shift_ = 0;
  int ones_ = 0;
  std::uint64_t received_ = 0, errors_ = 0;
  std::deque<unsigned char> queue_;
};

std::vector<ComponentPort> ports(const ParamValues&) {
  return {{"rx", false, 1}, {"tx", true, 1}};
}

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "uart",
      "UART terminal",
      {{"baud", "Baud rate", ParamType::Real, "115200", false, 1, 1e12, {}},
       {"data_bits", "Data bits", ParamType::Integer, "8", false, 5, 8, {}},
       {"parity", "Parity", ParamType::Choice, "none", false, 0, 0, {"none", "even", "odd"}},
       {"stop_bits", "Stop bits", ParamType::Integer, "1", false, 1, 2, {}}},
      ports,
      ahs::ComponentFactory<Uart>::create,
      ahs::ComponentFactory<Uart>::destroy};
  return &type;
}
