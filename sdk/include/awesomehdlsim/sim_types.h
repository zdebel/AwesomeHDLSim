// Simulation time and event ordering, shared by the engine and the components.
#pragma once
#include <cstdint>

namespace ahs {

// Signed 64-bit femtoseconds, good for about 2.5 hours.
using Time = std::int64_t;

inline constexpr Time kFemtosecond = 1;
inline constexpr Time kPicosecond = 1000 * kFemtosecond;
inline constexpr Time kNanosecond = 1000 * kPicosecond;
inline constexpr Time kMicrosecond = 1000 * kNanosecond;
inline constexpr Time kMillisecond = 1000 * kMicrosecond;
inline constexpr Time kSecond = 1000 * kMillisecond;

// Order of events that fall on the same instant. All data events are applied and
// settled before any clock event, so a register sampling on that edge sees them.
enum class EventKind { Data = 0, Clock = 1 };

}  // namespace ahs
