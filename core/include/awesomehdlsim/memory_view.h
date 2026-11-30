// How a memory of the design is shown: as numbers, as a picture or as the text
// screen of a character display. The descriptors are stored in the project.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "awesomehdlsim/value.h"

namespace ahs {

enum class ViewType { Hex, Ascii, Bits, Numbers, Image, TextMode };
enum class PixelFormat { Mono1, RGB332, RGB565, RGB888, Palette8 };

struct MemoryView {
  std::string id;
  std::string memory;  // hierarchical path of the memory
  ViewType type = ViewType::Hex;
  std::uint32_t base = 0;  // first word shown
  // Words per row (numbers), pixels per row (image), characters per row (text).
  std::uint32_t width = 16;
  std::uint32_t height = 16;  // rows
  std::uint32_t stride = 0;   // words from one image row to the next; 0: packed
  PixelFormat format = PixelFormat::RGB332;
  bool msb_first = false;  // pixels of a word run from its high bits down
  std::vector<std::uint32_t> palette;  // 0xRRGGBB; empty: black and white or gray
  std::uint32_t scale = 1;             // screen pixels per pixel
  bool is_signed = false;              // numbers in two's complement
  // Text mode: the memory holding the glyphs and their size.
  std::string font;
  std::uint32_t glyph_width = 8;
  std::uint32_t glyph_height = 16;
};

// The JSON form used in project files. Throws Error.
MemoryView parse_memory_view(const std::string& json);
std::string memory_view_json(const MemoryView& view);

const char* to_string(ViewType type);
const char* to_string(PixelFormat format);

// A copy of consecutive words of a memory.
struct MemoryWords {
  std::uint32_t width = 0;
  std::uint32_t first = 0;  // index of the first word in the memory
  std::vector<std::uint32_t> chunks;

  bool operator==(const MemoryWords&) const = default;
  std::size_t size() const { return width ? chunks.size() / Value::chunks_for(width) : 0; }
  // Word `index` of the memory; zero if not part of the copy.
  Value word(std::uint64_t index) const {
    const std::size_t stride = Value::chunks_for(width);
    if (index < first || index - first >= size()) return Value(width);
    return Value::from_chunks(width, chunks.data() + (index - first) * stride);
  }
};

// The number of words from `base` on that the view reads.
std::uint64_t words_shown(const MemoryView& view, std::uint32_t word_width);

// One word as text, for the Hex, Ascii, Bits and Numbers views.
std::string format_word(const MemoryView& view, const Value& word);
// The printable characters of a word, most significant byte first, '.' for others.
std::string word_characters(const Value& word);

struct Image {
  std::uint32_t width = 0, height = 0;
  std::vector<std::uint32_t> pixels;  // 0xAARRGGBB, row by row
};

// The picture of an Image view.
Image render_image(const MemoryView& view, const MemoryWords& memory);
// The screen of a TextMode view. A character word holds the code in bits 7:0 and,
// if at least 16 bits wide, the foreground color in bits 11:8 and the background
// in 15:12 (the 16 PC colors). Row r of glyph c is word c * glyph_height + r of
// the font, its highest of glyph_width bits leftmost.
Image render_text_mode(const MemoryView& view, const MemoryWords& text, const MemoryWords& font);

}  // namespace ahs
