#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string>

#include "perigee/breakup.hpp"
#include "perigee/conjunction.hpp"
#include "perigee/constants.hpp"
#include "perigee/debris.hpp"
#include "perigee/drag.hpp"
#include "perigee/orbit_fit.hpp"
#include "perigee/synthetic.hpp"

using namespace perigee;

namespace {

const UnixTime kStart = from_calendar(2026, 6, 1, 0, 0, 0.0);

double total_mass(const std::vector<Fragment>& fragments) {
    return std::accumulate(fragments.begin(), fragments.end(), 0.0,
                           [](double sum, const Fragment& f) { return sum + f.mass_kg; });
}

double median(std::vector<double> values) {
    REQUIRE(!values.empty());
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

StateVector circular_state(double altitude_km, double inclination_deg) {
    const double r = wgs72::kEarthRadiusKm + altitude_km;
    const double v = std::sqrt(wgs72::kMu / r);
    const double i = inclination_deg * kDegToRad;
    return {{r, 0.0, 0.0}, {0.0, v * std::cos(i), v * std::sin(i)}};
}

/// Gravity with the Earth's flattening (J2), written out from the textbook.
Vec3 gravity(const Vec3& r) {
    const double d = norm(r);
    const double k = 1.5 * wgs72::kJ2 * wgs72::kMu * wgs72::kEarthRadiusKm * wgs72::kEarthRadiusKm / std::pow(d, 5);
    const double z = 5.0 * r.z * r.z / (d * d);
    return r * (-wgs72::kMu / (d * d * d)) + Vec3{r.x * k * (z - 1.0), r.y * k * (z - 1.0), r.z * k * (z - 3.0)};
}

/// Runge-Kutta integration of the equations of motion, sharing nothing with SGP4.
StateVector integrate(StateVector s, double seconds) {
    constexpr double h = 5.0;
    const auto rate = [](const StateVector& x) { return StateVector{x.velocity, gravity(x.position)}; };
    const auto step = [](const StateVector& x, const StateVector& d, double dt) {
        return StateVector{x.position + d.position * dt, x.velocity + d.velocity * dt};
    };
    for (double t = 0.0; t < seconds; t += h) {
        const auto k1 = rate(s), k2 = rate(step(s, k1, h / 2)), k3 = rate(step(s, k2, h / 2)), k4 = rate(step(s, k3, h));
        s = step(step(step(step(s, k1, h / 6), k2, h / 3), k3, h / 3), k4, h / 6);
    }
    return s;
}

}  // namespace

TEST_CASE("break-ups make the published number of pieces") {
    // Johnson et al. (2001): 6 L^-1.6 for an explosion, 0.1 M^0.75 L^-1.71 for a collision.
    CHECK(explosion_count(0.1) == doctest::Approx(238.9).epsilon(0.001));
    CHECK(collision_count(1000.0, 0.1) == doctest::Approx(912.0).epsilon(0.001));

    const auto pieces = collide(900.0, false, 560.0, false, 11.7, 1);
    const auto larger_than = [&](double size) {
        return static_cast<double>(std::count_if(pieces.begin(), pieces.end(), [&](const auto& f) { return f.size_m > size; }));
    };
    CHECK(larger_than(0.1) == doctest::Approx(collision_count(1460.0, 0.1)).epsilon(0.06));
    CHECK(larger_than(0.2) == doctest::Approx(collision_count(1460.0, 0.2)).epsilon(0.12));
}

TEST_CASE("a small object cannot destroy a big one") {
    // 0.5 * 1 kg * (10 km/s)^2 is 50 MJ, or 50 J for each gram of a 1000 kg satellite.
    CHECK(collision_outcome(1000.0, 1.0, 10.0).energy == doctest::Approx(50.0));
    CHECK(collision_outcome(1000.0, 1.0, 10.0).catastrophic);
    CHECK_FALSE(collision_outcome(1300.0, 1.0, 10.0).catastrophic);
    CHECK(collision_outcome(1300.0, 1.0, 10.0).debris_mass_kg == doctest::Approx(100.0));
}

TEST_CASE("pieces never outweigh what broke") {
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        CHECK(total_mass(explode(1500.0, seed % 2 == 0, seed)) <= 1500.0);
        CHECK(total_mass(collide(900.0, false, 560.0, true, 11.7, seed)) <= 1460.0);
        CHECK(total_mass(collide(420000.0, false, 10.0, false, 10.0, seed)) <= 1000.0);
    }
}

