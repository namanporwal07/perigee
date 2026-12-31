// The JavaScript interface to the engine. Angles cross the boundary in degrees
// and times as Unix seconds; everything else uses the units in the headers.

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <string>
#include <vector>

#include "perigee/conjunction.hpp"
#include "perigee/constants.hpp"
#include "perigee/debris.hpp"
#include "perigee/drag.hpp"
#include "perigee/frames.hpp"
#include "perigee/passes.hpp"
#include "perigee/sun.hpp"

using namespace emscripten;
using namespace perigee;

namespace {

struct ObjectInfo {
    std::string name;
    std::string designator;
    int catalogNumber;
    double epoch;
    double inclination;
    double eccentricity;
    double perigeeKm;
    double apogeeKm;
    double periodMinutes;
};

struct ObjectState {
    bool valid;
    double latitude;
    double longitude;
    double altitudeKm;
    double speed;
    bool sunlit;
};

struct PassInfo {
    double rise, peak, set;
    double riseAzimuth, peakAzimuth, setAzimuth;
    double peakElevation;
    double peakRangeKm;
    bool visible;
};

struct BreakupRequest {
    std::string cause;  // "explosion", "junk" or "collision"
    double time;
    unsigned target;
    double targetMass;
    bool targetIsRocket;
    unsigned other;
    double otherMass;
    bool otherIsRocket;
    unsigned seed;
};

struct BreakupResult {
    bool ok;
    unsigned pieces;
    unsigned fromTarget;  // these come first
    double minSize;
    double countOver1cm;
    double relativeSpeed;
    double energy;
    bool targetDestroyed;
    bool otherDestroyed;
};

/// The engine holds the catalogue, followed by the debris of a simulated
/// break-up if there is one. Everything that takes an index accepts both.
class Engine {
public:
    /// Replaces the catalogue. Returns the number of objects loaded.
    unsigned load(const std::string& text) {
        elements_ = parse_catalog(text);
        satellites_ = std::vector<Sgp4>(elements_.begin(), elements_.end());
        states_.assign(elements_.size() * 6, 0.0F);
        catalog_size_ = elements_.size();
        pieces_.clear();
        return static_cast<unsigned>(catalog_size_);
    }

    ObjectInfo info(unsigned i) const {
        const auto& e = elements_.at(i);
        return {e.name,
                e.international_designator,
                e.catalog_number,
                e.epoch,
                e.inclination * kRadToDeg,
                e.eccentricity,
                e.perigee_altitude_km(),
                e.apogee_altitude_km(),
                e.period_minutes()};
    }

    /// Position and velocity of every object: x y z vx vy vz, in TEME km and
    /// km/s, all zero where the model fails. The result is a view of memory that
    /// the next call overwrites.
    val propagate(double t) {
        float* out = states_.data();
        for (const auto& satellite : satellites_) {
            if (const auto s = satellite.at(t)) {
                for (const double x : {s->position.x, s->position.y, s->position.z, s->velocity.x, s->velocity.y,
                                       s->velocity.z}) {
                    *out++ = static_cast<float>(x);
                }
            } else {
                out = std::fill_n(out, 6, 0.0F);
            }
        }
        return val(typed_memory_view(states_.size(), states_.data()));
    }

    ObjectState state(unsigned i, double t) const {
        const auto s = satellites_.at(i).at(t);
        if (!s) return {};
        const Geodetic g = ecef_to_geodetic(teme_to_ecef(s->position, t));
        return {true,          g.latitude * kRadToDeg, g.longitude * kRadToDeg,
                g.altitude_km, norm(s->velocity),      is_sunlit(s->position, sun_position(t))};
    }

    /// `count` points covering one revolution centred on `t`, in TEME km.
    val orbit(unsigned i, double t, unsigned count) {
        const double period = elements_.at(i).period_minutes() * 60.0;
        path_.clear();
        for (unsigned k = 0; k < count; ++k) {
            const auto s = satellites_[i].at(t + (static_cast<double>(k) / (count - 1) - 0.5) * period);
            if (!s) continue;
            for (const double x : {s->position.x, s->position.y, s->position.z}) path_.push_back(static_cast<float>(x));
        }
        return val(typed_memory_view(path_.size(), path_.data()));
    }

    /// Distance between two objects at `count` times, km.
    val separation(unsigned i, unsigned j, double start, double step, unsigned count) {
        distances_.clear();
        for (unsigned k = 0; k < count; ++k) {
            const double t = start + k * step;
            const auto a = satellites_.at(i).at(t);
            const auto b = satellites_.at(j).at(t);
            distances_.push_back(a && b ? norm(a->position - b->position) : std::numeric_limits<double>::quiet_NaN());
        }
        return val(typed_memory_view(distances_.size(), distances_.data()));
    }

