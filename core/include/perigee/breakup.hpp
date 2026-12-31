#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "perigee/vec3.hpp"

// The NASA Standard Breakup Model: how many pieces a satellite breaks into, how
// big and heavy they are, and how fast they are thrown out. It is a set of
// distributions fitted to ground tests and to real break-ups, from
//   Johnson et al., "NASA's new breakup model of EVOLVE 4.0",
//   Advances in Space Research 28(9), 2001.

namespace perigee {

struct Fragment {
    double size_m = 0.0;  // characteristic length, the mean of three dimensions
    double area_m2 = 0.0;
    double mass_kg = 0.0;
    Vec3 kick;       // km/s, relative to the parent
    int parent = 0;  // 0 for the target, 1 for the projectile
};

struct BreakupLimits {
    double min_size_m = 0.1;  // about the smallest that can be tracked in low orbit
    /// If there would be more pieces than this, only the largest are made.
    std::size_t max_fragments = 5000;
};

/// Number of pieces larger than `size_m` from the explosion of one satellite or
/// rocket stage. The model gives the same number whatever the mass.
double explosion_count(double size_m);

/// Number of pieces larger than `size_m` when `debris_mass_kg` is broken up.
double collision_count(double debris_mass_kg, double size_m);

/// Typical diameter of a satellite, from its mass.
double size_from_mass(double mass_kg);

std::vector<Fragment> explode(double mass_kg, bool rocket_body, std::uint32_t seed, const BreakupLimits& limits = {});

struct CollisionOutcome {
    /// Kinetic energy of the projectile per gram of target, J/g. At 40 or more
    /// both objects are destroyed. Below that the projectile is destroyed and
    /// the target is left with a crater.
    double energy = 0.0;
    bool catastrophic = false;
    double debris_mass_kg = 0.0;
};

CollisionOutcome collision_outcome(double target_kg, double projectile_kg, double speed_km_s);

/// The lighter object is the projectile, so `target_kg` must be the larger.
std::vector<Fragment> collide(double target_kg, bool target_is_rocket_body, double projectile_kg,
                              bool projectile_is_rocket_body, double speed_km_s, std::uint32_t seed,
                              const BreakupLimits& limits = {});

}  // namespace perigee