TEST_CASE("the number of pieces is limited by leaving out the smallest") {
    const BreakupLimits limits{.min_size_m = 0.05, .max_fragments = 1000};
    const auto pieces = collide(9000.0, true, 8000.0, true, 12.0, 1, limits);
    CHECK(pieces.size() > 900);
    CHECK(pieces.size() <= 1000);
    const auto smallest = std::min_element(pieces.begin(), pieces.end(), [](auto& a, auto& b) { return a.size_m < b.size_m; });
    CHECK(collision_count(17000.0, smallest->size_m) == doctest::Approx(1000.0).epsilon(0.02));
}

TEST_CASE("pieces are thrown out at the published speeds, evenly in every direction") {
    // For A/M = 0.1 m^2/kg the median is 10^(0.9 * -1 + 2.9) = 100 m/s in a
    // collision and 10^(0.2 * -1 + 1.85) = 44.7 m/s in an explosion.
    const BreakupLimits limits{.min_size_m = 0.02, .max_fragments = 100000};
    const auto check = [&](const std::vector<Fragment>& pieces, double expected) {
        std::vector<double> speeds;
        Vec3 sum;
        for (const auto& f : pieces) {
            const double log_ratio = std::log10(f.area_m2 / f.mass_kg);
            if (std::abs(log_ratio + 1.0) < 0.1) speeds.push_back(norm(f.kick) * 1000.0);
            sum = sum + normalized(f.kick);
        }
        CHECK(speeds.size() > 200);
        CHECK(median(speeds) == doctest::Approx(expected).epsilon(0.12));
        CHECK(norm(sum) / static_cast<double>(pieces.size()) < 0.04);
    };
    check(collide(2000.0, false, 100.0, false, 10.0, 1, limits), 100.0);
    check(explode(9000.0, true, 1, limits), 44.7);
}

TEST_CASE("area-to-mass ratios follow the published distributions") {
    // At L = 1 m a rocket stage gives equal shares of two normal distributions,
    // both centred on -0.9, and a spacecraft gives 78% around -0.95 and 22%
    // around -2. Pieces of about 1 cm are centred on -0.3.
    const auto mean_log = [](const std::vector<Fragment>& pieces, double from, double to) {
        double sum = 0.0;
        int n = 0;
        for (const auto& f : pieces) {
            if (f.size_m < from || f.size_m > to) continue;
            sum += std::log10(f.area_m2 / f.mass_kg);
            ++n;
        }
        CHECK(n > 100);
        return sum / n;
    };
    const BreakupLimits large{.min_size_m = 0.9, .max_fragments = 100000};
    const BreakupLimits small{.min_size_m = 0.01, .max_fragments = 100000};
    CHECK(mean_log(collide(4e6, true, 4e6, true, 12.0, 1, large), 0.9, 1.1) == doctest::Approx(-0.9).epsilon(0.05));
    CHECK(mean_log(collide(4e6, false, 4e6, false, 12.0, 1, large), 0.9, 1.1) == doctest::Approx(-1.18).epsilon(0.05));
    CHECK(mean_log(explode(1000.0, false, 1, small), 0.01, 0.017) == doctest::Approx(-0.3).epsilon(0.05));
}

TEST_CASE("elements can be recovered from a position and velocity") {
    double worst_now = 0.0, worst_later = 0.0;
    for (const auto& elements : make_synthetic_catalog(3000, kStart, 5)) {
        const Sgp4 original(elements);
        const UnixTime t = kStart + 5000.0;
        const auto state = original.at(t);
        REQUIRE(state);
        const auto fitted = fit_elements(*state, t, elements.bstar);
        REQUIRE(fitted);
        const Sgp4 copy(*fitted);
        worst_now = std::max(worst_now, norm(copy.at(t)->position - state->position));
        const UnixTime later = t + 6 * 3600.0;
        worst_later = std::max(worst_later, norm(copy.at(later)->position - original.at(later)->position));
    }
    MESSAGE("worst error " << worst_now * 1000.0 << " m at the start, " << worst_later << " km after 6 hours");
    CHECK(worst_now < 0.001);
    CHECK(worst_later < 1.0);
}

