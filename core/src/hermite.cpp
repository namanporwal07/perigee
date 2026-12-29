#include "perigee/hermite.hpp"

#include <algorithm>
#include <cmath>

namespace perigee {

Ephemeris::Ephemeris(const Sgp4& satellite, UnixTime start, UnixTime end) : start_(start) {
    const auto count = static_cast<std::size_t>(std::ceil((end - start) / kNodeSpacing)) + 1;
    nodes_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto state = satellite.at(start + static_cast<double>(i) * kNodeSpacing);
        if (!state) break;
        nodes_.push_back(*state);
    }
}

StateVector Ephemeris::at(UnixTime t) const {
    if (nodes_.size() == 1) return nodes_.front();
    const double position = (t - start_) / kNodeSpacing;
    const double last_segment = static_cast<double>(nodes_.size()) - 2.0;
    const double segment = std::clamp(std::floor(position), 0.0, last_segment);
    const double s = position - segment;
    const StateVector& a = nodes_[static_cast<std::size_t>(segment)];
    const StateVector& b = nodes_[static_cast<std::size_t>(segment) + 1];
    return {HermiteWeights::position(s, kNodeSpacing).apply(a, b),
            HermiteWeights::velocity(s, kNodeSpacing).apply(a, b)};
}

}  // namespace perigee
