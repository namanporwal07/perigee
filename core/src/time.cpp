#include "perigee/time.hpp"

#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "perigee/constants.hpp"

namespace perigee {

namespace {

/// Reads an unsigned number occupying exactly text[pos, pos + width).
template <typename T>
bool read_field(std::string_view text, std::size_t pos, std::size_t width, T& out) {
    if (text.size() < pos + width) return false;
    const char* first = text.data() + pos;
    const char* last = first + width;
    if (*first < '0' || *first > '9') return false;
    const auto [end, error] = std::from_chars(first, last, out);
    return error == std::errc{} && end == last;
}

}  // namespace

double julian_date(UnixTime t) { return t / kSecondsPerDay + kUnixEpochJulianDate; }

UnixTime from_julian_date(double jd) { return (jd - kUnixEpochJulianDate) * kSecondsPerDay; }

double days_since_1950(UnixTime t) {
    constexpr double kDaysFrom1950To1970 = 7306.0;
    return t / kSecondsPerDay + kDaysFrom1950To1970;
}

UnixTime from_calendar(int year, int month, int day, int hour, int minute, double second) {
    using namespace std::chrono;
    const sys_days date = std::chrono::year{year} / month / day;
    const auto days = date.time_since_epoch().count();
    return static_cast<double>(days) * kSecondsPerDay + hour * 3600.0 + minute * 60.0 + second;
}

std::optional<UnixTime> parse_iso8601(std::string_view text) {
    if (!text.empty() && text.back() == 'Z') text.remove_suffix(1);
    // Shortest accepted form is 2026-12-29T13:24:00.
    if (text.size() < 19 || text[4] != '-' || text[7] != '-' || text[13] != ':' || text[16] != ':' ||
        (text[10] != 'T' && text[10] != ' ')) {
        return std::nullopt;
    }
    int year{}, month{}, day{}, hour{}, minute{}, whole_second{};
    if (!read_field(text, 0, 4, year) || !read_field(text, 5, 2, month) || !read_field(text, 8, 2, day) ||
        !read_field(text, 11, 2, hour) || !read_field(text, 14, 2, minute) ||
        !read_field(text, 17, 2, whole_second)) {
        return std::nullopt;
    }
    double fraction = 0.0;
    if (text.size() > 19) {
        long long digits{};
        const std::size_t count = text.size() - 20;
        if (text[19] != '.' || count == 0 || count > 12 || !read_field(text, 20, count, digits)) return std::nullopt;
        fraction = static_cast<double>(digits) / std::pow(10.0, static_cast<double>(count));
    }
    const bool valid_date =
        (std::chrono::year{year} / month / day).ok() && hour < 24 && minute < 60 && whole_second <= 60;
    if (!valid_date) return std::nullopt;
    return from_calendar(year, month, day, hour, minute, whole_second + fraction);
}

std::string format_iso8601(UnixTime t) {
    using namespace std::chrono;
    const auto total_ms = static_cast<long long>(std::llround(t * 1000.0));
    const sys_time<milliseconds> instant{milliseconds{total_ms}};
    const auto date = floor<days>(instant);
    const year_month_day ymd{date};
    const hh_mm_ss clock{instant - date};
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%04d-%02u-%02uT%02d:%02d:%02d.%03dZ", static_cast<int>(ymd.year()),
                  static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()),
                  static_cast<int>(clock.hours().count()), static_cast<int>(clock.minutes().count()),
                  static_cast<int>(clock.seconds().count()), static_cast<int>(clock.subseconds().count()));
    return buffer;
}

double gmst(UnixTime t) {
    // Vallado, "Fundamentals of Astrodynamics", eq. 3-45. UT1 is taken to equal
    // UTC; they differ by under 0.9 s, which is at most 0.4 km at the equator.
    const double c = (julian_date(t) - 2451545.0) / 36525.0;
    const double seconds =
        67310.54841 + (876600.0 * 3600.0 + 8640184.812866) * c + 0.093104 * c * c - 6.2e-6 * c * c * c;
    double angle = std::fmod(seconds * kDegToRad / 240.0, kTwoPi);
    if (angle < 0.0) angle += kTwoPi;
    return angle;
}

}  // namespace perigee
