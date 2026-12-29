#pragma once

#include <cstdint>
#include <vector>

#include "perigee/elements.hpp"

namespace perigee {

/// Makes a repeatable fake catalogue whose mix of orbits resembles the real
/// one: crowded low-orbit shells, scattered debris, navigation satellites,
/// geostationary satellites and eccentric transfer orbits. Used by the tests
/// and benchmarks, which must not depend on today's download.
std::vector<MeanElements> make_synthetic_catalog(std::size_t count, UnixTime epoch, std::uint32_t seed = 1);

}  // namespace perigee
