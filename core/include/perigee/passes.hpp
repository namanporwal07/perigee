#pragma once

#include <vector>

#include "perigee/frames.hpp"
#include "perigee/sgp4.hpp"

namespace perigee {

/// One pass of a satellite over an observer.
struct Pass {
    UnixTime rise = 0.0;
    UnixTime peak = 0.0;
    UnixTime set = 0.0;
    double rise_azimuth = 0.0;
    double peak_azimuth = 0.0;
    double set_azimuth = 0.0;
    double peak_elevation = 0.0;
    double peak_range_km = 0.0;
    /// True if at some point in the pass the satellite is in sunlight while the
    /// observer's sky is dark, so that it could be seen by eye.
    bool visible = false;
};

/// Finds every pass that peaks above `min_elevation` (radians) between `start`
/// and `start + duration_s`. Rise and set are where the satellite crosses
/// `min_elevation`. A pass cut off by the window starts or ends at its edge.
std::vector<Pass> predict_passes(const Sgp4& satellite, const Geodetic& site, UnixTime start, double duration_s,
                                 double min_elevation);

}  // namespace perigee
