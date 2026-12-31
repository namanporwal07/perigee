#pragma once

#include <optional>

#include "perigee/time.hpp"

// How long things stay up. SGP4 is only meant for days or weeks, so long-term
// decay needs its own model.

namespace perigee {

/// Usual value for a tumbling object in low orbit.
inline constexpr double kDragCoefficient = 2.2;

/// Strength of the Sun's radio emission (F10.7), which stands in for how much
/// it heats and swells the upper atmosphere. It follows the 11-year solar cycle.
double solar_flux(UnixTime t);

/// Air density averaged over the globe, kg/m^3.
double air_density(double altitude_km, double flux);

/// When drag will bring an object down, or nullopt if it is still up after
/// `max_years`. `area_to_mass` is in m^2/kg.
std::optional<UnixTime> decay_time(double perigee_km, double apogee_km, double area_to_mass, UnixTime start,
                                   double max_years);

}  // namespace perigee
