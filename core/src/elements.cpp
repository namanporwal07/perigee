#include "perigee/elements.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "perigee/constants.hpp"

namespace perigee {

namespace {

constexpr double kRevsPerDayToRadPerMin = kTwoPi / kMinutesPerDay;

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

std::optional<double> to_double(std::string_view field) {
    // strtod rather than from_chars: libc++ only gained floating-point
    // from_chars recently, and Emscripten builds against libc++.
    const std::string copy{trim(field)};
    if (copy.empty()) return std::nullopt;
    char* end = nullptr;
    const double value = std::strtod(copy.c_str(), &end);
    if (end != copy.c_str() + copy.size() || !std::isfinite(value)) return std::nullopt;
    return value;
}

std::optional<int> to_int(std::string_view field) {
    field = trim(field);
    int value{};
    const auto [end, error] = std::from_chars(field.data(), field.data() + field.size(), value);
    if (error != std::errc{} || end != field.data() + field.size()) return std::nullopt;
    return value;
}

/// TLE numbers such as " 28098-4", meaning 0.28098e-4.
std::optional<double> to_implied_decimal(std::string_view field) {
    field = trim(field);
    if (field.empty()) return 0.0;
    std::string text;
    if (field.front() == '-' || field.front() == '+') {
        text += field.front();
        field.remove_prefix(1);
    }
    const auto exponent = field.find_first_of("+-");
    if (exponent == std::string_view::npos || exponent == 0) return std::nullopt;
    text += "0.";
    text += field.substr(0, exponent);
    text += 'e';
    text += field.substr(exponent);
    return to_double(text);
}

/// Catalogue numbers of 100000 and up were squeezed into five characters with
/// the "Alpha-5" scheme, where a leading letter stands for 10 to 33 and the
/// letters I and O are skipped.
std::optional<int> to_catalog_number(std::string_view field) {
    field = trim(field);
    if (field.empty()) return std::nullopt;
    const char lead = field.front();
    if (lead < 'A' || lead > 'Z') return to_int(field);
    if (lead == 'I' || lead == 'O') return std::nullopt;
    int value = lead - 'A' + 10;
    if (lead > 'I') --value;
    if (lead > 'O') --value;
    const auto rest = to_int(field.substr(1));
    if (!rest) return std::nullopt;
    return value * 10000 + *rest;
}

bool checksum_ok(std::string_view line) {
    if (line.size() < 69 || line[68] < '0' || line[68] > '9') return true;
    int sum = 0;
    for (const char c : line.substr(0, 68)) {
        if (c >= '0' && c <= '9') sum += c - '0';
        if (c == '-') sum += 1;
    }
    return sum % 10 == line[68] - '0';
}

/// "98067A" becomes "1998-067A".
std::string expand_designator(std::string_view compact) {
    compact = trim(compact);
    if (compact.size() < 6) return std::string{compact};
    const auto year = to_int(compact.substr(0, 2));
    if (!year) return std::string{compact};
    const int full_year = *year < 57 ? 2000 + *year : 1900 + *year;
    return std::to_string(full_year) + "-" + std::string{compact.substr(2)};
}

/// SGP4 needs a bound orbit; anything else is a corrupt record.
bool is_plausible(const MeanElements& e) {
    return e.mean_motion > 0.0 && e.eccentricity >= 0.0 && e.eccentricity < 1.0;
}

/// Splits off and returns the next line of `rest`.
std::string_view next_line(std::string_view& rest) {
    const auto newline = rest.find('\n');
    const auto line = rest.substr(0, newline);
    rest = newline == std::string_view::npos ? std::string_view{} : rest.substr(newline + 1);
    return line;
}

/// Splits one CSV record, honouring double quotes around fields.
std::vector<std::string> split_csv(std::string_view line) {
    std::vector<std::string> fields(1);
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"') {
            if (quoted && i + 1 < line.size() && line[i + 1] == '"') {
                fields.back() += '"';
                ++i;
            } else {
                quoted = !quoted;
            }
        } else if (c == ',' && !quoted) {
            fields.emplace_back();
        } else if (c != '\r') {
            fields.back() += c;
        }
    }
    return fields;
}

std::string quote_csv(const std::string& field) {
    if (field.find_first_of(",\"") == std::string::npos) return field;
    std::string out = "\"";
    for (const char c : field) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + '"';
}

}  // namespace

double MeanElements::semi_major_axis_km() const {
    const double radians_per_second = mean_motion / 60.0;
    return std::cbrt(wgs72::kMu / (radians_per_second * radians_per_second));
}

double MeanElements::perigee_altitude_km() const {
    return semi_major_axis_km() * (1.0 - eccentricity) - wgs72::kEarthRadiusKm;
}

double MeanElements::apogee_altitude_km() const {
    return semi_major_axis_km() * (1.0 + eccentricity) - wgs72::kEarthRadiusKm;
}

double MeanElements::period_minutes() const { return kTwoPi / mean_motion; }

