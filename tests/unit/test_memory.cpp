// Memory files, memory views and the components that work with them.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "awesomehdlsim/board.h"
#include "awesomehdlsim/error.h"
#include "awesomehdlsim/memory_file.h"
#include "awesomehdlsim/memory_view.h"
#include "fake_modules.h"

using namespace ahs;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
namespace fs = std::filesystem;

namespace {

fs::path file(const std::string& name, const std::string& content) {
  const fs::path dir = fs::temp_directory_path() / "ahs-test-memory";
  fs::create_directories(dir);
  std::ofstream(dir / name, std::ios::binary) << content;
  return dir / name;
}

using Words = std::vector<std::uint32_t>;

Words load(const std::string& name, const std::string& content, std::uint32_t width,
           std::uint32_t depth) {
  return load_memory_file(file(name, content), width, depth);
}

void refused(const std::string& name, const std::string& content, const char* why,
             std::uint32_t width = 8, std::uint32_t depth = 4) {
  INFO(content);
  CHECK_THROWS_MATCHES(load(name, content, width, depth), Error,
                       MessageMatches(ContainsSubstring(why)));
}

MemoryWords words(std::uint32_t width, Words chunks) { return {width, 0, std::move(chunks)}; }

}  // namespace

TEST_CASE("memory files in $readmemh form") {
  CHECK(load("a.hex", "01 2a // comment\n/* and\n another */ F_f\n", 8, 5) ==
        Words{1, 0x2a, 0xff, 0, 0});
  CHECK(load("b.mem", "@2 7\n@0 1\n x1\n", 8, 4) == Words{1, 1, 7, 0});
  CHECK(load("c.hex", "123456789a 1", 40, 2) == Words{0x3456789a, 0x12, 1, 0});
  refused("d.hex", "1\n2\n3\n4\n5", "d.hex:5: address 4 is outside");
  refused("e.hex", "100", "does not fit in 8 bits");
  refused("f.hex", "1g", "bad number");
  refused("g.hex", "@zz 1", "bad address");
  refused("h.hex", "20", "does not fit in 5 bits", 5);
  CHECK_THROWS_AS(load_memory_file("/nonexistent.hex", 8, 4), Error);
}

TEST_CASE("binary memory files") {
  CHECK(load("a.bin", std::string("\x01\x02\x03", 3), 8, 4) == Words{1, 2, 3, 0});
  CHECK(load("b.bin", std::string("\x34\x12\xff\x0f", 4), 12, 2) == Words{0x234, 0xfff});
  CHECK(load("c.bin", std::string("\x01\x02\x03\x04\x05", 5), 40, 1) == Words{0x04030201, 5});
  refused("d.bin", "12345", "more than 4 words");
}

namespace {
// An iNES image: 2 x 16 KB of program (bytes 1, 2, 3 ...), 1 x 8 KB of graphics (0xc0 ...).
std::string cartridge(unsigned char flags6 = 0, unsigned char graphics_units = 1) {
  std::string d("NES\x1a", 4);
  d += static_cast<char>(2);
  d += static_cast<char>(graphics_units);
  d += static_cast<char>(flags6);
  d.resize(16, '\0');
  if (flags6 & 4) d += std::string(512, '\x77');  // a trainer
  for (std::size_t i = 0; i < 2 * 16384; ++i) d += static_cast<char>(1 + i % 200);
  for (std::size_t i = 0; i < graphics_units * 8192u; ++i) d += static_cast<char>(0xc0 + i % 16);
  return d;
}
}  // namespace

