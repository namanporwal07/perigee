#pragma once

#include <limits>
#include <optional>

#include "perigee/elements.hpp"
#include "perigee/vec3.hpp"

namespace perigee {

/// Why a propagation failed. Values match the error codes in Vallado's
/// reference implementation.
enum class Sgp4Error {
    kNone = 0,
    kMeanEccentricity = 1,
    kMeanMotion = 2,
    kPerturbedEccentricity = 3,
    kSemiLatusRectum = 4,
    kDecayed = 6,
};

/// The SGP4/SDP4 orbit model: predicts where an object will be from its
/// published mean elements, allowing for the Earth's oblateness (J2 to J4),
/// atmospheric drag and, for orbits longer than 225 minutes, the gravity of the
/// Sun and Moon and resonance with the Earth's rotation.
///
/// The constructor does all the work that depends only on the elements.
/// propagate() is const and touches no shared state, so one Sgp4 can be used
/// from many threads at once.
///
/// Positions and velocities are in the TEME frame (see frames.hpp).
class Sgp4 {
public:
    explicit Sgp4(const MeanElements& elements);

    /// State `minutes` after the element epoch. `out` is only written on success.
    Sgp4Error propagate(double minutes, StateVector& out) const noexcept;

    /// State at an absolute time, or nullopt if the model breaks down there.
    std::optional<StateVector> at(UnixTime t) const noexcept;

    /// Makes at() return nullopt from this moment on, for objects that are
    /// destroyed part way through a simulation.
    void set_end(UnixTime t) noexcept { end_ = t; }

    UnixTime epoch() const noexcept { return epoch_; }
    /// Upper bound on speed (km/s) for predictions up to a few weeks from the
    /// epoch: the two-body speed at perigee plus 2%. The slack covers the
    /// perturbations and the slight speeding up as drag lowers the orbit.
    double max_speed() const noexcept;

    bool is_deep_space() const noexcept { return deep_.has_value(); }

private:
    /// Mean elements while they are being carried forward in time.
    struct Working {
        double eccentricity;
        double inclination;
        double raan;
        double perigee;
        double anomaly;
    };

    /// Terms that depend on inclination. They are fixed for near-Earth orbits,
    /// but for deep space the Moon and Sun keep changing the inclination.
    struct InclinationTerms {
        double sin_i;
        double cos_i;
        double con41;   // 3 cos^2 i - 1
        double x1mth2;  // 1 - cos^2 i
        double x7thm1;  // 7 cos^2 i - 1
        double xlcof;
        double aycof;

        InclinationTerms() = default;
        InclinationTerms(double sin_i, double cos_i);
    };

    /// Long-period effect of one third body (the Sun or the Moon).
    struct ThirdBody {
        double mean_anomaly_at_epoch;
        double mean_anomaly_rate;
        double orbit_eccentricity;
        double e2, e3;
        double i2, i3;
        double l2, l3, l4;
        double gh2, gh3, gh4;
        double h2, h3;
    };

    enum class Resonance { kNone, kOneDay, kHalfDay };

    struct DeepSpace {
        ThirdBody sun;
        ThirdBody moon;

        // Secular rates caused by the Sun and Moon.
        double dedt, didt, dmdt, dnodt, domdt;

        Resonance resonance = Resonance::kNone;
        double gmst_at_epoch;
        double xfact, xlamo;
        double del1, del2, del3;
        double d2201, d2211, d3210, d3222, d4410, d4422, d5220, d5232, d5421, d5433;
    };

    /// Averaged effect of one body's gravity, before it is split into the
    /// secular and periodic parts.
    struct ThirdBodyCoefficients;

    void init_deep_space(double xpidot);
    void init_resonance(double sin_i, double cos_i, double xpidot);
    void apply_deep_space_secular(double t, Working& w, double& mean_motion) const noexcept;
    void apply_deep_space_periodics(double t, Working& w) const noexcept;

    UnixTime epoch_;
    UnixTime end_ = std::numeric_limits<double>::infinity();

    // Elements at epoch, with the mean motion converted to Brouwer's definition.
    double ecco_, inclo_, nodeo_, argpo_, mo_, bstar_;
    double no_;
    double ao_;  // semi-major axis, earth radii

    // Secular rates from J2 and J4.
    double mdot_, argpdot_, nodedot_, nodecf_;

    // Drag. `simplified_drag_` drops the higher-order terms for low perigees
    // and deep space, as the model specifies.
    bool simplified_drag_;
    double cc1_, cc4_, cc5_ = 0.0;
    double d2_ = 0.0, d3_ = 0.0, d4_ = 0.0;
    double t2cof_, t3cof_ = 0.0, t4cof_ = 0.0, t5cof_ = 0.0;
    double omgcof_, xmcof_, eta_, delmo_, sinmao_;

    InclinationTerms incl_;
    std::optional<DeepSpace> deep_;
};

}  // namespace perigee
