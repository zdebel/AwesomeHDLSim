#include "awesomehdlsim/memory_file.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

#include "awesomehdlsim/error.h"
#include "awesomehdlsim/value.h"

namespace ahs {

namespace {

namespace fs = std::filesystem;

class Memory {
 public:
  Memory(const fs::path& file, std::uint32_t width, std::uint32_t depth)
      : file_(file.string()), width_(width), depth_(depth),
        stride_(Value::chunks_for(width)), data_(stride_ * depth, 0) {}

  [[noreturn]] void fail(const std::string& why, int line = 0) const {
    throw Error(file_ + (line ? ":" + std::to_string(line) : "") + ": " + why);
  }

  // Stores a number written with digits of the given base. '_' is ignored, and
  // in bases that are powers of two so are unknown digits (as 0).
  void store(std::uint64_t address, const std::string& digits, unsigned base, int line) {
    if (address >= depth_)
      fail("address " + std::to_string(address) + " is outside the memory of " +
               std::to_string(depth_) + " words",
           line);
    std::vector<std::uint32_t> word(stride_, 0);
    bool any = false;
    for (char c : digits) {
      if (c == '_') continue;
      unsigned digit = 0;
      const int lower = std::tolower(static_cast<unsigned char>(c));
      if (std::isdigit(static_cast<unsigned char>(c)))
        digit = static_cast<unsigned>(c - '0');
      else if (lower >= 'a' && lower <= 'f')
        digit = static_cast<unsigned>(lower - 'a' + 10);
      else if (base != 10 && (lower == 'x' || lower == 'z'))
        digit = 0;
      else
        fail("bad number '" + digits + "'", line);
      if (digit >= base) fail("bad number '" + digits + "'", line);
      any = true;
      // word = word * base + digit
      std::uint64_t carry = digit;
      for (std::uint32_t& chunk : word) {
        const std::uint64_t v = static_cast<std::uint64_t>(chunk) * base + carry;
        chunk = static_cast<std::uint32_t>(v);
        carry = v >> 32;
      }
      if (carry) fail("'" + digits + "' does not fit in " + std::to_string(width_) + " bits",
                      line);
    }
    if (!any) fail("bad number '" + digits + "'", line);
    if (width_ % 32 && word.back() >> (width_ % 32))
      fail("'" + digits + "' does not fit in " + std::to_string(width_) + " bits", line);
    std::copy(word.begin(), word.end(),
              data_.begin() + static_cast<std::ptrdiff_t>(address * stride_));
  }

  void binary(const std::string& bytes) {
    const std::size_t per_word = (width_ + 7) / 8;
    if (bytes.size() > per_word * depth_)
      fail("the file has more than " + std::to_string(depth_) + " words");
    for (std::size_t i = 0; i < bytes.size(); ++i) {
      const std::size_t word = i / per_word, byte = i % per_word;
      data_[word * stride_ + byte / 4] |=
          static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << (8 * (byte % 4));
    }
    // Bits above the width are dropped.
    if (width_ % 32)
      for (std::uint32_t w = 0; w < depth_; ++w)
        data_[w * stride_ + stride_ - 1] &= (1u << (width_ % 32)) - 1u;
  }

  std::uint32_t depth() const { return depth_; }
  std::vector<std::uint32_t> take() { return std::move(data_); }