TEST_CASE("the parts of a cartridge image are read as memories of bytes") {
  const fs::path nes = file("game.nes", cartridge());
  const Words header = load_ines_part(nes, InesPart::Header, 8, 16);
  CHECK(header[0] == 'N');
  CHECK(header[4] == 2);
  CHECK(header[5] == 1);
  const Words program = load_ines_part(nes, InesPart::Program, 8, 65536);
  CHECK(program[0] == 1);
  CHECK(program[199] == 200);
  CHECK(program[200] == 1);
  CHECK(program[32767] == 1 + 32767 % 200);
  CHECK(program[32768] == 0);  // beyond the part
  const Words graphics = load_ines_part(nes, InesPart::Graphics, 8, 8192);
  CHECK(graphics[0] == 0xc0);
  CHECK(graphics[17] == 0xc1);

  // A trainer sits between the header and the program; no graphics ROM means graphics RAM.
  const fs::path trained = file("trained.nes", cartridge(4, 0));
  CHECK(load_ines_part(trained, InesPart::Program, 8, 32768)[0] == 1);
  CHECK(load_ines_part(trained, InesPart::Graphics, 8, 8) == Words(8, 0));

  auto refuses = [&](const fs::path& f, InesPart part, std::uint32_t width, std::uint32_t depth,
                     const char* why) {
    CHECK_THROWS_MATCHES(load_ines_part(f, part, width, depth), Error,
                         MessageMatches(ContainsSubstring(why)));
  };
  refuses(nes, InesPart::Program, 8, 1000, "more than the memory of 1000 words");
  refuses(nes, InesPart::Header, 16, 16, "8-bit words");
  refuses(file("no.nes", "not a game"), InesPart::Header, 8, 16, "not a cartridge image");
  refuses(file("short.nes", cartridge().substr(0, 20000)), InesPart::Program, 8, 65536, "cut short");
  refuses("/nonexistent.nes", InesPart::Header, 8, 16, "cannot read");
}

TEST_CASE("Altera memory initialization files") {
  const char* text = R"(-- comment
WIDTH=8;  DEPTH=8;
ADDRESS_RADIX=UNS;
DATA_RADIX=HEX;
% a comment
  over two lines %
CONTENT BEGIN
  0 : 0A;
  1 : 0B 0C;
  [4..7] : 11 22;
END;
)";
  CHECK(load("a.mif", text, 8, 8) == Words{10, 11, 12, 0, 0x11, 0x22, 0x11, 0x22});
  CHECK(load("b.mif", "DATA_RADIX=BIN;CONTENT BEGIN 1:101; END;", 3, 2) == Words{0, 5});
  refused("c.mif", "WIDTH=8;", "no CONTENT BEGIN");
  refused("d.mif", "CONTENT BEGIN 0:1;", "no END");
  refused("e.mif", "CONTENT BEGIN 9:1; END;", "outside");
  refused("f.mif", "DATA_RADIX=ROMAN; CONTENT BEGIN END;", "unknown radix");
  refused("g.mif", "CONTENT BEGIN [3..1]:1; END;", "bad address range");
}

TEST_CASE("memory view descriptors keep what they say") {
  const MemoryView v = parse_memory_view(R"({"id":"fb0",
    "source":{"kind":"debug_item","path":"top.video.vram"},
    "view":{"type":"image","base":16,"width":320,"height":240,"stride_words":320,
            "pixel_format":"RGB565","palette":null,"scale":2}})");
  CHECK(v.id == "fb0");
  CHECK(v.memory == "top.video.vram");
  CHECK(v.type == ViewType::Image);
  CHECK(v.format == PixelFormat::RGB565);
  CHECK(v.base == 16);
  CHECK(v.stride == 320);
  CHECK(v.scale == 2);
  const MemoryView again = parse_memory_view(memory_view_json(v));
  CHECK(memory_view_json(again) == memory_view_json(v));
  MemoryView text = v;
  text.type = ViewType::TextMode;
  text.font = "font.hex";
  text.palette = {0x102030};
  const MemoryView read = parse_memory_view(memory_view_json(text));
  CHECK(read.font == "font.hex");
  CHECK(read.palette == std::vector<std::uint32_t>{0x102030});
  for (const char* bad :
       {"{}", R"({"id":"a","source":{"path":"m"},"view":{"type":"film"}})",
        R"({"id":"a","source":{"path":"m"},"view":{"width":0}})",
        R"({"id":"a","source":{"path":"m"},"view":{"width":100000}})",
        R"({"id":"a","source":{"path":"m"},"view":{"palette":["red"]}})",
        R"({"id":"a","source":{"kind":"port","path":"m"},"view":{}})"})
    CHECK_THROWS_AS(parse_memory_view(bad), Error);
}

