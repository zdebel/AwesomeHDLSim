#include "awesomehdlsim/memory_view.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <nlohmann/json.hpp>

#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

constexpr std::array<const char*, 6> kTypes = {"hex",     "ascii", "bits",
                                               "numbers", "image", "text_mode"};
constexpr std::array<const char*, 5> kFormats = {"1bpp", "RGB332", "RGB565", "RGB888",
                                                 "palette8"};
// Larger pictures are refused rather than exhausting memory.
constexpr std::uint64_t kLargest = 4096;

constexpr std::array<std::uint32_t, 16> kPcColors = {
    0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
    0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff};

std::uint32_t pixel_bits(PixelFormat f) {
  switch (f) {
    case PixelFormat::Mono1:
      return 1;
    case PixelFormat::RGB332:
    case PixelFormat::Palette8:
      return 8;
    case PixelFormat::RGB565:
      return 16;
    case PixelFormat::RGB888:
      return 24;
  }
  return 8;
}

// How pixels lie in words: several in one word, or one over several words.
struct Packing {
  std::uint32_t per_word, words;
};

Packing packing(const MemoryView& v, std::uint32_t word_width) {
  const std::uint32_t bits = pixel_bits(v.format);
  if (word_width >= bits) return {word_width / bits, 1};
  return {1, (bits + word_width - 1) / word_width};
}

std::uint64_t row_stride(const MemoryView& v, std::uint32_t word_width) {
  if (v.stride) return v.stride;
  const Packing p = packing(v, word_width);
  return p.words > 1 ? static_cast<std::uint64_t>(v.width) * p.words
                     : (v.width + p.per_word - 1) / p.per_word;
}

std::uint32_t color(const MemoryView& v, std::uint32_t raw) {
  auto scale = [](std::uint32_t value, std::uint32_t most) { return value * 255 / most; };
  switch (v.format) {
    case PixelFormat::Mono1:
    case PixelFormat::Palette8:
      if (raw < v.palette.size()) return v.palette[raw];
      if (v.format == PixelFormat::Mono1) return raw ? 0xffffff : 0;
      return raw * 0x010101;
    case PixelFormat::RGB332:
      return scale(raw >> 5 & 7, 7) << 16 | scale(raw >> 2 & 7, 7) << 8 | scale(raw & 3, 3);
    case PixelFormat::RGB565:
      return scale(raw >> 11 & 31, 31) << 16 | scale(raw >> 5 & 63, 63) << 8 |
             scale(raw & 31, 31);
    case PixelFormat::RGB888:
      return raw & 0xffffff;
  }
  return 0;
}

}  // namespace

const char* to_string(ViewType type) { return kTypes[static_cast<std::size_t>(type)]; }
const char* to_string(PixelFormat format) { return kFormats[static_cast<std::size_t>(format)]; }