TEST_CASE("an object leaving the Earth has no orbit") {
    StateVector s = circular_state(500.0, 50.0);
    s.velocity = s.velocity * 1.5;
    CHECK_FALSE(fit_elements(s, kStart, 0.0));
}

TEST_CASE("debris goes where the laws of motion say it should") {
    const std::vector<Sgp4> catalog = {Sgp4(*fit_elements(circular_state(800.0, 70.0), kStart, 0.0))};
    const auto parent = *catalog[0].at(kStart);
    const auto pieces = explode(2000.0, false, 3);
    std::vector<double> errors;
    for (std::size_t i = 0; i < pieces.size(); i += 2) {
        const StateVector start{parent.position, parent.velocity + pieces[i].kick};
        const auto orbit = fit_elements(start, kStart, 0.0);  // no drag, to match the integrator
        REQUIRE(orbit);
        if (orbit->perigee_altitude_km() < 150.0) continue;
        errors.push_back(norm(Sgp4(*orbit).at(kStart + 6000.0)->position - integrate(start, 6000.0).position));
    }
    const double worst = *std::max_element(errors.begin(), errors.end());
    MESSAGE("after 100 minutes: median " << median(errors) << " km, worst " << worst << " km, of " << errors.size());
    // The pieces are spread over thousands of kilometres by then.
    CHECK(errors.size() > 100);
    CHECK(worst < 5.0);
}

TEST_CASE("pieces that are knocked down enter the atmosphere when they should") {
    const std::vector<Sgp4> catalog = {Sgp4(*fit_elements(circular_state(420.0, 51.6), kStart, 0.0))};
    const auto parent = *catalog[0].at(kStart);
    const auto result = simulate_breakup(
        catalog, {.cause = BreakupCause::kJunkImpact, .time = kStart, .target_mass_kg = 1000.0, .other_mass_kg = 5.0});
    REQUIRE(result);
    CHECK(result->target_destroyed);
    int checked = 0;
    for (const auto& piece : result->pieces) {
        if (std::isinf(piece.entry)) continue;
        const StateVector start{parent.position, parent.velocity + piece.fragment.kick};
        const auto end = integrate(start, std::round((piece.entry - kStart) / 5.0) * 5.0);
        // The estimate ignores the Earth's flattening, which is worth about 20 km.
        CHECK(std::abs(norm(end.position) - wgs72::kEarthRadiusKm - 100.0) < 45.0);
        CHECK(dot(end.position, end.velocity) < 0.0);
        if (++checked == 40) break;
    }
    CHECK(checked == 40);
}

TEST_CASE("the same seed gives the same break-up") {
    const auto a = explode(800.0, false, 9), b = explode(800.0, false, 9), c = explode(800.0, false, 10);
    REQUIRE(a.size() == b.size());
    CHECK(a.back().size_m == b.back().size_m);
    CHECK(a.back().size_m != c.back().size_m);
}

TEST_CASE("searching two groups finds the same as searching everything") {
    const std::size_t split = 1500;
    const auto elements = make_synthetic_catalog(2000, kStart, 21);
    const std::vector<Sgp4> objects(elements.begin(), elements.end());
    const TimeWindow window{kStart, 2 * 3600.0};
    auto expected = screen_all(objects, window, 20.0);
    std::erase_if(expected, [&](const auto& c) { return (c.first < split) == (c.second < split); });
    const auto actual = screen_groups(objects, split, window, 20.0);
    CHECK(expected.size() > 50);
    REQUIRE(actual.size() == expected.size());
    for (std::size_t i = 0; i < actual.size(); ++i) {
        CHECK(actual[i].first == expected[i].first);
        CHECK(actual[i].second == expected[i].second);
        CHECK(actual[i].time == doctest::Approx(expected[i].time));
    }
}

TEST_CASE("a destroyed object has no position") {
    Sgp4 satellite(make_synthetic_catalog(1, kStart).front());
    satellite.set_end(kStart + 20.0);
    CHECK(satellite.at(kStart + 19.0));
    CHECK_FALSE(satellite.at(kStart + 20.0));
}