TEST_CASE("words are written as the view asks") {
  MemoryView v;
  const Value word(12, 0xfa5);
  CHECK(format_word(v, word) == "fa5");
  v.type = ViewType::Bits;
  CHECK(format_word(v, word) == "111110100101");
  v.type = ViewType::Numbers;
  CHECK(format_word(v, word) == "4005");
  v.is_signed = true;
  CHECK(format_word(v, word) == "-91");
  CHECK(format_word(v, Value(64, ~std::uint64_t{0})) == "-1");
  v.type = ViewType::Ascii;
  CHECK(format_word(v, Value(16, 0x4101)) == "A.");
}

TEST_CASE("pictures are decoded from memory words") {
  MemoryView v;
  v.type = ViewType::Image;
  v.width = 2;
  v.height = 2;
  auto pixels = [&](const MemoryWords& m) { return render_image(v, m).pixels; };
  const std::uint32_t black = 0xff000000, white = 0xffffffff;

  v.format = PixelFormat::RGB332;
  CHECK(pixels(words(8, {0xe0, 0x1c, 0x03, 0xff})) ==
        std::vector<std::uint32_t>{0xffff0000, 0xff00ff00, 0xff0000ff, white});
  // Two pixels in a word, the first in its low bits unless asked otherwise.
  CHECK(pixels(words(16, {0x1ce0, 0xff03})) ==
        std::vector<std::uint32_t>{0xffff0000, 0xff00ff00, 0xff0000ff, white});
  v.msb_first = true;
  CHECK(pixels(words(16, {0xe01c, 0x03ff}))[0] == 0xffff0000);
  v.msb_first = false;
  v.format = PixelFormat::RGB565;
  CHECK(pixels(words(16, {0xf800, 0x07e0, 0x001f, 0xffff})) ==
        std::vector<std::uint32_t>{0xffff0000, 0xff00ff00, 0xff0000ff, white});
  // A pixel over several words: the first holds its low bits.
  v.format = PixelFormat::RGB888;
  CHECK(pixels(words(8, {0x33, 0x22, 0x11, 0xff, 0xff, 0xff, 0, 0, 0, 0, 0, 0})) ==
        std::vector<std::uint32_t>{0xff112233, white, black, black});
  CHECK(words_shown(v, 8) == 12);
  v.format = PixelFormat::Mono1;
  v.width = 8;
  v.height = 1;
  CHECK(pixels(words(8, {0x81})) ==
        std::vector<std::uint32_t>{white, black, black, black, black, black, black, white});
  v.format = PixelFormat::Palette8;
  v.width = 2;
  v.palette = {0x123456};
  CHECK(pixels(words(8, {0, 0x80})) ==
        std::vector<std::uint32_t>{0xff123456, 0xff808080});
  // Rows may be further apart than they are wide; missing words are black.
  v.palette.clear();
  v.width = 1;
  v.height = 3;
  v.stride = 2;
  v.base = 1;
  CHECK(words_shown(v, 8) == 5);
  CHECK(pixels(words(8, {9, 0xff, 9, 0x40})) ==
        std::vector<std::uint32_t>{white, 0xff404040, black});
  // A partial copy of the memory, starting where the view does.
  CHECK(render_image(v, MemoryWords{8, 1, {0xff}}).pixels[0] == white);
}

TEST_CASE("a text screen is drawn with the font") {
  MemoryView v;
  v.type = ViewType::TextMode;
  v.width = 2;
  v.height = 1;
  v.glyph_width = 4;
  v.glyph_height = 2;
  // Glyph 1: top row "#..#", bottom row ".##.".
  MemoryWords font = words(4, {0, 0, 0b1001, 0b0110});
  const Image plain = render_text_mode(v, words(8, {1, 0}), font);
  REQUIRE(plain.width == 8);
  REQUIRE(plain.height == 2);
  const std::uint32_t on = 0xffaaaaaa, off = 0xff000000;
  CHECK(plain.pixels == std::vector<std::uint32_t>{on, off, off, on, off, off, off, off,  //
                                                   off, on, on, off, off, off, off, off});
  // Attributes: yellow on blue.
  const Image colored = render_text_mode(v, words(16, {0x1e01, 0}), font);
  CHECK(colored.pixels[0] == 0xffffff55);
  CHECK(colored.pixels[1] == 0xff0000aa);
}

// --- Components --------------------------------------------------------------

namespace {

struct Bench {
  Simulator sim;
  InstanceId root;
  std::unique_ptr<Board> board;
  std::string text;

