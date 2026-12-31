#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "perigee/conjunction.hpp"
#include "perigee/constants.hpp"
#include "perigee/debris.hpp"
#include "perigee/drag.hpp"
#include "perigee/passes.hpp"
#include "perigee/synthetic.hpp"

using namespace perigee;

namespace {

constexpr const char* kUsage = R"(perigee - satellite orbit prediction and close-approach screening

  perigee track  <catalog> --sat ID [--at TIME] [--minutes 90] [--step 10]
  perigee passes <catalog> --sat ID --lat DEG --lon DEG [--alt M] [--at TIME]
                 [--hours 48] [--min-elevation 10]
  perigee screen <catalog> [--sat ID] [--at TIME] [--hours 24] [--km 5]
                 [--threads N] [--top 20] [--json FILE] [--json-limit 3000]
  perigee breakup <catalog> --sat ID [--mass 1000] [--junk KG | --with ID --with-mass 1000]
                 [--at TIME] [--hours 24] [--km 5] [--seed 1] [--top 20]
  perigee bench  [--objects 30000] [--hours 1]
  perigee synth  [--objects 1000]

<catalog> is a TLE file or a CelesTrak CSV file. TIME looks like
2026-12-29T13:24:00 (UTC) and defaults to now.
)";

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

UnixTime now() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

/// Command-line options of the form "--name value".
class Options {
public:
    Options(int argc, char** argv, int first) {
        for (int i = first; i < argc; ++i) {
            const std::string arg = argv[i];
            if (!arg.starts_with("--")) {
                positional_.push_back(arg);
            } else if (i + 1 < argc) {
                named_[arg.substr(2)] = argv[++i];
            } else {
                throw std::runtime_error("missing value for " + arg);
            }
        }
    }

    bool has(const std::string& name) const { return named_.contains(name); }

    std::string text(const std::string& name) const {
        const auto it = named_.find(name);
        if (it == named_.end()) throw std::runtime_error("--" + name + " is required");
        return it->second;
    }

    double number(const std::string& name) const {
        const std::string value = text(name);
        char* end = nullptr;
        const double result = std::strtod(value.c_str(), &end);
        if (value.empty() || *end != '\0') throw std::runtime_error("--" + name + " needs a number");
        return result;
    }
    double number(const std::string& name, double fallback) const { return has(name) ? number(name) : fallback; }

    UnixTime time(const std::string& name) const {
        if (!has(name)) return now();
        const auto parsed = parse_iso8601(text(name));
        if (!parsed) throw std::runtime_error("--" + name + " needs a time like 2026-12-29T13:24:00");
        return *parsed;
    }

    const std::string& catalog_path() const {
        if (positional_.empty()) throw std::runtime_error("a catalogue file is required");
        return positional_.front();
    }

private:
    std::vector<std::string> positional_;
    std::map<std::string, std::string> named_;
};

struct Catalog {
    std::vector<MeanElements> elements;
    std::vector<Sgp4> satellites;

    explicit Catalog(std::vector<MeanElements> source)
        : elements(std::move(source)), satellites(elements.begin(), elements.end()) {}

    static Catalog load(const std::string& path) {
        std::ifstream file(path, std::ios::binary);
        if (!file) throw std::runtime_error("cannot open " + path);
        std::stringstream buffer;
        buffer << file.rdbuf();
        Catalog catalog(parse_catalog(buffer.str()));
        if (catalog.elements.empty()) throw std::runtime_error("no satellites found in " + path);
        return catalog;
    }

    std::uint32_t find(int number) const {
        const auto it = std::find_if(elements.begin(), elements.end(),
                                     [&](const auto& e) { return e.catalog_number == number; });
        if (it == elements.end()) throw std::runtime_error("no object " + std::to_string(number) + " in the catalogue");
        return static_cast<std::uint32_t>(it - elements.begin());
    }
};

