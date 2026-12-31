// SGP4/SDP4, following the equations in Hoots & Roehrich, "Spacetrack Report
// No. 3" (1980), with the corrections from Vallado, Crawford, Hujsak & Kelso,
// "Revisiting Spacetrack Report #3" (AIAA 2006-6753). Variable names follow
// those papers so the code can be read next to them.
//
// Internally lengths are in earth radii and times in minutes.

#include "perigee/sgp4.hpp"

#include <algorithm>
#include <cmath>

#include "perigee/constants.hpp"

namespace perigee {

namespace {

using std::atan2;
using std::cos;
using std::fabs;
using std::fmod;
using std::pow;
using std::sin;
using std::sqrt;

constexpr double kRe = wgs72::kEarthRadiusKm;
constexpr double kJ2 = wgs72::kJ2;
constexpr double kJ4 = wgs72::kJ4;
constexpr double kJ3OverJ2 = wgs72::kJ3OverJ2;

/// Square root of the gravitational parameter, in earth radii^1.5 per minute.
const double kXke = 60.0 / sqrt(kRe * kRe * kRe / wgs72::kMu);
const double kKmPerSecond = kRe * kXke / 60.0;

constexpr double kTwoThirds = 2.0 / 3.0;
constexpr double kDeepSpacePeriodMinutes = 225.0;

/// Earth's rotation rate, rad/min.
constexpr double kEarthRotation = 4.37526908801129966e-3;

// Apparent mean motion (rad/min) and eccentricity of the Sun's and Moon's orbits.
constexpr double kSunMotion = 1.19459e-5;
constexpr double kSunEccentricity = 0.01675;
constexpr double kMoonMotion = 1.5835218e-4;
constexpr double kMoonEccentricity = 0.05490;

// Phase constants of the resonance terms.
constexpr double kFasx2 = 0.13130908, kFasx4 = 2.8843198, kFasx6 = 0.37448087;
constexpr double kG22 = 5.7686396, kG32 = 0.95240898, kG44 = 1.8014998, kG52 = 1.0508330, kG54 = 4.4108898;

/// Orientation of a third body's orbit relative to the satellite's node.
struct Orientation {
    double cos_g, sin_g;  // argument of perigee
    double cos_i, sin_i;  // inclination
    double cos_h, sin_h;  // node
};

}  // namespace

struct Sgp4::ThirdBodyCoefficients {
    double s1, s2, s3, s4, s5, s6, s7;
    double z1, z2, z3;
    double z11, z12, z13;
    double z21, z22, z23;
    double z31, z32, z33;

    /// `strength` is the paper's perturbation coefficient, C1SS or C1L.
    ThirdBodyCoefficients(const Orientation& o, double strength, double e, double sin_i, double cos_i, double sin_w,
                          double cos_w, double mean_motion) {
        const double e_sq = e * e;
        const double beta_sq = 1.0 - e_sq;
        const double beta = sqrt(beta_sq);

        const double a1 = o.cos_g * o.cos_h + o.sin_g * o.cos_i * o.sin_h;
        const double a3 = -o.sin_g * o.cos_h + o.cos_g * o.cos_i * o.sin_h;
        const double a7 = -o.cos_g * o.sin_h + o.sin_g * o.cos_i * o.cos_h;
        const double a8 = o.sin_g * o.sin_i;
        const double a9 = o.sin_g * o.sin_h + o.cos_g * o.cos_i * o.cos_h;
        const double a10 = o.cos_g * o.sin_i;
        const double a2 = cos_i * a7 + sin_i * a8;
        const double a4 = cos_i * a9 + sin_i * a10;
        const double a5 = -sin_i * a7 + cos_i * a8;
        const double a6 = -sin_i * a9 + cos_i * a10;

        const double x1 = a1 * cos_w + a2 * sin_w;
        const double x2 = a3 * cos_w + a4 * sin_w;
        const double x3 = -a1 * sin_w + a2 * cos_w;
        const double x4 = -a3 * sin_w + a4 * cos_w;
        const double x5 = a5 * sin_w;
        const double x6 = a6 * sin_w;
        const double x7 = a5 * cos_w;
        const double x8 = a6 * cos_w;

        z31 = 12.0 * x1 * x1 - 3.0 * x3 * x3;
        z32 = 24.0 * x1 * x2 - 6.0 * x3 * x4;
        z33 = 12.0 * x2 * x2 - 3.0 * x4 * x4;
        z1 = 3.0 * (a1 * a1 + a2 * a2) + z31 * e_sq;
        z2 = 6.0 * (a1 * a3 + a2 * a4) + z32 * e_sq;
        z3 = 3.0 * (a3 * a3 + a4 * a4) + z33 * e_sq;
        z11 = -6.0 * a1 * a5 + e_sq * (-24.0 * x1 * x7 - 6.0 * x3 * x5);
        z12 = -6.0 * (a1 * a6 + a3 * a5) + e_sq * (-24.0 * (x2 * x7 + x1 * x8) - 6.0 * (x3 * x6 + x4 * x5));
        z13 = -6.0 * a3 * a6 + e_sq * (-24.0 * x2 * x8 - 6.0 * x4 * x6);
        z21 = 6.0 * a2 * a5 + e_sq * (24.0 * x1 * x5 - 6.0 * x3 * x7);
        z22 = 6.0 * (a4 * a5 + a2 * a6) + e_sq * (24.0 * (x2 * x5 + x1 * x6) - 6.0 * (x4 * x7 + x3 * x8));
        z23 = 6.0 * a4 * a6 + e_sq * (24.0 * x2 * x6 - 6.0 * x4 * x8);
        z1 = z1 + z1 + beta_sq * z31;
        z2 = z2 + z2 + beta_sq * z32;
        z3 = z3 + z3 + beta_sq * z33;

        s3 = strength / mean_motion;
        s2 = -0.5 * s3 / beta;
        s4 = s3 * beta;
        s1 = -15.0 * e * s4;
        s5 = x1 * x3 + x2 * x4;
        s6 = x2 * x3 + x1 * x4;
        s7 = x2 * x4 - x1 * x3;
    }

