#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "perigee/sgp4.hpp"

namespace perigee {

/// A close approach between two objects, given by their catalogue indices.
struct Conjunction {
    std::uint32_t first = 0;  // always less than `second` in all-on-all results
    std::uint32_t second = 0;
    UnixTime time = 0.0;  // of closest approach
    double miss_km = 0.0;
    double relative_speed = 0.0;  // km/s
    /// The pair is drifting along together (docked modules, or satellites just
    /// released from one rocket) rather than crossing. Only the closest moment
    /// is reported for such a pair.
    bool co_moving = false;
};

struct TimeWindow {
    UnixTime start = 0.0;
    double duration_s = 0.0;
    UnixTime end() const { return start + duration_s; }
};

/// Checks every pair in `catalog` and returns each approach closer than
/// `threshold_km`, in time order.
///
/// Comparing all pairs directly costs N^2 per time step: 400 million distance
/// checks for 30,000 objects. Instead, at each step the objects are sorted into
/// a grid of cubes big enough that any pair about to meet must be in the same
/// or neighbouring cubes. See docs/ALGORITHMS.md.
std::vector<Conjunction> screen_all(std::span<const Sgp4> catalog, TimeWindow window, double threshold_km);

/// The same as screen_all, with the window shared out between threads.
/// `threads` = 0 uses every core.
std::vector<Conjunction> screen_all_parallel(std::span<const Sgp4> catalog, TimeWindow window, double threshold_km,
                                             unsigned threads = 0);

/// Checks only pairs with one object before index `split` and the other after
/// it, such as a catalogue followed by a cloud of new debris.
std::vector<Conjunction> screen_groups(std::span<const Sgp4> objects, std::size_t split, TimeWindow window,
                                       double threshold_km);

/// Checks one object against the rest. Far faster than screen_all per hour of
/// window, because when two objects are a long way apart it can jump ahead to
/// the earliest time that they could possibly meet.
std::vector<Conjunction> screen_one(std::span<const Sgp4> catalog, std::uint32_t primary, TimeWindow window,
                                    double threshold_km);

/// Combines results from separate windows: sorts by time, removes duplicates
/// and keeps one entry for each co-moving pair.
std::vector<Conjunction> merge_conjunctions(std::vector<Conjunction> found);

/// Upper bound on the chance of collision, for when position uncertainty is
/// unknown (public elements do not include it).
///
/// Taking the uncertainty as a circular Gaussian of width sigma, the chance of
/// passing within `combined_radius_km` is about R^2 / (2 sigma^2) *
/// exp(-d^2 / (2 sigma^2)). It is largest at sigma = d / sqrt(2), which gives
/// (R / d)^2 / e.
double max_collision_probability(double miss_km, double combined_radius_km);

}  // namespace perigee
