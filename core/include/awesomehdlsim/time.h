// Simulation time: signed 64-bit femtoseconds, good for about 2.5 hours.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace ahs {

using Time = std::int64_t;

inline constexpr Time kFemtosecond = 1;
inline constexpr Time kPicosecond = 1000 * kFemtosecond;
inline constexpr Time kNanosecond = 1000 * kPicosecond;
inline constexpr Time kMicrosecond = 1000 * kNanosecond;
inline constexpr Time kMillisecond = 1000 * kMicrosecond;
inline constexpr Time kSecond = 1000 * kMillisecond;

// Parses "<number><unit>" with unit fs, ps, ns, us, ms or s, e.g. "1.5us".
// Throws Error on bad syntax, a negative value or a value out of range.
Time parse_time(std::string_view text);

// Converts a non-negative number of seconds, rounding to the nearest fs.
Time seconds_to_time(double seconds);

// Largest unit that represents the time without a fraction, e.g. "1500 ns".
std::string format_time(Time t);

}  // namespace ahs