    std::vector<PassInfo> passes(unsigned i, double latitude, double longitude, double altitude_m, double start,
                                 double hours, double min_elevation) const {
        const Geodetic site{latitude * kDegToRad, longitude * kDegToRad, altitude_m / 1000.0};
        std::vector<PassInfo> out;
        for (const Pass& p :
             predict_passes(satellites_.at(i), site, start, hours * 3600.0, min_elevation * kDegToRad)) {
            out.push_back({p.rise, p.peak, p.set, p.rise_azimuth * kRadToDeg, p.peak_azimuth * kRadToDeg,
                           p.set_azimuth * kRadToDeg, p.peak_elevation * kRadToDeg, p.peak_range_km, p.visible});
        }
        return out;
    }

    std::vector<Conjunction> screenOne(unsigned i, double start, double seconds, double km) const {
        return screen_one(catalog(), i, {start, seconds}, km);
    }

    std::vector<Conjunction> screenAll(double start, double seconds, double km) const {
        return screen_all(catalog(), {start, seconds}, km);
    }

    /// Breaks up a satellite and adds the debris after the catalogue, replacing
    /// any earlier break-up. The catalogue itself does not change, and running
    /// the debris backwards to before the break-up is meaningless.
    BreakupResult breakUp(const BreakupRequest& r) {
        clearBreakup();
        BreakupSpec spec;
        spec.cause = r.cause == "collision" ? BreakupCause::kCollision
                     : r.cause == "junk"    ? BreakupCause::kJunkImpact
                                            : BreakupCause::kExplosion;
        spec.time = r.time;
        spec.target = r.target;
        spec.target_mass_kg = r.targetMass;
        spec.target_is_rocket_body = r.targetIsRocket;
        spec.other = r.other;
        spec.other_mass_kg = r.otherMass;
        spec.other_is_rocket_body = r.otherIsRocket;
        spec.seed = r.seed;
        auto result = simulate_breakup(satellites_, spec);
        if (!result) return {};

        pieces_ = std::move(result->pieces);
        std::ranges::stable_sort(pieces_, {}, [](const DebrisPiece& p) { return p.fragment.parent; });
        breakup_time_ = spec.time;
        destroyed_.clear();
        if (result->target_destroyed) destroyed_.push_back(spec.target);
        if (result->other_destroyed && spec.cause == BreakupCause::kCollision) destroyed_.push_back(spec.other);
        for (const DebrisPiece& p : pieces_) {
            elements_.push_back(p.orbit);
            satellites_.emplace_back(p.orbit).set_end(p.entry);
        }
        states_.assign(elements_.size() * 6, 0.0F);
        const auto from_target = std::ranges::count(pieces_, 0, [](const DebrisPiece& p) { return p.fragment.parent; });
        return {true,
                static_cast<unsigned>(pieces_.size()),
                static_cast<unsigned>(from_target),
                result->min_size_m,
                result->count_over_1cm,
                result->relative_speed,
                result->energy,
                result->target_destroyed,
                result->other_destroyed};
    }

    void clearBreakup() {
        elements_.resize(catalog_size_);
        satellites_.erase(satellites_.begin() + static_cast<std::ptrdiff_t>(catalog_size_), satellites_.end());
        states_.assign(catalog_size_ * 6, 0.0F);
        pieces_.clear();
    }

    /// Size (m), mass (kg), kick (m/s), perigee and apogee (km) and period
    /// (minutes) of every piece.
    val pieces() {
        path_.clear();
        for (const auto& [f, orbit, entry] : pieces_) {
            for (const double x : {f.size_m, f.mass_kg, norm(f.kick) * 1000.0, orbit.perigee_altitude_km(),
                                   orbit.apogee_altitude_km(), orbit.period_minutes()}) {
                path_.push_back(static_cast<float>(x));
            }
        }
        return val(typed_memory_view(path_.size(), path_.data()));
    }

    /// Years until each piece comes down, or infinity if that takes more than
    /// `max_years`. Slow, so meant for a worker.
    val lifetimes(double max_years) {
        distances_.clear();
        for (const auto& [f, orbit, entry] : pieces_) {
            const auto end = std::isfinite(entry)
                                 ? entry
                                 : decay_time(orbit.perigee_altitude_km(), orbit.apogee_altitude_km(),
                                              f.area_m2 / f.mass_kg, breakup_time_, max_years);
            distances_.push_back(end ? (*end - breakup_time_) / (365.25 * kSecondsPerDay)
                                     : std::numeric_limits<double>::infinity());
        }
        return val(typed_memory_view(distances_.size(), distances_.data()));
    }

    /// Approaches between the debris and the satellites that are left.
    std::vector<Conjunction> screenDebris(double start, double seconds, double km) {
        for (const unsigned i : destroyed_) satellites_[i].set_end(breakup_time_);
        auto found = screen_groups(satellites_, catalog_size_, {start, seconds}, km);
        for (const unsigned i : destroyed_) satellites_[i].set_end(std::numeric_limits<double>::infinity());
        return found;
    }

private:
    std::span<const Sgp4> catalog() const { return std::span(satellites_).first(catalog_size_); }

