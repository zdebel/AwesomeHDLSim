// Reading memory contents from files.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ahs {

// The contents of a memory of `depth` words of `width` bits, as consecutive
// 32-bit chunks per word (least significant first). Words the file does not
// give are 0. The format follows the extension:
//   .bin  raw bytes, (width + 7) / 8 per word, least significant byte first
//   .mif  Altera memory initialization file
//   else  text as read by $readmemh: hexadecimal words, "@address", comments
// Throws Error, naming the file and line, if it cannot be read or does not fit.
std::vector<std::uint32_t> load_memory_file(const std::filesystem::path& file,
                                            std::uint32_t width, std::uint32_t depth);

}  // namespace ahs
