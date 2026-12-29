#pragma once

#include <numbers>

namespace perigee {

inline constexpr double kPi = std::numbers::pi;
inline constexpr double kTwoPi = 2.0 * std::numbers::pi;
inline constexpr double kDegToRad = kPi / 180.0;
inline constexpr double kRadToDeg = 180.0 / kPi;

inline constexpr double kSecondsPerDay = 86400.0;
inline constexpr double kMinutesPerDay = 1440.0;

inline constexpr double kAstronomicalUnitKm = 149597870.7;
inline constexpr double kSunRadiusKm = 696000.0;

/// WGS-72 gravity model. Orbital elements are published by fitting SGP4 with
/// these constants, so SGP4 has to be run with them too. The newer WGS-84
/// values would make the predictions worse, not better.
namespace wgs72 {
inline constexpr double kMu = 398600.8;            // km^3 / s^2
inline constexpr double kEarthRadiusKm = 6378.135;
inline constexpr double kJ2 = 0.001082616;
inline constexpr double kJ3 = -0.00000253881;
inline constexpr double kJ4 = -0.00000165597;
inline constexpr double kJ3OverJ2 = kJ3 / kJ2;
}  // namespace wgs72

/// WGS-84 ellipsoid, used only to turn positions into latitude and longitude.
namespace wgs84 {
inline constexpr double kEquatorialRadiusKm = 6378.137;
inline constexpr double kFlattening = 1.0 / 298.257223563;
inline constexpr double kEccentricitySq = kFlattening * (2.0 - kFlattening);
}  // namespace wgs84

}  // namespace perigee
