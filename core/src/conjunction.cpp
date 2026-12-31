#include "perigee/conjunction.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <optional>
#include <unordered_map>

#include "perigee/constants.hpp"
#include "perigee/hermite.hpp"
#include "perigee/numeric.hpp"

namespace perigee {

namespace {

constexpr double kSegment = Ephemeris::kNodeSpacing;
constexpr int kSamplesPerSegment = 6;
constexpr double kStep = kSegment / kSamplesPerSegment;
constexpr double kHalfStep = 0.5 * kStep;

/// Slack added to the threshold in the coarse search. It covers interpolation
/// error, single-precision rounding, and treating relative motion as a straight
/// line for half a step. That last part is small because two objects close
/// enough to matter feel almost the same gravity.
constexpr double kMargin = 0.25;  // km

/// Slower than this, a pair is flying together rather than crossing.
constexpr double kCoMovingSpeed = 0.01;  // km/s

constexpr double kTimeTolerance = 1e-4;  // seconds

/// Runs full SGP4 near `guess` to find the exact closest approach. Returns
/// nothing if there is no true minimum there, or it is too far away.
std::optional<Conjunction> refine(std::span<const Sgp4> catalog, std::uint32_t i, std::uint32_t j, UnixTime guess,
                                  double threshold_km) {
    constexpr double kFailed = 1e18;
    const auto distance_sq = [&](double offset) {
        const auto a = catalog[i].at(guess + offset);
        const auto b = catalog[j].at(guess + offset);
        return a && b ? norm2(a->position - b->position) : kFailed;
    };
    const Minimum closest = brent_minimize(distance_sq, -kStep, kStep, kTimeTolerance);
    const bool interior = std::fabs(closest.x) < kStep - 0.01;
    if (!interior || closest.value > threshold_km * threshold_km) return std::nullopt;

    const UnixTime t = guess + closest.x;
    const auto a = catalog[i].at(t);
    const auto b = catalog[j].at(t);
    if (!a || !b) return std::nullopt;
    return Conjunction{.first = i,
                       .second = j,
                       .time = t,
                       .miss_km = std::sqrt(closest.value),
                       .relative_speed = norm(a->velocity - b->velocity)};
}

/// Time until closest approach if both objects carried on in straight lines.
double linear_time_to_closest(const Vec3& separation, const Vec3& relative_velocity) {
    return -dot(separation, relative_velocity) / norm2(relative_velocity);
}

/// The catalogue's state at the two ends of the current one-minute segment,
/// stored as one array per component so that the compiler can vectorise the
/// interpolation.
class SegmentStates {
public:
    explicit SegmentStates(std::span<const Sgp4> catalog) : catalog_(catalog) {
        for (auto* side : {&begin_, &end_}) {
            for (auto& component : side->components) component.resize(catalog.size());
            side->valid.resize(catalog.size());
        }
    }

    void load(UnixTime segment_start) {
        // Consecutive segments share a node.
        if (loaded_ && segment_start == start_ + kSegment) {
            std::swap(begin_, end_);
        } else {
            fill(begin_, segment_start);
        }
        fill(end_, segment_start + kSegment);
        start_ = segment_start;
        loaded_ = true;
    }

    bool valid(std::size_t i) const { return begin_.valid[i] && end_.valid[i]; }

    /// Fastest speed of any object at either node, km/s.
    double max_speed() const { return std::max(begin_.max_speed, end_.max_speed); }

    /// Interpolates one position component for the whole catalogue.
    void interpolate(int axis, const HermiteWeights& w, std::vector<float>& out) const {
        const float* p0 = begin_.components[axis].data();
        const float* v0 = begin_.components[axis + 3].data();
        const float* p1 = end_.components[axis].data();
        const float* v1 = end_.components[axis + 3].data();
        const auto wp0 = static_cast<float>(w.p0), wv0 = static_cast<float>(w.v0);
        const auto wp1 = static_cast<float>(w.p1), wv1 = static_cast<float>(w.v1);
        float* result = out.data();
        const std::size_t n = out.size();
        for (std::size_t i = 0; i < n; ++i) result[i] = wp0 * p0[i] + wv0 * v0[i] + wp1 * p1[i] + wv1 * v1[i];
    }