    ThirdBody periodics(double mean_anomaly, double rate, double orbit_eccentricity, double e_sq) const {
        ThirdBody b;
        b.mean_anomaly_at_epoch = mean_anomaly;
        b.mean_anomaly_rate = rate;
        b.orbit_eccentricity = orbit_eccentricity;
        b.e2 = 2.0 * s1 * s6;
        b.e3 = 2.0 * s1 * s7;
        b.i2 = 2.0 * s2 * z12;
        b.i3 = 2.0 * s2 * (z13 - z11);
        b.l2 = -2.0 * s3 * z2;
        b.l3 = -2.0 * s3 * (z3 - z1);
        b.l4 = -2.0 * s3 * (-21.0 - 9.0 * e_sq) * orbit_eccentricity;
        b.gh2 = 2.0 * s4 * z32;
        b.gh3 = 2.0 * s4 * (z33 - z31);
        b.gh4 = -18.0 * s4 * orbit_eccentricity;
        b.h2 = -2.0 * s2 * z22;
        b.h3 = -2.0 * s2 * (z23 - z21);
        return b;
    }
};

Sgp4::InclinationTerms::InclinationTerms(double sin_i_, double cos_i_) : sin_i(sin_i_), cos_i(cos_i_) {
    const double cos_sq = cos_i * cos_i;
    con41 = 3.0 * cos_sq - 1.0;
    x1mth2 = 1.0 - cos_sq;
    x7thm1 = 7.0 * cos_sq - 1.0;
    // Guards the division for exactly retrograde equatorial orbits (i = 180 deg).
    const double denominator = fabs(cos_i + 1.0) > 1.5e-12 ? 1.0 + cos_i : 1.5e-12;
    xlcof = -0.25 * kJ3OverJ2 * sin_i * (3.0 + 5.0 * cos_i) / denominator;
    aycof = -0.5 * kJ3OverJ2 * sin_i;
}

Sgp4::Sgp4(const MeanElements& el)
    : epoch_(el.epoch),
      ecco_(el.eccentricity),
      inclo_(el.inclination),
      nodeo_(el.raan),
      argpo_(el.argument_of_perigee),
      mo_(el.mean_anomaly),
      bstar_(el.bstar),
      incl_(sin(el.inclination), cos(el.inclination)) {
    const double cos_i = incl_.cos_i;
    const double theta2 = cos_i * cos_i;
    const double theta4 = theta2 * theta2;
    const double beta_sq = 1.0 - ecco_ * ecco_;
    const double beta = sqrt(beta_sq);

    // Published mean motions use Kozai's definition; the theory uses Brouwer's.
    {
        const double ak = pow(kXke / el.mean_motion, kTwoThirds);
        const double d1 = 0.75 * kJ2 * incl_.con41 / (beta * beta_sq);
        double delta = d1 / (ak * ak);
        const double adel = ak * (1.0 - delta * delta - delta * (1.0 / 3.0 + 134.0 * delta * delta / 81.0));
        delta = d1 / (adel * adel);
        no_ = el.mean_motion / (1.0 + delta);
    }
    ao_ = pow(kXke / no_, kTwoThirds);
    const double po = ao_ * beta_sq;
    const double perigee_radius = ao_ * (1.0 - ecco_);
    const double perigee_km = (perigee_radius - 1.0) * kRe;
    const bool deep = kTwoPi / no_ >= kDeepSpacePeriodMinutes;
    simplified_drag_ = deep || perigee_radius < 220.0 / kRe + 1.0;

    // The atmosphere model's reference height s drops for very low perigees.
    double s_km = 78.0;
    if (perigee_km < 156.0) s_km = perigee_km < 98.0 ? 20.0 : perigee_km - 78.0;
    const double s = s_km / kRe + 1.0;
    const double q0ms = (120.0 - s_km) / kRe;
    const double q0ms4 = q0ms * q0ms * q0ms * q0ms;

    // Drag coefficients.
    const double tsi = 1.0 / (ao_ - s);
    eta_ = ao_ * ecco_ * tsi;
    const double eta_sq = eta_ * eta_;
    const double e_eta = ecco_ * eta_;
    const double psi_sq = fabs(1.0 - eta_sq);
    const double coef = q0ms4 * pow(tsi, 4.0);
    const double coef1 = coef / pow(psi_sq, 3.5);
    const double cc2 = coef1 * no_ *
                       (ao_ * (1.0 + 1.5 * eta_sq + e_eta * (4.0 + eta_sq)) +
                        0.375 * kJ2 * tsi / psi_sq * incl_.con41 * (8.0 + 3.0 * eta_sq * (8.0 + eta_sq)));
    cc1_ = bstar_ * cc2;
    const bool nearly_circular = ecco_ <= 1.0e-4;
    const double cc3 = nearly_circular ? 0.0 : -2.0 * coef * tsi * kJ3OverJ2 * no_ * incl_.sin_i / ecco_;
    cc4_ = 2.0 * no_ * coef1 * ao_ * beta_sq *
           (eta_ * (2.0 + 0.5 * eta_sq) + ecco_ * (0.5 + 2.0 * eta_sq) -
            kJ2 * tsi / (ao_ * psi_sq) *
                (-3.0 * incl_.con41 * (1.0 - 2.0 * e_eta + eta_sq * (1.5 - 0.5 * e_eta)) +
                 0.75 * incl_.x1mth2 * (2.0 * eta_sq - e_eta * (1.0 + eta_sq)) * cos(2.0 * argpo_)));
    cc5_ = 2.0 * coef1 * ao_ * beta_sq * (1.0 + 2.75 * (eta_sq + e_eta) + e_eta * eta_sq);

    // Secular rates from the Earth's oblateness.
    const double pinv_sq = 1.0 / (po * po);
    const double temp1 = 1.5 * kJ2 * pinv_sq * no_;
    const double temp2 = 0.5 * temp1 * kJ2 * pinv_sq;
    const double temp3 = -0.46875 * kJ4 * pinv_sq * pinv_sq * no_;
    mdot_ = no_ + 0.5 * temp1 * beta * incl_.con41 + 0.0625 * temp2 * beta * (13.0 - 78.0 * theta2 + 137.0 * theta4);
    argpdot_ = -0.5 * temp1 * (1.0 - 5.0 * theta2) + 0.0625 * temp2 * (7.0 - 114.0 * theta2 + 395.0 * theta4) +
               temp3 * (3.0 - 36.0 * theta2 + 49.0 * theta4);
    const double xhdot1 = -temp1 * cos_i;
    nodedot_ = xhdot1 + (0.5 * temp2 * (4.0 - 19.0 * theta2) + 2.0 * temp3 * (3.0 - 7.0 * theta2)) * cos_i;

    omgcof_ = bstar_ * cc3 * cos(argpo_);
    xmcof_ = nearly_circular ? 0.0 : -kTwoThirds * coef * bstar_ / e_eta;
    nodecf_ = 3.5 * beta_sq * xhdot1 * cc1_;
    t2cof_ = 1.5 * cc1_;
    delmo_ = pow(1.0 + eta_ * cos(mo_), 3.0);
    sinmao_ = sin(mo_);

    if (!simplified_drag_) {
        const double cc1_sq = cc1_ * cc1_;
        d2_ = 4.0 * ao_ * tsi * cc1_sq;
        const double temp = d2_ * tsi * cc1_ / 3.0;
        d3_ = (17.0 * ao_ + s) * temp;
        d4_ = 0.5 * temp * ao_ * tsi * (221.0 * ao_ + 31.0 * s) * cc1_;
        t3cof_ = d2_ + 2.0 * cc1_sq;
        t4cof_ = 0.25 * (3.0 * d3_ + cc1_ * (12.0 * d2_ + 10.0 * cc1_sq));
        t5cof_ = 0.2 * (3.0 * d4_ + 12.0 * cc1_ * d3_ + 6.0 * d2_ * d2_ + 15.0 * cc1_sq * (2.0 * d2_ + cc1_sq));
    }

    if (deep) init_deep_space(argpdot_ + nodedot_);
}

void Sgp4::init_deep_space(double xpidot) {
    DeepSpace& d = deep_.emplace();
    const double e_sq = ecco_ * ecco_;
    const double sin_node = sin(nodeo_), cos_node = cos(nodeo_);
    const double sin_w = sin(argpo_), cos_w = cos(argpo_);
    const double sin_i = incl_.sin_i, cos_i = incl_.cos_i;

    // Where the Moon's orbit is on this date. Its plane swings round the
    // ecliptic every 18.6 years. Days are counted from 1900 January 0.5.
    const double day = days_since_1950(epoch_) + 18261.5;
    const double moon_node = fmod(4.5236020 - 9.2422029e-4 * day, kTwoPi);
    const double sin_mn = sin(moon_node), cos_mn = cos(moon_node);
    const double cos_il = 0.91375164 - 0.03568096 * cos_mn;
    const double sin_il = sqrt(1.0 - cos_il * cos_il);
    const double sin_hl = 0.089683511 * sin_mn / sin_il;
    const double cos_hl = sqrt(1.0 - sin_hl * sin_hl);
    const double gam = 5.8351514 + 0.0019443680 * day;
    const double zx =
        gam - moon_node +
        atan2(0.39785416 * sin_mn / sin_il, cos_hl * cos_mn + 0.91744867 * sin_hl * sin_mn);

    const Orientation sun_orbit{.cos_g = 0.1945905,
                                .sin_g = -0.98088458,
                                .cos_i = 0.91744867,
                                .sin_i = 0.39785416,
                                .cos_h = cos_node,
                                .sin_h = sin_node};
    const Orientation moon_orbit{.cos_g = cos(zx),
                                 .sin_g = sin(zx),
                                 .cos_i = cos_il,
                                 .sin_i = sin_il,
                                 .cos_h = cos_hl * cos_node + sin_hl * sin_node,
                                 .sin_h = sin_node * cos_hl - cos_node * sin_hl};
    const ThirdBodyCoefficients sun(sun_orbit, 2.9864797e-6, ecco_, sin_i, cos_i, sin_w, cos_w, no_);
    const ThirdBodyCoefficients moon(moon_orbit, 4.7968065e-7, ecco_, sin_i, cos_i, sin_w, cos_w, no_);

    const double sun_anomaly = fmod(6.2565837 + 0.017201977 * day, kTwoPi);
    const double moon_anomaly = fmod(4.7199672 + 0.22997150 * day - gam, kTwoPi);
    d.sun = sun.periodics(sun_anomaly, kSunMotion, kSunEccentricity, e_sq);
    d.moon = moon.periodics(moon_anomaly, kMoonMotion, kMoonEccentricity, e_sq);

    // Secular rates.
    d.dedt = 0.0, d.didt = 0.0, d.dmdt = 0.0, d.dnodt = 0.0, d.domdt = 0.0;
    const bool near_equatorial = inclo_ < 5.2359877e-2 || inclo_ > kPi - 5.2359877e-2;
    const auto add_secular = [&](const ThirdBodyCoefficients& b, double rate) {
        d.dedt += b.s1 * rate * b.s5;
        d.didt += b.s2 * rate * (b.z11 + b.z13);
        d.dmdt -= rate * b.s3 * (b.z1 + b.z3 - 14.0 - 6.0 * e_sq);
        // The node is badly defined within 3 degrees of the equator.
        const double sh = near_equatorial ? 0.0 : -rate * b.s2 * (b.z21 + b.z23) / sin_i;
        d.dnodt += sh;
        d.domdt += b.s4 * rate * (b.z31 + b.z33 - 6.0) - cos_i * sh;
    };
    add_secular(sun, kSunMotion);
    add_secular(moon, kMoonMotion);

    init_resonance(sin_i, cos_i, xpidot);
}

void Sgp4::init_resonance(double sin_i, double cos_i, double xpidot) {
    DeepSpace& d = *deep_;
    d.gmst_at_epoch = gmst(epoch_);
    if (no_ > 0.0034906585 && no_ < 0.0052359877) d.resonance = Resonance::kOneDay;
    if (no_ >= 8.26e-3 && no_ <= 9.24e-3 && ecco_ >= 0.5) d.resonance = Resonance::kHalfDay;
    if (d.resonance == Resonance::kNone) return;

    const double theta = d.gmst_at_epoch;
    const double cos_sq = cos_i * cos_i;
    const double em = ecco_;
    const double e2 = em * em;
    const double aonv = pow(no_ / kXke, kTwoThirds);

    if (d.resonance == Resonance::kOneDay) {
        // Geosynchronous: the satellite keeps passing the same bulges of the
        // Earth's equator, so tiny pulls add up.
        const double g200 = 1.0 + e2 * (-2.5 + 0.8125 * e2);
        const double g310 = 1.0 + 2.0 * e2;
        const double g300 = 1.0 + e2 * (-6.0 + 6.60937 * e2);
        const double f220 = 0.75 * (1.0 + cos_i) * (1.0 + cos_i);
        const double f311 = 0.9375 * sin_i * sin_i * (1.0 + 3.0 * cos_i) - 0.75 * (1.0 + cos_i);
        const double f330 = 1.875 * pow(1.0 + cos_i, 3.0);
        const double base = 3.0 * no_ * no_ * aonv * aonv;
        d.del1 = base * f311 * g310 * 2.1460748e-6 * aonv;
        d.del2 = 2.0 * base * f220 * g200 * 1.7891679e-6;
        d.del3 = 3.0 * base * f330 * g300 * 2.2123015e-7 * aonv;
        d.xlamo = fmod(mo_ + nodeo_ + argpo_ - theta, kTwoPi);
        d.xfact = mdot_ + xpidot - kEarthRotation + d.dmdt + d.domdt + d.dnodt - no_;
        return;
    }

    // Twelve-hour eccentric orbits such as Molniya. The g terms are fitted
    // polynomials in eccentricity.
    const double e3 = e2 * em;
    const auto cubic = [&](double c0, double c1, double c2, double c3) {
        return c0 + c1 * em + c2 * e2 + c3 * e3;
    };
    const double g201 = -0.306 - (em - 0.64) * 0.440;
    double g211, g310, g322, g410, g422, g520;
    if (em <= 0.65) {
        g211 = cubic(3.616, -13.2470, 16.2900, 0.0);
        g310 = cubic(-19.302, 117.3900, -228.4190, 156.5910);
        g322 = cubic(-18.9068, 109.7927, -214.6334, 146.5816);
        g410 = cubic(-41.122, 242.6940, -471.0940, 313.9530);
        g422 = cubic(-146.407, 841.8800, -1629.014, 1083.4350);
        g520 = cubic(-532.114, 3017.977, -5740.032, 3708.2760);
    } else {
        g211 = cubic(-72.099, 331.819, -508.738, 266.724);
        g310 = cubic(-346.844, 1582.851, -2415.925, 1246.113);
        g322 = cubic(-342.585, 1554.908, -2366.899, 1215.972);
        g410 = cubic(-1052.797, 4758.686, -7193.992, 3651.957);
        g422 = cubic(-3581.690, 16178.110, -24462.770, 12422.520);
        g520 = em > 0.715 ? cubic(-5149.66, 29936.92, -54087.36, 31324.56) : cubic(1464.74, -4664.75, 3763.64, 0.0);
    }
    double g533, g521, g532;
    if (em < 0.7) {
        g533 = cubic(-919.22770, 4988.6100, -9064.7700, 5542.21);
        g521 = cubic(-822.71072, 4568.6173, -8491.4146, 5337.524);
        g532 = cubic(-853.66600, 4690.2500, -8624.7700, 5341.4);
    } else {
        g533 = cubic(-37995.780, 161616.52, -229838.20, 109377.94);
        g521 = cubic(-51752.104, 218913.95, -309468.16, 146349.42);
        g532 = cubic(-40023.880, 170470.89, -242699.48, 115605.82);
    }

    const double sin_sq = sin_i * sin_i;
    const double f220 = 0.75 * (1.0 + 2.0 * cos_i + cos_sq);
    const double f221 = 1.5 * sin_sq;
    const double f321 = 1.875 * sin_i * (1.0 - 2.0 * cos_i - 3.0 * cos_sq);
    const double f322 = -1.875 * sin_i * (1.0 + 2.0 * cos_i - 3.0 * cos_sq);
    const double f441 = 35.0 * sin_sq * f220;
    const double f442 = 39.3750 * sin_sq * sin_sq;
    const double f522 = 9.84375 * sin_i *
                        (sin_sq * (1.0 - 2.0 * cos_i - 5.0 * cos_sq) +
                         0.33333333 * (-2.0 + 4.0 * cos_i + 6.0 * cos_sq));
    const double f523 = sin_i * (4.92187512 * sin_sq * (-2.0 - 4.0 * cos_i + 10.0 * cos_sq) +
                                 6.56250012 * (1.0 + 2.0 * cos_i - 3.0 * cos_sq));
    const double f542 = 29.53125 * sin_i * (2.0 - 8.0 * cos_i + cos_sq * (-12.0 + 8.0 * cos_i + 10.0 * cos_sq));
    const double f543 = 29.53125 * sin_i * (-2.0 - 8.0 * cos_i + cos_sq * (12.0 + 8.0 * cos_i - 10.0 * cos_sq));

    constexpr double kRoot22 = 1.7891679e-6, kRoot32 = 3.7393792e-7, kRoot44 = 7.3636953e-9;
    constexpr double kRoot52 = 1.1428639e-7, kRoot54 = 2.1765803e-9;
    double scale = 3.0 * no_ * no_ * aonv * aonv;
    d.d2201 = scale * kRoot22 * f220 * g201;
    d.d2211 = scale * kRoot22 * f221 * g211;
    scale *= aonv;
    d.d3210 = scale * kRoot32 * f321 * g310;
    d.d3222 = scale * kRoot32 * f322 * g322;
    scale *= aonv;
    d.d4410 = 2.0 * scale * kRoot44 * f441 * g410;
    d.d4422 = 2.0 * scale * kRoot44 * f442 * g422;
    scale *= aonv;
    d.d5220 = scale * kRoot52 * f522 * g520;
    d.d5232 = scale * kRoot52 * f523 * g532;
    d.d5421 = 2.0 * scale * kRoot54 * f542 * g521;
    d.d5433 = 2.0 * scale * kRoot54 * f543 * g533;
    d.xlamo = fmod(mo_ + nodeo_ + nodeo_ - theta - theta, kTwoPi);
    d.xfact = mdot_ + d.dmdt + 2.0 * (nodedot_ + d.dnodt - kEarthRotation) - no_;
}

void Sgp4::apply_deep_space_secular(double t, Working& w, double& mean_motion) const noexcept {
    const DeepSpace& d = *deep_;
    w.eccentricity += d.dedt * t;
    w.inclination += d.didt * t;
    w.perigee += d.domdt * t;
    w.raan += d.dnodt * t;
    w.anomaly += d.dmdt * t;
    if (d.resonance == Resonance::kNone) return;

    // Resonance has no closed form, so it is integrated in 12-hour steps. The
    // reference code caches the integrator between calls; starting from the
    // epoch each time gives the same answer and keeps this function const. A
    // week of prediction only costs 14 steps.
    constexpr double kStep = 720.0;
    double xli = d.xlamo;
    double xni = no_;
    double time = 0.0;
    double xldot, xndt, xnddt;
    const auto derivatives = [&] {
        xldot = xni + d.xfact;
        if (d.resonance == Resonance::kOneDay) {
            xndt = d.del1 * sin(xli - kFasx2) + d.del2 * sin(2.0 * (xli - kFasx4)) + d.del3 * sin(3.0 * (xli - kFasx6));
            xnddt = d.del1 * cos(xli - kFasx2) + 2.0 * d.del2 * cos(2.0 * (xli - kFasx4)) +
                    3.0 * d.del3 * cos(3.0 * (xli - kFasx6));
        } else {
            const double xomi = argpo_ + argpdot_ * time;
            const double x2omi = xomi + xomi;
            const double x2li = xli + xli;
            xndt = d.d2201 * sin(x2omi + xli - kG22) + d.d2211 * sin(xli - kG22) + d.d3210 * sin(xomi + xli - kG32) +
                   d.d3222 * sin(-xomi + xli - kG32) + d.d4410 * sin(x2omi + x2li - kG44) +
                   d.d4422 * sin(x2li - kG44) + d.d5220 * sin(xomi + xli - kG52) + d.d5232 * sin(-xomi + xli - kG52) +
                   d.d5421 * sin(xomi + x2li - kG54) + d.d5433 * sin(-xomi + x2li - kG54);
            xnddt = d.d2201 * cos(x2omi + xli - kG22) + d.d2211 * cos(xli - kG22) + d.d3210 * cos(xomi + xli - kG32) +
                    d.d3222 * cos(-xomi + xli - kG32) + d.d5220 * cos(xomi + xli - kG52) +
                    d.d5232 * cos(-xomi + xli - kG52) +
                    2.0 * (d.d4410 * cos(x2omi + x2li - kG44) + d.d4422 * cos(x2li - kG44) +
                           d.d5421 * cos(xomi + x2li - kG54) + d.d5433 * cos(-xomi + x2li - kG54));
        }
        xnddt *= xldot;
    };

    const double step = t >= 0.0 ? kStep : -kStep;
    derivatives();
    while (fabs(t - time) >= kStep) {
        xli += xldot * step + xndt * (0.5 * kStep * kStep);
        xni += xndt * step + xnddt * (0.5 * kStep * kStep);
        time += step;
        derivatives();
    }
    const double rest = t - time;
    mean_motion = xni + xndt * rest + xnddt * rest * rest * 0.5;
    const double longitude = xli + xldot * rest + xndt * rest * rest * 0.5;
    const double theta = fmod(d.gmst_at_epoch + t * kEarthRotation, kTwoPi);
    w.anomaly = d.resonance == Resonance::kOneDay ? longitude - w.raan - w.perigee + theta
                                                  : longitude - 2.0 * w.raan + 2.0 * theta;
}

void Sgp4::apply_deep_space_periodics(double t, Working& w) const noexcept {
    double pe = 0.0, pinc = 0.0, pl = 0.0, pgh = 0.0, ph = 0.0;
    for (const ThirdBody* b : {&deep_->sun, &deep_->moon}) {
        const double zm = b->mean_anomaly_at_epoch + b->mean_anomaly_rate * t;
        const double zf = zm + 2.0 * b->orbit_eccentricity * sin(zm);
        const double sin_zf = sin(zf);
        const double f2 = 0.5 * sin_zf * sin_zf - 0.25;
        const double f3 = -0.5 * sin_zf * cos(zf);
        pe += b->e2 * f2 + b->e3 * f3;
        pinc += b->i2 * f2 + b->i3 * f3;
        pl += b->l2 * f2 + b->l3 * f3 + b->l4 * sin_zf;
        pgh += b->gh2 * f2 + b->gh3 * f3 + b->gh4 * sin_zf;
        ph += b->h2 * f2 + b->h3 * f3;
    }

    w.eccentricity += pe;
    w.inclination += pinc;
    const double sin_i = sin(w.inclination);
    const double cos_i = cos(w.inclination);

    if (w.inclination >= 0.2) {
        ph /= sin_i;
        w.perigee += pgh - cos_i * ph;
        w.raan += ph;
        w.anomaly += pl;
        return;
    }

    // Lyddane's modification: near the equator, dividing by sin(i) would blow
    // up, so the node is updated through its sine and cosine instead.
    const double sin_node = sin(w.raan), cos_node = cos(w.raan);
    const double alfdp = sin_i * sin_node + ph * cos_node + pinc * cos_i * sin_node;
    const double betdp = sin_i * cos_node - ph * sin_node + pinc * cos_i * cos_node;
    w.raan = fmod(w.raan, kTwoPi);
    const double xls = w.anomaly + w.perigee + pl + pgh + (cos_i - pinc * sin_i) * w.raan;
    const double previous = w.raan;
    w.raan = atan2(alfdp, betdp);
    if (fabs(previous - w.raan) > kPi) w.raan += w.raan < previous ? kTwoPi : -kTwoPi;
    w.anomaly += pl;
    w.perigee = xls - w.anomaly - cos_i * w.raan;
}

Sgp4Error Sgp4::propagate(double t, StateVector& out) const noexcept {
    // 1. Secular changes: gravity turns the orbit, drag shrinks it.
    const double t2 = t * t;
    const double anomaly_drift = mo_ + mdot_ * t;
    Working w{.eccentricity = ecco_,
              .inclination = inclo_,
              .raan = nodeo_ + nodedot_ * t + nodecf_ * t2,
              .perigee = argpo_ + argpdot_ * t,
              .anomaly = anomaly_drift};
    double temp_a = 1.0 - cc1_ * t;
    double temp_e = bstar_ * cc4_ * t;
    double temp_l = t2cof_ * t2;
    if (!simplified_drag_) {
        const double growth = 1.0 + eta_ * cos(anomaly_drift);
        const double shift = omgcof_ * t + xmcof_ * (growth * growth * growth - delmo_);
        w.anomaly += shift;
        w.perigee -= shift;
        const double t3 = t2 * t;
        const double t4 = t3 * t;
        temp_a -= d2_ * t2 + d3_ * t3 + d4_ * t4;
        temp_e += bstar_ * cc5_ * (sin(w.anomaly) - sinmao_);
        temp_l += t3cof_ * t3 + t4 * (t4cof_ + t * t5cof_);
    }

    double a = ao_;
    if (deep_) {
        double mean_motion = no_;
        apply_deep_space_secular(t, w, mean_motion);
        if (mean_motion <= 0.0) return Sgp4Error::kMeanMotion;
        a = pow(kXke / mean_motion, kTwoThirds);
    }
    a *= temp_a * temp_a;
    const double mean_motion = kXke / (a * sqrt(a));
    w.eccentricity -= temp_e;
    if (w.eccentricity >= 1.0 || w.eccentricity < -0.001) return Sgp4Error::kMeanEccentricity;
    w.eccentricity = std::max(w.eccentricity, 1.0e-6);

    w.anomaly += no_ * temp_l;
    const double mean_longitude = fmod(w.anomaly + w.perigee + w.raan, kTwoPi);
    w.raan = fmod(w.raan, kTwoPi);
    w.perigee = fmod(w.perigee, kTwoPi);
    w.anomaly = fmod(mean_longitude - w.perigee - w.raan, kTwoPi);

    // 2. Long-period wobble from the Sun and Moon, for high orbits.
    InclinationTerms deep_terms;
    const InclinationTerms* incl = &incl_;
    if (deep_) {
        apply_deep_space_periodics(t, w);
        if (w.inclination < 0.0) {
            w.inclination = -w.inclination;
            w.raan += kPi;
            w.perigee -= kPi;
        }
        if (w.eccentricity < 0.0 || w.eccentricity > 1.0) return Sgp4Error::kPerturbedEccentricity;
        deep_terms = InclinationTerms(sin(w.inclination), cos(w.inclination));
        incl = &deep_terms;
    }

    // 3. Long-period wobble from J3, then Kepler's equation by Newton's method
    //    in a form that also works for circular orbits.
    const double inv_p = 1.0 / (a * (1.0 - w.eccentricity * w.eccentricity));
    const double axn = w.eccentricity * cos(w.perigee);
    const double ayn = w.eccentricity * sin(w.perigee) + inv_p * incl->aycof;
    const double u = fmod(w.anomaly + w.perigee + inv_p * incl->xlcof * axn, kTwoPi);
    double eo = u;
    double sin_eo = 0.0, cos_eo = 0.0;
    double correction = 1.0;
    for (int i = 0; i < 10 && fabs(correction) >= 1.0e-12; ++i) {
        sin_eo = sin(eo);
        cos_eo = cos(eo);
        correction = (u - ayn * cos_eo + axn * sin_eo - eo) / (1.0 - cos_eo * axn - sin_eo * ayn);
        correction = std::clamp(correction, -0.95, 0.95);
        eo += correction;
    }

    // 4. Position and velocity within the orbital plane.
    const double e_cos_e = axn * cos_eo + ayn * sin_eo;
    const double e_sin_e = axn * sin_eo - ayn * cos_eo;
    const double el2 = axn * axn + ayn * ayn;
    const double pl = a * (1.0 - el2);
    if (!(pl >= 0.0)) return Sgp4Error::kSemiLatusRectum;
    const double rl = a * (1.0 - e_cos_e);
    const double rdotl = sqrt(a) * e_sin_e / rl;
    const double rvdotl = sqrt(pl) / rl;
    const double beta = sqrt(1.0 - el2);
    const double temp = e_sin_e / (1.0 + beta);
    const double sin_u = a / rl * (sin_eo - ayn - axn * temp);
    const double cos_u = a / rl * (cos_eo - axn + ayn * temp);
    const double sin_2u = 2.0 * cos_u * sin_u;
    const double cos_2u = 1.0 - 2.0 * sin_u * sin_u;

    // 5. Short-period wobble: twice per orbit, from J2.
    const double j2_p = 0.5 * kJ2 / pl;
    const double j2_p2 = j2_p / pl;
    const double radius = rl * (1.0 - 1.5 * j2_p2 * beta * incl->con41) + 0.5 * j2_p * incl->x1mth2 * cos_2u;
    if (!(radius >= 1.0)) return Sgp4Error::kDecayed;
    const double su = atan2(sin_u, cos_u) - 0.25 * j2_p2 * incl->x7thm1 * sin_2u;
    const double node = w.raan + 1.5 * j2_p2 * incl->cos_i * sin_2u;
    const double inclination = w.inclination + 1.5 * j2_p2 * incl->cos_i * incl->sin_i * cos_2u;
    const double rdot = rdotl - mean_motion * j2_p * incl->x1mth2 * sin_2u / kXke;
    const double rvdot = rvdotl + mean_motion * j2_p * (incl->x1mth2 * cos_2u + 1.5 * incl->con41) / kXke;

    // 6. Rotate from the orbital plane into TEME.
    const double sin_su = sin(su), cos_su = cos(su);
    const double sin_node = sin(node), cos_node = cos(node);
    const double sin_inc = sin(inclination), cos_inc = cos(inclination);
    const Vec3 m{-sin_node * cos_inc, cos_node * cos_inc, sin_inc};
    const Vec3 n{cos_node, sin_node, 0.0};
    const Vec3 along = m * sin_su + n * cos_su;    // towards the satellite
    const Vec3 across = m * cos_su - n * sin_su;   // 90 degrees ahead of it
    out.position = along * (radius * kRe);
    out.velocity = (along * rdot + across * rvdot) * kKmPerSecond;
    return Sgp4Error::kNone;
}

double Sgp4::max_speed() const noexcept {
    const double at_perigee = sqrt((1.0 + ecco_) / (ao_ * (1.0 - ecco_)));
    return 1.02 * at_perigee * kKmPerSecond;
}

std::optional<StateVector> Sgp4::at(UnixTime t) const noexcept {
    if (t >= end_) return std::nullopt;
    StateVector state;
    if (propagate((t - epoch_) / 60.0, state) != Sgp4Error::kNone) return std::nullopt;
    return state;
}

}  // namespace perigee
