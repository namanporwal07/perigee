#include "perigee/orbit_fit.hpp"

#include <algorithm>
#include <cmath>

#include "perigee/constants.hpp"
#include "perigee/drag.hpp"
#include "perigee/sgp4.hpp"

namespace perigee {

namespace {

/// Equinoctial elements. The usual ones break down for circular orbits (which
/// have no perigee) and equatorial ones (which have no node). Nearly all
/// satellites are close to one or the other, and these behave well for both.
struct Equinoctial {
    double a;          // semi-major axis, km
    double h, k;       // e sin and e cos of the longitude of perigee
    double p, q;       // tan(i/2) sin and cos of the node
    double longitude;  // mean longitude
};

std::optional<Equinoctial> from_state(const StateVector& s) {
    const Vec3& r = s.position;
    const Vec3& v = s.velocity;
    const double distance = norm(r);
    const double a = 1.0 / (2.0 / distance - norm2(v) / wgs72::kMu);
    if (!(a > 0.0)) return std::nullopt;  // not in orbit

    const Vec3 normal = normalized(cross(r, v));
    const double p = normal.x / (1.0 + normal.z);
    const double q = -normal.y / (1.0 + normal.z);
    const double scale = 1.0 / (1.0 + p * p + q * q);
    const Vec3 f = Vec3{1.0 - p * p + q * q, 2.0 * p * q, -2.0 * p} * scale;
    const Vec3 g = Vec3{2.0 * p * q, 1.0 + p * p - q * q, 2.0 * q} * scale;

    const Vec3 eccentricity = cross(v, cross(r, v)) / wgs72::kMu - r / distance;
    const double h = dot(eccentricity, g);
    const double k = dot(eccentricity, f);
    const double root = std::sqrt(1.0 - h * h - k * k);
    if (!(root > 0.0)) return std::nullopt;

    const double b = 1.0 / (1.0 + root);
    const double x = dot(r, f) / (a * root), y = dot(r, g) / (a * root);
    const double sin_f = h + (1.0 - h * h * b) * y - h * k * b * x;
    const double cos_f = k + (1.0 - k * k * b) * x - h * k * b * y;
    return Equinoctial{a, h, k, p, q, std::atan2(sin_f, cos_f) + h * cos_f - k * sin_f};
}

double wrap(double angle) { return angle - kTwoPi * std::floor(angle / kTwoPi); }

MeanElements to_mean_elements(const Equinoctial& e, UnixTime t, double bstar) {
    const double perigee_longitude = std::atan2(e.h, e.k);
    const double node = std::atan2(e.p, e.q);
    MeanElements out;
    out.epoch = t;
    out.bstar = bstar;
    out.mean_motion = std::sqrt(wgs72::kMu / (e.a * e.a * e.a)) * 60.0;
    out.eccentricity = std::hypot(e.h, e.k);
    out.inclination = 2.0 * std::atan(std::hypot(e.p, e.q));
    out.raan = wrap(node);
    out.argument_of_perigee = wrap(perigee_longitude - node);
    out.mean_anomaly = wrap(e.longitude - perigee_longitude);
    return out;
}

}  // namespace

std::optional<MeanElements> fit_elements(const StateVector& state, UnixTime t, double bstar) {
    constexpr double kCloseEnough = 1e-4;  // km
    constexpr double kGoodEnough = 0.1;    // km
    constexpr int kMaxIterations = 60;

    const auto target = from_state(state);
    if (!target) return std::nullopt;

    // Start from the plain two-body orbit. SGP4 then comes out slightly wrong,
    // so move the elements by the difference and try again.
    Equinoctial mean = *target;
    std::optional<MeanElements> best;
    double best_error = kGoodEnough;
    for (int i = 0; i < kMaxIterations; ++i) {
        const double eccentricity = std::hypot(mean.h, mean.k);
        if (!(mean.a > 0.0) || !(eccentricity < 1.0)) break;
        const MeanElements elements = to_mean_elements(mean, t, bstar);
        StateVector predicted;
        if (Sgp4(elements).propagate(0.0, predicted) != Sgp4Error::kNone) break;

        const double error = norm(predicted.position - state.position) +
                             norm(predicted.velocity - state.velocity) * 1000.0;
        if (error < best_error) {
            best_error = error;
            best = elements;
            if (error < kCloseEnough) break;
        }
        const auto actual = from_state(predicted);
        if (!actual) break;
        // Near-equatorial high orbits can bounce either side of the answer, and
        // smaller steps settle them.
        const double step = i < 10 ? 1.0 : 0.5;
        mean.a += step * (target->a - actual->a);
        mean.h += step * (target->h - actual->h);
        mean.k += step * (target->k - actual->k);
        mean.p += step * (target->p - actual->p);
        mean.q += step * (target->q - actual->q);
        mean.longitude += step * std::remainder(target->longitude - actual->longitude, kTwoPi);
    }
    return best;
}

double bstar_from_area_to_mass(double area_to_mass) {
    // SGP4's reference air density, 0.1570 kg/m^2 per earth radius, halved.
    return 0.5 * 0.1570 * kDragCoefficient * area_to_mass;
}

}  // namespace perigee