int track(const Options& options) {
    const auto catalog = Catalog::load(options.catalog_path());
    const auto index = catalog.find(static_cast<int>(options.number("sat")));
    const UnixTime start = options.time("at");
    const double step = options.number("step", 10.0);
    if (step <= 0.0) throw std::runtime_error("--step must be positive");

    std::printf("%s (%d)\n", catalog.elements[index].name.c_str(), catalog.elements[index].catalog_number);
    std::printf("%-24s  %9s  %10s  %9s  %7s\n", "time (UTC)", "lat (deg)", "lon (deg)", "alt (km)", "km/s");
    for (double minutes = 0.0; minutes <= options.number("minutes", 90.0); minutes += step) {
        const UnixTime t = start + minutes * 60.0;
        const auto state = catalog.satellites[index].at(t);
        if (!state) throw std::runtime_error("the orbit has decayed by " + format_iso8601(t));
        const Geodetic g = ecef_to_geodetic(teme_to_ecef(state->position, t));
        std::printf("%s  %9.4f  %10.4f  %9.2f  %7.3f\n", format_iso8601(t).c_str(), g.latitude * kRadToDeg,
                    g.longitude * kRadToDeg, g.altitude_km, norm(state->velocity));
    }
    return 0;
}

int passes(const Options& options) {
    const auto catalog = Catalog::load(options.catalog_path());
    const auto index = catalog.find(static_cast<int>(options.number("sat")));
    const Geodetic site{options.number("lat") * kDegToRad, options.number("lon") * kDegToRad,
                        options.number("alt", 0.0) / 1000.0};
    const auto found = predict_passes(catalog.satellites[index], site, options.time("at"),
                                      options.number("hours", 48.0) * 3600.0,
                                      options.number("min-elevation", 10.0) * kDegToRad);
    std::printf("%s: %zu passes\n", catalog.elements[index].name.c_str(), found.size());
    std::printf("%-24s  %8s  %8s  %10s  %s\n", "rise (UTC)", "length", "peak el", "az (deg)", "visible");
    for (const Pass& p : found) {
        std::printf("%s  %6.0f s  %7.1f°  %3.0f -> %3.0f  %s\n", format_iso8601(p.rise).c_str(), p.set - p.rise,
                    p.peak_elevation * kRadToDeg, p.rise_azimuth * kRadToDeg, p.set_azimuth * kRadToDeg,
                    p.visible ? "yes" : "no");
    }
    return 0;
}

/// Writes the closest `limit` approaches for the website to show.
void write_json(const std::string& path, const Catalog& catalog, std::vector<Conjunction> found, std::size_t limit,
                TimeWindow window, double threshold, double seconds) {
    const std::size_t total = found.size();
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.miss_km < b.miss_km; });
    found.resize(std::min(limit, total));
    std::ofstream file(path);
    if (!file) throw std::runtime_error("cannot write " + path);
    char line[512];
    std::snprintf(line, sizeof line,
                  "{\"start\":\"%s\",\"hours\":%g,\"threshold_km\":%g,\"objects\":%zu,\"compute_seconds\":%.1f,"
                  "\"total\":%zu,"
                  "\"conjunctions\":[",
                  format_iso8601(window.start).c_str(), window.duration_s / 3600.0, threshold, catalog.elements.size(),
                  seconds, total);
    file << line;
    bool first = true;
    for (const auto& c : found) {
        std::snprintf(line, sizeof line, "%s\n{\"a\":%d,\"b\":%d,\"tca\":%.3f,\"km\":%.4f,\"speed\":%.4f,\"together\":%s}",
                      first ? "" : ",", catalog.elements[c.first].catalog_number,
                      catalog.elements[c.second].catalog_number, c.time, c.miss_km, c.relative_speed,
                      c.co_moving ? "true" : "false");
        file << line;
        first = false;
    }
    file << "\n]}\n";
}

int screen(const Options& options) {
    const auto catalog = Catalog::load(options.catalog_path());
    const TimeWindow window{options.time("at"), options.number("hours", 24.0) * 3600.0};
    const double threshold = options.number("km", 5.0);

    const auto started = Clock::now();
    auto found = options.has("sat")
                     ? screen_one(catalog.satellites, catalog.find(static_cast<int>(options.number("sat"))), window,
                                  threshold)
                     : screen_all_parallel(catalog.satellites, window, threshold,
                                           static_cast<unsigned>(options.number("threads", 0.0)));
    const double seconds = seconds_since(started);
    if (options.has("json")) {
        const auto limit = static_cast<std::size_t>(options.number("json-limit", 3000.0));
        write_json(options.text("json"), catalog, found, limit, window, threshold, seconds);
    }

    const auto together = std::count_if(found.begin(), found.end(), [](const auto& c) { return c.co_moving; });
    std::printf("%zu objects, %.0f hours from %s, screened in %.2f s\n", catalog.elements.size(),
                window.duration_s / 3600.0, format_iso8601(window.start).c_str(), seconds);
    std::printf("%zu approaches under %g km, and %td pairs flying together\n\n", found.size() - together, threshold,
                together);

    std::erase_if(found, [](const auto& c) { return c.co_moving; });
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.miss_km < b.miss_km; });
    found.resize(std::min(found.size(), static_cast<std::size_t>(options.number("top", 20.0))));
    std::printf("%-24s  %8s  %7s  %9s  objects\n", "closest approach (UTC)", "miss km", "km/s", "max prob");
    for (const auto& c : found) {
        std::printf("%s  %8.3f  %7.2f  %9.1e  %s / %s\n", format_iso8601(c.time).c_str(), c.miss_km, c.relative_speed,
                    max_collision_probability(c.miss_km, 0.01), catalog.elements[c.first].name.c_str(),
                    catalog.elements[c.second].name.c_str());
    }
    return 0;
}