MemoryView parse_memory_view(const std::string& text) {
  try {
    const nlohmann::json j = nlohmann::json::parse(text, nullptr, true, true);
    MemoryView v;
    v.id = j.at("id").get<std::string>();
    const nlohmann::json& source = j.at("source");
    if (source.value("kind", std::string("debug_item")) != "debug_item")
      throw Error("memory view " + v.id + ": only \"debug_item\" sources are supported");
    v.memory = source.at("path").get<std::string>();
    const nlohmann::json& view = j.at("view");
    const std::string type = view.value("type", std::string("hex"));
    const auto t = std::find(kTypes.begin(), kTypes.end(), type);
    if (t == kTypes.end()) throw Error("memory view " + v.id + ": unknown type '" + type + "'");
    v.type = static_cast<ViewType>(t - kTypes.begin());
    const std::string format = view.value("pixel_format", std::string(to_string(v.format)));
    const auto f = std::find(kFormats.begin(), kFormats.end(), format);
    if (f == kFormats.end())
      throw Error("memory view " + v.id + ": unknown pixel format '" + format + "'");
    v.format = static_cast<PixelFormat>(f - kFormats.begin());
    auto number = [&](const char* key, std::uint32_t fallback, std::uint64_t most) {
      if (!view.contains(key)) return fallback;
      const auto value = view.at(key).get<std::int64_t>();
      if (value < 0 || static_cast<std::uint64_t>(value) > most)
        throw Error("memory view " + v.id + ": " + key + " is out of range");
      return static_cast<std::uint32_t>(value);
    };
    v.base = number("base", 0, 0xffffffff);
    v.width = number("width", v.width, kLargest);
    v.height = number("height", v.height, kLargest);
    v.stride = number("stride_words", 0, 1u << 24);
    v.scale = number("scale", 1, 32);
    v.glyph_width = number("glyph_width", v.glyph_width, 64);
    v.glyph_height = number("glyph_height", v.glyph_height, 64);
    if (!v.width || !v.height || !v.scale || !v.glyph_width || !v.glyph_height)
      throw Error("memory view " + v.id + ": sizes must not be 0");
    v.msb_first = view.value("msb_first", false);
    v.is_signed = view.value("signed", false);
    v.font = view.value("font", std::string());
    if (view.contains("palette") && !view.at("palette").is_null()) {
      for (const auto& entry : view.at("palette")) {
        const std::string c = entry.get<std::string>();
        if (c.size() != 7 || c[0] != '#' ||
            c.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
          throw Error("memory view " + v.id + ": palette colors are written \"#rrggbb\"");
        v.palette.push_back(static_cast<std::uint32_t>(std::stoul(c.substr(1), nullptr, 16)));
      }
    }
    return v;
  } catch (const nlohmann::json::exception& e) {
    throw Error(std::string("memory view: ") + e.what());
  }
}

std::string memory_view_json(const MemoryView& v) {
  nlohmann::ordered_json view = {{"type", to_string(v.type)},
                                 {"base", v.base},
                                 {"width", v.width},
                                 {"height", v.height}};
  if (v.type == ViewType::Image) {
    view["pixel_format"] = to_string(v.format);
    view["stride_words"] = v.stride;
    view["scale"] = v.scale;
    if (v.msb_first) view["msb_first"] = true;
  }
  if (v.type == ViewType::TextMode) {
    view["font"] = v.font;
    view["glyph_width"] = v.glyph_width;
    view["glyph_height"] = v.glyph_height;
    view["scale"] = v.scale;
  }
  if (v.is_signed) view["signed"] = true;
  if (!v.palette.empty()) {
    for (std::uint32_t c : v.palette) {
      char text[8];
      std::snprintf(text, sizeof text, "#%06x", c & 0xffffff);
      view["palette"].push_back(text);
    }
  }
  return nlohmann::ordered_json{{"id", v.id},
                                {"source", {{"kind", "debug_item"}, {"path", v.memory}}},
                                {"view", view}}
      .dump();
}

std::uint64_t words_shown(const MemoryView& v, std::uint32_t word_width) {
  if (!word_width) return 0;
  if (v.type == ViewType::Image) {
    const Packing p = packing(v, word_width);
    const std::uint64_t last_row = p.words > 1
                                       ? static_cast<std::uint64_t>(v.width) * p.words
                                       : (v.width + p.per_word - 1) / p.per_word;
    return row_stride(v, word_width) * (v.height - 1) + last_row;
  }
  return static_cast<std::uint64_t>(v.width) * v.height;
}

std::string word_characters(const Value& word) {
  std::string text;
  for (std::uint32_t byte = (word.width() + 7) / 8; byte-- > 0;) {
    unsigned c = 0;
    for (std::uint32_t b = 0; b < 8; ++b)
      c |= static_cast<unsigned>(word.bit(byte * 8 + b)) << b;
    text += c >= 32 && c < 127 ? static_cast<char>(c) : '.';
  }
  return text;
}

std::string format_word(const MemoryView& v, const Value& word) {
  const std::uint32_t width = word.width();
  if (v.type == ViewType::Bits) return word.to_binary();
  if (v.type == ViewType::Ascii) return word_characters(word);
  if (v.type == ViewType::Numbers && width <= 64) {
    std::uint64_t u = word.to_uint64();
    if (v.is_signed && word.bit(width - 1)) {
      if (width < 64) u |= ~std::uint64_t{0} << width;
      return std::to_string(static_cast<std::int64_t>(u));
    }
    return std::to_string(u);
  }
  std::string hex;
  for (std::uint32_t low = 0; low < width; low += 4) {
    unsigned digit = 0;
    for (std::uint32_t b = 0; b < 4; ++b)
      digit |= static_cast<unsigned>(word.bit(low + b)) << b;
    hex.insert(hex.begin(), "0123456789abcdef"[digit]);
  }
  return hex;
}

Image render_image(const MemoryView& v, const MemoryWords& memory) {
  Image image{v.width, v.height, {}};
  image.pixels.assign(static_cast<std::size_t>(v.width) * v.height, 0xff000000);
  if (!memory.width) return image;
  const Packing p = packing(v, memory.width);
  const std::uint64_t stride = row_stride(v, memory.width);
  const std::uint32_t bits = pixel_bits(v.format);
  const std::size_t chunks = Value::chunks_for(memory.width);
  // Reads bit `b` of word `index`, without building a Value for every pixel.
  auto bit = [&](std::uint64_t index, std::uint32_t b) -> std::uint32_t {
    if (index < memory.first || index - memory.first >= memory.size()) return 0;
    return memory.chunks[(index - memory.first) * chunks + b / 32] >> (b % 32) & 1u;
  };
  for (std::uint32_t y = 0; y < v.height; ++y) {
    const std::uint64_t row = v.base + stride * y;
    for (std::uint32_t x = 0; x < v.width; ++x) {
      std::uint32_t raw = 0;
      if (p.words > 1) {
        // The first word holds the least significant bits.
        const std::uint64_t first = row + static_cast<std::uint64_t>(x) * p.words;
        for (std::uint32_t b = 0; b < bits; ++b)
          raw |= bit(first + b / memory.width, b % memory.width) << b;
      } else {
        const std::uint32_t in_word = x % p.per_word;
        const std::uint32_t low = (v.msb_first ? p.per_word - 1 - in_word : in_word) * bits;
        for (std::uint32_t b = 0; b < bits; ++b) raw |= bit(row + x / p.per_word, low + b) << b;
      }
      image.pixels[static_cast<std::size_t>(y) * v.width + x] = 0xff000000 | color(v, raw);
    }
  }
  return image;
}

Image render_text_mode(const MemoryView& v, const MemoryWords& text, const MemoryWords& font) {
  const std::uint64_t width = static_cast<std::uint64_t>(v.width) * v.glyph_width;
  const std::uint64_t height = static_cast<std::uint64_t>(v.height) * v.glyph_height;
  if (width > kLargest || height > kLargest) throw Error("the text screen is too large");
  Image image{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), {}};
  image.pixels.assign(width * height, 0xff000000);
  if (!text.width || !font.width) return image;
  for (std::uint32_t row = 0; row < v.height; ++row)
    for (std::uint32_t column = 0; column < v.width; ++column) {
      const std::uint64_t cell =
          text.word(v.base + static_cast<std::uint64_t>(row) * v.width + column).to_uint64();
      const std::uint32_t code = cell & 0xff;
      const std::uint32_t foreground = kPcColors[text.width >= 16 ? cell >> 8 & 15 : 7];
      const std::uint32_t background = kPcColors[text.width >= 16 ? cell >> 12 & 15 : 0];
      for (std::uint32_t y = 0; y < v.glyph_height; ++y) {
        const Value glyph =
            font.word(static_cast<std::uint64_t>(code) * v.glyph_height + y);
        for (std::uint32_t x = 0; x < v.glyph_width; ++x) {
          const bool on = glyph.bit(v.glyph_width - 1 - x);
          image.pixels[(static_cast<std::size_t>(row) * v.glyph_height + y) * width +
                       static_cast<std::size_t>(column) * v.glyph_width + x] =
              0xff000000 | (on ? foreground : background);
        }
      }
    }
  return image;
}

}  // namespace ahs
