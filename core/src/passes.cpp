#include "perigee/passes.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include "perigee/constants.hpp"
#include "perigee/numeric.hpp"
#include "perigee/sun.hpp"

namespace perigee {

namespace {

constexpr double kTimeTolerance = 0.01;  // seconds
constexpr double kVisibilityStep = 10.0;
constexpr double kDarkSkySunElevation = -6.0 * kDegToRad;  // civil twilight

class PassFinder {
public:
    PassFinder(const Sgp4& satellite, const Geodetic& site) : satellite_(satellite), observer_(site) {}

    /// A decayed or invalid state counts as straight down, so it never rises.
    double elevation(UnixTime t) const {
        const auto state = satellite_.at(t);
        return state ? observer_.elevation_of(teme_to_ecef(state->position, t)) : -0.5 * kPi;
    }

    LookAngles look(UnixTime t) const {
        const auto state = satellite_.at(t);
        return state ? observer_.look_at(teme_to_ecef(state->position, t)) : LookAngles{};
    }

    bool visible_at(UnixTime t) const {
        const Vec3 sun = sun_position(t);
        if (observer_.elevation_of(teme_to_ecef(sun, t)) > kDarkSkySunElevation) return false;
        const auto state = satellite_.at(t);
        return state && is_sunlit(state->position, sun);
    }

private:
    const Sgp4& satellite_;
    Observer observer_;
};

}  // namespace

std::vector<Pass> predict_passes(const Sgp4& satellite, const Geodetic& site, UnixTime start, double duration_s,
                                 double min_elevation) {
    const PassFinder finder(satellite, site);
    const auto above = [&](UnixTime t) { return finder.elevation(t) - min_elevation; };
    const UnixTime end = start + duration_s;

    // Sample elevation, and look closer around every local maximum. Sampling
    // for maxima rather than for "above the horizon" means that a short pass
    // that fits between two samples is still found.
    const double step = satellite.is_deep_space() ? 180.0 : 45.0;

    std::vector<Pass> passes;
    std::optional<UnixTime> open_rise;
    std::optional<Minimum> best;  // highest point of the open pass, negated

    const auto close = [&](UnixTime set) {
        const UnixTime peak = best->x;
        const LookAngles top = finder.look(peak);
        Pass p{.rise = *open_rise,
               .peak = peak,
               .set = set,
               .rise_azimuth = finder.look(*open_rise).azimuth,
               .peak_azimuth = top.azimuth,
               .set_azimuth = finder.look(set).azimuth,
               .peak_elevation = top.elevation,
               .peak_range_km = top.range_km};
        // Geostationary "passes" last the whole window, so cap the samples.
        const double check_step = std::max(kVisibilityStep, (set - p.rise) / 500.0);
        for (UnixTime t = p.rise; t <= set && !p.visible; t += check_step) p.visible = finder.visible_at(t);
        passes.push_back(p);
        open_rise.reset();
        best.reset();
    };
    const auto consider = [&](UnixTime t, double value) {
        if (!best || -value < best->value) best = Minimum{t, -value};
    };

    UnixTime t0 = start, t1 = start;
    double f0 = above(t0), f1 = f0;
    if (f1 > 0.0) {
        open_rise = start;
        consider(start, f1);
    }
    while (t1 < end) {
        const UnixTime t2 = std::min(t1 + step, end);
        const double f2 = above(t2);
        if (f1 >= f0 && f1 >= f2 && t0 < t1) {
            const Minimum top = brent_minimize([&](double t) { return -above(t); }, t0, t2, kTimeTolerance);
            if (open_rise) {
                consider(top.x, -top.value);
            } else if (top.value < 0.0 && f1 <= 0.0 && f2 <= 0.0) {
                // The whole pass fits between samples.
                open_rise = bisect(above, t0, top.x, kTimeTolerance);
                consider(top.x, -top.value);
                close(bisect(above, top.x, t2, kTimeTolerance));
            }
        }
        if (f1 <= 0.0 && f2 > 0.0) open_rise = bisect(above, t1, t2, kTimeTolerance);
        if (open_rise && f2 > 0.0) consider(t2, f2);
        if (open_rise && f2 <= 0.0) {
            // If the peak lies in (t1, t2) it has not been refined yet.
            const Minimum top = brent_minimize([&](double t) { return -above(t); }, t1, t2, kTimeTolerance);
            consider(top.x, -top.value);
            close(bisect(above, best->x > t1 ? best->x : t1, t2, kTimeTolerance));
        }
        t0 = t1, f0 = f1;
        t1 = t2, f1 = f2;
    }
    if (open_rise) close(end);
    return passes;
}

}  // namespace perigee
