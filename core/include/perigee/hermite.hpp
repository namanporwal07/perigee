#pragma once

#include <vector>

#include "perigee/sgp4.hpp"

namespace perigee {

/// Weights of a cubic Hermite segment: the unique cubic that matches position
/// and velocity at both ends.
///
/// With exact end velocities the error is at most h^4 / 384 * |d4r/dt4|, about
/// 0.4 m for a low orbit and h = 60 s. In practice it is up to about 12 m,
/// because the velocity SGP4 reports is not quite the derivative of its
/// position. Either way it is tiny next to SGP4's own error, so SGP4 only has
/// to run once a minute and everything in between is almost free.
struct HermiteWeights {
    double p0, v0, p1, v1;

    /// `s` in [0, 1] along a segment lasting `h` seconds.
    static constexpr HermiteWeights position(double s, double h) {
        const double s2 = s * s, s3 = s2 * s;
        return {2.0 * s3 - 3.0 * s2 + 1.0, (s3 - 2.0 * s2 + s) * h, -2.0 * s3 + 3.0 * s2, (s3 - s2) * h};
    }
    static constexpr HermiteWeights velocity(double s, double h) {
        const double s2 = s * s;
        return {(6.0 * s2 - 6.0 * s) / h, 3.0 * s2 - 4.0 * s + 1.0, (6.0 * s - 6.0 * s2) / h, 3.0 * s2 - 2.0 * s};
    }

    constexpr Vec3 apply(const StateVector& a, const StateVector& b) const {
        return a.position * p0 + a.velocity * v0 + b.position * p1 + b.velocity * v1;
    }
};

/// One satellite's trajectory sampled at regular nodes, for repeated lookups.
class Ephemeris {
public:
    static constexpr double kNodeSpacing = 60.0;  // seconds

    /// Covers [start, end]. If the model fails part way (the object decays),
    /// the table simply stops there.
    Ephemeris(const Sgp4& satellite, UnixTime start, UnixTime end);

    /// Last time that can be looked up; before `start` if there is no data.
    UnixTime valid_until() const { return start_ + (static_cast<double>(nodes_.size()) - 1.0) * kNodeSpacing; }

    /// `t` must lie within [start, valid_until()].
    StateVector at(UnixTime t) const;

private:
    UnixTime start_;
    std::vector<StateVector> nodes_;
};

}  // namespace perigee