    Vec3 interpolate_one(std::size_t i, const HermiteWeights& w) const {
        return w.apply(begin_.state(i), end_.state(i));
    }

private:
    struct Side {
        std::array<std::vector<float>, 6> components;  // x y z vx vy vz
        std::vector<std::uint8_t> valid;
        double max_speed = 0.0;

        StateVector state(std::size_t i) const {
            const auto& c = components;
            return {{c[0][i], c[1][i], c[2][i]}, {c[3][i], c[4][i], c[5][i]}};
        }
    };

    void fill(Side& side, UnixTime t) const {
        double max_speed_sq = 0.0;
        for (std::size_t i = 0; i < catalog_.size(); ++i) {
            const auto s = catalog_[i].at(t);
            side.valid[i] = s.has_value();
            if (!s) continue;
            const std::array<double, 6> values = {s->position.x, s->position.y, s->position.z,
                                                  s->velocity.x, s->velocity.y, s->velocity.z};
            for (std::size_t k = 0; k < 6; ++k) side.components[k][i] = static_cast<float>(values[k]);
            max_speed_sq = std::max(max_speed_sq, norm2(s->velocity));
        }
        side.max_speed = std::sqrt(max_speed_sq);
    }

    std::span<const Sgp4> catalog_;
    Side begin_, end_;
    UnixTime start_ = 0.0;
    bool loaded_ = false;
};

/// Sorts points into cubes and lists every pair closer than the cube size.
///
/// Space is mostly empty, so cubes are hashed into a table of buckets instead
/// of being stored as a 3D array. Points are kept in bucket order, which means
/// scanning a cube reads neighbouring memory.
class SpatialGrid {
public:
    explicit SpatialGrid(std::size_t capacity)
        : bucket_count_(std::bit_ceil(std::max<std::size_t>(capacity * 2, 16))),
          shift_(64 - std::countr_zero(bucket_count_)),
          bucket_start_(bucket_count_ + 1) {
        entries_.reserve(capacity);
        sorted_.reserve(capacity);
    }

    void clear() { entries_.clear(); }

    void add(std::uint32_t id, float x, float y, float z) { entries_.push_back({0, x, y, z, id}); }

    /// Visits every pair of points in the grid.
    template <typename Visit>
    void for_each_close_pair(double cube_size, Visit&& visit) {
        sort_into_buckets(cube_size);
        const auto limit_sq = static_cast<float>(cube_size * cube_size);
        const auto test = [&](const Entry& a, const Entry& b) {
            const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
            if (dx * dx + dy * dy + dz * dz < limit_sq) visit(a.id, b.id);
        };

        // Looking at only 13 of the 26 neighbours visits each pair once.
        static constexpr std::array<std::array<int, 3>, 13> kNeighbours = {{{1, 0, 0},
                                                                            {-1, 1, 0},
                                                                            {0, 1, 0},
                                                                            {1, 1, 0},
                                                                            {-1, -1, 1},
                                                                            {0, -1, 1},
                                                                            {1, -1, 1},
                                                                            {-1, 0, 1},
                                                                            {0, 0, 1},
                                                                            {1, 0, 1},
                                                                            {-1, 1, 1},
                                                                            {0, 1, 1},
                                                                            {1, 1, 1}}};
        for (std::size_t i = 0; i < sorted_.size(); ++i) {
            const Entry& a = sorted_[i];
            const std::size_t own_end = bucket_start_[bucket_of(a.cube) + 1];
            for (std::size_t k = i + 1; k < own_end; ++k) {
                if (sorted_[k].cube == a.cube) test(a, sorted_[k]);
            }
            for (const auto& [dx, dy, dz] : kNeighbours) {
                const std::uint64_t cube = a.cube + pack(dx, dy, dz);
                const std::size_t bucket = bucket_of(cube);
                // Different cubes can share a bucket, hence the check.
                for (std::size_t k = bucket_start_[bucket]; k < bucket_start_[bucket + 1]; ++k) {
                    if (sorted_[k].cube == cube) test(a, sorted_[k]);
                }
            }
        }
    }

