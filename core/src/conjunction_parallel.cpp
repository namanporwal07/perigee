// Kept apart from conjunction.cpp because the WebAssembly build has no threads.

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

#include "perigee/conjunction.hpp"

namespace perigee {

std::vector<Conjunction> screen_all_parallel(std::span<const Sgp4> catalog, TimeWindow window, double threshold_km,
                                             unsigned threads) {
    if (threads == 0) threads = std::max(1U, std::thread::hardware_concurrency());

    // Windows are independent, so time is the natural thing to split. Workers
    // take short slices from a shared counter, which evens out the load.
    constexpr double kSlice = 1800.0;
    const auto slices = static_cast<std::size_t>(std::ceil(window.duration_s / kSlice));
    std::atomic<std::size_t> next{0};
    std::mutex mutex;
    std::vector<Conjunction> all;

    const auto work = [&] {
        std::vector<Conjunction> mine;
        for (std::size_t i = next++; i < slices; i = next++) {
            const double offset = static_cast<double>(i) * kSlice;
            const TimeWindow slice{window.start + offset, std::min(kSlice, window.duration_s - offset)};
            const auto found = screen_all(catalog, slice, threshold_km);
            mine.insert(mine.end(), found.begin(), found.end());
        }
        const std::lock_guard lock(mutex);
        all.insert(all.end(), mine.begin(), mine.end());
    };
    {
        std::vector<std::jthread> pool;
        for (unsigned i = 1; i < threads; ++i) pool.emplace_back(work);
        work();
    }
    return merge_conjunctions(std::move(all));
}

}  // namespace perigee
