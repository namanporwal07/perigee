#include <doctest.h>

#include "perigee/constants.hpp"
#include "perigee/passes.hpp"
#include "perigee/synthetic.hpp"

using namespace perigee;

namespace {

/// Elevation above `floor`, straight from SGP4.
double height_above(const Sgp4& satellite, const Observer& observer, UnixTime t, double floor) {
    const auto s = satellite.at(t);
    return s ? observer.elevation_of(teme_to_ecef(s->position, t)) - floor : -1.0;
}

}  // namespace

TEST_CASE("predicted passes match a second-by-second search") {
    const UnixTime start = from_calendar(2026, 6, 1, 0, 0, 0.0);
    const Geodetic luxembourg{49.61 * kDegToRad, 6.13 * kDegToRad, 0.3};
    const Observer observer(luxembourg);
    const double floor = 10.0 * kDegToRad;
    constexpr int kSeconds = 86400;

    int compared = 0;
    for (const auto& elements : make_synthetic_catalog(60, start, 7)) {
        const Sgp4 satellite(elements);
        const auto passes = predict_passes(satellite, luxembourg, start, kSeconds, floor);

        struct Interval {
            UnixTime rise, set;
            double top;
        };
        std::vector<Interval> expected;
        bool inside = false;
        for (int i = 0; i <= kSeconds; ++i) {
            const double h = height_above(satellite, observer, start + i, floor);
            if (h > 0.0 && !inside) expected.push_back({start + i, start + i, h});
            inside = h > 0.0;
            if (inside) {
                expected.back().set = start + i;
                expected.back().top = std::max(expected.back().top, h);
            }
        }

        CAPTURE(elements.name);
        REQUIRE(passes.size() == expected.size());
        for (std::size_t i = 0; i < passes.size(); ++i) {
            CHECK(std::abs(passes[i].rise - expected[i].rise) <= 1.1);
            CHECK(std::abs(passes[i].set - expected[i].set) <= 1.1);
            // The true peak falls between whole seconds, so it is a little higher.
            const double extra = passes[i].peak_elevation - floor - expected[i].top;
            CHECK(extra > -1e-6);
            CHECK(extra < 0.01);
            CHECK(passes[i].rise <= passes[i].peak);
            CHECK(passes[i].peak <= passes[i].set);
            ++compared;
        }
    }
    MESSAGE(compared << " passes compared");
    CHECK(compared > 100);
}

TEST_CASE("passes in daylight are not marked visible") {
    // Midday in midsummer: nothing can be seen however bright it is.
    const UnixTime noon = from_calendar(2026, 6, 21, 8, 0, 0.0);
    const Geodetic site{49.61 * kDegToRad, 6.13 * kDegToRad, 0.3};
    int passes = 0;
    for (const auto& elements : make_synthetic_catalog(80, noon, 5)) {
        for (const auto& pass : predict_passes(Sgp4(elements), site, noon, 6 * 3600.0, 0.0)) {
            CHECK_FALSE(pass.visible);
            ++passes;
        }
    }
    CHECK(passes > 50);
}