    /// Visits the points in the grid that are close to one that is not in it.
    /// Call sort_into_buckets first.
    template <typename Visit>
    void for_each_near(float x, float y, float z, double cube_size, Visit&& visit) const {
        const auto limit_sq = static_cast<float>(cube_size * cube_size);
        const std::uint64_t own = cube_of(x, y, z, 1.0 / cube_size);
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const std::uint64_t cube = own + pack(dx, dy, dz);
                    const std::size_t bucket = bucket_of(cube);
                    for (std::size_t k = bucket_start_[bucket]; k < bucket_start_[bucket + 1]; ++k) {
                        const Entry& e = sorted_[k];
                        const float ex = e.x - x, ey = e.y - y, ez = e.z - z;
                        if (e.cube == cube && ex * ex + ey * ey + ez * ez < limit_sq) visit(e.id);
                    }
                }
            }
        }
    }

    void sort_into_buckets(double cube_size) {
        const double inverse = 1.0 / cube_size;
        std::fill(bucket_start_.begin(), bucket_start_.end(), 0U);
        for (Entry& e : entries_) {
            e.cube = cube_of(e.x, e.y, e.z, inverse);
            ++bucket_start_[bucket_of(e.cube)];
        }
        // Counting sort: running totals give each bucket's end, and filling
        // backwards leaves them pointing at each bucket's start.
        std::uint32_t total = 0;
        for (auto& count : bucket_start_) count = total += count;
        sorted_.resize(entries_.size());
        for (const Entry& e : entries_) sorted_[--bucket_start_[bucket_of(e.cube)]] = e;
    }

private:
    struct Entry {
        std::uint64_t cube;
        float x, y, z;
        std::uint32_t id;
    };

    /// Packs cube coordinates into one integer, 21 bits each. Because this is
    /// plain arithmetic, a neighbour's key is the key plus a constant.
    static constexpr std::uint64_t pack(std::int64_t x, std::int64_t y, std::int64_t z) {
        return static_cast<std::uint64_t>(x + (y << 21) + (z << 42));
    }

    std::size_t bucket_of(std::uint64_t cube) const {
        return static_cast<std::size_t>((cube * 0x9E3779B97F4A7C15ULL) >> shift_);
    }

    static std::uint64_t cube_of(float x, float y, float z, double inverse_size) {
        constexpr std::int64_t kOffset = 1 << 20;  // keeps coordinates positive
        const auto coordinate = [&](float v) {
            return static_cast<std::int64_t>(std::floor(v * inverse_size)) + kOffset;
        };
        return pack(coordinate(x), coordinate(y), coordinate(z));
    }

    std::size_t bucket_count_;
    int shift_;
    std::vector<std::uint32_t> bucket_start_;
    std::vector<Entry> entries_;
    std::vector<Entry> sorted_;
};

/// Remembers the closest moment of each co-moving pair.
class CoMovingPairs {
public:
    void record(const Conjunction& c) {
        const std::uint64_t key = (static_cast<std::uint64_t>(c.first) << 32) | c.second;
        const auto [it, inserted] = closest_.try_emplace(key, c);
        if (!inserted && c.miss_km < it->second.miss_km) it->second = c;
    }
    void append_to(std::vector<Conjunction>& out) const {
        for (const auto& [key, c] : closest_) out.push_back(c);
    }

private:
    std::unordered_map<std::uint64_t, Conjunction> closest_;
};

using Positions = std::array<std::vector<float>, 3>;

