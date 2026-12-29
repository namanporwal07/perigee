#include "perigee/synthetic.hpp"

#include <cmath>
#include <random>

#include "perigee/constants.hpp"

namespace perigee {

namespace {

/// The standard distributions differ between compilers, so numbers are drawn
/// straight from the generator to give the same catalogue everywhere.
class Random {
public:
    explicit Random(std::uint32_t seed) : engine_(seed) {}
    double uniform(double lo, double hi) { return lo + (hi - lo) * (engine_() / 4294967296.0); }

private:
    std::mt19937 engine_;
};

struct Shape {
    double perigee_km, apogee_km, inclination_deg;
};

Shape draw_shape(Random& random) {
    const double kind = random.uniform(0.0, 1.0);
    if (kind < 0.55) {  // broadband constellation shells
        constexpr double kShells[][2] = {{550.0, 53.0}, {540.0, 53.2}, {570.0, 70.0}, {560.0, 97.6}, {1200.0, 87.9}};
        const auto& shell = kShells[static_cast<int>(random.uniform(0.0, 5.0))];
        const double altitude = shell[0] + random.uniform(-3.0, 3.0);
        return {altitude, altitude + random.uniform(0.0, 3.0), shell[1] + random.uniform(-0.05, 0.05)};
    }
    if (kind < 0.92) {  // debris and older satellites
        const double altitude = random.uniform(400.0, 1500.0);
        return {altitude, altitude + random.uniform(0.0, 300.0), random.uniform(50.0, 105.0)};
    }
    if (kind < 0.95) {  // navigation
        const double altitude = random.uniform(19000.0, 23500.0);
        return {altitude, altitude + random.uniform(0.0, 200.0), random.uniform(54.0, 65.0)};
    }
    if (kind < 0.98) {  // geostationary
        const double altitude = 35786.0 + random.uniform(-15.0, 15.0);
        return {altitude, altitude + random.uniform(0.0, 10.0), random.uniform(0.01, 6.0)};
    }
    return {random.uniform(250.0, 1500.0), random.uniform(20000.0, 39000.0), random.uniform(5.0, 65.0)};
}

}  // namespace

std::vector<MeanElements> make_synthetic_catalog(std::size_t count, UnixTime epoch, std::uint32_t seed) {
    Random random(seed);
    std::vector<MeanElements> catalog;
    catalog.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const Shape shape = draw_shape(random);
        const double rp = shape.perigee_km + wgs72::kEarthRadiusKm;
        const double ra = shape.apogee_km + wgs72::kEarthRadiusKm;
        const double a = 0.5 * (rp + ra);

        MeanElements e;
        e.name = "SYNTHETIC " + std::to_string(i + 1);
        e.international_designator = "2000-001A";
        e.catalog_number = static_cast<int>(i + 1);
        e.epoch = epoch - random.uniform(0.0, kSecondsPerDay);
        e.mean_motion = std::sqrt(wgs72::kMu / (a * a * a)) * 60.0;
        e.eccentricity = (ra - rp) / (ra + rp);
        e.inclination = shape.inclination_deg * kDegToRad;
        e.raan = random.uniform(0.0, kTwoPi);
        e.argument_of_perigee = random.uniform(0.0, kTwoPi);
        e.mean_anomaly = random.uniform(0.0, kTwoPi);
        e.bstar = shape.perigee_km < 2000.0 ? random.uniform(1e-5, 3e-4) : 0.0;
        catalog.push_back(std::move(e));
    }
    return catalog;
}

}  // namespace perigee
