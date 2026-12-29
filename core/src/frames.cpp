#include "perigee/frames.hpp"

#include <algorithm>
#include <cmath>

#include "perigee/constants.hpp"

namespace perigee {

namespace {

Vec3 rotate_z(const Vec3& v, double angle) {
    const double s = std::sin(angle), c = std::cos(angle);
    return {c * v.x + s * v.y, -s * v.x + c * v.y, v.z};
}

}  // namespace

Vec3 teme_to_ecef(const Vec3& teme, UnixTime t) { return rotate_z(teme, gmst(t)); }

Vec3 ecef_to_teme(const Vec3& ecef, UnixTime t) { return rotate_z(ecef, -gmst(t)); }

Geodetic ecef_to_geodetic(const Vec3& r) {
    constexpr double a = wgs84::kEquatorialRadiusKm;
    constexpr double e2 = wgs84::kEccentricitySq;
    const double rho = std::hypot(r.x, r.y);
    // Fixed-point iteration on latitude; five rounds is well under a millimetre.
    double latitude = std::atan2(r.z, rho * (1.0 - e2));
    for (int i = 0; i < 5; ++i) {
        const double s = std::sin(latitude);
        const double n = a / std::sqrt(1.0 - e2 * s * s);
        latitude = std::atan2(r.z + n * e2 * s, rho);
    }
    const double s = std::sin(latitude), c = std::cos(latitude);
    // This form of the height is well behaved at the poles, unlike rho/cos - n.
    const double altitude = rho * c + r.z * s - a * std::sqrt(1.0 - e2 * s * s);
    return {latitude, std::atan2(r.y, r.x), altitude};
}

Vec3 geodetic_to_ecef(const Geodetic& g) {
    constexpr double e2 = wgs84::kEccentricitySq;
    const double s = std::sin(g.latitude), c = std::cos(g.latitude);
    const double n = wgs84::kEquatorialRadiusKm / std::sqrt(1.0 - e2 * s * s);
    return {(n + g.altitude_km) * c * std::cos(g.longitude), (n + g.altitude_km) * c * std::sin(g.longitude),
            (n * (1.0 - e2) + g.altitude_km) * s};
}

Observer::Observer(const Geodetic& site) : ecef_(geodetic_to_ecef(site)) {
    const double sl = std::sin(site.latitude), cl = std::cos(site.latitude);
    const double so = std::sin(site.longitude), co = std::cos(site.longitude);
    east_ = {-so, co, 0.0};
    north_ = {-sl * co, -sl * so, cl};
    up_ = {cl * co, cl * so, sl};
}

LookAngles Observer::look_at(const Vec3& target) const {
    const Vec3 d = target - ecef_;
    const double range = norm(d);
    double azimuth = std::atan2(dot(d, east_), dot(d, north_));
    if (azimuth < 0.0) azimuth += kTwoPi;
    return {azimuth, std::asin(std::clamp(dot(d, up_) / range, -1.0, 1.0)), range};
}

double Observer::elevation_of(const Vec3& target) const {
    const Vec3 d = target - ecef_;
    return std::asin(std::clamp(dot(d, up_) / norm(d), -1.0, 1.0));
}

}  // namespace perigee