/// Checks every pair at every step, as a baseline. Uses the same step as the
/// grid search but does not even refine what it finds.
double time_brute_force(std::span<const Sgp4> satellites, UnixTime start, int steps) {
    std::vector<Vec3> positions(satellites.size());
    volatile std::size_t sink = 0;
    const auto started = Clock::now();
    for (int step = 0; step < steps; ++step) {
        for (std::size_t i = 0; i < satellites.size(); ++i) {
            const auto s = satellites[i].at(start + step * 10.0);
            positions[i] = s ? s->position : Vec3{1e9, 0, 0};
        }
        std::size_t close = 0;
        for (std::size_t i = 0; i < positions.size(); ++i) {
            for (std::size_t j = i + 1; j < positions.size(); ++j) {
                close += norm2(positions[i] - positions[j]) < 100.0 * 100.0;
            }
        }
        sink = sink + close;
    }
    return seconds_since(started);
}

int bench(const Options& options) {
    const auto count = static_cast<std::size_t>(options.number("objects", 30000.0));
    const double hours = options.number("hours", 1.0);
    const UnixTime start = from_calendar(2026, 6, 1, 0, 0, 0.0);
    const Catalog catalog(make_synthetic_catalog(count, start));
    const std::span<const Sgp4> satellites = catalog.satellites;

    auto started = Clock::now();
    double checksum = 0.0;
    constexpr int kRounds = 50;
    for (int round = 0; round < kRounds; ++round) {
        for (const auto& s : satellites) {
            if (const auto state = s.at(start + round * 60.0)) checksum += state->position.x;
        }
    }
    const double per_second = kRounds * static_cast<double>(count) / seconds_since(started);
    std::printf("SGP4                 %.2f million states/s on one thread (checksum %.0f)\n", per_second / 1e6, checksum);

    started = Clock::now();
    const TimeWindow window{start, hours * 3600.0};
    const auto single = screen_all(satellites, window, 5.0);
    const double single_seconds = seconds_since(started);
    std::printf("grid, 1 thread       %.2f s for %zu objects over %g h, %zu approaches\n", single_seconds, count, hours,
                single.size());

    started = Clock::now();
    const auto parallel = screen_all_parallel(satellites, window, 5.0);
    const double parallel_seconds = seconds_since(started);
    std::printf("grid, %2u threads     %.2f s (%.1fx)\n", std::thread::hardware_concurrency(), parallel_seconds,
                single_seconds / parallel_seconds);

    const int steps = 5;
    const double brute = time_brute_force(satellites, start, steps) / steps * (hours * 360.0);
    std::printf("brute force          %.0f s on one thread, extrapolated from %d steps (grid is %.0fx faster)\n", brute,
                steps, brute / single_seconds);
    return 0;
}

bool is_rocket_body(const MeanElements& e) { return e.name.find("R/B") != std::string::npos; }

