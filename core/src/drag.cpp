#include "perigee/drag.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

#include "perigee/constants.hpp"

namespace perigee {

namespace {

constexpr double kYear = 365.25 * kSecondsPerDay;

/// Mean solar flux for each year from 2006: measured up to 2026, then the
/// forecast that CelesTrak publishes with its space weather data.
constexpr int kFirstYear = 2006;
constexpr std::array<double, 36> kSolarFlux = {
    81, 73,  69,  71,  80,  115, 120, 123, 146, 118, 89, 77, 70, 70, 74,  82,  125, 160,
    192, 155, 124, 103, 89, 78,  72,  73,  92,  126, 148, 148, 138, 119, 100, 87, 77, 71};

/// Density from the NRLMSISE-00 model, averaged over latitude, longitude, time
/// of day and season, at three levels of solar flux.
constexpr std::array<double, 3> kFluxLevels = {70.0, 130.0, 200.0};
struct Layer {
    double altitude_km;
    std::array<double, 3> density;  // kg/m^3
};
constexpr Layer kAtmosphere[] = {
    {100, {5.623e-07, 5.353e-07, 5.166e-07}},  {120, {1.913e-08, 1.967e-08, 2.027e-08}},
    {140, {3.175e-09, 3.386e-09, 3.623e-09}},  {150, {1.714e-09, 1.899e-09, 2.103e-09}},
    {175, {5.013e-10, 6.303e-10, 7.685e-10}},  {200, {1.841e-10, 2.681e-10, 3.599e-10}},
    {250, {3.481e-11, 6.787e-11, 1.089e-10}},  {300, {8.592e-12, 2.172e-11, 4.070e-11}},
    {350, {2.485e-12, 7.947e-12, 1.709e-11}},  {400, {7.940e-13, 3.171e-12, 7.748e-12}},
    {450, {2.736e-13, 1.344e-12, 3.705e-12}},  {500, {1.017e-13, 5.958e-13, 1.845e-12}},
    {550, {4.155e-14, 2.750e-13, 9.484e-13}},  {600, {1.918e-14, 1.321e-13, 5.012e-13}},
    {650, {1.020e-14, 6.636e-14, 2.718e-13}},  {700, {6.215e-15, 3.516e-14, 1.513e-13}},
    {750, {4.216e-15, 1.983e-14, 8.656e-14}},  {800, {3.074e-15, 1.200e-14, 5.106e-14}},
    {850, {2.344e-15, 7.805e-15, 3.118e-14}},  {900, {1.838e-15, 5.429e-15, 1.978e-14}},
    {1000, {1.189e-15, 3.073e-15, 9.043e-15}}, {1200, {5.645e-16, 1.371e-15, 3.039e-15}},
    {1500, {2.383e-16, 5.356e-16, 1.127e-15}}};

constexpr std::size_t kLayers = std::size(kAtmosphere);

/// The atmosphere at one level of solar flux, ready for many lookups. Density
/// falls by about the same factor with each step up, so it is the logarithm
/// that is interpolated.
class Atmosphere {
public:
    explicit Atmosphere(double flux) {
        static const auto kLogs = [] {
            std::array<std::array<double, kLayers>, kFluxLevels.size()> logs{};
            for (std::size_t f = 0; f < logs.size(); ++f) {
                for (std::size_t i = 0; i < kLayers; ++i) logs[f][i] = std::log(kAtmosphere[i].density[f]);
            }
            return logs;
        }();
        const std::size_t f = flux < kFluxLevels[1] ? 0 : 1;
        const double s = (flux - kFluxLevels[f]) / (kFluxLevels[f + 1] - kFluxLevels[f]);
        for (std::size_t i = 0; i < kLayers; ++i) log_density_[i] = std::lerp(kLogs[f][i], kLogs[f + 1][i], s);
    }

