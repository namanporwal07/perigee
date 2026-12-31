#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "perigee/breakup.hpp"
#include "perigee/elements.hpp"
#include "perigee/sgp4.hpp"

// Simulates breaking up a satellite from the catalogue: which pieces come out,
// and the orbit that each one ends up in.

namespace perigee {

enum class BreakupCause {
    kExplosion,   // leftover fuel or a battery
    kJunkImpact,  // hit by an untracked piece of debris
    kCollision,   // hits another object in the catalogue
};

struct BreakupSpec {
    BreakupCause cause = BreakupCause::kExplosion;
    UnixTime time = 0.0;
    std::uint32_t target = 0;
    double target_mass_kg = 0.0;
    bool target_is_rocket_body = false;
    /// For a collision, the other catalogue object. Its position is not moved,
    /// so the time should be when the two are closest.
    std::uint32_t other = 0;
    double other_mass_kg = 0.0;  // or the mass of the junk
    bool other_is_rocket_body = false;
    double junk_speed_km_s = 10.0;  // relative to the target
    std::uint32_t seed = 1;         // another seed gives another random set of pieces
};

struct DebrisPiece {
    Fragment fragment;
    MeanElements orbit;
    /// When it hits the atmosphere, if it was knocked down so hard that it does
    /// not survive its first orbit.
    UnixTime entry = std::numeric_limits<double>::infinity();
};

struct Breakup {
    std::vector<DebrisPiece> pieces;
    std::size_t escaped = 0;  // pieces thrown clear of the Earth
    double min_size_m = 0.0;  // of the pieces simulated
    double count_over_1cm = 0.0;
    double relative_speed = 0.0;  // of the impact, km/s
    double energy = 0.0;          // of the impact, J per gram of target
    bool target_destroyed = true;
    bool other_destroyed = false;
};

/// Returns nullopt if an object has no valid position at that time.
std::optional<Breakup> simulate_breakup(std::span<const Sgp4> catalog, const BreakupSpec& spec);

}  // namespace perigee
