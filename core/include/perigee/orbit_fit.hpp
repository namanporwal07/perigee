#pragma once

#include <optional>

#include "perigee/elements.hpp"
#include "perigee/vec3.hpp"

namespace perigee {

/// Finds the mean elements with which SGP4 passes through `state` at `t`, so
/// that an object known only by its position and velocity can be tracked like
/// any other. Returns nullopt if it is leaving the Earth or no elements fit.
///
/// `bstar` is the drag term, which one state cannot reveal.
std::optional<MeanElements> fit_elements(const StateVector& state, UnixTime t, double bstar);

/// Drag term for an object of known area and mass, in SGP4's units.
double bstar_from_area_to_mass(double area_to_mass);

}  // namespace perigee
