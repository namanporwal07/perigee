// The JavaScript interface to the engine. Angles cross the boundary in degrees
// and times as Unix seconds; everything else uses the units in the headers.

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <algorithm>
#include <limits>
#include <string>
#include <vector>

#include "perigee/conjunction.hpp"
#include "perigee/constants.hpp"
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

class Engine {
public:
    /// Replaces the catalogue. Returns the number of objects loaded.
    unsigned load(const std::string& text) {
        elements_ = parse_catalog(text);
        satellites_ = std::vector<Sgp4>(elements_.begin(), elements_.end());
        states_.assign(elements_.size() * 6, 0.0F);
        return static_cast<unsigned>(elements_.size());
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
    /// km/s, NaN where the model fails. The result is a view of memory that the
    /// next call overwrites.
    val propagate(double t) {
        float* out = states_.data();
        for (const auto& satellite : satellites_) {
            if (const auto s = satellite.at(t)) {
                for (const double x : {s->position.x, s->position.y, s->position.z, s->velocity.x, s->velocity.y,
                                       s->velocity.z}) {
                    *out++ = static_cast<float>(x);
                }
            } else {
                out = std::fill_n(out, 6, std::numeric_limits<float>::quiet_NaN());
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
        return screen_one(satellites_, i, {start, seconds}, km);
    }

    std::vector<Conjunction> screenAll(double start, double seconds, double km) const {
        return screen_all(satellites_, {start, seconds}, km);
    }

private:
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
        .function("screenAll", &Engine::screenAll);
    function("sunDirection", &sun_direction);
    function("greenwichAngle", &gmst);
    function("maxCollisionProbability", &max_collision_probability);
}
