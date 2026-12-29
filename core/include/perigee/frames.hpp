#pragma once

#include "perigee/time.hpp"
#include "perigee/vec3.hpp"

// Three frames are used:
//   TEME  inertial frame that SGP4 works in (true equator, mean equinox)
//   ECEF  rotates with the Earth
//   ENZ   east, north, zenith at an observer on the ground

namespace perigee {

struct Geodetic {
    double latitude = 0.0;     // radians
    double longitude = 0.0;    // radians, in (-pi, pi]
    double altitude_km = 0.0;  // above the WGS-84 ellipsoid
};

struct LookAngles {
    double azimuth = 0.0;    // radians clockwise from north
    double elevation = 0.0;  // radians above the horizon
    double range_km = 0.0;
};

/// Rotates by sidereal time. This ignores polar motion (about 15 m on the
/// ground), far below SGP4's own error of a kilometre or more.
Vec3 teme_to_ecef(const Vec3& teme, UnixTime t);
Vec3 ecef_to_teme(const Vec3& ecef, UnixTime t);

Geodetic ecef_to_geodetic(const Vec3& ecef);
Vec3 geodetic_to_ecef(const Geodetic& g);

/// A fixed point on the ground. Precomputes what every look-angle needs.
class Observer {
public:
    explicit Observer(const Geodetic& site);

    LookAngles look_at(const Vec3& target_ecef) const;
    double elevation_of(const Vec3& target_ecef) const;
    const Vec3& ecef() const { return ecef_; }

private:
    Vec3 ecef_;
    Vec3 east_, north_, up_;
};

}  // namespace perigee
