#include <doctest.h>

#include <string>

#include "perigee/constants.hpp"
#include "perigee/elements.hpp"
#include "perigee/synthetic.hpp"

using namespace perigee;

namespace {
const std::string kIss1 = "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927";
const std::string kIss2 = "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537";
}  // namespace

TEST_CASE("a TLE is read field by field") {
    const auto e = parse_tle(kIss1, kIss2, "ISS (ZARYA)   ");
    REQUIRE(e);
    CHECK(e->name == "ISS (ZARYA)");
    CHECK(e->catalog_number == 25544);
    CHECK(e->international_designator == "1998-067A");
    CHECK(e->inclination * kRadToDeg == doctest::Approx(51.6416));
    CHECK(e->raan * kRadToDeg == doctest::Approx(247.4627));
    CHECK(e->eccentricity == doctest::Approx(0.0006703));
    CHECK(e->bstar == doctest::Approx(-0.11606e-4));
    CHECK(e->mean_motion * kMinutesPerDay / kTwoPi == doctest::Approx(15.72125391));
    CHECK(format_iso8601(e->epoch) == "2008-09-20T12:25:40.104Z");
    CHECK(e->perigee_altitude_km() == doctest::Approx(350.0).epsilon(0.02));
}

TEST_CASE("damaged TLEs are rejected") {
    std::string flipped = kIss2;
    flipped[10] = '2';
    CHECK_FALSE(parse_tle(kIss1, flipped));          // checksum
    CHECK_FALSE(parse_tle(kIss2, kIss1));            // wrong order
    CHECK_FALSE(parse_tle(kIss1.substr(0, 40), kIss2));  // truncated
    CHECK_FALSE(parse_tle("", ""));
}

TEST_CASE("Alpha-5 catalogue numbers skip the letters I and O") {
    const auto number = [](const std::string& code) {
        // No checksum column, so none is verified.
        const auto e = parse_tle("1 " + code + kIss1.substr(7, 61), "2 " + code + kIss2.substr(7, 61));
        return e ? e->catalog_number : -1;
    };
    CHECK(number("A0000") == 100000);
    CHECK(number("H9999") == 179999);
    CHECK(number("J0000") == 180000);
    CHECK(number("P0000") == 230000);
    CHECK(number("Z9999") == 339999);
    CHECK(number("I0000") == -1);
}

TEST_CASE("OMM CSV accepts six-digit numbers, quoting and reordered columns") {
    const std::string csv =
        "OBJECT_NAME,OBJECT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,RA_OF_ASC_NODE,ARG_OF_PERICENTER,"
        "MEAN_ANOMALY,EPHEMERIS_TYPE,CLASSIFICATION_TYPE,NORAD_CAT_ID,ELEMENT_SET_NO,REV_AT_EPOCH,BSTAR,"
        "MEAN_MOTION_DOT,MEAN_MOTION_DDOT\r\n"
        "\"ODD, \"\"NAME\"\"\",2026-150A,2026-08-01T06:30:00.500000,15.5,.0004,51.6,10,20,30,0,U,101844,999,1,.1E-3,0,0\r\n"
        "BROKEN,2026-150B,not a date,15.5,.0004,51.6,10,20,30,0,U,101845,999,1,.1E-3,0,0\r\n"
        "TOO FEW FIELDS,2026\r\n";
    const auto catalog = parse_catalog(csv);
    REQUIRE(catalog.size() == 1);
    CHECK(catalog[0].name == "ODD, \"NAME\"");
    CHECK(catalog[0].catalog_number == 101844);
    CHECK(catalog[0].bstar == doctest::Approx(1e-4));
    CHECK(catalog[0].epoch == doctest::Approx(from_calendar(2026, 8, 1, 6, 30, 0.5)).epsilon(1e-15));
}

TEST_CASE("a TLE and its OMM equivalent give the same elements") {
    const auto tle = parse_catalog("ISS (ZARYA)\n" + kIss1 + "\n" + kIss2 + "\n");
    REQUIRE(tle.size() == 1);
    const auto omm = parse_catalog(to_omm_csv(tle));
    REQUIRE(omm.size() == 1);
    CHECK(omm[0].name == tle[0].name);
    CHECK(omm[0].mean_motion == doctest::Approx(tle[0].mean_motion).epsilon(1e-9));
    CHECK(omm[0].raan == doctest::Approx(tle[0].raan));
    CHECK(std::abs(omm[0].epoch - tle[0].epoch) < 1e-3);
}

TEST_CASE("synthetic catalogues are repeatable") {
    const auto a = make_synthetic_catalog(50, 1.7e9, 3), b = make_synthetic_catalog(50, 1.7e9, 3);
    CHECK(to_omm_csv(a) == to_omm_csv(b));
    CHECK(to_omm_csv(a) != to_omm_csv(make_synthetic_catalog(50, 1.7e9, 4)));
}