/// Blows up a satellite, or hits it with something, and lists what the debris
/// threatens.
int breakup(const Options& options) {
    const auto catalog = Catalog::load(options.catalog_path());
    BreakupSpec spec;
    spec.time = options.time("at");
    spec.target = catalog.find(static_cast<int>(options.number("sat")));
    spec.target_mass_kg = options.number("mass", 1000.0);
    spec.target_is_rocket_body = is_rocket_body(catalog.elements[spec.target]);
    spec.seed = static_cast<std::uint32_t>(options.number("seed", 1.0));
    if (options.has("with")) {
        spec.cause = BreakupCause::kCollision;
        spec.other = catalog.find(static_cast<int>(options.number("with")));
        spec.other_mass_kg = options.number("with-mass", 1000.0);
        spec.other_is_rocket_body = is_rocket_body(catalog.elements[spec.other]);
    } else if (options.has("junk")) {
        spec.cause = BreakupCause::kJunkImpact;
        spec.other_mass_kg = options.number("junk");
    }
    const auto result = simulate_breakup(catalog.satellites, spec);
    if (!result) throw std::runtime_error("the satellite has no position at that time");

    std::vector<Sgp4> objects = catalog.satellites;
    if (result->target_destroyed) objects[spec.target].set_end(spec.time);
    if (result->other_destroyed && options.has("with")) objects[spec.other].set_end(spec.time);
    std::vector<double> years;
    for (const auto& [fragment, orbit, entry] : result->pieces) {
        objects.emplace_back(orbit).set_end(entry);
        const auto end = std::isfinite(entry) ? entry
                                              : decay_time(orbit.perigee_altitude_km(), orbit.apogee_altitude_km(),
                                                           fragment.area_m2 / fragment.mass_kg, spec.time, 25.0);
        if (end) years.push_back((*end - spec.time) / (365.25 * kSecondsPerDay));
    }

    std::printf("%s breaks up at %s\n", catalog.elements[spec.target].name.c_str(), format_iso8601(spec.time).c_str());
    if (result->relative_speed > 0.0) {
        std::printf("impact at %.1f km/s, %.0f J/g: the satellite is %s\n", result->relative_speed, result->energy,
                    result->target_destroyed ? "destroyed" : "damaged but survives");
    }
    std::printf("%zu pieces over %.0f cm, about %.0f over 1 cm\n", result->pieces.size(), result->min_size_m * 100.0,
                result->count_over_1cm);
    std::printf("still in orbit after");
    for (const double limit : {1.0, 5.0, 25.0}) {
        const auto down = std::count_if(years.begin(), years.end(), [&](double y) { return y < limit; });
        std::printf("%s %.0f year%s: %.0f%%", limit > 1.0 ? "," : "", limit, limit > 1.0 ? "s" : "",
                    100.0 * (1.0 - static_cast<double>(down) / std::max<double>(1.0, result->pieces.size())));
    }

    const double hours = options.number("hours", 24.0), threshold = options.number("km", 5.0);
    constexpr double kDelay = 10.0;  // skips the moment of the break-up itself
    const auto found =
        screen_groups(objects, catalog.satellites.size(), {spec.time + kDelay, hours * 3600.0}, threshold);
    std::map<std::uint32_t, std::pair<int, double>> threatened;  // approaches and the closest
    for (const auto& c : found) {
        const auto it = threatened.try_emplace(c.first, 0, threshold).first;
        ++it->second.first;
        it->second.second = std::min(it->second.second, c.miss_km);
    }
    std::printf("\n\n%zu approaches under %g km to %zu objects in %g h\n\n", found.size(), threshold, threatened.size(),
                hours);
    std::vector<std::pair<std::uint32_t, std::pair<int, double>>> ranked(threatened.begin(), threatened.end());
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second.first > b.second.first; });
    ranked.resize(std::min(ranked.size(), static_cast<std::size_t>(options.number("top", 20.0))));
    std::printf("%10s  %10s  object\n", "approaches", "closest km");
    for (const auto& [index, summary] : ranked) {
        std::printf("%10d  %10.3f  %s\n", summary.first, summary.second, catalog.elements[index].name.c_str());
    }
    return 0;
}

int run(int argc, char** argv) {
    const std::string command = argc > 1 ? argv[1] : "help";
    if (command == "help" || command == "--help" || command == "-h") {
        std::cout << kUsage;
        return 0;
    }
    const Options options(argc, argv, 2);
    if (command == "track") return track(options);
    if (command == "passes") return passes(options);
    if (command == "screen") return screen(options);
    if (command == "breakup") return breakup(options);
    if (command == "bench") return bench(options);
    if (command == "synth") {
        std::cout << to_omm_csv(make_synthetic_catalog(static_cast<std::size_t>(options.number("objects", 1000.0)),
                                                       now()));
        return 0;
    }
    throw std::runtime_error("unknown command '" + command + "', try 'perigee help'");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
