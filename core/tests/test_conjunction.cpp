#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>

#include "perigee/conjunction.hpp"
#include "perigee/synthetic.hpp"

using namespace perigee;

namespace {

const UnixTime kStart = from_calendar(2026, 6, 1, 0, 0, 0.0);

std::vector<Sgp4> build(const std::vector<MeanElements>& elements) {
    return {elements.begin(), elements.end()};
}

/// The obvious method, used as the referee: step every pair one second at a
/// time and fit a line through each local minimum. No grid, no interpolation
/// and no shared code with the screener.
std::vector<Conjunction> brute_force(const std::vector<Sgp4>& catalog, double duration, double threshold) {
    const auto n = static_cast<std::uint32_t>(catalog.size());
    std::vector<StateVector> states(n);
    std::vector<Conjunction> found;
    for (double offset = 0.5; offset < duration; offset += 1.0) {
        const UnixTime t = kStart + offset;
        for (std::uint32_t i = 0; i < n; ++i) states[i] = *catalog[i].at(t);
        for (std::uint32_t i = 0; i < n; ++i) {
            for (std::uint32_t j = i + 1; j < n; ++j) {
                const Vec3 d = states[j].position - states[i].position;
                if (norm2(d) > (threshold + 10.0) * (threshold + 10.0)) continue;
                const Vec3 v = states[j].velocity - states[i].velocity;
                const double to_closest = -dot(d, v) / norm2(v);
                if (to_closest < -0.5 || to_closest >= 0.5) continue;
                const double miss = norm(d + v * to_closest);
                if (miss < threshold) found.push_back({i, j, t + to_closest, miss, norm(v), false});
            }
        }
    }
    return found;
}

}  // namespace

TEST_CASE("the grid search finds exactly what brute force finds") {
    // A large threshold gives plenty of approaches from a small catalogue.
    const double threshold = 25.0;
    const double duration = 3 * 3600.0;
    const auto catalog = build(make_synthetic_catalog(700, kStart, 11));
    const auto expected = brute_force(catalog, duration, threshold);
    const auto actual = screen_all(catalog, {kStart, duration}, threshold);
    MESSAGE(expected.size() << " approaches");
    CHECK(expected.size() > 100);

    // Approaches right at the threshold may fall either side of it.
    const auto matches = [](const Conjunction& a, const Conjunction& b) {
        return a.first == b.first && a.second == b.second && std::abs(a.time - b.time) < 0.1 &&
               std::abs(a.miss_km - b.miss_km) < 0.01;
    };
    const auto each_is_in = [&](const auto& these, const auto& those) {
        for (const auto& c : these) {
            if (c.miss_km > threshold - 0.01) continue;
            CAPTURE(c.first);
            CAPTURE(c.second);
            CAPTURE(c.time - kStart);
            CAPTURE(c.miss_km);
            CHECK(std::any_of(those.begin(), those.end(), [&](const auto& o) { return matches(c, o); }));
        }
    };
    each_is_in(expected, actual);
    each_is_in(actual, expected);
}

TEST_CASE("results agree with CelesTrak's SOCRATES service") {
    const std::string folder = TEST_DATA_DIR;
    std::stringstream csv;
    csv << std::ifstream(folder + "/socrates.csv").rdbuf();
    const auto elements = parse_catalog(csv.str());
    const auto catalog = build(elements);
    const auto index_of = [&](int number) {
        const auto it = std::find_if(elements.begin(), elements.end(),
                                     [&](const auto& e) { return e.catalog_number == number; });
        REQUIRE(it != elements.end());
        return static_cast<std::uint32_t>(it - elements.begin());
    };

    std::ifstream expected(folder + "/socrates-expected.txt");
    int a{}, b{}, compared = 0;
    std::string time;
    double miss{}, speed{};
    while (expected >> a >> b >> time >> miss >> speed) {
        const UnixTime t = parse_iso8601(time).value();
        const std::uint32_t first = std::min(index_of(a), index_of(b)), second = std::max(index_of(a), index_of(b));
        const auto found = screen_all(catalog, {t - 60.0, 120.0}, 5.0);
        const auto match = std::find_if(found.begin(), found.end(),
                                        [&](const auto& c) { return c.first == first && c.second == second; });
        CAPTURE(a);
        CAPTURE(b);
        REQUIRE(match != found.end());
        CHECK(std::abs(match->time - t) < 0.002);
        CHECK(std::abs(match->miss_km - miss) < 0.001);  // published to the metre
        CHECK(std::abs(match->relative_speed - speed) < 0.001);
        ++compared;
    }
    CHECK(compared == 27);
}

