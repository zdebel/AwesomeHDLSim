// Contents from a file, in one of two ways: filling a memory inside the design,
// or as a read only memory on the board with an address input and a data output.
#include "awesomehdlsim/component.h"
#include "awesomehdlsim/error.h"
#include "awesomehdlsim/memory_file.h"

namespace {

using namespace ahs;

std::uint32_t address_bits(std::int64_t depth) {
  std::uint32_t bits = 1;
  while ((std::int64_t{1} << bits) < depth) ++bits;
  return bits;
}

class Rom final : public Component {
 public:
  explicit Rom(const ParamValues& p)
      : file_(p.text("file")), target_(p.text("memory")), part_(p.text("part")),
        width_(static_cast<std::uint32_t>(p.integer("width"))),
        depth_(static_cast<std::uint32_t>(p.integer("depth"))) {}

  void start(ComponentContext& context) override {
    context_ = &context;
    const std::string file = context.resolve_path(file_);
    if (!target_.empty()) {
      const MemoryShape shape = context.memory(target_);
      if (part_ == "all")
        context.write_memory(target_, load_memory_file(file, shape.width, shape.depth));
      else
        context.write_memory(target_, load_ines_part(file, ines_part(), shape.width, shape.depth));
      words_ = shape.depth;
      return;
    }
    if (part_ != "all") throw Error("a part of a cartridge needs a memory of the design to fill");
    data_ = load_memory_file(file, width_, depth_);
    words_ = depth_;
    read();
  }

  void input_changed(std::size_t) override {
    // Outputs are driven from events only.
    context_->schedule(context_->now(), EventKind::Data, [this] { read(); });
  }

  // State: the number of words, and the address last read.
  void snapshot(ComponentState& state) override {
    state = {static_cast<double>(words_), static_cast<double>(address_)};
  }

 private:
  void read() {
    address_ = context_->input(0).to_uint64();
    Value word(width_);
    if (address_ < depth_)
      word = Value::from_chunks(width_, data_.data() + address_ * Value::chunks_for(width_));
    context_->set_output(1, word);
  }

  InesPart ines_part() const {
    return part_ == "ines_header" ? InesPart::Header
           : part_ == "ines_prg"  ? InesPart::Program
                                  : InesPart::Graphics;
  }

  const std::string file_, target_, part_;
  const std::uint32_t width_, depth_;
  ComponentContext* context_ = nullptr;
  std::vector<std::uint32_t> data_;
  std::uint32_t words_ = 0;
  std::uint64_t address_ = 0;
};

std::vector<ComponentPort> ports(const ParamValues& p) {
  if (!p.text("memory").empty()) return {};
  return {{"addr", false, address_bits(p.integer("depth"))},
          {"data", true, static_cast<std::uint32_t>(p.integer("width"))}};
}

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  using ahs::ParamType;
  static const ahs::ComponentType type{
      ahs::kComponentApiVersion,
      "rom",
      "ROM",
      {{"file", "File (.hex, .bin, .mif, .nes)", ParamType::Text, "rom.hex", true, 0, 0, {}},
       {"memory", "Fill memory of the design", ParamType::Text, "", false, 0, 0, {}},
       {"part", "Part of an iNES (.nes) file", ParamType::Choice, "all", false, 0, 0,
        {"all", "ines_header", "ines_prg", "ines_chr"}},
       {"width", "Width (as a board ROM)", ParamType::Integer, "8", false, 1, 1024, {}},
       {"depth", "Words (as a board ROM)", ParamType::Integer, "256", false, 2, 1048576, {}}},
      ports,
      ahs::ComponentFactory<Rom>::create,
      ahs::ComponentFactory<Rom>::destroy};
  return &type;
}