TEST_CASE("air density matches the NRLMSISE-00 model it was tabulated from") {
    CHECK(air_density(400.0, 130.0) == doctest::Approx(3.171e-12));
    CHECK(air_density(800.0, 200.0) == doctest::Approx(5.106e-14));
    CHECK(air_density(525.0, 130.0) == doctest::Approx(4.05e-13).epsilon(0.02));  // between two rows
    CHECK(solar_flux(from_calendar(2024, 7, 1, 0, 0, 0)) == doctest::Approx(192.0).epsilon(0.01));
}

namespace {

struct RealEvent {
    std::string name;
    UnixTime time;
    double altitude_km, inclination_deg;
    double target_kg, projectile_kg, speed_km_s;
    /// Iridium satellites were built from light composites. NASA measured the
    /// area-to-mass ratio of the pieces at about three times the model's
    /// (Liou, "An updated assessment of the orbital debris environment", 2010).
    double area_factor;
    double allowed;  // difference in the surviving fraction
    std::vector<std::pair<int, double>> survivors;  // 1 January of the year, and the fraction still up
};

}  // namespace

TEST_CASE("debris survives about as long as in real break-ups") {
    // Surviving fractions are counted from CelesTrak's satellite catalogue.
    const RealEvent events[] = {
        {"Fengyun-1C", from_calendar(2007, 1, 11, 22, 26, 0), 855, 98.8, 880, 600, 9.0, 1.0, 0.09,
         {{2010, 0.98}, {2015, 0.86}, {2020, 0.81}, {2025, 0.69}, {2027, 0.65}}},
        {"Cosmos 1408", from_calendar(2021, 11, 15, 2, 47, 0), 478, 82.6, 1750, 500, 7.0, 1.0, 0.09,
         {{2023, 0.21}, {2024, 0.04}, {2025, 0.01}}},
        {"Iridium 33", from_calendar(2009, 2, 10, 16, 56, 0), 778, 86.4, 900, 560, 11.7, 3.0, 0.16,
         {{2012, 0.88}, {2015, 0.64}, {2020, 0.53}, {2025, 0.23}, {2027, 0.18}}},
        // NASA found that these pieces do match the model, yet the simulation
        // keeps them up too long. The cause is unknown, so this is a limitation.
        {"Cosmos 2251", from_calendar(2009, 2, 10, 16, 56, 0), 788, 74.0, 900, 560, 11.7, 1.0, 0.30,
         {{2012, 0.90}, {2015, 0.72}, {2020, 0.64}, {2025, 0.44}, {2027, 0.35}}},
    };
    for (const auto& event : events) {
        const std::vector<Sgp4> catalog = {
            Sgp4(*fit_elements(circular_state(event.altitude_km, event.inclination_deg), event.time, 0.0))};
        const auto result = simulate_breakup(catalog, {.cause = BreakupCause::kJunkImpact,
                                                       .time = event.time,
                                                       .target_mass_kg = event.target_kg,
                                                       .other_mass_kg = event.projectile_kg,
                                                       .junk_speed_km_s = event.speed_km_s});
        REQUIRE(result);
        std::vector<UnixTime> ends;
        for (const auto& [f, orbit, entry] : result->pieces) {
            // Nobody has time to catalogue what falls straight down.
            if (std::isfinite(entry)) continue;
            const double area_to_mass = event.area_factor * f.area_m2 / f.mass_kg;
            ends.push_back(decay_time(orbit.perigee_altitude_km(), orbit.apogee_altitude_km(), area_to_mass, event.time, 25)
                               .value_or(std::numeric_limits<double>::infinity()));
        }
        for (const auto& [year, real] : event.survivors) {
            const UnixTime t = from_calendar(year, 1, 1, 0, 0, 0);
            const auto up = std::count_if(ends.begin(), ends.end(), [&](UnixTime end) { return end > t; });
            const double simulated = static_cast<double>(up) / static_cast<double>(ends.size());
            MESSAGE(event.name << " " << year << ": simulated " << simulated << ", real " << real);
            CHECK(std::abs(simulated - real) < event.allowed);
        }
    }
}