TEST_CASE("splitting the window between threads changes nothing") {
    const auto catalog = build(make_synthetic_catalog(3000, kStart, 5));
    const TimeWindow window{kStart, 2 * 3600.0};
    const auto whole = screen_all(catalog, window, 10.0);
    const auto split = screen_all_parallel(catalog, window, 10.0, 4);
    CHECK(whole.size() > 50);
    REQUIRE(whole.size() == split.size());
    for (std::size_t i = 0; i < whole.size(); ++i) {
        CHECK(whole[i].first == split[i].first);
        CHECK(whole[i].second == split[i].second);
        CHECK(std::abs(whole[i].time - split[i].time) < 0.01);
    }
}

TEST_CASE("screening one object agrees with screening everything") {
    const auto catalog = build(make_synthetic_catalog(4000, kStart, 9));
    const TimeWindow window{kStart, 6 * 3600.0};
    const auto all = screen_all_parallel(catalog, window, 20.0);
    int compared = 0;
    for (std::uint32_t primary = 0; primary < 40; ++primary) {
        const auto mine = screen_one(catalog, primary, window, 20.0);
        const auto expected = std::count_if(all.begin(), all.end(), [&](const Conjunction& c) {
            return c.first == primary || c.second == primary;
        });
        CAPTURE(primary);
        CHECK(mine.size() == static_cast<std::size_t>(expected));
        for (const auto& c : mine) {
            CHECK(c.first == primary);
            const bool present = std::any_of(all.begin(), all.end(), [&](const Conjunction& a) {
                return a.first == std::min(c.first, c.second) && a.second == std::max(c.first, c.second) &&
                       std::abs(a.time - c.time) < 0.01 && std::abs(a.miss_km - c.miss_km) < 1e-4;
            });
            CHECK(present);
            ++compared;
        }
    }
    MESSAGE(compared << " approaches compared");
    CHECK(compared > 20);
}

TEST_CASE("objects flying together are reported once, as co-moving") {
    auto elements = make_synthetic_catalog(1, kStart, 2);
    elements.push_back(elements[0]);              // docked: the same orbit
    elements.push_back(elements[0]);              // trailing by about 3 km
    elements[2].mean_anomaly += 3.0 / 7000.0;
    const auto catalog = build(elements);
    const auto check = [](const std::vector<Conjunction>& found, std::size_t pairs) {
        REQUIRE(found.size() == pairs);
        for (const auto& c : found) CHECK(c.co_moving);
    };
    check(screen_all(catalog, {kStart, 86400.0}, 5.0), 3);
    check(screen_all_parallel(catalog, {kStart, 86400.0}, 5.0, 3), 3);
    check(screen_one(catalog, 0, {kStart, 86400.0}, 5.0), 2);
}

TEST_CASE("collision probability bound") {
    CHECK(max_collision_probability(1.0, 0.01) == doctest::Approx(1e-4 / std::numbers::e));
    CHECK(max_collision_probability(0.0, 0.01) == 1.0);
    // It really is the maximum over sigma.
    const double d = 0.8, r = 0.01;
    double best = 0.0;
    for (double sigma = 0.05; sigma < 5.0; sigma += 0.001) {
        best = std::max(best, r * r / (2 * sigma * sigma) * std::exp(-d * d / (2 * sigma * sigma)));
    }
    CHECK(max_collision_probability(d, r) == doctest::Approx(best).epsilon(1e-4));
}