    std::size_t catalog_size_ = 0;
    std::vector<DebrisPiece> pieces_;
    std::vector<unsigned> destroyed_;  // catalogue indices
    UnixTime breakup_time_ = 0.0;
    std::vector<MeanElements> elements_;
    std::vector<Sgp4> satellites_;
    std::vector<float> states_;
    std::vector<float> path_;
    std::vector<double> distances_;
};

struct Direction {
    double x, y, z;
};

/// Unit vector towards the Sun, in TEME.
Direction sun_direction(double t) {
    const Vec3 d = normalized(sun_position(t));
    return {d.x, d.y, d.z};
}

}  // namespace

EMSCRIPTEN_BINDINGS(perigee) {
    value_object<ObjectInfo>("ObjectInfo")
        .field("name", &ObjectInfo::name)
        .field("designator", &ObjectInfo::designator)
        .field("catalogNumber", &ObjectInfo::catalogNumber)
        .field("epoch", &ObjectInfo::epoch)
        .field("inclination", &ObjectInfo::inclination)
        .field("eccentricity", &ObjectInfo::eccentricity)
        .field("perigeeKm", &ObjectInfo::perigeeKm)
        .field("apogeeKm", &ObjectInfo::apogeeKm)
        .field("periodMinutes", &ObjectInfo::periodMinutes);
    value_object<ObjectState>("ObjectState")
        .field("valid", &ObjectState::valid)
        .field("latitude", &ObjectState::latitude)
        .field("longitude", &ObjectState::longitude)
        .field("altitudeKm", &ObjectState::altitudeKm)
        .field("speed", &ObjectState::speed)
        .field("sunlit", &ObjectState::sunlit);
    value_object<PassInfo>("PassInfo")
        .field("rise", &PassInfo::rise)
        .field("peak", &PassInfo::peak)
        .field("set", &PassInfo::set)
        .field("riseAzimuth", &PassInfo::riseAzimuth)
        .field("peakAzimuth", &PassInfo::peakAzimuth)
        .field("setAzimuth", &PassInfo::setAzimuth)
        .field("peakElevation", &PassInfo::peakElevation)
        .field("peakRangeKm", &PassInfo::peakRangeKm)
        .field("visible", &PassInfo::visible);
    value_object<Conjunction>("Conjunction")
        .field("first", &Conjunction::first)
        .field("second", &Conjunction::second)
        .field("time", &Conjunction::time)
        .field("missKm", &Conjunction::miss_km)
        .field("relativeSpeed", &Conjunction::relative_speed)
        .field("coMoving", &Conjunction::co_moving);
    value_object<Direction>("Direction").field("x", &Direction::x).field("y", &Direction::y).field("z", &Direction::z);
    value_object<BreakupRequest>("BreakupRequest")
        .field("cause", &BreakupRequest::cause)
        .field("time", &BreakupRequest::time)
        .field("target", &BreakupRequest::target)
        .field("targetMass", &BreakupRequest::targetMass)
        .field("targetIsRocket", &BreakupRequest::targetIsRocket)
        .field("other", &BreakupRequest::other)
        .field("otherMass", &BreakupRequest::otherMass)
        .field("otherIsRocket", &BreakupRequest::otherIsRocket)
        .field("seed", &BreakupRequest::seed);
    value_object<BreakupResult>("BreakupResult")
        .field("ok", &BreakupResult::ok)
        .field("pieces", &BreakupResult::pieces)
        .field("fromTarget", &BreakupResult::fromTarget)
        .field("minSize", &BreakupResult::minSize)
        .field("countOver1cm", &BreakupResult::countOver1cm)
        .field("relativeSpeed", &BreakupResult::relativeSpeed)
        .field("energy", &BreakupResult::energy)
        .field("targetDestroyed", &BreakupResult::targetDestroyed)
        .field("otherDestroyed", &BreakupResult::otherDestroyed);
    register_vector<PassInfo>("PassList");
    register_vector<Conjunction>("ConjunctionList");
    class_<Engine>("Engine")
        .constructor<>()
        .function("load", &Engine::load)
        .function("info", &Engine::info)
        .function("propagate", &Engine::propagate)
        .function("state", &Engine::state)
        .function("orbit", &Engine::orbit)
        .function("separation", &Engine::separation)
        .function("passes", &Engine::passes)
        .function("screenOne", &Engine::screenOne)
        .function("screenAll", &Engine::screenAll)
        .function("breakUp", &Engine::breakUp)
        .function("clearBreakup", &Engine::clearBreakup)
        .function("pieces", &Engine::pieces)
        .function("lifetimes", &Engine::lifetimes)
        .function("screenDebris", &Engine::screenDebris);
    function("sunDirection", &sun_direction);
    function("greenwichAngle", &gmst);
    function("maxCollisionProbability", &max_collision_probability);
}
