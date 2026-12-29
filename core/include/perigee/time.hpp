#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace perigee {

/// UTC as seconds since 1970-01-01, ignoring leap seconds. A double holds
/// present-day values to about 0.2 microseconds, in which a satellite moves
/// roughly 2 mm. A single double holding a Julian date would only manage
/// 40 microseconds (30 cm).
using UnixTime = double;

inline constexpr double kUnixEpochJulianDate = 2440587.5;

double julian_date(UnixTime t);
UnixTime from_julian_date(double jd);

/// Days since 1949-12-31 00:00 UTC, the epoch convention used inside SGP4.
double days_since_1950(UnixTime t);

UnixTime from_calendar(int year, int month, int day, int hour, int minute, double second);

/// Parses "2026-12-29T13:24:00.123456", with an optional trailing 'Z'.
std::optional<UnixTime> parse_iso8601(std::string_view text);

/// Formats as "2026-12-29T13:24:00.123Z".
std::string format_iso8601(UnixTime t);

/// Greenwich mean sidereal time (IAU-82), radians in [0, 2 pi).
double gmst(UnixTime t);

}  // namespace perigee