/// Steps through the window looking for approaches. At each step
/// `for_each_close_pair(positions, valid, cube_size, visit)` must visit every
/// pair of interest that is closer than `cube_size`.
template <typename ForEachClosePair>
std::vector<Conjunction> screen_steps(std::span<const Sgp4> catalog, TimeWindow window, double threshold_km,
                                      ForEachClosePair&& for_each_close_pair) {
    const std::size_t n = catalog.size();
    SegmentStates states(catalog);
    Positions position;
    for (auto& axis : position) axis.resize(n);

    std::vector<Conjunction> found;
    CoMovingPairs co_moving;
    const double search_miss = threshold_km + kMargin;

    const auto segments = static_cast<std::size_t>(std::ceil(window.duration_s / kSegment));
    for (std::size_t segment = 0; segment < segments; ++segment) {
        const UnixTime segment_start = window.start + static_cast<double>(segment) * kSegment;
        states.load(segment_start);

        // In half a step, two objects can close by at most this much, so any
        // pair that comes within the threshold is within one cube size now.
        const double max_closing_speed = 2.0 * states.max_speed();
        const double cube_size = search_miss + max_closing_speed * kHalfStep;

        for (int sample = 0; sample < kSamplesPerSegment; ++sample) {
            // Each sample answers for the half step on either side of it.
            const double offset = (sample + 0.5) * kStep;
            const UnixTime now = segment_start + offset;
            const auto position_weights = HermiteWeights::position(offset / kSegment, kSegment);
            const auto velocity_weights = HermiteWeights::velocity(offset / kSegment, kSegment);
            for (int axis = 0; axis < 3; ++axis) states.interpolate(axis, position_weights, position[axis]);

            const auto valid = [&](std::uint32_t i) { return states.valid(i); };
            for_each_close_pair(position, valid, cube_size, [&](std::uint32_t i, std::uint32_t j) {
                if (i > j) std::swap(i, j);
                const auto at = [&](std::uint32_t k) { return Vec3{position[0][k], position[1][k], position[2][k]}; };
                const Vec3 separation = at(j) - at(i);
                const Vec3 velocity =
                    states.interpolate_one(j, velocity_weights) - states.interpolate_one(i, velocity_weights);
                const double speed = norm(velocity);

                if (speed < kCoMovingSpeed) {
                    const double distance = norm(separation);
                    if (distance <= threshold_km) co_moving.record({i, j, now, distance, speed, true});
                    return;
                }
                const double t = linear_time_to_closest(separation, velocity);
                if (std::fabs(t) > kHalfStep + 0.5) return;
                if (norm2(separation + velocity * t) > search_miss * search_miss) return;
                if (const auto c = refine(catalog, i, j, now + t, threshold_km)) found.push_back(*c);
            });
        }
    }

    // The bracket can reach just outside the window; a neighbouring window
    // would report those approaches itself.
    std::erase_if(found, [&](const Conjunction& c) { return c.time < window.start || c.time >= window.end(); });
    co_moving.append_to(found);
    return merge_conjunctions(std::move(found));
}

}  // namespace

std::vector<Conjunction> screen_all(std::span<const Sgp4> catalog, TimeWindow window, double threshold_km) {
    SpatialGrid grid(catalog.size());
    return screen_steps(catalog, window, threshold_km,
                        [&](const Positions& p, const auto& valid, double cube_size, const auto& visit) {
                            grid.clear();
                            for (std::uint32_t i = 0; i < catalog.size(); ++i) {
                                if (valid(i)) grid.add(i, p[0][i], p[1][i], p[2][i]);
                            }
                            grid.for_each_close_pair(cube_size, visit);
                        });
}

std::vector<Conjunction> screen_groups(std::span<const Sgp4> objects, std::size_t split, TimeWindow window,
                                       double threshold_km) {
    SpatialGrid grid(split);
    return screen_steps(objects, window, threshold_km,
                        [&](const Positions& p, const auto& valid, double cube_size, const auto& visit) {
                            grid.clear();
                            for (std::uint32_t i = 0; i < split; ++i) {
                                if (valid(i)) grid.add(i, p[0][i], p[1][i], p[2][i]);
                            }
                            grid.sort_into_buckets(cube_size);
                            for (auto i = static_cast<std::uint32_t>(split); i < objects.size(); ++i) {
                                if (!valid(i)) continue;
                                grid.for_each_near(p[0][i], p[1][i], p[2][i], cube_size,
                                                   [&](std::uint32_t other) { visit(other, i); });
                            }
                        });
}