    double density(double altitude_km) const {
        const auto above = std::upper_bound(std::begin(kAtmosphere), std::end(kAtmosphere), altitude_km,
                                            [](double h, const Layer& layer) { return h < layer.altitude_km; });
        const auto i = static_cast<std::size_t>(
            std::clamp<std::ptrdiff_t>(above - std::begin(kAtmosphere), 1, std::ssize(kAtmosphere) - 1));
        const double lo = kAtmosphere[i - 1].altitude_km, hi = kAtmosphere[i].altitude_km;
        return std::exp(std::lerp(log_density_[i - 1], log_density_[i], (altitude_km - lo) / (hi - lo)));
    }

    /// Height over which the density falls by a factor of e, km.
    double scale_height(double altitude_km) const {
        constexpr double kGap = 10.0;
        return kGap / std::log(density(altitude_km) / density(altitude_km + kGap));
    }

private:
    std::array<double, kLayers> log_density_{};
};

struct Rates {
    double semi_major_axis;  // km/s
    double eccentricity;     // 1/s
};

/// King-Hele's equations: the drag at each point of the orbit, added up over
/// one revolution.
Rates decay_rates(double a, double e, double area_to_mass, const Atmosphere& air) {
    constexpr int kPoints = 32;  // over half an orbit; the other half is the same
    double sum_a = 0.0, sum_e = 0.0;
    for (int i = 0; i < kPoints; ++i) {
        const double cos_e = std::cos(kPi * (i + 0.5) / kPoints);
        const double density = air.density(a * (1.0 - e * cos_e) - wgs72::kEarthRadiusKm);
        const double ratio = std::sqrt((1.0 + e * cos_e) / (1.0 - e * cos_e));
        sum_a += density * (1.0 + e * cos_e) * ratio;
        sum_e += density * cos_e * ratio;
    }
    const double mean_motion = std::sqrt(wgs72::kMu / (a * a * a));
    // The 1000 turns kg/m^3 * m^2/kg = 1/m into 1/km.
    const double k = mean_motion * kDragCoefficient * area_to_mass * 1000.0 / kPoints;
    return {-k * a * a * sum_a, -k * a * (1.0 - e * e) * sum_e};
}

}  // namespace

double solar_flux(UnixTime t) {
    constexpr int kCycle = 11;
    // Each value belongs to the middle of its year.
    double year = 1970.0 + t / kYear - 0.5 - kFirstYear;
    constexpr double kLast = kSolarFlux.size() - 1;
    if (year > kLast) year -= kCycle * std::ceil((year - kLast) / kCycle);
    if (year < 0.0) year += kCycle * std::ceil(-year / kCycle);
    const auto i = std::min(static_cast<std::size_t>(year), kSolarFlux.size() - 2);
    return std::lerp(kSolarFlux[i], kSolarFlux[i + 1], year - static_cast<double>(i));
}

double air_density(double altitude_km, double flux) { return Atmosphere(flux).density(altitude_km); }

std::optional<UnixTime> decay_time(double perigee_km, double apogee_km, double area_to_mass, UnixTime start,
                                   double max_years) {
    constexpr double kGone = 120.0;  // km. From here it is a matter of hours.
    constexpr double kMaxStep = 0.25 * kYear;

    double a = wgs72::kEarthRadiusKm + 0.5 * (perigee_km + apogee_km);
    double e = 0.5 * (apogee_km - perigee_km) / a;
    UnixTime t = start;
    const UnixTime end = start + max_years * kYear;
    while (true) {
        const double perigee = a * (1.0 - e) - wgs72::kEarthRadiusKm;
        if (perigee <= kGone) return t;
        if (t >= end) return std::nullopt;
        const Atmosphere air(solar_flux(t));
        const Rates now = decay_rates(a, e, area_to_mass, air);
        // Small enough that the density hardly changes during a step.
        const double max_drop = 0.2 * air.scale_height(perigee);
        const double step = std::min(kMaxStep, max_drop / -now.semi_major_axis);
        // Midpoint method.
        const Rates mid = decay_rates(a + 0.5 * step * now.semi_major_axis,
                                      std::max(0.0, e + 0.5 * step * now.eccentricity), area_to_mass,
                                      Atmosphere(solar_flux(t + 0.5 * step)));
        a += step * mid.semi_major_axis;
        e = std::max(0.0, e + step * mid.eccentricity);
        t += step;
    }
}

}  // namespace perigee
