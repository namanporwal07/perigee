#include "perigee/breakup.hpp"

#include <algorithm>
#include <cmath>

#include "perigee/constants.hpp"
#include "perigee/random.hpp"

namespace perigee {

namespace {

constexpr double kExplosionExponent = 1.6;
constexpr double kExplosionFactor = 6.0;
constexpr double kCollisionExponent = 1.71;
constexpr double kCollisionFactor = 0.1;
constexpr double kCatastrophicEnergy = 40.0;  // J/g

double square(double x) { return x * x; }

/// A line between (x0, y0) and (x1, y1), and flat on either side. Most of the
/// model's parameters vary with log10(size) like this.
double ramp(double x, double x0, double y0, double x1, double y1) {
    return y0 + (y1 - y0) * std::clamp((x - x0) / (x1 - x0), 0.0, 1.0);
}

/// Draws log10 of the area-to-mass ratio (m^2/kg) of a piece over 11 cm. The
/// distribution has two humps: one for dense metal, and one for light panels
/// and insulation.
double large_area_to_mass(double log_size, bool rocket_body, Random& random) {
    if (rocket_body) {
        const double weight = ramp(log_size, -1.4, 1.0, 0.0, 0.5);
        if (random.uniform(0.0, 1.0) < weight) {
            return random.normal(ramp(log_size, -0.5, -0.45, 0.0, -0.9), 0.55);
        }
        return random.normal(-0.9, ramp(log_size, -1.0, 0.28, 0.1, 0.1));
    }
    const double weight = ramp(log_size, -1.95, 0.0, 0.55, 1.0);
    if (random.uniform(0.0, 1.0) < weight) {
        return random.normal(ramp(log_size, -1.1, -0.6, 0.0, -0.95), ramp(log_size, -1.3, 0.1, -0.3, 0.3));
    }
    return random.normal(ramp(log_size, -0.7, -1.2, -0.1, -2.0), ramp(log_size, -0.5, 0.5, -0.3, 0.3));
}

/// The same for pieces under 8 cm.
double small_area_to_mass(double log_size, Random& random) {
    const double sigma = log_size <= -3.5 ? 0.2 : 0.2 + 0.1333 * (log_size + 3.5);
    return random.normal(ramp(log_size, -1.75, -0.3, -1.25, -1.0), sigma);
}

double draw_area_to_mass(double size_m, bool rocket_body, Random& random) {
    const double log_size = std::log10(size_m);
    // Between 8 and 11 cm, the chance of using the large model rises from 0 to 1.
    const bool large = random.uniform(0.0, 1.0) < ramp(size_m, 0.08, 0.0, 0.11, 1.0);
    return std::pow(10.0, large ? large_area_to_mass(log_size, rocket_body, random)
                                : small_area_to_mass(log_size, random));
}

double area_from_size(double size_m) {
    return size_m < 0.00167 ? 0.540424 * size_m * size_m : 0.556945 * std::pow(size_m, 2.0047077);
}

/// The size distribution, factor * size^-exponent, and the typical speed of the
/// pieces, 10^(slope * log10(A/M) + offset) m/s.
struct Kind {
    double factor, exponent;
    double speed_slope, speed_offset;

