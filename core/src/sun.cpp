#include "perigee/sun.hpp"

#include <algorithm>
#include <cmath>

#include "perigee/constants.hpp"

namespace perigee {

Vec3 sun_position(UnixTime t) {
    const double n = julian_date(t) - 2451545.0;
    const double mean_longitude = (280.460 + 0.9856474 * n) * kDegToRad;
    const double g = (357.528 + 0.9856003 * n) * kDegToRad;
    const double longitude = mean_longitude + (1.915 * std::sin(g) + 0.020 * std::sin(2.0 * g)) * kDegToRad;
    const double obliquity = (23.439 - 0.0000004 * n) * kDegToRad;
    const double range = (1.00014 - 0.01671 * std::cos(g) - 0.00014 * std::cos(2.0 * g)) * kAstronomicalUnitKm;
    return Vec3{std::cos(longitude), std::cos(obliquity) * std::sin(longitude),
                std::sin(obliquity) * std::sin(longitude)} *
           range;
}

bool is_sunlit(const Vec3& satellite, const Vec3& sun) {
    const Vec3 to_sun = sun - satellite;
    const double distance = norm(satellite);
    const double sun_distance = norm(to_sun);
    // Compare apparent sizes: the Sun is hidden when its whole disc fits
    // inside the Earth's disc as seen from the satellite.
    const double earth_radius_angle = std::asin(std::min(1.0, wgs84::kEquatorialRadiusKm / distance));
    const double sun_radius_angle = std::asin(kSunRadiusKm / sun_distance);
    const double cos_separation = -dot(satellite, to_sun) / (distance * sun_distance);
    const double separation = std::acos(std::clamp(cos_separation, -1.0, 1.0));
    return separation > earth_radius_angle - sun_radius_angle;
}

}  // namespace perigee