std::vector<Conjunction> screen_one(std::span<const Sgp4> catalog, std::uint32_t primary, TimeWindow window,
                                    double threshold_km) {
    const Ephemeris track(catalog[primary], window.start, window.end());
    const UnixTime end = std::min(window.end(), track.valid_until());
    const double search_miss = threshold_km + kMargin;

    std::vector<Conjunction> found;
    CoMovingPairs co_moving;
    for (std::uint32_t other = 0; other < catalog.size(); ++other) {
        if (other == primary) continue;
        const double max_closing_speed = catalog[primary].max_speed() + catalog[other].max_speed();
        UnixTime t = window.start;
        while (t < end) {
            const auto state = catalog[other].at(t);
            if (!state) break;
            const StateVector own = track.at(t);
            const Vec3 separation = state->position - own.position;
            const Vec3 velocity = state->velocity - own.velocity;
            const double distance = norm(separation);

            // The gap needs at least this long to close.
            const double safe = (distance - search_miss) / max_closing_speed;
            if (safe > kHalfStep) {
                t += safe;
                continue;
            }

            const double speed = norm(velocity);
            if (speed < kCoMovingSpeed) {
                if (distance <= threshold_km) co_moving.record({primary, other, t, distance, speed, true});
            } else {
                const double to_closest = linear_time_to_closest(separation, velocity);
                const bool passes_now = std::fabs(to_closest) <= kHalfStep + 0.5;
                if (passes_now && norm2(separation + velocity * to_closest) <= search_miss * search_miss) {
                    if (const auto c = refine(catalog, primary, other, t + to_closest, threshold_km)) {
                        found.push_back(*c);
                    }
                }
            }
            t += kHalfStep;
        }
    }
    std::erase_if(found, [&](const Conjunction& c) { return c.time < window.start || c.time >= window.end(); });
    co_moving.append_to(found);
    return merge_conjunctions(std::move(found));
}

std::vector<Conjunction> merge_conjunctions(std::vector<Conjunction> found) {
    const auto same_pair = [](const Conjunction& a, const Conjunction& b) {
        return a.first == b.first && a.second == b.second;
    };
    std::sort(found.begin(), found.end(), [](const Conjunction& a, const Conjunction& b) {
        if (a.first != b.first) return a.first < b.first;
        if (a.second != b.second) return a.second < b.second;
        return a.time < b.time;
    });

    std::vector<Conjunction> merged;
    merged.reserve(found.size());
    std::size_t pair_begin = 0;  // where the current pair starts in `merged`
    for (const Conjunction& c : found) {
        if (merged.empty() || !same_pair(merged.back(), c)) pair_begin = merged.size();
        if (c.co_moving) {
            const auto begin = merged.begin() + static_cast<std::ptrdiff_t>(pair_begin);
            const auto existing = std::find_if(begin, merged.end(), [](const auto& m) { return m.co_moving; });
            if (existing != merged.end()) {
                if (c.miss_km < existing->miss_km) *existing = c;
                continue;
            }
        } else if (merged.size() > pair_begin && !merged.back().co_moving && c.time - merged.back().time < 1.0) {
            continue;  // the same approach, found from two adjacent samples
        }
        merged.push_back(c);
    }
    std::sort(merged.begin(), merged.end(), [](const Conjunction& a, const Conjunction& b) { return a.time < b.time; });
    return merged;
}

double max_collision_probability(double miss_km, double combined_radius_km) {
    if (miss_km <= combined_radius_km) return 1.0;
    const double ratio = combined_radius_km / miss_km;
    return ratio * ratio / std::numbers::e;
}

}  // namespace perigee