    double count(double size_m) const { return factor * std::pow(size_m, -exponent); }
    double size_at(double count) const { return std::pow(count / factor, -1.0 / exponent); }
};

constexpr Kind kExplosion{kExplosionFactor, kExplosionExponent, 0.2, 1.85};

Kind collision_kind(double debris_mass_kg) {
    return {kCollisionFactor * std::pow(debris_mass_kg, 0.75), kCollisionExponent, 0.9, 2.9};
}

/// Draws the pieces of one object, which makes up `share` of all the debris.
void add_fragments(const Kind& kind, double share, double mass_kg, double largest_m, bool rocket_body, int parent,
                   double smallest_m, Random& random, std::vector<Fragment>& out) {
    if (largest_m <= smallest_m) return;
    const double above_smallest = kind.count(smallest_m);
    const double above_largest = kind.count(largest_m);
    const auto count = static_cast<std::size_t>(std::lround(share * (above_smallest - above_largest)));

    std::vector<Fragment> pieces(count);
    for (Fragment& f : pieces) {
        f.size_m = kind.size_at(random.uniform(above_largest, above_smallest));
        const double area_to_mass = draw_area_to_mass(f.size_m, rocket_body, random);
        f.area_m2 = area_from_size(f.size_m);
        f.mass_kg = f.area_m2 / area_to_mass;
        const double speed = std::pow(
            10.0, random.normal(kind.speed_slope * std::log10(area_to_mass) + kind.speed_offset, 0.4));
        f.kick = random.direction() * (speed / 1000.0);
        f.parent = parent;
    }

    // The pieces cannot weigh more than what broke, but the model does not
    // promise that. Dropping some of the few largest pieces, where most of the
    // mass is, keeps the number of pieces right.
    std::ranges::sort(pieces, {}, &Fragment::size_m);
    double remaining_kg = mass_kg;
    for (const Fragment& f : pieces) {
        if (f.mass_kg > remaining_kg) continue;
        remaining_kg -= f.mass_kg;
        out.push_back(f);
    }
}

double smallest_size(const Kind& kind, const BreakupLimits& limits) {
    return std::max(limits.min_size_m, kind.size_at(static_cast<double>(limits.max_fragments)));
}

}  // namespace

double explosion_count(double size_m) { return kExplosion.count(size_m); }

double collision_count(double debris_mass_kg, double size_m) { return collision_kind(debris_mass_kg).count(size_m); }

double size_from_mass(double mass_kg) {
    // A sphere of density 92.937 * diameter^-0.74 kg/m^3, which is NASA's fit to
    // real satellites: the bigger they are, the emptier.
    return std::pow(mass_kg * 6.0 / (kPi * 92.937), 1.0 / 2.26);
}

std::vector<Fragment> explode(double mass_kg, bool rocket_body, std::uint32_t seed, const BreakupLimits& limits) {
    Random random(seed);
    std::vector<Fragment> out;
    add_fragments(kExplosion, 1.0, mass_kg, size_from_mass(mass_kg), rocket_body, 0, smallest_size(kExplosion, limits),
                  random, out);
    return out;
}

CollisionOutcome collision_outcome(double target_kg, double projectile_kg, double speed_km_s) {
    const double joules = 0.5 * projectile_kg * square(speed_km_s * 1000.0);
    CollisionOutcome outcome;
    outcome.energy = joules / (target_kg * 1000.0);
    outcome.catastrophic = outcome.energy >= kCatastrophicEnergy;
    outcome.debris_mass_kg = outcome.catastrophic
                                 ? target_kg + projectile_kg
                                 : std::min(projectile_kg * square(speed_km_s), target_kg + projectile_kg);
    return outcome;
}

std::vector<Fragment> collide(double target_kg, bool target_is_rocket_body, double projectile_kg,
                              bool projectile_is_rocket_body, double speed_km_s, std::uint32_t seed,
                              const BreakupLimits& limits) {
    const auto outcome = collision_outcome(target_kg, projectile_kg, speed_km_s);
    if (!(outcome.debris_mass_kg > 0.0)) return {};
    const Kind kind = collision_kind(outcome.debris_mass_kg);
    const double smallest = smallest_size(kind, limits);
    const double from_projectile = std::min(projectile_kg, 0.5 * outcome.debris_mass_kg);
    const double from_target = outcome.debris_mass_kg - from_projectile;

    Random random(seed);
    std::vector<Fragment> out;
    add_fragments(kind, from_target / outcome.debris_mass_kg, from_target, size_from_mass(target_kg),
                  target_is_rocket_body, 0, smallest, random, out);
    add_fragments(kind, from_projectile / outcome.debris_mass_kg, from_projectile, size_from_mass(projectile_kg),
                  projectile_is_rocket_body, 1, smallest, random, out);
    return out;
}

}  // namespace perigee
