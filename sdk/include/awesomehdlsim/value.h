// Multi-bit 2-state value, laid out like the buffers of the module ABI.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ahs {

class Value {
 public:
  static constexpr std::size_t chunks_for(std::uint32_t width) { return (width + 31u) / 32u; }

  Value() = default;
  // Bits of `low` above `width` are discarded.
  explicit Value(std::uint32_t width, std::uint64_t low = 0)
      : width_(width), chunks_(chunks_for(width), 0) {
    if (!chunks_.empty()) chunks_[0] = static_cast<std::uint32_t>(low);
    if (chunks_.size() > 1) chunks_[1] = static_cast<std::uint32_t>(low >> 32);
    mask();
  }
  // Copies a buffer of chunks_for(width) chunks.
  static Value from_chunks(std::uint32_t width, const std::uint32_t* data) {
    Value v(width);
    std::copy_n(data, v.chunks_.size(), v.chunks_.begin());
    v.mask();
    return v;
  }

  // A value kept in `word_bytes` bytes, least significant byte first (see ahs_debug_item); 0
  // stands for chunks.
  static Value from_native(std::uint32_t width, const void* data, std::uint32_t word_bytes) {
    if (word_bytes == 0) return from_chunks(width, static_cast<const std::uint32_t*>(data));
    Value v(width);
    std::memcpy(v.chunks_.data(), data, std::min<std::size_t>(word_bytes, v.chunks_.size() * 4));
    v.mask();
    return v;
  }

  std::uint32_t width() const { return width_; }
  std::size_t size() const { return chunks_.size(); }
  const std::uint32_t* data() const { return chunks_.data(); }
  std::uint32_t* data() { return chunks_.data(); }

  // The lowest 64 bits.
  std::uint64_t to_uint64() const {
    std::uint64_t v = chunks_.empty() ? 0 : chunks_[0];
    if (chunks_.size() > 1) v |= static_cast<std::uint64_t>(chunks_[1]) << 32;
    return v;
  }

  bool bit(std::uint32_t i) const { return i < width_ && (chunks_[i / 32] >> (i % 32) & 1u); }
  void set_bit(std::uint32_t i, bool b) {
    if (i >= width_) return;
    const std::uint32_t m = 1u << (i % 32);
    if (b)
      chunks_[i / 32] |= m;
    else
      chunks_[i / 32] &= ~m;
  }

  // Copies `count` bits from the start of `source` to bit `offset` of this value.
  void insert(std::uint32_t offset, const std::uint32_t* source, std::uint32_t count) {
    for (std::uint32_t i = 0; i < count; ++i)
      set_bit(offset + i, source[i / 32] >> (i % 32) & 1u);
  }

  // Most significant bit first, exactly width() characters.
  std::string to_binary() const {
    std::string s(width_, '0');
    for (std::uint32_t i = 0; i < width_; ++i)
      if (bit(i)) s[width_ - 1 - i] = '1';
    return s;
  }

  bool operator==(const Value&) const = default;

 private:
  void mask() {
    if (width_ % 32) chunks_.back() &= (1u << (width_ % 32)) - 1u;
  }

  std::uint32_t width_ = 0;
  std::vector<std::uint32_t> chunks_;
};

}  // namespace ahs
