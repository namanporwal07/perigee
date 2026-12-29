#include <doctest.h>

#include "perigee/constants.hpp"
#include "perigee/frames.hpp"
#include "perigee/sun.hpp"

using namespace perigee;

TEST_CASE("calendar and ISO 8601 conversions agree") {
    const UnixTime t = from_calendar(2026, 12, 29, 13, 24, 0.25);
    CHECK(t == 1798550640.25);
    CHECK(format_iso8601(t) == "2026-12-29T13:24:00.250Z");
    CHECK(parse_iso8601("2026-12-29T13:24:00.250Z") == t);
    CHECK(parse_iso8601("2026-12-29 13:24:00") == t - 0.25);
    for (const char* bad : {"", "2026-12-29", "2026-13-29T00:00:00", "2026-02-30T00:00:00", "2026-12-29T13:24:00.",
                            "2026-12-29T25:00:00", "2026-12-29T13:24:00+01"}) {
        CAPTURE(bad);
        CHECK_FALSE(parse_iso8601(bad));
    }
}

TEST_CASE("sidereal time matches Vallado's example 3-5") {
    // 1992 August 20, 12:14 UT1: 152.578787810 degrees.
    CHECK(gmst(from_calendar(1992, 8, 20, 12, 14, 0.0)) * kRadToDeg == doctest::Approx(152.578787810).epsilon(1e-8));
}

TEST_CASE("geodetic coordinates survive a round trip, including at the poles") {
    for (double lat : {-90.0, -51.5, 0.0, 0.001, 49.6, 89.9999, 90.0}) {
        for (double lon : {-179.0, -0.1, 0.0, 6.13, 180.0}) {
            for (double alt : {0.0, 0.4, 420.0, 35786.0}) {
                CAPTURE(lat);
                CAPTURE(lon);
                CAPTURE(alt);
                const Geodetic in{lat * kDegToRad, lon * kDegToRad, alt};
                const Vec3 r = geodetic_to_ecef(in);
                const Geodetic out = ecef_to_geodetic(r);
                CHECK(std::abs(out.latitude - in.latitude) < 1e-9);
                CHECK(std::abs(out.altitude_km - alt) < 1e-6);
                CHECK(norm(geodetic_to_ecef(out) - r) < 1e-5);
            }
        }
    }
}

TEST_CASE("look angles point the right way") {
    const Observer equator({0.0, 0.0, 0.0});
    const Vec3 here = equator.ecef();
    const auto up = equator.look_at(here + Vec3{100, 0, 0});
    CHECK(up.elevation * kRadToDeg == doctest::Approx(90.0));
    CHECK(up.range_km == doctest::Approx(100.0));
    CHECK(equator.look_at(here + Vec3{0, 100, 0}).azimuth * kRadToDeg == doctest::Approx(90.0));    // east
    CHECK(equator.look_at(here + Vec3{0, 0, -100}).azimuth * kRadToDeg == doctest::Approx(180.0));  // south
    CHECK(equator.look_at(here + Vec3{0, -100, 0}).azimuth * kRadToDeg == doctest::Approx(270.0));  // west
}

TEST_CASE("the Sun is where the almanac says") {
    // Vallado example 5-1, 2006 April 2 00:00 UTC, in AU.
    const Vec3 sun = sun_position(from_calendar(2006, 4, 2, 0, 0, 0.0)) / kAstronomicalUnitKm;
    CHECK(sun.x == doctest::Approx(0.9771945).epsilon(2e-4));
    CHECK(sun.y == doctest::Approx(0.1924424).epsilon(2e-3));
    CHECK(sun.z == doctest::Approx(0.0834308).epsilon(2e-3));
}

TEST_CASE("satellites behind the Earth are in shadow") {
    const Vec3 sun{kAstronomicalUnitKm, 0, 0};
    CHECK(is_sunlit({7000, 0, 0}, sun));
    CHECK(is_sunlit({0, 7000, 0}, sun));
    CHECK_FALSE(is_sunlit({-7000, 0, 0}, sun));
    CHECK_FALSE(is_sunlit({-42164, 0, 0}, sun));  // geostationary eclipse
    CHECK(is_sunlit({-42164, 7000, 0}, sun));
}
