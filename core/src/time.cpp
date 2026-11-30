#include "awesomehdlsim/time.h"

#include <charconv>
#include <cmath>
#include <limits>

#include "awesomehdlsim/error.h"

namespace ahs {

namespace {

Time scaled(double value, Time unit) {
  const long double fs = static_cast<long double>(value) * static_cast<long double>(unit);
  if (!std::isfinite(value) || value < 0 ||
      fs >= static_cast<long double>(std::numeric_limits<Time>::max()))
    throw Error("time out of range");
  return static_cast<Time>(std::llroundl(fs));
}

}  // namespace

Time parse_time(std::string_view text) {
  double value = 0;
  const char* end = text.data() + text.size();
  const auto [rest, ec] = std::from_chars(text.data(), end, value);
  const std::string_view unit(rest, static_cast<std::size_t>(end - rest));
  if (ec == std::errc()) {
    if (unit == "fs") return scaled(value, kFemtosecond);
    if (unit == "ps") return scaled(value, kPicosecond);
    if (unit == "ns") return scaled(value, kNanosecond);
    if (unit == "us") return scaled(value, kMicrosecond);
    if (unit == "ms") return scaled(value, kMillisecond);
    if (unit == "s") return scaled(value, kSecond);
  }
  throw Error("bad time '" + std::string(text) +
              "': expected a number followed by fs, ps, ns, us, ms or s");
}

Time seconds_to_time(double seconds) { return scaled(seconds, kSecond); }

std::string format_time(Time t) {
  static constexpr struct {
    Time size;
    const char* name;
  } units[] = {{kSecond, "s"},      {kMillisecond, "ms"}, {kMicrosecond, "us"},
               {kNanosecond, "ns"}, {kPicosecond, "ps"}};
  if (t != 0) {
    for (const auto& u : units)
      if (t % u.size == 0) return std::to_string(t / u.size) + " " + u.name;
  }
  return std::to_string(t) + " fs";
}

}  // namespace ahs
