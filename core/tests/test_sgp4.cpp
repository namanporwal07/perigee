#include <doctest.h>

#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

#include "perigee/hermite.hpp"
#include "perigee/sgp4.hpp"
#include "perigee/synthetic.hpp"

using namespace perigee;

namespace {

std::ifstream open_data(const std::string& name) {
    std::ifstream file(std::string(TEST_DATA_DIR) + "/" + name);
    REQUIRE_MESSAGE(file.is_open(), "missing test data: " << name);
    return file;
}

/// Reads the next satellite from the verification file.
bool next_case(std::istream& tles, MeanElements& elements) {
    std::string line, line1;
    while (std::getline(tles, line)) {
        if (line.starts_with("1 ")) line1 = line;
        if (line.starts_with("2 ")) {
            // Three of the cases are made up and have wrong checksums, so leave
            // that column out.
            const auto parsed = parse_tle(line1.substr(0, 68), line.substr(0, 68));
            REQUIRE_MESSAGE(parsed, line);
            elements = *parsed;
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("SGP4 reproduces the published verification vectors") {
    auto tles = open_data("sgp4-ver.tle");
    auto expected = open_data("sgp4-ver-expected.txt");

    MeanElements elements;
    std::optional<Sgp4> satellite;
    int satellites = 0, states = 0;
    double worst_position = 0.0, worst_velocity = 0.0;
    std::string line;
    while (std::getline(expected, line)) {
        std::istringstream fields(line);
        if (line.find("xx") != std::string::npos) {
            int number{};
            fields >> number;
            REQUIRE(next_case(tles, elements));
            REQUIRE(elements.catalog_number == number);
            satellite.emplace(elements);
            ++satellites;
            continue;
        }
        double minutes{};
        Vec3 r, v;
        if (!(fields >> minutes >> r.x >> r.y >> r.z >> v.x >> v.y >> v.z)) continue;
        // Case 33334 is meant to fail. Its one row just repeats the final state
        // of the satellite before it.
        if (elements.catalog_number == 33334) continue;
        StateVector s;
        CAPTURE(elements.catalog_number);
        CAPTURE(minutes);
        const Sgp4Error error = satellite->propagate(minutes, s);
        REQUIRE(error == Sgp4Error::kNone);
        CHECK(norm(s.position - r) < 1e-4);  // 10 cm
        CHECK(norm(s.velocity - v) < 1e-6);
        worst_position = std::max(worst_position, norm(s.position - r));
        worst_velocity = std::max(worst_velocity, norm(s.velocity - v));
        ++states;
    }
    MESSAGE(satellites << " satellites, " << states << " states, worst error " << worst_position * 1e6 << " mm and "
                       << worst_velocity * 1e6 << " mm/s");
    CHECK(satellites == 33);
    CHECK(states > 600);
}

TEST_CASE("SGP4 reports failures instead of returning nonsense") {
    auto tles = open_data("sgp4-ver.tle");
    MeanElements elements;
    StateVector s;
    int checked = 0;
    while (next_case(tles, elements)) {
        const Sgp4 satellite(elements);
        if (elements.catalog_number == 33333) {
            CHECK(satellite.propagate(150.0, s) == Sgp4Error::kSemiLatusRectum);
            ++checked;
        }
        if (elements.catalog_number == 33334) {
            CHECK(satellite.propagate(0.0, s) == Sgp4Error::kPerturbedEccentricity);
            ++checked;
        }
        if (elements.catalog_number == 28872) {  // decayed within the hour
            CHECK(satellite.propagate(0.0, s) == Sgp4Error::kNone);
            CHECK(satellite.propagate(60.0, s) != Sgp4Error::kNone);
            CHECK_FALSE(satellite.at(elements.epoch + 3600.0));
            ++checked;
        }
    }
    CHECK(checked == 3);
}

TEST_CASE("the reported velocity is the rate of change of position") {
    const auto catalog = make_synthetic_catalog(500, from_calendar(2026, 1, 1, 0, 0, 0.0));
    for (const auto& elements : catalog) {
        const Sgp4 satellite(elements);
        const UnixTime t = elements.epoch + 40000.0;
        const auto before = satellite.at(t - 0.5), now = satellite.at(t), after = satellite.at(t + 0.5);
        REQUIRE((before && now && after));
        CHECK(norm((after->position - before->position) - now->velocity) < 0.02);
    }
}

TEST_CASE("no object ever exceeds its speed bound") {
    const auto catalog = make_synthetic_catalog(500, from_calendar(2026, 1, 1, 0, 0, 0.0));
    for (const auto& elements : catalog) {
        const Sgp4 satellite(elements);
        double fastest = 0.0;
        for (double t = 0.0; t < 14 * 86400.0; t += 977.0) {
            if (const auto s = satellite.at(elements.epoch + t)) fastest = std::max(fastest, norm(s->velocity));
        }
        CHECK(fastest < satellite.max_speed());
    }
}

TEST_CASE("interpolating between one-minute states stays within metres of SGP4") {
    const auto catalog = make_synthetic_catalog(500, from_calendar(2026, 1, 1, 0, 0, 0.0));
    double worst = 0.0;
    for (const auto& elements : catalog) {
        const Sgp4 satellite(elements);
        const Ephemeris table(satellite, elements.epoch, elements.epoch + 7200.0);
        for (double t = 0.0; t < 7200.0; t += 13.0) {
            const auto exact = satellite.at(elements.epoch + t);
            REQUIRE(exact);
            worst = std::max(worst, norm(table.at(elements.epoch + t).position - exact->position));
        }
    }
    MESSAGE("worst interpolation error " << worst * 1000.0 << " m");
    CHECK(worst < 0.05);
}
