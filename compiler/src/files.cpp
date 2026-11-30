#include <cstdio>
#include <fstream>
#include <sstream>

#include "awesomehdlsim/error.h"
#include "internal.h"

namespace ahs::detail {

std::string read_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in || std::filesystem::is_directory(path)) throw Error("cannot read " + path.string());
  std::ostringstream content;
  content << in.rdbuf();
  return std::move(content).str();
}

void write_if_changed(const std::filesystem::path& path, const std::string& content) {
  if (std::filesystem::is_regular_file(path) && read_file(path) == content) return;
  // Replace atomically, so that a reader never sees half a file.
  std::filesystem::path temporary = path;
  temporary += ".tmp";
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out << content;
    if (!out.flush()) throw Error("cannot write " + path.string());
  }
  std::filesystem::rename(temporary, path);
}

Hash& Hash::add(std::string_view piece) {
  auto byte = [this](unsigned char c) {
    a_ = (a_ ^ c) * 0x100000001b3ULL;
    b_ = (b_ ^ c) * 0x9e3779b97f4a7c15ULL;
    b_ ^= b_ >> 29;
  };
  const std::uint64_t size = piece.size();
  for (int i = 0; i < 8; ++i) byte(static_cast<unsigned char>(size >> (8 * i)));
  for (char c : piece) byte(static_cast<unsigned char>(c));
  return *this;
}

std::string Hash::hex() const {
  char text[33];
  std::snprintf(text, sizeof text, "%016llx%016llx", static_cast<unsigned long long>(a_),
                static_cast<unsigned long long>(b_));
  return text;
}

}  // namespace ahs::detail
