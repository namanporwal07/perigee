#include "perigee/debris.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "perigee/constants.hpp"
#include "perigee/orbit_fit.hpp"

namespace perigee {

namespace {

constexpr double kEntryAltitude = 100.0;  // km
/// Down to 5 cm, about the smallest that the best radars track. Real break-ups
/// have added about this many objects to the catalogue.
constexpr BreakupLimits kLimits{.min_size_m = 0.05, .max_fragments = 5000};

/// When a two-body orbit first drops to the top of the atmosphere, or infinity
/// if it never does.
UnixTime entry_time(const StateVector& s, UnixTime t) {
    constexpr double kNever = std::numeric_limits<double>::infinity();
    constexpr double kEntryRadius = wgs72::kEarthRadiusKm + kEntryAltitude;
    const double r = norm(s.position);
    if (r <= kEntryRadius) return t;
    const double a = 1.0 / (2.0 / r - norm2(s.velocity) / wgs72::kMu);
    const double mean_motion = std::sqrt(wgs72::kMu / (a * a * a));
    const double e_cos = 1.0 - r / a;
    const double e_sin = dot(s.position, s.velocity) / std::sqrt(wgs72::kMu * a);
    const double e = std::hypot(e_cos, e_sin);
    if (a * (1.0 - e) >= kEntryRadius) return kNever;

    const auto mean_anomaly = [&](double eccentric) { return eccentric - e * std::sin(eccentric); };
    const double now = mean_anomaly(std::atan2(e_sin, e_cos));
    // Coming down, so in the half of the orbit before perigee.
    double entry = mean_anomaly(-std::acos((1.0 - kEntryRadius / a) / e));
    if (entry < now) entry += kTwoPi;
    return t + (entry - now) / mean_motion;
}

}  // namespace

std::optional<Breakup> simulate_breakup(std::span<const Sgp4> catalog, const BreakupSpec& spec) {
    const auto target = catalog[spec.target].at(spec.time);
    if (!target) return std::nullopt;
    StateVector other = *target;
    const bool collision = spec.cause == BreakupCause::kCollision;
    if (collision) {
        const auto state = catalog[spec.other].at(spec.time);
        if (!state) return std::nullopt;
        other = *state;
    }

    Breakup result;
    std::vector<Fragment> fragments;
    if (spec.cause == BreakupCause::kExplosion) {
        fragments = explode(spec.target_mass_kg, spec.target_is_rocket_body, spec.seed, kLimits);
        result.count_over_1cm = explosion_count(0.01);
    } else {
        result.relative_speed = collision ? norm(other.velocity - target->velocity) : spec.junk_speed_km_s;
        // The model wants the heavier object first.
        double heavy_kg = spec.target_mass_kg, light_kg = spec.other_mass_kg;
        bool heavy_rocket = spec.target_is_rocket_body, light_rocket = spec.other_is_rocket_body;
        const bool swapped = light_kg > heavy_kg;
        if (swapped) {
            std::swap(heavy_kg, light_kg);
            std::swap(heavy_rocket, light_rocket);
        }
        const auto outcome = collision_outcome(heavy_kg, light_kg, result.relative_speed);
        fragments = collide(heavy_kg, heavy_rocket, light_kg, light_rocket, result.relative_speed, spec.seed, kLimits);
        if (swapped) {
            for (Fragment& f : fragments) f.parent = 1 - f.parent;
        }
        result.count_over_1cm = collision_count(outcome.debris_mass_kg, 0.01);
        result.energy = outcome.energy;
        result.target_destroyed = outcome.catastrophic || swapped;
        result.other_destroyed = outcome.catastrophic || !swapped;
    }

    const auto smallest = std::ranges::min_element(fragments, {}, &Fragment::size_m);
    result.min_size_m = smallest == fragments.end() ? kLimits.min_size_m : smallest->size_m;

    for (const Fragment& f : fragments) {
        // Which way the junk was going is unknown, so its own pieces are left out.
        if (f.parent == 1 && !collision) continue;
        StateVector state = f.parent == 0 ? *target : other;
        state.velocity = state.velocity + f.kick;
        if (norm2(state.velocity) * norm(state.position) >= 2.0 * wgs72::kMu) {
            ++result.escaped;
            continue;
        }
        DebrisPiece piece{.fragment = f, .orbit = {}, .entry = entry_time(state, spec.time)};
        // SGP4's drag formula was not made for orbits that dip into the
        // atmosphere, and those pieces are about to be gone anyway.
        const double bstar =
            std::isinf(piece.entry) ? bstar_from_area_to_mass(f.area_m2 / f.mass_kg) : 0.0;
        const auto orbit = fit_elements(state, spec.time, bstar);
        if (!orbit) continue;
        piece.orbit = *orbit;
        result.pieces.push_back(piece);
    }
    return result;
}

}  // namespace perigee
