#pragma once

#include "perigee/time.hpp"
#include "perigee/vec3.hpp"

namespace perigee {

/// Position of the Sun in km, from the Astronomical Almanac's low-precision
/// formula. Good to about 0.01 degrees between 1950 and 2050.
Vec3 sun_position(UnixTime t);

/// Whether any part of the Sun's disc can be seen from a satellite, treating
/// the Earth as a sphere. False only in the umbra, the full shadow.
bool is_sunlit(const Vec3& satellite, const Vec3& sun);

}  // namespace perigee
