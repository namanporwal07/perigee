#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "perigee/time.hpp"

namespace perigee {

/// Mean orbital elements for one object, as published in a TLE or OMM record.
/// Angles are in radians and mean motion in radians per minute.
struct MeanElements {
    std::string name;
    std::string international_designator;  // launch year and piece, e.g. "1998-067A"
    int catalog_number = 0;
    UnixTime epoch = 0.0;
    double mean_motion = 0.0;
    double eccentricity = 0.0;
    double inclination = 0.0;
    double raan = 0.0;  // right ascension of the ascending node
    double argument_of_perigee = 0.0;
    double mean_anomaly = 0.0;
    double bstar = 0.0;  // drag term, 1 / earth radii

    /// Kepler's third law on the published mean motion. This is within a few
    /// kilometres of the value SGP4 recovers internally.
    double semi_major_axis_km() const;
    double perigee_altitude_km() const;
    double apogee_altitude_km() const;
    double period_minutes() const;
};

/// Parses the two data lines of a TLE. Returns nullopt if a field is malformed
/// or a checksum is wrong (checksums may be absent).
std::optional<MeanElements> parse_tle(std::string_view line1, std::string_view line2, std::string_view name = {});

/// Parses a file of TLEs, with or without name lines. Bad records are skipped.
std::vector<MeanElements> parse_tle_file(std::string_view text);

/// Parses CelesTrak's CSV form of the CCSDS Orbit Mean-elements Message. The
/// TLE format has five digits for the catalogue number, and those ran out in
/// July 2026, so newer objects are only published in this form.
std::vector<MeanElements> parse_omm_csv(std::string_view text);

/// Detects which of the two formats `text` is in and parses it.
std::vector<MeanElements> parse_catalog(std::string_view text);

/// Writes elements in the CSV form that parse_omm_csv reads.
std::string to_omm_csv(const std::vector<MeanElements>& catalog);

}  // namespace perigee