 private:
  const std::string file_;
  const std::uint32_t width_, depth_;
  const std::size_t stride_;
  std::vector<std::uint32_t> data_;
};

// Replaces comments by spaces, keeping line breaks.
std::string strip(const std::string& text, const std::vector<std::pair<std::string, std::string>>&
                                               comments) {
  std::string result = text;
  for (std::size_t i = 0; i < result.size();) {
    bool found = false;
    for (const auto& [open, close] : comments) {
      if (result.compare(i, open.size(), open) != 0) continue;
      std::size_t end = result.find(close, i + open.size());
      // A line comment ends before its newline.
      if (end != std::string::npos && close != "\n") end += close.size();
      if (end == std::string::npos) end = result.size();
      for (; i < end; ++i)
        if (result[i] != '\n') result[i] = ' ';
      found = true;
      break;
    }
    if (!found) ++i;
  }
  return result;
}

void read_hex(Memory& memory, const std::string& text) {
  std::istringstream lines(strip(text, {{"//", "\n"}, {"/*", "*/"}}));
  std::string line, word;
  std::uint64_t address = 0;
  for (int number = 1; std::getline(lines, line); ++number) {
    std::istringstream words(line);
    while (words >> word) {
      if (word[0] == '@') {
        if (word.size() < 2 || word.size() > 17 ||
            word.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
          memory.fail("bad address '" + word + "'", number);
        address = std::stoull(word.substr(1), nullptr, 16);
      } else {
        memory.store(address++, word, 16, number);
      }
    }
  }
}

void read_mif(Memory& memory, const std::string& text) {
  const std::string clean = strip(text, {{"--", "\n"}, {"%", "%"}});
  // Statements end with ';'. Between BEGIN and END they assign words.
  unsigned address_base = 16, data_base = 16;
  bool content = false, ended = false;
  auto base_of = [&](const std::string& name, int line) -> unsigned {
    if (name == "HEX") return 16;
    if (name == "BIN") return 2;
    if (name == "OCT") return 8;
    if (name == "DEC" || name == "UNS") return 10;
    memory.fail("unknown radix " + name, line);
  };
  auto number = [&](const std::string& digits, unsigned base, int line) {
    std::size_t used = 0;
    unsigned long long v = 0;
    try {
      v = std::stoull(digits, &used, static_cast<int>(base));
    } catch (const std::exception&) {
      used = 0;
    }
    if (used != digits.size() || digits.empty()) memory.fail("bad address '" + digits + "'", line);
    return v;
  };
  int line = 1;
  std::string statement;
  int statement_line = 1;
  auto handle = [&] {
    std::string upper, compact;
    for (char c : statement)
      if (!std::isspace(static_cast<unsigned char>(c)))
        upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (upper.empty()) return;
    if (!content) {
      const std::size_t begin = upper.find("CONTENTBEGIN");
      if (begin != std::string::npos) {
        content = true;
        // The first assignment follows BEGIN without a semicolon.
        const std::size_t at = statement.find_first_of("Nn", statement.find_first_of("Bb"));
        statement = statement.substr(at + 1);
      } else {
        const std::size_t equals = upper.find('=');
        const std::string key = upper.substr(0, equals);
        if (key == "ADDRESS_RADIX")
          address_base = base_of(upper.substr(equals + 1), statement_line);
        else if (key == "DATA_RADIX")
          data_base = base_of(upper.substr(equals + 1), statement_line);
        return;
      }
    }
    std::istringstream words(statement);
    std::string all, word;
    while (words >> word) all += word + " ";
    if (all.empty()) return;
    const std::size_t colon = all.find(':');
    if (colon == std::string::npos) {
      if (all.starts_with("END") || all.starts_with("end")) {
        ended = true;
        return;
      }
      memory.fail("expected 'address : data'", statement_line);
    }
    auto trimmed = [](std::string s) {
      s.erase(0, s.find_first_not_of(' '));
      s.erase(s.find_last_not_of(' ') + 1);
      return s;
    };
    const std::string where = trimmed(all.substr(0, colon));
    std::istringstream values(all.substr(colon + 1));
    std::vector<std::string> data;
    while (values >> word) data.push_back(word);
    if (data.empty()) memory.fail("missing data", statement_line);
    if (where.starts_with("[")) {
      const std::size_t dots = where.find("..");
      if (dots == std::string::npos || where.back() != ']')
        memory.fail("bad address range", statement_line);
      const auto first =
          number(trimmed(where.substr(1, dots - 1)), address_base, statement_line);
      const auto last = number(trimmed(where.substr(dots + 2, where.size() - dots - 3)),
                               address_base, statement_line);
      if (last < first || last >= memory.depth())
        memory.fail("bad address range", statement_line);
      for (auto a = first; a <= last; ++a)
        memory.store(a, data[(a - first) % data.size()], data_base, statement_line);
    } else {
      auto a = number(where, address_base, statement_line);
      for (const std::string& d : data) memory.store(a++, d, data_base, statement_line);
    }
  };
  for (char c : clean) {
    if (c == '\n') ++line;
    if (c == ';') {
      if (!ended) handle();
      statement.clear();
      continue;
    }
    if (statement.find_first_not_of(" \t\r\n") == std::string::npos) statement_line = line;
    statement += c;
  }
  if (!content) memory.fail("no CONTENT BEGIN");
  if (!ended) memory.fail("no END;");
}

}  // namespace

std::vector<std::uint32_t> load_memory_file(const fs::path& file, std::uint32_t width,
                                            std::uint32_t depth) {
  std::ifstream in(file, std::ios::binary);
  if (!in || fs::is_directory(file)) throw Error("cannot read " + file.string());
  std::ostringstream content;
  content << in.rdbuf();
  Memory memory(file, width, depth);
  std::string extension = file.extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  if (extension == ".bin")
    memory.binary(content.str());
  else if (extension == ".mif")
    read_mif(memory, content.str());
  else
    read_hex(memory, content.str());
  return memory.take();
}

std::vector<std::uint32_t> load_ines_part(const fs::path& file, InesPart part,
                                          std::uint32_t width, std::uint32_t depth) {
  const std::string name = file.string();
  std::ifstream in(file, std::ios::binary);
  if (!in) throw Error(name + ": cannot read the file");
  const std::string d((std::istreambuf_iterator<char>(in)), {});
  if (d.size() < 16 || d.compare(0, 4, "NES\x1a") != 0)
    throw Error(name + ": not a cartridge image in the iNES format");
  if (width != 8) throw Error(name + ": a part of a cartridge needs a memory of 8-bit words");
  auto byte = [&](std::size_t i) { return static_cast<unsigned char>(d[i]); };
  // Sizes in units of 16 KB and 8 KB; NES 2.0 adds four more bits to each.
  std::size_t program_units = byte(4), graphics_units = byte(5);
  if ((byte(7) & 0x0c) == 0x08) {
    if ((byte(9) & 0x0f) == 0x0f || (byte(9) >> 4) == 0x0f)
      throw Error(name + ": sizes in the exponent form of NES 2.0 are not supported");
    program_units |= static_cast<std::size_t>(byte(9) & 0x0f) << 8;
    graphics_units |= static_cast<std::size_t>(byte(9) >> 4) << 8;
  }
  const std::size_t trainer = (byte(6) & 0x04) ? 512 : 0;
  const std::size_t program_at = 16 + trainer;
  const std::size_t program_size = program_units * 16384;
  const std::size_t graphics_at = program_at + program_size;
  const std::size_t graphics_size = graphics_units * 8192;
  if (d.size() < graphics_at + graphics_size)
    throw Error(name + ": the image is cut short (" + std::to_string(d.size()) + " bytes, " +
                std::to_string(graphics_at + graphics_size) + " expected)");
  std::size_t at = 0, size = 16;
  const char* what = "header";
  if (part == InesPart::Program) {
    at = program_at;
    size = program_size;
    what = "program ROM";
  } else if (part == InesPart::Graphics) {
    at = graphics_at;
    size = graphics_size;
    what = "graphics ROM";
  }
  if (size > depth)
    throw Error(name + ": the " + what + " has " + std::to_string(size) +
                " bytes, more than the memory of " + std::to_string(depth) + " words");
  std::vector<std::uint32_t> words(depth, 0);
  for (std::size_t i = 0; i < size; ++i) words[i] = byte(at + i);
  return words;
}

}  // namespace ahs