std::optional<MeanElements> parse_tle(std::string_view line1, std::string_view line2, std::string_view name) {
    if (line1.size() < 61 || line2.size() < 63 || line1[0] != '1' || line2[0] != '2') return std::nullopt;
    if (!checksum_ok(line1) || !checksum_ok(line2)) return std::nullopt;

    const auto number = to_catalog_number(line1.substr(2, 5));
    const auto epoch_year = to_int(line1.substr(18, 2));
    const auto epoch_day = to_double(line1.substr(20, 12));
    const auto bstar = to_implied_decimal(line1.substr(53, 8));
    const auto inclination = to_double(line2.substr(8, 8));
    const auto raan = to_double(line2.substr(17, 8));
    const auto eccentricity = to_double("0." + std::string{trim(line2.substr(26, 7))});
    const auto perigee = to_double(line2.substr(34, 8));
    const auto anomaly = to_double(line2.substr(43, 8));
    const auto revs_per_day = to_double(line2.substr(52, 11));
    if (!number || !epoch_year || !epoch_day || !bstar || !inclination || !raan || !eccentricity || !perigee ||
        !anomaly || !revs_per_day) {
        return std::nullopt;
    }

    MeanElements e;
    e.name = std::string{trim(name)};
    e.international_designator = expand_designator(line1.substr(9, 8));
    e.catalog_number = *number;
    // Two-digit years: Sputnik flew in 1957, so 57-99 are 19xx.
    const int year = *epoch_year < 57 ? 2000 + *epoch_year : 1900 + *epoch_year;
    e.epoch = from_calendar(year, 1, 1, 0, 0, 0.0) + (*epoch_day - 1.0) * kSecondsPerDay;
    e.mean_motion = *revs_per_day * kRevsPerDayToRadPerMin;
    e.eccentricity = *eccentricity;
    e.inclination = *inclination * kDegToRad;
    e.raan = *raan * kDegToRad;
    e.argument_of_perigee = *perigee * kDegToRad;
    e.mean_anomaly = *anomaly * kDegToRad;
    e.bstar = *bstar;
    if (!is_plausible(e)) return std::nullopt;
    return e;
}

std::vector<MeanElements> parse_tle_file(std::string_view text) {
    std::vector<MeanElements> catalog;
    std::string_view name;
    std::string_view line1;
    while (!text.empty()) {
        const auto line = next_line(text);
        if (line.starts_with("1 ")) {
            line1 = line;
        } else if (line.starts_with("2 ") && !line1.empty()) {
            if (auto e = parse_tle(line1, line, name)) catalog.push_back(std::move(*e));
            name = line1 = {};
        } else {
            name = line.starts_with("0 ") ? line.substr(2) : line;
        }
    }
    return catalog;
}

std::vector<MeanElements> parse_omm_csv(std::string_view text) {
    enum Column { kName, kId, kEpoch, kMotion, kEcc, kIncl, kRaan, kArgp, kAnomaly, kNumber, kBstar, kCount };
    constexpr std::array<std::string_view, kCount> kHeadings = {
        "OBJECT_NAME",    "OBJECT_ID",         "EPOCH",        "MEAN_MOTION",  "ECCENTRICITY", "INCLINATION",
        "RA_OF_ASC_NODE", "ARG_OF_PERICENTER", "MEAN_ANOMALY", "NORAD_CAT_ID", "BSTAR"};

    // Columns are found by heading, so extra or reordered columns are harmless.
    const auto headings = split_csv(next_line(text));
    std::array<std::size_t, kCount> index{};
    for (std::size_t c = 0; c < kCount; ++c) {
        std::size_t position = 0;
        while (position < headings.size() && trim(headings[position]) != kHeadings[c]) ++position;
        if (position == headings.size()) return {};
        index[c] = position;
    }

    std::vector<MeanElements> catalog;
    while (!text.empty()) {
        const auto fields = split_csv(next_line(text));
        if (fields.size() < headings.size()) continue;
        const auto field = [&](Column c) -> const std::string& { return fields[index[c]]; };

        const auto epoch = parse_iso8601(trim(field(kEpoch)));
        const auto motion = to_double(field(kMotion));
        const auto ecc = to_double(field(kEcc));
        const auto incl = to_double(field(kIncl));
        const auto raan = to_double(field(kRaan));
        const auto argp = to_double(field(kArgp));
        const auto anomaly = to_double(field(kAnomaly));
        const auto number = to_int(field(kNumber));
        const auto bstar = to_double(field(kBstar));
        if (!epoch || !motion || !ecc || !incl || !raan || !argp || !anomaly || !number || !bstar) continue;

        MeanElements e;
        e.name = field(kName);
        e.international_designator = field(kId);
        e.catalog_number = *number;
        e.epoch = *epoch;
        e.mean_motion = *motion * kRevsPerDayToRadPerMin;
        e.eccentricity = *ecc;
        e.inclination = *incl * kDegToRad;
        e.raan = *raan * kDegToRad;
        e.argument_of_perigee = *argp * kDegToRad;
        e.mean_anomaly = *anomaly * kDegToRad;
        e.bstar = *bstar;
        if (is_plausible(e)) catalog.push_back(std::move(e));
    }
    return catalog;
}

std::vector<MeanElements> parse_catalog(std::string_view text) {
    return text.starts_with("OBJECT_NAME") ? parse_omm_csv(text) : parse_tle_file(text);
}

std::string to_omm_csv(const std::vector<MeanElements>& catalog) {
    std::string out =
        "OBJECT_NAME,OBJECT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,RA_OF_ASC_NODE,"
        "ARG_OF_PERICENTER,MEAN_ANOMALY,NORAD_CAT_ID,BSTAR\n";
    char line[256];
    for (const auto& e : catalog) {
        std::string epoch = format_iso8601(e.epoch);
        epoch.pop_back();  // CelesTrak leaves off the 'Z'
        std::snprintf(line, sizeof line, ",%.8f,%.8f,%.4f,%.4f,%.4f,%.4f,%d,%.8g\n",
                      e.mean_motion / kRevsPerDayToRadPerMin, e.eccentricity, e.inclination * kRadToDeg,
                      e.raan * kRadToDeg, e.argument_of_perigee * kRadToDeg, e.mean_anomaly * kRadToDeg,
                      e.catalog_number, e.bstar);
        out += quote_csv(e.name) + ',' + e.international_designator + ',' + epoch + line;
    }
    return out;
}

}  // namespace perigee
