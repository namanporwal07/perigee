#pragma once

#include <cmath>
#include <cstdint>
#include <random>

#include "perigee/constants.hpp"
#include "perigee/vec3.hpp"

namespace perigee {

/// Repeatable random numbers. The standard distributions differ between
/// compilers, so these are built straight from the generator, which makes the
/// same seed give the same result everywhere.
class Random {
public:
    explicit Random(std::uint32_t seed) : engine_(seed) {}

    double uniform(double lo, double hi) { return lo + (hi - lo) * (engine_() / 4294967296.0); }

    /// Box-Muller transform.
    double normal(double mean, double sigma) {
        const double u = 1.0 - uniform(0.0, 1.0);  // never zero, so the log is safe
        const double angle = uniform(0.0, kTwoPi);
        return mean + sigma * std::sqrt(-2.0 * std::log(u)) * std::cos(angle);
    }

    /// Unit vector with every direction equally likely.
    Vec3 direction() {
        const double z = uniform(-1.0, 1.0);
        const double angle = uniform(0.0, kTwoPi);
        const double r = std::sqrt(1.0 - z * z);
        return {r * std::cos(angle), r * std::sin(angle), z};
    }

private:
    std::mt19937 engine_;
};

}  // namespace perigee