  Bench() {
    static const auto library = ModuleLibrary::adopt(fake::Module<fake::Wide>::vtable());
    root = sim.add_instance(library, "top");
    sim.on_message([this](const Message& m) {
      if (m.from_component) text += m.text;
    });
  }
  Board& build(const Project& project) {
    static const auto registry = ComponentRegistry::load_default();
    board = std::make_unique<Board>(sim, project, root, registry);
    sim.run_until(0);
    return *board;
  }
  std::uint64_t get(const std::string& path) {
    for (const Signal& s : sim.signals())
      if (s.path == path) return sim.read(s).to_uint64();
    FAIL("no signal " << path);
    return 0;
  }
  ComponentState state(const std::string& id) {
    std::vector<ComponentState> states;
    board->snapshot(states);
    for (std::size_t i = 0; i < states.size(); ++i)
      if (board->components()[i].id == id) return states[i];
    FAIL("no component " << id);
    return {};
  }
};

}  // namespace

TEST_CASE("a board ROM answers its address") {
  const fs::path data = file("rom.hex", "10 20 30 40");
  Bench b;
  Project p;
  p.directory = data.parent_path();
  p.components = {{"rom0", "rom", {{"file", "rom.hex"}, {"depth", "4"}}},
                  {"sw0", "switch", {}},
                  {"led", "led_bar", {{"count", "8"}}}};
  p.wires = {{"sw0.out", "rom0.addr[1]"}, {"rom0.data", "led.in"}};
  b.build(p);
  CHECK(b.get("rom0.data") == 0x10);
  b.board->command("sw0", {"set", 1});
  CHECK(b.get("rom0.data") == 0x30);
  CHECK(b.state("rom0") == ComponentState{4, 2});

  Project missing = p;
  missing.components[0].params["file"] = "none.hex";
  Bench other;
  CHECK_THROWS_MATCHES(other.build(missing), Error,
                       MessageMatches(ContainsSubstring("component rom0: cannot read")));
  Project nowhere;
  nowhere.directory = data.parent_path();
  nowhere.components = {{"rom0", "rom", {{"file", "rom.hex"}, {"memory", "top.nothing"}}}};
  Bench third;
  CHECK_THROWS_MATCHES(third.build(nowhere), Error,
                       MessageMatches(ContainsSubstring("no memory top.nothing")));
}

TEST_CASE("two UARTs talk to each other") {
  for (const char* parity : {"none", "even", "odd"}) {
    INFO(parity);
    Bench b;
    Project p;
    const ParamTexts params = {{"baud", "1e6"}, {"parity", parity}, {"stop_bits", "2"}};
    p.components = {{"a", "uart", params}, {"z", "uart", params}};
    p.wires = {{"a.tx", "z.rx"}};
    b.build(p);
    b.sim.run_until(10 * kMicrosecond);
    b.board->command("a", {"send", 0, std::string("Hi\x00\xff", 4)});
    b.board->command("a", {"send", 0x55});
    // Five frames of 11 or 12 bits at 1 us each.
    b.sim.run_until(80 * kMicrosecond);
    CHECK(b.text == std::string("Hi\x00\xffU", 5));
    CHECK(b.state("z") == ComponentState{5, 0, 0});
    CHECK(b.state("a") == ComponentState{0, 0, 0});
    CHECK(b.get("a.tx") == 1);
  }
}

TEST_CASE("a UART reports frames it cannot read") {
  Bench b;
  Project p;
  p.components = {{"a", "uart", {{"baud", "1e6"}}},
                  {"z", "uart", {{"baud", "1e6"}, {"parity", "even"}}}};
  p.wires = {{"a.tx", "z.rx"}};
  b.build(p);
  b.board->command("a", {"send", 0x01});  // the stop bit arrives as parity 1
  b.sim.run_until(20 * kMicrosecond);
  CHECK(b.state("z") == ComponentState{1, 0, 0});
  b.board->command("a", {"send", 0x03});  // parity should be 0, reads the stop bit
  b.sim.run_until(40 * kMicrosecond);
  CHECK(b.state("z").at(2) == 1);
  CHECK_THAT(b.text, ContainsSubstring("[parity error]"));
}
