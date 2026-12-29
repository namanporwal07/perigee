#pragma once

#include <cmath>

namespace perigee {

/// Finds where f changes sign between lo and hi by bisection. f(lo) and f(hi)
/// must have opposite signs.
template <typename F>
double bisect(F&& f, double lo, double hi, double tolerance) {
    const bool lo_negative = f(lo) < 0.0;
    while (hi - lo > tolerance) {
        const double mid = 0.5 * (lo + hi);
        if ((f(mid) < 0.0) == lo_negative) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return 0.5 * (lo + hi);
}

struct Minimum {
    double x;
    double value;
};

/// Brent's method: minimises f on [lo, hi] without derivatives, combining
/// parabolic steps with golden-section search as a safety net.
template <typename F>
Minimum brent_minimize(F&& f, double lo, double hi, double tolerance, int max_iterations = 60) {
    constexpr double kGolden = 0.3819660112501051;
    double x = lo + kGolden * (hi - lo);
    double w = x, v = x;
    double fx = f(x), fw = fx, fv = fx;
    double step = 0.0, previous_step = 0.0;
    for (int i = 0; i < max_iterations; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (std::fabs(x - mid) <= 2.0 * tolerance - 0.5 * (hi - lo)) break;

        bool golden = true;
        if (std::fabs(previous_step) > tolerance) {
            // Fit a parabola through the three best points so far.
            const double r = (x - w) * (fx - fv);
            double q = (x - v) * (fx - fw);
            double p = (x - v) * q - (x - w) * r;
            q = 2.0 * (q - r);
            if (q > 0.0) p = -p;
            q = std::fabs(q);
            if (std::fabs(p) < std::fabs(0.5 * q * previous_step) && p > q * (lo - x) && p < q * (hi - x)) {
                previous_step = step;
                step = p / q;
                const double u = x + step;
                if (u - lo < 2.0 * tolerance || hi - u < 2.0 * tolerance) step = x < mid ? tolerance : -tolerance;
                golden = false;
            }
        }
        if (golden) {
            previous_step = (x < mid ? hi : lo) - x;
            step = kGolden * previous_step;
        }

        const double u = std::fabs(step) >= tolerance ? x + step : x + (step > 0.0 ? tolerance : -tolerance);
        const double fu = f(u);
        if (fu <= fx) {
            (u < x ? hi : lo) = x;
            v = w, fv = fw;
            w = x, fw = fx;
            x = u, fx = fu;
        } else {
            (u < x ? lo : hi) = u;
            if (fu <= fw || w == x) {
                v = w, fv = fw;
                w = u, fw = fu;
            } else if (fu <= fv || v == x || v == w) {
                v = u, fv = fu;
            }
        }
    }
    return {x, fx};
}

}  // namespace perigee
